//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 
#include "hce/coroutine.hpp"
#include "hce/barrier.hpp"
#include "hce/scheduler.hpp"
#include "hce/timer.hpp"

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
// barrier — thread tests
// ============================================================================

TEST(synchronization, barrier_arrive_and_wait_basic_thread) {
    std::atomic<int> completions{0};
    hce::barrier<> bar(2, [&]{ ++completions; });

    std::thread t([&] {
        auto awt = bar.arrive_and_wait();
        join(std::move(awt));
    });

    auto awt = bar.arrive_and_wait();
    join(std::move(awt));
    t.join();

    EXPECT_EQ(completions.load(), 1);
}

TEST(synchronization, barrier_arrive_then_wait_thread) {
    std::atomic<int> completions{0};
    hce::barrier<> bar(2, [&]{ ++completions; });

    std::thread t([&] {
        auto token_awt = bar.arrive();
        hce::barrier<>::arrival_token token = token_awt;
        auto wait_awt = bar.wait(std::move(token));
        join(std::move(wait_awt));
    });

    auto awt = bar.arrive_and_wait();
    join(std::move(awt));
    t.join();

    EXPECT_EQ(completions.load(), 1);
}

TEST(synchronization, barrier_multiple_phases_thread) {
    std::atomic<int> completions{0};
    hce::barrier<> bar(2, [&]{ ++completions; });

    for (int phase = 0; phase < 3; ++phase) {
        std::thread t([&] {
            auto awt = bar.arrive_and_wait();
            join(std::move(awt));
        });
        auto awt = bar.arrive_and_wait();
        join(std::move(awt));
        t.join();
    }

    EXPECT_EQ(completions.load(), 3);
}

TEST(synchronization, barrier_arrive_and_drop_thread) {
    std::atomic<int> completions{0};
    hce::barrier<> bar(3, [&]{ ++completions; });

    std::thread t1([&] {
        auto awt = bar.arrive_and_wait();
        join(std::move(awt));
    });
    std::thread t2([&] {
        auto awt = bar.arrive_and_drop();
        join(std::move(awt));
    });

    auto awt = bar.arrive_and_wait();
    join(std::move(awt));
    t1.join();
    t2.join();

    EXPECT_EQ(completions.load(), 1);
}

TEST(synchronization, barrier_completion_on_arrive_thread) {
    std::atomic<int> completions{0};
    hce::barrier<> bar(1, [&]{ ++completions; });

    auto awt = bar.arrive(1);
    join(std::move(awt));
    EXPECT_EQ(completions.load(), 1);
}

// ============================================================================
// barrier — coroutine tests
// ============================================================================

TEST(synchronization, barrier_arrive_and_wait_basic_coroutine) {
    std::atomic<int> completions{0};
    hce::barrier<> bar(2, [&]{ ++completions; });

    std::thread t([&] {
        auto awt = bar.arrive_and_wait();
        join(std::move(awt));
    });

    run_co([&]() -> hce::co<void> {
        co_await bar.arrive_and_wait();
        co_return;
    });

    t.join();
    EXPECT_EQ(completions.load(), 1);
}

TEST(synchronization, barrier_arrive_then_wait_coroutine) {
    std::atomic<int> completions{0};
    hce::barrier<> bar(2, [&]{ ++completions; });

    std::thread t([&] {
        auto awt = bar.arrive_and_wait();
        join(std::move(awt));
    });

    run_co([&]() -> hce::co<void> {
        auto token = co_await bar.arrive();
        co_await bar.wait(std::move(token));
        co_return;
    });

    t.join();
    EXPECT_EQ(completions.load(), 1);
}

TEST(synchronization, barrier_multiple_phases_coroutine) {
    std::atomic<int> completions{0};
    hce::barrier<> bar(2, [&]{ ++completions; });

    for (int phase = 0; phase < 2; ++phase) {
        std::thread t([&] {
            auto awt = bar.arrive_and_wait();
            join(std::move(awt));
        });
        run_co([&]() -> hce::co<void> {
            co_await bar.arrive_and_wait();
            co_return;
        });
        t.join();
    }

    EXPECT_EQ(completions.load(), 2);
}

TEST(synchronization, barrier_arrive_and_drop_coroutine) {
    std::atomic<int> completions{0};
    hce::barrier<> bar(3, [&]{ ++completions; });

    std::thread t([&] {
        auto awt = bar.arrive_and_wait();
        join(std::move(awt));
    });

    run_co([&]() -> hce::co<void> {
        co_await bar.arrive_and_drop();
        co_await bar.arrive_and_wait();
        co_return;
    });

    t.join();
    EXPECT_EQ(completions.load(), 1);
}

TEST(synchronization, barrier_max) {
    EXPECT_GT(hce::barrier<>::max(), 0);
}

// ============================================================================
// Edge cases for arrive_and_drop completing the phase (including expected -> 0)
// ============================================================================

TEST(synchronization, barrier_arrive_and_drop_last_participant_completes_thread) {
    std::atomic<int> completions{0};
    hce::barrier<> bar(1, [&]{ ++completions; });

    auto awt = bar.arrive_and_drop();
    join(std::move(awt));

    EXPECT_EQ(completions.load(), 1);
}

TEST(synchronization, barrier_arrive_and_drop_last_with_pending_wait_thread) {
    std::atomic<int> completions{0};
    hce::barrier<> bar(2, [&]{ ++completions; });

    std::atomic<bool> waiter_released{false};
    std::thread waiter([&] {
        auto awt = bar.arrive_and_wait();
        join(std::move(awt));
        waiter_released = true;
    });

    // Give the waiter time to park
    std::this_thread::sleep_for(5ms);

    auto drop = bar.arrive_and_drop();
    join(std::move(drop));

    waiter.join();
    EXPECT_TRUE(waiter_released.load());
    EXPECT_EQ(completions.load(), 1);
}

TEST(synchronization, barrier_arrive_and_drop_last_participant_completes_coroutine) {
    std::atomic<int> completions{0};
    hce::barrier<> bar(1, [&]{ ++completions; });

    run_co([&]() -> hce::co<void> {
        co_await bar.arrive_and_drop();
        co_return;
    });

    EXPECT_EQ(completions.load(), 1);
}
