//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 

#include <string>
#include <sstream>

#include "hce/alloc.hpp"
#include "hce/fatal.hpp"
#include "hce/logging.hpp"
#include "hce/coroutine.hpp"
#include "hce/awaitable.hpp"
#include "hce/scheduler.hpp"

hce::awaitable::interface::interface() { }

hce::awaitable::interface::~interface() { 
    if(this->handle_) [[unlikely]] {
        // place handle in coroutine for printing purposes
        coroutine co(std::move(this->handle_));
        std::stringstream ss;
        ss << "hce::awaitable::interface@" 
           << (void*)this 
           << " was not resumed before being destroyed; it held " 
           << co;
        HCE_FATAL_FUNCTION_BODY("~interface",ss.str().c_str());

        // Can't recover anyway, about to terminate. Leaving the handle 
        // in this destructor and cleaning up would cause a circular 
        // destructor call (IE, an object inside the coroutine would 
        // destruct the coroutine containing it), causing a very 
        // confusing error.
        co.release();
        std::terminate();
    }
}

void hce::awaitable::interface::on_destroy_default(void* v) {
    std::stringstream ss;
    ss << "hce::awaitable::interface@" << (void*)v << " default destroy function was called, cannot continue";
    HCE_FATAL_FUNCTION_BODY("on_destroy_default", ss.str().c_str());
    std::terminate();
}

void* hce::awaitable::interface::operator new(std::size_t n) noexcept {
    return hce::memory::allocate(n);
}

void hce::awaitable::interface::operator delete(void* ptr) noexcept {
    hce::memory::deallocate(ptr);
}

bool hce::awaitable::interface::awaited() { return this->awaited_; }

bool hce::awaitable::interface::await_ready() {
    HCE_LOW_FUNCTION_ENTER("await_ready");

    // acquire the lock if implementation was not constructed with 
    // ownership
    if(this->await_policy() == await::policy::defer) { this->lock(); }

    // set awaited flag
    this->awaited_ = true;

    // call the ready code
    if(this->on_ready()) [[unlikely]] {
        HCE_TRACE_FUNCTION_BODY("await_ready","ready immediately");
        this->unlock();
        return true;
    } else [[likely]] {
        HCE_TRACE_FUNCTION_BODY("await_ready","about to suspend");
        return false;
    }
}

void hce::awaitable::interface::await_suspend(std::coroutine_handle<> h) {
    HCE_LOW_FUNCTION_ENTER("await_suspend");

    // still locked from await_ready()
    this->on_suspend();

    // If this handle is valid, we are in a coroutine. Optimize for 
    // coroutine suspends over system threads
    if(h) [[likely]] {
        HCE_TRACE_FUNCTION_BODY("await_suspend",h);

        // assign the handle to our member
        this->handle_ = h; 

        // the current coroutine no longer manages the handle
        coroutine::local().release(); 

        // Compiler now returns to the caller of coroutine::resume() 
        // when this function returns
    } else [[unlikely]] {
        // Behavior of system thread in this function is VERY different 
        // than in coroutines. We block here on a condition_variable 
        // until resume() is called, where-as in a coroutine it takes
        // control of the coroutine handle and suspends.

        // block the calling thread using traditional mechanisms
        this->tt_ = detail::coroutine::this_thread::get(); 

        HCE_TRACE_FUNCTION_BODY("await_suspend","tt_:",(void*)(this->tt_));

        // allow condition_variable::wait() to unlock `this`
        detail::coroutine::this_thread::block(*this);

        // we are now re-locked and resumed
    }

    // in both cases we need to exit this function unlocked
    this->unlock();
}

void hce::awaitable::interface::resume(void* m) {
    HCE_LOW_FUNCTION_ENTER("resume");

    auto rp = this->resume_policy();

    // acquire the lock
    if(rp == resume::policy::lock){ this->lock(); }


    // call the custom resumption code
    this->on_resume(m); 

    // optimize for coroutines over threads
    if(this->handle_) [[likely]] { 
        HCE_TRACE_FUNCTION_BODY("resume","to_destination");
        // unblock the suspended coroutine and push the handle to its 
        // destination. Make sure that handle_ is unset before passing 
        // to destination. There are certain cases where the the 
        // coroutine can be rescheduled where this can cause an error 
        // otherwise in "no-lock" scenarios.
        auto h = this->handle_;

        this->handle_ = std::coroutine_handle<>();

        if(rp != resume::policy::no_lock) { this->unlock(); }

        // resume the coroutine
        this->to_destination(h);
    } else [[unlikely]] {
        if(this->tt_) [[unlikely]] { 
            HCE_TRACE_FUNCTION_BODY("resume","unblock");
            // unblock the suspended thread 
            auto tt = this->tt_;
            this->tt_ = nullptr;
            if(rp == resume::policy::no_lock) { tt->unblock(); }
            else { tt->unblock(*this); }
        } else if(this->orphanage_) [[unlikely]] {
            HCE_TRACE_FUNCTION_BODY("resume","detached");

            // take a stack copy of this memory as it may become volatile 
            auto orph = (hce::scheduler::orphanage*)this->orphanage_;

            // this was called on a detached awaitable
            if(rp != resume::policy::no_lock) { this->unlock(); }

            // WARNING this deletes this memory so NO FURTHER reads or writes to 
            // members of `this` are legal!
            orph->graduate(this);
        } else [[likely]] {
            HCE_TRACE_FUNCTION_BODY("resume","not blocked");

            // this was called before blocking occurred
            if(rp != resume::policy::no_lock) { this->unlock(); }
        }
    }
}
        
