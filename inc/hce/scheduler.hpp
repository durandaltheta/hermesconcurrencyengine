#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 

// c++
#include <cstddef>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <condition_variable>
#include <exception>
#include <list>
#include <string>
#include <sstream>
#include <thread>
#include <set>
#include <type_traits>

// local 
#include "hce/base.hpp"
#include "hce/owner.hpp"
#include "hce/printable.hpp"
#include "hce/type.hpp"
#include "hce/utility.hpp"
#include "hce/service.hpp"
#include "hce/atomic.hpp"
#include "hce/memory.hpp"
#include "hce/alloc.hpp"
#include "hce/owner.hpp"
#include "hce/tls.hpp"
#include "hce/thread.hpp"
#include "hce/list.hpp"
#include "hce/coroutine.hpp"
#include "hce/awaitable.hpp"
#include "hce/scheduler/config.hpp"

namespace hce {

struct scheduler;

struct scheduler_halted_exception : public std::exception {
    scheduler_halted_exception(scheduler* sch);
    const char* what() const noexcept;

private:
    const std::string estr;
};

struct awaitable_destroyed_without_joining_result : public std::exception {
    awaitable_destroyed_without_joining_result(void* c, void* j);
    const char* what() const noexcept;

private:
    const std::string estr;
};

namespace detail {
namespace scheduler {

// the current scheduler
hce::scheduler*& tl_this_scheduler();

using coroutine_queue = std::unique_ptr<hce::list<std::coroutine_handle<>>>;

// the queue to the thread_local current scheduler, used for lockless reschedule
coroutine_queue*&
tl_this_scheduler_local_queue();

template <typename T>
struct joiner_base :
    hce::awaitable::lockable<
        hce::spinlock,
        typename hce::awt<T>::interface>
{
    joiner_base(
            void* address,
            hce::cleanup& cln, 
            hce::cleanup::operation op) :
        hce::awaitable::lockable<
            hce::spinlock,
            typename hce::awt<T>::interface>(
                lk_,
                hce::awaitable::await::policy::defer,
                hce::awaitable::resume::policy::lock),
            address_(address)
    {
        // install a cleanup handler to resume the returned awaitable when 
        // the coroutine goes out of scope 
        cln.install(op, this);
        this->set_on_destroy(*this);
        this->set_on_ready(&joiner_base::on_ready_impl);
    }

    virtual ~joiner_base(){}
    inline void* address() const { return address_; }

    static bool on_ready_impl(void* v) {
        auto self = (joiner_base<T>*)v;
        return self->ready_;
    }

private:
    spinlock lk_;
    void* address_;

protected: 
    bool ready_ = false;
};

/*
 An implementation of hce::awt<T>::interface capable of joining a coroutine 

 Requires implementation for awaitable::interface::destination().
 */
template <typename T>
struct joiner : joiner_base<T> {
    joiner(hce::co<T>& co) :
        joiner_base<T>(co.address(), hce::get_promise(co), &joiner<T>::cleanup)
    { 
        this->set_on_destroy(*this);
        this->set_on_resume(&joiner::on_resume_impl);
        this->set_on_destroy(*this);
        this->set_get_result(&joiner::get_result_impl);
    }

    virtual ~joiner(){}

    static inline std::string info_name() { 
        return type::templatize<T>("hce::detail::scheduler::joiner"); 
    }

    inline std::string name() const { return joiner<T>::info_name(); }

    static void on_resume_impl(void* v, void* m) { 
        auto self = (joiner<T>*)v;
        self->ready_ = true;

        if(m) [[likely]] { 
            if constexpr (detail::is_primitive_result_v<T>) {
                self->t_ = *static_cast<T*>(m);
                self->result_set_ = true;
            } else {
                // move the unique pointer from the promise to this object
                hce::unique_ptr<T>* result = static_cast<hce::unique_ptr<T>*>(m);
                self->t_ = std::move(*result); 
            }
        } else if(self->detached()) [[unlikely]] {
            if constexpr (detail::is_primitive_result_v<T>) {
                self->t_ = T{};
                self->result_set_ = true;
            } else {
                self->t_.reset(new T{});
            }
        }
    }

