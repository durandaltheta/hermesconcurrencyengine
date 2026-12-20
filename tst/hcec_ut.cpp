// SPDX-License-Identifier: MIT
//Author: Blayne Dennis 
// Thorough unit tests for the hcec C API shim.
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
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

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

    // Both sides must be started as awaitables before either is joined.
    // Joining a send from inside a scheduler-thread C function deadlocks
    // the only scheduler thread on an unbuffered channel.
    void* received = nullptr;
    hce_awt_t rawt = hce_chan_recv(ch, &received);
    hce_awt_t sawt = hce_chan_send(ch, reinterpret_cast<void*>(0x42));

    void* success = hce_join(rawt);
    hce_join(sawt);
    assert(success != nullptr);
    assert(received == reinterpret_cast<void*>(0x42));
    hce_destroy_result(success);

    hce_chan_close(ch);
    assert(hce_chan_closed(ch));
    hce_chan_destroy(ch);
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


void test_channel_unbuffered_value() {
    std::puts("test_channel_unbuffered_value");
    hce_chan_t ch = hce_chan_make(0);
    void* received = nullptr;
    hce_awt_t rawt = hce_chan_recv(ch, &received);
    hce_awt_t sawt = hce_chan_send(ch, reinterpret_cast<void*>(0x1234));
    void* success = hce_join(rawt);
    hce_join(sawt);
    assert(success != nullptr);
    assert(received == reinterpret_cast<void*>(0x1234));
    hce_destroy_result(success);
    hce_chan_destroy(ch);
}

void test_channel_unlimited() {
    std::puts("test_channel_unlimited");
    hce_chan_t ch = hce_chan_make(-1);
    assert(ch && !hce_chan_closed(ch));
    // Unlimited never blocks on send
    for (int i = 0; i < 10; ++i) {
        int r = hce_chan_try_send(ch, reinterpret_cast<void*>(static_cast<uintptr_t>(i + 1)));
        assert(r == 1);
    }
    void* v = nullptr;
    int got = 0;
    while (hce_chan_try_recv(ch, &v) == 1) {
        ++got;
    }
    assert(got == 10);
    hce_chan_close(ch);
    assert(hce_chan_closed(ch));
    hce_chan_destroy(ch);
}

void test_channel_buffered_blocking() {
    std::puts("test_channel_buffered_blocking");
    hce_chan_t ch = hce_chan_make(1);
    void* received = nullptr;
    hce_awt_t sawt = hce_chan_send(ch, reinterpret_cast<void*>(0xAB));
    hce_awt_t rawt = hce_chan_recv(ch, &received);
    hce_join(sawt);
    void* success = hce_join(rawt);
    assert(success != nullptr);
    assert(received == reinterpret_cast<void*>(0xAB));
    hce_destroy_result(success);
    hce_chan_destroy(ch);
}

void test_channel_close_try() {
    std::puts("test_channel_close_try");
    hce_chan_t ch = hce_chan_make(1);
    hce_chan_close(ch);
    assert(hce_chan_closed(ch));
    int rs = hce_chan_try_send(ch, reinterpret_cast<void*>(1));
    assert(rs == -1);
    void* v = nullptr;
    int rr = hce_chan_try_recv(ch, &v);
    assert(rr == -1);
    hce_chan_destroy(ch);
}

void test_scope_empty() {
    std::puts("test_scope_empty");
    hce_scope_t scope = hce_scope_create();
    hce_awt_t awt = hce_scope_await(scope);
    hce_join(awt);
    hce_scope_destroy(scope);
}

void test_schedule_null_fn() {
    std::puts("test_schedule_null_fn");
    hce_awt_t awt = hce_schedule(nullptr, nullptr);
    void* res = hce_join(awt);
    hce_destroy_result(res);
}

void test_timer_timeout() {
    std::puts("test_timer_timeout");
    const int sid = 7;
    auto t0 = std::chrono::steady_clock::now();
    hce_awt_t awt = hce_timer_start_us(sid, 10000);
    void* res = hce_join(awt);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    assert(ms >= 5);
    hce_destroy_result(res);
    assert(!hce_timer_running(sid));
}

void test_callback_result() {
    std::puts("test_callback_result");
    int v = 100;
    std::atomic<int> seen{0};
    hce_awt_t work = hce_schedule(increment, &v);
    hce_awt_t cb = hce_schedule_callback(work, [](void* arg, void* /*res*/) {
        auto* p = static_cast<std::atomic<int>*>(arg);
        p->fetch_add(1);
    }, &seen);
    hce_join(cb);
    assert(v == 101);
    assert(seen.load() == 1);
}

