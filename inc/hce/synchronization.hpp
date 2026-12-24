#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 
#include <mutex>
#include <vector>

#include "hce/atomic.hpp"
#include "hce/coroutine.hpp"
#include "hce/scheduler.hpp"
#include "hce/blocking.hpp"
#include <cstddef>
#include <chrono>
#include <limits>
#include <functional>


namespace hce {
namespace mutex {

template <typename LOCKABLE>
hce::awt<void> lock(LOCKABLE& l);

}

namespace detail {
namespace sync {

struct done : 
    hce::awaitable::lockable<
        hce::lockfree,
        hce::awt_interface<void>>
{
    done();

    bool on_ready(); 
    void on_resume(void* m);

private:
    hce::lockfree lf_;
};

template <typename UNIQUE_LOCKABLE, typename LOCKABLE>
hce::co<void> construct_unique_lock(UNIQUE_LOCKABLE* ul, LOCKABLE* l) {
    co_await hce::mutex::lock(*l);
    *ul = UNIQUE_LOCKABLE(*l, std::adopt_lock_t{});
    co_return;
}

} // sync
} // detail

namespace mutex {

/**
 @brief a simple way to acquire any atomic lockable object 

 Works with std::mutex
 */
template <typename LOCKABLE>
hce::awt<void> lock(LOCKABLE& l) {
    return l.try_lock()
        ? hce::awt<void>(new hce::detail::sync::done)
        : hce::block([&]{ l.lock(); });
}

} // mutex

namespace unique_lock {

/**
 @brief a simple way to acquire a std::unique_lock object 

 Works with std::unique_lock<std::mutex>
 */
template <typename UNIQUE_LOCKABLE, typename LOCKABLE>
hce::awt<void> construct(UNIQUE_LOCKABLE& ul, LOCKABLE& l) {
    return hce::schedule(hce::detail::sync::construct_unique_lock(&ul, &l));
}

template <typename UNIQUE_LOCKABLE>
hce::awt<void> lock(UNIQUE_LOCKABLE& ul) {
    return ul.try_lock()
        ? hce::awt<void>(new hce::detail::sync::done)
        : hce::block([&]{ ul.lock(); });
}

/**
 @brief a simple way to acquire try_lock_for on a std::unique_lock object 

 Works with std::unique_lock<std::timed_mutex>
 */
template <typename UNIQUE_LOCKABLE, typename DURATION>
hce::awt<bool> try_lock_for(UNIQUE_LOCKABLE& ul, const DURATION& dur) {
    return hce::block([&,dur]() -> bool{ return ul.try_lock_for(dur); });
}

/**
 @brief a simple way to acquire try_lock_until on a std::unique_lock object 

 Works with std::unique_lock<std::timed_mutex>
 */
template <typename UNIQUE_LOCKABLE, typename TIMEPOINT>
hce::awt<bool> try_lock_until(UNIQUE_LOCKABLE& ul, const TIMEPOINT& tp) {
    return hce::block([&,tp]() -> bool { return ul.try_lock_until(tp); });
}

} // unique_lock

namespace condition_variable {

/**
 @brief a simple wait to wait for a duration on a condition 

 Works with std::condition_variable
 */
template <typename CONDITION_VARIABLE, typename LOCK>
hce::awt<void> wait(CONDITION_VARIABLE& cv, LOCK& lk) {
    return hce::block([&]{ cv.wait(lk); });
}

/**
 @brief a simple wait to wait for a duration on a condition 

 Works with std::condition_variable
 */
template <typename CONDITION_VARIABLE, typename LOCK, typename PREDICATE>
hce::awt<void> wait(CONDITION_VARIABLE& cv, LOCK& lk, PREDICATE pred) {
    return hce::block([&,pred]() mutable { cv.wait(lk, pred); });
}

/**
 @brief a simple wait to wait for a duration on a condition

 Works with std::condition_variable
 */
template <typename CONDITION_VARIABLE, typename LOCK, typename DURATION>
hce::awt<void> wait_for(CONDITION_VARIABLE& cv, LOCK& lk, const DURATION& dur) {
    return hce::block([&,dur]{ cv.wait_for(lk, dur); });
}

/**
 @brief a simple wait to wait for a duration on a condition

 Works with std::condition_variable
 */
template <typename CONDITION_VARIABLE, typename LOCK, typename DURATION, typename PREDICATE>
hce::awt<void> wait_for(CONDITION_VARIABLE& cv, LOCK& lk, const DURATION& dur, PREDICATE pred) {
    return hce::block([&,dur,pred]{ cv.wait_for(lk, dur, pred); });
}

/**
 @brief a simple wait to wait until a timeout on a condition

 Works with std::condition_variable
 */
template <typename CONDITION_VARIABLE, typename LOCK, typename TIMEPOINT>
hce::awt<void> wait_until(CONDITION_VARIABLE& cv, LOCK& lk, const TIMEPOINT& tp) {
    return hce::block([&,tp]{ cv.wait_until(lk, tp); });
}

/**
 @brief a simple wait to wait until a timeout on a condition

 Works with std::condition_variable
 */
template <typename CONDITION_VARIABLE, typename LOCK, typename TIMEPOINT, typename PREDICATE>
hce::awt<void> wait_until(CONDITION_VARIABLE& cv, LOCK& lk, const TIMEPOINT& tp, PREDICATE pred) {
    return hce::block([&,tp,pred]{ cv.wait_until(lk, tp, pred); });
}

} // condition_variable

/**
 @brief Single-use downward counter for coordinating threads / coroutines.

 Matches std::latch API as closely as possible, but:
 - Template parameter LOCK controls the internal synchronization primitive (default hce::spinlock).
 - Blocking / notifying methods are template methods taking an optional CALLABLE that is invoked
   while holding the LOCK, immediately before any waiters are unblocked.
 - Methods that may block return hce::awt<T> so they can be co_awaited.

 @tparam LOCK Lockable type used internally (must provide lock()/unlock()/try_lock()).
 */
template <typename LOCK = hce::spinlock>
struct latch {
    explicit latch(std::ptrdiff_t expected);
    ~latch();

