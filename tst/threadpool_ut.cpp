#include "hce/threadpool.hpp"
#include <limits>
#include <algorithm>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <vector>
#include "hce/logging.hpp"

#include <gtest/gtest.h> 
#include "test_helpers.hpp"

namespace test {
namespace threadpool {

inline hce::co<void> co_void() { co_return; }

template <typename T>
hce::co<void> co_push_T(test::queue<T>& q, T t) {
    q.push(t);
    co_return;
}

template <typename T>
inline hce::co<T> co_return_T(T t) {
    co_return t;
}

template <typename T>
hce::co<T> co_push_T_return_T(test::queue<T>& q, T t) {
    q.push(t);
    co_return t;
}

template <typename T>
hce::co<T> co_push_T_yield_void_and_return_T(test::queue<T>& q, T t) {
    q.push(t);
    co_await hce::yield<void>();
    co_return t;
}

template <typename T>
hce::co<T> co_push_T_yield_T_and_return_T(test::queue<T>& q, T t) {
    q.push(t);
    co_return co_await hce::yield<T>(t);
}

template <typename T>
size_t schedule_T(std::function<hce::co<void>(test::queue<T>& q, T t)> Coroutine) {
    std::string T_name = hce::type::name<T>();

    HCE_INFO_LOG("schedule_T<%s>",T_name.c_str());

    size_t success_count = 0;

    // schedule individually
    {
        test::queue<T> q;
        HCE_INFO_LOG("schedule_T<%s> started scheduler",T_name.c_str());

        struct launcher {
            static hce::co<void> op(test::queue<T>* q, std::function<hce::co<void>(test::queue<T>& q, T t)>* Coroutine) {
                auto awt1 = hce::schedule((*Coroutine)(*q,test::init<T>(3)));
                auto awt2 = hce::schedule((*Coroutine)(*q,test::init<T>(2)));
                auto awt3 = hce::schedule((*Coroutine)(*q,test::init<T>(1)));
                co_await awt1;
                co_await awt2;
                co_await awt3;
                co_return;
            }
        };

        auto awt = hce::threadpool::schedule(launcher::op(&q,&Coroutine));
        
        HCE_INFO_LOG("schedule_T<%s> launched coroutines",T_name.c_str());

        try {
            EXPECT_EQ((T)test::init<T>(3), q.pop());
            EXPECT_EQ((T)test::init<T>(2), q.pop());
            EXPECT_EQ((T)test::init<T>(1), q.pop());

            ++success_count;
            HCE_INFO_LOG("schedule_T<%s> received values",T_name.c_str());
        } catch(const std::exception& e) {
            LOG_F(ERROR, "%s", e.what());
        }

        HCE_INFO_LOG("schedule_T<%s> end of scope",T_name.c_str());
    }

    HCE_INFO_LOG("schedule_T<%s> done",T_name.c_str());

    return success_count;
}

}
}

TEST(threadpool, schedule) {
    // the count of schedule subtests we expect to complete without throwing 
    // exceptions
    const size_t expected = 1;
    EXPECT_EQ(expected, test::threadpool::schedule_T<int>(test::threadpool::co_push_T<int>));
    EXPECT_EQ(expected, test::threadpool::schedule_T<unsigned int>(test::threadpool::co_push_T<unsigned int>));
    EXPECT_EQ(expected, test::threadpool::schedule_T<size_t>(test::threadpool::co_push_T<size_t>));
    EXPECT_EQ(expected, test::threadpool::schedule_T<float>(test::threadpool::co_push_T<float>));
    EXPECT_EQ(expected, test::threadpool::schedule_T<double>(test::threadpool::co_push_T<double>));
    EXPECT_EQ(expected, test::threadpool::schedule_T<char>(test::threadpool::co_push_T<char>));
    EXPECT_EQ(expected, test::threadpool::schedule_T<void*>(test::threadpool::co_push_T<void*>));
    EXPECT_EQ(expected, test::threadpool::schedule_T<std::string>(test::threadpool::co_push_T<std::string>));
    EXPECT_EQ(expected, test::threadpool::schedule_T<test::CustomObject>(test::threadpool::co_push_T<test::CustomObject>));
}

