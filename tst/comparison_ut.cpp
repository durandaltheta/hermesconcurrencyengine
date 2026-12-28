//SPDX-License-Identifier: Apache-2.0
//Author: Blayne Dennis 
#include <gtest/gtest.h>  
#include "test_helpers.hpp"
#include "test_comparison_helpers.hpp"

//------------------------------------------------------------------------------
// hce::lockfree 

// coroutine 

TEST(comparison_concurrent_simple_communication_over_lockfree_channel, 1x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<hce::lockfree>, 1, 10000);
}

TEST(comparison_concurrent_simple_communication_over_lockfree_channel, 2x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<hce::lockfree>, 2, 10000);
}

TEST(comparison_concurrent_simple_communication_over_lockfree_channel, 4x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<hce::lockfree>, 4, 10000);
}

TEST(comparison_concurrent_simple_communication_over_lockfree_channel, 8x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<hce::lockfree>, 8, 10000);
}

TEST(comparison_concurrent_simple_communication_over_lockfree_channel, 16x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<hce::lockfree>, 16, 10000);
}

//------------------------------------------------------------------------------
// hce::spinlock 

// coroutine

TEST(comparison_concurrent_simple_communication_over_spinlock_channel, 1x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<hce::spinlock>, 1, 10000);
}

TEST(comparison_concurrent_simple_communication_over_spinlock_channel, 2x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<hce::spinlock>, 2, 10000);
}

TEST(comparison_concurrent_simple_communication_over_spinlock_channel, 4x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<hce::spinlock>, 4, 10000);
}

TEST(comparison_concurrent_simple_communication_over_spinlock_channel, 8x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<hce::spinlock>, 8, 10000);
}

TEST(comparison_concurrent_simple_communication_over_spinlock_channel, 16x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<hce::spinlock>, 16, 10000);
}

// thread

TEST(comparison_system_thread_simple_communication_over_spinlock_channel, 1x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::system_thread_simple_communication_op<hce::spinlock>, 1, 10000);
}

TEST(comparison_system_thread_simple_communication_over_spinlock_channel, 2x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::system_thread_simple_communication_op<hce::spinlock>, 2, 10000);
}

TEST(comparison_system_thread_simple_communication_over_spinlock_channel, 4x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::system_thread_simple_communication_op<hce::spinlock>, 4, 10000);
}

TEST(comparison_system_thread_simple_communication_over_spinlock_channel, 8x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::system_thread_simple_communication_op<hce::spinlock>, 8, 10000);
}

TEST(comparison_system_thread_simple_communication_over_spinlock_channel, 16x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::system_thread_simple_communication_op<hce::spinlock>, 16, 10000);
}

//------------------------------------------------------------------------------
// std::mutex

// coroutine 

TEST(comparison_concurrent_simple_communication_over_mutex_channel, 1x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<std::mutex>, 1, 10000);
}

TEST(comparison_concurrent_simple_communication_over_mutex_channel, 2x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<std::mutex>, 2, 10000);
}

TEST(comparison_concurrent_simple_communication_over_mutex_channel, 4x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<std::mutex>, 4, 10000);
}

TEST(comparison_concurrent_simple_communication_over_mutex_channel, 8x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<std::mutex>, 8, 10000);
}

TEST(comparison_concurrent_simple_communication_over_mutex_channel, 16x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::concurrent_simple_communication_op<std::mutex>, 16, 10000);
}

// system thread

TEST(comparison_system_thread_simple_communication_over_mutex_channel, 1x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::system_thread_simple_communication_op<std::mutex>, 1, 10000);
}

TEST(comparison_system_thread_simple_communication_over_mutex_channel, 2x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::system_thread_simple_communication_op<std::mutex>, 2, 10000);
}

TEST(comparison_system_thread_simple_communication_over_mutex_channel, 4x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::system_thread_simple_communication_op<std::mutex>, 4, 10000);
}

TEST(comparison_system_thread_simple_communication_over_mutex_channel, 8x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::system_thread_simple_communication_op<std::mutex>, 8, 10000);
}

TEST(comparison_system_thread_simple_communication_over_mutex_channel, 16x_core_count_coroutines_communicating_in_pairs_10000_msgs_sent_per_coroutine) {
    test::launch_core_multiplier_op(test::system_thread_simple_communication_op<std::mutex>, 16, 10000);
}
