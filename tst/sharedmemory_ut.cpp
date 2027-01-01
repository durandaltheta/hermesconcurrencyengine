// SPDX-License-Identifier: MIT
// Author: Blayne Dennis

#include <cstring>
#include <span>
#include <string>
#include <vector>

#include <netinet/in.h>
#include <sys/socket.h>

#include <gtest/gtest.h>

#include "hce/core.hpp"
#include "hce/sharedmemory.hpp"
#include "hce/network.hpp"
#include "test_helpers.hpp"

namespace test::sharedmemory {

/// Retrieve the locally-bound port of an acceptor (mirrors network_ut helper).
uint16_t get_local_port(hce::network::acceptor& acc) {
    sockaddr_in sa{};
    socklen_t len = sizeof(sa);
 
    if(::getsockname(acc.get_socket().fd(),
                      reinterpret_cast<sockaddr*>(&sa),
                      &len) < 0) {
        return 0;
    }

    return ntohs(sa.sin_port);
}

/// Host side: accept one TCP connection, then call sharedmemory::host.
hce::co<void> host_side(
    hce::network::acceptor acc,
    hce::sharedmemory::config cfg,
    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>>& out,
    test::queue<std::string>& status)
{
    auto tcp_exp = co_await acc.accept();

    if(!tcp_exp) {
        status.push("accept failed: " + tcp_exp.error().message());
        out.push(hce::unexpected(tcp_exp.error()));
        co_return;
    }

    auto conn_exp = co_await hce::schedule(hce::sharedmemory::host(
        std::move(tcp_exp.value()), cfg));

    if(!conn_exp) {
        status.push("host failed: " + conn_exp.error().message());
    }

    out.push(std::move(conn_exp));
    co_return;
}

/// Join side: connect TCP, then call sharedmemory::join.
hce::co<void> join_side(
    hce::network::address addr,
    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>>& out,
    test::queue<std::string>& status)
{
    auto& net = hce::service<hce::network>::get();
    auto tcp_exp = co_await net.connect(addr);

    if(!tcp_exp) {
        status.push("connect failed: " + tcp_exp.error().message());
        out.push(hce::unexpected(tcp_exp.error()));
        co_return;
    }

    auto conn_exp = co_await hce::schedule(hce::sharedmemory::join(
        std::move(tcp_exp.value())));

    if(!conn_exp) {
        status.push("join failed: " + conn_exp.error().message());
    }

    out.push(std::move(conn_exp));
    co_return;
}

/// One-way transfer: host sends, joiner receives.
hce::co<void> one_way(
    hce::sharedmemory::connection host_conn,
    hce::sharedmemory::connection join_conn,
    std::vector<std::byte> payload,
    test::queue<std::string>& status)
{
    auto send_ec = co_await host_conn.send_all(std::span(payload));

    if(send_ec) {
        status.push("send_all failed: " + send_ec.message());
        co_return;
    }

    std::vector<std::byte> buf(payload.size());
    auto recv_exp = co_await join_conn.recv_all(std::span(buf));

    if(!recv_exp) {
        status.push("recv_all failed: " + recv_exp.error().message());
        co_return;
    }

    if(recv_exp.value() != payload.size()) {
        status.push("size mismatch");
        co_return;
    }

    if(payload.size() &&
        std::memcmp(buf.data(), payload.data(), payload.size()) != 0) {
        status.push("data mismatch");
        co_return;
    }

    status.push("ok");
    co_return;
}

/// Bidirectional transfer.
hce::co<void> duplex(
    hce::sharedmemory::connection host_conn,
    hce::sharedmemory::connection join_conn,
    std::vector<std::byte> host_payload,
    std::vector<std::byte> join_payload,
    test::queue<std::string>& status)
{
    if(auto ec = co_await host_conn.send_all(std::span(host_payload))) {
        status.push("host send failed: " + ec.message());
        co_return;
    }

    std::vector<std::byte> recv_from_host(host_payload.size());
    auto r1 = co_await join_conn.recv_all(std::span(recv_from_host));

    if(!r1 || r1.value() != host_payload.size() ||
        (host_payload.size() &&
         std::memcmp(recv_from_host.data(), host_payload.data(), host_payload.size()) != 0)) {
        status.push("host->join data error");
        co_return;
    }

    if(auto ec = co_await join_conn.send_all(std::span(join_payload))) {
        status.push("join send failed: " + ec.message());
        co_return;
    }

    std::vector<std::byte> recv_from_join(join_payload.size());
    auto r2 = co_await host_conn.recv_all(std::span(recv_from_join));

    if(!r2 || r2.value() != join_payload.size() ||
        (join_payload.size() &&
         std::memcmp(recv_from_join.data(), join_payload.data(), join_payload.size()) != 0)) {
        status.push("join->host data error");
        co_return;
    }

    status.push("ok");
    co_return;
}

} // namespace test::sharedmemory

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

TEST(sharedmemory, info_name) {
    EXPECT_EQ(hce::sharedmemory::connection::info_name(),
              "hce::sharedmemory::connection");
}

TEST(sharedmemory, default_config) {
    hce::sharedmemory::config cfg;
    EXPECT_EQ(cfg.ring_bytes, 1u << 20);
}

TEST(sharedmemory, connection_default_name_and_valid) {
    // Default-constructed connection has no state.
    hce::sharedmemory::connection c;
    EXPECT_EQ(c.name(), "hce::sharedmemory::connection");
    EXPECT_FALSE(c.valid());
}

