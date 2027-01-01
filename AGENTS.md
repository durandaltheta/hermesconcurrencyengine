# AGENTS.md

## Project
C++20 stackless coroutine concurrency engine (HCE). Linux-focused, CMake, MIT. Core is a small library (shared by default) plus headers; optional modules for network, shared memory, and a C API (`hcec`).

## Critical rules (do not violate)
- Coroutines must return `hce::co<T>`, use only `co_await` / `co_return` (no `co_yield`).
- Single stack frame per coroutine — no nested coroutine calls, no lambda captures or functor members inside the body. Pass data as arguments.
- Prefer `std` over external libraries.
- Naming: lowercase_with_underscores, private members end with `_`, globals `g_`, thread_locals `tl_`, macros UPPERCASE. 4-space indent, ~80-char lines.
- Always braces. Use `[[likely]]` on high-throughput paths, `[[unlikely]]` on single-shot paths.
- Do not edit generated or third-party code under `loguru/` unless explicitly asked.

## Awaitables (hce::awt<T> / hce::awaitable)
- `hce::awt<T>` and its base `hce::awaitable` are **move-only** (copy is deleted). They are transient.
- Inside a coroutine you **must** `co_await` an awaitable (or move it into a `co_await`). Destroying an un-awaited `hce::awt<T>` while still inside a coroutine aborts the program.
- Direct `co_await` of a temporary is fine: `co_await some_function_returning_awt();`
- If you store the awaitable in a named variable, you must move it: `co_await std::move(my_awt);`
- Outside a coroutine, converting an `hce::awt<T>` to `T` (or letting it go out of scope) blocks the calling thread until the operation completes.
- Where possible, it is often correct to use an intermediate scheduled coroutine as a shim to glue multiple primitive awaitable operations together rather than implement new types of awaitables.
- See `coroutine.md` and `inc/hce/awaitable.hpp` for the full contract.

## Build & test
```bash
cmake -Bbuild
cmake --build build --parallel hce-core          # core
cmake --build build --parallel hce-module        # optional
cmake --build build --parallel hce-network
cmake --build build --parallel hce-sharedmemory

# Tests (after configure)
cmake --build build --target hce_ut-core --parallel
./build/tst/hce_ut-core --gtest_color=yes
# hcec_ut-core (C API core tests)
cmake --build build --target hcec_ut-core --parallel
./build/tst/hcec_ut-core
```
Key CMake defines (see `building.md`): `HCETHREADPOOLSCHEDULERCOUNT`, `HCELOGLEVEL`, `HCELOGLIMIT`, pool/scheduler resource limits.

## Key types & entry points
- `hce::initialize()` → `hce::lifecycle` (must stay alive)
- `hce::co<T>`, `hce::awt<T>`, `hce::schedule()` / `hce::threadpool::schedule()`
- `hce::chan<T>` (and lockfree / mutex variants)
- `hce::block()`, `hce::yield`
- Sync: `hce::mutex`, `hce::condition_variable`, `hce::latch`, `hce::barrier`, `hce::counting_semaphore`
- Services, modules (`.so`), networking, shared memory

## Documentation files
- `README.md` — high-level overview, rationale, performance, entry points, and pointers to the specialized docs.
- `coroutine.md` — detailed rules for writing HCE coroutines and using move-only `hce::awt<T>` awaitables.
- `building.md` — CMake configuration, compile-time defines, and custom `hce::config` overrides.
- `code_design.md` — coding style, naming, whitespace, and branching attributes.
- `integration.md` — embedding guidance, channel variants, and replacing std synchronization primitives.
- `memory.md` — allocation caching, `hce::allocator`, `hce::pool_allocator`, and related limits.
- `hcec.md` — the optional C API shim (`hcec`) for language interop.
- `logging.md` — loguru integration and the `HCELOGLEVEL` / `HCELOGLIMIT` controls.
- `realtime.md` — using the engine with PREEMPT_RT.
- `synchronization.md` — coroutine-safe mutex, condition variable, latch, barrier, and semaphore.
- `testing.md` — unit-test layout and how to run tests.
- `transmit.md` — networking, shared memory, and data transmission.

## Boundaries
- Prefer small, focused changes. Run the relevant unit tests before claiming done.
- Do not change public API surface or CMake interface without explicit request.
- Logging uses loguru; respect `HCELOGLEVEL` / `HCELOGLIMIT`.
