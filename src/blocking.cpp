#include "hce/blocking.hpp"
#include "hce/logging.hpp"

void hce::detail::blocking::task::call(hce::detail::blocking::task* task) {
    (*(task->operation))();
    task->resume_awt(task);
}

hce::blocking::~blocking() { 
    HCE_HIGH_DESTRUCTOR(); 

    // Drain any deferred worker destructions
    while (!deferred_destroy_.empty()) {
        deferred_destroy_.pop_back();
    }
}
std::string hce::blocking::info_name() { return ("hce::blocking"); }
std::string hce::blocking::name() const { return blocking::info_name(); }

size_t hce::blocking::worker_cache_size() const { 
    HCE_LOW_METHOD_BODY("worker_cache_size",worker_cache_.size());
    return worker_cache_.size();
}

size_t hce::blocking::worker_count() const {
    size_t c;

    {
        std::lock_guard<hce::spinlock> lk(lk_);
        c = worker_active_count_ + worker_cache_.used();
    }

    HCE_LOW_METHOD_BODY("worker_count",c);
    return c; 
}

void hce::blocking::clear_worker_cache() {
    HCE_LOW_METHOD_ENTER("clear");

    std::lock_guard<spinlock> lk(lk_);
    while(worker_cache_.used()) {
        worker_cache_.pop();
    }
}

hce::blocking::worker::worker() : thd_(worker::run_, &tasks_) { 
    HCE_LOW_CONSTRUCTOR();
}

hce::blocking::worker::~worker() { 
    HCE_LOW_DESTRUCTOR(); 
    tasks_.close();
    thd_.join();
}

std::string hce::blocking::worker::info_name() { 
    return "hce::blocking::worker"; 
}

std::string hce::blocking::worker::name() const { return worker::info_name(); }

void hce::blocking::worker::schedule(hce::detail::blocking::utask&& task) { 
    tasks_.push_back(std::move(task));
}
        
bool hce::blocking::worker::is_current() const { 
    return std::this_thread::get_id() == thd_.get_id(); 
}

void hce::blocking::worker::run_(hce::detail::blocking::utask_list* tasks) {
    hce::detail::blocking::utask task;

    while(tasks->pop(task)) [[likely]] {
        // execute operations sequentially until recv() returns false
        hce::detail::blocking::task::call(task.release());
    }
}


hce::blocking::blocking() :
    worker_active_count_(0),
    worker_cache_(config::blocking::reusable_block_worker_cache_size())
{ 
    HCE_HIGH_CONSTRUCTOR();
}

std::unique_ptr<hce::blocking::worker> hce::blocking::checkout_worker_() {
    // attempt to pull from the thread_local cache first
    std::unique_ptr<worker> w;

    std::unique_lock<spinlock> lk(lk_);
    ++worker_active_count_; // update checked out thread count
    
    // check if we have any workers in reserve
    if(worker_cache_.empty()) [[unlikely]] {
        // need to start a new worker thread but don't need to hold the lock 
        lk.unlock();

        // as a fallback generate a new worker thread 
        w.reset(new worker());
        HCE_TRACE_METHOD_BODY("checkout_worker_","allocated ",w.get());
    } else [[likely]] {
        // get the first available worker
        w = std::move(worker_cache_.front());
        worker_cache_.pop();
        lk.unlock();

        HCE_TRACE_METHOD_BODY("checkout_worker_","reused ",w.get());
    }

    return w;
}

void hce::blocking::checkin_worker_(std::unique_ptr<worker>&& w) {
    std::lock_guard<spinlock> lk(lk_);
    --worker_active_count_; // update checked out thread count
   
    // Process any previously deferred destructions (safe because we are not on 
    // those threads)
    while(!deferred_destroy_.empty()) {
        deferred_destroy_.pop_back(); // unique_ptr destruction joins the thread
    }

    if(w && w->is_current()) {
        // Cannot destroy or join from our own thread; defer
        HCE_TRACE_METHOD_BODY("checkin_worker_","deferred self ",w.get());
        deferred_destroy_.push_back(std::move(w));
        return;
    }

    if(worker_cache_.full()) {
        HCE_TRACE_METHOD_BODY("checkin_worker_","discarded ",w.get());
        // w goes out of scope, destroyed, joins
    } else { 
        HCE_TRACE_METHOD_BODY("checkin_worker_","cached ",w.get());
        worker_cache_.push(std::move(w)); // reuse worker
    }
}
