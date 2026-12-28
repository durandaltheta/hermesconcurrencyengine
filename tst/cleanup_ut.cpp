//SPDX-License-Identifier: Apache-2.0
//Author: Blayne Dennis 
#include <vector>
#include <cstdlib>
#include <gtest/gtest.h>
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
