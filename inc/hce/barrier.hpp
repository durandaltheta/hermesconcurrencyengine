#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis
#include <mutex>
#include <limits>
#include <utility>
#include <functional>
#include <vector>

#include "hce/atomic.hpp"
#include "hce/awaitable.hpp"
#include "hce/list.hpp"
#include "hce/coroutine.hpp"
#include "hce/scheduler.hpp"

namespace hce {
namespace detail {
struct empty_callable {
    void operator()() const {}
};
}

/**
 @brief Reusable barrier for coordinating a known number of threads / coroutines across phases.

 Matches the std::barrier API as closely as possible, with these HCE-specific differences:
 - Template parameter LOCK selects the internal synchronization primitive (default hce::spinlock).
 - The completion function is type-erased as std::function<void()> so any callable can be supplied
   without spelling its type. An empty completion is a no-op.
 - arrive / wait / arrive_and_wait / arrive_and_drop take an optional CALLABLE that is invoked
   under the LOCK immediately before waiters are unblocked (or before this caller proceeds).
 - Methods that may block return hce::awt<T> and can be co_awaited.
 - Waiting is implemented by parking the waiter’s awaitable interface in an internal list.
   When a phase completes the lock is released and the parked interfaces are resumed.
   No timers are used.

 @tparam LOCK Lockable type used internally (must provide lock()/unlock()).
 */
template <typename LOCK = hce::spinlock>
struct barrier {
    /**
     @brief Move-only token representing an arrival at a specific phase.
     Obtained from arrive() and later passed to wait().
     */
    struct arrival_token {
        arrival_token() = default;
        arrival_token(const arrival_token&) = delete;
        arrival_token& operator=(const arrival_token&) = delete;
        arrival_token(arrival_token&&) noexcept = default;
        arrival_token& operator=(arrival_token&&) noexcept = default;
        std::size_t phase = 0;
    };

    /**
     @brief Construct a barrier expecting `expected` arrivals per phase.
     @param expected Number of arrivals required to complete a phase (must be > 0).
     @param f Optional completion function invoked exactly once per phase, under the lock,
              after the expected count is reached and before waiters are resumed.
              Defaults to a no-op.
     */
    explicit barrier(std::ptrdiff_t expected, std::function<void()> f = {}) :
        completion_(std::move(f)),
        expected_(expected),
        arrived_(0),
        phase_(0)
    { }

    ~barrier() {
        std::vector<hce::awaitable::interface*> to_wake;
        {
            std::lock_guard<LOCK> lk(lock_);
            while (!parked_.empty()) {
                to_wake.push_back(parked_.front());
                parked_.pop();
            }
        }
        for (auto* w : to_wake) w->resume(nullptr);
    }

    barrier(const barrier&) = delete;
    barrier& operator=(const barrier&) = delete;
    barrier(barrier&&) = delete;
    barrier& operator=(barrier&&) = delete;

    /**
     @brief The maximum value of the expected count.
     */
    static constexpr std::ptrdiff_t max() noexcept {
        return std::numeric_limits<std::ptrdiff_t>::max();
    }

    /**
     @brief Arrive at the barrier (count n arrivals) without waiting.
     If this arrival completes the current phase the completion function is invoked
     and all waiters for the phase are resumed (after the lock is released).
     @param n Number of arrivals to count (default 1).
     @param callable Invoked under the lock immediately before waiters are resumed
                     when this call completes the phase. Defaults to a no-op.
     @return An awaitable that yields an arrival_token for the phase that was arrived at.
             The token can later be passed to wait().
     */
    template <typename CALLABLE = hce::detail::empty_callable>
    hce::awt<arrival_token> arrive(std::ptrdiff_t n = 1, CALLABLE&& callable = CALLABLE{}) {
        arrival_token token;
        std::vector<hce::awaitable::interface*> to_wake;
        {
            std::lock_guard<LOCK> lk(lock_);
            arrived_ += n;
            token.phase = phase_;
            if (arrived_ >= expected_) {
                callable();
                if (completion_) completion_();
                arrived_ = 0;
                ++phase_;
                while (!parked_.empty()) {
                    to_wake.push_back(parked_.front());
                    parked_.pop();
                }
            }
        }
        for (auto* w : to_wake) w->resume(nullptr);
        return hce::awt<arrival_token>(new token_ready(std::move(token)));
    }

