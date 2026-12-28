#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis

/**
 @file thread.hpp
 @brief hce::thread — a std::thread-compatible wrapper that ensures correct
        pthread creation on Emscripten/WASM.

 On native platforms this is a thin, zero-overhead wrapper around std::thread.
 On Emscripten, Web Workers are created asynchronously. Creating a thread and
 then immediately blocking on the main browser thread can deadlock if the
 Worker has not yet started.

 This class:
 - Uses std::thread (pthread_create) under the hood.
 - After creation, if on the main browser thread, processes queued calls so
   that any pending worker spawn messages can be handled. Full synchronous
   readiness on the main thread still requires either:
     * -sPROXY_TO_PTHREAD=1 (recommended; already set for WASM builds), or
     * -sASYNCIFY and an explicit yield (see building.md).
 - Provides the same API as std::thread.

 All thread creation in the HCE library goes through this type so that WASM
 and native paths share a single creation policy.
 */

#include <thread>
#include <utility>
#include <functional>
#include <type_traits>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <emscripten/threading.h>
#endif

namespace hce {

struct thread {
    using id = std::thread::id;
    using native_handle_type = std::thread::native_handle_type;

    thread() noexcept = default;

    thread(thread&& other) noexcept : thr_(std::move(other.thr_)) {}

    template <class F, class... Args,
              class = std::enable_if_t<!std::is_same_v<std::decay_t<F>, thread>>>
    explicit thread(F&& f, Args&&... args)
        : thr_(std::forward<F>(f), std::forward<Args>(args)...)
    {
#ifdef __EMSCRIPTEN__
        // Best-effort: give the main browser thread a chance to process the
        // worker spawn that pthread_create just queued. With PROXY_TO_PTHREAD
        // most creates happen off the main thread and this is a no-op.
        if (emscripten_is_main_browser_thread()) {
            emscripten_main_thread_process_queued_calls();
        }
#endif
    }

    thread& operator=(thread&& other) noexcept {
        if (joinable()) {
            std::terminate();
        }
        thr_ = std::move(other.thr_);
        return *this;
    }

    ~thread() {
        if (joinable()) {
            std::terminate();
        }
    }

    void join() { thr_.join(); }
    void detach() { thr_.detach(); }
    bool joinable() const noexcept { return thr_.joinable(); }
    id get_id() const noexcept { return thr_.get_id(); }
    native_handle_type native_handle() { return thr_.native_handle(); }

    static unsigned int hardware_concurrency() noexcept {
        return std::thread::hardware_concurrency();
    }

    void swap(thread& other) noexcept { thr_.swap(other.thr_); }

private:
    std::thread thr_;
};

inline void swap(thread& a, thread& b) noexcept { a.swap(b); }

} // namespace hce
