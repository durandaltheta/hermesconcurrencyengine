//SPDX-License-Identifier: MIT
#include "hce/coroutine.hpp"
//Author: Blayne Dennis 
#include "hce/mutex.hpp"
#include "hce/condition_variable.hpp"

#include <mutex>
#include <condition_variable>
#include <thread>
#include <chrono>
#include <atomic>

#include <gtest/gtest.h>

using namespace std::chrono_literals;

namespace {

// Helper: join an awaitable by letting it go out of scope (blocks until complete)
template <typename Awt>
void join(Awt awt) {
    // destruction joins
}

// Helper to time an operation roughly
template <typename F>
auto time_call(F&& f) {
    auto start = std::chrono::steady_clock::now();
    f();
    return std::chrono::steady_clock::now() - start;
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
// condition_variable::wait (no timeout)
// ============================================================================

TEST(synchronization, cv_wait) {
    std::mutex mtx;
    std::condition_variable cv;
    std::unique_lock<std::mutex> lk(mtx);

    std::thread notifier([&] {
        std::this_thread::sleep_for(5ms);
        cv.notify_one();
    });

    {
        auto awt = hce::condition_variable::wait(cv, lk);
        join(std::move(awt));
        // still owns the lock after wait returns
        EXPECT_TRUE(lk.owns_lock());
    }

    notifier.join();
}

TEST(synchronization, cv_wait_predicate) {
    std::mutex mtx;
    std::condition_variable cv;
    std::unique_lock<std::mutex> lk(mtx);
    std::atomic<bool> ready{false};

    std::thread notifier([&] {
        std::this_thread::sleep_for(5ms);
        ready = true;
        cv.notify_one();
    });

    {
        auto awt = hce::condition_variable::wait(cv, lk, [&] { return ready.load(); });
        join(std::move(awt));
        EXPECT_TRUE(ready);
        EXPECT_TRUE(lk.owns_lock());
    }

    notifier.join();
}

// ============================================================================
// condition_variable::wait_for
// ============================================================================

TEST(synchronization, cv_wait_for_notified) {
    std::mutex mtx;
    std::condition_variable cv;
    std::unique_lock<std::mutex> lk(mtx);

    std::thread notifier([&] {
        std::this_thread::sleep_for(3ms);
        cv.notify_one();
    });

    auto elapsed = time_call([&] {
        auto awt = hce::condition_variable::wait_for(cv, lk, 50ms);
        join(std::move(awt));
    });

    notifier.join();
    EXPECT_LT(elapsed, 30ms); // notified early
    EXPECT_TRUE(lk.owns_lock());
}

TEST(synchronization, cv_wait_for_timeout) {
    std::mutex mtx;
    std::condition_variable cv;
    std::unique_lock<std::mutex> lk(mtx);

    auto elapsed = time_call([&] {
        auto awt = hce::condition_variable::wait_for(cv, lk, 8ms);
        join(std::move(awt));
    });

    EXPECT_GE(elapsed, 6ms);
    EXPECT_LT(elapsed, 40ms);
    EXPECT_TRUE(lk.owns_lock());
}

TEST(synchronization, cv_wait_for_predicate_notified) {
    std::mutex mtx;
    std::condition_variable cv;
    std::unique_lock<std::mutex> lk(mtx);
    std::atomic<bool> ready{false};

    std::thread notifier([&] {
        std::this_thread::sleep_for(3ms);
        ready = true;
        cv.notify_one();
    });

    {
        auto awt = hce::condition_variable::wait_for(cv, lk, 50ms, [&] { return ready.load(); });
        join(std::move(awt));
        EXPECT_TRUE(ready);
    }

    notifier.join();
}

TEST(synchronization, cv_wait_for_predicate_timeout) {
    std::mutex mtx;
    std::condition_variable cv;
    std::unique_lock<std::mutex> lk(mtx);
    std::atomic<bool> ready{false};

    auto elapsed = time_call([&] {
        auto awt = hce::condition_variable::wait_for(cv, lk, 8ms, [&] { return ready.load(); });
        join(std::move(awt));
    });

    EXPECT_FALSE(ready);
    EXPECT_GE(elapsed, 6ms);
    EXPECT_LT(elapsed, 40ms);
}

// ============================================================================
// condition_variable::wait_until
// ============================================================================

TEST(synchronization, cv_wait_until_notified) {
    std::mutex mtx;
    std::condition_variable cv;
    std::unique_lock<std::mutex> lk(mtx);

    std::thread notifier([&] {
        std::this_thread::sleep_for(3ms);
        cv.notify_one();
    });

    auto deadline = std::chrono::steady_clock::now() + 50ms;
    auto elapsed = time_call([&] {
        auto awt = hce::condition_variable::wait_until(cv, lk, deadline);
        join(std::move(awt));
    });

    notifier.join();
    EXPECT_LT(elapsed, 30ms);
}

TEST(synchronization, cv_wait_until_timeout) {
    std::mutex mtx;
    std::condition_variable cv;
    std::unique_lock<std::mutex> lk(mtx);

    auto deadline = std::chrono::steady_clock::now() + 8ms;
    auto elapsed = time_call([&] {
        auto awt = hce::condition_variable::wait_until(cv, lk, deadline);
        join(std::move(awt));
    });

    EXPECT_GE(elapsed, 6ms);
    EXPECT_LT(elapsed, 40ms);
}

TEST(synchronization, cv_wait_until_predicate_notified) {
    std::mutex mtx;
    std::condition_variable cv;
    std::unique_lock<std::mutex> lk(mtx);
    std::atomic<bool> ready{false};

    std::thread notifier([&] {
        std::this_thread::sleep_for(3ms);
        ready = true;
        cv.notify_one();
    });

    auto deadline = std::chrono::steady_clock::now() + 50ms;
    {
        auto awt = hce::condition_variable::wait_until(cv, lk, deadline, [&] { return ready.load(); });
        join(std::move(awt));
        EXPECT_TRUE(ready);
    }

    notifier.join();
}

TEST(synchronization, cv_wait_until_predicate_timeout) {
    std::mutex mtx;
    std::condition_variable cv;
    std::unique_lock<std::mutex> lk(mtx);
    std::atomic<bool> ready{false};

    auto deadline = std::chrono::steady_clock::now() + 8ms;
    auto elapsed = time_call([&] {
        auto awt = hce::condition_variable::wait_until(cv, lk, deadline, [&] { return ready.load(); });
        join(std::move(awt));
    });

    EXPECT_FALSE(ready);
    EXPECT_GE(elapsed, 6ms);
    EXPECT_LT(elapsed, 40ms);
}

// ============================================================================
// condition_variable — coroutine variants
// ============================================================================

TEST(synchronization, cv_wait_coroutine) {
    std::mutex mtx;
    std::condition_variable cv;
    std::unique_lock<std::mutex> lk(mtx);

    std::thread notifier([&] {
        std::this_thread::sleep_for(5ms);
        cv.notify_one();
    });

    run_co([&]() -> hce::co<void> {
        co_await hce::condition_variable::wait(cv, lk);
        EXPECT_TRUE(lk.owns_lock());
        co_return;
    });

    notifier.join();
}

TEST(synchronization, cv_wait_predicate_coroutine) {
    std::mutex mtx;
    std::condition_variable cv;
    std::unique_lock<std::mutex> lk(mtx);
    std::atomic<bool> ready{false};

    std::thread notifier([&] {
        std::this_thread::sleep_for(5ms);
        ready = true;
        cv.notify_one();
    });

    run_co([&]() -> hce::co<void> {
        co_await hce::condition_variable::wait(cv, lk, [&] { return ready.load(); });
        EXPECT_TRUE(ready);
        EXPECT_TRUE(lk.owns_lock());
        co_return;
    });

    notifier.join();
}

TEST(synchronization, cv_wait_for_notified_coroutine) {
    std::mutex mtx;
    std::condition_variable cv;
    std::unique_lock<std::mutex> lk(mtx);

    std::thread notifier([&] {
        std::this_thread::sleep_for(3ms);
        cv.notify_one();
    });

    run_co([&]() -> hce::co<void> {
        co_await hce::condition_variable::wait_for(cv, lk, 50ms);
        co_return;
    });

    notifier.join();
}

TEST(synchronization, cv_wait_for_timeout_coroutine) {
    std::mutex mtx;
    std::condition_variable cv;
    std::unique_lock<std::mutex> lk(mtx);

    run_co([&]() -> hce::co<void> {
        co_await hce::condition_variable::wait_for(cv, lk, 8ms);
        co_return;
    });
}

TEST(synchronization, cv_wait_for_predicate_notified_coroutine) {
    std::mutex mtx;
    std::condition_variable cv;
    std::unique_lock<std::mutex> lk(mtx);
    std::atomic<bool> ready{false};

    std::thread notifier([&] {
        std::this_thread::sleep_for(3ms);
        ready = true;
        cv.notify_one();
    });

    run_co([&]() -> hce::co<void> {
        co_await hce::condition_variable::wait_for(cv, lk, 50ms, [&] { return ready.load(); });
        EXPECT_TRUE(ready);
        co_return;
    });

    notifier.join();
}

TEST(synchronization, cv_wait_for_predicate_timeout_coroutine) {
    std::mutex mtx;
    std::condition_variable cv;
    std::unique_lock<std::mutex> lk(mtx);
    std::atomic<bool> ready{false};

    run_co([&]() -> hce::co<void> {
        co_await hce::condition_variable::wait_for(cv, lk, 8ms, [&] { return ready.load(); });
        EXPECT_FALSE(ready);
        co_return;
    });
}

TEST(synchronization, cv_wait_until_notified_coroutine) {
    std::mutex mtx;
    std::condition_variable cv;
    std::unique_lock<std::mutex> lk(mtx);

    std::thread notifier([&] {
        std::this_thread::sleep_for(3ms);
        cv.notify_one();
    });

    run_co([&]() -> hce::co<void> {
        auto deadline = std::chrono::steady_clock::now() + 50ms;
        co_await hce::condition_variable::wait_until(cv, lk, deadline);
        co_return;
    });

    notifier.join();
}

TEST(synchronization, cv_wait_until_timeout_coroutine) {
    std::mutex mtx;
    std::condition_variable cv;
    std::unique_lock<std::mutex> lk(mtx);

    run_co([&]() -> hce::co<void> {
        auto deadline = std::chrono::steady_clock::now() + 8ms;
        co_await hce::condition_variable::wait_until(cv, lk, deadline);
        co_return;
    });
}

TEST(synchronization, cv_wait_until_predicate_notified_coroutine) {
    std::mutex mtx;
    std::condition_variable cv;
    std::unique_lock<std::mutex> lk(mtx);
    std::atomic<bool> ready{false};

    std::thread notifier([&] {
        std::this_thread::sleep_for(3ms);
        ready = true;
        cv.notify_one();
    });

    run_co([&]() -> hce::co<void> {
        auto deadline = std::chrono::steady_clock::now() + 50ms;
        co_await hce::condition_variable::wait_until(cv, lk, deadline, [&] { return ready.load(); });
        EXPECT_TRUE(ready);
        co_return;
    });

    notifier.join();
}

TEST(synchronization, cv_wait_until_predicate_timeout_coroutine) {
    std::mutex mtx;
    std::condition_variable cv;
    std::unique_lock<std::mutex> lk(mtx);
    std::atomic<bool> ready{false};

    run_co([&]() -> hce::co<void> {
        auto deadline = std::chrono::steady_clock::now() + 8ms;
        co_await hce::condition_variable::wait_until(cv, lk, deadline, [&] { return ready.load(); });
        EXPECT_FALSE(ready);
        co_return;
    });
}