void hce::awaitable::interface::lock_default(void* v) {
    std::stringstream ss;
    ss << "hce::awaitable::interface@" << (void*)v << " default lock function was called. Check policy or set a lock function. Cannot continue";
    HCE_FATAL_FUNCTION_BODY("lock_default", ss.str().c_str());
    std::terminate();
}
        
void hce::awaitable::interface::unlock_default(void* v) {
    std::stringstream ss;
    ss << "hce::awaitable::interface@" << (void*)v << " default unlock function was called. Check policy or set an unlock function. Cannot continue";
    HCE_FATAL_FUNCTION_BODY("unlock_default", ss.str().c_str());
    std::terminate();
}

void hce::awaitable::interface::on_suspend_default(void* v) {
    auto& tl_sch = detail::scheduler::tl_this_scheduler();

    /* 
     Now that we're suspending we know to try and acquire a 
     destination. If we're not in a scheduler then we're going to block 
     on the thread_local condition variable and destination() won't be 
     called.
     */
    if(tl_sch) {
        auto self = (hce::awaitable::interface*)v;
        self->destination_ = (void*)tl_sch;
    }
}

bool hce::awaitable::interface::on_ready_default(void*) {
    return true;
}

void hce::awaitable::interface::on_resume_default(void*, void*) {
}

void hce::awaitable::interface::detach() {
    auto rp = this->resume_policy();

    if (rp == resume::policy::lock) { this->lock(); }

    this->orphanage_ = (void*)&(hce::scheduler::get().orphanage_);
    auto orph = ((hce::scheduler::orphanage*)(this->orphanage_));

    // Already completed? Graduate now so it doesn't linger and hang shutdown.
    bool already_ready = this->on_ready();

    if (rp == resume::policy::lock) { this->unlock(); }

    orph->orphan(this);

    if (already_ready) {
        // graduate() deletes `this`; no further member access is legal.
        orph->graduate(this);
    }
}

bool hce::awaitable::interface::detached() {
    bool result = false;
    auto rp = this->resume_policy();

    // acquire the lock
    if(rp == resume::policy::lock){ this->lock(); }

    result = (bool)(this->orphanage_);

    if(rp == resume::policy::lock){ this->unlock(); }

    return result;
}

/// pass a resumed coroutine to its destination
void hce::awaitable::interface::to_destination_default(
        void* v, 
        std::coroutine_handle<> h) 
{
    auto& self = *((hce::awaitable::interface*)v);
    ((hce::scheduler*)self.destination_)->schedule_(std::move(h));
}

hce::awaitable::awaitable() : impl_(nullptr) {
}

hce::awaitable::~awaitable() { 
    wait(); 
}

bool hce::awaitable::valid() const { return (bool)impl_; }

hce::awaitable::interface* hce::awaitable::get() const { return impl_.get(); }
hce::awaitable::interface& hce::awaitable::implementation() { return *impl_; }

void hce::awaitable::reset() { impl_.reset(); }

void hce::awaitable::reset(interface* i) { impl_.reset(i); }

hce::awaitable::interface* hce::awaitable::release() { return impl_.release(); }

bool hce::awaitable::await_ready() { return impl_->await_ready(); }

void hce::awaitable::await_suspend(std::coroutine_handle<> h) { 
    impl_->await_suspend(h); 
}

void hce::awaitable::wait() {
    HCE_MIN_FUNCTION_ENTER("wait");
    if(impl_ && !(impl_->awaited())) [[unlikely]] {
        if(coroutine::in()) [[unlikely]] { 
            // coroutine failed to `co_await` the awaitable
            std::stringstream ss;
            ss << hce::coroutine::local()
               << "did not call co_await on "
               << *this;
            HCE_FATAL_FUNCTION_BODY("wait",ss.str());
            std::terminate();
        } else if(!await_ready()) [[likely]] { 
            HCE_TRACE_FUNCTION_BODY("wait","thread");
            // if we're here, this awaitable is operating without the 
            // `co_await` keyword, and needs to operate as a regular system 
            // thread blocking call, not a coroutine suspend.
            await_suspend(std::coroutine_handle<>()); 
        } else {
            HCE_TRACE_FUNCTION_BODY("wait","thread done");
        }
    } else {
        HCE_TRACE_FUNCTION_BODY("wait","nothing to do");
    }
}

void hce::awaitable::detach() {
    HCE_MIN_FUNCTION_ENTER("detach");
    if(impl_) {
        impl_->detach();
        impl_.release();
    }
}

bool hce::awaitable::detached() {
    HCE_MIN_FUNCTION_ENTER("detached");
    if(impl_) {
        return impl_->detached();
    } else {
        return true;
    }
}

void hce::awaitable::interface_deleter::operator()(interface* ptr) const noexcept {
    if(ptr) {
        auto destroy = ptr->get_on_destroy();
        if(destroy) {
            destroy(ptr); // call destructor
        }
        ptr->operator delete(ptr);  // call custom delete 
    }
}
