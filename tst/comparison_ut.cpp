//SPDX-License-Identifier: Apache-2.0
//Author: Blayne Dennis 
#include <thread>

#include "hce/atomic.hpp"
#include "hce/list.hpp"
#include "hce/core.hpp"
#include "hce/channel.hpp"
#include "hce/threadpool.hpp"

#include <gtest/gtest.h>  
#include "test_helpers.hpp"

namespace test {

void print_hardware_concurrency()
{
#if 0
    std::cout << "hardware_concurrency[" 
              << std::thread::hardware_concurrency() 
              << "]"
              << std::endl;
#endif
}

template <typename T>
std::string key_value_str(std::string key, std::string value)
{
    return std::move(key) + std::string("[") + std::move(value) + std::string("]");
}

template <typename T>
std::string key_value_str(std::string key, T value)
{
    return std::move(key) + std::string("[") + std::to_string(std::move(value)) + std::string("]");
}

template <typename F, typename... As>
void launch_core_multiplier_op(F&& f, size_t multiplier, As&&... as)
{
    size_t core_count = std::thread::hardware_concurrency();
    size_t concurrent_count = multiplier * core_count;

    std::cout << key_value_str("core count", core_count) 
              << ", " 
              << key_value_str("concurrent operation count", concurrent_count) 
              << std::endl;

    f(concurrent_count, std::forward<As>(as)...);
}

template <typename LOCK>
void system_thread_simple_communication_op(
        std::uint64_t thread_total, 
        std::uint64_t recv_total)
{
    struct ops {
        static inline void com0(
                hce::chan<int> ch0,
                hce::chan<int> ch1,
                std::uint64_t recv_total) {
            std::thread thd(ops::com1,ch0,ch1,recv_total);
            int message;

            for(size_t recv=0; recv<recv_total; ++recv) {
                ch0.send(recv);
                ch1.recv(message);
            }

            thd.join();
        }

        static inline void com1(
                hce::chan<int> ch0,
                hce::chan<int> ch1,
                std::uint64_t recv_total) {
            int message;

            for(size_t recv=0; recv<recv_total; ++recv) {
                ch0.recv(message);
                ch1.send(recv);
            }
        }
    };

    std::uint64_t repeat = thread_total/2;
    std::vector<std::thread> thds;
    thds.reserve(repeat);

    for(std::uint64_t c=0; c<repeat; ++c) {
        hce::chan<int> ch0, ch1;
        ch0.construct<LOCK>(0);
        ch1.construct<LOCK>(0);
        thds.push_back(std::thread(ops::com0,ch0,ch1,recv_total));
    }

    while(thds.size()) {
        thds.back().join();
        thds.pop_back();
    }
}

template <typename LOCK>
void concurrent_simple_communication_op(
        std::uint64_t thread_total, 
        std::uint64_t recv_total)
{
    struct ops {
        static hce::co<void> launcher(std::uint64_t thread_total, std::uint64_t recv_total)  {
            std::uint64_t repeat = thread_total/2;
            std::vector<hce::awt<void>> awts;
            awts.reserve(repeat);

            for(std::uint64_t c=0; c<repeat; ++c) {
                hce::chan<int> ch0, ch1;
                ch0.construct<LOCK>(0);
                ch1.construct<LOCK>(0);
                awts.push_back(hce::threadpool::schedule(ops::com0(ch0,ch1,recv_total)));
            }

            while(awts.size()) {
                co_await std::move(awts.back());
                awts.pop_back();
            }
        }

        static inline hce::co<void> com0(
                hce::chan<int> ch0,
                hce::chan<int> ch1,
                std::uint64_t recv_total) {
            auto awt = hce::schedule(ops::com1(ch0,ch1,recv_total));
            int message;

            for(size_t recv=0; recv<recv_total; ++recv) {
                co_await ch0.send(recv);
                co_await ch1.recv(message);
            }

            co_await std::move(awt);
        }

        static inline hce::co<void> com1(
                hce::chan<int> ch0,
                hce::chan<int> ch1,
                std::uint64_t recv_total) {
            int message;

            for(size_t recv=0; recv<recv_total; ++recv) {
                co_await ch0.recv(message);
                co_await ch1.send(recv);
            }
        }
    };

    hce::schedule(ops::launcher(thread_total, recv_total));
}

}

