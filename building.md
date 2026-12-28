# Building the Library
This library can be configured in many different ways using CMake cache variables (passed as `-D` defines) and optionally user-provided `hce::config` function implementations.

## Prerequisites
- C++20 compiler toolchain (e.g. GCC, Clang)
- CMake 3.5 or newer

The library is developed and tested on Linux. It depends only on standard C++ and POSIX facilities, so it should be usable on other POSIX platforms after validation.

## Basic Build
```bash
cmake -B build
cmake --build build --parallel
```

This builds the core library (`hce-core`) and optionally the module, network, and shared-memory libraries depending on what is requested. By default `BUILD_SHARED_LIBS` is `ON`, producing shared libraries. To build static libraries:

```bash
cmake -B build -DBUILD_SHARED_LIBS=OFF
cmake --build build --parallel
```

Key targets:
- `hce-core` — core concurrency engine
- `hce-module` — optional module loading support
- `hce-network` — optional networking (epoll backend)
- `hce-sharedmemory` — optional shared-memory transport
- `hce_ut` — unit tests (in the `tst` subdirectory)

Example:
```bash
cmake --build build --parallel --target hce-core 
cmake --build build --parallel --target hce_ut # if unit tests are desired
./build/tst/hce_ut --gtest_color=yes
```

Include directories needed by user code: `inc/` and `loguru/`.

## Building for Emscripten WASM 
`hce-core` (and `hce_ut-core` unit tests) are supported for browser `WASM`.
Network support (`hce-network` / `hce_ut-network`) is available when targeting Node.js with `-sNODERAWSOCKETS` (real host TCP/UDP sockets). A pure browser environment does not support the network backend.

Install the appropriate backend after `hce::initialize()`:
```cpp
#ifdef __EMSCRIPTEN__
    net.install_backend(
        std::unique_ptr<hce::interface::network::backend>(
            new hce::impl::network::wasm_backend));
#else
    net.install_backend(
        std::unique_ptr<hce::interface::network::backend>(
            new hce::impl::network::epoll_backend));
#endif
```

```
source /your/path/to/installed/emsdk/emsdk_env.sh
emcmake cmake -Bbuild -GNinja -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -DTIME_SENSITIVE_TESTS_ENABLED=OFF
cmake --build build --parallel --target hce-core 
cmake --build build --parallel --target hce_ut-core # core unit tests
cmake --build build --parallel --target hce_ut-network # network unit tests (Node.js)
node build/tst/hce_ut-network.js
```

### Thread creation on WASM
On Emscripten the build uses `-sPROXY_TO_PTHREAD=1` and `-sPTHREAD_POOL_SIZE_STRICT=0` so that Workers can be spawned on demand without a hard pool ceiling. If you need fully synchronous readiness after `pthread_create` on the main browser thread (without PROXY_TO_PTHREAD), enable `-sASYNCIFY` and yield.

All library threads are created via `hce::thread` (see `inc/hce/thread.hpp`), which properly engages with the emscripten runtime requirements so that nothing incorrectly blocks during thread creation.

### Installing emscripten 
Always follow the official documentation, but the following is reasonable for local install.

Install dependencies:
```
sudo apt update && sudo apt install -y git python3
```

Clone and install emsdk:
```
git clone https://github.com/emscripten-core/emsdk.git
cd emsdk
./emsdk install latest
./emsdk activate latest
```

### Running WASM Built Unit Tests 
Run the `hce_ut-core.js` test in `node`:
```
node build/tst/hce_ut-core.js
```

## Default Configuration Defines
All of the following can be overridden at configure time with `cmake -DNAME=value -B build`. They become compile-time macros for the library targets. Defaults shown are those supplied by the top-level `CMakeLists.txt`.

### Memory / Allocation
- `HCEPOOLALLOCATORDEFAULTBLOCKLIMIT` (default `64`): Default reusable block limit for `hce::pool_allocator<T>` instances used throughout the framework. Higher values can improve throughput when many short-lived objects of the same type are allocated, at the cost of holding more memory.

