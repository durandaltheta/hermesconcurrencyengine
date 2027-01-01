#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis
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

namespace hce {

/**
 @brief Single-use downward counter for coordinating coroutines / threads.

 Matches the std::latch API as closely as possible, with these HCE-specific differences:
 - Template parameter LOCK selects the internal synchronization primitive (default hce::spinlock).
 - Methods that may block return hce::awt<T> and can be co_awaited.
 - Waiting is implemented by parking the waiter’s awaitable interface in an internal list.
   When the counter reaches zero the lock is released and the parked interfaces are resumed.
 - There is no per-call CALLABLE; the only synchronization point is the counter reaching zero.

 @tparam LOCK Lockable type used internally (must provide lock()/unlock()).
 */
template <typename LOCK = hce::spinlock>
struct latch {
    /**
     @brief Construct a latch with the given expected count.
     @param expected Initial value of the counter (must be >= 0).
     */
    explicit latch(std::ptrdiff_t expected) :
        counter_(expected)
    { }

    ~latch() {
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

    latch(const latch&) = delete;
    latch& operator=(const latch&) = delete;
    latch(latch&&) = delete;
    latch& operator=(latch&&) = delete;

    /**
     @brief The maximum value of the counter.
     */
    static constexpr std::ptrdiff_t max() noexcept {
        return std::numeric_limits<std::ptrdiff_t>::max();
    }

    /**
     @brief Decrement the counter by n.
     If the counter reaches zero, all waiters are resumed (after the lock is released).
     @param n Amount to subtract (default 1). Behavior is undefined if n is larger than the current counter.
     @return A ready awaitable.
     */
    hce::awt<void> count_down(std::ptrdiff_t n = 1) {
        std::vector<hce::awaitable::interface*> to_wake;
        {
            std::lock_guard<LOCK> lk(lock_);
            if (counter_ > 0) {
                counter_ -= n;
                if (counter_ < 0) counter_ = 0;
                if (counter_ == 0) {
                    while (!parked_.empty()) {
                        to_wake.push_back(parked_.front());
                        parked_.pop();
                    }
                }
            }
        }
        for (auto* w : to_wake) w->resume(nullptr);
        return hce::awt<void>(new void_ready);
    }

    /**
     @brief Non-blocking check whether the counter is zero.
     @return true if the counter has reached zero, false otherwise.
     */
    bool try_wait() const noexcept {
        std::lock_guard<LOCK> lk(lock_);
        return counter_ == 0;
    }

    /**
     @brief Block until the counter is zero.
     If the counter is already zero the returned awaitable is ready immediately.
     @return An awaitable that becomes ready when the counter reaches zero.
     */
    hce::awt<void> wait() const {
        return hce::awt<void>(new wait_awt(const_cast<latch*>(this)));
    }

    /**
     @brief Equivalent to count_down(n) followed by wait().
     The count-down is performed directly (no intermediate awaitable is created)
     so the returned awaitable is the only one the caller must co_await.
     @param n Amount to subtract before waiting (default 1).
     @return An awaitable that becomes ready when the counter reaches zero.
     */
    hce::awt<void> arrive_and_wait(std::ptrdiff_t n = 1) {
        std::vector<hce::awaitable::interface*> to_wake;
        {
            std::lock_guard<LOCK> lk(lock_);
            if (counter_ > 0) {
                counter_ -= n;
                if (counter_ < 0) counter_ = 0;
                if (counter_ == 0) {
                    while (!parked_.empty()) {
                        to_wake.push_back(parked_.front());
                        parked_.pop();
                    }
                }
            }
        }
        for (auto* w : to_wake) w->resume(nullptr);
        return wait();
    }

private:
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
        explicit wait_awt(latch* parent) :
            hce::awaitable::lockable<LOCK, hce::awt_interface<void>>(
                parent->lock_,
                hce::awaitable::await::policy::defer,
                hce::awaitable::resume::policy::lock),
            parent_(parent) 
        {
            this->set_on_destroy(*this);
            this->set_on_ready(&wait_awt::on_ready_impl);
        }

        static bool on_ready_impl(void* v) {
            auto self = (wait_awt*)v;
            if (self->parent_->counter_ == 0) {
                return true;
            }
            self->parent_->parked_.push_back(self);
            return false;
        }

        latch* parent_;
    };

    mutable LOCK lock_;
    std::ptrdiff_t counter_;
    mutable hce::list<hce::awaitable::interface*> parked_;
};

} // hce
