//SPDX-License-Identifier: MIT
#include "hce/coroutine.hpp"
//Author: Blayne Dennis 
#include "hce/counting_semaphore.hpp"
#include "hce/scheduler.hpp"
#include "hce/timer.hpp"

#include <thread>
#include <chrono>
#include <atomic>
#include <vector>

#include <gtest/gtest.h>

using namespace std::chrono_literals;

namespace {

// Helper: join an awaitable by letting it go out of scope (blocks until complete)
template <typename Awt>
void join(Awt awt) {
    // destruction joins
}

// Run a coroutine to completion on a fresh scheduler
template <typename CoroFactory>
void run_co(CoroFactory&& factory) {
    auto lf = hce::scheduler::make();
    auto& sch = lf->get_scheduler();
    auto awt = sch.schedule(factory());
    join(std::move(awt));
}

} // namespace

// ============================================================================
// counting_semaphore — thread (blocking) tests
// ============================================================================

TEST(synchronization, counting_semaphore_try_acquire_immediate_thread) {
    hce::counting_semaphore<> sem(2);


    {
        auto awt = sem.release();
        join(std::move(awt));
    }
}

TEST(synchronization, counting_semaphore_acquire_immediate_thread) {
    hce::counting_semaphore<> sem(1);

    {
        auto awt = sem.acquire();
        join(std::move(awt));
    }
}

TEST(synchronization, counting_semaphore_acquire_after_release_thread) {
    hce::counting_semaphore<> sem(0);

    std::atomic<bool> acquired{false};
    std::thread releaser([&] {
        std::this_thread::sleep_for(8ms);
        auto awt = sem.release();
        join(std::move(awt));
    });

    auto start = std::chrono::steady_clock::now();
    {
        auto awt = sem.acquire();
        join(std::move(awt));
        acquired = true;
    }
    auto elapsed = std::chrono::steady_clock::now() - start;

    releaser.join();
    EXPECT_TRUE(acquired);
    EXPECT_GE(elapsed, 6ms);
}

TEST(synchronization, counting_semaphore_release_multiple_thread) {
    hce::counting_semaphore<> sem(0);

    std::atomic<int> acquired{0};
    std::thread waiter1([&] {
        auto awt = sem.acquire();
        join(std::move(awt));
        ++acquired;
    });
    std::thread waiter2([&] {
        auto awt = sem.acquire();
        join(std::move(awt));
        ++acquired;
    });

    std::this_thread::sleep_for(5ms);
    {
        auto awt = sem.release(2);
        join(std::move(awt));
    }

    waiter1.join();
    waiter2.join();
    EXPECT_EQ(acquired.load(), 2);
}

TEST(synchronization, counting_semaphore_try_acquire_for_success_thread) {
    hce::counting_semaphore<> sem(0);

    std::thread releaser([&] {
        std::this_thread::sleep_for(5ms);
        auto awt = sem.release();
        join(std::move(awt));
    });

    auto start = std::chrono::steady_clock::now();
    bool got = sem.try_acquire_for(50ms);
    auto elapsed = std::chrono::steady_clock::now() - start;

    releaser.join();
    EXPECT_TRUE(got);
    EXPECT_GE(elapsed, 3ms);
    EXPECT_LT(elapsed, 40ms);
}

TEST(synchronization, counting_semaphore_try_acquire_for_timeout_thread) {
    hce::counting_semaphore<> sem(0);

    auto start = std::chrono::steady_clock::now();
    bool got = sem.try_acquire_for(10ms);
    auto elapsed = std::chrono::steady_clock::now() - start;

    EXPECT_FALSE(got);
    EXPECT_GE(elapsed, 8ms);
    EXPECT_LT(elapsed, 50ms);
}

TEST(synchronization, counting_semaphore_try_acquire_until_success_thread) {
    hce::counting_semaphore<> sem(0);

    std::thread releaser([&] {
        std::this_thread::sleep_for(5ms);
        auto awt = sem.release();
        join(std::move(awt));
    });

    auto deadline = std::chrono::steady_clock::now() + 50ms;
    bool got = sem.try_acquire_until(deadline);

    releaser.join();
    EXPECT_TRUE(got);
}

