//SPDX-License-Identifier: MIT
//Author: Blayne Dennis
#include <cerrno>
#include <cstring>
#include <stdexcept>
#include <system_error>
#include <utility>

#include <fcntl.h>
#include <sys/eventfd.h>
#include <sys/socket.h>

#include "hce/network/interface.hpp"
#include "hce/network/epoll_backend.hpp"

namespace hce {
namespace impl {
namespace network {

namespace {

std::error_code make_ec(int err) {
    return std::error_code(err, std::system_category());
}

uint32_t to_epoll_events(hce::interface::network::backend::interest i) {
    using interest = hce::interface::network::backend::interest;
    switch (i) {
    case interest::read:  return EPOLLIN;
    case interest::write: return EPOLLOUT;
    case interest::both:  return EPOLLIN | EPOLLOUT;
    case interest::none:
    default:              return 0;
    }
}

} // anonymous

epoll_backend::epoll_backend(size_t thread_count)
    : thread_count_(thread_count == 0 ? 1 : thread_count)
{
    threads_.reserve(thread_count_);
    for(size_t i = 0; i < thread_count_; ++i) {
        threads_.push_back(std::make_unique<thread_state>());
    }
}

epoll_backend::~epoll_backend() {
    stop();
}

void epoll_backend::start() {
    if(started_.exchange(true)) {
        return;
    }

    for(size_t i = 0; i < thread_count_; ++i) {
        auto& ts = *threads_[i];

        ts.epoll_fd = ::epoll_create1(EPOLL_CLOEXEC);
        if(ts.epoll_fd < 0) {
            throw std::system_error(errno, std::system_category(),
                                    "epoll_create1");
        }

        ts.wake_fd = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if(ts.wake_fd < 0) {
            ::close(ts.epoll_fd);
            throw std::system_error(errno, std::system_category(),
                                    "eventfd");
        }

        epoll_event ev{};
        ev.events = EPOLLIN;
        ev.data.fd = ts.wake_fd;
        if(::epoll_ctl(ts.epoll_fd, EPOLL_CTL_ADD, ts.wake_fd, &ev) < 0) {
            ::close(ts.wake_fd);
            ::close(ts.epoll_fd);
            throw std::system_error(errno, std::system_category(),
                                    "epoll_ctl wake");
        }

        ts.running = true;
        ts.thread = hce::thread(&epoll_backend::io_thread_main, this, i);
    }
}

void epoll_backend::stop() {
    if(stopped_.exchange(true) || !started_) {
        return;
    }

    for(auto& ts_ptr : threads_) {
        auto& ts = *ts_ptr;
        if(ts.running) {
            ts.running = false;
            wake(ts);
            if(ts.thread.joinable()) {
                ts.thread.join();
            }
        }
        if(ts.wake_fd >= 0) {
            ::close(ts.wake_fd);
            ts.wake_fd = -1;
        }
        if(ts.epoll_fd >= 0) {
            ::close(ts.epoll_fd);
            ts.epoll_fd = -1;
        }
    }
}

void epoll_backend::assign(int fd) {
    (void)thread_for(fd);
}

size_t epoll_backend::thread_count() const { return thread_count_; }

epoll_backend::thread_state& epoll_backend::thread_for(int fd) {
    size_t idx = static_cast<size_t>(fd) % thread_count_;
    return *threads_[idx];
}

ssize_t epoll_backend::wake(thread_state& ts) {
    if(ts.wake_fd >= 0) {
        uint64_t one = 1;
        return ::write(ts.wake_fd, &one, sizeof(one));
    }
    return 0;
}

void epoll_backend::set_nonblocking(int fd) {
    int flags = ::fcntl(fd, F_GETFL, 0);
    if(flags < 0) {
        return;
    }
    ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}


epoll_backend::op_ptr
epoll_backend::allocate_node(thread_state& ts) {
    std::lock_guard<std::mutex> lk(ts.mutex);
    op_node* raw = ts.node_pool.allocate(1);
    if (!raw) {
        return nullptr;
    }
    new (raw) op_node();
    return op_ptr(raw, op_deleter{&ts.node_pool, &ts.mutex});
}

epoll_backend::op_ptr
epoll_backend::extract_op(thread_state& ts, op_node* node) {
    if(!node) {
        return nullptr;
    }
    auto id = node->value.id;
    auto it = ts.owned_ops.find(id);
    if(it == ts.owned_ops.end()) {
        return nullptr;
    }
    auto fd_it = ts.ops_by_fd.find(node->value.fd);
    if(fd_it != ts.ops_by_fd.end()) {
        auto& fdops = fd_it->second;
        if(fdops.read_op == node)  fdops.read_op = nullptr;
        if(fdops.write_op == node) fdops.write_op = nullptr;
        if(!fdops.read_op && !fdops.write_op) {
            ts.ops_by_fd.erase(fd_it);
        }
    }
    // Unlink from active list while mutex is held, before transferring ownership.
    // Otherwise the node can be destroyed on another path while still linked,
    // racing with concurrent push_back/insert.
    ts.active.erase(node->h);
    auto owned = std::move(it->second);
    ts.owned_ops.erase(it);
    return owned;
}

hce::interface::network::backend::op_id
epoll_backend::register_op(int fd,
                           hce::interface::network::backend::interest i,
                           void* user,
                           hce::interface::network::backend::completion_fn complete)
{
    if(fd < 0 || !complete) {
        return 0;
    }

    set_nonblocking(fd);

    auto& ts = thread_for(fd);
    auto node = allocate_node(ts);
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

    uint32_t events = EPOLLET | EPOLLERR | EPOLLHUP;
    {
        std::lock_guard<std::mutex> lk(ts.mutex);
        ts.owned_ops[id] = std::move(node);
        ts.active.push_back(raw->h);

        auto& fdops = ts.ops_by_fd[fd];
        uint32_t wanted = to_epoll_events(i);
        if(wanted & EPOLLIN)  fdops.read_op = raw;
        if(wanted & EPOLLOUT) fdops.write_op = raw;
        if(fdops.read_op)  events |= EPOLLIN;
        if(fdops.write_op) events |= EPOLLOUT;
    }

    epoll_event ev{};
    ev.events = events;
    ev.data.fd = fd;

    int rc = ::epoll_ctl(ts.epoll_fd, EPOLL_CTL_ADD, fd, &ev);
    if(rc < 0 && errno == EEXIST) {
        rc = ::epoll_ctl(ts.epoll_fd, EPOLL_CTL_MOD, fd, &ev);
    }

    if(rc < 0) {
        std::lock_guard<std::mutex> lk(ts.mutex);
        extract_op(ts, raw);
        return 0;
    }

    return id;
}

bool epoll_backend::cancel(hce::interface::network::backend::op_id id) {
    if(id == 0) {
        return false;
    }

    for(auto& ts_ptr : threads_) {
        auto& ts = *ts_ptr;
        op_ptr owned;
        int fd = -1;

        {
            std::lock_guard<std::mutex> lk(ts.mutex);
            auto it = ts.owned_ops.find(id);
            if(it == ts.owned_ops.end()) {
                continue;
            }
            fd = it->second->value.fd;
            it->second->value.cancelled = true;
            owned = extract_op(ts, it->second.get());
        }

        if(!owned) {
            continue;
        }

        bool remaining = false;
        {
            std::lock_guard<std::mutex> lk(ts.mutex);
            remaining = ts.ops_by_fd.find(fd) != ts.ops_by_fd.end();
        }
        if(!remaining) {
            ::epoll_ctl(ts.epoll_fd, EPOLL_CTL_DEL, fd, nullptr);
        } else {
            uint32_t events = EPOLLET | EPOLLERR | EPOLLHUP;
            {
                std::lock_guard<std::mutex> lk(ts.mutex);
                auto it = ts.ops_by_fd.find(fd);
                if(it != ts.ops_by_fd.end()) {
                    if(it->second.read_op)  events |= EPOLLIN;
                    if(it->second.write_op) events |= EPOLLOUT;
                }
            }
            epoll_event ev{};
            ev.events = events;
            ev.data.fd = fd;
            ::epoll_ctl(ts.epoll_fd, EPOLL_CTL_MOD, fd, &ev);
        }

        if(owned->value.complete) {
            owned->value.complete(owned->value.fd,
                                  make_ec(ECANCELED),
                                  0,
                                  owned->value.user);
        }
        return true;
    }

    return false;
}

void epoll_backend::io_thread_main(size_t index) {
    auto& ts = *threads_[index];
    constexpr int max_events = 64;
    epoll_event events[max_events];

    while(ts.running) {
        int n = ::epoll_wait(ts.epoll_fd, events, max_events, -1);
        if(n < 0) {
            if(errno == EINTR) {
                continue;
            }
            break;
        }

        for(int i = 0; i < n; ++i) {
            int fd = events[i].data.fd;
            uint32_t ev = events[i].events;

            if(fd == ts.wake_fd) {
                uint64_t val;
                while(::read(ts.wake_fd, &val, sizeof(val)) > 0) {}
                continue;
            }

            op_ptr read_owned;
            op_ptr write_owned;
            bool has_remaining = false;

            {
                std::lock_guard<std::mutex> lk(ts.mutex);
                auto it = ts.ops_by_fd.find(fd);
                if(it == ts.ops_by_fd.end()) {
                    continue;
                }
                auto& fdops = it->second;
                bool err_or_hup = (ev & (EPOLLERR | EPOLLHUP)) != 0;

                if((ev & EPOLLIN || err_or_hup) && fdops.read_op) {
                    read_owned = extract_op(ts, fdops.read_op);
                }
                if((ev & EPOLLOUT || err_or_hup) && fdops.write_op) {
                    auto it2 = ts.ops_by_fd.find(fd);
                    if(it2 != ts.ops_by_fd.end() && it2->second.write_op) {
                        write_owned = extract_op(ts, it2->second.write_op);
                    }
                }

                has_remaining = ts.ops_by_fd.find(fd) != ts.ops_by_fd.end();
            }

            if(!has_remaining) {
                ::epoll_ctl(ts.epoll_fd, EPOLL_CTL_DEL, fd, nullptr);
            } else {
                uint32_t events_mask = EPOLLET | EPOLLERR | EPOLLHUP;
                {
                    std::lock_guard<std::mutex> lk(ts.mutex);
                    auto it = ts.ops_by_fd.find(fd);
                    if(it != ts.ops_by_fd.end()) {
                        if(it->second.read_op)  events_mask |= EPOLLIN;
                        if(it->second.write_op) events_mask |= EPOLLOUT;
                    }
                }
                epoll_event e{};
                e.events = events_mask;
                e.data.fd = fd;
                ::epoll_ctl(ts.epoll_fd, EPOLL_CTL_MOD, fd, &e);
            }

            std::error_code ec;
            if(ev & (EPOLLERR | EPOLLHUP)) {
                int err = 0;
                socklen_t len = sizeof(err);
                if(::getsockopt(fd, SOL_SOCKET, SO_ERROR,
                                 &err, &len) == 0 && err != 0) {
                    ec = make_ec(err);
                }
            }

            if(read_owned && read_owned->value.complete && !read_owned->value.cancelled) {
                read_owned->value.complete(fd, ec, ev, read_owned->value.user);
            }
            if(write_owned && write_owned.get() != read_owned.get() &&
               write_owned->value.complete && !write_owned->value.cancelled) {
                write_owned->value.complete(fd, ec, ev, write_owned->value.user);
            }
        }
    }
}

} // network
} // impl
} // hce