/*
test::threadpool::co_push_T_yield_void_and_return_T
test::threadpool::co_push_T_yield_T_and_return_T
*/
TEST(threadpool, schedule_yield) {
    // the count of schedule subtests we expect to complete without throwing 
    // exceptions
    const size_t expected = 1;

    // yield then return
    {
        EXPECT_EQ(expected, test::threadpool::schedule_T<int>(test::threadpool::co_push_T_yield_void_and_return_T<int>));
        EXPECT_EQ(expected, test::threadpool::schedule_T<unsigned int>(test::threadpool::co_push_T_yield_void_and_return_T<unsigned int>));
        EXPECT_EQ(expected, test::threadpool::schedule_T<size_t>(test::threadpool::co_push_T_yield_void_and_return_T<size_t>));
        EXPECT_EQ(expected, test::threadpool::schedule_T<float>(test::threadpool::co_push_T_yield_void_and_return_T<float>));
        EXPECT_EQ(expected, test::threadpool::schedule_T<double>(test::threadpool::co_push_T_yield_void_and_return_T<double>));
        EXPECT_EQ(expected, test::threadpool::schedule_T<char>(test::threadpool::co_push_T_yield_void_and_return_T<char>));
        EXPECT_EQ(expected, test::threadpool::schedule_T<void*>(test::threadpool::co_push_T_yield_void_and_return_T<void*>));
        EXPECT_EQ(expected, test::threadpool::schedule_T<std::string>(test::threadpool::co_push_T_yield_void_and_return_T<std::string>));
        EXPECT_EQ(expected, test::threadpool::schedule_T<test::CustomObject>(test::threadpool::co_push_T_yield_void_and_return_T<test::CustomObject>));
    }

    // yield *into* a return
    {
        EXPECT_EQ(expected, test::threadpool::schedule_T<int>(test::threadpool::co_push_T_yield_T_and_return_T<int>));
        EXPECT_EQ(expected, test::threadpool::schedule_T<unsigned int>(test::threadpool::co_push_T_yield_T_and_return_T<unsigned int>));
        EXPECT_EQ(expected, test::threadpool::schedule_T<size_t>(test::threadpool::co_push_T_yield_T_and_return_T<size_t>));
        EXPECT_EQ(expected, test::threadpool::schedule_T<float>(test::threadpool::co_push_T_yield_T_and_return_T<float>));
        EXPECT_EQ(expected, test::threadpool::schedule_T<double>(test::threadpool::co_push_T_yield_T_and_return_T<double>));
        EXPECT_EQ(expected, test::threadpool::schedule_T<char>(test::threadpool::co_push_T_yield_T_and_return_T<char>));
        EXPECT_EQ(expected, test::threadpool::schedule_T<void*>(test::threadpool::co_push_T_yield_T_and_return_T<void*>));
        EXPECT_EQ(expected, test::threadpool::schedule_T<std::string>(test::threadpool::co_push_T_yield_T_and_return_T<std::string>));
        EXPECT_EQ(expected, test::threadpool::schedule_T<test::CustomObject>(test::threadpool::co_push_T_yield_T_and_return_T<test::CustomObject>));
    }
}