TEST(synchronization, counting_semaphore_try_acquire_until_timeout_thread) {
    hce::counting_semaphore<> sem(0);

    auto deadline = std::chrono::steady_clock::now() + 10ms;
    auto start = std::chrono::steady_clock::now();
    bool got = sem.try_acquire_until(deadline);
    auto elapsed = std::chrono::steady_clock::now() - start;

    EXPECT_FALSE(got);
    EXPECT_GE(elapsed, 8ms);
}

TEST(synchronization, counting_semaphore_callable_invoked_thread) {
    hce::counting_semaphore<> sem(1);
    std::atomic<int> calls{0};

    {
        auto awt = sem.acquire([&]{ ++calls; });
        join(std::move(awt));
    }
    EXPECT_EQ(calls.load(), 1);

    {
        auto awt = sem.release(1, [&]{ ++calls; });
        join(std::move(awt));
    }
    EXPECT_EQ(calls.load(), 2);
}

TEST(synchronization, counting_semaphore_binary_thread) {
    hce::binary_semaphore<> bin(1);

    EXPECT_TRUE(bin.try_acquire());
    EXPECT_FALSE(bin.try_acquire());

    {
        auto awt = bin.release();
        join(std::move(awt));
    }
    EXPECT_TRUE(bin.try_acquire());
}

TEST(synchronization, counting_semaphore_max) {
    EXPECT_GT(hce::counting_semaphore<>::max(), 0);
    EXPECT_EQ(hce::counting_semaphore<10>::max(), 10);
}

TEST(synchronization, counting_semaphore_multiple_waiters_thread) {
    hce::counting_semaphore<> sem(0);
    constexpr int N = 4;
    std::atomic<int> got{0};

    std::vector<std::thread> waiters;
    for (int i = 0; i < N; ++i) {
        waiters.emplace_back([&] {
            auto awt = sem.acquire();
            join(std::move(awt));
            ++got;
        });
    }

    std::this_thread::sleep_for(10ms);
    {
        auto awt = sem.release(N);
        join(std::move(awt));
    }

    for (auto& t : waiters) t.join();
    EXPECT_EQ(got.load(), N);
}

// ============================================================================
// counting_semaphore — coroutine tests
// ============================================================================

TEST(synchronization, counting_semaphore_try_acquire_immediate_coroutine) {
    run_co([]() -> hce::co<void> {
        hce::counting_semaphore<> sem(2);


        co_await sem.release();
        co_return;
    });
}

TEST(synchronization, counting_semaphore_acquire_immediate_coroutine) {
    run_co([]() -> hce::co<void> {
        hce::counting_semaphore<> sem(1);
        co_await sem.acquire();
        co_return;
    });
}

TEST(synchronization, counting_semaphore_acquire_after_release_coroutine) {
    hce::counting_semaphore<> sem(0);
    std::atomic<bool> acquired{false};

    std::thread releaser([&] {
        std::this_thread::sleep_for(8ms);
        auto awt = sem.release();
        join(std::move(awt));
    });

    run_co([&]() -> hce::co<void> {
        co_await sem.acquire();
        acquired = true;
        co_return;
    });

    releaser.join();
    EXPECT_TRUE(acquired);
}

TEST(synchronization, counting_semaphore_try_acquire_for_success_coroutine) {
    hce::counting_semaphore<> sem(0);

    std::thread releaser([&] {
        std::this_thread::sleep_for(5ms);
        auto awt = sem.release();
        join(std::move(awt));
    });

    bool got = false;
    run_co([&]() -> hce::co<void> {
        got = co_await sem.try_acquire_for(50ms);
        co_return;
    });

    releaser.join();
    EXPECT_TRUE(got);
}

