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
#ifdef __EMSCRIPTEN__
#include <hce/network/wasm_backend.hpp>
#else
#include <hce/network/epoll_backend.hpp>
#endif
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

} // namespace

int main() {
    std::puts("=== hcec_ut-network ===");
    auto lifecycle = hce::initialize();
    hce::service<hce::network>::get().install_backend(
        std::unique_ptr<hce::interface::network::backend>(
#ifdef __EMSCRIPTEN__
            new hce::impl::network::wasm_backend));
#else
            new hce::impl::network::epoll_backend));
#endif
    CHECK(lifecycle);

    test_net_tcp_listen_and_errors();
    test_net_tcp_transfer();

    std::puts("=== all network tests passed ===");
    return 0;
}
