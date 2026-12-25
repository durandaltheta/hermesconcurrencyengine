#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 
#include <mutex>
#include <limits>
#include <utility>
#include <functional>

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
 @brief Reusable barrier for coordinating a known number of threads / coroutines across phases.

 Matches std::barrier API as closely as possible, but:
 - First template parameter is the internal LOCK (default hce::spinlock).
 - CompletionFunction is the second template parameter (same role as in std::barrier).
 - arrive / wait / arrive_and_wait / arrive_and_drop take an optional CALLABLE invoked under LOCK
   before unblocking waiters (or before completing the phase).
 - Blocking methods return hce::awt<T>.
 - Waiting operations are implemented via shim coroutines scheduled with hce::schedule().
   The shim starts a timer, stores its sid in a private list (for cancellation), registers
   state, co_awaits the timer awaitable, then inspects state to produce the result.

 @tparam LOCK Internal lockable.
 @tparam CompletionFunction Callable invoked once per phase when the expected count is reached.
 */
template <typename LOCK = hce::spinlock>
struct barrier {
    struct arrival_token {
        arrival_token() = default;
        arrival_token(const arrival_token&) = delete;
        arrival_token& operator=(const arrival_token&) = delete;
        arrival_token(arrival_token&&) noexcept = default;
        arrival_token& operator=(arrival_token&&) noexcept = default;
        std::size_t phase = 0;
    };

    explicit barrier(std::ptrdiff_t expected, std::function<void()> f = {}) :
        completion_(std::move(f)),
        expected_(expected),
        arrived_(0),
        phase_(0)
    { }

    ~barrier() {
        std::lock_guard<LOCK> lk(lock_);
        while (!pending_timers_.empty()) {
            auto sid = pending_timers_.front();
            pending_timers_.pop();
            hce::timer::cancel(sid);
        }
    }

    barrier(const barrier&) = delete;
    barrier& operator=(const barrier&) = delete;
    barrier(barrier&&) = delete;
    barrier& operator=(barrier&&) = delete;

    static constexpr std::ptrdiff_t max() noexcept { 
        return std::numeric_limits<std::ptrdiff_t>::max();
    }

    /**
     @brief Arrive at the barrier (decrement expected count by n) without waiting.
     Returns an arrival_token that can later be passed to wait().
     CALLABLE is invoked under LOCK before any phase completion / unblocking.
     */
    template <typename CALLABLE = hce::detail::empty_callable>
    hce::awt<arrival_token> arrive(std::ptrdiff_t n = 1, CALLABLE&& callable = CALLABLE{}) {
        return hce::schedule(arrive_impl(this, n, std::forward<CALLABLE>(callable)));
    }

    /**
     @brief Wait for the phase corresponding to the given arrival_token to complete.
     CALLABLE is invoked under LOCK immediately before this caller is unblocked.
     */
    template <typename CALLABLE = hce::detail::empty_callable>
    hce::awt<void> wait(arrival_token&& arrival, CALLABLE&& callable = CALLABLE{}) const {
        return hce::schedule(wait_impl(const_cast<barrier*>(this), std::move(arrival), std::forward<CALLABLE>(callable)));
    }

    /**
     @brief Arrive and wait for the current phase to complete.
     */
    template <typename CALLABLE = hce::detail::empty_callable>
    hce::awt<void> arrive_and_wait(CALLABLE&& callable = CALLABLE{}) {
        return hce::schedule(arrive_and_wait_impl(this, std::forward<CALLABLE>(callable)));
    }

    /**
     @brief Arrive and permanently drop this participant from future phases.
     CALLABLE invoked under LOCK before unblocking / phase completion.
     */
    template <typename CALLABLE = hce::detail::empty_callable>
    hce::awt<void> arrive_and_drop(CALLABLE&& callable = CALLABLE{}) {
        return hce::schedule(arrive_and_drop_impl(this, std::forward<CALLABLE>(callable)));
    }

private:
    template <typename CALLABLE>
    static hce::co<arrival_token> arrive_impl(barrier* self, std::ptrdiff_t n, CALLABLE callable) {
        arrival_token token;
        {
            std::lock_guard<LOCK> lk(self->lock_);
            self->arrived_ += n;
            token.phase = self->phase_;
            if (self->arrived_ >= self->expected_) {
                callable();
                if (self->completion_) self->completion_();
                self->arrived_ = 0;
                ++self->phase_;
                // Cancel all pending waiters for this phase
                while (!self->pending_timers_.empty()) {
                    auto sid = self->pending_timers_.front();
                    self->pending_timers_.pop();
                    hce::timer::cancel(sid);
                }
            }
        }
        co_return token;
    }

    template <typename CALLABLE>
    static hce::co<void> wait_impl(barrier* self, arrival_token token, CALLABLE callable) {
        {
            std::lock_guard<LOCK> lk(self->lock_);
            if (self->phase_ > token.phase) {
                callable();
                co_return;
            }
        }

        hce::sid sid;
        auto timer_awt = hce::timer::start(sid, std::chrono::hours(24 * 365));
        {
            std::lock_guard<LOCK> lk(self->lock_);
            self->pending_timers_.push_back(sid);
        }

        bool timed_out = co_await std::move(timer_awt);

        std::lock_guard<LOCK> lk(self->lock_);
        self->pending_timers_.remove_if([&](const hce::sid& s) { return s.get() == sid.get(); });

        if (!timed_out) {
            callable();
        }
        co_return;
    }

    template <typename CALLABLE>
    static hce::co<void> arrive_and_wait_impl(barrier* self, CALLABLE callable) {
        arrival_token token = co_await self->arrive(1);
        co_await self->wait(std::move(token), std::move(callable));
        co_return;
    }

    template <typename CALLABLE>
    static hce::co<void> arrive_and_drop_impl(barrier* self, CALLABLE callable) {
        {
            std::lock_guard<LOCK> lk(self->lock_);
            if (self->expected_ > 0) --self->expected_;
            callable();
            if (self->arrived_ >= self->expected_ && self->expected_ > 0) {
                if (self->completion_) self->completion_();
                self->arrived_ = 0;
                ++self->phase_;
                while (!self->pending_timers_.empty()) {
                    auto sid = self->pending_timers_.front();
                    self->pending_timers_.pop();
                    hce::timer::cancel(sid);
                }
            }
        }
        co_return;
    }

    mutable LOCK lock_;
    std::function<void()> completion_;
    std::ptrdiff_t expected_;
    std::ptrdiff_t arrived_;
    std::size_t phase_;
    mutable hce::list<hce::sid> pending_timers_;
};

} // hce
