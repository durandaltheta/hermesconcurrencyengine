#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 

// c++
#include <vector>
#include <mutex>
#include <memory>

// local
#include "hce/base.hpp"
#include "hce/owner.hpp"
#include "hce/service.hpp"
#include "hce/printable.hpp"
#include "hce/scheduler.hpp"
#include "hce/id.hpp"
#include "hce/threadpool/config.hpp"

namespace hce {

/**
 @brief an object providing access to a pool of worker schedulers 

 Operations which may benefit from being run in parallel (that is, running on 
 potentially different simultaneous processor cores) can be efficiently 
 scheduled using this mechanism.

 This mechanism employs *no* atomic locking by default after construction. Once 
 constructed, all members are threadsafe and read-only.

 The threadpool has a minimum size of 1, and the first scheduler in the 
 threadpool is always the default process wide scheduler returned by 
 `hce::scheduler::global::service::get().get_scheduler()`.

 The default count of workers can be configured at library compile time with 
 environment variable `HCETHREADPOOLSCHEDULERCOUNT`. If this value is undefined 
 or 0 then the framework will determine the count of worker threads (an attempt 
 is made to match the count of worker threads with the count of CPU cores).

 If `HCETHREADPOOLSCHEDULERCOUNT` is set to 1, no threads beyond the default 
 global scheduler (returned by 
 `hce::scheduler::global::service::get().get_scheduler()`) will be launched.

 If `HCETHREADPOOLSCHEDULERCOUNT` is set greater than 1, the additional count of 
 threads beyond the first will be launched.
 */
struct threadpool : public hce::service<threadpool>, public hce::printable {
    static std::string info_name();
    std::string name() const;

    std::string content() const;

    /**
     @return a const reference to the managed vector of threadpool schedulers
     */
    const std::vector<std::shared_ptr<hce::scheduler>>& schedulers() const;

    /**
     @brief default algorithm configuration to select a threadpool scheduler

     This is the algorithm returned by the default implementation of 
     `hce::config::threadpool::algorithm()`.

     Its `algorithm` member selects between `simple_balance()` and `lightest()` 
     algorithm call to return an `hce::scheduler`. 

     It selects `simple_balance()` if the two algorithms agree during calls to 
     the `audit` member function registers agreement between the two algorithms. 

     The maximum count of disagreements audit() finds between the two algorithms 
     before switching to `lightest()` is defined by the compile time define:
     `HCETHREADPOOLDEFAULTALGORITHMAUDITDISAGREEMENTTHRESHOLD`

     Once disagreements between `simple_balance()` and `lightest()` fall back 
     below the threshold the algorithm selects `simple_balance()` again.

     The count of disagreements is capped by the define:
     `HCETHREADPOOLDEFAULTALGORITHMAUDITDISAGREEMENTMAX`

     @return a `scheduler`
     */
    static hce::config::threadpool::algorithm_t default_algorithm();

    /// return true if periodic auditing is paused
    bool audit_paused();

    /// pause periodic auditing
    void pause_audit();

    /// unpause periodic auditing
    void unpause_audit();

    /**
     Select a scheduler using the algorithm returned by 
     `hce::config::threadpool::algorithm().algorithm`.

     This operation is used by `hce::threadpool::schedule()`.

     It will also call the configured 
     `hce::config::threadpool::algorithm().audit` function when necessary.

     @return a reference to a scheduler
     */
    hce::scheduler& algorithm() const;
    
    /**
     @brief minimum effort mechanism to select a lower loaded scheduler

     This is used as a very cheap load balancer. It rotates through threadpool 
     schedulers one index per call. Each call it checks the scheduler at the 
     current index, and the next, and selects the lighter one. Over time 
     this should distribute load fairly evenly.

     The cost of this algorithm is constant.

     @param start_index the starting index to round robin from
     @return a `scheduler`
     */
    static hce::scheduler& simple_balance(size_t& start_index);

    /**
     @brief best effort mechanism to select the scheduler with the lightest workload 

     No atomic synchronization is used during this operation, aside from that 
     implicitly utilized by scheduler API. As such, this operation is low cost
     but only 'best effort'. 

     If any worker it checks has no scheduled coroutines, it selects that one.

     The cost of this algorithm increases with the number of threadpool workers 
     when the schedule coroutine counts > 0.

     @param start_index the starting index to round robin from
     @return a `scheduler`
     */
    static hce::scheduler& lightest(size_t& start_index); 

    /**
     @brief call schedule() on a threadpool scheduler
     @param as arguments for scheduler::schedule()
     @return result of schedule()
     */
    template <typename... As>
    static inline auto schedule(As&&... as) {
        return hce::service<threadpool>::get().algorithm().schedule(std::forward<As>(as)...);
    }

private:
    threadpool();
    threadpool(const threadpool&) = delete;
    threadpool(threadpool&&) = delete;
    virtual ~threadpool();

    threadpool& operator=(const threadpool&) = delete;
    threadpool& operator=(threadpool&&) = delete;

    const std::vector<std::shared_ptr<hce::scheduler>> schedulers_;

    // algorithm 
    mutable std::mutex mtx_;
    bool audit_paused_ = true;
    size_t algorithm_call_count_ = 0;
    hce::config::threadpool::algorithm_t algorithm_; // read-only
    hce::sid audit_timeout_sid_;
    hce::awt<void> audit_timeout_co_awt_;

    friend struct hce::owner<threadpool>;
};

}
