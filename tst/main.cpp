#include <gtest/gtest.h>

#include "hce/core.hpp"
#include "hce/network.hpp"
#include "hce/network/epoll_backend.hpp"
#include "test_module_helpers.hpp"

test::module::interface* g_test_module_intf_ = nullptr;

test::module::interface& test::module::interface::global() {
    return *g_test_module_intf_;
}

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);

    // Enable fail-fast
    GTEST_FLAG_SET(fail_fast, true);

    auto cfg = hce::lifecycle::config{};
    cfg.tp.count = 0; // get "core count" threads.

    // initialize and manage hce framework memory
    auto lifecycle = hce::initialize(cfg);

    // install a network backend
    hce::service<hce::network>::get().install_backend(
        std::unique_ptr<hce::interface::network::backend>(
            new hce::impl::network::epoll_backend));

    // initialize further RAII
    test::module::interface i;
    g_test_module_intf_ = &i;
    return RUN_ALL_TESTS();
}
