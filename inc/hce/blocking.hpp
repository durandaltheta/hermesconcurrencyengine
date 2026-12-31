#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 
#include <memory>
#include <type_traits>
#include <thread>
#include <vector>

#include "hce/base.hpp"
#include "hce/owner.hpp"
#include "hce/utility.hpp"
#include "hce/service.hpp"
#include "hce/alloc.hpp"
#include "hce/printable.hpp"
#include "hce/type.hpp"
#include "hce/atomic.hpp"
#include "hce/circular_buffer.hpp"
#include "hce/synchronized_list.hpp"
#include "hce/coroutine.hpp"
#include "hce/scheduler.hpp"
#include "hce/blocking/config.hpp"

namespace hce {
namespace detail {
namespace blocking {

struct task {
    typedef void(*resume_awt_f)(task*);

    void* result = nullptr; // type erased allocated pointer
    void* awt = nullptr; // type erase awaitable
    hce::unique_ptr<hce::thunk> operation;
    resume_awt_f resume_awt = nullptr;

    static void call(task*);
};

using utask = std::unique_ptr<task>;
using utask_list = synchronized_list<utask>;

// sync operations are lockfree because they are allocated on the same thread 
// as the caller and are immediately complete (no interthread communication 
// required)
template <typename T>
struct sync_partial : 
    public hce::awaitable::lockable<
        hce::lockfree,
        hce::awt_interface<T>>
{
    template <typename... As>
    sync_partial(As&&... as) : 
        hce::awaitable::lockable<
            hce::lockfree,
            hce::awt_interface<T>>(
                lf_,
                hce::awaitable::await::policy::defer,
                hce::awaitable::resume::policy::lock),
        t_(std::forward<As>(as)...) 
    { 
        this->set_on_destroy(*this);
        this->set_get_result(&sync_partial::get_result_impl);
    }

    static T get_result_impl(void* v) { 
        auto self = (sync_partial<T>*)v;
        return std::move(self->t_); 
    }

private:
    hce::lockfree lf_;
    T t_;
};

template <>
struct sync_partial<void> : public 
        hce::awaitable::lockable<
            hce::lockfree,
            hce::awt_interface<void>>
{
    sync_partial() :
        hce::awaitable::lockable<
            hce::lockfree,
            hce::awt_interface<void>>(
                lf_,
                hce::awaitable::await::policy::defer,
                hce::awaitable::resume::policy::lock)
    { 
        this->set_on_destroy(*this);
    }

private:
    hce::lockfree lf_;
};

// async operations require a lock because they are used to communicate across
// thread boundaries
template <typename T>
struct async_partial : 
    public hce::awaitable::lockable<
        hce::spinlock,
        hce::awt_interface<T>>
{
    async_partial() : 
        hce::awaitable::lockable<
            hce::spinlock,
            hce::awt_interface<T>>(
                lk_,
                hce::awaitable::await::policy::defer,
                hce::awaitable::resume::policy::lock),
        ready_(false)
    { 
        this->set_on_destroy(*this);
        this->set_on_ready(&async_partial::on_ready_impl);
        this->set_on_resume(&async_partial::on_resume_impl);
        this->set_get_result(&async_partial::get_result_impl);
    }

    static bool on_ready_impl(void* v) { 
        auto self = (async_partial<T>*)v;
        return self->ready_; 
    }

    // this will never be called *except* in cases where m!=nullptr
    static void on_resume_impl(void* v, void* m) { 
        auto self = (async_partial<T>*)v;
        self->ready_ = true;
        auto t = (task*)m;
        self->t_.reset((T*)(t->result));
        delete t;
    }

    static T get_result_impl(void* v) { 
        auto self = (async_partial<T>*)v;
        return std::move(*self->t_); 
    }

private:
    hce::spinlock lk_;
    bool ready_;
    std::unique_ptr<T> t_;
};

template <>
struct async_partial<void> : 
    public hce::awaitable::lockable<
        hce::spinlock,
        hce::awt_interface<void>>
{
    async_partial() : 
        hce::awaitable::lockable<
            hce::spinlock,
            hce::awt_interface<void>>(
                lk_,
                hce::awaitable::await::policy::defer,
                hce::awaitable::resume::policy::lock),
        ready_(false)
    { 
        this->set_on_destroy(*this);
        this->set_on_ready(&async_partial::on_ready_impl);
        this->set_on_resume(&async_partial::on_resume_impl);
    }

    static bool on_ready_impl(void* v) { 
        auto self = (async_partial<void>*)v;
        return self->ready_; 
    }

    static void on_resume_impl(void* v, void* m) { 
        auto self = (async_partial<void>*)v;
        self->ready_ = true; 
        auto t = (task*)m;
        delete t;
    }

private:
    hce::spinlock lk_;
    bool ready_;
};

template <typename RETURN_TYPE>
inline void resume_async_awt_impl(hce::detail::blocking::task* task) {
    ((async_partial<RETURN_TYPE>*)(task->awt))->resume(task);
}

template <>
inline void resume_async_awt_impl<void>(hce::detail::blocking::task* task) {
    ((async_partial<void>*)(task->awt))->resume(task);
}

}
}

/**
 @brief singleton service maintaining worker threads for executing blocking calls

 Much attention is paid to the design of this object because threads are 
 expensive:
 - their memory cost is larger than most user objects (due to stack size and `thread_local`s)
 - they require system calls for startup and shutdown 

 Instead this mechanism launches threads which listen for tasks over a private 
 synchronized queue, shutting down only when necessary.

 Several layers of optimization exist in order to limit the amount of worker 
 threads that need to get created/destroyed as well as limiting process-wide 
 lock contention:
 - block() checks if the current thread is a scheduler. If it isn't, the Callable 
 is immediately invoked.
 - a thread_local, lockless cache is used to hold reusable worker threads 
 capable of invoking Callables which can be drawn upon to invoke Callables.
 - a process-wide pool of reusable workers is maintained by this object which 
 can be drawn upon to invoke Callables.
 - if none of the previous options are available a new worker thread is 
 created/destroyed as necessary to execute the Callable
 */
struct blocking : public hce::service<blocking>, public hce::printable {
    virtual ~blocking();
    static std::string info_name();
    std::string name() const;

