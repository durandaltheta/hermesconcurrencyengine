#include <memory>

#include "hcec/hcec.h"
#include "hce/utility/defines.hpp"
#include "hce/logging.hpp"
#include "hce/core.hpp"
#include "hce/owner.hpp"
#include "hce/module.hpp"

// called once at process start
struct hce_log_initializer {
    hce_log_initializer() {
        int loglevel = HCELOGLEVEL;
        std::stringstream ss;
        ss << "-v" << loglevel;
        std::string process("hce");
        std::string verbosity = ss.str();

        // Create raw char pointers for argc/argv
        const char* argv[] = {process.c_str(), verbosity.c_str(), nullptr};
        int argc = 2; // Number of actual arguments (excluding the nullptr)

        loguru::Options opt;
        opt.main_thread_name = nullptr;
        opt.signal_options = loguru::SignalOptions::none();
        loguru::init(argc, const_cast<char**>(argv), opt);
    }
} g_hce_log_initializer; 

int hce_default_log_level() { return HCELOGLEVEL; }

void hce_lifecycle_config_initialize(hce_lifecycle_config_t* cfg) {
    if(!cfg) { return; }
    auto& c = *cfg;

    // log
    {
        c.log.loglevel = hce_default_log_level();
    }

    // allocator 
    {
        c.alloc.pool_allocator_default_block_limit =
            HCEPOOLALLOCATORDEFAULTBLOCKLIMIT;
    }

    // scheduler 
    {
        hce_scheduler_config_initialize(&(c.sch.global_config));
        c.sch.global_config.loglevel = hce_default_log_level();
        c.sch.global_config.reusable_coroutine_handle_limit =
            HCEREUSABLECOROUTINEHANDLEGLOBALSCHEDULERLIMIT;
    }

    // threadpool 
    {
        c.tp.count = HCETHREADPOOLSCHEDULERCOUNT;
        hce_scheduler_config_initialize(&(c.tp.worker_config));
        c.tp.worker_config.loglevel = hce_default_log_level();
        c.tp.worker_config.reusable_coroutine_handle_limit =
            HCEREUSABLECOROUTINEHANDLETHREADPOOLLIMIT;
        c.tp.algorithm = &(hce::threadpool::lightest);
    }

    // blocking 
    {
        c.blk.reusable_block_worker_cache_size =
            HCEREUSABLEBLOCKWORKERCACHESIZE;
    }

    // timer
    {
        c.tmr.priority = []() -> int {
#ifdef _WIN32
                return THREAD_PRIORITY_ABOVE_NORMAL;
#elif defined(_POSIX_VERSION)
                // Calculate the priority range
                int min_priority = sched_get_priority_min(SCHED_OTHER);
                int max_priority = sched_get_priority_max(SCHED_OTHER);

                // Calculate an intelligent high priority (somewhere near the maximum), 
                // 80% of max priority
                return min_priority + (max_priority - min_priority) * 0.8;  
#else 
                return 0;
#endif 
        }();

        c.tmr.busy_wait_threshold =
                HCETIMERBUSYWAITMICROSECONDTHRESHOLD;
        c.tmr.early_wakeup_threshold = 
                HCETIMEREARLYWAKEUPMICROSECONDTHRESHOLD;
        c.tmr.early_wakeup_long_threshold = 
                HCETIMEREARLYWAKEUPMICROSECONDLONGTHRESHOLD;
    }

    // network
    {
        c.tmr.thread_count = 1;
    }
}

hce_lifecycle_t* hce_lifecycle_initialize(hce_lifecycle_config_t* cfg) {
    return cfg 
        ? hce::lifecycle::initialize(*cfg).release()
        : hce::lifecycle::initialize().release();
}

void hce_lifecycle_destroy(hce_lifecycle_t* lifecycle) { 
    std::unique_ptr<hce::lifecycle> lf((hce::lifecycle*)v);
}

hce_scheduler_t* hce_global_scheduler() {
    return (hce_scheduler_t*)
        &(hce::service<hce::scheduler::global>::get().get_scheduler());
}

void* hce_module_import(const char* filepath, void* context, hce_scheduler_t* sch) {
    return (void*)
        (hce::module::import(
            filepath, 
            context, 
            *((hce::scheduler*)sch)).release();
}

void* hce_module_import(const char* filepath, void* context) {
    return hce_module_import(filepath, context, hce_global_scheduler());
}

int hce_module_join(void* await) {
    return (int)hce::awt<int>((hce::awt<int>::interface*)await);
}