    static T get_result_impl(void* v) { 
        auto self = (joiner<T>*)v;
        if constexpr (detail::is_primitive_result_v<T>) {
            if(!self->result_set_) [[unlikely]] { 
                throw awaitable_destroyed_without_joining_result(self->address(), self); 
            }
            return std::move(self->t_);
        } else {
            if(!self->t_) [[unlikely]] { 
                throw awaitable_destroyed_without_joining_result(self->address(), self); 
            }
            return std::move(*self->t_); 
        }
    }

private:
    /*
     The purpose of joiner<T>::cleanup is to act as a connector between a 
     co<T>'s promise_type, which contains the result of `co_return`, and the 
     awaitable (an allocated instance of joiner<T>) returned by 
     `scheduler::schedule()`, which needs the result of `co_return`. This 
     handler is triggered just before the promise_type is destroyed and passes 
     around the necessary data to the awaitable (joiner<T>) and resumes it.
     */
    static inline void cleanup(hce::cleanup::data& data) { 
        // acquire a reference to the joiner<T>
        auto& joiner = *(static_cast<hce::detail::scheduler::joiner<T>*>(data.install));

        // acquire a reference to the promise
        auto& promise = *(static_cast<typename hce::co<T>::promise_type*>(data.self));

        // get a copy of the handle to see if the coroutine completed 
        auto handle = std::coroutine_handle<hce::co_promise_type<T>>::from_promise(promise);

        if(handle.done()) [[likely]] {
            // resume the blocked awaitable and pass the result storage pointer
            joiner.resume(promise.result.transfer_ptr());
        } else [[unlikely]] {
            // resume with no result, presumably triggering error
            joiner.resume(nullptr);
        } 
    };

    // primitive results are stored by value; others remain unique_ptr
    std::conditional_t<
        detail::is_primitive_result_v<T>,
        T,
        hce::unique_ptr<T>
    > t_{};
    bool result_set_ = false;
};

// joiner variant for coroutine returning void 
template <>
struct joiner<void> : joiner_base<void> {
    joiner(hce::co<void>& co) :
        joiner_base<void>(co.address(), hce::get_promise(co), &joiner<void>::cleanup)
    { 
        this->set_on_destroy(*this);
        this->set_on_resume(&joiner::on_resume_impl);
    }

    virtual ~joiner(){}
    
    static inline std::string info_name() { 
        return type::templatize<void>("hce::detail::scheduler::joiner"); 
    }

    inline std::string name() const { return joiner<void>::info_name(); }

    static void on_resume_impl(void* v, void* m) { 
        auto self = (joiner<void>*)v;
        self->ready_ = true; 
    }

private:
    static inline void cleanup(hce::cleanup::data& data) { 
        static_cast<hce::detail::scheduler::joiner<void>*>(data.install)->resume(nullptr);
    }
};

}
}

/** 
 @brief object responsible for scheduling and executing coroutines
 
 A scheduler` cannot be created directly, it must be created by calling 
 `scheduler::make()`.

 `scheduler` API, unless otherwise specified, is threadsafe and coroutine-safe.
 That is, it can be called from anywhere safely, including from within a 
 coroutine running on the scheduler which is being accessed.

 `scheduler`s run independently on their own system threads. However, their 
 lifecycle is controlled and synchronized through a globally accessible 
 `lifecycle::service` object. This object allows the user to suspend and resume
 execution of coroutines as necessary, and is responsible for ensuring that
 schedulers properly halted when the process exits, taking into account 
 non-deterministic runtime behavior of scheduled coroutines.
*/
struct scheduler : printable {
    /// an enumeration which represents the scheduler's current state
    enum state {
        executing, /// scheduler is executing coroutines
        suspended, /// execution paused by a call to `lifecycle::suspend()`
        halted /// scheduler is completely halted
    };
   
    template <typename T>
    struct null_coroutine_exception : public std::exception {
        null_coroutine_exception(hce::co<T>* c) :
            estr([&]() -> std::string {
                std::stringstream ss;
                ss << "cannot schedule empty coroutine: " << c;
                return ss.str();
            }())
        { }

        inline const char* what() const noexcept { return estr.c_str(); }

    private:
        const std::string estr;
    };
   
    template <typename T>
    struct done_coroutine_exception : public std::exception {
        done_coroutine_exception(hce::co<T>* c) :
            estr([&]() -> std::string {
                std::stringstream ss;
                ss << "cannot schedule done coroutine: " << c;
                return ss.str();
            }())
        { }

        inline const char* what() const noexcept { return estr.c_str(); }

    private:
        const std::string estr;
    };

    /**
     @brief complete awaitable capable of rescheduling the awaiting coroutine on another scheduler

     This awaitable is slightly different from most awaitables in this framework 
     because it does not inherit hce::awaitable. Instead, it is a direct 
     implementation of what the compiler requires for it to be considered an 
     awaitable.
     */
    struct migrater : printable {
        migrater(hce::scheduler& destination);
        virtual ~migrater();
        static std::string info_name();
        std::string name() const;
        bool await_ready();
        void await_suspend(std::coroutine_handle<> h);
        void await_resume();