TEST(sharedmemory, negotiate_and_basic_transfer) {
    auto& net = hce::service<hce::network>::get();
    auto acc_exp = net.listen({"127.0.0.1", 0, hce::network::address::type_e::tcp});
    ASSERT_TRUE(acc_exp) << acc_exp.error().message();

    auto acc = std::move(acc_exp.value());
    uint16_t port = test::sharedmemory::get_local_port(acc);
    ASSERT_GT(port, 0);

    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> host_q;
    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> join_q;
    test::queue<std::string> host_status;
    test::queue<std::string> join_status;

    // Schedule both sides from the test body (same pattern as network_ut).
    auto host_awt = hce::schedule(
        test::sharedmemory::host_side(
            std::move(acc), {}, host_q, host_status));
    auto join_awt = hce::schedule(
        test::sharedmemory::join_side(
            {"127.0.0.1", port, hce::network::address::type_e::tcp},
            join_q, join_status));

    auto host_exp = host_q.pop();
    auto join_exp = join_q.pop();

    ASSERT_TRUE(host_exp) << "host: " << host_exp.error().message();
    ASSERT_TRUE(join_exp) << "join: " << join_exp.error().message();

    auto host_conn = std::move(host_exp.value());
    auto join_conn = std::move(join_exp.value());
    EXPECT_TRUE(host_conn.valid());
    EXPECT_TRUE(join_conn.valid());

    const std::string payload_str = "hello sharedmemory";
    std::vector<std::byte> payload(payload_str.size());
    std::memcpy(payload.data(), payload_str.data(), payload_str.size());

    test::queue<std::string> xfer_status;
    auto xfer_awt = hce::schedule(
        test::sharedmemory::one_way(
            std::move(host_conn), std::move(join_conn),
            std::move(payload), xfer_status));

    EXPECT_EQ(xfer_status.pop(), "ok");

    (void)host_awt;
    (void)join_awt;
    (void)xfer_awt;
}

TEST(sharedmemory, empty_payload) {
    auto& net = hce::service<hce::network>::get();
    auto acc_exp = net.listen({"127.0.0.1", 0, hce::network::address::type_e::tcp});
    ASSERT_TRUE(acc_exp);

    auto acc = std::move(acc_exp.value());
    uint16_t port = test::sharedmemory::get_local_port(acc);
    ASSERT_GT(port, 0);

    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> host_q;
    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> join_q;
    test::queue<std::string> dummy;

    auto host_awt = hce::schedule(
        test::sharedmemory::host_side(std::move(acc), {}, host_q, dummy));
    auto join_awt = hce::schedule(
        test::sharedmemory::join_side(
            {"127.0.0.1", port, hce::network::address::type_e::tcp},
            join_q, dummy));

    auto host_conn = std::move(host_q.pop().value());
    auto join_conn = std::move(join_q.pop().value());

    test::queue<std::string> xfer_status;
    auto xfer_awt = hce::schedule(
        test::sharedmemory::one_way(
            std::move(host_conn), std::move(join_conn),
            {}, xfer_status));

    EXPECT_EQ(xfer_status.pop(), "ok");

    (void)host_awt;
    (void)join_awt;
    (void)xfer_awt;
}

TEST(sharedmemory, modest_payload) {
    constexpr size_t N = 4096;
    std::vector<std::byte> payload(N);
    for (size_t i = 0; i < N; ++i) {
        payload[i] = static_cast<std::byte>(i & 0xFF);
    }

    auto& net = hce::service<hce::network>::get();
    auto acc_exp = net.listen({"127.0.0.1", 0, hce::network::address::type_e::tcp});
    ASSERT_TRUE(acc_exp);

    auto acc = std::move(acc_exp.value());
    uint16_t port = test::sharedmemory::get_local_port(acc);
    ASSERT_GT(port, 0);

    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> host_q;
    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> join_q;
    test::queue<std::string> dummy;

    auto host_awt = hce::schedule(
        test::sharedmemory::host_side(std::move(acc), {}, host_q, dummy));
    auto join_awt = hce::schedule(
        test::sharedmemory::join_side(
            {"127.0.0.1", port, hce::network::address::type_e::tcp},
            join_q, dummy));

    auto host_conn = std::move(host_q.pop().value());
    auto join_conn = std::move(join_q.pop().value());

    test::queue<std::string> xfer_status;
    auto xfer_awt = hce::schedule(
        test::sharedmemory::one_way(
            std::move(host_conn), std::move(join_conn),
            std::move(payload), xfer_status));

    EXPECT_EQ(xfer_status.pop(), "ok");

    (void)host_awt;
    (void)join_awt;
    (void)xfer_awt;
}

TEST(sharedmemory, custom_ring_size) {
    hce::sharedmemory::config cfg;
    cfg.ring_bytes = 4096;

    auto& net = hce::service<hce::network>::get();
    auto acc_exp = net.listen({"127.0.0.1", 0, hce::network::address::type_e::tcp});
    ASSERT_TRUE(acc_exp);

    auto acc = std::move(acc_exp.value());
    uint16_t port = test::sharedmemory::get_local_port(acc);
    ASSERT_GT(port, 0);

    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> host_q;
    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> join_q;
    test::queue<std::string> dummy;

    auto host_awt = hce::schedule(
        test::sharedmemory::host_side(std::move(acc), cfg, host_q, dummy));
    auto join_awt = hce::schedule(
        test::sharedmemory::join_side(
            {"127.0.0.1", port, hce::network::address::type_e::tcp},
            join_q, dummy));

    auto host_exp = host_q.pop();
    auto join_exp = join_q.pop();
    ASSERT_TRUE(host_exp) << host_exp.error().message();
    ASSERT_TRUE(join_exp) << join_exp.error().message();

    (void)host_awt;
    (void)join_awt;
}