    /**
     This value is determined by:
     hce::config::blocking::reusable_block_worker_cache_size()

     This value represents the process-wide limit of reusable worker threads 
     maintained by this `service` object. This value only represents the count 
     of threads this mechanism will *persist* between calls to `block()`. As 
     many worker threads as necessary will be spawned and destroyed.

     @return the maximum count of `block()` worker threads the service will persist
     */
    size_t worker_cache_size() const;

    /**
     @return the total count of worker threads spawned for blocking operations in the entire process
     */
    size_t worker_count() const;

    /**
     @brief shutdown, join, destruct and deallocate all workers in the process-wide cache 
     */
    void clear_worker_cache();

    /**
     @brief execute a Callable on a dedicated thread (if necessary) and block the co_awaiting coroutine or calling thread until the Callable returns

     A Callable is any function, Functor, lambda or std::function. Simply, it is 
     anything that is invokable with the parenthesis `()` operator.

     This allows for executing arbitrary blocking code (which would be unsafe to 
     do in a coroutine!) via a mechanism which *is* safely callable from within
     a coroutine. A coroutine can `co_await` the result of the `block()` (or if 
     not called from a coroutine, just assign the awaitable to a variable of the 
     resulting type). 

     In a coroutine (with the high level `hce::blocking::block()` call):
     ```
     T result = co_await hce::blocking::block(my_function_returning_T, arg1, arg2);
     ```

     If the caller is already executing in a thread managed by another call to 
     `block()`, or if called outside of an `hce` coroutine, the Callable will be 
     executed immediately on the *current* thread.

     Otherwise the user Callable will execute on a dedicated thread, and won't 
     have direct access to the caller's local scheduler or coroutine. IE, 
     `hce::scheduler::in()` and `hce::coroutine::in()` will return `false`. 
     Access to the source scheduler will have to be manually given by user code 
     somehow.

     If the caller of `block()` immediately awaits the result then the given 
     Callable can safely access values owned by the coroutine's body (or values 
     on a thread's stack if called outside of a coroutine) by reference, because 
     the caller of `block()` will be blocked while awaiting.

     @param cb a function, Functor, lambda or std::function
     @param as arguments to cb
     @return an awaitable returning the result of the Callable 
     */
    template <typename Callable, typename... As>
    inline awt<hce::function_return_type<Callable,As...>> 
    block(Callable&& cb, As&&... as) {
        typedef hce::function_return_type<Callable,As...> RETURN_TYPE;
        using isv = typename std::is_void<RETURN_TYPE>;

        return block_(
            std::integral_constant<bool,isv::value>(),
            std::forward<Callable>(cb),
            std::forward<As>(as)...);
    }

private:
    // block worker thread 
    struct worker;

    // awaitable implementation for returning an immediately available value
    template <typename T>
    struct sync : public 
            hce::detail::blocking::sync_partial<T>
    {
        template <typename... As>
        sync(As&&... as) : 
            hce::detail::blocking::sync_partial<T>(
                std::forward<As>(as)...)
        { 
            this->set_on_destroy(*this);
        }

        ~sync() { }
        
        static inline std::string info_name() { 
            return type::templatize<T>("hce::blocking::sync"); 
        }

        inline std::string name() const { return sync<T>::info_name(); }
    };

    // awaitable implementation for returning an asynchronously available value
    template <typename T>
    struct async : public 
           hce::detail::blocking::async_partial<T>
    {
        async() : 
            hce::detail::blocking::async_partial<T>(),
            // on construction get a worker
            wkr_(hce::service<blocking>::get().checkout_worker_())
        { 
            this->set_on_destroy(*this);
        }

        ~async() {
            // return the worker to its scheduler
            if(wkr_) [[likely]] { 
                hce::service<blocking>::get().checkin_worker_(std::move(wkr_));
            }
        }
        
        static inline std::string info_name() { 
            return type::templatize<T>("hce::blocking::async"); 
        }

        inline std::string name() const { return async<T>::info_name(); }

        // return the contractor's worker
        inline blocking::worker& worker() { return *wkr_; }

    private:
        std::unique_ptr<blocking::worker> wkr_;
    };

