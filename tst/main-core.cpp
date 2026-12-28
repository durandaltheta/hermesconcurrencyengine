#include <gtest/gtest.h>

#include "hce/core.hpp"

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);

    // Enable fail-fast
    GTEST_FLAG_SET(fail_fast, true);

    auto cfg = hce::lifecycle::config{};
    // keep default threadpool count (0 = auto)

    // initialize and manage hce framework memory
    auto lifecycle = hce::initialize(cfg);

    // Note: network service is always present via lifecycle.
    // No backend is installed here; core tests do not exercise networking.
    // A shim backend can be installed by the host if needed.

    return RUN_ALL_TESTS();
}
