//SPDX-License-Identifier: Apache-2.0
#include <algorithm>
//Author: Blayne Dennis 
#include <deque>
#include <string>
#include <thread>
#include <chrono>
#include <vector>
#include <iostream>

#include "hce/logging.hpp"
#include "hce/atomic.hpp"
#include "hce/scheduler.hpp"

#include <gtest/gtest.h> 
#include "test_helpers.hpp"

namespace test {
namespace scheduler {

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

inline hce::co<void> co_scheduler_in_check(test::queue<void*>& q) { 
    q.push(hce::scheduler::in() ? (void*)1 : (void*)0);
    co_return;
}

inline hce::co<void> co_scheduler_local_check(test::queue<void*>& q) { 
    q.push(&(hce::scheduler::local()));
    co_return;
}

inline hce::co<void> co_scheduler_global_check(test::queue<void*>& q) { 
    q.push(&(hce::service<hce::scheduler::global>::get().get_scheduler()));
    co_return;
}

}
}

TEST(scheduler, make_with_lifecycle) {
    std::shared_ptr<hce::scheduler> sch;
    std::unique_ptr<hce::scheduler::lifecycle> lf;

    {
        lf = hce::scheduler::make();
        sch = lf->get_scheduler();
        EXPECT_TRUE(sch);
        EXPECT_EQ(hce::scheduler::state::executing, sch->status());
    }
    
    lf.reset();

    // scheduler should be shutdown
    EXPECT_EQ(hce::scheduler::state::halted, sch->status());
    sch.reset();

    {
        lf = hce::scheduler::make();
        sch = lf->get_scheduler();
        EXPECT_TRUE(sch);
        EXPECT_EQ(hce::scheduler::state::executing, sch->status());
        lf->suspend();
        EXPECT_EQ(hce::scheduler::state::suspended, sch->status());
        lf->resume();
        EXPECT_EQ(hce::scheduler::state::executing, sch->status());
    }

    lf.reset();

    EXPECT_EQ(hce::scheduler::state::halted, sch->status());
}

TEST(scheduler, conversions) {
    std::shared_ptr<hce::scheduler> sch;

    {
        auto lf = hce::scheduler::make();
        sch = lf->get_scheduler();
        EXPECT_EQ(hce::scheduler::state::executing, sch->status());

        hce::scheduler& sch_ref = *sch;
        EXPECT_EQ(&sch_ref, sch.get());

        std::shared_ptr<hce::scheduler> sch_cpy = *sch;
        EXPECT_EQ(sch_cpy, sch);

        std::weak_ptr<hce::scheduler> sch_weak = *sch;
        EXPECT_EQ(sch_weak.lock(), sch);
    }

    EXPECT_EQ(hce::scheduler::state::halted, sch->status());
}

namespace test {
namespace scheduler {

template <typename T>
size_t schedule_T(std::function<hce::co<void>(test::queue<T>& q, T t)> Coroutine) {
    std::string fname = hce::type::templatize<T>("schedule_T");

    HCE_INFO_FUNCTION_ENTER(fname);

    size_t success_count = 0;

    {
        test::queue<T> q;
        auto lf = hce::scheduler::make();
        std::shared_ptr<hce::scheduler> sch = lf->get_scheduler();

        auto awt1 = sch->schedule(Coroutine(q,test::init<T>(3)));
        auto awt2 = sch->schedule(Coroutine(q,test::init<T>(2)));
        auto awt3 = sch->schedule(Coroutine(q,test::init<T>(1)));
        

        try {
            EXPECT_EQ((T)test::init<T>(3), q.pop());
            EXPECT_EQ((T)test::init<T>(2), q.pop());
            EXPECT_EQ((T)test::init<T>(1), q.pop());

            ++success_count;
        } catch(const std::exception& e) {
            LOG_F(ERROR, "%s", e.what());
        }
    }

    return success_count;
}

}
}

