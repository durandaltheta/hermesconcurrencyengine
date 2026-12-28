# Unit Tests

Unit tests for the C++ core live in the `hce_ut` CMake target. Tests for the optional C API shim live in the `hcec_ut` target. Both are GoogleTest binaries and are intended to be built and run manually (or by CI).

## Prerequisites
- C++20 compiler (GCC or Clang)
- CMake 3.5+
- Python 3 (only needed by some test helpers / CI)

## Build and Run

Configure and build the tests from the repository root:

```bash
cmake -B build
cmake --build build --target hce_ut --parallel
cmake --build build --target hcec_ut --parallel
```

Run them:

```bash
./build/tst/hce_ut --gtest_color=yes
./build/tst/hcec_ut --gtest_color=yes
```

Useful filters and options:

```bash
./build/tst/hce_ut --gtest_filter="*channel*"
./build/tst/hce_ut --gtest_list_tests
./build/tst/hce_ut --help
```

The same commands work for `hcec_ut`.

## Continuous Integration

The GitHub Actions workflow (`.github/workflows/ci.yml`) already performs the bulk of the validation that the old `validate` script used to attempt:

- Matrix of GCC + Clang × Debug + Release
- Builds and runs both `hce_ut` and `hcec_ut`
- Separate AddressSanitizer job
- Builds and smoke-tests the example programs

A successful CI run on a pull request therefore covers multi-compiler, multi-configuration, and sanitizer checking. Local manual runs of `hce_ut` / `hcec_ut` are sufficient for day-to-day development.

## Notes
- Time-sensitive tests can be controlled with the CMake option `TIME_SENSITIVE_TESTS_ENABLED` (on by default).
- The legacy `./validate` script is no longer actively maintained or recommended. Prefer the CMake targets above and the CI pipeline.
