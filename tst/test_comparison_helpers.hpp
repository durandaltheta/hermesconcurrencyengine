#pragma once
#include <string>
#include <vector>
#include <thread>
#include <chrono>
#include <iostream>
#include <iomanip>
#include <cstring>
#include <algorithm>
#include <cmath>
#include <array>
#include <span>

#include "hce/atomic.hpp"
#include "hce/list.hpp"
#include "hce/core.hpp"
#include "hce/channel.hpp"
#include "hce/threadpool.hpp"

namespace test {

void print_hardware_concurrency();

template <typename T>
std::string key_value_str(std::string key, std::string value)
{
    return std::move(key) + std::string("[") + std::move(value) + std::string("]");
}

template <typename T>
std::string key_value_str(std::string key, T value)
{
    return std::move(key) + std::string("[") + std::to_string(std::move(value)) + std::string("]");
}

template <typename F, typename... As>
void launch_core_multiplier_op(F&& f, size_t multiplier, As&&... as)
{
    size_t core_count = std::thread::hardware_concurrency();
    size_t concurrent_count = multiplier * core_count;

    std::cout << key_value_str("core count", core_count) 
              << ", " 
              << key_value_str("concurrent operation count", concurrent_count) 
              << std::endl;

    f(concurrent_count, std::forward<As>(as)...);
}

template <typename LOCK>
void system_thread_simple_communication_op(
        std::uint64_t thread_total, 
        std::uint64_t recv_total)
{
    struct ops {
        static inline void com0(
                hce::chan<int> ch0,
                hce::chan<int> ch1,
                std::uint64_t recv_total) {
            std::thread thd(ops::com1,ch0,ch1,recv_total);
            int message;

            for(size_t recv=0; recv<recv_total; ++recv) {
                ch0.send(recv);
                ch1.recv(message);
            }

            thd.join();
        }

        static inline void com1(
                hce::chan<int> ch0,
                hce::chan<int> ch1,
                std::uint64_t recv_total) {
            int message;

            for(size_t recv=0; recv<recv_total; ++recv) {
                ch0.recv(message);
                ch1.send(recv);
            }
        }
    };

    std::uint64_t repeat = thread_total/2;
    std::vector<std::thread> thds;
    thds.reserve(repeat);

    for(std::uint64_t c=0; c<repeat; ++c) {
        hce::chan<int> ch0, ch1;
        ch0.construct<LOCK>(0);
        ch1.construct<LOCK>(0);
        thds.push_back(std::thread(ops::com0,ch0,ch1,recv_total));
    }

    while(thds.size()) {
        thds.back().join();
        thds.pop_back();
    }
}

template <typename LOCK>
void concurrent_simple_communication_op(
        std::uint64_t thread_total, 
        std::uint64_t recv_total)
{
    struct ops {
        static hce::co<void> launcher(std::uint64_t thread_total, std::uint64_t recv_total)  {
            std::uint64_t repeat = thread_total/2;
            std::vector<hce::awt<void>> awts;
            awts.reserve(repeat);

            for(std::uint64_t c=0; c<repeat; ++c) {
                hce::chan<int> ch0, ch1;
                ch0.construct<LOCK>(0);
                ch1.construct<LOCK>(0);
                awts.push_back(hce::threadpool::schedule(ops::com0(ch0,ch1,recv_total)));
            }

            while(awts.size()) {
                co_await std::move(awts.back());
                awts.pop_back();
            }
        }

        static inline hce::co<void> com0(
                hce::chan<int> ch0,
                hce::chan<int> ch1,
                std::uint64_t recv_total) {
            auto awt = hce::schedule(ops::com1(ch0,ch1,recv_total));
            int message;

            for(size_t recv=0; recv<recv_total; ++recv) {
                co_await ch0.send(recv);
                co_await ch1.recv(message);
            }

            co_await std::move(awt);
        }

        static inline hce::co<void> com1(
                hce::chan<int> ch0,
                hce::chan<int> ch1,
                std::uint64_t recv_total) {
            int message;

            for(size_t recv=0; recv<recv_total; ++recv) {
                co_await ch0.recv(message);
                co_await ch1.send(recv);
            }
        }
    };

    hce::schedule(ops::launcher(thread_total, recv_total));
}

}
