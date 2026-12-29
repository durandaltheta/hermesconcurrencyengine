# Unit Tests

Unit tests are split into isolated binaries by component so that each area can be built and run independently. This keeps the test surface clear and allows subsets (for example WASM-safe core and network tests) to be exercised without pulling in unrelated components.

## C++ (hce) unit tests

| Target | What it covers |
|--------|----------------|
| `hce_ut-core` | Core concurrency primitives (lifecycle, coroutines, channels, synchronization, timers, …) |
| `hce_ut-network` | Network (epoll / WASM) backend and socket tests |
| `hce_ut-module` | Dynamic module loading tests |
| `hce_ut-sharedmemory` | Shared-memory IPC tests (and the extended POD comparison suite) |

## C API (hcec) unit tests

| Target | What it covers |
|--------|----------------|
| `hcec_ut-core` | Core C API (schedule, join, channels, timers, scopes, …) |
| `hcec_ut-network` | Network C API |
| `hcec_ut-module` | Module import C API (invalid-argument and basic error cases) |
| `hcec_ut-sharedmemory` | Shared-memory IPC C API |

All `hce_ut-*` binaries are GoogleTest executables. The `hcec_ut-*` binaries use a lightweight CHECK-based runner.

## Prerequisites

- C++20 compiler (GCC or Clang)
- CMake 3.5+
- Python 3 (only needed by some test helpers / CI)

## Build and Run

Configure from the repository root:

```bash
cmake -B build
```

Build and run any isolated binary:

```bash
cmake --build build --target hce_ut-core --parallel
./build/tst/hce_ut-core --gtest_color=yes

cmake --build build --target hcec_ut-network --parallel
./build/tst/hcec_ut-network
```

The same pattern works for every target listed above.

Useful GoogleTest filters (hce_ut-* only):

```bash
./build/tst/hce_ut-core --gtest_filter="*channel*"
./build/tst/hce_ut-core --gtest_list_tests
```

## Continuous Integration

The GitHub Actions workflow (`.github/workflows/ci.yml`) builds and runs every isolated binary across a GCC + Clang × Debug + Release matrix, plus an AddressSanitizer job. A WASM job builds and runs the browser-safe `hce_ut-core` and `hce_ut-network` targets under Node.

## Notes

- Time-sensitive tests can be controlled with the CMake option `TIME_SENSITIVE_TESTS_ENABLED` (on by default).
- The legacy `./validate` script is no longer actively maintained. Prefer the CMake targets above and the CI pipeline.
- The previous combined `hce_ut` / `hcec_ut` binaries have been removed in favor of the isolated targets.