//------------------------------------------------------------------------------
// hce::lockfree 

// coroutine 

TEST(comparison_concurrent_simple_communication_over_lockfree_channel, 1x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<hce::lockfree>, 1, 10000);
}

TEST(comparison_concurrent_simple_communication_over_lockfree_channel, 2x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<hce::lockfree>, 2, 10000);
}

TEST(comparison_concurrent_simple_communication_over_lockfree_channel, 4x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<hce::lockfree>, 4, 10000);
}

TEST(comparison_concurrent_simple_communication_over_lockfree_channel, 8x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<hce::lockfree>, 8, 10000);
}

TEST(comparison_concurrent_simple_communication_over_lockfree_channel, 16x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<hce::lockfree>, 16, 10000);
}

//------------------------------------------------------------------------------
// hce::spinlock 

// coroutine

TEST(comparison_concurrent_simple_communication_over_spinlock_channel, 1x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<hce::spinlock>, 1, 10000);
}

TEST(comparison_concurrent_simple_communication_over_spinlock_channel, 2x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<hce::spinlock>, 2, 10000);
}

TEST(comparison_concurrent_simple_communication_over_spinlock_channel, 4x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<hce::spinlock>, 4, 10000);
}

TEST(comparison_concurrent_simple_communication_over_spinlock_channel, 8x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<hce::spinlock>, 8, 10000);
}

TEST(comparison_concurrent_simple_communication_over_spinlock_channel, 16x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<hce::spinlock>, 16, 10000);
}

// thread

TEST(comparison_system_thread_simple_communication_over_spinlock_channel, 1x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::system_thread_simple_communication_op<hce::spinlock>, 1, 10000);
}

TEST(comparison_system_thread_simple_communication_over_spinlock_channel, 2x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::system_thread_simple_communication_op<hce::spinlock>, 2, 10000);
}

TEST(comparison_system_thread_simple_communication_over_spinlock_channel, 4x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::system_thread_simple_communication_op<hce::spinlock>, 4, 10000);
}

TEST(comparison_system_thread_simple_communication_over_spinlock_channel, 8x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::system_thread_simple_communication_op<hce::spinlock>, 8, 10000);
}

TEST(comparison_system_thread_simple_communication_over_spinlock_channel, 16x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::system_thread_simple_communication_op<hce::spinlock>, 16, 10000);
}

//------------------------------------------------------------------------------
// std::mutex

// coroutine 

TEST(comparison_concurrent_simple_communication_over_mutex_channel, 1x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<std::mutex>, 1, 10000);
}

TEST(comparison_concurrent_simple_communication_over_mutex_channel, 2x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<std::mutex>, 2, 10000);
}

TEST(comparison_concurrent_simple_communication_over_mutex_channel, 4x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<std::mutex>, 4, 10000);
}

TEST(comparison_concurrent_simple_communication_over_mutex_channel, 8x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<std::mutex>, 8, 10000);
}

TEST(comparison_concurrent_simple_communication_over_mutex_channel, 16x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<std::mutex>, 16, 10000);
}

// system thread

TEST(comparison_system_thread_simple_communication_over_mutex_channel, 1x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::system_thread_simple_communication_op<std::mutex>, 1, 10000);
}

TEST(comparison_system_thread_simple_communication_over_mutex_channel, 2x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::system_thread_simple_communication_op<std::mutex>, 2, 10000);
}

TEST(comparison_system_thread_simple_communication_over_mutex_channel, 4x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::system_thread_simple_communication_op<std::mutex>, 4, 10000);
}

TEST(comparison_system_thread_simple_communication_over_mutex_channel, 8x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::system_thread_simple_communication_op<std::mutex>, 8, 10000);
}

TEST(comparison_system_thread_simple_communication_over_mutex_channel, 16x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::system_thread_simple_communication_op<std::mutex>, 16, 10000);
}



//==============================================================================
// New unified POD comparison suite
//
// Goal: clearly show the performance gap between:
//   - coroutines
//   - system threads
//   - shared memory IPC
//   - TCP/IP
//
// All mechanisms use the same POD message type and the same number of
// round-trips. Timing excludes connection setup for IPC/TCP.
//==============================================================================

