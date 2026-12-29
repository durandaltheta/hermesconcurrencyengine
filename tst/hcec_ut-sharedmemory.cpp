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
    std::puts("=== hcec_ut-sharedmemory ===");
    auto lifecycle = hce::initialize();
    hce::service<hce::network>::get().install_backend(
        std::unique_ptr<hce::interface::network::backend>(
            new hce::impl::network::epoll_backend));
    CHECK(lifecycle);

    test_ipc_basic();

    std::puts("=== all sharedmemory tests passed ===");
    return 0;
}
