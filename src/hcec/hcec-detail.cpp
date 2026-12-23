// SPDX-License-Identifier: MIT
// Author: Blayne Dennis

#include "hcec/hcec-detail.hpp"
#include <filesystem>

namespace hce {
namespace detail {

thread_local error_info tl_error;

void error_info::clear() {
    code = HCE_OK;
    sys_code = 0;
    message.clear();
}

void error_info::set(hce_error_t c, int sc, std::string msg) {
    code = c;
    sys_code = sc;
    message = std::move(msg);
}

void error_info::set_ec(hce_error_t c, const std::error_code& ec) {
    code = c;
    sys_code = ec.value();
    message = ec.message();
}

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

bool result::is_awt() const { return false; }
bool result::is_ptr() const { return false; }
hce_awt_t result::as_awt() { return nullptr; }

struct awaitable_box;

ptr_box::ptr_box(void* v) : p(v) {}
void* ptr_box::value() { return p; }
bool ptr_box::is_ptr() const { return true; }

awt_box::awt_box(hce_awt_t a) : awt(a) {}
void* awt_box::value() { return nullptr; }
bool awt_box::is_awt() const { return true; }
hce_awt_t awt_box::as_awt() {
    hce_awt_t a = awt;
    awt = nullptr;  // transfer ownership out
    return a;
}

awt_box::~awt_box() {
    // If not extracted, destroy the awaitable to avoid leak.
    // awaitable_box is now complete, so delete is well-formed.
    if (awt) {
        delete reinterpret_cast<awaitable_box*>(awt);
        awt = nullptr;
    }
}

hce_awt_t make_awt(std::unique_ptr<awaitable_box> box) {
    return reinterpret_cast<hce_awt_t>(box.release());
}

hce::spinlock sid_mtx;
std::unordered_map<int, hce::sid> sid_map;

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

} // detail 
} // hce
