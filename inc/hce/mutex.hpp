#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 
#include <mutex>

#include "hce/atomic.hpp"
#include "hce/coroutine.hpp"
#include "hce/awaitable.hpp"
#include "hce/scheduler.hpp"
#include "hce/blocking.hpp"

namespace hce {
namespace mutex {

template <typename LOCKABLE>
hce::awt<void> lock(LOCKABLE& l);

}

namespace detail {
namespace mutex {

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

} // mutex
} // detail

namespace mutex {

/**
 @brief a simple way to acquire any atomic lockable object 

 Works with std::mutex
 */
template <typename LOCKABLE>
hce::awt<void> lock(LOCKABLE& l) {
    return l.try_lock()
        ? hce::awt<void>(new hce::detail::mutex::done)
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
    return hce::schedule(hce::detail::mutex::construct_unique_lock(&ul, &l));
}

template <typename UNIQUE_LOCKABLE>
hce::awt<void> lock(UNIQUE_LOCKABLE& ul) {
    return ul.try_lock()
        ? hce::awt<void>(new hce::detail::mutex::done)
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
} // hce