TEST(sharedmemory, move_semantics) {
    auto& net = hce::service<hce::network>::get();
    auto acc_exp = net.listen({"127.0.0.1", 0, hce::network::address::type_e::tcp});
    ASSERT_TRUE(acc_exp);

    auto acc = std::move(acc_exp.value());
    uint16_t port = test::sharedmemory::get_local_port(acc);
    ASSERT_GT(port, 0);

    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> host_q;
    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> join_q;
    test::queue<std::string> dummy;

    auto host_awt = hce::schedule(
        test::sharedmemory::host_side(std::move(acc), {}, host_q, dummy));
    auto join_awt = hce::schedule(
        test::sharedmemory::join_side(
            {"127.0.0.1", port, hce::network::address::type_e::tcp},
            join_q, dummy));

    auto host_conn = std::move(host_q.pop().value());
    EXPECT_TRUE(host_conn.valid());

    hce::sharedmemory::connection moved(std::move(host_conn));
    EXPECT_TRUE(moved.valid());
    EXPECT_FALSE(host_conn.valid());

    hce::sharedmemory::connection assigned;
    assigned = std::move(moved);
    EXPECT_TRUE(assigned.valid());
    EXPECT_FALSE(moved.valid());

    assigned.close();
    EXPECT_FALSE(assigned.valid());

    (void)host_awt;
    (void)join_awt;
}

TEST(sharedmemory, close_and_shutdown) {
    auto& net = hce::service<hce::network>::get();
    auto acc_exp = net.listen({"127.0.0.1", 0, hce::network::address::type_e::tcp});
    ASSERT_TRUE(acc_exp);

    auto acc = std::move(acc_exp.value());
    uint16_t port = test::sharedmemory::get_local_port(acc);
    ASSERT_GT(port, 0);

    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> host_q;
    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> join_q;
    test::queue<std::string> dummy;

    auto host_awt = hce::schedule(
        test::sharedmemory::host_side(std::move(acc), {}, host_q, dummy));
    auto join_awt = hce::schedule(
        test::sharedmemory::join_side(
            {"127.0.0.1", port, hce::network::address::type_e::tcp},
            join_q, dummy));

    auto host_conn = std::move(host_q.pop().value());
    auto join_conn = std::move(join_q.pop().value());

    EXPECT_TRUE(host_conn.valid());
    EXPECT_TRUE(join_conn.valid());

    host_conn.shutdown_write();
    join_conn.shutdown_read();

    host_conn.close();
    join_conn.close();

    EXPECT_FALSE(host_conn.valid());
    EXPECT_FALSE(join_conn.valid());

    (void)host_awt;
    (void)join_awt;
}

TEST(sharedmemory, bidirectional_transfer) {
    auto& net = hce::service<hce::network>::get();
    auto acc_exp = net.listen({"127.0.0.1", 0, hce::network::address::type_e::tcp});
    ASSERT_TRUE(acc_exp);

    auto acc = std::move(acc_exp.value());
    uint16_t port = test::sharedmemory::get_local_port(acc);
    ASSERT_GT(port, 0);

    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> host_q;
    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> join_q;
    test::queue<std::string> dummy;

    auto host_awt = hce::schedule(
        test::sharedmemory::host_side(std::move(acc), {}, host_q, dummy));
    auto join_awt = hce::schedule(
        test::sharedmemory::join_side(
            {"127.0.0.1", port, hce::network::address::type_e::tcp},
            join_q, dummy));

    auto host_conn = std::move(host_q.pop().value());
    auto join_conn = std::move(join_q.pop().value());

    const std::string h = "from-host";
    const std::string j = "from-join";
    std::vector<std::byte> hp(h.size()), jp(j.size());
    std::memcpy(hp.data(), h.data(), h.size());
    std::memcpy(jp.data(), j.data(), j.size());

    test::queue<std::string> xfer_status;
    auto xfer_awt = hce::schedule(
        test::sharedmemory::duplex(
            std::move(host_conn), std::move(join_conn),
            std::move(hp), std::move(jp), xfer_status));

    EXPECT_EQ(xfer_status.pop(), "ok");

    (void)host_awt;
    (void)join_awt;
    (void)xfer_awt;
}

// ---------------------------------------------------------------------------
// Protocol + pump tests over sharedmemory connections
// ---------------------------------------------------------------------------

namespace {

std::vector<std::byte> to_bytes(std::string_view s) {
    std::vector<std::byte> out(s.size());
    std::memcpy(out.data(), s.data(), s.size());
    return out;
}

} // namespace

/// Protocol-level one-way: host sends a framed message, joiner receives it.
hce::co<void> proto_one_way(
    hce::sharedmemory::connection host_conn,
    hce::sharedmemory::connection join_conn,
    std::vector<std::byte> payload,
    test::queue<std::string>& status)
{
    hce::transmit::protocol::length_prefixed::byte proto;

    if(auto ec = co_await hce::schedule(proto.send(host_conn, payload))) {
        status.push("proto send failed: " + ec.message());
        co_return;
    }

    auto msg_exp = co_await hce::schedule(proto.recv(join_conn));

    if(!msg_exp) {
        status.push("proto recv failed: " + msg_exp.error().message());
        co_return;
    }

    if(msg_exp.value() != payload) {
        status.push("proto data mismatch");
        co_return;
    }

    status.push("ok");
    co_return;
}

