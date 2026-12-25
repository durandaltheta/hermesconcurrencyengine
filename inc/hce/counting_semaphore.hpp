#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 

#include <chrono>
#include <cstddef>
#include <mutex>
#include <limits>
#include <utility>
#include <vector>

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
 - Untimed waiting is implemented by parking the waiter’s awaitable interface in an internal list.
   When release() makes a count available the lock is released and the parked interfaces are resumed.
   No timers are used for the untimed path.
 - Timed waiting uses the timer service. Registration of the timer sid is performed under the lock
   with a re-check of the count so that a concurrent release cannot be lost.

 @tparam least_max_value The least maximum value of the counter.
 @tparam LOCK Internal lockable.
 */
template <std::ptrdiff_t least_max_value = std::numeric_limits<std::ptrdiff_t>::max(), 
          typename LOCK = hce::spinlock>
struct counting_semaphore {
    explicit counting_semaphore(std::ptrdiff_t desired) : count_(desired) { }

    ~counting_semaphore() {
        std::vector<hce::awaitable::interface*> to_wake;
        {
            std::lock_guard<LOCK> lk(lock_);
            while (!parked_.empty()) {
                to_wake.push_back(parked_.front());
                parked_.pop();
            }
            while (!pending_timers_.empty()) {
                auto sid = pending_timers_.front();
                pending_timers_.pop();
                hce::timer::cancel(sid);
            }
        }
        for (auto* w : to_wake) w->resume(nullptr);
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
     Untimed waiters are resumed directly; timed waiters are woken by cancelling their timers.
     */
    template <typename CALLABLE = hce::detail::empty_callable>
    hce::awt<void> release(std::ptrdiff_t update = 1, CALLABLE&& callable = CALLABLE{}) {
        std::vector<hce::awaitable::interface*> to_wake;
        std::vector<hce::sid> to_cancel;
        {
            std::lock_guard<LOCK> lk(lock_);
            count_ += update;
            if (count_ > max()) count_ = max();
            callable();

            std::ptrdiff_t remaining = update;
            while (remaining > 0 && !parked_.empty()) {
                to_wake.push_back(parked_.front());
                parked_.pop();
                --remaining;
            }
            while (remaining > 0 && !pending_timers_.empty()) {
                to_cancel.push_back(pending_timers_.front());
                pending_timers_.pop();
                --remaining;
            }
        }
        for (auto* w : to_wake) w->resume(nullptr);
        for (auto& sid : to_cancel) hce::timer::cancel(sid);
        return hce::awt<void>(new void_ready);
    }

    /**
     @brief Decrement the counter or block until it can.
     CALLABLE is invoked under LOCK immediately before this caller is unblocked.
     Implemented by parking the awaitable interface (no timer).
     */
    template <typename CALLABLE = hce::detail::empty_callable>
    hce::awt<void> acquire(CALLABLE&& callable = CALLABLE{}) { 
        return hce::awt<void>(new acquire_awt<std::decay_t<CALLABLE>>(
            this, std::forward<CALLABLE>(callable)));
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
    struct void_ready :
        hce::awaitable::lockable<hce::lockfree, hce::awt_interface<void>>
    {
        void_ready() :
            hce::awaitable::lockable<hce::lockfree, hce::awt_interface<void>>(
                lf_, hce::awaitable::await::policy::defer, hce::awaitable::resume::policy::lock) {}

        bool on_ready() { return true; }
        void on_resume(void*) {}

        hce::lockfree lf_;
    };

    template <typename CALLABLE>
    struct acquire_awt :
        hce::awaitable::lockable<LOCK, hce::awt_interface<void>>
    {
        acquire_awt(counting_semaphore* parent, CALLABLE callable) :
            hce::awaitable::lockable<LOCK, hce::awt_interface<void>>(
                parent->lock_,
                hce::awaitable::await::policy::defer,
                hce::awaitable::resume::policy::lock),
            parent_(parent),
            callable_(std::move(callable)) {}

        bool on_ready() {
            if (parent_->count_ > 0) {
                --parent_->count_;
                callable_();
                return true;
            }
            parent_->parked_.push_back(this);
            return false;
        }

        void on_resume(void*) {
            // Resumed by release() (or destructor). Claim if a count is available.
            if (parent_->count_ > 0) {
                --parent_->count_;
                callable_();
            }
        }

        counting_semaphore* parent_;
        CALLABLE callable_;
    };

    // Timed shims (race-free: re-check under lock when registering the timer)
    template <typename Rep, typename Period, typename CALLABLE>
    static hce::co<bool> try_acquire_for_impl(
            counting_semaphore* self,
            const std::chrono::duration<Rep, Period>& rel_time,
            CALLABLE callable) {
        hce::sid sid;
        auto timer_awt = hce::timer::start(sid, hce::chrono::to<hce::chrono::duration>(rel_time));
        {
            std::lock_guard<LOCK> lk(self->lock_);
            if (self->count_ > 0) {
                --self->count_;
                callable();
                hce::timer::cancel(sid);
                co_return true;
            }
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
        auto now = Clock::now();
        auto rel = (abs_time > now)
            ? std::chrono::duration_cast<hce::chrono::duration>(abs_time - now)
            : hce::chrono::duration::zero();

        hce::sid sid;
        auto timer_awt = hce::timer::start(sid, rel);
        {
            std::lock_guard<LOCK> lk(self->lock_);
            if (self->count_ > 0) {
                --self->count_;
                callable();
                hce::timer::cancel(sid);
                co_return true;
            }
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
    // Untimed waiters (parked awaitable interfaces).
    mutable hce::list<hce::awaitable::interface*> parked_;
    // Timed waiters (timer sids that release()/destructor will cancel).
    mutable hce::list<hce::sid> pending_timers_;
};

// Convenience alias matching std::binary_semaphore
template <typename LOCK = hce::spinlock>
using binary_semaphore = counting_semaphore<1, LOCK>;

} // hce
