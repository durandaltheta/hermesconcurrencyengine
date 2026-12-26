//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 
#include <sstream>
#include <mutex>

#include "hce/atomic.hpp"
#include "hce/defines.hpp"
#include "hce/timer.hpp"
#include "hce/threadpool.hpp"
#include "hce/logging.hpp"
#include "hce/lifecycle.hpp"

namespace { // anonymous

struct balance;

balance* g_balance = nullptr;

struct balance {
    /*
     A thread_local index is used to determine which scheduler to check first 
     during scheduler() selection. This value rotates through available indexes 
     to limit lock contention on workers earlier in the vector of schedulers, 
     distributing contention amongst all worker threads.

     A thread_local rotatable start index is used as a "best effort" mechanism 
     to eliminate the need for a global lock or global atomic value (which would 
     become a new bottleneck for lock contention). It is assumed that any lock 
     contention caused by the same worker accidentally being accessed from
     different threads will normalize over time while simultaneously preventing 
     a bottleneck in scenarios with *many* worker threads executing in parallel.
     */
    static size_t& tl_rotatable_start_index() {
        thread_local size_t index = 0;
        return index;
    }

    static void init() {
        static balance b;
        g_balance = &b;
        g_balance->algorithm_disagreement_dead_band_threshold =
            hce::config::threadpool::default_algorithm_disagreement_dead_band_threshold();
        g_balance->algorithm_disagreement_threshold =
            hce::config::threadpool::default_algorithm_disagreement_threshold();
        g_balance->algorithm_disagreement_max =
            hce::config::threadpool::default_algorithm_disagreement_max();
    }

    static void destroy() {
    }

    static hce::scheduler& algorithm() {
        auto& bal = *g_balance;

        if(bal.use_simple) {
            return hce::threadpool::simple_balance(bal.tl_rotatable_start_index());
        } else {
            return hce::threadpool::lightest(bal.tl_rotatable_start_index());
        }
    }

    static void audit() {
        auto& bal = *g_balance;

        // copy the current thread's start index without mutating it
        size_t idx = bal.tl_rotatable_start_index();
        size_t idx2 = idx;

        // find what the algorithms return
        auto sch1 = &hce::threadpool::simple_balance(idx);
        auto sch2 = &hce::threadpool::lightest(idx2);

        if(sch1 == sch2) {
            if(bal.algorithm_disagreement > 0) {
                --bal.algorithm_disagreement;
            }
        } else { 
            if(bal.algorithm_disagreement < bal.algorithm_disagreement_max) {
                ++bal.algorithm_disagreement;
            }
        }

        if(bal.algorithm_disagreement < bal.algorithm_disagreement_dead_band_threshold) {
            bal.use_simple = true;
        } else if(bal.algorithm_disagreement >= bal.algorithm_disagreement_threshold) {
            bal.use_simple = false;
        }
    }

    using selected_algorithm_t = hce::scheduler& (*)(size_t&);

    size_t algorithm_disagreement_dead_band_threshold = 0;
    size_t algorithm_disagreement_threshold = 0;
    size_t algorithm_disagreement_max = 0;
    size_t algorithm_disagreement = 0;
    
    // Should be threadsafe to read/write without atomics (as in, will not 
    // crash the program). Although it will be a *race*, that doesn't matter 
    // much. As long as it doesn't crash it should be fine because it only has 
    // to be 99.99% accurate on read/write.
    bool use_simple = false; 
};

} // anonymous

std::string hce::threadpool::info_name() { 
    return "hce::threadpool"; 
}

std::string hce::threadpool::name() const { return threadpool::info_name(); }

std::string hce::threadpool::content() const {
    std::stringstream ss;
    auto it = schedulers_.cbegin();
    auto end = schedulers_.cend();

    ss << **it;
    ++it;

    while(it!=end) {
        ss << ", " << **it;
        ++it;
    }

    return ss.str(); 
}

const std::vector<std::shared_ptr<hce::scheduler>>& hce::threadpool::schedulers() const {
    return schedulers_;
}
    
