//SPDX-License-Identifier: MIT
//Author: Blayne Dennis

#include "hce/network/wasm_backend.hpp"

#include <cerrno>
#include <chrono>
#include <cstring>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <vector>

#include "hce/logging.hpp"

#include <fcntl.h>
#include <unistd.h>
#include <sys/socket.h>

namespace hce {
namespace impl {
namespace network {

namespace {

std::error_code make_ec(int err) {
    return std::error_code(err, std::system_category());
}

short to_poll_events(hce::interface::network::backend::interest i) {
    using interest = hce::interface::network::backend::interest;
    switch (i) {
    case interest::read:  return POLLIN;
    case interest::write: return POLLOUT;
    case interest::both:  return POLLIN | POLLOUT;
    case interest::none:
    default:              return 0;
    }
}

uint32_t from_poll_revents(short revents) {
    // Report the raw poll revents. Callers currently ignore the specific bits
    // and re-attempt the I/O; this keeps the WASM backend free of epoll constants.
    return static_cast<uint32_t>(revents);
}

} // anonymous

wasm_backend::wasm_backend(size_t thread_count)
    : thread_count_(thread_count == 0 ? 1 : thread_count)
{
    if (thread_count > 1) {
        HCE_WARNING_LOG(
            "wasm_backend is single-threaded; requested thread_count %zu is ignored",
            thread_count);
    }
}

wasm_backend::~wasm_backend() {
    stop();
}

void wasm_backend::start() {
    if (started_.exchange(true)) {
        return;
    }

    if (::pipe(wake_pipe_) < 0) {
        throw std::system_error(errno, std::system_category(), "pipe");
    }

    // Make both ends non-blocking so wake writes never block the caller.
    for (int end = 0; end < 2; ++end) {
        int flags = ::fcntl(wake_pipe_[end], F_GETFL, 0);
        if (flags >= 0) {
            ::fcntl(wake_pipe_[end], F_SETFL, flags | O_NONBLOCK);
        }
    }

    running_ = true;
    thread_ = hce::thread(&wasm_backend::io_thread_main, this);
}

void wasm_backend::stop() {
    if (stopped_.exchange(true) || !started_) {
        return;
    }

    running_ = false;

    // Wake the poll loop
    // Write end is non-blocking; EAGAIN is fine.
    if (wake_pipe_[1] >= 0) {
        char c = 1;
        (void)::write(wake_pipe_[1], &c, 1);
    }

    if (thread_.joinable()) {
        thread_.join();
    }

    if (wake_pipe_[0] >= 0) {
        ::close(wake_pipe_[0]);
        wake_pipe_[0] = -1;
    }
    if (wake_pipe_[1] >= 0) {
        ::close(wake_pipe_[1]);
        wake_pipe_[1] = -1;
    }
}

void wasm_backend::assign(int /*fd*/) {
    // Single-threaded; no affinity needed.
}

size_t wasm_backend::thread_count() const {
    return thread_count_;
}

void wasm_backend::set_nonblocking(int fd) {
    int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        return;
    }
    ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

hce::interface::network::backend::op_id
wasm_backend::register_op(int fd,
                          interest i,
                          void* user,
                          completion_fn complete) {
    if (fd < 0 || !complete) {
        return 0;
    }

    set_nonblocking(fd);

    auto op_ptr = std::make_shared<op>();
    op_ptr->id = next_id_.fetch_add(1, std::memory_order_relaxed);
    op_ptr->fd = fd;
    op_ptr->interest_ = i;
    op_ptr->user = user;
    op_ptr->complete = std::move(complete);

    {
        std::lock_guard<std::mutex> lock(mutex_);
        ops_by_id_[op_ptr->id] = op_ptr;

        auto& fdops = ops_by_fd_[fd];
        short wanted = to_poll_events(i);
        if (wanted & POLLIN) {
            fdops.read_op = op_ptr;
        }
        if (wanted & POLLOUT) {
            fdops.write_op = op_ptr;
        }
    }

    // Wake the IO thread so it picks up the new registration promptly.
    // Write end is non-blocking; EAGAIN is fine (pipe already has data).
    if (wake_pipe_[1] >= 0) {
        char c = 1;
        (void)::write(wake_pipe_[1], &c, 1);
    }

    return op_ptr->id;
}

bool wasm_backend::cancel(op_id id) {
    std::shared_ptr<op> op_ptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = ops_by_id_.find(id);
        if (it == ops_by_id_.end()) {
            return false;
        }
        op_ptr = it->second;
        op_ptr->cancelled = true;
        ops_by_id_.erase(it);

        auto fd_it = ops_by_fd_.find(op_ptr->fd);
        if (fd_it != ops_by_fd_.end()) {
            if (fd_it->second.read_op && fd_it->second.read_op->id == id) {
                fd_it->second.read_op.reset();
            }
            if (fd_it->second.write_op && fd_it->second.write_op->id == id) {
                fd_it->second.write_op.reset();
            }
            if (!fd_it->second.read_op && !fd_it->second.write_op) {
                ops_by_fd_.erase(fd_it);
            }
        }
    }