TEST(synchronization, counting_semaphore_try_acquire_for_timeout_coroutine) {
    hce::counting_semaphore<> sem(0);

    bool got = true;
    run_co([&]() -> hce::co<void> {
        got = co_await sem.try_acquire_for(10ms);
        co_return;
    });

    EXPECT_FALSE(got);
}

TEST(synchronization, counting_semaphore_try_acquire_until_success_coroutine) {
    hce::counting_semaphore<> sem(0);

    std::thread releaser([&] {
        std::this_thread::sleep_for(5ms);
        auto awt = sem.release();
        join(std::move(awt));
    });

    bool got = false;
    run_co([&]() -> hce::co<void> {
        auto deadline = std::chrono::steady_clock::now() + 50ms;
        got = co_await sem.try_acquire_until(deadline);
        co_return;
    });

    releaser.join();
    EXPECT_TRUE(got);
}

TEST(synchronization, counting_semaphore_try_acquire_until_timeout_coroutine) {
    hce::counting_semaphore<> sem(0);

    bool got = true;
    run_co([&]() -> hce::co<void> {
        auto deadline = std::chrono::steady_clock::now() + 10ms;
        got = co_await sem.try_acquire_until(deadline);
        co_return;
    });

    EXPECT_FALSE(got);
}

TEST(synchronization, counting_semaphore_callable_invoked_coroutine) {
    run_co([]() -> hce::co<void> {
        hce::counting_semaphore<> sem(1);
        int calls = 0;

        co_await sem.acquire([&]{ ++calls; });
        EXPECT_EQ(calls, 1);

        co_await sem.release(1, [&]{ ++calls; });
        EXPECT_EQ(calls, 2);
        co_return;
    });
}

TEST(synchronization, counting_semaphore_binary_coroutine) {
    run_co([]() -> hce::co<void> {
        hce::binary_semaphore<> bin(1);

        EXPECT_TRUE(bin.try_acquire());
        EXPECT_FALSE(bin.try_acquire());

        co_await bin.release();
        EXPECT_TRUE(bin.try_acquire());
        co_return;
    });
}

// ============================================================================
// Stress test for lost-wakeup race (many concurrent acquire/release)
// ============================================================================

TEST(synchronization, counting_semaphore_stress_concurrent_acquire_release_thread) {
    constexpr int N = 8;
    constexpr int ITERS = 200;
    hce::counting_semaphore<> sem(0);
    std::atomic<int> acquired{0};
    std::vector<std::thread> threads;

    for (int i = 0; i < N; ++i) {
        threads.emplace_back([&] {
            for (int j = 0; j < ITERS; ++j) {
                auto awt = sem.acquire();
                join(std::move(awt));
                ++acquired;
                auto rel = sem.release();
                join(std::move(rel));
            }
        });
    }

    // Prime with one release so the first acquire can succeed
    {
        auto rel = sem.release();
        join(std::move(rel));
    }

    for (auto& t : threads) t.join();

    EXPECT_EQ(acquired.load(), N * ITERS);
}

TEST(synchronization, counting_semaphore_stress_mixed_thread) {
    constexpr int WAITERS = 4;
    constexpr int RELEASERS = 4;
    constexpr int ITERS = 100;
    hce::counting_semaphore<> sem(0);
    std::atomic<int> acquired{0};
    std::vector<std::thread> threads;

    for (int i = 0; i < WAITERS; ++i) {
        threads.emplace_back([&] {
            for (int j = 0; j < ITERS; ++j) {
                auto awt = sem.acquire();
                join(std::move(awt));
                ++acquired;
            }
        });
    }

    for (int i = 0; i < RELEASERS; ++i) {
        threads.emplace_back([&] {
            for (int j = 0; j < (WAITERS * ITERS) / RELEASERS; ++j) {
                auto rel = sem.release();
                join(std::move(rel));
            }
        });
    }

    for (auto& t : threads) t.join();
    EXPECT_EQ(acquired.load(), WAITERS * ITERS);
}
