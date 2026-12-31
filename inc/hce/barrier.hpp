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

/**
 @brief Reusable barrier for coordinating a known number of threads / coroutines across phases.

 Matches the std::barrier API as closely as possible, with these HCE-specific differences:
 - Template parameter LOCK selects the internal synchronization primitive (default hce::spinlock).
 - The completion function is type-erased as std::function<void()> so any callable can be supplied
   without spelling its type. An empty completion is a no-op.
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
     @return An awaitable that yields an arrival_token for the phase that was arrived at.
             The token can later be passed to wait().
     */
    hce::awt<arrival_token> arrive(std::ptrdiff_t n = 1) {
        arrival_token token;
        std::vector<hce::awaitable::interface*> to_wake;
        {
            std::lock_guard<LOCK> lk(lock_);
            arrived_ += n;
            token.phase = phase_;
            if (arrived_ >= expected_) {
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
     @return An awaitable that becomes ready when the corresponding phase has completed.
     */
    hce::awt<void> wait(arrival_token&& arrival) const {
        return hce::awt<void>(new wait_awt(
            const_cast<barrier*>(this), std::move(arrival)));
    }

    /**
     @brief Arrive and then wait for the current phase to complete.
     Equivalent to arrive() followed by wait() on the resulting token, but performed
     so that the arrival and the decision to wait are consistent under the lock.
     @return An awaitable that becomes ready when the phase has completed.
     */
    hce::awt<void> arrive_and_wait() {
        arrival_token token;
        std::vector<hce::awaitable::interface*> to_wake;
        {
            std::lock_guard<LOCK> lk(lock_);
            arrived_ += 1;
            token.phase = phase_;
            if (arrived_ >= expected_) {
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
        return wait(std::move(token));
    }

    /**
     @brief Arrive and permanently remove this participant from future phases.
     Decrements the expected count for all subsequent phases. If the drop causes
     the current phase to complete, the completion function is invoked and waiters
     are resumed.
     @return A ready awaitable.
     */
    hce::awt<void> arrive_and_drop() {
        std::vector<hce::awaitable::interface*> to_wake;
        {
            std::lock_guard<LOCK> lk(lock_);
            if (expected_ > 0) --expected_;
            if (arrived_ >= expected_) {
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
            token_(std::move(t)) 
        {
            this->set_on_destroy(*this);
            this->set_get_result(&token_ready::get_result_impl);
        }

        static arrival_token get_result_impl(void* v) { 
            auto self = (token_ready*)v;
            return std::move(self->token_); 
        }

        hce::lockfree lf_;
        arrival_token token_;
    };

    struct void_ready :
        hce::awaitable::lockable<hce::lockfree, hce::awt_interface<void>>
    {
        void_ready() :
            hce::awaitable::lockable<hce::lockfree, hce::awt_interface<void>>(
                lf_, hce::awaitable::await::policy::defer, hce::awaitable::resume::policy::lock) {
            this->set_on_destroy(*this);
        }

        hce::lockfree lf_;
    };

    struct wait_awt :
        hce::awaitable::lockable<LOCK, hce::awt_interface<void>>
    {
        wait_awt(barrier* parent, arrival_token&& token) :
            hce::awaitable::lockable<LOCK, hce::awt_interface<void>>(
                parent->lock_,
                hce::awaitable::await::policy::defer,
                hce::awaitable::resume::policy::lock),
            parent_(parent),
            token_(std::move(token)) 
        {
            this->set_on_destroy(*this);
            this->set_on_ready(&wait_awt::on_ready_impl);
        }

        static bool on_ready_impl(void* v) {
            auto self = (wait_awt*)v;
            if (self->parent_->phase_ > self->token_.phase) {
                return true;
            }
            self->parent_->parked_.push_back(self);
            return false;
        }

        barrier* parent_;
        arrival_token token_;
    };

    mutable LOCK lock_;
    std::function<void()> completion_;
    std::ptrdiff_t expected_;
    std::ptrdiff_t arrived_;
    std::size_t phase_;
    mutable hce::list<hce::awaitable::interface*> parked_;
};

} // hce