/// Pump-based echo: joiner side pumps into channels, echoes the message back.
hce::co<void> pump_echo_server(
    hce::sharedmemory::connection conn,
    test::queue<std::string>& status)
{
    hce::transmit::protocol::length_prefixed::byte proto;
    auto inbound  = hce::chan<std::vector<std::byte>>::make();
    auto outbound = hce::chan<std::vector<std::byte>>::make();

    auto state = hce::transmit::pump::launch(proto, conn, inbound, outbound);

    std::vector<std::byte> msg;

    if(!co_await inbound.recv(msg)) {
        status.push("inbound closed early");
        co_await state.awt;
        co_return;
    }

    if(!co_await outbound.send(std::move(msg))) {
        status.push("outbound send failed");
        co_await state.awt;
        co_return;
    }

    // Close outbound to signal end; pump will shut down.
    outbound.close();
    co_await state.awt;
    status.push("ok");
    co_return;
}

/// Pump client: send one message via outbound, receive echo on inbound.
hce::co<void> pump_echo_client(
    hce::sharedmemory::connection conn,
    std::vector<std::byte> payload,
    test::queue<std::string>& status)
{
    hce::transmit::protocol::length_prefixed::byte proto;
    auto inbound  = hce::chan<std::vector<std::byte>>::make();
    auto outbound = hce::chan<std::vector<std::byte>>::make();

    auto state = hce::transmit::pump::launch(proto, conn, inbound, outbound);

    if(!co_await outbound.send(payload)) {
        status.push("client outbound send failed");
        co_await state.awt;
        co_return;
    }

    outbound.close(); // done sending

    std::vector<std::byte> reply;

    if(!co_await inbound.recv(reply)) {
        status.push("client inbound closed early");
        co_await state.awt;
        co_return;
    }

    if(reply != payload) {
        status.push("echo mismatch");
        co_await state.awt;
        co_return;
    }

    co_await state.awt;
    status.push("ok");
    co_return;
}

TEST(sharedmemory, length_prefixed_protocol_transfer) {
    auto& net = hce::service<hce::network>::get();
    auto acc_exp = net.listen({"127.0.0.1", 0, hce::network::address::type_e::tcp});
    ASSERT_TRUE(acc_exp) << acc_exp.error().message();

    auto acc = std::move(acc_exp.value());
    uint16_t port = test::sharedmemory::get_local_port(acc);
    ASSERT_GT(port, 0);

    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> host_q;
    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> join_q;
    test::queue<std::string> dummy;

    auto host_awt = hce::schedule(
        test::sharedmemory::host_side(std::move(acc), {}, host_q, dummy));
    auto join_awt = hce::schedule(
        test::sharedmemory::join_side(
            {"127.0.0.1", port, hce::network::address::type_e::tcp},
            join_q, dummy));

    auto host_conn = std::move(host_q.pop().value());
    auto join_conn = std::move(join_q.pop().value());
    ASSERT_TRUE(host_conn.valid());
    ASSERT_TRUE(join_conn.valid());

    const auto payload = to_bytes("framed sharedmemory message");

    test::queue<std::string> xfer_status;
    auto xfer_awt = hce::schedule(
        proto_one_way(
            std::move(host_conn), std::move(join_conn),
            payload, xfer_status));

    EXPECT_EQ(xfer_status.pop(), "ok");

    (void)host_awt;
    (void)join_awt;
    (void)xfer_awt;
}

TEST(sharedmemory, transmit_pump_echo) {
    auto& net = hce::service<hce::network>::get();
    auto acc_exp = net.listen({"127.0.0.1", 0, hce::network::address::type_e::tcp});
    ASSERT_TRUE(acc_exp) << acc_exp.error().message();

    auto acc = std::move(acc_exp.value());
    uint16_t port = test::sharedmemory::get_local_port(acc);
    ASSERT_GT(port, 0);

    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> host_q;
    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> join_q;
    test::queue<std::string> dummy;

    auto host_awt = hce::schedule(
        test::sharedmemory::host_side(std::move(acc), {}, host_q, dummy));
    auto join_awt = hce::schedule(
        test::sharedmemory::join_side(
            {"127.0.0.1", port, hce::network::address::type_e::tcp},
            join_q, dummy));

    auto host_conn = std::move(host_q.pop().value());
    auto join_conn = std::move(join_q.pop().value());
    ASSERT_TRUE(host_conn.valid());
    ASSERT_TRUE(join_conn.valid());

    const auto payload = to_bytes("pump echo over shared memory");

    test::queue<std::string> server_status;
    test::queue<std::string> client_status;

    // Joiner acts as the echo server (pumps both directions).
    auto server_awt = hce::schedule(
        pump_echo_server(std::move(join_conn), server_status));

    // Host is the client.
    auto client_awt = hce::schedule(
        pump_echo_client(std::move(host_conn), payload, client_status));

    EXPECT_EQ(server_status.pop(), "ok");
    EXPECT_EQ(client_status.pop(), "ok");

    (void)host_awt;
    (void)join_awt;
    (void)server_awt;
    (void)client_awt;
}

// ---------------------------------------------------------------------------
// Additional sharedmemory unit tests
// Append to the bottom of sharedmemory_ut.cpp
// ---------------------------------------------------------------------------