    latch(const latch&) = delete;
    latch& operator=(const latch&) = delete;
    latch(latch&&) = delete;
    latch& operator=(latch&&) = delete;

    static constexpr std::ptrdiff_t max() noexcept;

    /**
     @brief Decrement the counter by n. If the counter reaches zero, unblocks waiters.
     The CALLABLE is invoked under the internal LOCK before any waiters are unblocked.
     */
    template <typename CALLABLE = decltype([]{})>
    hce::awt<void> count_down(std::ptrdiff_t n = 1, CALLABLE&& callable = CALLABLE{});

    /**
     @brief Non-blocking check whether the counter is zero.
     */
    bool try_wait() const noexcept;

    /**
     @brief Block until the counter is zero.
     The CALLABLE is invoked under the internal LOCK immediately before this caller is unblocked.
     */
    template <typename CALLABLE = decltype([]{})>
    hce::awt<void> wait(CALLABLE&& callable = CALLABLE{}) const;

    /**
     @brief Equivalent to count_down(n) followed by wait().
     CALLABLE is used for the wait portion (invoked under lock before unblocking this caller).
     */
    template <typename CALLABLE = decltype([]{})>
    hce::awt<void> arrive_and_wait(std::ptrdiff_t n = 1, CALLABLE&& callable = CALLABLE{});

private:
    // implementation details to be filled later
    LOCK lock_;
    std::ptrdiff_t counter_;
    // waiters list, etc.
};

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

    explicit barrier(std::ptrdiff_t expected, CompletionFunction f = CompletionFunction{});
    ~barrier();

    barrier(const barrier&) = delete;
    barrier& operator=(const barrier&) = delete;
    barrier(barrier&&) = delete;
    barrier& operator=(barrier&&) = delete;

    static constexpr std::ptrdiff_t max() noexcept;

    /**
     @brief Arrive at the barrier (decrement expected count by n) without waiting.
     Returns an arrival_token that can later be passed to wait().
     CALLABLE is invoked under LOCK before any phase completion / unblocking.
     */
    template <typename CALLABLE = decltype([]{})>
    hce::awt<arrival_token> arrive(std::ptrdiff_t n = 1, CALLABLE&& callable = CALLABLE{});

    /**
     @brief Wait for the phase corresponding to the given arrival_token to complete.
     CALLABLE is invoked under LOCK immediately before this caller is unblocked.
     */
    template <typename CALLABLE = decltype([]{})>
    hce::awt<void> wait(arrival_token&& arrival, CALLABLE&& callable = CALLABLE{}) const;

    /**
     @brief Arrive and wait for the current phase to complete.
     */
    template <typename CALLABLE = decltype([]{})>
    hce::awt<void> arrive_and_wait(CALLABLE&& callable = CALLABLE{});

    /**
     @brief Arrive and permanently drop this participant from future phases.
     CALLABLE invoked under LOCK before unblocking / phase completion.
     */
    template <typename CALLABLE = decltype([]{})>
    hce::awt<void> arrive_and_drop(CALLABLE&& callable = CALLABLE{});

private:
    LOCK lock_;
    CompletionFunction completion_;
    // expected count, phase, waiters, etc.
};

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
template <typename LOCK = hce::spinlock>
struct semaphore {
    explicit semaphore(std::ptrdiff_t desired);
    ~semaphore();

    semaphore(const semaphore&) = delete;
    semaphore& operator=(const semaphore&) = delete;
    semaphore(semaphore&&) = delete;
    semaphore& operator=(semaphore&&) = delete;

    static constexpr std::ptrdiff_t max() noexcept;

    /**
     @brief Increment the counter by update and unblock up to that many waiters.
     CALLABLE is invoked under LOCK before any waiters are unblocked.
     */
    template <typename CALLABLE = decltype([]{})>
    hce::awt<void> release(std::ptrdiff_t update = 1, CALLABLE&& callable = CALLABLE{});

    /**
     @brief Decrement the counter or block until it can.
     CALLABLE is invoked under LOCK immediately before this caller is unblocked.
     */
    template <typename CALLABLE = decltype([]{})>
    hce::awt<void> acquire(CALLABLE&& callable = CALLABLE{});

    /**
     @brief Try to decrement without blocking.
     */
    bool try_acquire() noexcept;

    /**
     @brief Try to acquire, blocking for up to rel_time.
     Returns true if acquired.
     CALLABLE invoked under LOCK before unblocking this caller on success.
     */
    template <typename Rep, typename Period, typename CALLABLE = decltype([]{})>
    hce::awt<bool> try_acquire_for(const std::chrono::duration<Rep, Period>& rel_time,
                                   CALLABLE&& callable = CALLABLE{});

    /**
     @brief Try to acquire, blocking until abs_time.
     */
    template <typename Clock, typename Duration, typename CALLABLE = decltype([]{})>
    hce::awt<bool> try_acquire_until(const std::chrono::time_point<Clock, Duration>& abs_time,
                                     CALLABLE&& callable = CALLABLE{});

private:
    LOCK lock_;
    std::ptrdiff_t count_;
    // waiters queue, etc.
};

// Convenience alias matching std::binary_semaphore
using binary_semaphore = semaphore<>;

} // hce
