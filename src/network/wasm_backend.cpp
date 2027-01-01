//SPDX-License-Identifier: MIT
//Author: Blayne Dennis

#include "hce/network/wasm_backend.hpp"

#include <cerrno>
#include <chrono>
#include <cstring>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <utility>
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
    pfds_.reserve(64);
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

    for (int end = 0; end < 2; ++end) {
        int flags = ::fcntl(wake_pipe_[end], F_GETFL, 0);
        if (flags >= 0) {
            ::fcntl(wake_pipe_[end], F_SETFL, flags | O_NONBLOCK);
        }
    }

    running_ = true;
    dirty_ = true;
    thread_ = hce::thread(&wasm_backend::io_thread_main, this);
}

void wasm_backend::stop() {
    if (stopped_.exchange(true) || !started_) {
        return;
    }

    running_ = false;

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

void wasm_backend::assign(int) {}

size_t wasm_backend::thread_count() const { return thread_count_; }

void wasm_backend::set_nonblocking(int fd) {
    int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags >= 0) {
        ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }
}

wasm_backend::op_ptr
wasm_backend::allocate_node() {
    std::lock_guard<std::mutex> lk(mutex_);
    op_node* raw = node_pool_.allocate(1);
    if (!raw) {
        return nullptr;
    }
    new (raw) op_node();
    return op_ptr(raw, op_deleter{&node_pool_, &mutex_});
}

wasm_backend::op_ptr
wasm_backend::extract_op(op_node* node) {
    if (!node) {
        return nullptr;
    }
    auto id = node->value.id;
    auto it = owned_ops_.find(id);
    if (it == owned_ops_.end()) {
        return nullptr;
    }
    auto fd_it = ops_by_fd_.find(node->value.fd);
    if (fd_it != ops_by_fd_.end()) {
        auto& fdops = fd_it->second;
        if (fdops.read_op == node)  fdops.read_op = nullptr;
        if (fdops.write_op == node) fdops.write_op = nullptr;
        if (!fdops.read_op && !fdops.write_op) {
            ops_by_fd_.erase(fd_it);
        }
    }
    // O(1) unlink via the intrusive hook
    active_.erase(node->h);
    auto owned = std::move(it->second);
    owned_ops_.erase(it);
    dirty_ = true;
    return owned;
}

hce::interface::network::backend::op_id
wasm_backend::register_op(int fd,
                          interest i,
                          void* user,
                          completion_fn complete)
{
    if (fd < 0 || !complete) {
        return 0;
    }

    set_nonblocking(fd);

    auto node = allocate_node();
    if (!node) {
        return 0;
    }
    node->value.id = next_id_.fetch_add(1, std::memory_order_relaxed);
    node->value.fd = fd;
    node->value.interest_ = i;
    node->value.user = user;
    node->value.complete = std::move(complete);

    op_node* raw = node.get();
    auto id = raw->value.id;

    {
        std::lock_guard<std::mutex> lk(mutex_);
        owned_ops_[id] = std::move(node);
        active_.push_back(raw->h);

        auto& fdops = ops_by_fd_[fd];
        short wanted = to_poll_events(i);
        if (wanted & POLLIN)  fdops.read_op = raw;
        if (wanted & POLLOUT) fdops.write_op = raw;
        dirty_ = true;
    }

    if (wake_pipe_[1] >= 0) {
        char c = 1;
        (void)::write(wake_pipe_[1], &c, 1);
    }

    return id;
}

bool wasm_backend::cancel(op_id id) {
    if (id == 0) {
        return false;
    }

    op_ptr owned;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        auto it = owned_ops_.find(id);
        if (it == owned_ops_.end()) {
            return false;
        }
        it->second->value.cancelled = true;
        owned = extract_op(it->second.get());
    }

    if (owned && owned->value.complete) {
        owned->value.complete(owned->value.fd,
                              make_ec(ECANCELED),
                              0,
                              owned->value.user);
    }

    if (wake_pipe_[1] >= 0) {
        char c = 1;
        (void)::write(wake_pipe_[1], &c, 1);
    }

    return owned != nullptr;
}

