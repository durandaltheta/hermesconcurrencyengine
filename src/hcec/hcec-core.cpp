// SPDX-License-Identifier: MIT
// Author: Blayne Dennis
// C API shim implementation for Hermes Concurrency Engine

#include "hcec/hcec.h"

#include <hce/core.hpp>
#include <hce/channel.hpp>
#include <hce/scheduler.hpp>
#include <hce/threadpool.hpp>
#include <hce/blocking.hpp>
#include <hce/timer.hpp>
#include <hce/module.hpp>
#include <hce/network.hpp>
#include <hce/interprocess.hpp>
#include <hce/chrono.hpp>
#include <hce/atomic.hpp>

#include <cerrno>
#include <climits>
#include <exception>
#include <filesystem>
#include <limits>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <system_error>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

// ---------------------------------------------------------------------------
// Coarse thread-local error state + async propagation slot
// ---------------------------------------------------------------------------

struct error_info {
    hce_error_t code = HCE_OK;
    int sys_code = 0;
    std::string message;

    void clear() {
        code = HCE_OK;
        sys_code = 0;
        message.clear();
    }

    void set(hce_error_t c, int sc, std::string msg) {
        code = c;
        sys_code = sc;
        message = std::move(msg);
    }

    void set_ec(hce_error_t c, const std::error_code& ec) {
        code = c;
        sys_code = ec.value();
        message = ec.message();
    }
};

thread_local error_info tl_error;

void clear_tl_error() noexcept {
    tl_error.clear();
}

void set_tl_error(hce_error_t c, int sc, std::string msg) noexcept {
    try {
        tl_error.set(c, sc, std::move(msg));
    } catch (...) {
        tl_error.code = c;
        tl_error.sys_code = sc;
        tl_error.message.clear();
    }
}

void apply_tl_error(const std::shared_ptr<error_info>& err) noexcept {
    if (!err || err->code == HCE_OK) return;
    try {
        tl_error = *err;
    } catch (...) {
        tl_error.code = err->code;
        tl_error.sys_code = err->sys_code;
        tl_error.message.clear();
    }
}