    /**
     @brief Wait until the phase identified by the arrival_token has completed.
     If the phase has already completed the call returns a ready awaitable.
     Otherwise the caller is parked until the phase completes.
     @param arrival Token previously obtained from arrive().
     @param callable Invoked under the lock immediately before this caller is unblocked.
                     Defaults to a no-op.
     @return An awaitable that becomes ready when the corresponding phase has completed.
     */
    template <typename CALLABLE = hce::detail::empty_callable>
    hce::awt<void> wait(arrival_token&& arrival, CALLABLE&& callable = CALLABLE{}) const {
        return hce::awt<void>(new wait_awt<std::decay_t<CALLABLE>>(
            const_cast<barrier*>(this), std::move(arrival), std::forward<CALLABLE>(callable)));
    }

    /**
     @brief Arrive and then wait for the current phase to complete.
     Equivalent to arrive() followed by wait() on the resulting token, but performed
     so that the arrival and the decision to wait are consistent under the lock.
     @param callable Invoked under the lock immediately before this caller is unblocked
                     (or before waiters are resumed if this arrival completes the phase).
                     Defaults to a no-op.
     @return An awaitable that becomes ready when the phase has completed.
     */
    template <typename CALLABLE = hce::detail::empty_callable>
    hce::awt<void> arrive_and_wait(CALLABLE&& callable = CALLABLE{}) {
        arrival_token token;
        std::vector<hce::awaitable::interface*> to_wake;
        {
            std::lock_guard<LOCK> lk(lock_);
            arrived_ += 1;
            token.phase = phase_;
            if (arrived_ >= expected_) {
                callable();
                if (completion_) completion_();
                arrived_ = 0;
                ++phase_;
                while (!parked_.empty()) {
                    to_wake.push_back(parked_.front());
                    parked_.pop();
                }
            }
        }
        for (auto* w : to_wake) w->resume(nullptr);
        return wait(std::move(token), std::forward<CALLABLE>(callable));
    }

    /**
     @brief Arrive and permanently remove this participant from future phases.
     Decrements the expected count for all subsequent phases. If the drop causes
     the current phase to complete, the completion function is invoked and waiters
     are resumed.
     @param callable Invoked under the lock before any phase completion / unblocking.
                     Defaults to a no-op.
     @return A ready awaitable.
     */
    template <typename CALLABLE = hce::detail::empty_callable>
    hce::awt<void> arrive_and_drop(CALLABLE&& callable = CALLABLE{}) {
        std::vector<hce::awaitable::interface*> to_wake;
        {
            std::lock_guard<LOCK> lk(lock_);
            if (expected_ > 0) --expected_;
            callable();
            if (arrived_ >= expected_ && expected_ > 0) {
                if (completion_) completion_();
                arrived_ = 0;
                ++phase_;
                while (!parked_.empty()) {
                    to_wake.push_back(parked_.front());
                    parked_.pop();
                }
            }
        }
        for (auto* w : to_wake) w->resume(nullptr);
        return hce::awt<void>(new void_ready);
    }

private:
    struct token_ready :
        hce::awaitable::lockable<hce::lockfree, hce::awt_interface<arrival_token>>
    {
        token_ready(arrival_token&& t) :
            hce::awaitable::lockable<hce::lockfree, hce::awt_interface<arrival_token>>(
                lf_, hce::awaitable::await::policy::defer, hce::awaitable::resume::policy::lock),
            token_(std::move(t)) {}

        bool on_ready() { return true; }
        void on_resume(void*) {}
        arrival_token get_result() { return std::move(token_); }

        hce::lockfree lf_;
        arrival_token token_;
    };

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
    struct wait_awt :
        hce::awaitable::lockable<LOCK, hce::awt_interface<void>>
    {
        wait_awt(barrier* parent, arrival_token&& token, CALLABLE&& c) :
            hce::awaitable::lockable<LOCK, hce::awt_interface<void>>(
                parent->lock_,
                hce::awaitable::await::policy::defer,
                hce::awaitable::resume::policy::lock),
            parent_(parent),
            token_(std::move(token)),
            callable_(std::forward<CALLABLE>(c)) {}

        bool on_ready() {
            if (parent_->phase_ > token_.phase) {
                callable_();
                return true;
            }
            parent_->parked_.push_back(this);
            return false;
        }

        void on_resume(void*) {
            // Called under the lock by resume() (policy::lock).
            callable_();
        }

        barrier* parent_;
        arrival_token token_;
        CALLABLE callable_;
    };

    mutable LOCK lock_;
    std::function<void()> completion_;
    std::ptrdiff_t expected_;
    std::ptrdiff_t arrived_;
    std::size_t phase_;
    mutable hce::list<hce::awaitable::interface*> parked_;
};

} // hce
