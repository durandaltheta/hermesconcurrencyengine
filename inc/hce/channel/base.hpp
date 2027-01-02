#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 
// c++
#include <utility>
#include <atomic>
#include <map>
#include <optional>
#include <cstdint>

// local
#include "hce/utility.hpp"
#include "hce/atomic.hpp"
#include "hce/printable.hpp"
#include "hce/fatal.hpp"
#include "hce/list.hpp"
#include "hce/intrusive_list.hpp"
#include "hce/circular_buffer.hpp"
#include "hce/scheduler.hpp"
#include "hce/chrono.hpp"
#include "hce/timer.hpp"


namespace hce {
namespace channel {

/// differentiating operation generation
using generation = std::uint64_t;

/// result of a channel try operation
enum result {
    closed = 0, /// channel is closed
    failure, /// channel operation failed (not available or cancelled)
    success /// channel operation success
};

/// information for acquiring an awaitable
struct acquire {
    /// a function called by acquire()
    typedef bool(*acquire_f)(void*);

    /**
     Must be called outside the lock. If this returns true, the resume can 
     continue with a valid pointer (resume(!nullptr)). Otherwise resume(nullptr)
     must be called to indicate a failure.

     @return true if a cancellable node was successfully acquired, else false 
     */
    inline bool operator()() { return f(arg); }

    /// default acquire implementation
    static bool acquire_default(void* v) { return true; }

    acquire_f f = &acquire_default; /// the acquire function
    void* arg = nullptr; /// the acquire function argument
};

/// mixin for channel awaitables that need an acquire hook
template <typename INTERFACE>
struct acquireable : public INTERFACE {
    template <typename... As>
    acquireable(
            const acquire& a,
            As&&... as) : 
        INTERFACE(std::forward<As>(as)...) 
    { 
        acq_ = a;
    }

    /**
     @brief invoke the acquire
     */
    bool acquire() { return acq_(); }

private:
    hce::channel::acquire acq_;
};

// token used to hold information
struct token {
    channel::generation generation = 0;
    std::uintptr_t value = 0;
};

struct base_interface;

/// function which locks the channel that provided the function
typedef void(*lock_f)(base_interface&);

/// function which unlocks the channel that provided the function
typedef void(*unlock_f)(base_interface&);

struct base_interface : printable {
    virtual ~base_interface(){}

    /// type_info of the implementation
    virtual const std::type_info& type_info() const = 0;

    /// retrieve the lock function
    virtual lock_f get_lock_impl() = 0;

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
};

template <typename T>
struct cancellable;

/**
 @brief interface for coroutine-safe channel implementations
 */
template <typename T>
struct interface : base_interface {
    virtual ~interface(){}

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

    using cancellable_t = channel::cancellable<T>;

    /// return the channel's cancellable implementation
    virtual cancellable_t& cancellable() = 0;
};

namespace detail {

/// true if a is strictly older than b
/// works across wrap as long as no two *live* generations
/// differ by >= 2^63 (true for any real workload)
inline bool older(generation a, generation b) {
    return static_cast<std::int64_t>(a - b) < 0;
}

/// node stored in the FIFO parked list 
struct parked_node {
    parked_node() = default;

    parked_node(hce::awaitable::interface* a, channel::generation g) :
        awt(a), 
        generation(g) 
    { }

    hce::awaitable::interface* awt = nullptr;
    channel::generation generation = 0;
};

/// node stored in the cancellable intrusive list
struct parked_cancellable_node : parked_node {
    template <typename... As>
    parked_cancellable_node(As&&... as) : 
        parked_node(std::forward<As>(as)...) 
    { }