    struct worker : public printable {
        worker();
        virtual ~worker();
        static std::string info_name();
        std::string name() const;

        // schedule an operation 
        void schedule(hce::detail::blocking::utask&& operation);

        // true if the calling thread is this worker's thread
        bool is_current() const;

        // worker thread scheduler run function
        static void run_(hce::detail::blocking::utask_list* tasks);

        // Blocking operation queue. No reason to use thread_local cache
        // for hce::thunk, because it would be essentially doing a one-way 
        // memory steal from the scheduler thread to the block thread.
        //
        // However, it's fine that the object itself use the 
        // `pool_allocator` as its allocator, because list node memory will 
        // be managed and reused inside the object no matter which thread 
        // allocates the initial memory.
        hce::detail::blocking::utask_list tasks_;

        // operating system thread
        std::thread thd_;
    };

    blocking();

    // retrieve a worker thread from the service to execute blocking operations on
    std::unique_ptr<worker> checkout_worker_();

    // return a worker to the service when blocking operation is completed
    void checkin_worker_(std::unique_ptr<worker>&& w);

    template <typename Callable, typename... As>
    inline hce::awt<hce::function_return_type<Callable,As...>>
    block_(std::false_type, Callable&& cb, As&&... as) {
        typedef hce::function_return_type<Callable,As...> T;

        if(hce::coroutine::in()) {
            // construct an asynchronous awaitable implementation
            auto ai = new blocking::async<T>();
            auto& wkr = ai->worker();
            hce::thunk* th = hce::allocate<hce::thunk>(1);  // raw memory
            auto task = new hce::detail::blocking::task(
                    nullptr,
                    ai,
                    hce::unique_ptr<hce::thunk>(th),
                    &hce::detail::blocking::resume_async_awt_impl<T>);

            hce::alloc::construct_thunk_ptr(
                th,
                [task,
                 cb=std::forward<Callable>(cb),
                 ... as=std::forward<As>(as)]() mutable -> void {
                    task->result = (void*)new T(cb(std::forward<As>(as)...));
                });

            // construct the operation and send to the worker
            wkr.schedule(hce::detail::blocking::utask(task));

            // return an awaitable to await the result of the blocking call
            return hce::awt<T>(ai);
        } else {
            // we own the thread already, call cb immediately and return the 
            // result
            return hce::awt<T>(new blocking::sync<T>(
                cb(std::forward<As>(as)...)));
        }
    }

    // void return specialization 
    template <typename Callable, typename... As>
    inline hce::awt<void>
    block_(std::true_type, Callable&& cb, As&&... as) {
        if(hce::coroutine::in()) {
            auto ai = new blocking::async<void>();
            auto& wkr = ai->worker(); 
            hce::thunk* th = hce::allocate<hce::thunk>(1);  // raw memory
            auto task = new hce::detail::blocking::task(
                    nullptr,
                    ai,
                    hce::unique_ptr<hce::thunk>(th),
                    &hce::detail::blocking::resume_async_awt_impl<void>);

            hce::alloc::construct_thunk_ptr(
                th, 
                [cb=std::forward<Callable>(cb),
                 ... as=std::forward<As>(as)]() mutable -> void {
                    cb(std::forward<As>(as)...);
                });

            wkr.schedule(hce::detail::blocking::utask(task));
            return hce::awt<void>(ai);
        } else {
            cb(std::forward<As>(as)...);
            return hce::awt<void>(new blocking::sync<void>);
        }
    }

    // synchronize checkin/checkout of workers
    mutable hce::spinlock lk_;

    // count of threads executing blocking operations
    size_t worker_active_count_; 

    /*
     Queue of reusable block workers threads. When a blocking operation 
     finishes, and the thread_local worker cache is full, the worker thread that 
     executed the operation will be placed in this queue if there is room. 
     */
    hce::circular_buffer<std::unique_ptr<worker>> worker_cache_;

    // Workers that must be destroyed from a different thread (self-destruction avoided)
    std::vector<std::unique_ptr<worker>> deferred_destroy_;

    friend struct hce::owner<blocking>;
};

/**
 @brief call a Callable on a thread that is not running a coroutine 
 @param cb a Callable function, function pointer, Functor or lambda
 @param as arguments for the callable
 @return an awaitable for the result of the callable
 */
template <typename Callable, typename... Args>
inline hce::awt<hce::function_return_type<Callable,Args...>> 
block(Callable&& cb, Args&&... args) {
    return hce::service<blocking>::get().block(
        std::forward<Callable>(cb),
        std::forward<Args>(args)...);
}

}