void record_exception(const std::shared_ptr<error_info>& err, const std::exception& e) noexcept {
    if (!err) return;
    try {
        err->set(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
    } catch (...) {
        err->code = HCE_ERR_EXCEPTION;
        err->sys_code = 0;
    }
}

void record_unknown_exception(const std::shared_ptr<error_info>& err) noexcept {
    if (!err) return;
    try {
        err->set(HCE_ERR_EXCEPTION, 0, "unknown C++ exception");
    } catch (...) {
        err->code = HCE_ERR_EXCEPTION;
        err->sys_code = 0;
    }
}

// ---------------------------------------------------------------------------
// Boxed results (allocated on valued hce_join / callback, freed by
// hce_destroy_box)
// ---------------------------------------------------------------------------

struct result {
    virtual ~result() = default;
    virtual void* value() = 0;
    virtual bool is_awt() const { return false; }
    virtual bool is_ptr() const { return false; }
    virtual hce_awt_t as_awt() { return nullptr; }
};

// Forward declaration so awt_box can refer to it; destructor defined later
// once the type is complete (required for delete).
struct awaitable_box;

struct ptr_box : result {
    void* p;
    explicit ptr_box(void* v) : p(v) {}
    void* value() override { return p; }
    bool is_ptr() const override { return true; }
};

struct awt_box : result {
    hce_awt_t awt;
    explicit awt_box(hce_awt_t a) : awt(a) {}
    ~awt_box() override;  // defined after awaitable_box is complete
    void* value() override { return nullptr; }
    bool is_awt() const override { return true; }
    hce_awt_t as_awt() override {
        hce_awt_t a = awt;
        awt = nullptr;  // transfer ownership out
        return a;
    }
};

template <typename T>
struct typed_result : result {
    T value_;
    explicit typed_result(T v) : value_(std::move(v)) {}
    void* value() override { return &value_; }
};

template <>
struct typed_result<void> : result {
    void* value() override { return nullptr; }
};

// ---------------------------------------------------------------------------
// Type-erased awaitable box
// ---------------------------------------------------------------------------

struct awaitable_box {
    virtual ~awaitable_box() = default;
    virtual bool valid() const = 0;
    virtual void* join() = 0;
    virtual hce::awt<void*> as_void_ptr() = 0;
    virtual void detach() = 0;
    virtual std::shared_ptr<error_info> error_slot() const = 0;
};

awt_box::~awt_box() {
    // If not extracted, destroy the awaitable to avoid leak.
    // awaitable_box is now complete, so delete is well-formed.
    if (awt) {
        delete reinterpret_cast<awaitable_box*>(awt);
        awt = nullptr;
    }
}

template <typename T>
struct typed_box : awaitable_box {
    typed_box(hce::awt<T> awt, std::shared_ptr<error_info> err)
        : awt_(std::move(awt)), err_(std::move(err)) {}

    bool valid() const override { return awt_.valid(); }

    void* join() override {
        if (!valid()) {
            if (err_) err_->set(HCE_ERR_INVALID_ARG, 0, "awaitable is invalid or already consumed");
            return nullptr;
        }
        try {
            if constexpr (std::is_void_v<T>) {
                awt_.wait();
                return nullptr;
            } else {
                T v = awt_;
                // Per the C API contract: a final NULL pointer (simple void
                // schedules, failed handle ops, etc.) produces NULL from
                // hce_join() with no allocation.
                if constexpr (std::is_same_v<T, void*>) {
                    if (v == nullptr) return nullptr;
                }
                return new typed_result<T>(std::move(v));
            }
        } catch (const std::exception& e) {
            record_exception(err_, e);
            return nullptr;
        } catch (...) {
            record_unknown_exception(err_);
            return nullptr;
        }
    }

    hce::awt<void*> as_void_ptr() override {
        // Move awt_ directly into the coroutine so it does not hold a dangling
        // pointer to this typed_box after as_void_ptr() returns.
        struct helper {
            static hce::co<void*> run(hce::awt<T> awt, std::shared_ptr<error_info> err) {
                if (!awt.valid()) {
                    if (err) err->set(HCE_ERR_INVALID_ARG, 0, "awaitable is invalid or already consumed");
                    co_return nullptr;
                }
                try {
                    if constexpr (std::is_void_v<T>) {
                        co_await std::move(awt);
                        co_return nullptr;
                    } else {
                        T v = co_await std::move(awt);
                        co_return new typed_result<T>(std::move(v));
                    }
                } catch (const std::exception& e) {
                    record_exception(err, e);
                    co_return nullptr;
                } catch (...) {
                    record_unknown_exception(err);
                    co_return nullptr;
                }
            }
        };
        return hce::schedule(helper::run(std::move(awt_), err_));
    }

    void detach() override {
        if (awt_.valid()) {
            awt_.detach();
        }
    }

    std::shared_ptr<error_info> error_slot() const override { return err_; }

    hce::awt<T> awt_;
    std::shared_ptr<error_info> err_;
};

hce_awt_t make_awt(std::unique_ptr<awaitable_box> box) {
    return reinterpret_cast<hce_awt_t>(box.release());
}

template <typename T>
hce_awt_t wrap(hce::awt<T> awt, std::shared_ptr<error_info> err = nullptr) {
    if (!err) err = std::make_shared<error_info>();
    return make_awt(std::make_unique<typed_box<T>>(std::move(awt), std::move(err)));
}

// ---------------------------------------------------------------------------
// Opaque handle implementations
// ---------------------------------------------------------------------------

struct scope_impl {
    std::vector<hce_awt_t> awts;
    hce::spinlock mtx;
};

struct chan_impl { hce::chan<void*> ch; };
struct conn_impl { hce::network::connection conn; };
struct acceptor_impl { hce::network::acceptor acc; };
struct ipc_impl { hce::interprocess::connection conn; };

// ---------------------------------------------------------------------------
// Timer SID map (protected by sid_mtx, auto-reclaimed on timer completion
// and explicitly reclaimable via hce_timer_destroy_sid)
// ---------------------------------------------------------------------------

hce::spinlock sid_mtx;
std::unordered_map<int, hce::sid> sid_map;

// ---------------------------------------------------------------------------
// Free-function coroutines
// ---------------------------------------------------------------------------

hce::co<void*> run_fn(hce_function_t f, void* arg, std::shared_ptr<error_info> err) {
    hce_box_t box = nullptr;
    if (f) {
        try {
            box = f(arg, nullptr);
            while (box && hce_box_is_awt(box)) {
                hce_awt_t awt = hce_unbox_awt(box);
                hce_destroy_box(box);
                box = nullptr;
                if (!awt) break;

                // Drive the awaitable
                std::unique_ptr<awaitable_box> abox(reinterpret_cast<awaitable_box*>(awt));
                void* raw = nullptr;
                try {
                    raw = co_await abox->as_void_ptr();
                } catch (const std::exception& e) {
                    record_exception(err, e);
                } catch (...) {
                    record_unknown_exception(err);
                }

                // Propagate the child awaitable's error into the schedule's
                // error slot (so the outer join sees it) and install it in
                // the thread-local error state before calling the function
                // again. This matches the old callback contract: the function
                // can observe the error via hce_last_error().
                auto child_err = abox->error_slot();
                abox.reset();
                if (child_err && child_err->code != HCE_OK) {
                    if (err && err->code == HCE_OK) {
                        *err = *child_err;
                    }
                    apply_tl_error(child_err);
                } else {
                    // Clear any stale TL error so a successful step reports OK.
                    clear_tl_error();
                }

                // Feed the result box back into the function
                box = f(arg, reinterpret_cast<hce_box_t>(raw));
                // Note: raw (if non-null) is a typed_result owned by the box we just passed;
                // the function may destroy it or the next iteration will.
            }
        } catch (const std::exception& e) {
            record_exception(err, e);
        } catch (...) {
            record_unknown_exception(err);
        }
    }

    void* final_ptr = nullptr;
    if (box) {
        if (hce_box_is_ptr(box)) {
            final_ptr = hce_unbox_ptr(box);
        }
        hce_destroy_box(box);
    }
    co_return final_ptr;
}

hce::co<void> scope_body(
    std::vector<std::unique_ptr<awaitable_box>> boxes,
    std::shared_ptr<error_info> scope_err)
{
    for (auto& box : boxes) {
        if (!box) continue;
        auto child_err = box->error_slot();
        void* raw_res = nullptr;
        try {
            raw_res = co_await box->as_void_ptr();
        } catch (const std::exception& e) {
            record_exception(child_err, e);
        } catch (...) {
            record_unknown_exception(child_err);
        }
        hce_destroy_box(reinterpret_cast<hce_box_t>(raw_res));
        box.reset();
        if (scope_err && scope_err->code == HCE_OK && child_err && child_err->code != HCE_OK) {
            *scope_err = *child_err;
        }
    }
    co_return;
}


hce::co<bool> chan_recv_body(
    hce::chan<void*> ch,
    void** out,
    std::shared_ptr<error_info> err)
{
    try {
        void* v = nullptr;
        bool ok = co_await ch.recv(v);
        if (ok) {
            if (out) *out = v;
        } else if (err) {
            err->set(HCE_ERR_CLOSED, 0, "channel is closed");
        }
        co_return ok;
    } catch (const std::exception& e) {
        record_exception(err, e);
        co_return false;
    } catch (...) {
        record_unknown_exception(err);
        co_return false;
    }
}

hce::co<bool> chan_send_body(
    hce::chan<void*> ch,
    void* val,
    std::shared_ptr<error_info> err)
{
    try {
        bool ok = co_await ch.send(val);
        if (!ok && err) {
            err->set(HCE_ERR_CLOSED, 0, "channel is closed");
        }
        co_return ok;
    } catch (const std::exception& e) {
        record_exception(err, e);
        co_return false;
    } catch (...) {
        record_unknown_exception(err);
        co_return false;
    }
}

hce::co<bool> timer_body(
    int id,
    hce::sid s,
    hce::awt<bool> awt,
    std::shared_ptr<error_info> err)
{
    bool timed_out = false;
    try {
        timed_out = co_await std::move(awt);
    } catch (const std::exception& e) {
        record_exception(err, e);
    } catch (...) {
        record_unknown_exception(err);
    }
    {
        std::lock_guard<hce::spinlock> lk(sid_mtx);
        auto it = sid_map.find(id);
        // Only erase if the map still holds this exact timer's sid (in case
        // the caller started a newer timer with the same integer id).
        if (it != sid_map.end() && it->second == s) {
            sid_map.erase(it);
        }
    }
    co_return timed_out;
}

hce::network::address to_address(const hce_address_t* a) {
    hce::network::address addr;
    if (a) {
        addr.host = a->host ? a->host : "";
        addr.port = a->port;
        addr.type = (a->type == HCE_NET_UDP)
            ? hce::network::address::type_e::udp
            : hce::network::address::type_e::tcp;
    }
    return addr;
}

hce::co<void*> connect_body(
    hce::awt<hce::expected<hce::network::connection, std::error_code>> awt,
    std::shared_ptr<error_info> err)
{
    try {
        auto exp = co_await std::move(awt);
        if (!exp) {
            if (err) err->set_ec(HCE_ERR_IO, exp.error());
            co_return nullptr;
        }
        co_return new conn_impl{std::move(exp.value())};
    } catch (const std::exception& e) {
        record_exception(err, e);
        co_return nullptr;
    } catch (...) {
        record_unknown_exception(err);
        co_return nullptr;
    }
}

hce::co<void*> listen_body(
    hce::expected<hce::network::acceptor, std::error_code> exp,
    std::shared_ptr<error_info> err)
{
    try {
        if (!exp) {
            if (err) err->set_ec(HCE_ERR_IO, exp.error());
            co_return nullptr;
        }
        co_return new acceptor_impl{std::move(exp.value())};
    } catch (const std::exception& e) {
        record_exception(err, e);
        co_return nullptr;
    } catch (...) {
        record_unknown_exception(err);
        co_return nullptr;
    }
}

hce::co<void*> accept_body(
    hce::awt<hce::expected<hce::network::connection, std::error_code>> awt,
    std::shared_ptr<error_info> err)
{
    try {
        auto exp = co_await std::move(awt);
        if (!exp) {
            if (err) err->set_ec(HCE_ERR_IO, exp.error());
            co_return nullptr;
        }
        co_return new conn_impl{std::move(exp.value())};
    } catch (const std::exception& e) {
        record_exception(err, e);
        co_return nullptr;
    } catch (...) {
        record_unknown_exception(err);
        co_return nullptr;
    }
}

hce::co<int> send_body(
    hce::awt<std::error_code> awt,
    std::shared_ptr<error_info> err)
{
    try {
        auto ec = co_await std::move(awt);
        if (ec) {
            if (err) err->set_ec(HCE_ERR_IO, ec);
            co_return -1;
        }
        co_return 0;
    } catch (const std::exception& e) {
        record_exception(err, e);
        co_return -1;
    } catch (...) {
        record_unknown_exception(err);
        co_return -1;
    }
}

hce::co<int> recv_body(
    hce::awt<hce::expected<size_t, std::error_code>> awt,
    std::shared_ptr<error_info> err)
{
    try {
        auto exp = co_await std::move(awt);
        if (!exp) {
            if (err) err->set_ec(HCE_ERR_IO, exp.error());
            co_return -1;
        }
        if (exp.value() > static_cast<size_t>(std::numeric_limits<int>::max())) {
            if (err) err->set(HCE_ERR_SYSTEM, EOVERFLOW, "received byte count exceeds INT_MAX");
            co_return -1;
        }
        co_return static_cast<int>(exp.value());
    } catch (const std::exception& e) {
        record_exception(err, e);
        co_return -1;
    } catch (...) {
        record_unknown_exception(err);
        co_return -1;
    }
}

hce::co<void*> ipc_host_body(
    hce::network::connection tcp,
    std::shared_ptr<error_info> err)
{
    try {
        auto exp = co_await hce::schedule(hce::interprocess::host(std::move(tcp)));
        if (!exp) {
            if (err) err->set_ec(HCE_ERR_IO, exp.error());
            co_return nullptr;
        }
        co_return new ipc_impl{std::move(exp.value())};
    } catch (const std::exception& e) {
        record_exception(err, e);
        co_return nullptr;
    } catch (...) {
        record_unknown_exception(err);
        co_return nullptr;
    }
}

hce::co<void*> ipc_join_body(
    hce::network::connection tcp,
    std::shared_ptr<error_info> err)
{
    try {
        auto exp = co_await hce::schedule(hce::interprocess::join(std::move(tcp)));
        if (!exp) {
            if (err) err->set_ec(HCE_ERR_IO, exp.error());
            co_return nullptr;
        }
        co_return new ipc_impl{std::move(exp.value())};
    } catch (const std::exception& e) {
        record_exception(err, e);
        co_return nullptr;
    } catch (...) {
        record_unknown_exception(err);
        co_return nullptr;
    }
}

} // namespace

