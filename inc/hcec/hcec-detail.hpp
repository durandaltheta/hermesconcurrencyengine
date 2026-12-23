#pragma once 
// SPDX-License-Identifier: MIT
// Author: Blayne Dennis

#include <string>

#include "hcec/hcec-core.h"
#include "hcec/hcec-network.h"
#include "hce/core.hpp"
#include "hce/channel.hpp"
#include "hce/id.hpp"
#include "hce/network.hpp"
#include "hce/sharedmemory.hpp"

namespace hce {
namespace detail {

// ---------------------------------------------------------------------------
// Coarse thread-local error state + async propagation slot
// ---------------------------------------------------------------------------

struct error_info {
    hce_error_t code = HCE_OK;
    int sys_code = 0;
    std::string message;

    void clear();
    void set(hce_error_t c, int sc, std::string msg);
    void set_ec(hce_error_t c, const std::error_code& ec);
};

extern thread_local error_info tl_error;

void clear_tl_error() noexcept;
void set_tl_error(hce_error_t c, int sc, std::string msg) noexcept;
void apply_tl_error(const std::shared_ptr<error_info>& err) noexcept;
void record_exception(const std::shared_ptr<error_info>& err, const std::exception& e) noexcept;
void record_unknown_exception(const std::shared_ptr<error_info>& err) noexcept;

// ---------------------------------------------------------------------------
// Boxed results (allocated on valued hce_join / callback, freed by
// hce_destroy_box)
// ---------------------------------------------------------------------------

struct result {
    virtual ~result() = default;
    virtual void* value() = 0;
    virtual bool is_awt() const;
    virtual bool is_ptr() const;
    virtual hce_awt_t as_awt();
};

// Forward declaration so awt_box can refer to it; destructor defined later
// once the type is complete (required for delete).
struct awaitable_box;

struct ptr_box : result {
    void* p;
    explicit ptr_box(void* v);
    void* value() override;
    bool is_ptr() const override;
};

struct awt_box : result {
    hce_awt_t awt;
    explicit awt_box(hce_awt_t a);
    ~awt_box() override;  // defined after awaitable_box is complete
    void* value() override;
    bool is_awt() const override; 
    hce_awt_t as_awt() override;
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

hce_awt_t make_awt(std::unique_ptr<awaitable_box> box);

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

// ---------------------------------------------------------------------------
// Timer SID map (protected by sid_mtx, auto-reclaimed on timer completion
// and explicitly reclaimable via hce_timer_destroy_sid)
// ---------------------------------------------------------------------------

extern hce::spinlock sid_mtx;
extern std::unordered_map<int, hce::sid> sid_map;

// ---------------------------------------------------------------------------
// Free-function coroutines
// ---------------------------------------------------------------------------

hce::co<void*> run_fn(hce_function_t f, void* arg, std::shared_ptr<error_info> err);

hce::co<void> scope_body(
    std::vector<std::unique_ptr<awaitable_box>> boxes,
    std::shared_ptr<error_info> scope_err);


hce::co<bool> chan_recv_body(
    hce::chan<void*> ch,
    void** out,
    std::shared_ptr<error_info> err);

hce::co<bool> chan_send_body(
    hce::chan<void*> ch,
    void* val,
    std::shared_ptr<error_info> err);

hce::co<bool> timer_body(
    int id,
    hce::sid s,
    hce::awt<bool> awt,
    std::shared_ptr<error_info> err);

hce::network::address to_address(const hce_address_t* a);

hce::co<void*> connect_body(
    hce::awt<hce::expected<hce::network::connection, std::error_code>> awt,
    std::shared_ptr<error_info> err);

hce::co<void*> listen_body(
    hce::expected<hce::network::acceptor, std::error_code> exp,
    std::shared_ptr<error_info> err);

hce::co<void*> accept_body(
    hce::awt<hce::expected<hce::network::connection, std::error_code>> awt,
    std::shared_ptr<error_info> err);

hce::co<int> send_body(
    hce::awt<std::error_code> awt,
    std::shared_ptr<error_info> err);

hce::co<int> recv_body(
    hce::awt<hce::expected<size_t, std::error_code>> awt,
    std::shared_ptr<error_info> err);

} // detail 
} // hce