TEST(scheduler, schedule) {
    // the count of schedule subtests we expect to complete without throwing 
    // exceptions
    const size_t expected = 1;
    EXPECT_EQ(expected, test::scheduler::schedule_T<int>(test::scheduler::co_push_T<int>));
    EXPECT_EQ(expected, test::scheduler::schedule_T<unsigned int>(test::scheduler::co_push_T<unsigned int>));
    EXPECT_EQ(expected, test::scheduler::schedule_T<size_t>(test::scheduler::co_push_T<size_t>));
    EXPECT_EQ(expected, test::scheduler::schedule_T<float>(test::scheduler::co_push_T<float>));
    EXPECT_EQ(expected, test::scheduler::schedule_T<double>(test::scheduler::co_push_T<double>));
    EXPECT_EQ(expected, test::scheduler::schedule_T<char>(test::scheduler::co_push_T<char>));
    EXPECT_EQ(expected, test::scheduler::schedule_T<void*>(test::scheduler::co_push_T<void*>));
    EXPECT_EQ(expected, test::scheduler::schedule_T<std::string>(test::scheduler::co_push_T<std::string>));
    EXPECT_EQ(expected, test::scheduler::schedule_T<test::CustomObject>(test::scheduler::co_push_T<test::CustomObject>));
}

/*
test::scheduler::co_push_T_yield_void_and_return_T
test::scheduler::co_push_T_yield_T_and_return_T
*/
TEST(scheduler, schedule_yield) {
    // the count of schedule subtests we expect to complete without throwing 
    // exceptions
    const size_t expected = 1;

    // yield then return
    {
        EXPECT_EQ(expected, test::scheduler::schedule_T<int>(test::scheduler::co_push_T_yield_void_and_return_T<int>));
        EXPECT_EQ(expected, test::scheduler::schedule_T<unsigned int>(test::scheduler::co_push_T_yield_void_and_return_T<unsigned int>));
        EXPECT_EQ(expected, test::scheduler::schedule_T<size_t>(test::scheduler::co_push_T_yield_void_and_return_T<size_t>));
        EXPECT_EQ(expected, test::scheduler::schedule_T<float>(test::scheduler::co_push_T_yield_void_and_return_T<float>));
        EXPECT_EQ(expected, test::scheduler::schedule_T<double>(test::scheduler::co_push_T_yield_void_and_return_T<double>));
        EXPECT_EQ(expected, test::scheduler::schedule_T<char>(test::scheduler::co_push_T_yield_void_and_return_T<char>));
        EXPECT_EQ(expected, test::scheduler::schedule_T<void*>(test::scheduler::co_push_T_yield_void_and_return_T<void*>));
        EXPECT_EQ(expected, test::scheduler::schedule_T<std::string>(test::scheduler::co_push_T_yield_void_and_return_T<std::string>));
        EXPECT_EQ(expected, test::scheduler::schedule_T<test::CustomObject>(test::scheduler::co_push_T_yield_void_and_return_T<test::CustomObject>));
    }

    // yield *into* a return
    {
        EXPECT_EQ(expected, test::scheduler::schedule_T<int>(test::scheduler::co_push_T_yield_T_and_return_T<int>));
        EXPECT_EQ(expected, test::scheduler::schedule_T<unsigned int>(test::scheduler::co_push_T_yield_T_and_return_T<unsigned int>));
        EXPECT_EQ(expected, test::scheduler::schedule_T<size_t>(test::scheduler::co_push_T_yield_T_and_return_T<size_t>));
        EXPECT_EQ(expected, test::scheduler::schedule_T<float>(test::scheduler::co_push_T_yield_T_and_return_T<float>));
        EXPECT_EQ(expected, test::scheduler::schedule_T<double>(test::scheduler::co_push_T_yield_T_and_return_T<double>));
        EXPECT_EQ(expected, test::scheduler::schedule_T<char>(test::scheduler::co_push_T_yield_T_and_return_T<char>));
        EXPECT_EQ(expected, test::scheduler::schedule_T<void*>(test::scheduler::co_push_T_yield_T_and_return_T<void*>));
        EXPECT_EQ(expected, test::scheduler::schedule_T<std::string>(test::scheduler::co_push_T_yield_T_and_return_T<std::string>));
        EXPECT_EQ(expected, test::scheduler::schedule_T<test::CustomObject>(test::scheduler::co_push_T_yield_T_and_return_T<test::CustomObject>));
    }
}