    hce::intrusive::hook hook; 
};

/// co_awaits the cancellable operation then cancels the timer.
/// The awt stays alive until `release` is resumed, so the timeout path
/// can safely call cancel on the implementation pointer.
inline hce::co<channel::result> cancellable_operation_co(
        hce::sid sid, 
        hce::awt<channel::result> awt) 
{
    auto res = co_await std::move(awt);
    hce::timer::cancel(sid);
    co_return res;
}

/// timeout path for send (lvalue or rvalue via forwarding in caller)
template <typename Cancellable>
hce::co<channel::result> timeout_send_co(
        Cancellable& ch,
        hce::awt<channel::result> op_awt,
        token* tk,
        bool own_tk,
        hce::chrono::duration dur,
        acquire acq)
{
    struct token_guard {
        token* p;
        bool own;
        ~token_guard() { if (own && p) delete p; }
    } guard{tk, own_tk};

    hce::sid sid;
    auto timeout_awt = hce::timer::start(sid, dur);
    auto joiner = hce::schedule(cancellable_operation_co(sid, std::move(op_awt)));

    if(co_await std::move(timeout_awt)) {
        bool cancelled = tk ? ch.cancel(*tk) : false;
        auto res = co_await std::move(joiner);
        co_return cancelled ? channel::result::failure : res;
    } else {
        co_return co_await std::move(joiner);
    }
}

/// timeout path for recv
template <typename Cancellable>
hce::co<channel::result> timeout_recv_co(
        Cancellable& ch,
        hce::awt<channel::result> op_awt,
        token* tk,
        bool own_tk,
        hce::chrono::duration dur,
        acquire acq)
{
    struct token_guard {
        token* p;
        bool own;
        ~token_guard() { if (own && p) delete p; }
    } guard{tk, own_tk};

    hce::sid sid;
    auto timeout_awt = hce::timer::start(sid, dur);
    auto joiner = hce::schedule(cancellable_operation_co(sid, std::move(op_awt)));

    if(co_await std::move(timeout_awt)) {
        bool cancelled = tk ? ch.cancel(*tk) : false;
        auto res = co_await std::move(joiner);
        co_return cancelled ? channel::result::failure : res;
    } else {
        co_return co_await std::move(joiner);
    }
}

/**
 @brief dual queue for parked awaitables

 Non-cancellable operations are stored in the FIFO hce::list of parked_node.
 Cancellable operations are stored via their hook in the intrusive list.
 next() returns the oldest awaitable (by generation) or nullptr if both empty.
 */
template <typename ALLOCATOR>
struct dual_queue {
    using node = parked_node;
    using cancel_node = parked_cancellable_node;

    hce::list<node, ALLOCATOR> fifo;
    hce::intrusive::list intrusive;
    channel::generation next_generation = 0;

    dual_queue() = default;
    explicit dual_queue(const ALLOCATOR& alloc) : fifo(alloc) {}

    /// park a non-cancellable awaitable into the FIFO list
    void park(hce::awaitable::interface* awt) {
        fifo.emplace_back(awt, next_generation++);
    }

    /// park a cancellable awaitable (node must outlive the parking)
    void park_cancellable(cancel_node& n, hce::awaitable::interface* awt) {
        n.awt = awt;
        n.generation = next_generation++;
        n.hook.set_parent(&n);
        intrusive.push_back(n.hook);
    }

    /// recover the node from an intrusive hook
    static node* recover(hce::intrusive::hook& h) {
        return static_cast<node*>(h.parent());
    }

    /**
     @brief take the oldest awaitable, or nullptr if both queues are empty
     @param cancellable out parameter set to true if the returned awaitable is cancellable, else set to false 
     @param next awaitable if not nullptr
     */
    hce::awaitable::interface* next(bool& cancellable) {
        auto* i = intrusive.empty() ? nullptr : recover(*intrusive.begin());

        // order of checks matter here, 99.9999% of the time i==nullptr
        if(!i) [[likely]] { 
            cancellable = false;
            return take_fifo(); 
        }

        auto* f = fifo.empty() ? nullptr : &fifo.front();

        if(!f) { 
            cancellable = true;
            return take_intrusive(); 
        }

        // oldest generation wins
        if(older(f->generation, i->generation)) {
            cancellable = false;
            return take_fifo();
        } else {
            cancellable = true;
            return take_intrusive();
        }
    }

    /// drain all parked awaitables, calling fn(awt) for each
    template <typename Fn>
    void drain(Fn fn) {
        bool cancellable = false;
        while(auto* awt = next(cancellable)) {
            fn(awt);
        }
    }

private:
    hce::awaitable::interface* take_fifo() {
        if(fifo.empty()) { return nullptr; }

        auto* awt = fifo.front().awt;
        fifo.pop();
        return awt;
    }