extern "C" {

// ---------------------------------------------------------------------------
// Error reporting
// ---------------------------------------------------------------------------

hce_error_t hce_last_error(void) {
    return tl_error.code;
}

int hce_last_sys_error(void) {
    return tl_error.sys_code;
}

const char* hce_last_error_message(void) {
    return tl_error.message.c_str();
}

void hce_clear_error(void) {
    clear_tl_error();
}

// ---------------------------------------------------------------------------
// Join / result / awaitable lifecycle
// ---------------------------------------------------------------------------

hce_box_t hce_join(hce_awt_t awt) {
    clear_tl_error();
    if (!awt) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_join: null awaitable");
        return nullptr;
    }
    std::unique_ptr<awaitable_box> box(reinterpret_cast<awaitable_box*>(awt));
    auto err = box->error_slot();
    void* res = box->join();
    apply_tl_error(err);
    return reinterpret_cast<hce_box_t>(res);
}

void hce_destroy_box(hce_box_t result) {
    delete reinterpret_cast<::result*>(result);
}

hce_box_t hce_box_awt(hce_awt_t awt) {
    return reinterpret_cast<hce_box_t>(new awt_box(awt));
}

hce_box_t hce_box_ptr(void* ptr) {
    return reinterpret_cast<hce_box_t>(new ptr_box(ptr));
}