namespace test::sharedmemory {

/// Helper that runs a one-way transfer and reports status.
/// (re-declared here only if the original is not visible; it already exists
/// in the original file, so this is a no-op if you keep everything in one
/// translation unit.)
hce::co<void> one_way_checked(
    hce::sharedmemory::connection sender,
    hce::sharedmemory::connection receiver,
    std::vector<std::byte> payload,
    test::queue<std::string>& status)
{
    if(auto ec = co_await sender.send_all(std::span(payload))) {
        status.push("send_all failed: " + ec.message());
        co_return;
    }

    std::vector<std::byte> buf(payload.size());
    auto recv_exp = co_await receiver.recv_all(std::span(buf));

    if(!recv_exp) {
        status.push("recv_all failed: " + recv_exp.error().message());
        co_return;
    }

    if(recv_exp.value() != payload.size()) {
        status.push("size mismatch");
        co_return;
    }

    if(payload.size() &&
       std::memcmp(buf.data(), payload.data(), payload.size()) != 0) {
        status.push("data mismatch");
        co_return;
    }

    status.push("ok");
    co_return;
}

/// Send several messages that force the ring to wrap, then verify them.
hce::co<void> wrap_around_transfer(
    hce::sharedmemory::connection host_conn,
    hce::sharedmemory::connection join_conn,
    std::vector<std::vector<std::byte>> messages,
    test::queue<std::string>& status)
{
    for(const auto& msg : messages) {
        if(auto ec = co_await host_conn.send_all(std::span(msg))) {
            status.push("send failed: " + ec.message());
            co_return;
        }
    }

    for(const auto& expected : messages) {
        std::vector<std::byte> buf(expected.size());
        auto recv_exp = co_await join_conn.recv_all(std::span(buf));

        if(!recv_exp) {
            status.push("recv failed: " + recv_exp.error().message());
            co_return;
        }

        if(recv_exp.value() != expected.size() ||
           (expected.size() &&
            std::memcmp(buf.data(), expected.data(), expected.size()) != 0)) {
            status.push("data mismatch on wrap");
            co_return;
        }
    }

    status.push("ok");
    co_return;
}

/// After the peer has shut down its write side, a recv should fail.
hce::co<void> expect_recv_after_shutdown(
    hce::sharedmemory::connection receiver,
    test::queue<std::string>& status)
{
    std::vector<std::byte> buf(64);
    auto recv_exp = co_await receiver.recv_all(std::span(buf));

    if(recv_exp) {
        status.push("recv unexpectedly succeeded after shutdown");
        co_return;
    }

    status.push("ok");
    co_return;
}

/// Start a blocking recv, then the peer closes. The recv must finish.
hce::co<void> pending_recv_then_close(
    hce::sharedmemory::connection receiver,
    hce::sharedmemory::connection peer,
    test::queue<std::string>& status)
{
    // Kick off the recv (it will block because nothing has been sent).
    std::vector<std::byte> buf(1024);
    auto recv_awt = receiver.recv_all(std::span(buf));

    // Give the recv a moment to suspend, then close the peer.
    // In a real test harness you may prefer a short sleep or a signal;
    // here we rely on the scheduler being cooperative.
    peer.close();

    auto recv_exp = co_await recv_awt;

    if(recv_exp) {
        status.push("recv unexpectedly succeeded after peer close");
        co_return;
    }

    status.push("ok");
    co_return;
}

} // namespace test::sharedmemory

// ---------------------------------------------------------------------------
// Corrected additional tests
// ---------------------------------------------------------------------------

TEST(sharedmemory, small_ring_size_normalized) {
    // Values below k_ring_min are clamped upward, not rejected.
    hce::sharedmemory::config cfg;
    cfg.ring_bytes = 1024;

    auto& net = hce::service<hce::network>::get();
    auto acc_exp = net.listen({"127.0.0.1", 0, hce::network::address::type_e::tcp});
    ASSERT_TRUE(acc_exp);

    auto acc = std::move(acc_exp.value());
    uint16_t port = test::sharedmemory::get_local_port(acc);
    ASSERT_GT(port, 0);

    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> host_q;
    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> join_q;
    test::queue<std::string> dummy;

    auto host_awt = hce::schedule(
        test::sharedmemory::host_side(std::move(acc), cfg, host_q, dummy));
    auto join_awt = hce::schedule(
        test::sharedmemory::join_side(
            {"127.0.0.1", port, hce::network::address::type_e::tcp},
            join_q, dummy));

    auto host_exp = host_q.pop();
    auto join_exp = join_q.pop();

    ASSERT_TRUE(host_exp) << host_exp.error().message();
    ASSERT_TRUE(join_exp) << join_exp.error().message();

    auto host_conn = std::move(host_exp.value());
    auto join_conn = std::move(join_exp.value());
    EXPECT_TRUE(host_conn.valid());
    EXPECT_TRUE(join_conn.valid());

    // Confirm the (normalized) ring is usable.
    const auto payload = to_bytes("normalized");
    test::queue<std::string> status;
    auto xfer = hce::schedule(
        test::sharedmemory::one_way(
            std::move(host_conn), std::move(join_conn),
            payload, status));

    EXPECT_EQ(status.pop(), "ok");

    (void)host_awt;
    (void)join_awt;
    (void)xfer;
}

