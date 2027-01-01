#include <gtest/gtest.h>

#include "hce/core.hpp"
#include "hce/network.hpp"
#include "hce/network/epoll_backend.hpp"

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);

    GTEST_FLAG_SET(fail_fast, true);

    auto cfg = hce::lifecycle::config{};
    cfg.tp.count = 0;
    cfg.blk.reusable_block_worker_cache_size = 4;

    auto lifecycle = hce::initialize(cfg);

    hce::service<hce::network>::get().install_backend(
        std::unique_ptr<hce::interface::network::backend>(
            new hce::impl::network::epoll_backend));

    return RUN_ALL_TESTS();
}
