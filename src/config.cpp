//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 
/*
 This file contains the various `hce::config::` implementations necessary for 
 setting runtime framework values. 

 They are typically accessors to the `hce::lifecycle::config` objects returned 
 from a runtime call to `hce::service<hce::lifecycle>::get().get_config().SPECIFICDOMAIN::get()`. Said 
 objects are declared after other objects in the framework, because the 
 `hce::lifecycle` manages the memory for all services and singletons in this 
 framework. Therefore these functions are declared early for each feature to be 
 able to indirectly access what they need to configure themselves.
 */
#include <cstring>
#include <bit>
#include <memory>
#include <vector>
#include <stdexcept>

#include "hce/utility.hpp"
#include "hce/chrono.hpp"
#include "hce/thread.hpp"
#include "hce/memory.hpp"
#include "hce/scheduler/config.hpp"
#include "hce/threadpool/config.hpp"
#include "hce/blocking/config.hpp"
#include "hce/timer/config.hpp"
#include "hce/timer.hpp"
#include "hce/network/config.hpp"
#include "hce/thread_key_map.hpp"
#include "hce/lifecycle.hpp"

size_t hce::config::pool_allocator::default_block_limit() {
    return hce::service<hce::lifecycle>::get().get_config().alloc.pool_allocator_default_block_limit;
}

uint8_t hce::config::scheduler::policy::priority() const noexcept {
    return flags & PRIORITY_MASK;
}

void hce::config::scheduler::policy::priority(uint8_t p) noexcept {
    flags = (flags & FRONT_BIT) | (p & PRIORITY_MASK);
}

hce::config::scheduler::policy::operation_e 
hce::config::scheduler::policy::operation() const noexcept {
    return (flags & FRONT_BIT) ? operation_e::front : operation_e::back;
}

void hce::config::scheduler::policy::operation(
        hce::config::scheduler::policy::operation_e op) noexcept {
    if(op == operation_e::front) {
        flags |= FRONT_BIT;
    } else {
        flags &= ~FRONT_BIT;
    }
}

hce::config::scheduler::config hce::config::scheduler::global::config() {
    return hce::service<hce::lifecycle>::get().get_config().sch.global_config;
}

size_t hce::config::threadpool::count() {
    return hce::service<hce::lifecycle>::get().get_config().tp.count;
}

hce::config::scheduler::config hce::config::threadpool::config() {
    return hce::service<hce::lifecycle>::get().get_config().tp.worker_config;
}

hce::config::threadpool::algorithm_function_ptr hce::config::threadpool::algorithm() {
    return hce::service<hce::lifecycle>::get().get_config().tp.algorithm;
}

size_t hce::config::blocking::reusable_block_worker_cache_size() {
    return hce::service<hce::lifecycle>::get().get_config().blk.reusable_block_worker_cache_size;
}

int hce::config::timer::thread_priority() {
    return hce::service<hce::lifecycle>::get().get_config().tmr.priority;
}

hce::chrono::duration hce::config::timer::busy_wait_threshold() {
    return 
        std::chrono::microseconds(
            hce::service<hce::lifecycle>::get().get_config().tmr.busy_wait_threshold);
}

hce::chrono::duration hce::config::timer::early_wakeup_threshold() {
    return 
        std::chrono::microseconds(
            hce::service<hce::lifecycle>::get().get_config().tmr.early_wakeup_threshold);
}

hce::chrono::duration hce::config::timer::early_wakeup_long_threshold() {
    return 
        std::chrono::microseconds(
            hce::service<hce::lifecycle>::get().get_config().tmr.early_wakeup_long_threshold);
}

hce::config::timer::algorithm_function_ptr hce::config::timer::timeout_algorithm() {
    return &(hce::timer::default_timeout_algorithm);
}

size_t hce::config::network::thread_count() {
    return hce::service<hce::lifecycle>::get().get_config().net.thread_count;
}
