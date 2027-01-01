#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include "hce/thread.hpp"
#include <unordered_map>
#include <vector>

#include <sys/epoll.h>

#include "hce/network/interface.hpp"
#include "hce/intrusive_list.hpp"
#include "hce/alloc.hpp"

namespace hce {
namespace impl {
namespace network {

/**
 @brief Multi-threaded edge-triggered epoll backend.

 Each IO thread owns its own epoll instance. Sockets are assigned to a
 thread via a simple hash so that all operations on a given fd stay on
 the same thread (no cross-thread locking on the hot path).

 Completions are delivered on the IO thread that owns the socket. The
 caller is expected to post the resume of any waiting coroutine onto a
 Hermes scheduler from inside the completion function.

 Operations are owned via unique_ptr and linked into an intrusive list
 for O(1) unlinking (via node destructor) and efficient shutdown traversal.
 */
struct epoll_backend : hce::interface::network::backend {
    explicit epoll_backend(size_t thread_count = 1);
    virtual ~epoll_backend();

    epoll_backend(const epoll_backend&) = delete;
    epoll_backend& operator=(const epoll_backend&) = delete;

    void start();
    void stop();

    hce::interface::network::backend::op_id register_op(int fd,
                      hce::interface::network::backend::interest i,
                      void* user,
                      hce::interface::network::backend::completion_fn complete);

    bool cancel(hce::interface::network::backend::op_id id);
    void assign(int fd);
    size_t thread_count() const;

private:
    struct op_data {
        hce::interface::network::backend::op_id id = 0;
        int fd = -1;
        hce::interface::network::backend::interest interest_ = interest::read;
        void* user = nullptr;
        hce::interface::network::backend::completion_fn complete;
        bool cancelled = false;
    };

    struct op_node {
        op_data value;
        hce::intrusive::hook h;
        op_node() { h.set_parent(this); }
    };

    struct fd_ops {
        op_node* read_op = nullptr;
        op_node* write_op = nullptr;
    };

    // Custom deleter that returns the node to the owning thread's pool.
    // The mutex protects the pool (which is not thread-safe) because
    // allocate/deallocate can race between the scheduler thread and the IO thread.
    struct op_deleter {
        hce::pool_allocator<op_node>* pool = nullptr;
        std::mutex* mutex = nullptr;
        void operator()(op_node* p) const noexcept {
            if (p && pool && mutex) {
                std::lock_guard<std::mutex> lk(*mutex);
                p->~op_node();
                pool->deallocate(p, 1);
            }
        }
    };

    using op_ptr = std::unique_ptr<op_node, op_deleter>;

    struct thread_state {
        int epoll_fd = -1;
        int wake_fd = -1;
        hce::thread thread;
        std::atomic<bool> running{false};

        std::mutex mutex;
        hce::pool_allocator<op_node> node_pool{256};
        // Owns the nodes. Erasing from this map deletes the node
        // (via the pool deleter), which automatically unlinks it
        // from the active list via the hook destructor.
        std::unordered_map<hce::interface::network::backend::op_id, op_ptr> owned_ops;
        std::unordered_map<int, fd_ops> ops_by_fd;
        hce::intrusive::list active;
    };

    void io_thread_main(size_t index);
    thread_state& thread_for(int fd);
    ssize_t wake(thread_state& ts);
    static void set_nonblocking(int fd);

    // Helper: unlink and transfer ownership of a ready op out of the maps.
    // Caller must hold the mutex. The returned unique_ptr keeps the node
    // alive until the caller is done with it; destruction unlinks from active.
    op_ptr extract_op(thread_state& ts, op_node* node);
    op_ptr allocate_node(thread_state& ts);

    const size_t thread_count_;
    std::vector<std::unique_ptr<thread_state>> threads_;
    std::atomic<hce::interface::network::backend::op_id> next_id_{1};
    std::atomic<bool> started_{false};
    std::atomic<bool> stopped_{false};
};

} // network
} // impl
} // hce
