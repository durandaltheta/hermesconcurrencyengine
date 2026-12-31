#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 

#include <coroutine>
#include <ostream>

#include "hce/printable.hpp"
#include "hce/type.hpp"
#include "hce/alloc.hpp"
#include "hce/fatal.hpp"

namespace hce {

/**
 @brief complex awaitables inherit shared functionality defined here

 `hce::awaitable` objects cannot be used by themselves, they must be inheritted 
 by another object (IE, `hce::awt<T>`) which implements the `await_resume()` 
 method.

 `hce::awaitable` objects are transient, they are not copiable and are intended 
 to not stay in existence long. Their intended usage is to either `co_await` the 
 result (if in a coroutine), immediately convert to output `T` (or let the 
 awaitable go out of scope, blocking the thread or the operation completes).

 This object manages an implementation of an interface. It does this as a type 
 erasure strategy that allows for maintenance of a single unique pointer type. 
 It can be a bit awkward to write new implementations, but the higher level 
 objects and utilities in this library should accomodate most user needs without 
 requiring the user to implement their own.
 */
struct awaitable : public printable {
    struct await {
        /// determines how locking is accomplished by an awaiter of an awaitable
        enum policy {
            adopt, //< assume the lock is already locked
            defer //< assume the lock is unlocked but lock it when necessary
        };
    };

    struct resume {
        /// determines how locking is accomplished by a caller of awaitable::resume()
        enum policy {
            adopt, //< assume lock is held during resume(), unlocking when done
            lock, //< lock during resume(), unlocking when done
            no_lock //< neither lock nor unlock during resume()
        };
    };

    /**
     @brief interface for an awaitable's implementation 

     Implements methods required by an awaitable to function in a simultaneously 
     coroutine-safe and thread-safe way. 

     This object is quite complex. The easiest way to understand it is to 
     realize that various blocking operations need to have an object which 
     implement this interface, because this mechanism is responsible for 
     implementating generic and safe coroutine AND thread blocking operations.

     The functions are used within *other* functions which can be 
     considered this object's "true" API.

     IE, the following are called indirectly by the compiler when the `co_await` 
     keyword is used:
     - bool await_ready() 
     - void await_suspend(std::coroutine_handle<> h)

     The following are called by completed operations to notify the awaitable 
     it can unblock:
     - void resume()

     Some mechanisms require an implementation. Examples:
     - set_on_destroy()
     - await_policy() & set_await_policy()
     - resume_policy() & set_resume_policy()
     - lock() & set_lock() // if await or resume policy locks
     - unlock() & set_unlock() // if await or resume policy unlocks

     Typically, an implementation of interface doesn't need to directly 
     implement every call every setter, it can inherit a sequence of partial 
     sub-implementations which call the setters. For example, implementations of 
     `lock()`, `unlock()` and the locking policies are provided by partial 
     implementation `awaitable::lockable<INTERFACE,LOCK>`, which can be 
     inheritted by other objects.
     */
    struct interface {
        interface();
        interface(const interface& rhs) = delete;
        interface(interface&& rhs) = delete;
        ~interface();

        /// a function which can destroy the implementation when passed `this`
        typedef void(*on_destroy_f)(void*);

        /// the default destroy function
        static void on_destroy_default(void*);

        /**
         @brief set the destructor function based on the argument type. 

         This mechanism allows for avoid virtual destructors. Virtual tables 
         are heavier and slower than pure function pointers.

         The method set by this method will be called when the owning 
         hce::awaitable destroys it.

         This should be called by the final implementation's constructor:
         ```
         struct my_type : hce::awaitable::interface {
            my_type() {
                set_on_destroy(*this);
                // ...
            }
            // ...
         };
         ```
         */
        template <typename CRTP> 
        void set_on_destroy(const CRTP& /* no-op */) {
            on_destroy_ = [](void* v) { ((CRTP*)v)->~CRTP(); };
        }
       
        /// return the destroy function to the caller
        on_destroy_f get_on_destroy() const { return on_destroy_; }

        void* operator new(std::size_t n) noexcept;
        void operator delete(void* ptr) noexcept;
        
        interface& operator=(const interface& rhs) = delete;
        interface& operator=(interface&& rhs) = delete;

        /// return true if this has been co_await/thread awaited, else false
        bool awaited();

        /// called by the awaitable's await_ready()
        bool await_ready();

        /// called by awaitable's await_suspend()
        void await_suspend(std::coroutine_handle<> h);

        /**
         @brief unblock and resume a suspended operation 

         This should be called by a different coroutine or thread.

         Calling this method will allow the unblock the thread or suspended 
         coroutine (`co_await` will return to its caller). 

         @param m arbitary memory passed to on_resume()
         */
        void resume(void* m);

