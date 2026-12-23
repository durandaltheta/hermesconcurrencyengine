// SPDX-License-Identifier: MIT
// Author: Blayne Dennis
// C API shim implementation for Hermes Concurrency Engine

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

#include <hce/core.hpp>
#include <hce/channel.hpp>
#include <hce/scheduler.hpp>
#include <hce/threadpool.hpp>
#include <hce/blocking.hpp>
#include <hce/timer.hpp>
#include <hce/module.hpp>
#include <hce/network.hpp>
#include <hce/sharedmemory.hpp>
#include <hce/chrono.hpp>
#include <hce/atomic.hpp>

#include "hcec/hcec-core.h"
#include "hcec/hcec-detail.hpp"

using namespace hce::detail;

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

} // extern "C"
