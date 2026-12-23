// SPDX-License-Identifier: MIT
// Author: Blayne Dennis
// C API shim implementation for Hermes Concurrency Engine

#include <filesystem>

#include "hcec/hcec-core.h"
#include "hcec/hcec-detail.hpp"
#include "hce/module.hpp"

using namespace hce::detail;

extern "C" {

// ---------------------------------------------------------------------------
// Modules
// ---------------------------------------------------------------------------

hce_awt_t hce_module_import(const char* path, void* context) {
    clear_tl_error();
    if (!path || path[0] == '\0') {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_module_import: null or empty path");
        return nullptr;
    }
    try {
        std::filesystem::path p(path);
        // Guard against missing explicit paths so hce::module::import() does not
        // terminate the process on dlopen() failure. Bare filenames (without
        // directory components) are still passed through for LD_LIBRARY_PATH.
        if (p.is_absolute() || p.has_parent_path()) {
            std::error_code ec;
            if (!std::filesystem::exists(p, ec)) {
                int sc = ec ? ec.value() : ENOENT;
                std::string msg = ec ? ec.message() : ("module not found: " + p.string());
                set_tl_error(HCE_ERR_SYSTEM, sc, std::move(msg));
                return nullptr;
            }
        }
        return wrap(hce::module::import(std::move(p), context));
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_module_import");
        return nullptr;
    }
}

} // extern "C"
