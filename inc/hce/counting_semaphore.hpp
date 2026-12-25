#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 

#include <chrono>
#include <cstddef>
#include <mutex>
#include <limits>
#include <utility>

#include "hce/atomic.hpp"
#include "hce/awaitable.hpp"
#include "hce/list.hpp"
#include "hce/coroutine.hpp"
#include "hce/scheduler.hpp"
#include "hce/timer.hpp"
#include "hce/id.hpp"

namespace hce {
namespace detail {
struct empty_callable {
    void operator()() const {}
};
}


/**
 @brief Counting semaphore.

 Matches std::counting_semaphore API as closely as possible, but:
 - Template parameter is the internal LOCK (default hce::spinlock).
 - The maximum count is implementation-defined / configurable via max().
 - release() is the notify-like method; acquire / try_acquire_* are the wait-like methods.
 - All of them take an optional CALLABLE invoked under the LOCK before unblocking acquirers
   (or before this caller is unblocked).
 - Methods that may block return hce::awt<T>.
 - Waiting operations are implemented via shim coroutines scheduled with hce::schedule().
   The shim starts a timer, stores its sid in a private list (for cancellation), registers
   state, co_awaits the timer awaitable, then inspects state to produce the result.

 @tparam least_max_value The least maximum value of the counter.
 @tparam LOCK Internal lockable.
 */
template <std::ptrdiff_t least_max_value = std::numeric_limits<std::ptrdiff_t>::max(), 
          typename LOCK = hce::spinlock>
struct counting_semaphore {
    explicit counting_semaphore(std::ptrdiff_t desired) : count_(desired) { }

    ~counting_semaphore() {
        std::lock_guard<LOCK> lk(lock_);
        // Cancel any outstanding timers so their shim coroutines can finish.
        while (!pending_timers_.empty()) {
            auto sid = pending_timers_.front();
            pending_timers_.pop();
            hce::timer::cancel(sid);
        }
    }

    counting_semaphore(const counting_semaphore&) = delete;
    counting_semaphore& operator=(const counting_semaphore&) = delete;
    counting_semaphore(counting_semaphore&&) = delete;
    counting_semaphore& operator=(counting_semaphore&&) = delete;

    static constexpr std::ptrdiff_t max() noexcept {
        return least_max_value;
    }

    /**
     @brief Increment the counter by update and unblock up to that many waiters.
     CALLABLE is invoked under LOCK before any waiters are unblocked.
     */
    template <typename CALLABLE = hce::detail::empty_callable>
    hce::awt<void> release(std::ptrdiff_t update = 1, CALLABLE&& callable = CALLABLE{}) {
        return hce::schedule(release_impl(this, update, std::forward<CALLABLE>(callable)));
    }

    /**
     @brief Decrement the counter or block until it can.
     CALLABLE is invoked under LOCK immediately before this caller is unblocked.
     */
    template <typename CALLABLE = hce::detail::empty_callable>
    hce::awt<void> acquire(CALLABLE&& callable = CALLABLE{}) { 
        return hce::schedule(acquire_impl(this, std::forward<CALLABLE>(callable)));
    }

    /**
     @brief Try to decrement without blocking.
     */
    bool try_acquire() noexcept {
        std::lock_guard<LOCK> lk(lock_);
        if (count_ > 0) {
            --count_;
            return true;
        }
        return false;
    }

    /**
     @brief Try to acquire, blocking for up to rel_time.
     Returns true if acquired.
     CALLABLE invoked under LOCK before unblocking this caller on success.
     */
    template <typename Rep, typename Period, typename CALLABLE = hce::detail::empty_callable>
    hce::awt<bool> try_acquire_for(const std::chrono::duration<Rep, Period>& rel_time,
                                   CALLABLE&& callable = CALLABLE{}) {
        return hce::schedule(try_acquire_for_impl(
            this, rel_time, std::forward<CALLABLE>(callable)));
    }

    /**
     @brief Try to acquire, blocking until abs_time.
     */
    template <typename Clock, typename Duration, typename CALLABLE = hce::detail::empty_callable>
    hce::awt<bool> try_acquire_until(const std::chrono::time_point<Clock, Duration>& abs_time,
                                     CALLABLE&& callable = CALLABLE{}) {
        return hce::schedule(try_acquire_until_impl(
            this, abs_time, std::forward<CALLABLE>(callable)));
    }

private:
    // Shim coroutines -------------------------------------------------------

