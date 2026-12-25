#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 

#include "hce/awaitable.hpp"
#include "hce/blocking.hpp"

namespace hce {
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

} // hce
