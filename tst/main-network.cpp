#include <gtest/gtest.h>

#include "hce/core.hpp"
#include "hce/network.hpp"

#ifdef __EMSCRIPTEN__
#include "hce/network/wasm_backend.hpp"
#else
#include "hce/network/epoll_backend.hpp"
#endif

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);

    // Enable fail-fast
    GTEST_FLAG_SET(fail_fast, true);

    auto cfg = hce::lifecycle::config{};
    cfg.tp.count = 0;

    auto lifecycle = hce::initialize(cfg);

#ifdef __EMSCRIPTEN__
    hce::service<hce::network>::get().install_backend(
        std::unique_ptr<hce::interface::network::backend>(
            new hce::impl::network::wasm_backend));
#else
    hce::service<hce::network>::get().install_backend(
        std::unique_ptr<hce::interface::network::backend>(
            new hce::impl::network::epoll_backend));
#endif

    return RUN_ALL_TESTS();
}