        /**
         This value is necessary to introspect when determining how lock() needs
         to be called by the `co_await`er.

         @return the lock policy for the `co_await`er
         */
        await::policy await_policy() const { return await_policy_; }

        /// set the await policy
        void set_await_policy(await::policy p) { await_policy_ = p; }

        /**
         This value is necessary to introspect when determining how lock() needs
         to be called by the `resume()`er.

         @return the lock policy for the `resume()`er
         */
        resume::policy resume_policy() const { return resume_policy_; }

        /// set the resume policy
        void set_resume_policy(resume::policy p) { resume_policy_ = p; }

        /// a function which can lock when passed `this`
        typedef void(*lock_f)(void*);

        /// a function which can unlock when passed `this`
        typedef void(*unlock_f)(void*);

        /// acquire the awaitable's lock
        void lock() { lock_(this); }

        /// set the lock function
        void set_lock(lock_f l) { lock_ = l; }

        /// release the awaitable's lock
        void unlock() { unlock_(this); }

        /// set the unlock function
        void set_unlock(unlock_f l) { unlock_ = l; }

        /// function capable of sending a resumed coroutine to its destination 
        /// when passed `this` and the coroutine
        typedef void(*to_destination_f)(void*, std::coroutine_handle<>);

        /**
         This is called during resume() with the suspended coroutine handle, and
         is responsible for scheduling the handle for execution. IE, the handle 
         is ready to have its `resume()` method called.

         The lock is unlocked during this call.
         */
        void to_destination(std::coroutine_handle<> h) { to_destination_(this, h); }

        /**
         This should *NOT* need to be called typically in production code. 

         The default implementation is fully functional. It is provided via 
         an interface for alternative implementations and testing.
         */
        void set_to_destination(to_destination_f td) { to_destination_ = td; }

        /// the default to_destination_f implementation
        static void to_destination_default(void*, std::coroutine_handle<> h);

        /**
         @brief returns whether the operation can resume immediately or not 

         This operation is where any code which needs to execute before suspend 
         should be called. The lock will be held while calling this method.
         */
        typedef bool(*on_ready_f)(void*);

        bool on_ready() { return on_ready_(this); }

        /**
         This typically does not need to be set in production code unless some 
         alternative implementation is required. Default returns true (ready).
         */
        void set_on_ready(on_ready_f f) { on_ready_ = f; }

        /// the default on_ready_f implementation (returns true)
        static bool on_ready_default(void*);

        /// a function which can do on-suspend operations when passed `this`
        typedef void(*on_suspend_f)(void*);

        /**
         @brief operation which needs to execute immediately prior to suspension

         At this point the lock will be held and hce::coroutine::in() will 
         return `false` because the awaitable has taken responsibility for 
         the coroutine handle.
         */
        void on_suspend() { on_suspend_(this); }

        /**
         This typically does not need to be set in production code unless some 
         alternative implementation is required.
         */
        void set_on_suspend(on_suspend_f f) { on_suspend_ = f; }
       
        /// the default on_suspend_f implementation
        static void on_suspend_default(void*);

        /**
         @brief called when resume()ing the suspended operation.  

         It is passed whatever arbitary memory is passed to resume(). The 
         implementation may use this memory to complete an operation in 
         whatever manner it sees fit. The lock will be held while calling this 
         method if `resume_policy() == resume::policy::lock`.

         @param m arbitrary memory
         */
        typedef void(*on_resume_f)(void*, void*);

        void on_resume(void* m) { on_resume_(this, m); }

        /**
         This typically does not need to be set in production code unless some 
         alternative implementation is required. Default does nothing.
         */
        void set_on_resume(on_resume_f f) { on_resume_ = f; }

        /// the default on_resume_f implementation (no-op)
        static void on_resume_default(void*, void*);

        /**
         @brief set the awaitable as detached 

         Orphan this awaitable to the scheduler returned by 
         `hce::scheduler::get()`. That scheduler will *block* until all orphaned 
         awaitables are completed.
         */
        void detach();

        /**
         @brief returns true if detach() was called, handling is implementation specific

         Should not be called from on_ready()/on_resume().
         */
        bool detached();

    private:
        bool awaited_ = false;
        await::policy await_policy_ = await::policy::defer;
        resume::policy resume_policy_ = resume::policy::lock;
        lock_f lock_ = nullptr;
        unlock_f unlock_ = nullptr; 
        on_destroy_f on_destroy_ = &on_destroy_default;;
        on_suspend_f on_suspend_ = &on_suspend_default;
        on_ready_f on_ready_ = &on_ready_default;
        on_resume_f on_resume_ = &on_resume_default;
        to_destination_f to_destination_ = &to_destination_default;
        detail::coroutine::this_thread* tt_ = nullptr;
        std::coroutine_handle<> handle_;
        void* destination_ = nullptr;
        void* orphanage_ = nullptr;
    };