    private: 
        hce::scheduler* destination_ = nullptr;
    };

    /**
     @brief a complete awaitable interface capable of joining with a coroutine  

     An allocated instance of this object can be passed to 
     `hce::awt<T>()` and awaited. 

     One potential usecase for this mechanism is to await a coroutine that is 
     being executed *outside* an `hce::scheduler`. It is used internally in all 
     `hce::scheduler::schedule()` operations.
     */
    template <typename T>
    struct joiner : 
        hce::detail::scheduler::joiner<T>
    { 
        /**
         Join the coroutine and resume any suspended coroutine on a selected
         scheduler
         */
        joiner(hce::co<T>& co) :
            hce::detail::scheduler::joiner<T>(co)
        { 
        }

        virtual ~joiner() { }

        static inline std::string info_name() { 
            return type::templatize<T>("hce::scheduler::joiner"); 
        }

        inline std::string name() const { return joiner<T>::info_name(); }

        inline std::string content() const {
            std::stringstream ss;
            ss << std::coroutine_handle<>::from_address(this->address());
            return ss.str();
        }
    };

    /**
     @brief object controlling the lifecycle of a scheduler
     */
    struct lifecycle : printable {
        /**
         @brief process-wide object responsible for managing scheduler lifecycles
         */
        struct manager : public hce::service<manager>, public hce::printable {
            manager();
            virtual ~manager();
            static std::string info_name();
            std::string name() const;
            std::string content() const;

            /**
             @brief register a lifecycle pointer to be destroyed at process exit
             */
            void registration(std::unique_ptr<scheduler::lifecycle> lptr);

            /*
             @brief temporarily suspend all registered running schedulers executing coroutines
             */
            void suspend();

            /**
             @brief resume coroutine execution on all registered schedulers after a call to `suspend()`
             */
            void resume();

        private:
            hce::spinlock lk_;
            hce::scheduler::state state_;

            // it is important that the lifecycles are destroyed last, so this
            // list is declared first (destructors are called first-in-last-out)
            std::list<std::unique_ptr<scheduler::lifecycle>> lifecycle_pointers_;

            friend hce::owner<manager>;
        };

        /**
         @brief shutdown the scheduler
         */
        virtual ~lifecycle();
        static std::string info_name();
        std::string name() const;
        std::string content() const;

        /**
         @return a reference to the `lifecycle`'s associated scheduler
         */
        hce::scheduler& get_scheduler();

        /*
         @brief temporarily suspend the scheduler from executing coroutines

         A suspended scheduler will cease processing coroutines until either 
         resume() is called or the `lifecycle` goes out of scope.
         */
        void suspend();

        /**
         @brief resume coroutine execution on the scheduler after a call to `suspend()`
         */
        void resume();

    private:
        lifecycle() = delete;
        lifecycle(lifecycle&&) = delete;
        lifecycle(const lifecycle&) = delete;
        lifecycle& operator=(lifecycle&&) = delete;
        lifecycle& operator=(const lifecycle&) = delete;

        lifecycle(std::shared_ptr<hce::scheduler> sch);

        std::shared_ptr<hce::scheduler> sch_;
        hce::thread thd_;
        friend hce::scheduler;
    };

    /**
     @brief the object managing the process-wide global scheduler instance
     */
    struct global : public hce::service<global>, public hce::printable {
        virtual ~global();
        static std::string info_name();
        std::string name() const;

        /// return the process-wide scheduler instance
        hce::scheduler& get_scheduler();

    private:
        global();

        hce::scheduler& sch_;

        friend hce::owner<global>;
    };

    virtual ~scheduler();

    static std::string info_name();
    std::string name() const;

    /**
     @brief allocate, construct and run a scheduler on a new system thread

     Allocates and registers a new `scheduler` and its `lifecycle` object.

     `scheduler::make()` calls are the only way to make a new scheduler. The 
     returned allocated `std::unique_ptr<scheduler::lifecycle>` contains the new 
     scheduler. Said scheduler can be retrieved as a reference by calling method 
     `lifecycle::scheduler()`. 

     Unless there is a very pressing reason, a scheduler accessed with 
     `hce::schedule()` or via the threadpool with `hce::threadpool::schedule()` 
     should be sufficient for all user needs. Therefore it is unlikely a user 
     will need to manually call this function.

     @param c optional config unique pointer to configure the runtime behavior of the scheduler
     @return an allocated lifecycle unique pointer containing the scheduler shared pointer
     */
    static std::unique_ptr<lifecycle> make(
            hce::config::scheduler::config c = {});

