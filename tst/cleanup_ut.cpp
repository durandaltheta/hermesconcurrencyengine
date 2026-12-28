//SPDX-License-Identifier: Apache-2.0
//Author: Blayne Dennis 
#include <vector>
#include <cstdlib>
#include <gtest/gtest.h>
#include <chrono>
#include <iostream>
#include <atomic>
#include "hce/cleanup.hpp"

namespace {

struct test_cleanup : hce::cleanup {
    std::vector<void*> allocated;

    void* cleanup_alloc(size_t n) override {
        void* p = std::malloc(n);
        allocated.push_back(p);
        return p;
    }

    void cleanup_dealloc(void* p) override {
        auto it = std::find(allocated.begin(), allocated.end(), p);
        if (it != allocated.end())
            allocated.erase(it);
        std::free(p);
    }

    ~test_cleanup() override { clean(); }
};

static int call_count = 0;
static int last_arg = 0;
static void* last_self = nullptr;

void op_inc(hce::cleanup::data& d) {
    ++call_count;
    last_arg = *static_cast<int*>(d.install);
    last_self = d.self;
}

void op_record(hce::cleanup::data& d) {
    auto* vec = static_cast<std::vector<int>*>(d.install);
    vec->push_back(call_count);
    ++call_count;
}

static volatile int g_counter = 0;
static void op_noop(hce::cleanup::data&) { g_counter += 1; }

} // namespace

TEST(cleanup, empty_clean) {
    test_cleanup c;
    EXPECT_EQ(0u, c.allocated.size());
    c.clean();
    EXPECT_EQ(0u, c.allocated.size());
}

TEST(cleanup, single_embedded_no_alloc) {
    test_cleanup c;
    int arg = 42;
    call_count = 0;

    c.install(op_inc, &arg);
    EXPECT_EQ(0u, c.allocated.size());  // used embedded node

    c.clean();
    EXPECT_EQ(1, call_count);
    EXPECT_EQ(42, last_arg);
    EXPECT_EQ(&c, last_self);
    EXPECT_EQ(0u, c.allocated.size());
}

TEST(cleanup, multiple_filo_order) {
    test_cleanup c;
    std::vector<int> order;
    call_count = 0;

    c.install(op_record, &order);
    c.install(op_record, &order);
    c.install(op_record, &order);

    // 3 installs: 1 embedded + 2 allocated
    EXPECT_EQ(2u, c.allocated.size());

    c.clean();
    // FILO: last installed runs first
    EXPECT_EQ(3u, order.size());
    EXPECT_EQ(0, order[0]);
    EXPECT_EQ(1, order[1]);
    EXPECT_EQ(2, order[2]);
    EXPECT_EQ(0u, c.allocated.size());
}

TEST(cleanup, uninstall_embedded) {
    test_cleanup c;
    int arg = 7;
    call_count = 0;

    auto k = c.install(op_inc, &arg);
    EXPECT_EQ(0u, c.allocated.size());

    c.uninstall(k);
    c.clean();
    EXPECT_EQ(0, call_count);
    EXPECT_EQ(0u, c.allocated.size());

    // can reuse embedded after uninstall
    c.install(op_inc, &arg);
    EXPECT_EQ(0u, c.allocated.size());
    c.clean();
    EXPECT_EQ(1, call_count);
}

TEST(cleanup, uninstall_allocated) {
    test_cleanup c;
    int a = 1, b = 2;
    call_count = 0;

    c.install(op_inc, &a);  // embedded
    auto k2 = c.install(op_inc, &b);  // allocated
    EXPECT_EQ(1u, c.allocated.size());

    c.uninstall(k2);
    EXPECT_EQ(0u, c.allocated.size());

    c.clean();
    EXPECT_EQ(1, call_count);
    EXPECT_EQ(1, last_arg);  // only the embedded one ran
}

TEST(cleanup, uninstall_middle) {
    test_cleanup c;
    int a = 1, b = 2, d = 3;
    call_count = 0;

    c.install(op_inc, &a);
    auto k2 = c.install(op_inc, &b);
    c.install(op_inc, &d);
    EXPECT_EQ(2u, c.allocated.size());

    c.uninstall(k2);
    EXPECT_EQ(1u, c.allocated.size());

    c.clean();
    // k3 then k1 (k2 removed)
    EXPECT_EQ(2, call_count);
    EXPECT_EQ(1, last_arg);  // last one that ran is k1
}

TEST(cleanup, reuse_embedded_after_clean) {
    test_cleanup c;
    int arg = 99;
    call_count = 0;

    c.install(op_inc, &arg);
    c.clean();
    EXPECT_EQ(1, call_count);

    call_count = 0;
    c.install(op_inc, &arg);
    EXPECT_EQ(0u, c.allocated.size());
    c.clean();
    EXPECT_EQ(1, call_count);
}

TEST(cleanup, many_installs_and_uninstalls) {
    test_cleanup c;
    std::vector<hce::cleanup::key> keys;
    std::vector<int> args(10);
    for (int i = 0; i < 10; ++i) args[i] = i;

    for (int i = 0; i < 10; ++i)
        keys.push_back(c.install(op_inc, &args[i]));

    EXPECT_EQ(9u, c.allocated.size());  // 1 embedded + 9 allocated

    // uninstall every other
    for (int i = 0; i < 10; i += 2)
        c.uninstall(keys[i]);

    EXPECT_EQ(5u, c.allocated.size());

    call_count = 0;
    c.clean();
    EXPECT_EQ(5, call_count);
    EXPECT_EQ(0u, c.allocated.size());
}

