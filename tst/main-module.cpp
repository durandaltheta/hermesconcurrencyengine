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

    GTEST_FLAG_SET(fail_fast, true);

    auto cfg = hce::lifecycle::config{};
    cfg.tp.count = 0;

    auto lifecycle = hce::initialize(cfg);

    hce::service<hce::network>::get().install_backend(
        std::unique_ptr<hce::interface::network::backend>(
            new hce::impl::network::epoll_backend));

    test::module::interface i;
    g_test_module_intf_ = &i;

    return RUN_ALL_TESTS();
}
