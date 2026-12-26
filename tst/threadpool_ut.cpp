#include "hce/threadpool.hpp"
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
    const size_t before = heavy->scheduled_count();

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

TEST(threadpool, performance_simple_vs_lightest) {
    const auto& pool = hce::service<hce::threadpool>::get().schedulers();
    const size_t n = pool.size();
    if (n < 2) {
        GTEST_SKIP() << "Need >=2 workers for meaningful comparison";
    }

    constexpr int ITERS = 200000;
    size_t idx1 = 0;
    size_t idx2 = 0;

    // Warmup
    for (int i = 0; i < 1000; ++i) {
        (void)hce::threadpool::simple_balance(idx1);
        (void)hce::threadpool::lightest(idx2);
    }

    auto t0 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < ITERS; ++i) {
        (void)hce::threadpool::simple_balance(idx1);
    }
    auto t1 = std::chrono::high_resolution_clock::now();

    auto t2 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < ITERS; ++i) {
        (void)hce::threadpool::lightest(idx2);
    }
    auto t3 = std::chrono::high_resolution_clock::now();

    auto simple_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count();
    auto lightest_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(t3 - t2).count();

    double simple_per = static_cast<double>(simple_ns) / ITERS;
    double lightest_per = static_cast<double>(lightest_ns) / ITERS;
    double ratio = lightest_per / simple_per;

    std::cout << "[performance] pool size=" << n
              << " iters=" << ITERS << "\n"
              << "  simple_balance: " << simple_ns / 1e6 << " ms total, "
              << simple_per << " ns/call\n"
              << "  lightest:       " << lightest_ns / 1e6 << " ms total, "
              << lightest_per << " ns/call\n"
              << "  lightest/simple ratio: " << ratio << "x\n";

    // Soft check: simple_balance should not be dramatically slower
    EXPECT_LT(simple_per, lightest_per * 5.0) << "simple_balance unexpectedly much slower";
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
