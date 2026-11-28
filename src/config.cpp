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
#include <cstring>

#include "hcec/hcec.h"
#include "hce/utility.hpp"
#include "hce/logging.hpp"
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

int hce::config::logging::default_log_level() { 
    return hce_default_log_level(); 
}

hce::config::scheduler::config::config() {
    hce_scheduler_config_initialize(this);
}

hce::config::scheduler::config::config(const hce_scheduler_config_t& rhs) {
    std::memcpy((hce_scheduler_config_t*)this, rhs, sizeof(hce_scheduler_config_t));
}

size_t hce::config::pool_allocator::default_block_limit() {
    return hce::service<hce::lifecycle>::get().get_config().alloc.pool_allocator_default_block_limit;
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