    /**
     @brief partial implementation of awaitable::interface for a templated Lock 

     For 'lockfree' semantics, template the object to `hce::lockfree` and pass 
     an `hce::lockfree` reference to the constructor.

     Enables std::unique_lock<Lock>-like semantics.
     */
    template <typename Lock, typename INTERFACE>
    struct lockable : public INTERFACE {
        template <typename... As>
        lockable(Lock& lk, 
                 await::policy ap, 
                 resume::policy rp, 
                 As&&... as) :
            // construct INTERFACE with the remaining arguments
            INTERFACE(std::forward<As>(as)...),
            lk_(&lk),
            locked_(ap == await::policy::adopt)
        { 
            this->set_await_policy(ap);
            this->set_resume_policy(rp);
            this->set_lock(&lockable<Lock,INTERFACE>::lock_impl);
            this->set_unlock(&lockable<Lock,INTERFACE>::unlock_impl);
        }

        /// ensure lock is unlocked when we go out of scope
        ~lockable() { if(locked_){ this->unlock(); } }

    private:
        static inline void lock_impl(void* p) { 
            auto& self = *((lockable<Lock, INTERFACE>*)p);
            self.lk_->lock(); 
            self.locked_ = true;
        }

        static inline void unlock_impl(void* p) { 
            auto& self = *((lockable<Lock, INTERFACE>*)p);
            self.locked_ = false;
            self.lk_->unlock(); 
        }

        Lock* lk_;
        bool locked_; // track locked state
    };

    awaitable();
    awaitable(const awaitable&) = delete;
    awaitable(awaitable&& rhs) = default;
    
    ~awaitable();

    static inline std::string info_name() { return "hce::awaitable"; }
    inline std::string name() const { return info_name(); }
    std::string content() const override;

    awaitable& operator=(const awaitable&) = delete;
    awaitable& operator=(awaitable&& rhs) = default;

    /**
     Can't use conversion `operator bool()` because descendent awaitables are 
     implicitly convertable to a type `T`, and some fundamental types can 
     conflict with a boolean conversion. Better to have an explicit function to 
     check if the awaitable contains an implementation.

     @return true if the awaitable manages an implementation, else false
     */
    bool valid() const;
    
    /// return the underlying implementation
    interface* get() const;

    /// return the underlying implementation
    interface& implementation();

    /// destroy the implementation 
    void reset();

    /// destroy the implementation and assign a new one
    void reset(interface* i);

    /// release control of the underlying implementation pointer
    interface* release();

    /**
     Immediately called by `co_await` keyword. If it returns `true`, 
     `await_ready()` is immediately called.
     */
    bool await_ready();

    /**
     When using the `co_await` keyword, if `await_ready() == false`, this 
     function is called by the compiler with a coroutine handler capable of 
     resuming where the coroutine was suspended. Store the coroutine handle so 
     we can resume later.

     If the argument handle does not represent a coroutine (`handle == false`), 
     then the operation is on a system thread and will block the calling thread 
     instead of simply returning.
     */
    void await_suspend(std::coroutine_handle<> h);

    /**
     @brief block until awaitable is complete and cleanup the implementation

     Should not be called by a coroutine, which should first use the 
     `co_await` keyword. If previously `co_await`ed this method will cleanup the 
     operation.

     This method automatically called by the destructor.
     */
    void wait();

    /**
     @brief set the awaitable as detached 
     */
    void detach();

    /**
     @brief returns true if detach() was called 
     */
    bool detached();

protected:
    /*
     Construct an awaitable with some allocated awaitable::implementation 

     awaitables act like an `std::unique_ptr` when they are created with an 
     pointer to an implementation, they will delete their pointer when they go 
     out of scope.
     */
    template <typename IMPLEMENTATION>
    awaitable(IMPLEMENTATION* i) : 
        impl_(dynamic_cast<awaitable::interface*>(i))
    { }

private:
    struct interface_deleter {
        void operator()(interface* ptr) const noexcept;
    };