void wasm_backend::rebuild_pfds() {
    // Called with mutex held.
    pfds_.clear();

    if (wake_pipe_[0] >= 0) {
        pollfd pfd{};
        pfd.fd = wake_pipe_[0];
        pfd.events = POLLIN;
        pfds_.push_back(pfd);
    }

    for (auto it = active_.begin(); it != active_.end(); ++it) {
        auto& data = static_cast<op_node*>(it->parent())->value;
        if (data.cancelled) {
            continue;
        }
        short events = 0;
        auto fd_it = ops_by_fd_.find(data.fd);
        if (fd_it != ops_by_fd_.end()) {
            if (fd_it->second.read_op && !fd_it->second.read_op->value.cancelled)
                events |= POLLIN;
            if (fd_it->second.write_op && !fd_it->second.write_op->value.cancelled)
                events |= POLLOUT;
        }
        if (events) {
            pollfd pfd{};
            pfd.fd = data.fd;
            pfd.events = events;
            pfds_.push_back(pfd);
        }
    }
    dirty_ = false;
}

void wasm_backend::io_thread_main() {
    while (running_) {
        {
            std::lock_guard<std::mutex> lk(mutex_);
            if (dirty_) {
                rebuild_pfds();
            }
        }

        if (pfds_.empty()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }

        int n = ::poll(pfds_.data(), static_cast<nfds_t>(pfds_.size()),
                       running_ ? -1 : 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            std::vector<op_ptr> remaining;
            {
                std::lock_guard<std::mutex> lk(mutex_);
                for (auto it = owned_ops_.begin(); it != owned_ops_.end(); ) {
                    remaining.push_back(std::move(it->second));
                    it = owned_ops_.erase(it);
                }
                active_.clear();
                ops_by_fd_.clear();
                dirty_ = true;
            }
            auto ec = make_ec(errno ? errno : EIO);
            for (auto& op : remaining) {
                if (op && op->value.complete && !op->value.cancelled) {
                    op->value.complete(op->value.fd, ec, 0, op->value.user);
                }
            }
            break;
        }

        if (n == 0) {
            continue;
        }

        if (!pfds_.empty() && pfds_[0].fd == wake_pipe_[0] &&
            (pfds_[0].revents & POLLIN)) {
            char buf[64];
            while (::read(wake_pipe_[0], buf, sizeof(buf)) > 0) {}
        }

        std::vector<std::pair<op_ptr, short>> ready;

        {
            std::lock_guard<std::mutex> lk(mutex_);
            for (size_t i = (wake_pipe_[0] >= 0 ? 1 : 0); i < pfds_.size(); ++i) {
                const auto& pfd = pfds_[i];
                if (!pfd.revents) {
                    continue;
                }

                auto it = ops_by_fd_.find(pfd.fd);
                if (it == ops_by_fd_.end()) {
                    continue;
                }

                auto& fdops = it->second;
                if (pfd.revents & (POLLIN | POLLHUP | POLLERR)) {
                    if (fdops.read_op && !fdops.read_op->value.cancelled) {
                        ready.emplace_back(extract_op(fdops.read_op), pfd.revents);
                    }
                }
                if (pfd.revents & (POLLOUT | POLLERR)) {
                    auto it2 = ops_by_fd_.find(pfd.fd);
                    if (it2 != ops_by_fd_.end() && it2->second.write_op &&
                        !it2->second.write_op->value.cancelled) {
                        ready.emplace_back(extract_op(it2->second.write_op), pfd.revents);
                    }
                }
            }
        }

        for (auto& [op, revents] : ready) {
            if (!op) continue;
            if (op->value.complete && !op->value.cancelled) {
                std::error_code ec;
                if (revents & (POLLERR | POLLHUP)) {
                    int err = 0;
                    socklen_t len = sizeof(err);
                    if (::getsockopt(op->value.fd, SOL_SOCKET, SO_ERROR,
                                     &err, &len) == 0 && err != 0) {
                        ec = make_ec(err);
                    }
                }
                uint32_t events = from_poll_revents(revents);
                op->value.complete(op->value.fd, ec, events, op->value.user);
            }
        }
    }
}

} // network
} // impl
} // hce