TEST(scheduler, schedule_and_thread_locals) {
    {
        test::queue<void*> sch_q;
        hce::scheduler* global_sch = &(hce::service<hce::scheduler::global>::get().get_scheduler());
        auto lf = hce::scheduler::make();
        std::shared_ptr<hce::scheduler> sch = lf->get_scheduler();

        try {
            auto awt1 = sch->schedule(test::scheduler::co_scheduler_in_check(sch_q));
            auto awt2 = sch->schedule(test::scheduler::co_scheduler_local_check(sch_q));
            auto awt3 = sch->schedule(test::scheduler::co_scheduler_global_check(sch_q));

            EXPECT_NE(nullptr, sch_q.pop());

            hce::scheduler* recv = (hce::scheduler*)(sch_q.pop());
            EXPECT_EQ(sch.get(), recv);
            EXPECT_NE(global_sch, recv);

            recv = (hce::scheduler*)(sch_q.pop());
            EXPECT_NE(sch.get(), recv);
            EXPECT_EQ(global_sch, recv);
        } catch(const std::exception& e) {
            LOG_F(ERROR, "%s", e.what());
        }
    }
}

namespace test {
namespace scheduler {

template <typename T>
size_t join_schedule_T() {
    std::string T_name = hce::type::name<T>();
    std::string fname = hce::type::templatize<T>("join_schedule_T");

    HCE_INFO_FUNCTION_ENTER(fname);

    size_t success_count = 0;

    {
        HCE_INFO_FUNCTION_BODY(fname, "schedule");
        auto lf = hce::scheduler::make();
        std::shared_ptr<hce::scheduler> sch = lf->get_scheduler();
        std::deque<hce::awt<T>> schedules;

        schedules.push_back(sch->schedule(
            co_return_T<T>(test::init<T>(3))));
        schedules.push_back(sch->schedule(
            co_return_T<T>(test::init<T>(2))));
        schedules.push_back(sch->schedule(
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

    {
        HCE_INFO_FUNCTION_BODY(fname, "schedule in reverse order");
        auto lf = hce::scheduler::make();
        std::shared_ptr<hce::scheduler> sch = lf->get_scheduler();
        std::deque<hce::awt<T>> schedules;

        schedules.push_back(sch->schedule(co_return_T<T>(test::init<T>(3))));
        schedules.push_back(sch->schedule(co_return_T<T>(test::init<T>(2))));
        schedules.push_back(sch->schedule(co_return_T<T>(test::init<T>(1))));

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

    {
        HCE_INFO_FUNCTION_BODY(fname, "schedule void");
        auto lf = hce::scheduler::make();
        std::shared_ptr<hce::scheduler> sch = lf->get_scheduler();
        std::deque<hce::awt<void>> schedules;

        schedules.push_back(sch->schedule(co_void()));
        schedules.push_back(sch->schedule(co_void()));
        schedules.push_back(sch->schedule(co_void()));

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

TEST(scheduler, join_schedule) {
    const size_t expected = 3;
    EXPECT_EQ(expected, test::scheduler::join_schedule_T<int>());
    EXPECT_EQ(expected, test::scheduler::join_schedule_T<unsigned int>());
    EXPECT_EQ(expected, test::scheduler::join_schedule_T<size_t>());
    EXPECT_EQ(expected, test::scheduler::join_schedule_T<float>());
    EXPECT_EQ(expected, test::scheduler::join_schedule_T<double>());
    EXPECT_EQ(expected, test::scheduler::join_schedule_T<char>());
    EXPECT_EQ(expected, test::scheduler::join_schedule_T<void*>());
    EXPECT_EQ(expected, test::scheduler::join_schedule_T<std::string>());
    EXPECT_EQ(expected, test::scheduler::join_schedule_T<test::CustomObject>());
}

TEST(scheduler, migrate) {
    auto lf1 = hce::scheduler::make();
    auto lf2 = hce::scheduler::make();
    hce::scheduler* sch1 = &(lf1->get_scheduler());
    hce::scheduler* sch2 = &(lf2->get_scheduler());
    hce::scheduler* schg = &(hce::service<hce::scheduler::global>::get().get_scheduler());

    EXPECT_NE(nullptr, sch1);
    EXPECT_NE(nullptr, sch2);
    EXPECT_NE(nullptr, schg);
    EXPECT_NE(sch1, sch2);
    EXPECT_NE(sch1, schg);
    EXPECT_NE(sch2, schg);

    struct helper {
        static inline hce::co<void> op(hce::scheduler* sch1, 
                                       hce::scheduler* sch2,
                                       hce::scheduler* schg) 
        {
            EXPECT_TRUE(hce::scheduler::in());
            EXPECT_EQ(sch1, &(hce::scheduler::local()));
            co_await sch2->migrate();
            EXPECT_TRUE(hce::scheduler::in());
            EXPECT_EQ(sch2, &(hce::scheduler::local()));
            co_await schg->migrate();
            EXPECT_TRUE(hce::scheduler::in());
            EXPECT_EQ(schg, &(hce::scheduler::local()));
            co_await sch1->migrate();
            EXPECT_TRUE(hce::scheduler::in());
            EXPECT_EQ(sch1, &(hce::scheduler::local()));
            co_return;
        }
    };

    // join with scheduled coroutine
    sch1->schedule(helper::op(sch1, sch2, schg));
}

namespace test {
namespace awaitable {

// Minimal lockable awaitable that can be completed externally by calling complete().
// Used to exercise detach/orphanage without involving a real coroutine.
struct controllable_awaitable :
    public hce::awaitable::lockable<
        hce::spinlock,
        hce::awt<int>::interface>
{
    controllable_awaitable(std::atomic<bool>* completed_flag = nullptr) :
        hce::awaitable::lockable<
            hce::spinlock,
            hce::awt<int>::interface>(
                slk_,
                hce::awaitable::await::policy::defer,
                hce::awaitable::resume::policy::lock),
        completed_(completed_flag)
    {
        this->set_on_destroy(*this);
        this->set_on_ready(&controllable_awaitable::on_ready_impl);
        this->set_on_destroy(*this);
        this->set_on_resume(&controllable_awaitable::on_resume_impl);
        this->set_on_destroy(*this);
        this->set_get_result(&controllable_awaitable::get_result_impl);
    }

    static bool on_ready_impl(void* v) {
        auto self = (controllable_awaitable*)v;
        return self->ready_;
    }

    static void on_resume_impl(void* v, void*) {
        auto self = (controllable_awaitable*)v;
        self->ready_ = true;
        if (self->completed_) {
            self->completed_->store(true, std::memory_order_release);
        }
    }

    static int get_result_impl(void* v) {
        return 42;
    }

    // Drive completion the same way services do.
    void complete() { this->resume(nullptr); }

private:
    hce::spinlock slk_;
    bool ready_ = false;
    std::atomic<bool>* completed_ = nullptr;
};

} // namespace awaitable
} // namespace test

// ---------------------------------------------------------------------------
// Tests
//
// Notes on detach():
// - awt::detach() calls the implementation's detach() then releases the
//   unique_ptr (ownership transfers to the scheduler orphanage).
// - The implementation orphans itself to hce::scheduler::get().orphanage_.
// - On resume() the orphanage graduates the awaitable (erases + deletes it).
// - scheduler::~scheduler() calls orphanage_.wait(), blocking until the set is empty.
//
// All tests must complete every detached awaitable before returning.
// Otherwise the global scheduler's destructor (run at process exit) will hang.
// ---------------------------------------------------------------------------

TEST(scheduler, detach_marks_detached_and_releases_ownership) {
    auto* impl = new test::awaitable::controllable_awaitable();
    hce::awt<int> awt(impl);

    EXPECT_FALSE(awt.detached());
    EXPECT_TRUE(awt.valid());

    awt.detach();

    EXPECT_TRUE(awt.detached());
    EXPECT_FALSE(awt.valid());   // unique_ptr released

    // Must complete so the orphanage can delete the implementation.
    impl->complete();
}

TEST(scheduler, detached_awaitable_graduates_on_resume) {
    std::atomic<bool> completed{false};
    auto* impl = new test::awaitable::controllable_awaitable(&completed);
    hce::awt<int> awt(impl);

    awt.detach();
    EXPECT_TRUE(awt.detached());

    impl->complete();
    EXPECT_TRUE(completed.load(std::memory_order_acquire));
}

TEST(scheduler, multiple_detached_awaitables_all_graduate) {
    constexpr int N = 4;
    std::vector<test::awaitable::controllable_awaitable*> impls;
    std::vector<std::atomic<bool>> flags(N);

    for(int i = 0; i < N; ++i) {
        flags[i].store(false);
        auto* impl = new test::awaitable::controllable_awaitable(&flags[i]);
        hce::awt<int> awt(impl);
        awt.detach();
        impls.push_back(impl);
    }

    // Complete in reverse order.
    for(int i = N - 1; i >= 0; --i) {
        impls[i]->complete();
        EXPECT_TRUE(flags[i].load(std::memory_order_acquire));
    }
}

TEST(scheduler, detach_already_completed_awaitable) {
    auto* impl = new test::awaitable::controllable_awaitable();
    impl->complete();   // complete before detach

    hce::awt<int> awt(impl);
    EXPECT_FALSE(awt.detached());

    awt.detach();
    EXPECT_TRUE(awt.detached());
    EXPECT_FALSE(awt.valid());
    // already completed; graduate path should still be safe
}

TEST(scheduler, detached_query_on_empty_awaitable) {
    hce::awt<int> empty;
    EXPECT_TRUE(empty.detached());   // no impl => considered detached
    EXPECT_FALSE(empty.valid());

    empty.detach();                  // no-op
    EXPECT_TRUE(empty.detached());
}

TEST(scheduler, detach_does_not_crash_when_completed_from_other_thread) {
    std::atomic<bool> completed{false};
    auto* impl = new test::awaitable::controllable_awaitable(&completed);
    hce::awt<int> awt(impl);
    awt.detach();

    std::thread t([impl] {
        impl->complete();
    });

    t.join();

    EXPECT_TRUE(completed.load(std::memory_order_acquire));
}

// ---------------------------------------------------------------------------
// Coverage for detach() on the awaitable returned by hce::schedule()
//
// schedule() returns an awt<T> owning a joiner<T>. detach() orphans that
// joiner to the global scheduler. The joiner is graduated (and deleted) when
// the scheduled coroutine completes and its cleanup handler resumes the
// joiner. These tests ensure that path does not leave orphans that would
// hang ~scheduler() / orphanage_.wait() at process exit.
// ---------------------------------------------------------------------------

namespace test {
namespace schedule_detach {

inline hce::co<int> co_return_int(int v, test::queue<int>& q) {
    q.push(v);
    co_return v;
}

inline hce::co<void> co_void_signal(test::queue<int>& q) {
    q.push(1);
    co_return;
}

inline hce::co<int> co_yield_then_return(int v, test::queue<int>& q) {
    co_await hce::yield<void>();
    q.push(v);
    co_return v;
}

} // namespace schedule_detach
} // namespace test

TEST(scheduler, detach_schedule_result_value) {
    test::queue<int> q;

    auto awt = hce::schedule(test::schedule_detach::co_return_int(42, q));
    EXPECT_FALSE(awt.detached());
    EXPECT_TRUE(awt.valid());

    awt.detach();
    EXPECT_TRUE(awt.detached());
    EXPECT_FALSE(awt.valid());

    // Prove the scheduled coroutine ran to the point of co_return.
    // Graduation of the joiner happens in the coroutine cleanup that follows.
    EXPECT_EQ(42, q.pop());
}

TEST(scheduler, detach_schedule_result_void) {
    test::queue<int> q;

    auto awt = hce::schedule(test::schedule_detach::co_void_signal(q));
    awt.detach();
    EXPECT_TRUE(awt.detached());
    EXPECT_FALSE(awt.valid());

    EXPECT_EQ(1, q.pop());
}

TEST(scheduler, detach_schedule_result_after_yield) {
    test::queue<int> q;

    auto awt = hce::schedule(test::schedule_detach::co_yield_then_return(7, q));
    awt.detach();

    EXPECT_EQ(7, q.pop());
}

TEST(scheduler, detach_already_completed_schedule_result) {
    // Join first (operator T() waits and completes the joiner), then detach.
    // Exercises the already-ready path inside detach() so the joiner is
    // graduated immediately and does not linger in the orphanage.
    auto awt = hce::schedule([]() -> hce::co<int> { co_return 99; }());
    int result = awt;                 // blocks until complete
    EXPECT_EQ(99, result);

    EXPECT_FALSE(awt.detached());
    awt.detach();
    EXPECT_TRUE(awt.detached());
    EXPECT_FALSE(awt.valid());
}

TEST(scheduler, detach_multiple_schedule_results) {
    constexpr int N = 5;
    test::queue<int> q;
    std::vector<hce::awt<int>> awts;
    awts.reserve(N);

    for (int i = 0; i < N; ++i) {
        awts.push_back(hce::schedule(
            test::schedule_detach::co_return_int(i, q)));
        awts.back().detach();
        EXPECT_TRUE(awts.back().detached());
        EXPECT_FALSE(awts.back().valid());
    }

    // Drain all signals. Order is not guaranteed.
    std::vector<int> got;
    got.reserve(N);
    for (int i = 0; i < N; ++i) {
        got.push_back(q.pop());
    }
    std::sort(got.begin(), got.end());
    for (int i = 0; i < N; ++i) {
        EXPECT_EQ(i, got[i]);
    }
}

TEST(scheduler, detach_schedule_on_local_scheduler) {
    // detach() always orphans to scheduler::get() (the global one) when 
    // executing `detach()` outside a coroutine, even when the coroutine was 
    // scheduled on a different scheduler. The local scheduler must still be 
    // able to shut down cleanly.
    test::queue<int> q;
    auto lf = hce::scheduler::make();
    std::shared_ptr<hce::scheduler> sch = lf->get_scheduler();

    auto awt = sch->schedule(test::schedule_detach::co_return_int(5, q));
    awt.detach();

    EXPECT_EQ(5, q.pop());
    // lf destructor will halt + join the local scheduler thread.
    // The detached joiner is owned by the global scheduler's orphanage and
    // will have been graduated by the time this returns (or shortly after).
}

// ---------------------------------------------------------------------------
// Coverage for scheduler::get() when called from inside a running scheduler.
//
// get() returns the thread_local scheduler when scheduler::in() is true,
// falling back to the global scheduler only when called from outside.
// ---------------------------------------------------------------------------

namespace test {
namespace scheduler_get {

inline hce::co<void> check_get_returns_local(
        hce::scheduler* expected_local,
        hce::scheduler* expected_global,
        test::queue<int>& q)
{
    // We are executing on expected_local, so in() must be true and
    // get() must return that same thread_local scheduler, not the global one.
    EXPECT_TRUE(hce::scheduler::in());
    EXPECT_EQ(expected_local, &(hce::scheduler::local()));
    EXPECT_EQ(expected_local, &(hce::scheduler::get()));
    EXPECT_NE(expected_global, &(hce::scheduler::get()));

    q.push(1);
    co_return;
}

} // namespace scheduler_get
} // namespace test

TEST(scheduler, get_returns_thread_local_when_in_scheduler) {
    auto lf = hce::scheduler::make();
    hce::scheduler* local_sch = &(lf->get_scheduler());
    hce::scheduler* global_sch =
        &(hce::service<hce::scheduler::global>::get().get_scheduler());

    EXPECT_NE(local_sch, global_sch);

    // Outside a scheduler, get() must fall back to the global one.
    EXPECT_FALSE(hce::scheduler::in());
    EXPECT_EQ(global_sch, &(hce::scheduler::get()));

    test::queue<int> q;
    auto awt = local_sch->schedule(
        test::scheduler_get::check_get_returns_local(local_sch, global_sch, q));

    // Wait for the coroutine to finish its checks.
    EXPECT_EQ(1, q.pop());

    // Join so the joiner is completed before the local scheduler shuts down.
    awt.wait();
}

// ---------------------------------------------------------------------------
// Priority scheduler tests
// ---------------------------------------------------------------------------

class priority_scheduler : public ::testing::Test {
protected:
    void SetUp() override {
        sanity_log();
    }

    void TearDown() override {
        // Optional cleanup; runs after each test
    }

    void sanity_log() {
        std::cout << "If a \"hce::tls::set_priority()\" warning text prints in this test it means the test was not run as root with:\n```\nsudo setcap cap_sys_nice+ep /path/to/test/binary # set nice perms\nsudo /path/to/test/binary # execute ut\n```\nNot doing this is harmless to unit test passing, but the test will not exercise the SCHED_FIFO path otherwise" << std::endl;
    }
};

TEST_F(priority_scheduler, make_and_basic) {
    hce::config::scheduler::config cfg;
    cfg.policy = SCHED_FIFO;
    auto psch = hce::priority::scheduler::make(cfg);
    EXPECT_TRUE(psch);
    EXPECT_EQ("hce::priority::scheduler", psch->name());
    EXPECT_EQ(hce::priority::scheduler::info_name(), psch->name());
}

TEST_F(priority_scheduler, lazy_instantiation_and_identity) {
    hce::config::scheduler::config cfg;
    cfg.priority = 10;
    cfg.policy = SCHED_FIFO;
    cfg.loglevel = 0;

    auto psch = hce::priority::scheduler::make(cfg);

    hce::config::scheduler::priority::policy p0(0);
    hce::config::scheduler::priority::policy p5(5);
    hce::config::scheduler::priority::policy p0_again(0);

    auto& sch0 = psch->get_scheduler(p0);
    auto& sch5 = psch->get_scheduler(p5);
    auto& sch0b = psch->get_scheduler(p0_again);

    // same priority returns the same scheduler instance
    EXPECT_EQ(&sch0, &sch0b);
    // different priorities return different schedulers
    EXPECT_NE(&sch0, &sch5);

    // underlying configs reflect base + offset
    EXPECT_EQ(10, sch0.config().priority);
    EXPECT_EQ(15, sch5.config().priority);
    EXPECT_EQ(SCHED_FIFO, sch0.config().policy);
    EXPECT_EQ(SCHED_FIFO, sch5.config().policy);

    EXPECT_EQ(hce::scheduler::state::executing, sch0.status());
    EXPECT_EQ(hce::scheduler::state::executing, sch5.status());
}

TEST_F(priority_scheduler, schedule_and_run) {
    hce::config::scheduler::config cfg;
    cfg.policy = SCHED_FIFO;
    auto psch = hce::priority::scheduler::make(cfg);

    hce::config::scheduler::priority::policy high(20);
    auto& sch = psch->get_scheduler(high);

    test::queue<int> q;
    auto awt = sch.schedule(test::scheduler::co_push_T_return_T(q, 42));

    int result = (int)awt;   

    EXPECT_EQ(42, result);
    EXPECT_EQ(1u, q.size());
    EXPECT_EQ(42, q.pop());
}

TEST_F(priority_scheduler, multiple_priorities_independent) {
    hce::config::scheduler::config cfg;
    cfg.policy = SCHED_FIFO;
    auto psch = hce::priority::scheduler::make(cfg);

    test::queue<int> q_low;
    test::queue<int> q_high;

    auto& sch_low  = psch->get_scheduler(hce::config::scheduler::priority::policy(1));
    auto& sch_high = psch->get_scheduler(hce::config::scheduler::priority::policy(10));

    auto awt_low  = sch_low.schedule(test::scheduler::co_push_T_return_T(q_low, 1));
    auto awt_high = sch_high.schedule(test::scheduler::co_push_T_return_T(q_high, 10));

    // join both (adapt to the non-coroutine style used elsewhere in the file if needed)
    EXPECT_EQ(1,  (int)awt_low);
    EXPECT_EQ(10, (int)awt_high);

    EXPECT_EQ(1,  q_low.pop());
    EXPECT_EQ(10, q_high.pop());
}

TEST_F(priority_scheduler, destruction_halts_managed) {
    std::shared_ptr<hce::scheduler> held;

    {
        hce::config::scheduler::config cfg;
        cfg.policy = SCHED_FIFO;
        auto psch = hce::priority::scheduler::make(cfg);
        auto& sch = psch->get_scheduler(hce::config::scheduler::priority::policy(3));
        held = sch;   
        EXPECT_EQ(hce::scheduler::state::executing, sch.status());
    }

    // after priority::scheduler is destroyed, managed schedulers should be halted
    EXPECT_EQ(hce::scheduler::state::halted, held->status());
}