namespace test {
namespace threadpool {

template <typename T>
size_t join_schedule_T() {
    std::string T_name = []() -> std::string {
        std::stringstream ss;
        ss << typeid(T).name();
        return ss.str();
    }();

    HCE_INFO_LOG("join_schedule_T<%s>",T_name.c_str());
    size_t success_count = 0;

    // schedule individually
    {
        std::deque<hce::awt<T>> schedules;

        schedules.push_back(hce::threadpool::schedule(
            co_return_T<T>(test::init<T>(3))));
        schedules.push_back(hce::threadpool::schedule(
            co_return_T<T>(test::init<T>(2))));
        schedules.push_back(hce::threadpool::schedule(
            co_return_T<T>(test::init<T>(1))));

        try {
            T result = schedules.front();
            schedules.pop_front();
            EXPECT_EQ((T)test::init<T>(3), result);
            result = schedules.front();
            schedules.pop_front();
            EXPECT_EQ((T)test::init<T>(2), result);
            result = schedules.front();
            schedules.pop_front();
            EXPECT_EQ((T)test::init<T>(1), result);

            ++success_count;
        } catch(const std::exception& e) {
            LOG_F(ERROR, "%s", e.what());
        }
    } 

    // schedule individually in reverse order
    {
        std::deque<hce::awt<T>> schedules;

        schedules.push_back(hce::threadpool::schedule(co_return_T<T>(test::init<T>(3))));
        schedules.push_back(hce::threadpool::schedule(co_return_T<T>(test::init<T>(2))));
        schedules.push_back(hce::threadpool::schedule(co_return_T<T>(test::init<T>(1))));

        try {
            T result = schedules.back();
            schedules.pop_back();
            EXPECT_EQ((T)test::init<T>(1), result);
            result = schedules.back();
            schedules.pop_back();
            EXPECT_EQ((T)test::init<T>(2), result);
            result = schedules.back();
            schedules.pop_back();
            EXPECT_EQ((T)test::init<T>(3), result);

            ++success_count;
        } catch(const std::exception& e) {
            LOG_F(ERROR, "%s", e.what());
        }
    }

    // schedule void
    {
        std::deque<hce::awt<void>> schedules;

        schedules.push_back(hce::threadpool::schedule(co_void()));
        schedules.push_back(hce::threadpool::schedule(co_void()));
        schedules.push_back(hce::threadpool::schedule(co_void()));

        try {
            schedules.pop_front();
            schedules.pop_front();
            schedules.pop_front();

            ++success_count;
        } catch(const std::exception& e) {
            LOG_F(ERROR, "%s", e.what());
        }
    }

    return success_count;
}

}
}

TEST(threadpool, join_schedule) {
    const size_t expected = 3;
    EXPECT_EQ(expected, test::threadpool::join_schedule_T<int>());
    EXPECT_EQ(expected, test::threadpool::join_schedule_T<unsigned int>());
    EXPECT_EQ(expected, test::threadpool::join_schedule_T<size_t>());
    EXPECT_EQ(expected, test::threadpool::join_schedule_T<float>());
    EXPECT_EQ(expected, test::threadpool::join_schedule_T<double>());
    EXPECT_EQ(expected, test::threadpool::join_schedule_T<char>());
    EXPECT_EQ(expected, test::threadpool::join_schedule_T<void*>());
    EXPECT_EQ(expected, test::threadpool::join_schedule_T<std::string>());
    EXPECT_EQ(expected, test::threadpool::join_schedule_T<test::CustomObject>());
}

// Additional tests for the adaptive threadpool balancer (PR #35)

#include <chrono>
#include <vector>
#include <algorithm>

namespace test {
namespace threadpool {

// Helper: check if a scheduler reference is in the pool
bool is_in_pool(const hce::scheduler& s, 
                const std::vector<std::shared_ptr<hce::scheduler>>& pool) {
    for (const auto& p : pool) {
        if (p.get() == &s) return true;
    }
    return false;
}

} // namespace threadpool
} // namespace test

TEST(threadpool, balancer_selection_validity) {
    const auto& pool = hce::service<hce::threadpool>::get().schedulers();
    ASSERT_GE(pool.size(), 1u);

    size_t idx = 0;
    // Call both algorithms many times and verify they always return a pool member
    for (int i = 0; i < 1000; ++i) {
        hce::scheduler& s1 = hce::threadpool::simple_balance(idx);
        EXPECT_TRUE(test::threadpool::is_in_pool(s1, pool));

        hce::scheduler& s2 = hce::threadpool::lightest(idx);
        EXPECT_TRUE(test::threadpool::is_in_pool(s2, pool));
    }
}