// =============================================================================
// Aggressive performance tests
// Each scenario is timed 50 times and the average is reported.
// =============================================================================

static constexpr size_t ITERS = 200000;   // per timing run
static constexpr int REPEATS = 50;

template<typename F>
static double time_us(F&& fn) {
    auto start = std::chrono::high_resolution_clock::now();
    fn();
    auto end = std::chrono::high_resolution_clock::now();
    return std::chrono::duration<double, std::micro>(end - start).count();
}

TEST(cleanup_perf, single_install_clean) {
    double total = 0;
    for (int r = 0; r < REPEATS; ++r) {
        test_cleanup c;
        int dummy = 0;
        total += time_us([&] {
            for (size_t i = 0; i < ITERS; ++i) {
                c.install(op_noop, &dummy);
                c.clean();
            }
        });
    }
    double avg = total / REPEATS;
    std::cout << "[perf] single_install_clean: " << avg << " us avg over " << REPEATS
              << " runs of " << ITERS << " cycles (" << (avg / ITERS) << " us/op)\n";
    EXPECT_GT(g_counter, 0);
}

TEST(cleanup_perf, single_install_uninstall) {
    double total = 0;
    for (int r = 0; r < REPEATS; ++r) {
        test_cleanup c;
        int dummy = 0;
        total += time_us([&] {
            for (size_t i = 0; i < ITERS; ++i) {
                auto k = c.install(op_noop, &dummy);
                c.uninstall(k);
            }
        });
    }
    double avg = total / REPEATS;
    std::cout << "[perf] single_install_uninstall: " << avg << " us avg over " << REPEATS
              << " runs of " << ITERS << " cycles (" << (avg / ITERS) << " us/op)\n";
}

TEST(cleanup_perf, two_install_clean) {
    double total = 0;
    size_t cycles = ITERS / 2;
    for (int r = 0; r < REPEATS; ++r) {
        test_cleanup c;
        int dummy = 0;
        total += time_us([&] {
            for (size_t i = 0; i < cycles; ++i) {
                c.install(op_noop, &dummy);
                c.install(op_noop, &dummy);
                c.clean();
            }
        });
    }
    double avg = total / REPEATS;
    std::cout << "[perf] two_install_clean: " << avg << " us avg over " << REPEATS
              << " runs of " << cycles << " cycles (" << (avg / cycles) << " us/op)\n";
}

TEST(cleanup_perf, ten_install_clean) {
    double total = 0;
    constexpr size_t N = 10;
    size_t cycles = ITERS / 10;
    for (int r = 0; r < REPEATS; ++r) {
        test_cleanup c;
        int dummy = 0;
        total += time_us([&] {
            for (size_t i = 0; i < cycles; ++i) {
                for (size_t j = 0; j < N; ++j)
                    c.install(op_noop, &dummy);
                c.clean();
            }
        });
    }
    double avg = total / REPEATS;
    std::cout << "[perf] ten_install_clean: " << avg << " us avg over " << REPEATS
              << " runs of " << cycles << " cycles (" << (avg / cycles) << " us/op)\n";
}

TEST(cleanup_perf, mixed_install_uninstall_clean) {
    double total = 0;
    size_t cycles = ITERS / 4;
    for (int r = 0; r < REPEATS; ++r) {
        test_cleanup c;
        int dummy = 0;
        std::vector<hce::cleanup::key> keys;
        keys.reserve(8);
        total += time_us([&] {
            for (size_t i = 0; i < cycles; ++i) {
                keys.clear();
                for (int j = 0; j < 4; ++j)
                    keys.push_back(c.install(op_noop, &dummy));
                c.uninstall(keys[1]);
                c.uninstall(keys[3]);
                c.clean();
            }
        });
    }
    double avg = total / REPEATS;
    std::cout << "[perf] mixed_install_uninstall_clean: " << avg << " us avg over " << REPEATS
              << " runs of " << cycles << " cycles (" << (avg / cycles) << " us/op)\n";
}

TEST(cleanup_perf, reuse_embedded_heavy) {
    double total = 0;
    for (int r = 0; r < REPEATS; ++r) {
        test_cleanup c;
        int dummy = 0;
        total += time_us([&] {
            for (size_t i = 0; i < ITERS; ++i) {
                auto k = c.install(op_noop, &dummy);
                c.uninstall(k);
                c.install(op_noop, &dummy);
                c.clean();
            }
        });
    }
    double avg = total / REPEATS;
    std::cout << "[perf] reuse_embedded_heavy: " << avg << " us avg over " << REPEATS
              << " runs of " << ITERS << " cycles (" << (avg / ITERS) << " us/op)\n";
}

TEST(cleanup_perf, deep_list_uninstall) {
    double total = 0;
    constexpr size_t DEPTH = 32;
    constexpr size_t CYCLES = 2000;
    for (int r = 0; r < REPEATS; ++r) {
        test_cleanup c;
        int dummy = 0;
        total += time_us([&] {
            for (size_t i = 0; i < CYCLES; ++i) {
                std::vector<hce::cleanup::key> keys;
                keys.reserve(DEPTH);
                for (size_t j = 0; j < DEPTH; ++j)
                    keys.push_back(c.install(op_noop, &dummy));
                c.uninstall(keys.back());
                c.uninstall(keys[DEPTH/2]);
                c.clean();
            }
        });
    }
    double avg = total / REPEATS;
    std::cout << "[perf] deep_list_uninstall: " << avg << " us avg over " << REPEATS
              << " runs of " << CYCLES << " cycles (" << (avg / CYCLES) << " us/op)\n";
}