    std::unique_ptr<interface, interface_deleter> impl_;
};

/**
 @brief typed awaitable used by this library 

 This object wraps a type erased implementation of `awt<T>::interface`.

 If used by non-coroutines then converting/casting this object to its templated 
 type `T` or the object being destroyed without `co_await`ing it will block the 
 thread until the operation completes. 

 Likewise, when a coroutine `co_await`s on this object the coroutine will 
 suspend until the operation completes. If a coroutine fails to `co_await` the 
 object and it is destroyed within a coroutine then the program will terminate.

 The result of the awaitable operation is of type `T`, which will be returned 
 to a coroutine from the `co_await` expression or can be converted directly to 
 type `T` by a non-coroutine.

 Given function `awt<T> my_operation()`:

 coroutine:
 ```
 T my_t = co_await my_operation();
 ```

 non-coroutine:
 ```
 T my_t = my_operation();
 ```
 */
template <typename T>
struct awt : public awaitable {
    typedef T value_type;

    // the necessary additional operations required by an instance of awt<T>
    struct interface : public awaitable::interface {
        ~interface() { }

        ///return the final result of the `awaitable<T>`
        typedef T(*get_result_f)(void*);

        T get_result() { return get_result_(this); }

        void set_get_result(get_result_f f) { get_result_ = f; }

    private:
        get_result_f get_result_ = nullptr;
    };

    awt(){}
    awt(const awt<T>& rhs) = delete;
    awt(awt<T>&& rhs) = default;

    // must be able to cast the implementation to the required parent type
    template <typename IMPLEMENTATION>
    awt(IMPLEMENTATION* i) : awaitable(dynamic_cast<interface*>(i)) { }

    ~awt(){ }
    
    inline awt& operator=(const awt<T>& rhs) = delete;
    inline awt& operator=(awt<T>&& rhs) = default;

    static inline std::string info_name() { 
        return type::templatize<T>("hce::awt"); 
    }

    inline std::string name() const { return awt<T>::info_name(); }

    /// construct an awt<T> from an interface implementation
    template <typename IMPLEMENTATION, typename... As>
    static inline awt<T> make(As&&... as) { 
        return awt<T>(new IMPLEMENTATION(std::forward<As>(as)...)); 
    }

    /**
     Return the final result of `awt<T>`. This operation is called by the 
     compiler as the result of the `co_await` keyword
     */
    inline T await_resume(){ 
        // use static_cast for speed over dynamic_cast
        return static_cast<interface&>(this->implementation()).get_result();
    }

    /**
     Inline conversion for use in standard threads where `co_await` isn't called.
     */
    inline operator T() {
        this->wait(); 
        return await_resume();
    }
};

/**
 @brief partial template specialization for awaitable with no return value 

 Coroutines must `co_await` this as usual to block (non-coroutines will block 
 when the object goes out of scope). However, no value will be returned by the 
 awaitable on resumption.

 Given function `awt<void> my_operation()`:

 coroutine:
 ```
 co_await my_operation();
 ```

 non-coroutine:
 ```
 my_operation();
 ```

 This object has the unique ability to safely wrap implementations of other 
 allocated `awt<T>::interface` implementations, with the caveat that the return 
 value `T` will not be extracted.
 */
template <>
struct awt<void> : public awaitable {
    typedef void value_type;

    struct interface : public awaitable::interface { };

    awt(){}
    awt(const awt<void>& rhs) = delete;
    awt(awt<void>&& rhs) = default;

    // don't need to ensure return type void, because this type can handle 
    // *not* returning type T and is used to type erase other awaitables
    template <typename IMPLEMENTATION>
    awt(IMPLEMENTATION* i) : awaitable(i) { }

    ~awt() { }
    
    inline awt<void>& operator=(const awt<void>& rhs) = delete;
    inline awt<void>& operator=(awt<void>&& rhs) = default;

    static inline std::string info_name() { 
        return type::templatize<void>("hce::awt"); 
    }

    inline std::string name() const { return awt<void>::info_name(); }

    /// construct an awt<T> from an interface implementation
    template <typename IMPLEMENTATION, typename... As>
    static inline awt<void> make(As&&... as) { 
        return awt<void>(new IMPLEMENTATION(std::forward<As>(as)...)); 
    }

    inline void await_resume(){ }
};

/* 
 For some reason templates sometimes need derived templates to satisfy the 
 compiler. `typename` specifiers are confusing to everyone!
 */
template <typename T>
using awt_interface = typename hce::awt<T>::interface; 

} // hce 

/// provide limited printing to support to ensure object is non-virtual
namespace std {

inline std::ostream& operator<<(std::ostream& out, const hce::awaitable& awt) {
    out << "hce::awaitable@" << &awt << "[" << awt.get() << "]";
    return out;
}

inline std::ostream& operator<<(std::ostream& out, const hce::awaitable::interface* awt) {
    out << "hce::awaitable::interface@";
    if(awt) { out << (void*)awt; }
    else { out << "nullptr"; }
    return out;
}

} // std