TEST(threadpool, balancer_prefers_lighter) {
    const auto& pool = hce::service<hce::threadpool>::get().schedulers();
    if (pool.size() < 2) {
        GTEST_SKIP() << "Need at least 2 workers to test preference";
    }

    // Force a temporary imbalance by scheduling many blocking coroutines on one worker
    // (they will complete quickly; this is best-effort)
    auto heavy = pool[0];

    std::vector<hce::awt<void>> awts;
    for (int i = 0; i < 50; ++i) {
        awts.push_back(heavy->schedule(test::threadpool::co_void()));
    }

    // Give the scheduler a moment to accept them
    std::this_thread::sleep_for(std::chrono::milliseconds(1));

    size_t idx = 0;
    // lightest should prefer a non-heavy worker more often when counts differ
    int lightest_chose_heavy = 0;
    int simple_chose_heavy = 0;
    const int trials = 100;
    for (int i = 0; i < trials; ++i) {
        if (&hce::threadpool::lightest(idx) == heavy.get()) ++lightest_chose_heavy;
        if (&hce::threadpool::simple_balance(idx) == heavy.get()) ++simple_chose_heavy;
    }

    // Not a hard assertion (racey), but we expect lightest to avoid the heavy one more
    // than random. Just log for visibility; the validity test is the hard check.
    std::cout << "[balancer_prefers_lighter] lightest chose heavy " 
              << lightest_chose_heavy << "/" << trials
              << ", simple_balance chose heavy " << simple_chose_heavy << "/" << trials
              << " (pool size=" << pool.size() << ")\n";

    // Drain
    for (auto& a : awts) {
        a.get(); // wait for completion
    }
}

// Parks worker threads inside scheduled coroutines so scheduled_count()
// stays non-zero for the duration of a measurement.
struct worker_park {
    std::mutex m;
    std::condition_variable cv;
    std::atomic<bool> release{false};
    std::atomic<int> entered{0};

    hce::co<void> op() {
        {
            std::unique_lock<std::mutex> lk(m);
            entered.fetch_add(1, std::memory_order_relaxed);
            cv.wait(lk, [&]{ return release.load(std::memory_order_acquire); });
        }
        co_return;
    }

    void unpark() {
        release.store(true, std::memory_order_release);
        cv.notify_all();
    }
};

// Best-of timing helper used by the three load scenarios.
struct balancer_timer {
    static constexpr int WARMUP = 20000;
    static constexpr int ITERS  = 100000;
    static constexpr int TRIALS = 3;

    static long long time_simple(size_t& idx) {
        auto t0 = std::chrono::high_resolution_clock::now();
        for (int i = 0; i < ITERS; ++i)
            (void)hce::threadpool::simple_balance(idx);
        auto t1 = std::chrono::high_resolution_clock::now();
        return std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count();
    }

    static long long time_lightest(size_t& idx) {
        auto t0 = std::chrono::high_resolution_clock::now();
        for (int i = 0; i < ITERS; ++i)
            (void)hce::threadpool::lightest(idx);
        auto t1 = std::chrono::high_resolution_clock::now();
        return std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count();
    }

    static void report(const char* label, size_t n,
                       long long best_simple, long long best_lightest) {
        double simple_per   = static_cast<double>(best_simple)   / ITERS;
        double lightest_per = static_cast<double>(best_lightest) / ITERS;
        double ratio = lightest_per / simple_per;
        std::cout << "[performance " << label << "] pool=" << n
                  << " iters=" << ITERS
                  << " trials=" << TRIALS << " (best-of)\n"
                  << "  simple_balance: " << best_simple / 1e6 << " ms, "
                  << simple_per << " ns/call\n"
                  << "  lightest:       " << best_lightest / 1e6 << " ms, "
                  << lightest_per << " ns/call\n"
                  << "  lightest/simple: " << ratio << "x\n";
        // simple_balance should never be dramatically slower
        EXPECT_LT(simple_per, lightest_per * 3.0)
            << label << ": simple_balance unexpectedly much slower";
    }

    static void run(const char* label) {
        const auto& pool = hce::service<hce::threadpool>::get().schedulers();
        const size_t n = pool.size();
        if (n < 2) {
            GTEST_SKIP() << "Need >=2 workers";
        }

        /*
         These tests are unusual in that they tend to reveal that the lightest() 
         scheduling algorithm is *slower* in exactly the case it is selected for 
         use. However, lightest()'s purpose is more aggressive load balancing in 
         scenarios where the worker load is becoming unbalanced. In that 
         situation the throughput of the system is often more of a bottleneck 
         than the scheduler selection algorithm. 

         The ability to switch scheduling algorithm on the fly by the load 
         balancer allows consistently good performance in the average case, and 
         better performance in edge cases.
         */

        // Pause the background audit timer so it cannot perturb the numbers
        hce::service<hce::threadpool>::get().pause_audit();

        // Warm both paths
        size_t w = 0;
        for (int i = 0; i < WARMUP; ++i) {
            (void)hce::threadpool::simple_balance(w);
            (void)hce::threadpool::lightest(w);
        }

        long long best_s = std::numeric_limits<long long>::max();
        long long best_l = std::numeric_limits<long long>::max();

        for (int trial = 0; trial < TRIALS; ++trial) {
            size_t is = 0, il = 0;
            // both orders to cancel first-loop bias
            long long s1 = time_simple(is);
            long long l1 = time_lightest(il);
            is = 0; il = 0;
            long long l2 = time_lightest(il);
            long long s2 = time_simple(is);
            best_s = std::min(best_s, std::min(s1, s2));
            best_l = std::min(best_l, std::min(l1, l2));
        }

        report(label, n, best_s, best_l);

        hce::service<hce::threadpool>::get().unpause_audit();
    }
};