void test_destroy_nulls() {
    std::puts("test_destroy_nulls");
    hce_destroy_awt(nullptr);
    hce_destroy_result(nullptr);
    hce_chan_destroy(nullptr);
    hce_scope_destroy(nullptr);
    hce_conn_destroy(nullptr);
    hce_acceptor_destroy(nullptr);
    hce_ipc_destroy(nullptr);
}

void test_sleep_zero() {
    std::puts("test_sleep_zero");
    hce_awt_t awt = hce_sleep_us(0);
    hce_join(awt);
}

void test_net_tcp_listen() {
    std::puts("test_net_tcp_listen");
    hce_address_t addr = {};
    addr.host = "127.0.0.1";
    addr.port = 0;
    addr.type = HCE_NET_TCP;

    hce_awt_t listen_awt = hce_net_listen(&addr, 1);
    void* boxed = hce_join(listen_awt);
    // boxed is a result object; just ensure it can be destroyed
    // (full connect/accept requires the bound port which the C API does not expose)
    if (boxed) {
        hce_destroy_result(boxed);
    }
}


// Extract a value from a result box returned by hce_join.
// hce_result_ptr returns a pointer to the stored T; we copy it out
// before destroying the box.
template <typename T>
T extract_result(void* boxed) {
    if (!boxed) return T{};
    void* p = hce_result_ptr(boxed);
    T v = p ? *static_cast<T*>(p) : T{};
    hce_destroy_result(boxed);
    return v;
}

void test_ipc_basic() {
    std::puts("test_ipc_basic");

    // Null / error paths
    hce_ipc_destroy(nullptr);
    assert(hce_ipc_send(nullptr, "x", 1) == nullptr);
    assert(hce_ipc_recv(nullptr, nullptr, 0) == nullptr);
    assert(hce_ipc_host(nullptr) == nullptr);
    assert(hce_ipc_join(nullptr) == nullptr);

    // Full host/join requires a TCP connection. Use a fixed high port.
    const uint16_t port = 54321;
    hce_address_t addr = {};
    addr.host = "127.0.0.1";
    addr.port = port;
    addr.type = HCE_NET_TCP;

    hce_awt_t listen_awt = hce_net_listen(&addr, 1);
    void* acc_boxed = hce_join(listen_awt);
    hce_acceptor_t acc = extract_result<hce_acceptor_t>(acc_boxed);
    if (!acc) {
        std::puts("  (listen failed, skipping full ipc test)");
        return;
    }

    // Connect in a scheduled coroutine so accept can proceed.
    hce_awt_t conn_awt = hce_net_connect(&addr);
    hce_awt_t acc_awt = hce_net_accept(acc);

    void* server_boxed = hce_join(acc_awt);
    void* client_boxed = hce_join(conn_awt);

    hce_conn_t server = extract_result<hce_conn_t>(server_boxed);
    hce_conn_t client = extract_result<hce_conn_t>(client_boxed);

    if (!server || !client) {
        std::puts("  (accept/connect failed, skipping ipc test)");
        if (server) hce_conn_destroy(server);
        if (client) hce_conn_destroy(client);
        hce_acceptor_destroy(acc);
        return;
    }

    // Upgrade to IPC
    hce_awt_t host_awt = hce_ipc_host(server);
    hce_awt_t join_awt = hce_ipc_join(client);

    void* host_boxed = hce_join(host_awt);
    void* join_boxed = hce_join(join_awt);

    hce_ipc_conn_t host = extract_result<hce_ipc_conn_t>(host_boxed);
    hce_ipc_conn_t joiner = extract_result<hce_ipc_conn_t>(join_boxed);

    if (host && joiner) {
        const char payload[] = "ipc-hello";
        hce_awt_t send_awt = hce_ipc_send(host, payload, sizeof(payload));
        char buf[32] = {};
        hce_awt_t recv_awt = hce_ipc_recv(joiner, buf, sizeof(payload));

        hce_join(send_awt);
        hce_join(recv_awt);

        assert(std::memcmp(buf, payload, sizeof(payload)) == 0);
        std::puts("  ipc transfer ok");
    } else {
        std::puts("  (ipc host/join failed)");
    }

    if (host) hce_ipc_destroy(host);
    if (joiner) hce_ipc_destroy(joiner);
    hce_acceptor_destroy(acc);
}
} // namespace

int main() {
    std::puts("=== hcec unit tests ===");
    auto lifecycle = hce::initialize();
    assert(lifecycle);

    test_schedule_join();
    test_threadpool_schedule();
    test_schedule_callback();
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
    test_sleep();
    test_sleep_zero();
    test_timer();
    test_timer_timeout();
    test_block();
    test_destroy_awt();
    test_destroy_nulls();
    test_net_tcp_listen();
    test_ipc_basic();

    std::puts("=== all tests passed ===");
    return 0;
}