    /**
     This can only return `true` when called by a code evaluating in a coroutine 
     scheduled on the the scheduler.

     @return `true` if calling thread is executing an installed scheduler, else `false`
     */
    static bool in();

    /**
     @brief retrieve the calling thread's running scheduler 

     WARNING: it is an ERROR to call this function when if 
     `scheduler::in() == false`

     @return a scheduler reference
     */
    static scheduler& local();

    /**
     @brief retrieve some running scheduler

     Prefer `scheduler::local()`, falling back to `scheduler::global::service`.

     Useful when some scheduler is required, but a specific scheduler is not. 
     Additionally, operating on the current thread's scheduler (with 
     `scheduler::local()`), where possible, mitigates inter-thread communication 
     delays. Hence, this is a useful function for building generic higher level 
     operations which require scheduling.

     @return a scheduler reference
     */
    static scheduler& get();

    /// compare two schedulers, equality is always memory address equality
    bool operator==(const scheduler& rhs) const;
    
    /// contrast two schedulers, inequality is always memory address inequality
    bool operator!=(const scheduler& rhs) const;

    /// return a copy of this scheduler's shared pointer by conversion
    operator std::shared_ptr<scheduler>();

    /// return a copy of this scheduler's weak pointer by conversion
    operator std::weak_ptr<scheduler>();

    /// return the scheduler's configuration
    const hce::config::scheduler::config config() const;
    
    /**
     @return the scheduler thread's log level
     */
    int loglevel() const;

    /// return the state of the scheduler
    state status() const;

    /**
     @brief access a heuristic for the scheduler's active workload 

     This value only accounts for actively scheduled coroutines executing or 
     waiting to execute. block() worker threads and blocked (awaiting) 
     coroutines are not considered.

     @return the count of coroutines executing and waiting to execute
     */
    size_t scheduled_count() const;

    /***
     @brief schedule a single coroutine and return an awaitable to await the `co_return`ed value

     `void` is a valid return type for the given `hce::co<T>` (`hce::co<void>`), 
     in which case the returned awaitable should be called with `co_await` but 
     no value shall be assigned from the result of the statement.

     Scheduling order is not guaranteed to be FIFO (first in, first out). This 
     is not because of a piority mechanism, but because scheduling is done 
     based on throughput efficiency and *not* ordering. This includes using 
     lockless batch scheduling, which may incidentally cause coroutines to 
     execute out of order. Ordering can be enforced by using awaitable 
     mechanisms to block coroutines and synchronize operations.

     @param co a coroutine to schedule 
     @param p optional scheduling policy configuration
     @return an awaitable which when `co_await`ed will join with and return the result of the completed coroutine
     */
    template <typename T>
    inline hce::awt<T> schedule(hce::co<T> co) {
        hce::awt<T> awt;

        if(co) [[likely]] {
            if(co.done()) [[unlikely]] {
                throw done_coroutine_exception(&co);
            } else [[likely]] {
                auto j = new hce::scheduler::joiner<T>(co);

                // returned awaitable resumes when the coroutine handle is destroyed 
                awt = hce::awt<T>(j);
                schedule_(co.release());
            }
        } else [[unlikely]] {
            throw null_coroutine_exception(&co);
        }

        return awt;
    }

    using function_t = void*(*)(void*);

    /**
     @brief a shim function which bridges coroutine scheduling with a normal function
     */
    hce::awt<void*> schedule(function_t f, void* arg);

    /**
     When this awaitable returns from being `co_await`ed, the calling coroutine 
     will be executing on this scheduler.

     WARNING: awaiting the returned awaitable from a system thread will do 
     nothing.

     @return an awaitable capable of migrating the awaiting coroutine to this scheduler 
     */
    migrater migrate();
 
private:
    // manages detached awaitables
    struct orphanage {
        orphanage();
        void orphan(hce::awaitable::interface*);
        void graduate(hce::awaitable::interface*);
        void wait();

        hce::spinlock lk_; 
        bool waiting_ = false;

        // detached awaitables
        std::set<hce::awaitable::interface*> awts_;
       
        // condition for waiting on detached coroutines
        std::condition_variable_any cv_;

    };

    scheduler(const hce::config::scheduler::config& cfg);

