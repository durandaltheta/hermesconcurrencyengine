#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 
// c++
#include <utility>
#include <atomic>
#include <map>
#include <optional>

// local
#include "hce/utility.hpp"
#include "hce/atomic.hpp"
#include "hce/printable.hpp"
#include "hce/fatal.hpp"
#include "hce/list.hpp"
#include "hce/circular_buffer.hpp"
#include "hce/scheduler.hpp"

namespace hce {
namespace channel {

/// result of a channel try operation
enum result {
    closed = 0, /// channel is closed
    failure, /// channel operation failed (not available or cancelled)
    success /// channel operation success
};

/**
 @brief interface for coroutine-safe channel implementations
 */
template <typename T>
struct interface : printable {
    virtual ~interface(){}

    /// type_info of the implementation
    virtual const std::type_info& type_info() const = 0;

    /// function which locks the channel that provided the function
    typedef void(*lock_f)(hce::channel::interface&);

    /// retrieve the lock function
    virtual lock_f get_lock_impl() = 0;

    /// function which unlocks the channel that provided the function
    typedef void(*unlock_f)(hce::channel::interface&);

    /// retrieve the unlock function
    virtual unlock_f get_unlock_impl() = 0;

    /**
     @brief maximum capacity of stored value cache 

    Typical implementation expectations:
    >0 == buffer of a specific maximum size
    0 == buffer of no size (direct point to point data transfer)
    <0 == buffer of unlimited size
     */
    virtual int size() const = 0;

    /// current size of the stored value cache
    virtual int used() const = 0;

    /// return true if implementation is closed, else false
    virtual bool closed() const = 0;

    /// close the implementation, causing future sends/receives to fail
    virtual void close() = 0;

    /// send a lvalue copy, awaitable returning true on success, else false
    virtual hce::awt<bool> send(const T& t) = 0;

    /// send a rvalue copy, awaitable returning true on success, else false
    virtual hce::awt<bool> send(T&& t) = 0;

    /**
     @brief receive a value
     @return awaitable returning true on success, else false
     */
    virtual hce::awt<bool> recv(T& t) = 0;

    /// attempt to send a lvalue copy
    virtual hce::yield<channel::result> try_send(const T& t) = 0;

    /// attempt to send a rvalue copy
    virtual hce::yield<channel::result> try_send(T&& t) = 0;

    /**
     @brief attempt to receive a value
     @return awaitable returning true a result 
     */
    virtual hce::yield<channel::result> try_recv(T& t) = 0;

    /// interface for cancellable operations
    struct cancellable_t {
        cancellable_t(const cancellable_t&) = delete;
        cancellable_t(cancellable_t&&) = delete;
        virtual ~cancellable_t();
        cancellable_t& operator=(const cancellable_t&) = delete;
        cancellable_t& operator=(cancellable_t&&) = delete;

        /// return an awaitable for a cancellable send 
        virtual hce::awt<channel::result> send(const T& t) = 0;

        /// return an awaitable for a cancellable send 
        virtual hce::awt<channel::result> send(T&& t) = 0;

        /// return an awaitable for a cancellable recv
        virtual hce::awt<channel::result> recv(T& t) = 0;

        /// cancel the cancellable awaitable
        virtual void cancel(hce::awt<channel::result> awt) = 0;
    };

    virtual cancellable_t& cancellable() = 0;
};

namespace detail {

template <typename T>
inline void pointer_send(void* destination, void* source) {
    typedef unqualified<T> U;

    // compiler knows how to select lvalue or rvalue copy since all necessary 
    // type information is available
    *((U*)destination) = std::forward<T>(*((U*)(source))); 
}

template <typename T>
inline void circular_buffer_send(void* destination, void* source) {
    typedef unqualified<T> U;
    typedef hce::circular_buffer<U> BUFFER;
    // compiler knows how to select lvalue or rvalue copy since all necessary 
    // type information is available
    ((BUFFER*)destination)->emplace(std::forward<T>(*((U*)(source)))); 
}

template <typename T>
inline void circular_buffer_recv(void* destination, void* source) {
    typedef hce::circular_buffer<T> BUFFER;
    // is always a move operation
    *((T*)destination) = std::move(((BUFFER*)source)->front());
    ((BUFFER*)source)->pop();
}

template <typename T, typename LIST>
inline void list_send(void* destination, void* source) {
    typedef unqualified<T> U;
    // compiler knows how to select lvalue or rvalue copy since all necessary 
    // type information is available
    ((LIST*)destination)->emplace_back(std::forward<T>(*((U*)(source)))); 
}

template <typename T, typename LIST>
inline void list_recv(void* destination, void* source) {
    auto& que = *((LIST*)source);
    // is always a move operation
    *((T*)destination) = std::move(que.front());
    que.pop();
}

/*
 The actual copy/move of data T from source to destination is abstracted by this 
 object because copy/move semantics can be preserved without having to compile 
 both variants (which is potentially invalid for arbitrary types T).

 This object requires a function pointer to do the data transfer. This function 
 pointer can be for either a deep or shallow copy, as required by the usecase 
 that constructs it.

 Rather than accepting void*, the constructor and `send()` accept any source 
 or destination pointer type and will cast implicitly for the user.
 */
struct transfer {
    typedef void (*op_f)(void*,void*);

    template <typename T>
    transfer(op_f op, T* source) : op_(op), source_((void*)source) { }


    template <typename T>
    inline void send(T* destination) {
        op_((void*)destination, source_);
    }

private:
    void (*op_)(void*,void*);
    void* source_;
};

template <typename LOCK>
struct base_send_interface : 
    hce::awaitable::lockable<
        LOCK,
        awt_interface<bool>>
{
    base_send_interface(LOCK& lk, transfer t) : 
        hce::awaitable::lockable<
            LOCK,
            awt_interface<bool>>(
                lk,
                hce::awaitable::await::policy::defer,
                hce::awaitable::resume::policy::no_lock),
        tx(t)
    { 
        this->set_on_resume(&base_send_interface::on_resume_impl);
        this->set_get_result(&base_send_interface::get_result_impl);
        this->set_on_destroy(*this);
    }

    static void on_resume_impl(void* v, void* m) {
        auto self = (base_send_interface*)v;
        if(m) [[likely]] {
            // m is destination
            self->tx.send(m);
            self->success = true;
        }
    }

    static bool get_result_impl(void* v) { 
        auto self = (base_send_interface*)v;
        return self->success; 
    }

    bool success = false;
    transfer tx;
};

template <typename LOCK>
struct base_recv_interface : 
    hce::awaitable::lockable<
        LOCK,
        awt_interface<bool>>
{
    base_recv_interface(LOCK& lk, void* d) : 
        hce::awaitable::lockable<
            LOCK,
            awt_interface<bool>>(
                lk,
                hce::awaitable::await::policy::defer,
                hce::awaitable::resume::policy::no_lock),
        destination(d)
    { 
        this->set_on_resume(&base_recv_interface::on_resume_impl);
        this->set_get_result(&base_recv_interface::get_result_impl);
        this->set_on_destroy(*this);
    }

    static void on_resume_impl(void* v, void* m) {
        auto self = (base_recv_interface*)v;
        if(m) [[likely]] {
            // m is transfer struct
            ((transfer*)m)->send(self->destination);
            self->success = true;
        }
    }

    static bool get_result_impl(void* v) { 
        auto self = (base_recv_interface*)v;
        return self->success; 
    }

    bool success = false;
    void* destination = nullptr;
};

} // detail 
} // channel 
} // hce
