// SPDX-License-Identifier: MIT
// Author: Blayne Dennis
// Isolated module unit tests for the hcec C API.

#include "hcec/hcec-core.h"
#include "hcec/hcec-module.h"
#include <hce/core.hpp>
#include <hce/lifecycle.hpp>

#include <cstdio>
#include <cstdlib>

#define CHECK(expr)                                                           \
    do {                                                                      \
        if (!(expr)) {                                                        \
            std::fprintf(stderr, "CHECK FAILED at %s:%d: %s\n",              \
                         __FILE__, __LINE__, #expr);                          \
            std::abort();                                                     \
        }                                                                     \
    } while (0)

int main() {
    std::puts("=== hcec_ut-module ===");
    auto lifecycle = hce::initialize();
    CHECK(lifecycle);

    // Invalid argument checks for module import
    CHECK(hce_module_import(nullptr, nullptr) == nullptr);
    CHECK(hce_last_error() != HCE_OK);
    hce_clear_error();

    CHECK(hce_module_import("", nullptr) == nullptr);
    CHECK(hce_last_error() != HCE_OK);
    hce_clear_error();

    CHECK(hce_module_import("/nonexistent/hce_test_module.so", nullptr) == nullptr);
    CHECK(hce_last_error() != HCE_OK);

    std::puts("=== all module tests passed ===");
    return 0;
}