    // finish initializing and configuring the scheduler
    void finalize_(std::shared_ptr<scheduler>& self);

    // handle validation is done at a higher level
    void schedule_(std::coroutine_handle<> h);

    /*
     Suspend the scheduler. 

     Pauses operations on the scheduler and causes calls to run() to return 
     early.
     */
    void suspend_();

    /*
     Resumes a suspended scheduler. 
     */
    void resume_();

    /*
     Initialize the halt process in the scheduler. After this is called the 
     scheduler will begin communicating with the `lifecycle::service` to 
     negotiate a clean halted of the process.

     This operation ends all current and future coroutine execution on the 
     scheduler. However, this will not return until all previously scheduled 
     coroutines are completed.
     */
    void halt_();

    /* 
     Reset scheduler state flags, etc. Does not reset scheduled coroutine 
     queues. 
    
     This method can ONLY be safely called by the constructor or run() because 
     access to these values is always unsynchronized.
     */
    void reset_flags_();
 
    // notify caller of run() that resume() has been called 
    void resume_notify_();
   
    /* 
     Notify caller of run() that operations are potentially available and 
     state needs to be rechecked.
     */
    void coroutines_notify_();

    /*
     Execute coroutines continuously. This processing loop is highly optimized, 
     and contains a variety of comments to explain its design.

     It is an ERROR if this is called inside another scheduler. 

     It is an ERROR if this is called more than once by a scheduler.
     */
    void run();

    // synchronization primative, marked mutable for use in const methods.
    mutable hce::spinlock lk_;

    // the scheduler configuration
    const hce::config::scheduler::config config_;

    // the current lifecycle state of the scheduler
    state state_; 
                  
    // the count of actively executing coroutines in this scheduler's run()
    size_t batch_size_; 

    // flag for when scheduler::resume() is called
    bool waiting_for_resume_;
    
    // flag for when scheduled operation state changes
    bool waiting_for_coroutines_; 
  
    // condition for when scheduler::resume() is called
    std::condition_variable_any resume_cv_;

    // condition for when scheduled operation state changes
    std::condition_variable_any coroutines_cv_;

    // holds detached awaitable memory
    orphanage orphanage_;

    // Queue holding scheduled coroutine handles. Simpler to just use underlying 
    // std::coroutine_handle than to utilize conversions between 
    // hce::coroutine and hce::co<T>. This object is a unique_ptr because it is 
    // routinely swapped between this object and the stack memory of the caller 
    // of scheduler::run().
    //
    // thread_local memory caching isn't used for allocating the queue itself,
    // there's no reason to pull memory from the cache for something that is 
    // generally allocated for an entire process' lifecycle.
    hce::detail::scheduler::coroutine_queue coroutine_queue_;

    // a weak_ptr to the scheduler's shared memory
    std::weak_ptr<scheduler> self_wptr_;

    friend struct hce::awaitable::interface;
};

namespace priority {

/**
 @brief manages schedulers configured for priority 

 If the user requires prioritized scheduled work, they can use this object to 
 enforce thread prioritization on scheduled coroutines.
 */
struct scheduler : printable {
    virtual ~scheduler();

    static std::string info_name();
    std::string name() const;

    /**
     @brief construct a priority scheduler with an explicity configuration

     Thread priority in the provided configuration is the base priority of the 
     lowest priority hce::scheduler. Managed hce::schedulers have ascending 
     thread priority past the base priority.

     Thread priority is typically going to take a scheduling policy like 
     SCHED_FIFO or SCHED_RR, not SCHED_OTHER.

     If soft realtime is desired, run the code in a kernel with PREEMPT_RT 
     patches applied and specify the SCHED_FIFO or SCHED_RR thread policy and 
     ensure the right cap nice policies are set for your process.

     @param config the scheduler configuration
     */
    static std::unique_ptr<priority::scheduler> make(
            const hce::config::scheduler::config& config);
       
    /// acquire the scheduler associated with a given policy's priority
    hce::scheduler& get_scheduler(hce::config::scheduler::priority::policy policy={});

private:
    scheduler();

    hce::config::scheduler::config base_cfg_;
    hce::spinlock lk_;
    std::vector<std::shared_ptr<hce::scheduler::lifecycle>> schedulers_;
};

} // priority

/**
 @brief call schedule() on a scheduler
 @param as arguments for scheduler::schedule()
 @return result of scheduler::schedule()
 */
template <typename... As>
inline auto schedule(As&&... as) {
    return scheduler::get().schedule(std::forward<As>(as)...);
}

}
