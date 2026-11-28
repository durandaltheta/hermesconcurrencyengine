#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis  

#include <stddef.h>
#include "hcec/hcec_scheduler.h"

/// used for threadpool algorithm abstraction
typedef hce_scheduler_t* (*hce_threadpool_algorithm_function_ptr_t)();

/// return the count of threadpool schedulers
size_t hce_threadpool_scheduler_count();

/**
 @param the index of the scheduler 
 @return the scheduler pointer
 */
hce_scheduler_t* hce_threadpool_scheduler(size_t idx);
