//SPDX-License-Identifier: Apache-2.0
//Author: Blayne Dennis
#include <gtest/gtest.h>
#include <atomic>
#include <chrono>
#include <vector>
#include <numeric>

#include "hce/thread.hpp"

TEST(thread, default_construct) {
    hce::thread t;
    EXPECT_FALSE(t.joinable());
}

TEST(thread, construct_and_join) {
    std::atomic<int> v{0};
    hce::thread t([&]{ v = 42; });
    EXPECT_TRUE(t.joinable());
    t.join();
    EXPECT_FALSE(t.joinable());
    EXPECT_EQ(42, v.load());
}

TEST(thread, move_construct) {
    std::atomic<bool> ran{false};
    hce::thread t1([&]{ ran = true; });
    hce::thread t2(std::move(t1));
    EXPECT_FALSE(t1.joinable());
    EXPECT_TRUE(t2.joinable());
    t2.join();
    EXPECT_TRUE(ran.load());
}

TEST(thread, detach) {
    std::atomic<bool> ran{false};
    hce::thread t([&]{ ran = true; std::this_thread::sleep_for(std::chrono::milliseconds(10)); });
    t.detach();
    EXPECT_FALSE(t.joinable());
    // Give it a moment; we don't join.
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    EXPECT_TRUE(ran.load());
}

TEST(thread, hardware_concurrency) {
    auto n = hce::thread::hardware_concurrency();
    // May be 0 on some platforms, but should not throw.
    EXPECT_GE(n, 0u);
}

TEST(thread, stress_create_join) {
    constexpr int N = 32;
    std::atomic<int> counter{0};
    std::vector<hce::thread> threads;
    threads.reserve(N);
    for (int i = 0; i < N; ++i) {
        threads.emplace_back([&]{ counter.fetch_add(1, std::memory_order_relaxed); });
    }
    for (auto& t : threads) {
        t.join();
    }
    EXPECT_EQ(N, counter.load());
}

TEST(thread, stress_create_detach) {
    constexpr int N = 16;
    std::atomic<int> counter{0};
    for (int i = 0; i < N; ++i) {
        hce::thread t([&]{ counter.fetch_add(1, std::memory_order_relaxed); });
        t.detach();
    }
    // Wait for detached threads to finish.
    for (int i = 0; i < 100 && counter.load() < N; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    EXPECT_EQ(N, counter.load());
}
