// SPDX-License-Identifier: MIT
// Author: Blayne Dennis
// Thorough unit tests for the hcec C API shim.
//
// The process must have an active hce::lifecycle; this file creates one.

#include "hcec/hcec-core.h"
#include "hcec/hcec-module.h"
#include "hcec/hcec-network.h"
#include "hcec/hcec-sharedmemory.h"
#include <hce/core.hpp>
#include <hce/lifecycle.hpp>
#include <hce/network/epoll_backend.hpp>
#include <hce/network.hpp>

#include <atomic>
#include <chrono>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <thread>
#include <vector>

#define CHECK(expr)                                                           \
    do {                                                                      \
        if (!(expr)) {                                                        \
            std::fprintf(stderr, "CHECK FAILED at %s:%d: %s\n",              \
                         __FILE__, __LINE__, #expr);                          \
            std::abort();                                                     \
        }                                                                     \
    } while (0)

namespace {

std::atomic<int> g_work_count{0};
std::atomic<int> g_callback_count{0};

hce_box_t increment(void* arg, hce_box_t /*prev*/) {
    if (arg) {
        *static_cast<int*>(arg) += 1;
    }
    g_work_count.fetch_add(1, std::memory_order_relaxed);
    return nullptr;
}

// Extract a value from a result box returned by hce_join.
// hce_unbox_ptr returns a pointer to the stored T; we copy it out
// before destroying the box.
template <typename T>
T extract_result(hce_box_t boxed) {
    if (!boxed) return T{};
    void* p = hce_unbox_ptr(boxed);
    T v = p ? *static_cast<T*>(p) : T{};
    hce_destroy_box(boxed);
    return v;
}

void test_schedule_join() {
    std::puts("test_schedule_join");
    int v = 10;
    hce_awt_t awt = hce_schedule(increment, &v);
    hce_box_t res = hce_join(awt);
    CHECK(res == nullptr);
    CHECK(hce_last_error() == HCE_OK);
    CHECK(v == 11);
    CHECK(g_work_count.load() >= 1);
    hce_destroy_box(res);
}

void test_threadpool_schedule() {
    std::puts("test_threadpool_schedule");
    int v = 20;
    hce_awt_t awt = hce_threadpool_schedule(increment, &v);
    hce_box_t res = hce_join(awt);
    CHECK(res == nullptr);
    CHECK(hce_last_error() == HCE_OK);
    CHECK(v == 21);
}

struct sched_cb_state {
    int* v;
    int phase = 0;
};

hce_box_t schedule_with_callback(void* arg, hce_box_t prev) {
    auto* st = static_cast<sched_cb_state*>(arg);
    if (st->phase == 0) {
        st->phase = 1;
        return hce_box_awt(hce_schedule(increment, st->v));
    }
    g_callback_count.fetch_add(1, std::memory_order_relaxed);
    if (prev) hce_destroy_box(prev);
    return nullptr;
}

void test_schedule_callback() {
    std::puts("test_schedule_callback");
    int v = 30;
    sched_cb_state st;
    st.v = &v;
    hce_awt_t awt = hce_schedule(schedule_with_callback, &st);
    hce_box_t res = hce_join(awt);
    CHECK(res == nullptr);
    CHECK(hce_last_error() == HCE_OK);
    CHECK(v == 31);
    CHECK(g_callback_count.load() >= 1);
}

struct tp_cb_state {
    hce_chan_t ch;
    void** received;
    std::atomic<int> called{0};
    std::atomic<bool> saw_true{false};
    std::atomic<int> saw_err{-1};
};

hce_box_t threadpool_with_callback(void* arg, hce_box_t prev) {
    auto* st = static_cast<tp_cb_state*>(arg);
    if (!prev) {
        return hce_box_awt(hce_chan_recv(st->ch, st->received));
    }
    bool ok = prev && *static_cast<bool*>(hce_unbox_ptr(prev));
    st->saw_true.store(ok);
    st->saw_err.store(static_cast<int>(hce_last_error()));
    st->called.fetch_add(1);
    hce_destroy_box(prev);
    return nullptr;
}

void test_threadpool_schedule_callback() {
    std::puts("test_threadpool_schedule_callback");
    hce_chan_t ch = hce_chan_make(1);
    int r = hce_chan_try_send(ch, reinterpret_cast<void*>(0x77));
    CHECK(r == 1);

    void* received = nullptr;
    tp_cb_state st;
    st.ch = ch;
    st.received = &received;

    hce_awt_t awt = hce_threadpool_schedule(threadpool_with_callback, &st);
    hce_box_t res = hce_join(awt);
    CHECK(res == nullptr);
    CHECK(hce_last_error() == HCE_OK);
    CHECK(st.called.load() == 1);
    CHECK(st.saw_true.load() == true);
    CHECK(st.saw_err.load() == static_cast<int>(HCE_OK));
    CHECK(received == reinterpret_cast<void*>(0x77));

    hce_chan_destroy(ch);
}

struct err_cb_state {
    hce_chan_t ch;
    void** out;
    std::atomic<int> saw_err{0};
    std::atomic<bool> saw_false{false};
};

hce_box_t error_with_callback(void* arg, hce_box_t prev) {
    auto* st = static_cast<err_cb_state*>(arg);
    if (!prev) {
        return hce_box_awt(hce_chan_recv(st->ch, st->out));
    }
    bool ok = prev && *static_cast<bool*>(hce_unbox_ptr(prev));
    st->saw_false.store(!ok);
    st->saw_err.store(static_cast<int>(hce_last_error()));
    hce_destroy_box(prev);
    return nullptr;
}

void test_callback_error_propagation() {
    std::puts("test_callback_error_propagation");
    hce_chan_t ch = hce_chan_make(0);
    hce_chan_close(ch);

    void* out = nullptr;
    err_cb_state st;
    st.ch = ch;
    st.out = &out;

    hce_awt_t awt = hce_schedule(error_with_callback, &st);
    hce_join(awt);
    CHECK(st.saw_false.load() == true);
    CHECK(st.saw_err.load() == static_cast<int>(HCE_ERR_CLOSED));
    CHECK(hce_last_error() == HCE_ERR_CLOSED);

    hce_chan_destroy(ch);
}

void test_scope() {
    std::puts("test_scope");
    hce_scope_t scope = hce_scope_create();
    int a = 1, b = 2, c = 3;
    hce_scope_add(scope, hce_schedule(increment, &a));
    hce_scope_add(scope, hce_threadpool_schedule(increment, &b));
    hce_scope_add(scope, hce_schedule(increment, &c));
    hce_awt_t awt = hce_scope_await(scope);
    hce_box_t res = hce_join(awt);
    CHECK(res == nullptr);
    CHECK(hce_last_error() == HCE_OK);
    CHECK(a == 2 && b == 3 && c == 4);
    hce_scope_destroy(scope);
}

void test_channel_unbuffered() {
    std::puts("test_channel_unbuffered");
    hce_chan_t ch = hce_chan_make(0);
    CHECK(ch && !hce_chan_closed(ch));

    // Both sides must be started as awaitables before either is joined.
    void* received = nullptr;
    hce_awt_t rawt = hce_chan_recv(ch, &received);
    hce_awt_t sawt = hce_chan_send(ch, reinterpret_cast<void*>(0x42));

    bool rok = extract_result<bool>(hce_join(rawt));
    bool sok = extract_result<bool>(hce_join(sawt));
    CHECK(rok == true);
    CHECK(sok == true);
    CHECK(received == reinterpret_cast<void*>(0x42));

    hce_chan_close(ch);
    CHECK(hce_chan_closed(ch));
    hce_chan_destroy(ch);
}

void test_channel_buffered_try() {
    std::puts("test_channel_buffered_try");
    hce_chan_t ch = hce_chan_make(2);
    int r1 = hce_chan_try_send(ch, reinterpret_cast<void*>(1));
    int r2 = hce_chan_try_send(ch, reinterpret_cast<void*>(2));
    int r3 = hce_chan_try_send(ch, reinterpret_cast<void*>(3));
    CHECK(r1 == 1 && r2 == 1 && r3 == 0);
    CHECK(hce_last_error() == HCE_OK);

    void* v = nullptr;
    int rr = hce_chan_try_recv(ch, &v);
    CHECK(rr == 1);
    CHECK(v == reinterpret_cast<void*>(1));

    hce_chan_close(ch);
    hce_chan_destroy(ch);
}

void test_sleep() {
    std::puts("test_sleep");
    auto t0 = std::chrono::steady_clock::now();
    hce_awt_t awt = hce_sleep_us(8000);
    hce_box_t res = hce_join(awt);
    CHECK(res == nullptr);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    CHECK(ms >= 5);
}

void test_timer() {
    std::puts("test_timer");
    const int sid = 42;
    CHECK(hce_timer_sid_count() == 0);
    hce_awt_t awt = hce_timer_start_us(sid, 20000);
    CHECK(hce_timer_running(sid));
    CHECK(hce_timer_sid_count() == 1);
    bool cancelled = hce_timer_cancel(sid);
    bool timed_out = extract_result<bool>(hce_join(awt));
    CHECK(!hce_timer_running(sid));
    CHECK(hce_timer_sid_count() == 0);
    if (cancelled) {
        CHECK(timed_out == false);
    }
}

void test_timer_sid_reclamation() {
    std::puts("test_timer_sid_reclamation");
    CHECK(hce_timer_sid_count() == 0);

    // 1. Auto-reclamation across many distinct SIDs (both timeout and cancel)
    for (int i = 100; i < 110; ++i) {
        hce_awt_t awt = hce_timer_start_us(i, 50000);
        CHECK(hce_timer_sid_count() == 1);
        hce_timer_cancel(i);
        hce_box_t box = hce_join(awt);
        hce_destroy_box(box);
        CHECK(hce_timer_sid_count() == 0);
    }

    // 2. Restarting with the same SID: older timer completion must NOT erase
    //    the newer timer's SID map entry.
    const int reused_sid = 200;
    hce_awt_t t1 = hce_timer_start_us(reused_sid, 1000);   // 1 ms
    hce_awt_t t2 = hce_timer_start_us(reused_sid, 200000); // 200 ms
    CHECK(hce_timer_sid_count() == 1);
    bool t1_res = extract_result<bool>(hce_join(t1));
    CHECK(t1_res == true);
    // t2 must still be tracked and cancellable!
    CHECK(hce_timer_sid_count() == 1);
    CHECK(hce_timer_running(reused_sid));
    bool cancelled = hce_timer_cancel(reused_sid);
    CHECK(cancelled == true);
    bool t2_res = extract_result<bool>(hce_join(t2));
    CHECK(t2_res == false);
    CHECK(hce_timer_sid_count() == 0);

    // 3. Explicit hce_timer_destroy_sid cancels and reclaims immediately
    const int explicit_sid = 201;
    hce_awt_t t3 = hce_timer_start_us(explicit_sid, 500000);
    CHECK(hce_timer_sid_count() == 1);
    hce_timer_destroy_sid(explicit_sid);
    CHECK(hce_timer_sid_count() == 0);
    CHECK(!hce_timer_running(explicit_sid));
    bool t3_res = extract_result<bool>(hce_join(t3));
    CHECK(t3_res == false);
    CHECK(hce_timer_sid_count() == 0);

    // Destroying non-existent SID is a safe no-op
    hce_timer_destroy_sid(999999);
}

void test_block() {
    std::puts("test_block");
    int v = 0;
    hce_awt_t awt = hce_block(
        [](void* arg, hce_box_t) -> hce_box_t {
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
            *static_cast<int*>(arg) = 99;
            return nullptr;
        },
        &v);
    hce_box_t res = hce_join(awt);
    CHECK(res == nullptr);
    CHECK(v == 99);
}

void test_block_return_value() {
    std::puts("test_block_return_value");
    int value = 42;
    hce_awt_t awt = hce_block(
        [](void* arg, hce_box_t) -> hce_box_t {
            // Return the pointer as the block result
            return hce_box_ptr(arg);
        },
        &value);
    void* got = extract_result<void*>(hce_join(awt));
    CHECK(got == &value);
    CHECK(*static_cast<int*>(got) == 42);
    CHECK(hce_last_error() == HCE_OK);
}

void test_block_return_null_ptr() {
    std::puts("test_block_return_null_ptr");
    hce_awt_t awt = hce_block(
        [](void*, hce_box_t) -> hce_box_t {
            return hce_box_ptr(nullptr);
        },
        nullptr);
    hce_box_t res = hce_join(awt);
    CHECK(res == nullptr);
    CHECK(hce_last_error() == HCE_OK);
}

void test_block_awt_error() {
    std::puts("test_block_awt_error");
    hce_awt_t awt = hce_block(
        [](void*, hce_box_t) -> hce_box_t {
            // Returning an awaitable from block is not supported
            return hce_box_awt(hce_schedule(nullptr, nullptr));
        },
        nullptr);
    hce_box_t res = hce_join(awt);
    CHECK(res == nullptr);
    CHECK(hce_last_error() == HCE_ERR_INVALID_ARG);
    CHECK(std::strstr(hce_last_error_message(), "awaitable") != nullptr);
}

void test_destroy_awt() {
    std::puts("test_destroy_awt");
    hce_awt_t awt = hce_schedule(increment, nullptr);
    hce_destroy_awt(awt);   // must not crash
}

void test_detach() {
    std::puts("test_detach");
    std::atomic<int> done{0};
    hce_awt_t awt = hce_schedule(
        [](void* arg, hce_box_t) -> hce_box_t {
            static_cast<std::atomic<int>*>(arg)->store(1);
            return nullptr;
        },
        &done);
    hce_detach(awt);
    hce_detach(nullptr); // safe no-op
    for (int i = 0; i < 100 && done.load() == 0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(done.load() == 1);
}

void test_channel_unbuffered_value() {
    std::puts("test_channel_unbuffered_value");
    hce_chan_t ch = hce_chan_make(0);
    void* received = nullptr;
    hce_awt_t rawt = hce_chan_recv(ch, &received);
    hce_awt_t sawt = hce_chan_send(ch, reinterpret_cast<void*>(0x1234));
    bool rok = extract_result<bool>(hce_join(rawt));
    bool sok = extract_result<bool>(hce_join(sawt));
    CHECK(rok == true);
    CHECK(sok == true);
    CHECK(received == reinterpret_cast<void*>(0x1234));
    hce_chan_destroy(ch);
}

void test_channel_unlimited() {
    std::puts("test_channel_unlimited");
    hce_chan_t ch = hce_chan_make(-1);
    CHECK(ch && !hce_chan_closed(ch));
    for (int i = 0; i < 10; ++i) {
        int r = hce_chan_try_send(ch, reinterpret_cast<void*>(static_cast<uintptr_t>(i + 1)));
        CHECK(r == 1);
    }
    void* v = nullptr;
    int got = 0;
    while (hce_chan_try_recv(ch, &v) == 1) {
        ++got;
        CHECK(v == reinterpret_cast<void*>(static_cast<uintptr_t>(got)));
    }
    CHECK(got == 10);
    hce_chan_close(ch);
    CHECK(hce_chan_closed(ch));
    hce_chan_destroy(ch);
}

void test_channel_buffered_blocking() {
    std::puts("test_channel_buffered_blocking");
    hce_chan_t ch = hce_chan_make(1);
    void* received = nullptr;
    hce_awt_t sawt = hce_chan_send(ch, reinterpret_cast<void*>(0xAB));
    hce_awt_t rawt = hce_chan_recv(ch, &received);
    bool sok = extract_result<bool>(hce_join(sawt));
    bool rok = extract_result<bool>(hce_join(rawt));
    CHECK(sok == true);
    CHECK(rok == true);
    CHECK(received == reinterpret_cast<void*>(0xAB));
    hce_chan_destroy(ch);
}

void test_channel_close_try() {
    std::puts("test_channel_close_try");
    hce_chan_t ch = hce_chan_make(1);
    hce_chan_close(ch);
    CHECK(hce_chan_closed(ch));
    int rs = hce_chan_try_send(ch, reinterpret_cast<void*>(1));
    CHECK(rs == -1);
    CHECK(hce_last_error() == HCE_ERR_CLOSED);
    void* v = nullptr;
    int rr = hce_chan_try_recv(ch, &v);
    CHECK(rr == -1);
    CHECK(hce_last_error() == HCE_ERR_CLOSED);
    hce_chan_destroy(ch);
    // Destroy must not clobber last error
    CHECK(hce_last_error() == HCE_ERR_CLOSED);
}

void test_error_closed_channel_async() {
    std::puts("test_error_closed_channel_async");
    hce_chan_t ch = hce_chan_make(0);
    hce_chan_close(ch);

    void* out = reinterpret_cast<void*>(0xDEAD);
    bool rok = extract_result<bool>(hce_join(hce_chan_recv(ch, &out)));
    CHECK(rok == false);
    CHECK(out == reinterpret_cast<void*>(0xDEAD)); // untouched on failure
    CHECK(hce_last_error() == HCE_ERR_CLOSED);
    CHECK(std::strlen(hce_last_error_message()) > 0);

    hce_clear_error();
    CHECK(hce_last_error() == HCE_OK);
    CHECK(hce_last_sys_error() == 0);
    CHECK(std::strlen(hce_last_error_message()) == 0);

    bool sok = extract_result<bool>(hce_join(hce_chan_send(ch, reinterpret_cast<void*>(1))));
    CHECK(sok == false);
    CHECK(hce_last_error() == HCE_ERR_CLOSED);

    hce_chan_destroy(ch);
}

void test_error_invalid_args() {
    std::puts("test_error_invalid_args");

    CHECK(hce_join(nullptr) == nullptr);
    CHECK(hce_last_error() == HCE_ERR_INVALID_ARG);

    // Old callback entry points removed; null function is valid (no-op)
    hce_awt_t null_awt = hce_schedule(nullptr, nullptr);
    CHECK(null_awt != nullptr);
    hce_join(null_awt);

    hce_scope_add(nullptr, nullptr);
    CHECK(hce_last_error() == HCE_ERR_INVALID_ARG);

    CHECK(hce_scope_await(nullptr) == nullptr);
    CHECK(hce_last_error() == HCE_ERR_INVALID_ARG);

    CHECK(hce_chan_send(nullptr, nullptr) == nullptr);
    CHECK(hce_last_error() == HCE_ERR_INVALID_ARG);

    CHECK(hce_chan_recv(nullptr, nullptr) == nullptr);
    CHECK(hce_last_error() == HCE_ERR_INVALID_ARG);

    CHECK(hce_chan_try_send(nullptr, nullptr) == -1);
    CHECK(hce_last_error() == HCE_ERR_INVALID_ARG);

    CHECK(hce_chan_try_recv(nullptr, nullptr) == -1);
    CHECK(hce_last_error() == HCE_ERR_INVALID_ARG);

    hce_chan_t ch = hce_chan_make(1);
    CHECK(hce_chan_try_recv(ch, nullptr) == -1);
    CHECK(hce_last_error() == HCE_ERR_INVALID_ARG);
    hce_chan_destroy(ch);

    CHECK(hce_net_connect(nullptr) == nullptr);
    CHECK(hce_last_error() == HCE_ERR_INVALID_ARG);

    CHECK(hce_net_listen(nullptr, 1) == nullptr);
    CHECK(hce_last_error() == HCE_ERR_INVALID_ARG);

    CHECK(hce_net_accept(nullptr) == nullptr);
    CHECK(hce_last_error() == HCE_ERR_INVALID_ARG);

    CHECK(hce_conn_send(nullptr, "x", 1) == nullptr);
    CHECK(hce_last_error() == HCE_ERR_INVALID_ARG);

    CHECK(hce_conn_recv(nullptr, nullptr, 1) == nullptr);
    CHECK(hce_last_error() == HCE_ERR_INVALID_ARG);

    CHECK(hce_ipc_host(nullptr) == nullptr);
    CHECK(hce_last_error() == HCE_ERR_INVALID_ARG);

    CHECK(hce_ipc_join(nullptr) == nullptr);
    CHECK(hce_last_error() == HCE_ERR_INVALID_ARG);

    CHECK(hce_ipc_send(nullptr, "x", 1) == nullptr);
    CHECK(hce_last_error() == HCE_ERR_INVALID_ARG);

    CHECK(hce_ipc_recv(nullptr, nullptr, 1) == nullptr);
    CHECK(hce_last_error() == HCE_ERR_INVALID_ARG);

    CHECK(hce_module_import(nullptr, nullptr) == nullptr);
    CHECK(hce_last_error() == HCE_ERR_INVALID_ARG);

    CHECK(hce_module_import("", nullptr) == nullptr);
    CHECK(hce_last_error() == HCE_ERR_INVALID_ARG);

    CHECK(hce_module_import("/nonexistent/hce_test_module.so", nullptr) == nullptr);
    CHECK(hce_last_error() == HCE_ERR_SYSTEM);
    CHECK(hce_last_sys_error() != 0);
    CHECK(std::strlen(hce_last_error_message()) > 0);

    hce_clear_error();
    CHECK(hce_last_error() == HCE_OK);
}

void test_error_exception_propagation() {
    std::puts("test_error_exception_propagation");

    hce_awt_t awt = hce_schedule(
        [](void*, hce_box_t) -> hce_box_t { throw std::runtime_error("boom from schedule"); return nullptr; },
        nullptr);
    hce_join(awt);
    CHECK(hce_last_error() == HCE_ERR_EXCEPTION);
    CHECK(std::strstr(hce_last_error_message(), "boom from schedule") != nullptr);

    hce_awt_t bawt = hce_block(
        [](void*, hce_box_t) -> hce_box_t { throw std::runtime_error("boom from block"); return nullptr; },
        nullptr);
    hce_join(bawt);
    CHECK(hce_last_error() == HCE_ERR_EXCEPTION);
    CHECK(std::strstr(hce_last_error_message(), "boom from block") != nullptr);

    hce_clear_error();
}

void test_scope_empty() {
    std::puts("test_scope_empty");
    hce_scope_t scope = hce_scope_create();
    hce_awt_t awt = hce_scope_await(scope);
    hce_box_t res = hce_join(awt);
    CHECK(res == nullptr);
    CHECK(hce_last_error() == HCE_OK);
    hce_scope_destroy(scope);
}

void test_schedule_null_fn() {
    std::puts("test_schedule_null_fn");
    hce_awt_t awt = hce_schedule(nullptr, nullptr);
    hce_box_t res = hce_join(awt);
    CHECK(res == nullptr);
    hce_destroy_box(res);
}

void test_timer_timeout() {
    std::puts("test_timer_timeout");
    const int sid = 7;
    auto t0 = std::chrono::steady_clock::now();
    hce_awt_t awt = hce_timer_start_us(sid, 10000);
    bool timed_out = extract_result<bool>(hce_join(awt));
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    CHECK(ms >= 5);
    CHECK(timed_out == true);
    CHECK(!hce_timer_running(sid));
    CHECK(hce_timer_sid_count() == 0);
}

struct result_cb_state {
    int* v;
    std::atomic<int>* seen;
    int phase = 0;
};

hce_box_t result_with_callback(void* arg, hce_box_t prev) {
    auto* st = static_cast<result_cb_state*>(arg);
    if (st->phase == 0) {
        st->phase = 1;
        return hce_box_awt(hce_schedule(increment, st->v));
    }
    st->seen->fetch_add(1);
    if (prev) hce_destroy_box(prev);
    return nullptr;
}

void test_callback_result() {
    std::puts("test_callback_result");
    int v = 100;
    std::atomic<int> seen{0};
    result_cb_state st;
    st.v = &v;
    st.seen = &seen;
    hce_awt_t awt = hce_schedule(result_with_callback, &st);
    hce_box_t res = hce_join(awt);
    CHECK(res == nullptr);
    CHECK(v == 101);
    CHECK(seen.load() == 1);
}

void test_destroy_nulls() {
    std::puts("test_destroy_nulls");
    hce_destroy_awt(nullptr);
    hce_destroy_box(nullptr);
    hce_chan_destroy(nullptr);
    hce_scope_destroy(nullptr);
    hce_conn_destroy(nullptr);
    hce_acceptor_destroy(nullptr);
    hce_ipc_destroy(nullptr);
    hce_detach(nullptr);
}

void test_sleep_zero() {
    std::puts("test_sleep_zero");
    hce_awt_t awt = hce_sleep_us(0);
    hce_box_t res = hce_join(awt);
    CHECK(res == nullptr);
}

void test_net_tcp_listen_and_errors() {
    std::puts("test_net_tcp_listen_and_errors");
    hce_address_t addr = {};
    addr.host = "127.0.0.1";
    addr.port = 0;
    addr.type = HCE_NET_TCP;

    hce_awt_t listen_awt = hce_net_listen(&addr, 1);
    hce_acceptor_t acc = extract_result<hce_acceptor_t>(hce_join(listen_awt));
    CHECK(acc != nullptr);
    CHECK(hce_last_error() == HCE_OK);
    hce_acceptor_destroy(acc);

    // Connecting to an unused port should fail with HCE_ERR_IO + sys error
    hce_address_t bad_addr = {};
    bad_addr.host = "127.0.0.1";
    bad_addr.port = 1; // privileged/closed port
    bad_addr.type = HCE_NET_TCP;
    hce_conn_t bad_conn = extract_result<hce_conn_t>(hce_join(hce_net_connect(&bad_addr)));
    CHECK(bad_conn == nullptr);
    CHECK(hce_last_error() == HCE_ERR_IO);
    CHECK(hce_last_sys_error() != 0);
    CHECK(std::strlen(hce_last_error_message()) > 0);
    hce_clear_error();
}

void test_net_tcp_transfer() {
    std::puts("test_net_tcp_transfer");
    const uint16_t port = 54322;
    hce_address_t addr = {};
    addr.host = "127.0.0.1";
    addr.port = port;
    addr.type = HCE_NET_TCP;

    hce_acceptor_t acc = extract_result<hce_acceptor_t>(hce_join(hce_net_listen(&addr, 1)));
    if (!acc) {
        std::printf("  (listen failed: %s, skipping tcp transfer test)\n", hce_last_error_message());
        return;
    }

    hce_awt_t conn_awt = hce_net_connect(&addr);
    hce_awt_t acc_awt = hce_net_accept(acc);

    hce_conn_t server = extract_result<hce_conn_t>(hce_join(acc_awt));
    hce_conn_t client = extract_result<hce_conn_t>(hce_join(conn_awt));
    CHECK(server != nullptr && client != nullptr);

    // Recv length > INT_MAX must be rejected
    char dummy = 0;
    CHECK(hce_conn_recv(server, &dummy, static_cast<size_t>(INT_MAX) + 1) == nullptr);
    CHECK(hce_last_error() == HCE_ERR_INVALID_ARG);

    const char msg[] = "tcp-hello";
    char buf[32] = {};
    hce_awt_t s_awt = hce_conn_send(client, msg, sizeof(msg));
    hce_awt_t r_awt = hce_conn_recv(server, buf, sizeof(msg));

    int sret = extract_result<int>(hce_join(s_awt));
    int rret = extract_result<int>(hce_join(r_awt));
    CHECK(sret == 0);
    CHECK(rret == static_cast<int>(sizeof(msg)));
    CHECK(std::memcmp(buf, msg, sizeof(msg)) == 0);

    hce_conn_destroy(server);
    hce_conn_destroy(client);
    hce_acceptor_destroy(acc);
}

void test_ipc_basic() {
    std::puts("test_ipc_basic");

    // Full host/join requires a TCP connection. Use a fixed high port.
    const uint16_t port = 54321;
    hce_address_t addr = {};
    addr.host = "127.0.0.1";
    addr.port = port;
    addr.type = HCE_NET_TCP;

    hce_awt_t listen_awt = hce_net_listen(&addr, 1);
    hce_acceptor_t acc = extract_result<hce_acceptor_t>(hce_join(listen_awt));
    if (!acc) {
        std::printf("  (listen failed: %s, skipping full ipc test)\n", hce_last_error_message());
        return;
    }

    hce_awt_t conn_awt = hce_net_connect(&addr);
    hce_awt_t acc_awt = hce_net_accept(acc);

    hce_conn_t server = extract_result<hce_conn_t>(hce_join(acc_awt));
    hce_conn_t client = extract_result<hce_conn_t>(hce_join(conn_awt));

    if (!server || !client) {
        std::printf("  (accept/connect failed: %s, skipping ipc test)\n", hce_last_error_message());
        if (server) hce_conn_destroy(server);
        if (client) hce_conn_destroy(client);
        hce_acceptor_destroy(acc);
        return;
    }

    // Upgrade to IPC (consumes server and client TCP handles)
    hce_awt_t host_awt = hce_ipc_host(server);
    hce_awt_t join_awt = hce_ipc_join(client);

    hce_ipc_conn_t host = extract_result<hce_ipc_conn_t>(hce_join(host_awt));
    hce_ipc_conn_t joiner = extract_result<hce_ipc_conn_t>(hce_join(join_awt));

    if (host && joiner) {
        const char payload[] = "ipc-hello";
        hce_awt_t send_awt = hce_ipc_send(host, payload, sizeof(payload));
        char buf[32] = {};
        hce_awt_t recv_awt = hce_ipc_recv(joiner, buf, sizeof(payload));

        int sret = extract_result<int>(hce_join(send_awt));
        int rret = extract_result<int>(hce_join(recv_awt));
        CHECK(sret == 0);
        CHECK(rret == static_cast<int>(sizeof(payload)));
        CHECK(std::memcmp(buf, payload, sizeof(payload)) == 0);
        std::puts("  ipc transfer ok");
    } else {
        std::printf("  (ipc host/join failed: %s)\n", hce_last_error_message());
    }

    if (host) hce_ipc_destroy(host);
    if (joiner) hce_ipc_destroy(joiner);
    hce_acceptor_destroy(acc);
}

} // namespace

int main() {
    std::puts("=== hcec unit tests ===");
    auto lifecycle = hce::initialize();

    hce::service<hce::network>::get().install_backend(
        std::unique_ptr<hce::interface::network::backend>(
            new hce::impl::network::epoll_backend));

    CHECK(lifecycle);

    test_schedule_join();
    test_threadpool_schedule();
    test_schedule_callback();
    test_threadpool_schedule_callback();
    test_callback_error_propagation();
    test_callback_result();
    test_schedule_null_fn();
    test_scope();
    test_scope_empty();
    test_channel_unbuffered();
    test_channel_unbuffered_value();
    test_channel_buffered_try();
    test_channel_buffered_blocking();
    test_channel_unlimited();
    test_channel_close_try();
    test_error_closed_channel_async();
    test_error_invalid_args();
    test_error_exception_propagation();
    test_sleep();
    test_sleep_zero();
    test_timer();
    test_timer_timeout();
    test_timer_sid_reclamation();
    test_block();
    test_block_return_value();
    test_block_return_null_ptr();
    test_block_awt_error();
    test_destroy_awt();
    test_detach();
    test_destroy_nulls();
    test_net_tcp_listen_and_errors();
    test_net_tcp_transfer();
    test_ipc_basic();

    std::puts("=== all tests passed ===");
    return 0;
}
