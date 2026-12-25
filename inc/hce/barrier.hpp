#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 
#include <mutex>
#include <limits>

#include "hce/atomic.hpp"
#include "hce/awaitable.hpp"
#include "hce/list.hpp"

namespace hce {

/**
 @brief Reusable barrier for coordinating a known number of threads / coroutines across phases.

 Matches std::barrier API as closely as possible, but:
 - First template parameter is the internal LOCK (default hce::spinlock).
 - CompletionFunction is the second template parameter (same role as in std::barrier).
 - arrive / wait / arrive_and_wait / arrive_and_drop take an optional CALLABLE invoked under LOCK
   before unblocking waiters (or before completing the phase).
 - Blocking methods return hce::awt<T>.

 @tparam LOCK Internal lockable.
 @tparam CompletionFunction Callable invoked once per phase when the expected count is reached.
 */
template <typename LOCK = hce::spinlock,
          typename CompletionFunction = decltype([]{})>
struct barrier {
    struct arrival_token {
        // unspecified, move-only token representing an arrival
        arrival_token() = default;
        arrival_token(const arrival_token&) = delete;
        arrival_token& operator=(const arrival_token&) = delete;
        arrival_token(arrival_token&&) noexcept = default;
        arrival_token& operator=(arrival_token&&) noexcept = default;
    };

    explicit barrier(std::ptrdiff_t expected, CompletionFunction f = CompletionFunction{}) :
        expected_(expected)
    { }

    ~barrier();

    barrier(const barrier&) = delete;
    barrier& operator=(const barrier&) = delete;
    barrier(barrier&&) = delete;
    barrier& operator=(barrier&&) = delete;

    static constexpr std::ptrdiff_t max() noexcept { 
    }

    /**
     @brief Arrive at the barrier (decrement expected count by n) without waiting.
     Returns an arrival_token that can later be passed to wait().
     CALLABLE is invoked under LOCK before any phase completion / unblocking.
     */
    template <typename CALLABLE = decltype([]{})>
    hce::awt<arrival_token> arrive(std::ptrdiff_t n = 1, CALLABLE&& callable = CALLABLE{}) {
    }

    /**
     @brief Wait for the phase corresponding to the given arrival_token to complete.
     CALLABLE is invoked under LOCK immediately before this caller is unblocked.
     */
    template <typename CALLABLE = decltype([]{})>
    hce::awt<void> wait(arrival_token&& arrival, CALLABLE&& callable = CALLABLE{}) const {
    }

    /**
     @brief Arrive and wait for the current phase to complete.
     */
    template <typename CALLABLE = decltype([]{})>
    hce::awt<void> arrive_and_wait(CALLABLE&& callable = CALLABLE{}) {
    }

    /**
     @brief Arrive and permanently drop this participant from future phases.
     CALLABLE invoked under LOCK before unblocking / phase completion.
     */
    template <typename CALLABLE = decltype([]{})>
    hce::awt<void> arrive_and_drop(CALLABLE&& callable = CALLABLE{}) {
        std::lock_guard<LOCK> lk(lock_);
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

    LOCK lock_;
    CompletionFunction completion_;
    std::ptrdiff_t expected_;
    hce::list<awt<void>::interface*,ALLOCATOR> parked_arrivals_;
};

} // hce
