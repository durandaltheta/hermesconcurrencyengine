#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 
#include <cstddef>
#include <mutex>
#include <limits>

#include "hce/atomic.hpp"
#include "hce/awaitable.hpp"
#include "hce/list.hpp"

namespace hce {

/**
 @brief Single-use downward counter for coordinating coroutines / threads.

 Matches std::latch API as closely as possible, but:
 - Template parameter LOCK controls the internal synchronization primitive (default hce::spinlock).
 - Blocking / notifying methods are template methods taking an optional CALLABLE that is invoked
   while holding the LOCK, immediately before any waiters are unblocked.
 - Methods that may block return hce::awt<T> so they can be co_awaited.

 @tparam LOCK Lockable type used internally (must provide lock()/unlock()/try_lock()).
 */
template <typename LOCK = hce::spinlock>
struct latch {
    explicit latch(std::ptrdiff_t expected) : 
        max_(expected),
        counter_(max_) 
    { }

    ~latch();

    latch(const latch&) = delete;
    latch& operator=(const latch&) = delete;
    latch(latch&&) = delete;
    latch& operator=(latch&&) = delete;

    static constexpr std::ptrdiff_t max() noexcept { return max_; }

    /**
     @brief Decrement the counter by n. If the counter reaches zero, unblocks waiters.
     The CALLABLE is invoked under the internal LOCK before any waiters are unblocked.
     */
    template <typename CALLABLE = decltype([]{})>
    hce::awt<void> count_down(std::ptrdiff_t n = 1, CALLABLE&& callable = CALLABLE{}) {
        std::lock_guard lk(lock_);
        if(counter_) {
        }
    }

    /**
     @brief Non-blocking check whether the counter is zero.
     */
    bool try_wait() const noexcept {
    }

    /**
     @brief Block until the counter is zero.
     The CALLABLE is invoked under the internal LOCK immediately before this caller is unblocked.
     */
    template <typename CALLABLE = decltype([]{})>
    hce::awt<void> wait(CALLABLE&& callable = CALLABLE{}) const {
    }

    /**
     @brief Equivalent to count_down(n) followed by wait().
     CALLABLE is used for the wait portion (invoked under lock before unblocking this caller).
     */
    template <typename CALLABLE = decltype([]{})>
    hce::awt<void> arrive_and_wait(std::ptrdiff_t n = 1, CALLABLE&& callable = CALLABLE{}) {
    }

private:
    struct awt : 
        hce::awaitable::lockable<
            LOCK,
            awt_interface<void>>
    {
        static inline std::string info_name() {
        };

        inline std::string name() const { return recv_interface::info_name(); }

        inline bool on_ready() {
        }

        inline void on_resume(void* m) {
        }
    };

    // implementation details to be filled later
    LOCK lock_;
    const std::ptrdiff_t max_;
    std::ptrdiff_t counter_;
    // waiters list, etc.
};

} // hce