    hce::awaitable::interface* take_intrusive() {
        if(intrusive.empty()) { return nullptr; }

        auto it = intrusive.begin();
        auto* n = recover(*it);
        intrusive.erase(it);
        return n->awt;
    }
};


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

/// interface for cancellable operations
template <typename T>
struct cancellable {
    cancellable() = default;
    cancellable(const cancellable&) = delete;
    cancellable(cancellable&&) = delete;
    virtual ~cancellable() = default;
    cancellable& operator=(const cancellable&) = delete;
    cancellable& operator=(cancellable&&) = delete;

    /**
     @brief a cancellable lvalue send (internal, no timeout)
     */
    virtual hce::awt<channel::result> send(const T& t, token& tk, const acquire& a) = 0;

    hce::awt<channel::result> send(
            const T& t, 
            token& tk,
            const hce::chrono::duration& timeout,
            const acquire& a) 
    {
        if(timeout == hce::chrono::duration()) {
            return send(t, tk, a);
        } else {
            return hce::schedule(
                hce::channel::detail::timeout_send_co(
                    *this, 
                    send(t, tk, a),
                    &tk, 
                    false,
                    timeout, 
                    a));
        }
    }

    hce::awt<channel::result> send(
            const T& t, 
            token& tk,
            const hce::chrono::duration timeout = {}) 
    { 
        return send(t, tk, timeout, acquire{}); 
    }

    /**
     @brief a cancellable rvalue send (internal, no timeout)
     */
    virtual hce::awt<channel::result> send(T&& t, token& tk, const acquire& a) = 0;

    hce::awt<channel::result> send(
            T&& t, 
            token& tk,
            const hce::chrono::duration& timeout,
            const acquire& a) 
    {
        if(timeout == hce::chrono::duration()) {
            return send(std::move(t), tk, a);
        } else {
            return hce::schedule(
                hce::channel::detail::timeout_send_co(
                    *this, 
                    send(std::move(t), tk, a),
                    &tk,
                    false,
                    timeout, 
                    a));
        }
    }

    hce::awt<channel::result> send(
            T&& t,
            token& tk,
            const hce::chrono::duration timeout = {}) 
    { 
        return send(std::move(t), tk, timeout, acquire{}); 
    }

    /**
     @brief a cancellable recv (internal, no timeout)
     */
    virtual hce::awt<channel::result> recv(
            T& t, 
            token& tk, 
            const acquire& a) = 0;

    hce::awt<channel::result> recv(
            T& t, 
            token& tk,
            const hce::chrono::duration& timeout,
            const acquire& a) 
    {
        if(timeout == hce::chrono::duration()) {
            return recv(t, tk, a);
        } else {
            return hce::schedule(
                hce::channel::detail::timeout_recv_co(
                    *this, 
                    recv(t, tk, a),
                    &tk,
                    false,
                    timeout, 
                    a));
        }
    }

    hce::awt<channel::result> recv(
            T& t,
            token& tk,
            const hce::chrono::duration timeout = {}) 
    {
        return recv(t, tk, timeout, acquire{}); 
    }

    hce::awt<channel::result> send(
            const T& t,
            const hce::chrono::duration timeout = {}) 
    { 
        auto* tk = new token;
        return hce::schedule(
            hce::channel::detail::timeout_send_co(
                *this,
                send(t, *tk, acquire{}),
                tk,
                true,
                timeout,
                acquire{}));
    }

    hce::awt<channel::result> send(
            T&& t,
            const hce::chrono::duration timeout = {}) 
    { 
        auto* tk = new token;
        return hce::schedule(
            hce::channel::detail::timeout_send_co(
                *this,
                send(std::move(t), *tk, acquire{}),
                tk,
                true,
                timeout,
                acquire{}));
    }

    hce::awt<channel::result> recv(
            T& t,
            const hce::chrono::duration timeout = {}) 
    {
        auto* tk = new token;
        return hce::schedule(
            hce::channel::detail::timeout_recv_co(
                *this,
                recv(t, *tk, acquire{}),
                tk,
                true,
                timeout,
                acquire{}));
    }

    virtual bool cancel(const token& tk) = 0;
};

} // channel 
} // hce