TEST(sharedmemory, zero_ring_size_uses_default) {
    // normalize_ring treats 0 as "use the default" (1 << 20).
    hce::sharedmemory::config cfg;
    cfg.ring_bytes = 0;

    auto& net = hce::service<hce::network>::get();
    auto acc_exp = net.listen({"127.0.0.1", 0, hce::network::address::type_e::tcp});
    ASSERT_TRUE(acc_exp);

    auto acc = std::move(acc_exp.value());
    uint16_t port = test::sharedmemory::get_local_port(acc);
    ASSERT_GT(port, 0);

    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> host_q;
    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> join_q;
    test::queue<std::string> dummy;

    auto host_awt = hce::schedule(
        test::sharedmemory::host_side(std::move(acc), cfg, host_q, dummy));
    auto join_awt = hce::schedule(
        test::sharedmemory::join_side(
            {"127.0.0.1", port, hce::network::address::type_e::tcp},
            join_q, dummy));

    auto host_exp = host_q.pop();
    auto join_exp = join_q.pop();

    ASSERT_TRUE(host_exp) << host_exp.error().message();
    ASSERT_TRUE(join_exp) << join_exp.error().message();

    (void)host_awt;
    (void)join_awt;
}

TEST(sharedmemory, non_power_of_two_rounded_up) {
    // 5000 is not a power of two; normalize_ring rounds it up.
    hce::sharedmemory::config cfg;
    cfg.ring_bytes = 5000;

    auto& net = hce::service<hce::network>::get();
    auto acc_exp = net.listen({"127.0.0.1", 0, hce::network::address::type_e::tcp});
    ASSERT_TRUE(acc_exp);

    auto acc = std::move(acc_exp.value());
    uint16_t port = test::sharedmemory::get_local_port(acc);
    ASSERT_GT(port, 0);

    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> host_q;
    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> join_q;
    test::queue<std::string> dummy;

    auto host_awt = hce::schedule(
        test::sharedmemory::host_side(std::move(acc), cfg, host_q, dummy));
    auto join_awt = hce::schedule(
        test::sharedmemory::join_side(
            {"127.0.0.1", port, hce::network::address::type_e::tcp},
            join_q, dummy));

    auto host_exp = host_q.pop();
    auto join_exp = join_q.pop();

    ASSERT_TRUE(host_exp) << host_exp.error().message();
    ASSERT_TRUE(join_exp) << join_exp.error().message();

    (void)host_awt;
    (void)join_awt;
}

TEST(sharedmemory, ring_size_too_large) {
    hce::sharedmemory::config cfg;
    cfg.ring_bytes = (size_t{1} << 30) + 1;

    auto& net = hce::service<hce::network>::get();
    auto acc_exp = net.listen({"127.0.0.1", 0, hce::network::address::type_e::tcp});
    ASSERT_TRUE(acc_exp);

    auto acc = std::move(acc_exp.value());
    uint16_t port = test::sharedmemory::get_local_port(acc);
    ASSERT_GT(port, 0);

    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> host_q;
    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> join_q;
    test::queue<std::string> dummy;

    auto host_awt = hce::schedule(
        test::sharedmemory::host_side(std::move(acc), cfg, host_q, dummy));
    auto join_awt = hce::schedule(
        test::sharedmemory::join_side(
            {"127.0.0.1", port, hce::network::address::type_e::tcp},
            join_q, dummy));

    auto host_exp = host_q.pop();
    auto join_exp = join_q.pop();

    EXPECT_FALSE(host_exp);
    EXPECT_FALSE(join_exp);

    (void)host_awt;
    (void)join_awt;
}

// ---------------------------------------------------------------------------
// Helpers for segmented / partial send tests
// ---------------------------------------------------------------------------

namespace test {
namespace sharedmemory {

/// Drive a send that must cross the ring boundary.
/// Uses send_all so the implementation is forced to loop (or, once
/// send is single-shot, the caller would loop). Peer is already
/// scheduled and draining.
hce::co<void> segmented_send(
    hce::sharedmemory::connection& host_conn,
    std::vector<std::byte> payload,
    test::queue<std::string>& status)
{
    if(auto ec = co_await host_conn.send_all(std::span(payload))) {
        status.push("send_all failed: " + ec.message());
        co_return;
    }
    status.push("ok");
    co_return;
}

hce::co<void> segmented_recv(
    hce::sharedmemory::connection& join_conn,
    size_t expect,
    test::queue<std::vector<std::byte>>& out,
    test::queue<std::string>& status)
{
    std::vector<std::byte> buf(expect);
    auto n = co_await join_conn.recv_all(std::span(buf));

    if(!n) {
        status.push("recv_all failed: " + n.error().message());
        out.push(std::vector<std::byte>{});
        co_return;
    }

    if(n.value() != expect) {
        status.push("short recv: " + std::to_string(n.value()));
        out.push(std::vector<std::byte>{});
        co_return;
    }

    status.push("ok");
    out.push(std::move(buf));
    co_return;
}

} // sharedmemory
} // test