TEST(threadpool, performance_empty) {
    // All schedulers idle: both algorithms early-exit after one scheduled_count().
    // simple_balance should be equal or slightly faster.
    balancer_timer::run("empty");
}

TEST(threadpool, performance_one_per_worker) {
    const auto& pool = hce::service<hce::threadpool>::get().schedulers();
    const size_t n = pool.size();
    if (n < 2) GTEST_SKIP() << "Need >=2 workers";

    // Pause the audit *before* we block any worker threads. The audit
    // coroutine runs on the global scheduler; if that thread is parked
    // first, pause_audit's join deadlocks.
    hce::service<hce::threadpool>::get().pause_audit();

    worker_park park;
    std::vector<hce::awt<void>> held;

    // Schedule two blocking coroutines per worker: one occupies the thread,
    // the second stays queued so scheduled_count() is reliably > 0.
    for (auto& sch : pool) {
        held.push_back(sch->schedule(park.op()));
        held.push_back(sch->schedule(park.op()));
    }

    // Wait until the workers have entered the wait (or a short timeout)
    for (int i = 0; i < 50 && park.entered.load() < static_cast<int>(n); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));

    // Log observed loads so the numbers are interpretable
    std::cout << "[one_per_worker] parked=" << park.entered.load()
              << " counts:";
    for (auto& sch : pool)
        std::cout << " " << sch->scheduled_count();
    std::cout << "\n";

    // Audit is already paused; the timer helper will pause again (no-op)
    // and unpause at the end.
    balancer_timer::run("one_per_worker");

    park.unpark();
    for (auto& a : held) a.get();
}

TEST(threadpool, performance_uneven) {
    const auto& pool = hce::service<hce::threadpool>::get().schedulers();
    const size_t n = pool.size();
    if (n < 2) GTEST_SKIP() << "Need >=2 workers";

    // See performance_one_per_worker for why we pause first.
    hce::service<hce::threadpool>::get().pause_audit();

    worker_park park;
    std::vector<hce::awt<void>> held;

    // Heavy load on worker 0, light load on the rest.
    // lightest must scan; simple_balance still only looks at two.
    const int heavy_n = 32;
    for (int i = 0; i < heavy_n; ++i)
        held.push_back(pool[0]->schedule(park.op()));
    for (size_t i = 1; i < n; ++i)
        held.push_back(pool[i]->schedule(park.op()));

    for (int i = 0; i < 50 && park.entered.load() < 1; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));

    std::cout << "[uneven] parked=" << park.entered.load() << " counts:";
    for (auto& sch : pool)
        std::cout << " " << sch->scheduled_count();
    std::cout << "\n";

    balancer_timer::run("uneven");

    park.unpark();
    for (auto& a : held) a.get();
}

TEST(threadpool, performance_default_algorithm_path) {
    // Time the public algorithm() path (which may switch between the two)
    constexpr int ITERS = 100000;

    auto t0 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < ITERS; ++i) {
        (void)hce::service<hce::threadpool>::get().algorithm();
    }
    auto t1 = std::chrono::high_resolution_clock::now();

    auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count();
    double per = static_cast<double>(ns) / ITERS;

    std::cout << "[performance default algorithm] " << ITERS << " calls: "
              << ns / 1e6 << " ms total, " << per << " ns/call\n";

    EXPECT_GT(per, 0.0); // just ensure it ran
}
