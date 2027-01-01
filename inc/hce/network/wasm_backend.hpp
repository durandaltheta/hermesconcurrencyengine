#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <poll.h>
#include <system_error>
#include <unordered_map>
#include <vector>

#include "hce/network/interface.hpp"
#include "hce/thread.hpp"
#include "hce/intrusive_list.hpp"
#include "hce/alloc.hpp"

namespace hce {
namespace impl {
namespace network {

/**
 @brief Single-threaded poll-based network backend for WASM / Emscripten.

 Suitable for Node.js with -sNODERAWSOCKETS (real host sockets) or other
 environments where poll() is supported. Completions are delivered on the
 dedicated IO thread.

 The constructor accepts a thread_count for interface compatibility with
 the multi-threaded epoll backend, but this implementation always uses a
 single IO thread. The stored value is returned by thread_count().

 Callers must cancel an operation before closing the corresponding file
 descriptor. The kernel may reuse that fd number, and a pending registration
 could otherwise complete against the wrong socket.

 Operations are allocated from an hce::pool_allocator and owned via
 unique_ptr with a pool-returning deleter. Nodes are linked into an
 intrusive list for O(1) unlinking. The pollfd vector is rebuilt from the
 active list only when the set of registrations changes (dirty flag).
 */
struct wasm_backend : hce::interface::network::backend {
    explicit wasm_backend(size_t thread_count = 1);
    virtual ~wasm_backend();

    wasm_backend(const wasm_backend&) = delete;
    wasm_backend& operator=(const wasm_backend&) = delete;

    void start() override;
    void stop() override;

    op_id register_op(int fd,
                      interest i,
                      void* user,
                      completion_fn complete) override;

    bool cancel(op_id id) override;
    void assign(int fd) override;
    size_t thread_count() const override;

private:
    struct op_data {
        op_id id = 0;
        int fd = -1;
        interest interest_ = interest::read;
        void* user = nullptr;
        completion_fn complete;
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

    // Custom deleter that returns the node to the pool instead of delete.
    // Mutex protects the non-thread-safe pool.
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

    void io_thread_main();
    void set_nonblocking(int fd);
    void rebuild_pfds();

    op_ptr extract_op(op_node* node);
    op_ptr allocate_node();

    const size_t thread_count_;
    hce::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> started_{false};
    std::atomic<bool> stopped_{false};
    std::atomic<op_id> next_id_{1};

    std::mutex mutex_;
    hce::pool_allocator<op_node> node_pool_{256};
    std::unordered_map<op_id, op_ptr> owned_ops_;
    std::unordered_map<int, fd_ops> ops_by_fd_;
    hce::intrusive::list active_;
    bool dirty_ = true;

    // Cached poll set. Rebuilt only when dirty_ is set.
    std::vector<pollfd> pfds_;

    int wake_pipe_[2] = {-1, -1};
};

} // network
} // impl
} // hce
