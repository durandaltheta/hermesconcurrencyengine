#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 

#include <cstddef>

#include "hce/scheduler/config.hpp"
#include "hce/scheduler.hpp"

namespace hce {
namespace config {
namespace threadpool {

/**
 0: attempt to match scheduler count to the count of runtime detected CPU cores
 n: launch n-1 additional schedulers (the first index is always the global scheduler)

 The actual count of schedulers in the threadpool is guaranteed to be >=1.

 @return the configured scheduler count for this threadpool
 */
size_t count();

/**
 @brief provide the default threadpool scheduler configuration

 Similar to `hce::config::global_config()` but used for any 
 `scheduler`s spawned for the threadpool. This method's implementation can be 
 overridden by a user definition of global method 
 `hce::config::threadpool_config() at library compile time if compiler 
 define `HCECUSTOMCONFIG` is provided, otherwise a default implementation is 
 used.

 @return a copy of the global configuration 
 */
hce::config::scheduler::config config();

struct algorithm_t {
    using init_function_ptr = void (*)();
    using destroy_function_ptr = void (*)();

    // Define a function pointer type that matches your function pointer
    using algorithm_function_ptr = hce::scheduler& (*)();

    /// initialization function called by hce::threadpool::threadpool()
    init_function_ptr init = nullptr;

    /// destruction function called by hce::threadpool::~threadpool()
    destroy_function_ptr destroy = nullptr;

    /// the algorithm which selects the scheduler returned by 
    /// `hce::threadpool::algorithm()`
    algorithm_function_ptr algorithm = nullptr;

    struct audit_t {
        // define a audit callback that is called 
        using function_ptr = void (*)();


        /// the audit function to be called by `hce::threadpool::algorithm()`
        function_ptr func = nullptr;

        /**
         The count of `hce::threadpool::algorithm()` calls per-thread between 
         when audit() will be called.

         If 0, audit() will never be called on `hce::threadpool::algorithm()`.
         */
        size_t schedule_interval = 0;

        /**
         The interval of milliseconds between when audit() will be called 

         If 0, audit() will never be called on a duration interval.
         */
        size_t millisecond_interval = 0;

    };

    audit_t audit;
};

/// return the default algorithm_t configuration
algorithm_t algorithm();

/// return the default algorithm disagreement neutral (dead band) threshold
size_t default_algorithm_disagreement_dead_band_threshold();

/// return the default algorithm disagreement threshold
size_t default_algorithm_disagreement_threshold();

/// return the default algorithm disagreement maximum
size_t default_algorithm_disagreement_max();

} // threadpool
} // config
} // hce