bool hce_box_is_awt(hce_box_t box) {
    if (!box) return false;
    return reinterpret_cast<::result*>(box)->is_awt();
}

bool hce_box_is_ptr(hce_box_t box) {
    if (!box) return false;
    return reinterpret_cast<::result*>(box)->is_ptr();
}

hce_awt_t hce_unbox_awt(hce_box_t box) {
    if (!hce_box_is_awt(box)) return nullptr;
    return reinterpret_cast<::result*>(box)->as_awt();
}

void* hce_unbox_ptr(hce_box_t result) {
    if (!result) return nullptr;
    auto* r = reinterpret_cast<::result*>(result);
    if (r->is_awt()) return nullptr;
    return r->value();
}

void hce_destroy_awt(hce_awt_t awt) {
    delete reinterpret_cast<awaitable_box*>(awt);
}

void hce_detach(hce_awt_t awt) {
    if (!awt) return;
    std::unique_ptr<awaitable_box> box(reinterpret_cast<awaitable_box*>(awt));
    try {
        box->detach();
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_detach");
    }
}

// ---------------------------------------------------------------------------
// Scopes
// ---------------------------------------------------------------------------

hce_scope_t hce_scope_create(void) {
    clear_tl_error();
    try {
        return reinterpret_cast<hce_scope_t>(new scope_impl);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_scope_create");
        return nullptr;
    }
}