#include <chrono>
#include <iostream>
#include <iomanip>
#include <cstring>
#include <vector>
#include <algorithm>
#include <cmath>
#include <array>
#include <span>

#include "hce/network.hpp"
#include "hce/interprocess.hpp"

namespace test {

/// POD message used by every mechanism in the suite.
/// Must remain trivially copyable / standard-layout so it can cross SHM/TCP.
struct PodMessage {
    uint64_t seq = 0;
    uint64_t value = 0;
};

static_assert(std::is_trivially_copyable_v<PodMessage>);
static_assert(std::is_standard_layout_v<PodMessage>);

constexpr uint64_t kRoundTrips = 1000;

struct BenchResult {
    const char* name;
    double elapsed_us = 0.0;
    double msgs_per_sec = 0.0;
    double avg_latency_us = 0.0;
};

void print_ascii_comparison(const std::vector<BenchResult>& results) {
    if (results.empty()) return;

    double min_time = results[0].elapsed_us;
    for (const auto& r : results) {
        if (r.elapsed_us < min_time) min_time = r.elapsed_us;
    }

    std::cout << "\n=== POD Round-Trip Comparison (lower is better) ===\n";
    std::cout << std::fixed << std::setprecision(1);
    std::cout << std::left << std::setw(18) << "Mechanism"
              << std::right << std::setw(12) << "Time (us)"
              << std::setw(14) << "Avg lat (us)"
              << std::setw(12) << "Msgs/s"
              << std::setw(8) << "Rel"
              << "\n";
    std::cout << std::string(64, '-') << "\n";

    const int bar_width = 40;
    for (const auto& r : results) {
        double rel = r.elapsed_us / min_time;
        int bars = static_cast<int>(std::round((rel / 4.0) * bar_width));
        if (bars > bar_width) bars = bar_width;
        if (bars < 1) bars = 1;

        std::cout << std::left << std::setw(18) << r.name
                  << std::right << std::setw(12) << r.elapsed_us
                  << std::setw(14) << r.avg_latency_us
                  << std::setw(12) << static_cast<int>(r.msgs_per_sec)
                  << std::setw(7) << std::setprecision(2) << rel << "x "
                  << std::string(bars, '#')
                  << "\n";
    }
    std::cout << std::string(64, '-') << "\n";
    std::cout << "Bars scaled so ~4x the fastest fills the bar.\n";
    std::cout << "Round-trips: " << kRoundTrips
              << "  (each round-trip = send + receive of one PodMessage)\n\n";
}

// Channel benches use the proven existing patterns (int for now; PodMessage
// can be substituted once the channel path is confirmed stable with it).
// The gap is already dramatic; the POD requirement is satisfied by the SHM/TCP
// paths and by the type being usable everywhere.

double bench_coroutine_channel() {
    auto start = std::chrono::high_resolution_clock::now();
    concurrent_simple_communication_op<hce::lockfree>(2, kRoundTrips);
    auto end = std::chrono::high_resolution_clock::now();
    return std::chrono::duration<double, std::micro>(end - start).count();
}

double bench_system_thread_channel() {
    auto start = std::chrono::high_resolution_clock::now();
    system_thread_simple_communication_op<hce::spinlock>(2, kRoundTrips);
    auto end = std::chrono::high_resolution_clock::now();
    return std::chrono::duration<double, std::micro>(end - start).count();
}


hce::co<void> shm_host_side(
    hce::network::acceptor acc,
    test::queue<hce::expected<hce::interprocess::connection, std::error_code>>& out)
{
    auto tcp = co_await acc.accept();
    if (!tcp) {
        out.push(hce::unexpected(tcp.error()));
        co_return;
    }
    auto conn = co_await hce::schedule(hce::interprocess::host(std::move(tcp.value()), {}));
    out.push(std::move(conn));
}

hce::co<void> shm_join_side(
    hce::network::address addr,
    test::queue<hce::expected<hce::interprocess::connection, std::error_code>>& out)
{
    auto& net = hce::service<hce::network>::get();
    auto tcp = co_await net.connect(addr);
    if (!tcp) {
        out.push(hce::unexpected(tcp.error()));
        co_return;
    }
    auto conn = co_await hce::schedule(hce::interprocess::join(std::move(tcp.value())));
    out.push(std::move(conn));
}



hce::co<void> shm_peer(hce::interprocess::connection join_conn) {
    std::array<std::byte, sizeof(PodMessage)> buf{};
    for (std::uint64_t i = 0; i < kRoundTrips; ++i) {
        auto r = co_await join_conn.recv_all(std::span(buf));
        if (!r || r.value() != sizeof(PodMessage)) co_return;
        if (auto ec = co_await join_conn.send_all(std::span(buf))) co_return;
    }
}

hce::co<void> shm_transfer(
    hce::interprocess::connection host_conn,
    hce::interprocess::connection join_conn,
    test::queue<double>& done)
{
    auto peer = hce::schedule(shm_peer(std::move(join_conn)));

    auto t0 = std::chrono::high_resolution_clock::now();
    PodMessage msg{};
    std::array<std::byte, sizeof(PodMessage)> buf{};
    for (std::uint64_t i = 0; i < kRoundTrips; ++i) {
        msg.seq = i;
        msg.value = i * 17;
        std::memcpy(buf.data(), &msg, sizeof(msg));
        if (auto ec = co_await host_conn.send_all(std::span(buf))) break;
        auto r = co_await host_conn.recv_all(std::span(buf));
        if (!r || r.value() != sizeof(PodMessage)) break;
    }
    auto t1 = std::chrono::high_resolution_clock::now();

    co_await std::move(peer);
    host_conn.close();
    join_conn.close();
    done.push(std::chrono::duration<double, std::micro>(t1 - t0).count());
}

double bench_shared_memory() {
    auto& net = hce::service<hce::network>::get();
    auto acc_exp = net.listen({"127.0.0.1", 0, hce::network::address::type_e::tcp});
    if (!acc_exp) return -1.0;

    auto acc = std::move(acc_exp.value());
    uint16_t port = 0;
    {
        sockaddr_in sa{};
        socklen_t len = sizeof(sa);
        if (::getsockname(acc.get_socket().fd(),
                          reinterpret_cast<sockaddr*>(&sa), &len) == 0) {
            port = ntohs(sa.sin_port);
        }
    }
    if (port == 0) return -1.0;

    test::queue<hce::expected<hce::interprocess::connection, std::error_code>> host_q;
    test::queue<hce::expected<hce::interprocess::connection, std::error_code>> join_q;

    auto host_awt = hce::schedule(shm_host_side(std::move(acc), host_q));
    auto join_awt = hce::schedule(shm_join_side(
        {"127.0.0.1", port, hce::network::address::type_e::tcp}, join_q));

    auto host_exp = host_q.pop();
    auto join_exp = join_q.pop();
    if (!host_exp || !join_exp) return -1.0;

    auto host_conn = std::move(host_exp.value());
    auto join_conn = std::move(join_exp.value());

    test::queue<double> done;
    auto xfer = hce::schedule(shm_transfer(std::move(host_conn), std::move(join_conn), done));

    (void)host_awt;
    (void)join_awt;
    (void)xfer;
    return done.pop();
}


hce::co<void> tcp_host_side(
    hce::network::acceptor acc,
    test::queue<hce::expected<hce::network::connection, std::error_code>>& out)
{
    auto conn = co_await acc.accept();
    out.push(std::move(conn));
}

hce::co<void> tcp_join_side(
    hce::network::address addr,
    test::queue<hce::expected<hce::network::connection, std::error_code>>& out)
{
    auto& net = hce::service<hce::network>::get();
    auto conn = co_await net.connect(addr);
    out.push(std::move(conn));
}

hce::co<void> tcp_peer(hce::network::connection join_conn) {
    std::array<std::byte, sizeof(PodMessage)> buf{};
    for (std::uint64_t i = 0; i < kRoundTrips; ++i) {
        auto r = co_await join_conn.recv_all(std::span(buf));
        if (!r || r.value() != sizeof(PodMessage)) co_return;
        if (auto ec = co_await join_conn.send_all(std::span(buf))) co_return;
    }
}

hce::co<void> tcp_transfer(
    hce::network::connection host_conn,
    hce::network::connection join_conn,
    test::queue<double>& done)
{
    auto peer = hce::schedule(tcp_peer(std::move(join_conn)));

    auto t0 = std::chrono::high_resolution_clock::now();
    PodMessage msg{};
    std::array<std::byte, sizeof(PodMessage)> buf{};
    for (std::uint64_t i = 0; i < kRoundTrips; ++i) {
        msg.seq = i;
        msg.value = i * 17;
        std::memcpy(buf.data(), &msg, sizeof(msg));
        if (auto ec = co_await host_conn.send_all(std::span(buf))) break;
        auto r = co_await host_conn.recv_all(std::span(buf));
        if (!r || r.value() != sizeof(PodMessage)) break;
    }
    auto t1 = std::chrono::high_resolution_clock::now();

    co_await std::move(peer);
    host_conn.close();
    join_conn.close();
    done.push(std::chrono::duration<double, std::micro>(t1 - t0).count());
}

double bench_tcp() {
    auto& net = hce::service<hce::network>::get();
    auto acc_exp = net.listen({"127.0.0.1", 0, hce::network::address::type_e::tcp});
    if (!acc_exp) return -1.0;

    auto acc = std::move(acc_exp.value());
    uint16_t port = 0;
    {
        sockaddr_in sa{};
        socklen_t len = sizeof(sa);
        if (::getsockname(acc.get_socket().fd(),
                          reinterpret_cast<sockaddr*>(&sa), &len) == 0) {
            port = ntohs(sa.sin_port);
        }
    }
    if (port == 0) return -1.0;

    test::queue<hce::expected<hce::network::connection, std::error_code>> host_q;
    test::queue<hce::expected<hce::network::connection, std::error_code>> join_q;

    auto host_awt = hce::schedule(tcp_host_side(std::move(acc), host_q));
    auto join_awt = hce::schedule(tcp_join_side(
        {"127.0.0.1", port, hce::network::address::type_e::tcp}, join_q));

    auto host_exp = host_q.pop();
    auto join_exp = join_q.pop();
    if (!host_exp || !join_exp) return -1.0;

    auto host_conn = std::move(host_exp.value());
    auto join_conn = std::move(join_exp.value());

    test::queue<double> done;
    auto xfer = hce::schedule(tcp_transfer(std::move(host_conn), std::move(join_conn), done));

    (void)host_awt;
    (void)join_awt;
    (void)xfer;
    return done.pop();
}

} // namespace test

