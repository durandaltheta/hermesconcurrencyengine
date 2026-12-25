//SPDX-License-Identifier: MIT
//Author: Blayne Dennis
#include "hce/coroutine.hpp"
#include "hce/latch.hpp"
#include "hce/scheduler.hpp"

#include <thread>
#include <chrono>
#include <atomic>
#include <vector>

#include <gtest/gtest.h>

using namespace std::chrono_literals;

namespace {

template <typename Awt>
void join(Awt awt) {}

template <typename CoroFactory>
void run_co(CoroFactory&& factory) {
    auto lf = hce::scheduler::make();
    auto& sch = lf->get_scheduler();
    auto awt = sch.schedule(factory());
    join(std::move(awt));
}

} // namespace

// ============================================================================
// latch — thread tests
// ============================================================================

TEST(synchronization, latch_count_down_and_try_wait_thread) {
    hce::latch<> lat(2);

    EXPECT_FALSE(lat.try_wait());
    {
        auto awt = lat.count_down();
        join(std::move(awt));
    }
    EXPECT_FALSE(lat.try_wait());
    {
        auto awt = lat.count_down();
        join(std::move(awt));
    }
    EXPECT_TRUE(lat.try_wait());
}

TEST(synchronization, latch_wait_already_zero_thread) {
    hce::latch<> lat(0);
    EXPECT_TRUE(lat.try_wait());
    {
        auto awt = lat.wait();
        join(std::move(awt));
    }
    EXPECT_TRUE(lat.try_wait());
}

TEST(synchronization, latch_wait_until_count_down_thread) {
    hce::latch<> lat(1);
    std::atomic<bool> released{false};

    std::thread t([&] {
        auto awt = lat.wait();
        join(std::move(awt));
        released = true;
    });

    std::this_thread::sleep_for(5ms);
    EXPECT_FALSE(released.load());

    {
        auto awt = lat.count_down();
        join(std::move(awt));
    }

    t.join();
    EXPECT_TRUE(released.load());
    EXPECT_TRUE(lat.try_wait());
}

TEST(synchronization, latch_arrive_and_wait_thread) {
    hce::latch<> lat(2);
    std::atomic<int> arrived{0};

    std::thread t([&] {
        auto awt = lat.arrive_and_wait();
        join(std::move(awt));
        ++arrived;
    });

    auto awt = lat.arrive_and_wait();
    join(std::move(awt));
    ++arrived;

    t.join();
    EXPECT_EQ(arrived.load(), 2);
    EXPECT_TRUE(lat.try_wait());
}

TEST(synchronization, latch_multiple_waiters_thread) {
    hce::latch<> lat(1);
    constexpr int N = 4;
    std::atomic<int> released{0};

    std::vector<std::thread> waiters;
    for (int i = 0; i < N; ++i) {
        waiters.emplace_back([&] {
            auto awt = lat.wait();
            join(std::move(awt));
            ++released;
        });
    }

    std::this_thread::sleep_for(10ms);
    EXPECT_EQ(released.load(), 0);

    {
        auto awt = lat.count_down();
        join(std::move(awt));
    }

    for (auto& t : waiters) t.join();
    EXPECT_EQ(released.load(), N);
}

TEST(synchronization, latch_max) {
    EXPECT_GT(hce::latch<>::max(), 0);
}

// ============================================================================
// latch — coroutine tests
// ============================================================================

TEST(synchronization, latch_count_down_and_try_wait_coroutine) {
    run_co([]() -> hce::co<void> {
        hce::latch<> lat(2);
        EXPECT_FALSE(lat.try_wait());
        co_await lat.count_down();
        EXPECT_FALSE(lat.try_wait());
        co_await lat.count_down();
        EXPECT_TRUE(lat.try_wait());
        co_return;
    });
}

TEST(synchronization, latch_wait_already_zero_coroutine) {
    run_co([]() -> hce::co<void> {
        hce::latch<> lat(0);
        EXPECT_TRUE(lat.try_wait());
        co_await lat.wait();
        EXPECT_TRUE(lat.try_wait());
        co_return;
    });
}

TEST(synchronization, latch_wait_until_count_down_coroutine) {
    hce::latch<> lat(1);
    std::atomic<bool> released{false};

    std::thread t([&] {
        auto awt = lat.count_down();
        join(std::move(awt));
    });

    run_co([&]() -> hce::co<void> {
        co_await lat.wait();
        released = true;
        co_return;
    });

    t.join();
    EXPECT_TRUE(released.load());
    EXPECT_TRUE(lat.try_wait());
}

TEST(synchronization, latch_arrive_and_wait_coroutine) {
    hce::latch<> lat(2);
    std::atomic<int> arrived{0};

    std::thread t([&] {
        auto awt = lat.arrive_and_wait();
        join(std::move(awt));
        ++arrived;
    });

    run_co([&]() -> hce::co<void> {
        co_await lat.arrive_and_wait();
        ++arrived;
        co_return;
    });

    t.join();
    EXPECT_EQ(arrived.load(), 2);
    EXPECT_TRUE(lat.try_wait());
}

TEST(synchronization, latch_multiple_waiters_coroutine) {
    hce::latch<> lat(1);
    std::atomic<int> released{0};

    // Thread waiter
    std::thread t([&] {
        auto awt = lat.wait();
        join(std::move(awt));
        ++released;
    });

    // Separate thread performs the count_down so both waiters can be released.
    std::thread releaser([&] {
        std::this_thread::sleep_for(10ms);
        auto awt = lat.count_down();
        join(std::move(awt));
    });

    // Coroutine waiter (blocks until count_down)
    run_co([&]() -> hce::co<void> {
        co_await lat.wait();
        ++released;
        co_return;
    });

    t.join();
    releaser.join();
    EXPECT_EQ(released.load(), 2);
}
