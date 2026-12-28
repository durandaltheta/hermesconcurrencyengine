//SPDX-License-Identifier: MIT
#include <sys/epoll.h>
//Author: Blayne Dennis

#include "hce/network/wasm_backend.hpp"

#include <cerrno>
#include <cstring>
#include <stdexcept>
#include <system_error>
#include <vector>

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

short interest_to_poll(hce::interface::network::backend::interest i) {
    short ev = 0;
    if (static_cast<uint32_t>(i) & EPOLLIN) {
        ev |= POLLIN;
    }
    if (static_cast<uint32_t>(i) & EPOLLOUT) {
        ev |= POLLOUT;
    }
    return ev;
}

} // anonymous

wasm_backend::wasm_backend(size_t thread_count)
    : thread_count_(thread_count == 0 ? 1 : thread_count)
{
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

    // Make the read end non-blocking
    int flags = ::fcntl(wake_pipe_[0], F_GETFL, 0);
    if (flags >= 0) {
        ::fcntl(wake_pipe_[0], F_SETFL, flags | O_NONBLOCK);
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
    if (wake_pipe_[1] >= 0) {
        char c = 1;
        ::write(wake_pipe_[1], &c, 1);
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
        if (static_cast<uint32_t>(i) & EPOLLIN) {
            fdops.read_op = op_ptr;
        }
        if (static_cast<uint32_t>(i) & EPOLLOUT) {
            fdops.write_op = op_ptr;
        }
    }

    // Wake the IO thread so it picks up the new registration promptly.
    if (wake_pipe_[1] >= 0) {
        char c = 1;
        ::write(wake_pipe_[1], &c, 1);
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

        int timeout = running_ ? 100 : 0; // 100ms tick
        int n = ::poll(pfds.data(), static_cast<nfds_t>(pfds.size()), timeout);

        if (n < 0) {
            if (errno == EINTR) {
                continue;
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

        std::vector<std::shared_ptr<op>> ready;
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
                uint32_t events = 0;
                if (pfd.revents & (POLLIN | POLLHUP | POLLERR)) {
                    events |= EPOLLIN;
                    if (fdops.read_op && !fdops.read_op->cancelled) {
                        ready.push_back(fdops.read_op);
                        fdops.read_op.reset();
                    }
                }
                if (pfd.revents & (POLLOUT | POLLERR)) {
                    events |= EPOLLOUT;
                    if (fdops.write_op && !fdops.write_op->cancelled) {
                        ready.push_back(fdops.write_op);
                        fdops.write_op.reset();
                    }
                }

                if (!fdops.read_op && !fdops.write_op) {
                    ops_by_fd_.erase(it);
                }
            }

            for (auto& op_ptr : ready) {
                ops_by_id_.erase(op_ptr->id);
            }
        }

        for (auto& op_ptr : ready) {
            if (op_ptr->complete && !op_ptr->cancelled) {
                std::error_code ec;
                uint32_t events = 0;
                if (static_cast<uint32_t>(op_ptr->interest_) & EPOLLIN) {
                    events |= EPOLLIN;
                }
                if (static_cast<uint32_t>(op_ptr->interest_) & EPOLLOUT) {
                    events |= EPOLLOUT;
                }
                op_ptr->complete(op_ptr->fd, ec, events, op_ptr->user);
            }
        }
    }
}

} // network
} // impl
} // hce
