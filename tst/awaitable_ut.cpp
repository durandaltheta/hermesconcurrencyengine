//SPDX-License-Identifier: Apache-2.0
//Author: Blayne Dennis 
#include <thread>

#include <chrono>
#include <iostream>
#include <iomanip>
#include <cstring>
#include <vector>
#include <algorithm>
#include <cmath>
#include <array>
#include <span>

#include "hce/atomic.hpp"
#include "hce/coroutine.hpp"
#include "hce/awaitable.hpp"

#include <gtest/gtest.h>  
#include "test_helpers.hpp"

// =============================================================================
// Awaitable hot-path comparison tests
// Stress custom awaitables inside hce::co<void> run directly (no schedule).
// Results are averaged over 50 iterations.
// =============================================================================

namespace awaitable_perf {

static constexpr size_t ITERS = 50000;
static constexpr int REPEATS = 50;

template<typename F>
static double time_us(F&& fn) {
    auto start = std::chrono::high_resolution_clock::now();
    fn();
    auto end = std::chrono::high_resolution_clock::now();
    return std::chrono::duration<double, std::micro>(end - start).count();
}

// Always-ready custom awaitable. Every co_await hits on_ready + await_ready.
struct ready_awt :
    hce::awaitable::lockable<hce::spinlock, hce::awt<void>::interface>
{
    ready_awt() :
        hce::awaitable::lockable<hce::spinlock, hce::awt<void>::interface>(
            slk_,
            hce::awaitable::await::policy::defer,
            hce::awaitable::resume::policy::lock)
    {
        this->set_on_destroy(*this);
        this->set_on_ready(&ready_awt::on_ready_impl);
        this->set_on_destroy(*this);
        this->set_on_resume(&ready_awt::on_resume_impl);
    }

    static bool on_ready_impl(void* v) {
        auto self = static_cast<ready_awt*>(v);
        ++self->hits;
        return true;
    }

    static void on_resume_impl(void*, void*) {}

    hce::spinlock slk_;
    int hits = 0;
};

hce::co<void> ready_stress(size_t n) {
    for (size_t i = 0; i < n; ++i) {
        auto* impl = new ready_awt;
        hce::awt<void> awt(impl);
        co_await std::move(awt);
    }
}

} // namespace awaitable_perf

TEST(awaitable_perf, custom_awaitable_ready_path) {
    using namespace awaitable_perf;
    double total = 0;
    for (int r = 0; r < REPEATS; ++r) {
        total += time_us([&] {
            auto co = ready_stress(ITERS);
            while (!co.done()) co.resume();
        });
    }
    double avg = total / REPEATS;
    std::cout << "[perf] custom_awaitable_ready_path: " << avg << " us avg over " << REPEATS
              << " runs of " << ITERS << " co_awaits (" << (avg / ITERS) << " us/op)\n";
}