hce::config::threadpool::algorithm_t hce::threadpool::default_algorithm() {
    hce::config::threadpool::algorithm_t alg;
    alg.init = &balance::init;
    alg.destroy = &balance::destroy;
    alg.algorithm = &balance::algorithm;
    alg.audit.func = &balance::audit;
    alg.audit.schedule_interval = HCETHREADPOOLDEFAULTALGORITHMAUDITSCHEDULEINTERVAL;
    alg.audit.millisecond_interval = HCETHREADPOOLDEFAULTALGORITHMAUDITMILLISECONDINTERVAL;
    return alg;
}

hce::scheduler& hce::threadpool::algorithm() const { 
    thread_local size_t algorithm_call_count = 0;

    if(algorithm_.audit.schedule_interval > 0) {
        ++algorithm_call_count;

        if(algorithm_call_count >= algorithm_.audit.schedule_interval) {
            algorithm_call_count = 0;

            {
                std::lock_guard<std::mutex> lk(mtx_);
                if(!audit_paused_) {
                    algorithm_.audit.func();
                }
            }
        }
    }

    return algorithm_.algorithm(); 
}

hce::scheduler& hce::threadpool::simple_balance(size_t& start_index) {
    const auto& schedulers = hce::service<hce::threadpool>::get().schedulers();
    const size_t starting_index = start_index;
    const size_t worker_count = schedulers.size();

    // rotate the thread_local start index for the next call to this function.
    // It operates as the *next* index
    if(start_index < worker_count - 1) [[likely]] {
        ++start_index;
    } else {
        start_index = 0;
    }

    auto& lhs = *schedulers[starting_index];
    auto lhs_sch_cnt = lhs.scheduled_count();

    if(lhs_sch_cnt > 0) {
        auto& rhs = *schedulers[start_index];
        return lhs_sch_cnt < rhs.scheduled_count() ? lhs : rhs;
    } else {
        return lhs;
    }
}
    
hce::scheduler& hce::threadpool::lightest(size_t& start_index) {
    const auto& schedulers = hce::service<hce::threadpool>::get().schedulers();
    const size_t starting_index = start_index;
    const size_t worker_count = schedulers.size();

    // rotate the thread_local start index for the next call to this function
    if(start_index < worker_count - 1) [[likely]] {
        ++start_index;
    } else {
        start_index = 0;
    }

    size_t index = starting_index;

    // get initial scheduler information
    hce::scheduler* lightest_scheduler = schedulers[index].get();
    size_t lightest_workload = lightest_scheduler->scheduled_count();

    // return immediately if no workload or if only 1 worker
    if(lightest_workload && worker_count > 1) [[likely]] {
        // trivially inlined
        auto iterate_workloads = [&](const size_t limit){
            // Iterate index to the end of the workers
            for(; index < limit; ++index) [[likely]] {
                hce::scheduler* current_scheduler = schedulers[index].get();
                size_t current_workload = current_scheduler->scheduled_count();

                if(current_workload) [[likely]] {
                    if(current_workload < lightest_workload) {
                        lightest_scheduler = current_scheduler;
                        lightest_workload = current_workload;
                    }
                } else [[unlikely]] {
                    // return immediately if no workload
                    lightest_scheduler = current_scheduler;
                    lightest_workload = current_workload;
                    break;
                }
            }
        };

        // begin iteration at the next worker
        ++index;

        // Iterate index to the end of the workers
        iterate_workloads(worker_count);

        // return without further iteration if no workload
        if(lightest_workload) {
            // Rotate index back to 0 and end iteration where we started
            index = 0;
            iterate_workloads(starting_index);
        }
    }

    return *lightest_scheduler;
}

bool hce::threadpool::audit_paused() { 
    std::unique_lock<std::mutex> lk(mtx_);
    return audit_paused_;
}