/// Payload larger than the ring. The send side must make multiple
/// write_some calls (segmented). Concurrent receiver drains the ring
/// so the send can complete.
TEST(sharedmemory, segmented_send_larger_than_ring) {
    hce::sharedmemory::config cfg;
    cfg.ring_bytes = 4096;                  // minimum power-of-two

    auto& net = hce::service<hce::network>::get();
    auto acc_exp = net.listen(
        {"127.0.0.1", 0, hce::network::address::type_e::tcp});
    ASSERT_TRUE(acc_exp);

    auto acc = std::move(acc_exp.value());
    uint16_t port = test::sharedmemory::get_local_port(acc);
    ASSERT_GT(port, 0);

    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> host_q;
    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> join_q;
    test::queue<std::string> dummy;

    auto host_awt = hce::schedule(
        test::sharedmemory::host_side(std::move(acc), cfg, host_q, dummy));
    auto join_awt = hce::schedule(
        test::sharedmemory::join_side(
            {"127.0.0.1", port, hce::network::address::type_e::tcp},
            join_q, dummy));

    auto host_conn = std::move(host_q.pop().value());
    auto join_conn = std::move(join_q.pop().value());
    ASSERT_TRUE(host_conn.valid());
    ASSERT_TRUE(join_conn.valid());

    // 3x ring so at least two wrap / wait cycles are required.
    const size_t total = cfg.ring_bytes * 3;
    std::vector<std::byte> payload(total);
    for(size_t i = 0; i < total; ++i) {
        payload[i] = static_cast<std::byte>(i & 0xff);
    }

    test::queue<std::string> send_status;
    test::queue<std::string> recv_status;
    test::queue<std::vector<std::byte>> recv_data;

    // Start the receiver first so it is ready to drain.
    auto recv_awt = hce::schedule(
        test::sharedmemory::segmented_recv(
            join_conn, total, recv_data, recv_status));

    auto send_awt = hce::schedule(
        test::sharedmemory::segmented_send(
            host_conn, payload, send_status));

    EXPECT_EQ(send_status.pop(), "ok");
    EXPECT_EQ(recv_status.pop(), "ok");

    auto got = recv_data.pop();
    ASSERT_EQ(got.size(), total);
    EXPECT_EQ(std::memcmp(got.data(), payload.data(), total), 0);

    (void)host_awt;
    (void)join_awt;
    (void)send_awt;
    (void)recv_awt;
}

/// Fill the ring completely, then issue another send that can only
/// make progress after the peer has read some bytes. Verifies the
/// wait/wake path used by a partial (or looping) send.
TEST(sharedmemory, send_waits_until_space_available) {
    hce::sharedmemory::config cfg;
    cfg.ring_bytes = 4096;

    auto& net = hce::service<hce::network>::get();
    auto acc_exp = net.listen(
        {"127.0.0.1", 0, hce::network::address::type_e::tcp});
    ASSERT_TRUE(acc_exp);

    auto acc = std::move(acc_exp.value());
    uint16_t port = test::sharedmemory::get_local_port(acc);
    ASSERT_GT(port, 0);

    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> host_q;
    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> join_q;
    test::queue<std::string> dummy;

    auto host_awt = hce::schedule(
        test::sharedmemory::host_side(std::move(acc), cfg, host_q, dummy));
    auto join_awt = hce::schedule(
        test::sharedmemory::join_side(
            {"127.0.0.1", port, hce::network::address::type_e::tcp},
            join_q, dummy));

    auto host_conn = std::move(host_q.pop().value());
    auto join_conn = std::move(join_q.pop().value());

    // Fill the ring exactly.
    std::vector<std::byte> full(cfg.ring_bytes, std::byte{0xab});
    test::queue<std::string> fill_status;

    auto fill_awt = hce::schedule(
        test::sharedmemory::segmented_send(
            host_conn, full, fill_status));   
    EXPECT_EQ(fill_status.pop(), "ok");

    // Now the ring is full. A further send must wait for space.
    std::vector<std::byte> more(cfg.ring_bytes / 2, std::byte{0xcd});
    test::queue<std::string> more_status;
    test::queue<std::vector<std::byte>> drained;

    // Start the blocking send first.
    auto more_awt = hce::schedule(
        test::sharedmemory::segmented_send(
            host_conn, more, more_status));

    // Then drain enough for it to complete.
    auto drain_awt = hce::schedule(
        test::sharedmemory::segmented_recv(
            join_conn,
            cfg.ring_bytes + more.size(),
            drained,
            dummy));

    EXPECT_EQ(more_status.pop(), "ok");

    auto got = drained.pop();
    ASSERT_EQ(got.size(), cfg.ring_bytes + more.size());

    // First ring_bytes are the fill pattern, rest is the second send.
    EXPECT_TRUE(std::all_of(
        got.begin(), got.begin() + cfg.ring_bytes,
        [](std::byte b){ return b == std::byte{0xab}; }));
    EXPECT_TRUE(std::all_of(
        got.begin() + cfg.ring_bytes, got.end(),
        [](std::byte b){ return b == std::byte{0xcd}; }));

    (void)host_awt;
    (void)join_awt;
    (void)fill_awt;
    (void)more_awt;
    (void)drain_awt;
}


// ---------------------------------------------------------------------------
// connection::config (spin) API
// ---------------------------------------------------------------------------

TEST(sharedmemory, connection_config_default) {
    hce::sharedmemory::connection::config cfg;
    EXPECT_EQ(cfg.spin, 16);

    hce::sharedmemory::connection c;
    EXPECT_EQ(c.get_config().spin, 16);
}

TEST(sharedmemory, connection_config_roundtrip) {
    hce::sharedmemory::connection c;

    hce::sharedmemory::connection::config cfg;

    cfg.spin = 0;
    c.configure(cfg);
    EXPECT_EQ(c.get_config().spin, 0);

    cfg.spin = 1;
    c.configure(cfg);
    EXPECT_EQ(c.get_config().spin, 1);

    cfg.spin = 64;
    c.configure(cfg);
    EXPECT_EQ(c.get_config().spin, 64);

    // Reconfigure back to the documented default.
    cfg.spin = 16;
    c.configure(cfg);
    EXPECT_EQ(c.get_config().spin, 16);
}