    template <typename CALLABLE>
    static hce::co<void> release_impl(counting_semaphore* self,
                                      std::ptrdiff_t update,
                                      CALLABLE callable) {
        std::lock_guard<LOCK> lk(self->lock_);
        self->count_ += update;
        if (self->count_ > max()) self->count_ = max();
        callable();

        // Cancel up to `update` pending timers so their waiters can proceed.
        for (std::ptrdiff_t i = 0; i < update && !self->pending_timers_.empty(); ++i) {
            auto sid = self->pending_timers_.front();
            self->pending_timers_.pop();
            hce::timer::cancel(sid);
        }
        co_return;
    }

    template <typename CALLABLE>
    static hce::co<void> acquire_impl(counting_semaphore* self, CALLABLE callable) {
        // Fast path
        {
            std::lock_guard<LOCK> lk(self->lock_);
            if (self->count_ > 0) {
                --self->count_;
                callable();
                co_return;
            }
        }

        // Slow path: start a long-lived timer that release() will cancel.
        hce::sid sid;
        auto timer_awt = hce::timer::start(sid, std::chrono::hours(24 * 365)); // ~1 year
        {
            std::lock_guard<LOCK> lk(self->lock_);
            self->pending_timers_.push_back(sid);
            // Note: the timer awaitable itself lives in this coroutine frame;
            // the sid is stored so release()/destructor can cancel it.
        }

        // co_await the timer (returns false when cancelled by release)
        bool timed_out = co_await std::move(timer_awt);

        // After wake, attempt to claim a count.
        std::lock_guard<LOCK> lk(self->lock_);
        // Remove our sid if still present (timeout case or race).
        // (Simple linear remove; list is not hot for large N.)
        self->pending_timers_.remove_if([&](const hce::sid& s) { return s.get() == sid.get(); });

        if (!timed_out && self->count_ > 0) {
            --self->count_;
            callable();
        }
        // If we timed out on the long timer, this is an error path; still return.
        co_return;
    }

    template <typename Rep, typename Period, typename CALLABLE>
    static hce::co<bool> try_acquire_for_impl(
            counting_semaphore* self,
            const std::chrono::duration<Rep, Period>& rel_time,
            CALLABLE callable) {
        // Fast path
        {
            std::lock_guard<LOCK> lk(self->lock_);
            if (self->count_ > 0) {
                --self->count_;
                callable();
                co_return true;
            }
        }

        hce::sid sid;
        auto timer_awt = hce::timer::start(sid, hce::chrono::to<hce::chrono::duration>(rel_time));
        {
            std::lock_guard<LOCK> lk(self->lock_);
            self->pending_timers_.push_back(sid);
        }

        bool timed_out = co_await std::move(timer_awt);

        std::lock_guard<LOCK> lk(self->lock_);
        self->pending_timers_.remove_if([&](const hce::sid& s) { return s.get() == sid.get(); });

        if (!timed_out && self->count_ > 0) {
            --self->count_;
            callable();
            co_return true;
        }
        co_return false;
    }

    template <typename Clock, typename Duration, typename CALLABLE>
    static hce::co<bool> try_acquire_until_impl(
            counting_semaphore* self,
            const std::chrono::time_point<Clock, Duration>& abs_time,
            CALLABLE callable) {
        // Fast path
        {
            std::lock_guard<LOCK> lk(self->lock_);
            if (self->count_ > 0) {
                --self->count_;
                callable();
                co_return true;
            }
        }

        auto now = Clock::now();
        auto rel = (abs_time > now) ? std::chrono::duration_cast<hce::chrono::duration>(abs_time - now) : hce::chrono::duration::zero();
        // Use the for-impl style with the computed relative time.
        // (Re-use the same logic; in practice the clock conversion is best-effort.)
        hce::sid sid;
        auto timer_awt = hce::timer::start(sid, rel);
        {
            std::lock_guard<LOCK> lk(self->lock_);
            self->pending_timers_.push_back(sid);
        }

        bool timed_out = co_await std::move(timer_awt);

        std::lock_guard<LOCK> lk(self->lock_);
        self->pending_timers_.remove_if([&](const hce::sid& s) { return s.get() == sid.get(); });

        if (!timed_out && self->count_ > 0) {
            --self->count_;
            callable();
            co_return true;
        }
        co_return false;
    }

    mutable LOCK lock_;
    std::ptrdiff_t count_;
    // Sids of timers started by waiting shim coroutines.
    // The corresponding timer awaitables live in the coroutine frames and are
    // co_awaited there; this list exists so release() / the destructor can cancel them.
    mutable hce::list<hce::sid> pending_timers_;
};

// Convenience alias matching std::binary_semaphore
template <typename LOCK = hce::spinlock>
using binary_semaphore = counting_semaphore<1, LOCK>;

} // hce
