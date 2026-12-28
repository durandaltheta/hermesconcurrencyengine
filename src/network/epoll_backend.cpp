//SPDX-License-Identifier: MIT
//Author: Blayne Dennis

#ifdef __EMSCRIPTEN__

#include "hce/network/epoll_backend.hpp"

namespace hce {
namespace impl {
namespace network {

epoll_backend::epoll_backend(size_t thread_count)
    : thread_count_(thread_count == 0 ? 1 : thread_count) {}

epoll_backend::~epoll_backend() { stop(); }

void epoll_backend::start() { started_.store(true); }

void epoll_backend::stop() { stopped_.store(true); }

void epoll_backend::assign(int) {}

size_t epoll_backend::thread_count() const { return thread_count_; }

hce::interface::network::backend::op_id
epoll_backend::register_op(int, interest, void*, completion_fn) { return 0; }

bool epoll_backend::cancel(op_id) { return false; }

// private helpers – empty under WASM
epoll_backend::thread_state& epoll_backend::thread_for(int) {
    static thread_state dummy;
    return dummy;
}

ssize_t epoll_backend::wake(thread_state&) { return 0; }

void epoll_backend::set_nonblocking(int) {}

void epoll_backend::io_thread_main(size_t) {}

} // network
} // impl
} // hce

#else

//SPDX-License-Identifier: MIT
//Author: Blayne Dennis

#include <cerrno>
#include <cstring>
#include <stdexcept>
#include <system_error>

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
        ts.thread = std::thread(&epoll_backend::io_thread_main, this, i);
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
    // Affinity is determined by hash; this is a no-op placeholder
    // that forces the mapping to be created if desired later.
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

hce::interface::network::backend::op_id epoll_backend::register_op(int fd,
                                 hce::interface::network::backend::interest i,
                                 void* user,
                                 hce::interface::network::backend::completion_fn complete)
{
    if(fd < 0 || !complete) {
        return 0;
    }

    set_nonblocking(fd);

    auto& ts = thread_for(fd);
    auto op_ptr = std::make_shared<op>();
    op_ptr->id = next_id_.fetch_add(1, std::memory_order_relaxed);
    op_ptr->fd = fd;
    op_ptr->interest_ = i;
    op_ptr->user = user;
    op_ptr->complete = std::move(complete);

    uint32_t events = EPOLLET | EPOLLERR | EPOLLHUP;
    {
        std::lock_guard<std::mutex> lk(ts.mutex);
        ts.ops_by_id[op_ptr->id] = op_ptr;
        auto& fdops = ts.ops_by_fd[fd];
        if(static_cast<uint32_t>(i) & static_cast<uint32_t>(hce::interface::network::backend::interest::read)) {
            fdops.read_op = op_ptr;
        }
        if(static_cast<uint32_t>(i) & static_cast<uint32_t>(hce::interface::network::backend::interest::write)) {
            fdops.write_op = op_ptr;
        }
        if(fdops.read_op) events |= EPOLLIN;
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
        ts.ops_by_id.erase(op_ptr->id);
        auto it = ts.ops_by_fd.find(fd);
        if(it != ts.ops_by_fd.end()) {
            if(it->second.read_op == op_ptr) it->second.read_op.reset();
            if(it->second.write_op == op_ptr) it->second.write_op.reset();
            if(!it->second.read_op && !it->second.write_op) {
                ts.ops_by_fd.erase(it);
            }
        }
        return 0;
    }

    return op_ptr->id;
}

bool epoll_backend::cancel(hce::interface::network::backend::op_id id) {
    if(id == 0) {
        return false;
    }

    // Linear search across threads (rare path).
    for(auto& ts_ptr : threads_) {
        auto& ts = *ts_ptr;
        std::shared_ptr<op> op_ptr;
        int fd = -1;

        {
            std::lock_guard<std::mutex> lk(ts.mutex);
            auto it = ts.ops_by_id.find(id);
            if(it == ts.ops_by_id.end()) {
                continue;
            }
            op_ptr = it->second;
            fd = op_ptr->fd;
            op_ptr->cancelled = true;
            ts.ops_by_id.erase(it);

            auto fd_it = ts.ops_by_fd.find(fd);
            if(fd_it != ts.ops_by_fd.end()) {
                if(fd_it->second.read_op == op_ptr) fd_it->second.read_op.reset();
                if(fd_it->second.write_op == op_ptr) fd_it->second.write_op.reset();
                if(!fd_it->second.read_op && !fd_it->second.write_op) {
                    ts.ops_by_fd.erase(fd_it);
                }
            }
        }

        // Update or remove from epoll.
        auto fd_it_check = [&]() {
            std::lock_guard<std::mutex> lk(ts.mutex);
            return ts.ops_by_fd.find(fd) == ts.ops_by_fd.end();
        };
        if(fd_it_check()) {
            ::epoll_ctl(ts.epoll_fd, EPOLL_CTL_DEL, fd, nullptr);
        } else {
            uint32_t events = EPOLLET | EPOLLERR | EPOLLHUP;
            {
                std::lock_guard<std::mutex> lk(ts.mutex);
                auto it = ts.ops_by_fd.find(fd);
                if(it != ts.ops_by_fd.end()) {
                    if(it->second.read_op) events |= EPOLLIN;
                    if(it->second.write_op) events |= EPOLLOUT;
                }
            }
            epoll_event ev{};
            ev.events = events;
            ev.data.fd = fd;
            ::epoll_ctl(ts.epoll_fd, EPOLL_CTL_MOD, fd, &ev);
        }

        if(op_ptr->complete) {
            op_ptr->complete(op_ptr->fd,
                             make_ec(ECANCELED),
                             0,
                             op_ptr->user);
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
                // Drain the eventfd.
                uint64_t val;
                while(::read(ts.wake_fd, &val, sizeof(val)) > 0) {}
                continue;
            }

            std::shared_ptr<op> read_op, write_op;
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
                    read_op = fdops.read_op;
                    fdops.read_op.reset();
                    ts.ops_by_id.erase(read_op->id);
                }
                if((ev & EPOLLOUT || err_or_hup) && fdops.write_op) {
                    write_op = fdops.write_op;
                    fdops.write_op.reset();
                    ts.ops_by_id.erase(write_op->id);
                }

                has_remaining = fdops.read_op || fdops.write_op;
                if(!has_remaining) {
                    ts.ops_by_fd.erase(it);
                }
            }

            // Update epoll before invoking completions so re-register is clean.
            if(!has_remaining) {
                ::epoll_ctl(ts.epoll_fd, EPOLL_CTL_DEL, fd, nullptr);
            } else {
                uint32_t events = EPOLLET | EPOLLERR | EPOLLHUP;
                {
                    std::lock_guard<std::mutex> lk(ts.mutex);
                    auto it = ts.ops_by_fd.find(fd);
                    if(it != ts.ops_by_fd.end()) {
                        if(it->second.read_op) events |= EPOLLIN;
                        if(it->second.write_op) events |= EPOLLOUT;
                    }
                }
                epoll_event e{};
                e.events = events;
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
                // Pure EPOLLHUP with SO_ERROR==0 is a clean peer shutdown.
                // Do not force an error; let the awaitable try_progress()
                // observe the EOF (recv returns 0) so remaining data can
                // still be drained.
            }

            if(read_op && read_op->complete && !read_op->cancelled) {
                read_op->complete(fd, ec, ev, read_op->user);
            }
            if(write_op && write_op->complete && !write_op->cancelled) {
                write_op->complete(fd, ec, ev, write_op->user);
            }
        }
    }
}

} // network
} // impl
} // hce


#endif