void hce::threadpool::pause_audit() {
    if(algorithm_.audit.millisecond_interval > 0) {
        hce::awt<void> awt;

        {
            std::unique_lock<std::mutex> lk(mtx_);

            if(!audit_paused_) {
                audit_paused_ = true;

                // Wake the coroutine if it is currently waiting on a timer.
                // The coroutine itself checks audit_paused_ before restarting,
                // so a timer that fires (or is cancelled) after this point
                // will cause the loop to exit instead of scheduling another.
                hce::timer::cancel(audit_timeout_sid_);

                // Move the coroutine awaitable out so we can join it
                // *after* releasing the lock (the coroutine needs the lock
                // to observe the flag and exit).
                awt = std::move(audit_timeout_co_awt_);
            }
        }

        // Join outside the lock. ~awt calls wait(), which blocks until
        // the coroutine has fully exited. Because the flag is set and
        // any in-flight timer has been cancelled, the coroutine cannot
        // start a new timer and will terminate.
        // (awt destructor performs the join)
    }
}

void hce::threadpool::unpause_audit() {
    if(algorithm_.audit.millisecond_interval > 0) {
        bool proceed = false;

        {
            std::unique_lock<std::mutex> lk(mtx_);

            if(audit_paused_) {
                proceed = true;
                audit_paused_ = false;
            }
        }

        if(proceed) {
            struct local {
                static hce::awt<bool> start_audit_timer(
                        threadpool& parent) 
                {
                    return hce::timer::start(
                        parent.audit_timeout_sid_, 
                        hce::chrono::milliseconds(
                            parent.algorithm_.audit.millisecond_interval));
                }

                static hce::co<void> audit_timer_co(
                        threadpool& parent, 
                        hce::awt<bool> awt)
                {
                    while(co_await std::move(awt)) {
                        std::lock_guard<std::mutex> lk(parent.mtx_);

                        // Stop flag is observed under the same lock that
                        // pause_audit uses. If we are paused, do not
                        // restart the timer; just exit.
                        if(parent.audit_paused_) {
                            break;
                        }

                        parent.algorithm_.audit.func();
                        awt = local::start_audit_timer(parent);
                    }
                }
            };
            
            {
                std::lock_guard<std::mutex> lk(mtx_);

                // start the periodic audit timeout
                audit_timeout_co_awt_ = 
                    hce::schedule(
                        local::audit_timer_co(
                            *this, 
                            local::start_audit_timer(*this)));
            }
        }
    }
}

hce::threadpool::threadpool() : 
    // initialize const vector
    schedulers_([]() -> std::vector<std::shared_ptr<hce::scheduler>> { 
        // acquire the selected worker count from compiler define
        size_t worker_count = hce::config::threadpool::count();

        if(worker_count == 0) {
            // try to match worker_count to CPU count
            worker_count = std::thread::hardware_concurrency(); 

            // enforce a minimum of 1 worker threads
            if(worker_count == 0) { 
                worker_count = 1; 
            }
        }

        // construct the initial vector given worker size
        std::vector<std::shared_ptr<hce::scheduler>> schedulers(worker_count);

        // the first scheduler is always the default global scheduler
        schedulers[0] = hce::service<hce::scheduler::global>::get().get_scheduler();

        // construct the rest of the schedulers
        for(size_t i=1; i<schedulers.size(); ++i) {
            // get an hce::scheduler::lifecycle
            auto lf = hce::scheduler::make(hce::config::threadpool::config());

            // assign the scheduler to the vector
            schedulers[i] = lf->get_scheduler();

            // register the worker lifecycle
            hce::service<hce::scheduler::lifecycle::manager>::get().registration(
                std::move(lf));
        }

        // return the completed vector
        return schedulers;
    }())
{ 
    HCE_HIGH_CONSTRUCTOR();

    // set the threadpool's algorithm
    algorithm_ = hce::config::threadpool::algorithm();

    // initialize the algorithm
    algorithm_.init();

    // unpause the algorithm's audit
    unpause_audit();
}

hce::threadpool::~threadpool(){ 
    HCE_HIGH_DESTRUCTOR(); 

    // pause the algorithm's audit
    pause_audit();

    // destroy the algorithm
    algorithm_.destroy();
}
