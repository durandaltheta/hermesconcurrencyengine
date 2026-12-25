#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 

#include <chrono>
#include <cstddef>
#include <mutex>
#include <limits>

#include "hce/atomic.hpp"
#include "hce/awaitable.hpp"
#include "hce/list.hpp"

namespace hce {

/**
 @brief Counting semaphore.

 Matches std::counting_semaphore API as closely as possible, but:
 - Template parameter is the internal LOCK (default hce::spinlock).
 - The maximum count is implementation-defined / configurable via max().
 - release() is the notify-like method; acquire / try_acquire_* are the wait-like methods.
 - All of them take an optional CALLABLE invoked under the LOCK before unblocking acquirers
   (or before this caller is unblocked).
 - Methods that may block return hce::awt<T>.

 @tparam LOCK Internal lockable.
 */
template <std::ptrdiff_t least_max_value = /* impl here */, typename LOCK = hce::spinlock>
struct counting_semaphore {
    explicit counting_semaphore(std::ptrdiff_t desired);
    ~counting_semaphore();

    counting_semaphore(const counting_semaphore&) = delete;
    counting_semaphore& operator=(const counting_semaphore&) = delete;
    counting_semaphore(counting_semaphore&&) = delete;
    counting_semaphore& operator=(counting_semaphore&&) = delete;

    static constexpr std::ptrdiff_t max() noexcept {
    }

    /**
     @brief Increment the counter by update and unblock up to that many waiters.
     CALLABLE is invoked under LOCK before any waiters are unblocked.
     */
    template <typename CALLABLE = decltype([]{})>
    hce::awt<void> release(std::ptrdiff_t update = 1, CALLABLE&& callable = CALLABLE{}) {
    }

    /**
     @brief Decrement the counter or block until it can.
     CALLABLE is invoked under LOCK immediately before this caller is unblocked.
     */
    template <typename CALLABLE = decltype([]{})>
    hce::awt<void> acquire(CALLABLE&& callable = CALLABLE{}) { 
    }

    /**
     @brief Try to decrement without blocking.
     */
    bool try_acquire() noexcept {
    }

    /**
     @brief Try to acquire, blocking for up to rel_time.
     Returns true if acquired.
     CALLABLE invoked under LOCK before unblocking this caller on success.
     */
    template <typename Rep, typename Period, typename CALLABLE = decltype([]{})>
    hce::awt<bool> try_acquire_for(const std::chrono::duration<Rep, Period>& rel_time,
                                   CALLABLE&& callable = CALLABLE{}) {
    }

    /**
     @brief Try to acquire, blocking until abs_time.
     */
    template <typename Clock, typename Duration, typename CALLABLE = decltype([]{})>
    hce::awt<bool> try_acquire_until(const std::chrono::time_point<Clock, Duration>& abs_time,
                                     CALLABLE&& callable = CALLABLE{}) {
    }

private:
    struct awt : 
        hce::awaitable::lockable<
            LOCK,
            awt_interface<bool>>
    {
        static inline std::string info_name() {
        };

        inline std::string name() const { return recv_interface::info_name(); }

        inline bool on_ready() {
        }

        inline void on_resume(void* m) {
        }

        inline bool get_result() { 
        }
    };

    LOCK lock_;
    std::ptrdiff_t count_;
    hce::list<awt<bool>::interface*,ALLOCATOR> parked_waiters_;
};

// Convenience alias matching std::binary_semaphore
using binary_semaphore = semaphore<>;

} // hce