### Scheduler Coroutine Resource Limits
These control how many coroutine handles (and related internal resources) a scheduler will keep cached for reuse.
- `HCEREUSABLECOROUTINEHANDLEDEFAULTSCHEDULERLIMIT` (default `256`): Fallback limit used when a more specific one is not set.
- `HCEREUSABLECOROUTINEHANDLEGLOBALSCHEDULERLIMIT` (default `512`): Limit for the process-wide global scheduler (`hce::scheduler::global()`).
- `HCEREUSABLECOROUTINEHANDLETHREADPOOLLIMIT` (default `256`): Limit for the additional schedulers managed by the thread pool.

See [memory.md](memory.md) for the overall allocation strategy.

### Blocking Worker Cache
- `HCEREUSABLEBLOCKWORKERCACHESIZE` (default `1`): Number of block-worker threads the framework keeps cached after `hce::block()` (and related) calls complete. Reuse avoids repeated thread-creation system calls. Increase when the application issues many blocking calls.

### Thread Pool
- `HCETHREADPOOLSCHEDULERCOUNT` (default `0`): Number of scheduler threads in the process-wide thread pool.
  - `0` — framework decides (attempts to match `std::thread::hardware_concurrency()`, minimum 1).
  - `1` — only the global scheduler thread is used (no additional parallelism).
  - `>1` — global scheduler plus `count-1` additional worker schedulers.

The first scheduler (index 0) is always the global scheduler. The value can also be overridden at runtime via the `hce::lifecycle::config` object passed to `hce::initialize()`.

Thread-pool balancing algorithm parameters (advanced; normally left at defaults):
- `HCETHREADPOOLDEFAULTALGORITHMAUDITSCHEDULEINTERVAL` (default `128`)
- `HCETHREADPOOLDEFAULTALGORITHMAUDITMILLISECONDINTERVAL` (default `50`)
- `HCETHREADPOOLDEFAULTALGORITHMAUDITDISAGREEMENTDEADBANDTHRESHOLD` (default `5`)
- `HCETHREADPOOLDEFAULTALGORITHMAUDITDISAGREEMENTTHRESHOLD` (default `10`)
- `HCETHREADPOOLDEFAULTALGORITHMAUDITDISAGREEMENTMAX` (default `15`)

### Scheduler Thread Attributes
- `HCEDEFAULTSCHEDULERTHREADPRIORITY` (default `0`)
- `HCEDEFAULTSCHEDULERTHREADPOLICY` (default `SCHED_OTHER`)

### Timer Service
- `HCETIMERTHREADPRIORITY` (default `0`)
- `HCETIMERTHREADPOLICY` (default `SCHED_OTHER`)
- `HCETIMERBUSYWAITMICROSECONDTHRESHOLD` (default `5000`)
- `HCETIMEREARLYWAKEUPMICROSECONDTHRESHOLD` (default `10000`)
- `HCETIMEREARLYWAKEUPMICROSECONDLONGTHRESHOLD` (default `100000`)

### Logging
- `HCELOGLEVEL` (default `-1`): Default runtime verbosity for threads. See [logging.md](logging.md).
- `HCELOGLIMIT` (default `-1`): Compile-time filter that elides log statements whose verbosity exceeds the limit. Affects both the library and user code that includes the logging headers. See [logging.md](logging.md).

## User-Code Compilation Defines
User translation units that include HCE headers may also need:
- `HCELOGLIMIT` — to control which log statements are compiled into user code.

Example:
```bash
g++ -std=c++20 -DHCELOGLIMIT=4 my_code.cpp -Iinc -Iloguru -lhce-core
```

## Custom Configuration
Default implementations of several `hce::config::` functions live in `src/config.cpp`. Users may override them by providing their own definitions and linking them before the library (or by replacing the object file). When doing so, be aware that the compile-time defines listed above are used by the default implementations; custom implementations are responsible for interpreting those values (or ignoring them) as appropriate.

`HCELOGLIMIT` is the exception: it is a pure compile-time filter and is not consumed by the runtime config functions.