void hce_scope_destroy(hce_scope_t scope) {
    if (!scope) return;
    auto* s = reinterpret_cast<scope_impl*>(scope);
    std::vector<hce_awt_t> leftover;
    {
        std::lock_guard<hce::spinlock> lk(s->mtx);
        leftover.swap(s->awts);
    }
    for (auto awt : leftover) {
        if (awt) hce_destroy_awt(awt);
    }
    delete s;
}

void hce_scope_add(hce_scope_t scope, hce_awt_t awt) {
    clear_tl_error();
    if (!scope) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_scope_add: null scope");
        return;
    }
    if (!awt) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_scope_add: null awaitable");
        return;
    }
    try {
        auto* s = reinterpret_cast<scope_impl*>(scope);
        std::lock_guard<hce::spinlock> lk(s->mtx);
        s->awts.push_back(awt);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_scope_add");
    }
}

hce_awt_t hce_scope_await(hce_scope_t scope) {
    clear_tl_error();
    if (!scope) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_scope_await: null scope");
        return nullptr;
    }
    try {
        auto* s = reinterpret_cast<scope_impl*>(scope);
        std::vector<hce_awt_t> raw_awts;
        {
            std::lock_guard<hce::spinlock> lk(s->mtx);
            raw_awts.swap(s->awts);
        }
        std::vector<std::unique_ptr<awaitable_box>> boxes;
        boxes.reserve(raw_awts.size());
        for (auto awt : raw_awts) {
            boxes.emplace_back(reinterpret_cast<awaitable_box*>(awt));
        }
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(scope_body(std::move(boxes), err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_scope_await");
        return nullptr;
    }
}

// ---------------------------------------------------------------------------
// Scheduling
// ---------------------------------------------------------------------------

hce_awt_t hce_schedule(hce_function_t f, void* arg) {
    clear_tl_error();
    try {
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(run_fn(f, arg, err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_schedule");
        return nullptr;
    }
}

hce_awt_t hce_threadpool_schedule(hce_function_t f, void* arg) {
    clear_tl_error();
    try {
        auto err = std::make_shared<error_info>();
        return wrap(hce::threadpool::schedule(run_fn(f, arg, err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_threadpool_schedule");
        return nullptr;
    }
}



// ---------------------------------------------------------------------------
// Blocking offload
// ---------------------------------------------------------------------------

hce_awt_t hce_block(hce_function_t f, void* arg) {
    clear_tl_error();
    try {
        auto err = std::make_shared<error_info>();
        // The blocking worker returns the unboxed pointer. A NULL pointer
        // (void function or explicit null) produces NULL from hce_join();
        // a non-NULL pointer is boxed by join for the caller to unbox.
        return wrap(hce::service<hce::blocking>::get().block([f, arg, err]() -> void* {
            if (!f) return nullptr;
            try {
                hce_box_t b = f(arg, nullptr);
                if (hce_box_is_awt(b)) {
                    hce_awt_t a = hce_unbox_awt(b);
                    if (a) hce_destroy_awt(a);
                    if (err) err->set(HCE_ERR_INVALID_ARG, 0,
                        "hce_block: function returned an awaitable (suspension not supported)");
                    hce_destroy_box(b);
                    return nullptr;
                }
                void* ptr = nullptr;
                if (b && hce_box_is_ptr(b)) {
                    ptr = hce_unbox_ptr(b);
                }
                hce_destroy_box(b);
                return ptr;
            } catch (const std::exception& e) {
                record_exception(err, e);
                return nullptr;
            } catch (...) {
                record_unknown_exception(err);
                return nullptr;
            }
        }), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_block");
        return nullptr;
    }
}

// ---------------------------------------------------------------------------
// Channels
// ---------------------------------------------------------------------------

hce_chan_t hce_chan_make(int capacity) {
    clear_tl_error();
    try {
        auto* c = new chan_impl;
        c->ch = hce::chan<void*>::make(capacity);
        return reinterpret_cast<hce_chan_t>(c);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_chan_make");
        return nullptr;
    }
}

void hce_chan_destroy(hce_chan_t chan) {
    delete reinterpret_cast<chan_impl*>(chan);
}

void hce_chan_close(hce_chan_t chan) {
    clear_tl_error();
    if (!chan) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_chan_close: null channel");
        return;
    }
    reinterpret_cast<chan_impl*>(chan)->ch.close();
}

bool hce_chan_closed(hce_chan_t chan) {
    return !chan || reinterpret_cast<chan_impl*>(chan)->ch.closed();
}

hce_awt_t hce_chan_send(hce_chan_t chan, void* val) {
    clear_tl_error();
    if (!chan) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_chan_send: null channel");
        return nullptr;
    }
    try {
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(chan_send_body(reinterpret_cast<chan_impl*>(chan)->ch, val, err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_chan_send");
        return nullptr;
    }
}

hce_awt_t hce_chan_recv(hce_chan_t chan, void** out) {
    clear_tl_error();
    if (!chan) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_chan_recv: null channel");
        return nullptr;
    }
    try {
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(chan_recv_body(reinterpret_cast<chan_impl*>(chan)->ch, out, err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_chan_recv");
        return nullptr;
    }
}

int hce_chan_try_send(hce_chan_t chan, void* val) {
    clear_tl_error();
    if (!chan) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_chan_try_send: null channel");
        return -1;
    }
    try {
        auto& ch = reinterpret_cast<chan_impl*>(chan)->ch;
        auto y = ch.try_send(val);
        if (y == hce::channel::result::closed) {
            set_tl_error(HCE_ERR_CLOSED, 0, "channel is closed");
            return -1;
        }
        if (y == hce::channel::result::success) return 1;
        return 0;
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return -1;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_chan_try_send");
        return -1;
    }
}

int hce_chan_try_recv(hce_chan_t chan, void** val) {
    clear_tl_error();
    if (!chan) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_chan_try_recv: null channel");
        return -1;
    }
    if (!val) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_chan_try_recv: null output pointer");
        return -1;
    }
    try {
        auto& ch = reinterpret_cast<chan_impl*>(chan)->ch;
        void* v = nullptr;
        auto y = ch.try_recv(v);
        if (y == hce::channel::result::closed) {
            set_tl_error(HCE_ERR_CLOSED, 0, "channel is closed");
            return -1;
        }
        if (y == hce::channel::result::success) {
            *val = v;
            return 1;
        }
        return 0;
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return -1;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_chan_try_recv");
        return -1;
    }
}

// ---------------------------------------------------------------------------
// Timers & SID map lifecycle
// ---------------------------------------------------------------------------

hce_awt_t hce_sleep_us(uint64_t us) {
    clear_tl_error();
    try {
        return wrap(hce::sleep(std::chrono::microseconds(us)));
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_sleep_us");
        return nullptr;
    }
}

hce_awt_t hce_timer_start_us(int sid, uint64_t us) {
    clear_tl_error();
    try {
        hce::sid s;
        auto raw_awt = hce::timer::start(s, std::chrono::microseconds(us));
        {
            std::lock_guard<hce::spinlock> lk(sid_mtx);
            sid_map[sid] = s;
        }
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(timer_body(sid, std::move(s), std::move(raw_awt), err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_timer_start_us");
        return nullptr;
    }
}

bool hce_timer_cancel(int sid) {
    clear_tl_error();
    hce::sid s;
    {
        std::lock_guard<hce::spinlock> lk(sid_mtx);
        auto it = sid_map.find(sid);
        if (it == sid_map.end()) return false;
        s = it->second;
    }
    return hce::timer::cancel(s);
}

bool hce_timer_running(int sid) {
    hce::sid s;
    {
        std::lock_guard<hce::spinlock> lk(sid_mtx);
        auto it = sid_map.find(sid);
        if (it == sid_map.end()) return false;
        s = it->second;
    }
    return hce::timer::running(s);
}

void hce_timer_destroy_sid(int sid) {
    hce::sid s;
    {
        std::lock_guard<hce::spinlock> lk(sid_mtx);
        auto it = sid_map.find(sid);
        if (it == sid_map.end()) return;
        s = it->second;
        sid_map.erase(it);
    }
    hce::timer::cancel(s);
}

size_t hce_timer_sid_count(void) {
    std::lock_guard<hce::spinlock> lk(sid_mtx);
    return sid_map.size();
}

// ---------------------------------------------------------------------------
// Modules
// ---------------------------------------------------------------------------

hce_awt_t hce_module_import(const char* path, void* context) {
    clear_tl_error();
    if (!path || path[0] == '\0') {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_module_import: null or empty path");
        return nullptr;
    }
    try {
        std::filesystem::path p(path);
        // Guard against missing explicit paths so hce::module::import() does not
        // terminate the process on dlopen() failure. Bare filenames (without
        // directory components) are still passed through for LD_LIBRARY_PATH.
        if (p.is_absolute() || p.has_parent_path()) {
            std::error_code ec;
            if (!std::filesystem::exists(p, ec)) {
                int sc = ec ? ec.value() : ENOENT;
                std::string msg = ec ? ec.message() : ("module not found: " + p.string());
                set_tl_error(HCE_ERR_SYSTEM, sc, std::move(msg));
                return nullptr;
            }
        }
        return wrap(hce::module::import(std::move(p), context));
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_module_import");
        return nullptr;
    }
}

// ---------------------------------------------------------------------------
// Networking
// ---------------------------------------------------------------------------

hce_awt_t hce_net_connect(const hce_address_t* addr) {
    clear_tl_error();
    if (!addr) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_net_connect: null address");
        return nullptr;
    }
    try {
        auto& net = hce::service<hce::network>::get();
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(connect_body(net.connect(to_address(addr)), err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_net_connect");
        return nullptr;
    }
}

hce_awt_t hce_net_listen(const hce_address_t* addr, int backlog) {
    clear_tl_error();
    if (!addr) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_net_listen: null address");
        return nullptr;
    }
    try {
        auto& net = hce::service<hce::network>::get();
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(listen_body(net.listen(to_address(addr), backlog), err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_net_listen");
        return nullptr;
    }
}

hce_awt_t hce_net_accept(hce_acceptor_t acc) {
    clear_tl_error();
    if (!acc) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_net_accept: null acceptor");
        return nullptr;
    }
    try {
        auto& a = reinterpret_cast<acceptor_impl*>(acc)->acc;
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(accept_body(a.accept(), err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_net_accept");
        return nullptr;
    }
}

void hce_conn_destroy(hce_conn_t conn) {
    delete reinterpret_cast<conn_impl*>(conn);
}

void hce_acceptor_destroy(hce_acceptor_t acc) {
    delete reinterpret_cast<acceptor_impl*>(acc);
}

hce_awt_t hce_conn_send(hce_conn_t conn, const void* data, size_t len) {
    clear_tl_error();
    if (!conn) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_conn_send: null connection");
        return nullptr;
    }
    if (len > 0 && !data) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_conn_send: null data with non-zero length");
        return nullptr;
    }
    try {
        auto& c = reinterpret_cast<conn_impl*>(conn)->conn;
        auto span = std::span<const std::byte>(static_cast<const std::byte*>(data), len);
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(send_body(c.send(span), err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_conn_send");
        return nullptr;
    }
}

hce_awt_t hce_conn_recv(hce_conn_t conn, void* buf, size_t len) {
    clear_tl_error();
    if (!conn) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_conn_recv: null connection");
        return nullptr;
    }
    if (len > 0 && !buf) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_conn_recv: null buffer with non-zero length");
        return nullptr;
    }
    if (len > static_cast<size_t>(std::numeric_limits<int>::max())) {
        set_tl_error(HCE_ERR_INVALID_ARG, EOVERFLOW, "hce_conn_recv: length exceeds INT_MAX");
        return nullptr;
    }
    try {
        auto& c = reinterpret_cast<conn_impl*>(conn)->conn;
        auto span = std::span<std::byte>(static_cast<std::byte*>(buf), len);
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(recv_body(c.recv(span), err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_conn_recv");
        return nullptr;
    }
}

// ---------------------------------------------------------------------------
// Interprocess
// ---------------------------------------------------------------------------

hce_awt_t hce_ipc_host(hce_conn_t tcp) {
    clear_tl_error();
    if (!tcp) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_ipc_host: null TCP connection");
        return nullptr;
    }
    std::unique_ptr<conn_impl> tcp_guard(reinterpret_cast<conn_impl*>(tcp));
    try {
        auto tcp_conn = std::move(tcp_guard->conn);
        tcp_guard.reset();
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(ipc_host_body(std::move(tcp_conn), err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_ipc_host");
        return nullptr;
    }
}

hce_awt_t hce_ipc_join(hce_conn_t tcp) {
    clear_tl_error();
    if (!tcp) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_ipc_join: null TCP connection");
        return nullptr;
    }
    std::unique_ptr<conn_impl> tcp_guard(reinterpret_cast<conn_impl*>(tcp));
    try {
        auto tcp_conn = std::move(tcp_guard->conn);
        tcp_guard.reset();
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(ipc_join_body(std::move(tcp_conn), err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_ipc_join");
        return nullptr;
    }
}

void hce_ipc_destroy(hce_ipc_conn_t ipc) {
    delete reinterpret_cast<ipc_impl*>(ipc);
}

hce_awt_t hce_ipc_send(hce_ipc_conn_t ipc, const void* data, size_t len) {
    clear_tl_error();
    if (!ipc) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_ipc_send: null IPC connection");
        return nullptr;
    }
    if (len > 0 && !data) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_ipc_send: null data with non-zero length");
        return nullptr;
    }
    try {
        auto& c = reinterpret_cast<ipc_impl*>(ipc)->conn;
        auto span = std::span<const std::byte>(static_cast<const std::byte*>(data), len);
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(send_body(c.send(span), err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_ipc_send");
        return nullptr;
    }
}

hce_awt_t hce_ipc_recv(hce_ipc_conn_t ipc, void* buf, size_t len) {
    clear_tl_error();
    if (!ipc) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_ipc_recv: null IPC connection");
        return nullptr;
    }
    if (len > 0 && !buf) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_ipc_recv: null buffer with non-zero length");
        return nullptr;
    }
    if (len > static_cast<size_t>(std::numeric_limits<int>::max())) {
        set_tl_error(HCE_ERR_INVALID_ARG, EOVERFLOW, "hce_ipc_recv: length exceeds INT_MAX");
        return nullptr;
    }
    try {
        auto& c = reinterpret_cast<ipc_impl*>(ipc)->conn;
        auto span = std::span<std::byte>(static_cast<std::byte*>(buf), len);
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(recv_body(c.recv(span), err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_ipc_recv");
        return nullptr;
    }
}

} // extern "C"
