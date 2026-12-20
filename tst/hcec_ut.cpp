// SPDX-License-Identifier: MIT
// Thorough unit tests for the hcec C API shim.
//
// Build with the project's CMake (links hce + hcec) or manually:
//   g++ -std=c++20 -Iinc -Iloguru hcec_ut.cpp -lhce -lhcec -lpthread -ldl
//
// The process must have an active hce::lifecycle; this file creates one.

#include "hcec/hcec.h"
#include <hce/core.hpp>
#include <hce/lifecycle.hpp>

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

namespace {

std::atomic<int> g_work_count{0};
std::atomic<int> g_callback_count{0};

void increment(void* arg) {
    if (arg) {
        *static_cast<int*>(arg) += 1;
    }
    g_work_count.fetch_add(1, std::memory_order_relaxed);
}

void on_done(void* /*arg*/, void* /*result*/) {
    g_callback_count.fetch_add(1, std::memory_order_relaxed);
}

void test_schedule_join() {
    std::puts("test_schedule_join");
    int v = 10;
    hce_awt_t awt = hce_schedule(increment, &v);
    void* res = hce_join(awt);
    assert(v == 11);
    assert(g_work_count.load() >= 1);
    hce_destroy_result(res);
}

void test_threadpool_schedule() {
    std::puts("test_threadpool_schedule");
    int v = 20;
    hce_awt_t awt = hce_threadpool_schedule(increment, &v);
    hce_join(awt);
    assert(v == 21);
}

void test_schedule_callback() {
    std::puts("test_schedule_callback");
    int v = 30;
    hce_awt_t work = hce_schedule(increment, &v);
    hce_awt_t cb = hce_schedule_callback(work, on_done, nullptr);
    hce_join(cb);
    assert(v == 31);
    assert(g_callback_count.load() >= 1);
}

void test_scope() {
    std::puts("test_scope");
    hce_scope_t scope = hce_scope_create();
    int a = 1, b = 2, c = 3;
    hce_scope_add(scope, hce_schedule(increment, &a));
    hce_scope_add(scope, hce_threadpool_schedule(increment, &b));
    hce_scope_add(scope, hce_schedule(increment, &c));
    hce_awt_t awt = hce_scope_await(scope);
    hce_join(awt);
    assert(a == 2 && b == 3 && c == 4);
    hce_scope_destroy(scope);
}

void test_channel_unbuffered() {
    std::puts("test_channel_unbuffered");
    hce_chan_t ch = hce_chan_make(0);
    assert(ch && !hce_chan_closed(ch));

    // Sender runs on the scheduler so the unbuffered hand-off can complete
    hce_awt_t sender = hce_schedule(
        [](void* arg) {
            hce_chan_t c = static_cast<hce_chan_t>(arg);
            hce_join(hce_chan_send(c, reinterpret_cast<void*>(0x42)));
        },
        ch);

    hce_awt_t receiver = hce_chan_recv(ch);
    void* boxed = hce_join(receiver);
    hce_join(sender);

    hce_chan_close(ch);
    assert(hce_chan_closed(ch));
    hce_chan_destroy(ch);
    hce_destroy_result(boxed);
}

void test_channel_buffered_try() {
    std::puts("test_channel_buffered_try");
    hce_chan_t ch = hce_chan_make(2);
    int r1 = hce_chan_try_send(ch, reinterpret_cast<void*>(1));
    int r2 = hce_chan_try_send(ch, reinterpret_cast<void*>(2));
    assert(r1 == 1 && r2 == 1);

    void* v = nullptr;
    int rr = hce_chan_try_recv(ch, &v);
    assert(rr == 1);
    // value is written by the implementation

    hce_chan_close(ch);
    hce_chan_destroy(ch);
}

void test_sleep() {
    std::puts("test_sleep");
    auto t0 = std::chrono::steady_clock::now();
    hce_awt_t awt = hce_sleep_us(8000);
    hce_join(awt);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    assert(ms >= 5);
}

void test_timer() {
    std::puts("test_timer");
    const int sid = 42;
    hce_awt_t awt = hce_timer_start_us(sid, 20000);
    assert(hce_timer_running(sid));
    bool cancelled = hce_timer_cancel(sid);
    void* res = hce_join(awt);
    hce_destroy_result(res);
    assert(!hce_timer_running(sid));
    (void)cancelled;
}

void test_block() {
    std::puts("test_block");
    int v = 0;
    hce_awt_t awt = hce_block(
        [](void* arg) {
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
            *static_cast<int*>(arg) = 99;
        },
        &v);
    hce_join(awt);
    assert(v == 99);
}

void test_destroy_awt() {
    std::puts("test_destroy_awt");
    hce_awt_t awt = hce_schedule(increment, nullptr);
    hce_destroy_awt(awt);   // must not crash
}

} // namespace

int main() {
    std::puts("=== hcec unit tests ===");
    auto lifecycle = hce::initialize();
    assert(lifecycle);

    test_schedule_join();
    test_threadpool_schedule();
    test_schedule_callback();
    test_scope();
    test_channel_unbuffered();
    test_channel_buffered_try();
    test_sleep();
    test_timer();
    test_block();
    test_destroy_awt();

    std::puts("=== all tests passed ===");
    return 0;
}