TEST(sharedmemory, connection_config_survives_move) {
    hce::sharedmemory::connection c;
    hce::sharedmemory::connection::config cfg;
    cfg.spin = 42;
    c.configure(cfg);

    hce::sharedmemory::connection moved = std::move(c);
    EXPECT_EQ(moved.get_config().spin, 42);

    hce::sharedmemory::connection assigned;
    assigned = std::move(moved);
    EXPECT_EQ(assigned.get_config().spin, 42);
}

TEST(sharedmemory, connection_config_after_negotiate) {
    auto& net = hce::service<hce::network>::get();
    auto acc_exp = net.listen(
        {"127.0.0.1", 0, hce::network::address::type_e::tcp});
    ASSERT_TRUE(acc_exp) << acc_exp.error().message();

    auto acc = std::move(acc_exp.value());
    uint16_t port = test::sharedmemory::get_local_port(acc);
    ASSERT_GT(port, 0);

    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> host_q;
    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> join_q;
    test::queue<std::string> dummy;

    auto host_awt = hce::schedule(
        test::sharedmemory::host_side(std::move(acc), {}, host_q, dummy));
    auto join_awt = hce::schedule(
        test::sharedmemory::join_side(
            {"127.0.0.1", port, hce::network::address::type_e::tcp},
            join_q, dummy));

    auto host_conn = std::move(host_q.pop().value());
    auto join_conn = std::move(join_q.pop().value());
    ASSERT_TRUE(host_conn.valid());
    ASSERT_TRUE(join_conn.valid());

    // Fresh negotiated connections use the documented default.
    EXPECT_EQ(host_conn.get_config().spin, 16);
    EXPECT_EQ(join_conn.get_config().spin, 16);

    hce::sharedmemory::connection::config cfg;
    cfg.spin = 8;
    host_conn.configure(cfg);
    cfg.spin = 32;
    join_conn.configure(cfg);

    EXPECT_EQ(host_conn.get_config().spin, 8);
    EXPECT_EQ(join_conn.get_config().spin, 32);

    // Independent per-connection configuration.
    cfg.spin = 4;
    host_conn.configure(cfg);
    EXPECT_EQ(host_conn.get_config().spin, 4);
    EXPECT_EQ(join_conn.get_config().spin, 32);

    (void)host_awt;
    (void)join_awt;
}

/// Verify that send/recv still complete when the caller overrides spin.
/// spin == 0 skips the yield loop and goes straight to the block path;
/// a large spin exercises the yield path. Both must transfer correctly.
hce::co<void> transfer_with_spin(
    hce::sharedmemory::connection& host_conn,
    hce::sharedmemory::connection& join_conn,
    std::vector<std::byte> payload,
    test::queue<std::string>& status)
{
    auto send_ec = co_await host_conn.send_all(std::span(payload));
    if(send_ec) {
        status.push("send_all failed: " + send_ec.message());
        co_return;
    }

    std::vector<std::byte> buf(payload.size());
    auto recv_exp = co_await join_conn.recv_all(std::span(buf));
    if(!recv_exp) {
        status.push("recv_all failed: " + recv_exp.error().message());
        co_return;
    }
    if(recv_exp.value() != payload.size()) {
        status.push("size mismatch");
        co_return;
    }
    if(payload.size() &&
        std::memcmp(buf.data(), payload.data(), payload.size()) != 0) {
        status.push("data mismatch");
        co_return;
    }

    status.push("ok");
    co_return;
}

TEST(sharedmemory, transfer_with_custom_spin) {
    auto& net = hce::service<hce::network>::get();
    auto acc_exp = net.listen(
        {"127.0.0.1", 0, hce::network::address::type_e::tcp});
    ASSERT_TRUE(acc_exp);

    auto acc = std::move(acc_exp.value());
    uint16_t port = test::sharedmemory::get_local_port(acc);
    ASSERT_GT(port, 0);

    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> host_q;
    test::queue<hce::expected<hce::sharedmemory::connection, std::error_code>> join_q;
    test::queue<std::string> dummy;

    auto host_awt = hce::schedule(
        test::sharedmemory::host_side(std::move(acc), {}, host_q, dummy));
    auto join_awt = hce::schedule(
        test::sharedmemory::join_side(
            {"127.0.0.1", port, hce::network::address::type_e::tcp},
            join_q, dummy));

    auto host_conn = std::move(host_q.pop().value());
    auto join_conn = std::move(join_q.pop().value());
    ASSERT_TRUE(host_conn.valid());
    ASSERT_TRUE(join_conn.valid());

    const int spins[] = {0, 1, 16, 64};
    for(int spin : spins) {
        hce::sharedmemory::connection::config cfg;
        cfg.spin = spin;
        host_conn.configure(cfg);
        join_conn.configure(cfg);
        EXPECT_EQ(host_conn.get_config().spin, spin);
        EXPECT_EQ(join_conn.get_config().spin, spin);

        const std::string payload_str =
            std::string("spin=") + std::to_string(spin);
        std::vector<std::byte> payload(payload_str.size());
        std::memcpy(payload.data(), payload_str.data(), payload_str.size());

        test::queue<std::string> xfer_status;
        auto xfer_awt = hce::schedule(
            transfer_with_spin(
                host_conn, join_conn, payload, xfer_status));

        EXPECT_EQ(xfer_status.pop(), "ok") << "spin=" << spin;

        (void)xfer_awt;
    }

    (void)host_awt;
    (void)join_awt;
}