    if (op_ptr && op_ptr->complete) {
        op_ptr->complete(op_ptr->fd,
                         make_ec(ECANCELED),
                         0,
                         op_ptr->user);
    }

    return true;
}

void wasm_backend::io_thread_main() {
    std::vector<pollfd> pfds;
    pfds.reserve(64);

    while (running_) {
        pfds.clear();

        // Always watch the wake pipe.
        if (wake_pipe_[0] >= 0) {
            pollfd pfd{};
            pfd.fd = wake_pipe_[0];
            pfd.events = POLLIN;
            pfds.push_back(pfd);
        }

        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (const auto& [fd, fdops] : ops_by_fd_) {
                short events = 0;
                if (fdops.read_op && !fdops.read_op->cancelled) {
                    events |= POLLIN;
                }
                if (fdops.write_op && !fdops.write_op->cancelled) {
                    events |= POLLOUT;
                }
                if (events) {
                    pollfd pfd{};
                    pfd.fd = fd;
                    pfd.events = events;
                    pfds.push_back(pfd);
                }
            }
        }

        // Defensive: never call poll() with nfds == 0. The wake pipe is
        // normally always in pfds, so this only happens if the pipe is
        // unavailable and no sockets are registered. Sleep briefly so this
        // path cannot busy-spin; stop() clears running_ and the loop exits.
        if (pfds.empty()) {
            if (!running_) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }

        int n = ::poll(pfds.data(), static_cast<nfds_t>(pfds.size()), running_ ? -1 : 0);

        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            // Fatal poll() error: complete every still-pending operation with
            // the error so callers do not hang, then exit the IO thread.
            const int poll_err = errno;
            HCE_ERROR_LOG("wasm_backend: poll failed: %s", std::strerror(poll_err));
            std::vector<std::shared_ptr<op>> pending;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                pending.reserve(ops_by_id_.size());
                for (auto& kv : ops_by_id_) {
                    if (kv.second && !kv.second->cancelled) {
                        pending.push_back(kv.second);
                    }
                }
                ops_by_id_.clear();
                ops_by_fd_.clear();
            }
            const std::error_code ec = make_ec(poll_err ? poll_err : EIO);
            for (auto& op_ptr : pending) {
                if (op_ptr->complete) {
                    op_ptr->complete(op_ptr->fd, ec, 0, op_ptr->user);
                }
            }
            break;
        }

        if (n == 0) {
            continue;
        }

        // Drain wake pipe if signaled.
        if (!pfds.empty() && pfds[0].fd == wake_pipe_[0] && (pfds[0].revents & POLLIN)) {
            char buf[64];
            while (::read(wake_pipe_[0], buf, sizeof(buf)) > 0) {
                // drain
            }
        }

        std::vector<std::pair<std::shared_ptr<op>, short>> ready;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (size_t i = (wake_pipe_[0] >= 0 ? 1 : 0); i < pfds.size(); ++i) {
                const auto& pfd = pfds[i];
                if (!pfd.revents) {
                    continue;
                }

                auto it = ops_by_fd_.find(pfd.fd);
                if (it == ops_by_fd_.end()) {
                    continue;
                }

                auto& fdops = it->second;
                // Consume the entire registration on first readiness so a
                // single op (including interest::both) completes exactly once.
                if (pfd.revents & (POLLIN | POLLHUP | POLLERR)) {
                    if (fdops.read_op && !fdops.read_op->cancelled) {
                        ready.emplace_back(fdops.read_op, pfd.revents);
                        if (fdops.write_op == fdops.read_op) {
                            fdops.write_op.reset();
                        }
                        fdops.read_op.reset();
                    }
                }
                if (pfd.revents & (POLLOUT | POLLERR)) {
                    if (fdops.write_op && !fdops.write_op->cancelled) {
                        ready.emplace_back(fdops.write_op, pfd.revents);
                        if (fdops.read_op == fdops.write_op) {
                            fdops.read_op.reset();
                        }
                        fdops.write_op.reset();
                    }
                }

                if (!fdops.read_op && !fdops.write_op) {
                    ops_by_fd_.erase(it);
                }
            }

            for (auto& [op_ptr, _] : ready) {
                ops_by_id_.erase(op_ptr->id);
            }
        }

        for (auto& [op_ptr, revents] : ready) {
            if (op_ptr->complete && !op_ptr->cancelled) {
                std::error_code ec;
                if (revents & (POLLERR | POLLHUP)) {
                    int err = 0;
                    socklen_t len = sizeof(err);
                    if (::getsockopt(op_ptr->fd, SOL_SOCKET, SO_ERROR,
                                     &err, &len) == 0 && err != 0) {
                        ec = make_ec(err);
                    }
                    // Pure POLLHUP with SO_ERROR==0 is a clean peer shutdown.
                    // Do not force an error; let the awaitable observe the EOF
                    // (recv returns 0) so remaining data can still be drained.
                }
                uint32_t events = from_poll_revents(revents);
                op_ptr->complete(op_ptr->fd, ec, events, op_ptr->user);
            }
        }
    }
}

} // network
} // impl
} // hce
