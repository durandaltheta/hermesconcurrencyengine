#include "hcec/hcec_threadpool.h"
#include "hce/threadpool.hpp"

size_t hce_threadpool_scheduler_count() {
    return hce::service<hce::threadpool>::get().schedulers().size();
}

hce_scheduler_t* hce_threadpool_scheduler(size_t idx) {
    return (hce_scheduler_t*)
        hce::service<hce::threadpool>::get().schedulers()[idx].get();
}