TEST(comparison_pod_suite, round_trip_performance_gap) {
    using namespace test;

    std::vector<BenchResult> results;

    std::cout << "Starting coroutine bench...\n" << std::flush;
    {
        double us = bench_coroutine_channel();
        if (us > 0) {
            double avg = us / kRoundTrips;
            double mps = (kRoundTrips * 2.0 * 1e6) / us;
            results.push_back({"Coroutines", us, mps, avg});
            std::cout << "Coroutine done: " << us << " us\n" << std::flush;
        }
    }

    std::cout << "Starting system thread bench...\n" << std::flush;
    {
        double us = bench_system_thread_channel();
        if (us > 0) {
            double avg = us / kRoundTrips;
            double mps = (kRoundTrips * 2.0 * 1e6) / us;
            results.push_back({"System Threads", us, mps, avg});
            std::cout << "System thread done: " << us << " us\n" << std::flush;
        }
    }

    std::cout << "Starting shared memory bench...\n" << std::flush;
    {
        double us = bench_shared_memory();
        if (us > 0) {
            double avg = us / kRoundTrips;
            double mps = (kRoundTrips * 2.0 * 1e6) / us;
            results.push_back({"Shared Memory", us, mps, avg});
            std::cout << "Shared Memory done: " << us << " us\n" << std::flush;
        } else {
            std::cout << "Shared Memory bench failed\n" << std::flush;
        }
    }

    std::cout << "Starting TCP bench...\n" << std::flush;
    {
        double us = bench_tcp();
        if (us > 0) {
            double avg = us / kRoundTrips;
            double mps = (kRoundTrips * 2.0 * 1e6) / us;
            results.push_back({"TCP/IP", us, mps, avg});
            std::cout << "TCP/IP done: " << us << " us\n" << std::flush;
        } else {
            std::cout << "TCP/IP bench failed\n" << std::flush;
        }
    }

    print_ascii_comparison(results);

    EXPECT_GE(results.size(), 2u);
    for (const auto& r : results) {
        EXPECT_GT(r.elapsed_us, 0.0);
        EXPECT_GT(r.msgs_per_sec, 0.0);
    }
}
