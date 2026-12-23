# Hermes Concurrency Engine
C++20 Stackless Coroutine Concurrency Engine 

## Documentation
[Visit the doxygen documentation](https://durandaltheta.github.io/hermesconcurrencyengine/)

## Rationale
`c++20` coroutines are an extremely powerful and efficient mechanism for writing concurrent code. They are also one of the most difficult parts of the language to use correctly.

This framework is designed to make using `c++20` coroutines in real code much easier and to make integration into existing codebases simple. 

### Example
A simple example where a coroutine is constructed, scheduled, and communicated with asynchronously. 

[example_001 source](ex/src/example_001.cpp)
```cpp
#include <iostream>
#include <hce/core.hpp>
#include <hce/channel.hpp>

hce::co<void> my_coroutine(hce::chan<int> ch) {
    int i;

    while(co_await ch.recv(i)) {
        std::cout << "received: " << i << std::endl;
    }
}

int main() {
    std::unique_ptr<hce::lifecycle> lf = hce::initialize();
    hce::chan<int> ch = hce::chan<int>::make();
    hce::schedule(my_coroutine(ch));
    ch.send(1);
    ch.send(2);
    ch.send(3);
    ch.close();
    return 0;
}
```

Usage and output (after building with `make hce_ex`):
```
$ ./ex/example_001
received: 1
received: 2
received: 3
$
```

## Performance 
Coroutines are very, very fast. Here's a comparison of POD (plain old data) transfer comparisons taken from a run of this project's unit tests between coroutines, system threads, shared memory and tcp/ip:
```
$ ./build/tst/hce_ut --gtest_filter="*pod*"
Note: Google Test filter = *pod*
[==========] Running 3 tests from 1 test suite.
[----------] Global test environment set-up.
[----------] 3 tests from comparison_pod_suite
[ RUN      ] comparison_pod_suite.round_trip_performance_gap
Starting coroutine bench...
Coroutine done: 1140.97 us
Starting system thread bench...
System thread done: 20172 us
Starting shared memory bench...
Shared Memory done: 118520 us
Starting TCP bench...
TCP/IP done: 35223.3 us

=== POD Round-Trip Comparison (lower is better) ===
Mechanism            Time (us)  Avg lat (us)      Msgs/s     Rel
----------------------------------------------------------------
Coroutines              1141.0           1.1     1752899   1.00x ##########
System Threads        20172.03         20.17       99147  17.68x ########################################
Shared Memory        118519.52        118.52       16874 103.88x ########################################
TCP/IP                35223.27         35.22       56780  30.87x ########################################
----------------------------------------------------------------
Bars scaled so ~4x the fastest fills the bar.
Round-trips: 1000  (each round-trip = send + receive of one PodMessage)

[       OK ] comparison_pod_suite.round_trip_performance_gap (178 ms)
[ RUN      ] comparison_pod_suite.large_payload_performance_gap
Starting large coroutine channel bench (4096 B)...
  done: 43.15 us
Starting large system thread channel bench...
  done: 324.11 us
Starting large shared memory bench...
  done: 3673.06 us
Starting large TCP bench...
  done: 1307.86 us

=== Large Payload Round-Trip (4096 B, 20 round-trips) ===
Mechanism            Time (us)  Avg lat (us)        MB/s     Rel
----------------------------------------------------------------
Coroutines                43.1           2.2      3621.2   1.00x ##########
System Threads          324.11         16.21      482.09   7.51x ########################################
Shared Memory          3673.06        183.65       42.54  85.13x ########################################
TCP/IP                 1307.86         65.39      119.47  30.31x ########################################
----------------------------------------------------------------
Bandwidth counts both directions (send + receive).
Bars scaled so ~4x the fastest fills the bar.

[       OK ] comparison_pod_suite.large_payload_performance_gap (8 ms)
[ RUN      ] comparison_pod_suite.bulk_one_way_shm_advantage
Starting bulk coroutine channel (131072 B)...
  Coroutines done: 8768.48 us
Starting bulk system thread channel...
  System Threads done: 1186.78 us
Starting bulk shared memory...
  Shared Memory done: 7950.40 us
Starting bulk TCP/IP...
  TCP/IP done: 10181.59 us

=== Bulk One-Way Stream (131072 B x 200, higher MB/s is better) ===
Mechanism            Time (us)        MB/s   vs best
----------------------------------------------------
Coroutines              8768.5      2851.1    0.14  #####
System Threads         1186.78    21065.42    1.00  ########################################
Shared Memory          7950.40     3144.50    0.15  ######
TCP/IP                10181.59     2455.41    0.12  #####
----------------------------------------------------
One direction only. Bars scale to the fastest.
Shared memory is 1.28x the throughput of TCP/IP on this bulk stream.

[       OK ] comparison_pod_suite.bulk_one_way_shm_advantage (48 ms)
[----------] 3 tests from comparison_pod_suite (235 ms total)

[----------] Global test environment tear-down
[==========] 3 tests from 1 test suite ran. (235 ms total)
[  PASSED  ] 3 tests.
```

For those paying attention, coroutines beat the pants off of everything except system threads during bulk transfers. With that in mind, if concurrent performance is important for your usecase, strongly consider using pure coroutines as much as possible, and rewrite separate programs as libraries or dynamically loaded imported `hce::module` instances. 

Coroutines are just that much faster than everything else in almost every case.

## License 
This project utilizes the MIT license.

## Building the Library
### Prerequisites 
- `c++20` compiler toolchain (eg, `gcc`, `clang`, etc.) 
- `cmake`

This library is written and tested in Linux.

Because usage of this library depends only on the `c++` language, in theory, it should be usable on different POSIX operating systems. Actual testing on the target platform with `script/validate` is highly recommended to verify behavior. 

This library is currently untested on windows. That said, it's not closed off to potential support.

### Build 
Set your environment variables (IE, `HCELOGLEVEL`, etc.) and execute:
```
cmake -Bbuild
cmake --build build --parallel hce-core
```

Optionally compile extended feature libraries 
```
cmake --build build --parallel hce-module
cmake --build build --parallel hce-network
cmake --build build --parallel hce-sharedmemory
```

`libhce.a` can be linked against by user software (it should be small, at time of writing it's sub 1 megabyte). The directories `inc/` and `loguru/` will need to be added as user code include directories.

## Continuous Integration
[![CI](https://github.com/durandaltheta/hermesconcurrencyengine/actions/workflows/ci.yml/badge.svg)](https://github.com/durandaltheta/hermesconcurrencyengine/actions/workflows/ci.yml)

### What the CI covers
- **Matrix builds**: GCC + Clang × Debug + Release
- **Unit tests**: Builds and runs `hce_ut` (GoogleTest)
- **AddressSanitizer**: Separate job with ASan on Debug builds
- **Validate script**: Runs the project's own `validate <compiler> basic`
- **Documentation**: Generates Doxygen and deploys to `gh-pages` on pushes to `main`
- **Caching**: ccache for faster rebuilds
- **Concurrency**: Cancels in-progress runs for the same ref

## Documentation
### Prerequisites 
- `doxygen`
- `graphviz`

### Generate
`doxygen` documentation can be generated locally for this library. Install `doxygen` and `graphviz` packages then run `doxygen`:
```
cd /path/to/your/hce/repo/checkout
doxygen
```
The generated `doc/` directory should contain both `html` and `rtf` generated documentation. For `html`, open `index.html` by a browser to view the documentation. 

## HCE Coroutines
`c++20` coroutines are specialized, lightweight "function-like" objects (Functors) generated by the compiler. A `c++20` coroutine behaves as a function that is capable of suspending (pausing execution) at various points, only to resume execution at some future point. The underlying mechanics of how this is accomplished are complex to understand and generally unnecessary to learn in order to use this library. 

Coroutines are valuable because they are orders of magnitude faster to context switch (that is, change which one is actively executing) than the operating system equivalent of a "system thread" (POSIX `pthread`s and/or `c++` `std::thread`s). This makes executing code which needs to handle multiple simultaneous tasks (that may or may not execute on the same CPU core) written with coroutines potentially *MUCH* faster and more resource efficient (coroutines are very lightweight) than the same done with only system threads.

Each `hce` compatible coroutine must:

### Coroutines must utilize coroutine keywords
Utilize one or more of the following `c++20` coroutine keywords:
```cpp
co_return // coroutine specific 'return' statement
co_await // used to safely block a coroutine on a returned awaitable object
```

`co_yield` keyword is not utilized by this framework.

NOTE: `awaitable` objects are returned from various functions in this framework with the type `hce::awt<AWAITABLE_RETURN_TYPE>`. `AWAITABLE_RETURN_TYPE` is the type returned from the awaitable when `co_await`ed:
```cpp
// given this function
hce::awt<int> awaitable_function();

// this coroutine co_awaits the result of function_returning_awt_int()
hce::co<int> my_coroutine() {
    int my_result = co_await function_returning_awt_int();
    co_return my_result;
}
```

### Coroutines return a valid type
The `hce` coroutine function must specify its return type as `hce::co<COROUTINE_RETURN_TYPE>`. `COROUTINE_RETURN_TYPE` is the type of the returned value by the `co_return` statement.

```cpp
hce::co<int> my_coroutine_returning_int() {
    co_return 3;
}
```

### Coroutines are 1 stack frame
The coroutine function must be exactly one stack frame in size, all `co_return`, `co_await`, and `co_yield` statements associated with a single coroutine happen directly in the coroutine body.

Bad:
```cpp
int inner_frame() {
    co_return 3; // BAD, inner is its own stack frame and is not a coroutine
}

hce::co<int> outer_frame() {
    inner_frame(); 
    // BAD co_return required at toplevel
}
```

Good:
```cpp
hce::co<int> valid() {
    co_return 3; 
}
```

Good:
```cpp
int inner_frame() {
    return 3; 
}

hce::co<int> outer_frame() {
    co_return inner_frame(); // valid, co_returning the result of some function
}
```

### Further Examples and Explanations
```cpp
#include <string> 
#include <hce/coroutine.hpp>

hce::co<void> void_return_coroutine() {
    co_return;
}

hce::co<int> int_return_coroutine() {
    co_return 5;
}

hce::co<std::string> coroutine_with_arguments(int arg1, std::string arg2) {
    co_return std::to_string(arg1) + arg2;
}
```

When an `hce` coroutine is first invoked, it does not immediately run. Instead it constructs the `hce::co<T>` return object. This object can be passed to a `hce` scheduling operation, such as `hce::schedule()` so that it will actually execute.

WARNING: `lambda` functions, as well as Functors (objects with the Call operator `()` implemented), can be coroutines. HOWEVER, there are very specific rules on what data is available to the coroutine function when it executes. The shorthand is: do not use `lambda` captures or Functor object members within a coroutine body, pass them in as function arguments. For Functors, ensure the coroutine is a `static` function. See [the en.cppreference.com coroutine documentation](https://en.cppreference.com/w/cpp/language/coroutines) for the complicated details.

Generate `Doxygen` documentation to see more for `hce` coroutine creation.

## Starting the Framework
To initialize the framework user code is responsible for calling `hce::initialize()` and holding onto the resulting `std::unique_ptr<hce::lifecycle>`. The returned pointer should stay in scope until all other `hce` operations have completed and joined. `hce::initialize()` can accept a `hce::lifecycle::config` object, providing a variety of options to configure the framework before it starts. Generate the `doxygen` documentation to see more.

Here are some of the most important high level operations (all of which rely on `hce::lifecycle` staying in existence):
```cpp
// Schedule a coroutine and return an awaitable which can be awaited to return the coroutine return value
hce::awt<T> hce::schedule(co);

// Available in "hce/timer.hpp"
// Return an awaitable which will block a coroutine for a period of time
hce::awt<void> hce::sleep(hce::chrono::duration);

// Available in "hce/blocking.hpp"
// Invoke a Callable (function/functor/lambda) on a dedicated thread and return an awaitable to join with the result
hce::awt<T> hce::block(Callable, args...);
```

A simple example program:
```cpp
#include <iostream>
#include <hce/core.hpp>

// c++20 coroutines valid for this framework return `hce::co<COROUTINE_RETURN_TYPE>`
hce::co<int> my_coroutine(int arg) {
    std::cout << "my_coroutine received " << arg << std::endl;
    co_return arg + 1; // return a value to main
}

int main() {
    std::unique_ptr<hce::lifecycle> lf = hce::initialize();
    int my_result = hce::schedule(my_coroutine(14));
    std::cout << "main joined with my_coroutine and received " << my_result << std::endl;
    return 0;
}
```

Example output:
```
$ ./a.out 
my_coroutine received 14
main joined with my_coroutine and received 15
$
```

Generate `Doxygen` documentation to see more for `hce::lifecycle` creation, configuration and management.

## Scheduling  
### Concurrent
`hce::co<T>`s can be scheduled for execution on the calling thread's `hce::scheduler` (or the global `hce::scheduler` as a fallback) with `hce::schedule()`:
```cpp
hce::co<int> my_coroutine2() { 
    /* ... */
}

hce::co<int> my_coroutine() {
    /* ... */
    // schedule my_coroutine2 on the same thread my_coroutine is running on
    auto awt = hce::schedule(my_coroutine2());
    /* ... */
}

int main() {
    /* ... */
    // schedule my_coroutine on the global scheduler thread
    auto awt = hce::schedule(my_coroutine());
    /* ... */
}
```

Concurrent scheduling (scheduling on the same thread) provides very fast communication speeds between coroutines. It is preferable to utilize concurrent scheduling unless your program's bottleneck is CPU throughput.

### Parallel
This framework employes a threadpool of `hce::scheduler`s in the `hce::threadpool` service object, allow the ability to schedule coroutines optionally in parallel. This object is available in `hce/threadpool.hpp`.

Parallel scheduling allows for potentially more usage of CPU resources, but has impared communication speed between coroutines scheduled on different threads.

NOTE: The default count of threads in the `hce::threadpool` is 1, disabling parallelism. See below on how to configure the system to spawn more. Calls to `hce::threadpool::schedule()` will always function, but will only select the global scheduler if the threadpool size is `1`.

`hce::co<T>`s can be scheduled for on some `hce::scheduler` managed by the `hce::threadpool` with `hce::threadpool::schedule()`:
```cpp
#include "hce/core.hpp"
#include "hce/threadpool.hpp"

hce::co<int> my_coroutine2() { 
    /* ... */
}

hce::co<int> my_coroutine() {
    /* ... */
    // schedule on the thread selected by the threadpool
    auto awt = hce::threadpool::schedule(my_coroutine2());
    /* ... */
}

int main() {
    /* ... */
    // schedule on the thread selected by the threadpool
    auto awt = hce::threadpool::schedule(my_coroutine());
    /* ... */
}
```

The count of system threads managed by the `hce::threadpool` is controlled by the `hce::lifecycle::config` object optionally passed to `hce::initialize()`, in the `hce::lifecycle::config::threadpool::count` member. The default value of `hce::lifecycle::config::threadpool::count` is set by CMake configurable variable `HCETHREADPOOLSCHEDULERCOUNT` (propogating as a compiler define). The first scheduler in the `hce::threadpool` (index `0`) is always the global scheduler thread. The default value of `HCETHREADPOOLSCHEDULERCOUNT` is `1`, only spawning the global scheduler thread.

If `hce::lifecycle::config::threadpool::count` is specified as `0`, the framework will decide how many threads to spawn (it enforces at least 1, and attempts to spawn an equal count of system threads as reported CPU count from `std::thread::hardware_concurrency()`), otherwise spawning exactly the number of threads as `count` specifies. Once threads are spawned during `hce::initialize()` they are never modified.

Generate `Doxygen` documentation to see more for `hce::threadpool` creation, configuration and management.

## Communication
This library allows communication between coroutines, threads, and any combination there-in using `hce::chan<T>`s, a specialized communication mechanism allowing transfer of data.

A simple example program:
```cpp
#include <iostream>
#include <hce/core.hpp>
#include <hce/channel.hpp>

hce::co<void> my_coroutine(hce::chan<int> in_ch, hce::chan<int> out_ch) {
    int i;
    
    // receive a value from main
    co_await in_ch.recv(i);
    std::cout << "my_coroutine received " << i << std::endl;
    
    // send a value to main
    co_await out_ch.send(i+1);
    co_return;
}

int main() {
    auto in_ch = hce::chan<int>::make();
    auto out_ch = hce::chan<int>::make();

    hce::schedule(my_coroutine(in_ch, out_ch));

    // send a value to my_coroutine
    in_ch.send(16); // system threads do not call co_await 

    // receive a value from my_coroutine
    int my_result;
    out_ch.recv(my_result);

    std::cout << "main received " << my_result << std::endl;
    return 0;
}
```

Example output:
```
$ ./a.out 
my_coroutine received 16
main joined with my_coroutine and received 17
$
```

It is even possible to specify the `LOCK` and `ALLOCATOR` types used in `hce::chan<T>::make()`, allowing for better performance in certain edgecases for communicating with system threads
```
#include <string>
#include <hce/core.hpp>
#include <hce/channel/buffered.hpp>

hce::co<void> my_coroutine(hce::chan<int> in_ch, hce::chan<int> out_ch) {
    int i;
    
    // receive a value from main
    co_await in_ch.recv(i);
    std::cout << "my_coroutine received " << i << std::endl;
    
    // send a value to main
    co_await out_ch.send(i+1);
    co_return;
}

int main() {
    // std::mutex is better for synchronizing large numbers of system threads 
    // trying to operate on the object
    auto in_ch = hce::chan<int>::make<std::mutex>();
    auto out_ch = hce::chan<int>::make<std::mutex>();

    hce::schedule(my_coroutine(in_ch, out_ch));

    in_ch.send(16); 

    // receive a value from my_coroutine
    int my_result;
    out_ch.recv(my_result);

    std::cout << "main received " << my_result << std::endl;
    return 0;
}
```

### Alternative channel implementations
`hce::chan`s with a buffered internal queue can be constructed by passing a buffer size to `hce::chan<T>::make(int buffer_size)`. `hce::chan<T>`s with a buffer will not block on `send()` operations until the buffer becomes full. This can be used to optimize send operations from system threads (non-coroutines), where blocking the entire thread is a much more expensive operation.

Meaning of `buffer_size`:
- `>0`: channel buffer of a specific maximum size (blocks on send if buffer is full and on receive if buffer is empty)
- `0`: channel buffer of no size (direct point to point data transfer, blocks if no sender or receiver)
- `<0`: channel buffer of unlimited size (never blocks on send) 

The underlying channel implementations are:
- [hce::channel::unbuffered<T>](inc/hce/channel/unbuffered.hpp)
- [hce::channel::buffered<T>](inc/hce/channel/buffered.hpp)
- [hce::channel::unlimited<T>](inc/hce/channel/unlimited.hpp)

The above implementations have more construction and template options than `hce::chan<T>`, although they have fewer conveniences. For example, they are immovable, and do not provide `shared_ptr` semantics out of the box. 

Generate `Doxygen` documentation to see more, specifically for `hce::chan<T>` unbuffered/buffered/unlimited channel construction and other API.

## Thread Blocking Calls
Arbitrary functions which may block a calling coroutine are unsafe to use directly by a coroutine because they will block the scheduler running on the calling thread. Doing this will stop the processing of coroutines and in the worst case cause system deadlock. 

Instead, those functions can be executed with a call to `hce::block()` to safely block the coroutine without blocking the system thread:

A simple example program:
```cpp
#include <iostream>
#include <chrono>
#include <hce/core.hpp>
#include <hce/blocking.hpp>

int my_blocking_function(int arg) {
    // sleep for 5 seconds blocking the calling thread
    std::this_thread::sleep_for(std::chrono::seconds(5));
    return arg + 1;
}

hce::co<void> my_coroutine(int arg) {
    // wrapping my_blocking_function in hce::block() allows other coroutines to run
    int my_result = co_await hce::block(my_blocking_function, arg);
    co_return my_result;
}

int main() {
    int my_result = hce::schedule(my_coroutine(3));
    std::cout << "main joined with my_coroutine and received " << my_result << std::endl;
    return 0;
}
```

Example output:
```
$ ./a.out 
my_coroutine received 3
main joined with my_coroutine and received 4
$
```

`hce::block()` calls launch and self manage system threads to guarantee operations execute in an isolated manner. It is possible to configure the project to keep one or more block worker threads in existence to lower the cost for repeated `hce::block()` operations by specifying the cached thread count in the `hce::lifecycle::config::blocking::reusable_block_worker_cache_size` member of a `hce::lifecycle::config` passed to `hce::initialize()`.

Generate `Doxygen` documentation to see more for `hce::block()` behavior and configuration options.

## Thread Non-Blocking Calls
A coroutine can implement a non-blocking code by using `hce::yield<T>` objects. `co_await`ing an instance of an `hce::yield<T>` object yields a value as the result of the `co_await` statement, but suspends execution of the coroutine allowing other coroutines to run first. 

Example:
```cpp
int i = co_await hce::yield<int>(3); // i == 3 when coroutine resumes
```

`hce::yield<void>` is a legal instance of `hce::yield`, but returns no value, merely suspending execution of the calling coroutine:
```cpp
 co_await hce::yield<void>(); 
```

`hce::yield<T>` can be returned arbitrarily from functions as well. Best practice is to implement non-blocking code which might fail to return an `hce::yield` templated to the result of the operation. The calling coroutine can then `co_await` the non-blocking operation until it succeeds, or the coroutine executes some fallback behavior:
```cpp
enum result {
    success,
    failure
};

hce::yield<result> non_blocking_op() {
    // ... implementation ...
    return hce::yield<result>(/* value yield will return on co_await */);
}

hce::co<result> attempt_non_blocking(const unsigned int maximum_retry) {
    result r = failure;
    bool cont = true;
    unsigned int retry = 0;

    do {
        // coroutine yields execution on co_await for each attempt
        r = co_await non_blocking_op();

        // handle the result
        if(r == success) {
            cont = false;
        } else {
            ++retry;

            if(retry >= maximum_retry) {
                cont = false;
            }
        }
    } while(cont);
            
    co_return r;
};
```

## Synchronization

Standard library synchronization primitives (`std::mutex`, `std::unique_lock`, `std::condition_variable`, etc.) can block the calling thread. Direct use of them inside an `hce::co<T>` would stall the scheduler. The functions in `hce/synchronization.hpp` make them coroutine-safe by offloading blocking work to `hce::block` worker threads while providing a fast path when a lock can be acquired immediately.

All functions return an `hce::awt<...>` that can be `co_await`ed.

### Mutex

```cpp
template <typename LOCKABLE>
hce::awt<void> hce::mutex::lock(LOCKABLE& l);
```

Attempts `try_lock()`. On success the returned awaitable is immediately ready. Otherwise the call is offloaded:

```cpp
std::mutex mtx;
hce::co<void> example() {
    co_await hce::mutex::lock(mtx);
    // critical section
    mtx.unlock();
}
```

Works with any type that provides `try_lock()` / `lock()` (e.g. `std::mutex`, `std::timed_mutex`, `hce::spinlock`).

### Unique lock

```cpp
template <typename UNIQUE_LOCKABLE, typename LOCKABLE>
hce::awt<void> construct(UNIQUE_LOCKABLE& ul, LOCKABLE& l);

template <typename UNIQUE_LOCKABLE>
hce::awt<void> lock(UNIQUE_LOCKABLE& ul);

template <typename UNIQUE_LOCKABLE, typename DURATION>
hce::awt<bool> try_lock_for(UNIQUE_LOCKABLE& ul, const DURATION& dur);

template <typename UNIQUE_LOCKABLE, typename TIMEPOINT>
hce::awt<bool> try_lock_until(UNIQUE_LOCKABLE& ul, const TIMEPOINT& tp) {
```

`construct` is the normal way to obtain a locked `std::unique_lock` (ex: `std::unique_lock<std::mutex>`) from a coroutine (it performs the lock then adopts ownership). The other overloads mirror the corresponding `std::unique_lock` members, again using the try-then-block pattern (or always blocking for the timed variants).

```cpp
#include "hce/synchronization.hpp"

std::mutex mtx;
hce::co<void> example() {
    std::unique_lock<std::mutex> ul;
    co_await hce::unique_lock::construct(ul, mtx);
    // ul is locked; destructor will unlock
}
```

### Condition variable

```cpp
template <typename CONDITION_VARIABLE, typename LOCK>
hce::awt<void> hce::condition_variable::wait(CONDITION_VARIABLE& cv, LOCK& lk);

// plus overloads taking a predicate, and the wait_for / wait_until variants
```

All waits are offloaded to a blocking worker. The lock object (normally a `std::unique_lock`) is unlocked and re-locked by the condition variable exactly as it would be in ordinary threaded code.

```cpp 
#include "hce/synchronization.hpp"

std::mutex mtx;
std::condition_variable cv;
bool ready = false;

hce::co<void> waiter() {
    std::unique_lock<std::mutex> ul;
    co_await hce::unique_lock::construct(ul, mtx);
    co_await hce::condition_variable::wait(cv, ul, [&]{ return ready; });
}
```

These wrappers exist so existing code that already uses the standard primitives can be adapted to run inside coroutines with minimal changes. Prefer channels for new coroutine-to-coroutine communication.

Use the synchronization helpers when you must interoperate with code that already expects a mutex or condition variable.

## Timers
Coroutines can use the following API in `hce/timer.hpp` to start/check/cancel timers:
```cpp
/**
 @brief optionally ensure the timer service thread is running 

 If this function is not called, the timer service thread will not be 
 started until the first call to `hce::timer::start()`, potentially 
 introducing a slight delay. Call this early to prepare and launch the 
 thread.
 */
void hce::timer::init();

/**
 @brief start a timer  

 A simplification for calling hce::timer::service::get().start().

 The returned awaitable will result in `true` if the timer timeout was 
 reached, else `false` will be returned if it was cancelled early due to 
 scheduler being totally .

 @param id a reference to an hce::sid which will be set to the launched timer's id
 @param timeout an hce::chrono::time_point or hce::chrono::duration when the timer should time out
 @return an awaitable to join with the timer timing out (returning true) or being cancelled (returning false)
 */
hce::awt<bool> hce::timer::start(hce::sid& sid, const hce::chrono::time_point& timeout);
hce::awt<bool> hce::timer::start(hce::sid& sid, const hce::chrono::duration& dur);

/**
 @brief determine if a timer is running

 A simplification for calling hce::timer::service::get().running().

 @param sid the sid associated with a launched timer
 @return true if the timer is running, else false
 */
bool hce::timer::running(const hce::sid& sid);

/**
 @brief attempt to cancel a scheduled timer

 A simplification for calling hce::timer::service::get().cancel().

 The `hce::sid` should be constructed from a call to the `hce::timer::start()` method.

 @param id the hce::sid associated with the timer to be cancelled
 @return true if cancelled timer successfully, false if timer already timed out or was never started or if the sid was never constructed
 */
bool hce::timer::cancel(const hce::sid& sid);

/**
 @brief start a timer to sleep for a period

 Calls `hce::timer::start()` but abstracts away the timer's sid and success 
 state (no need to track success when timer is uncancellable).

 @param timeout an hce::chrono::time_point or hce::chrono::duration when the sleep should time out
 @return an awaitable to join with the timer timing out or being cancelled
 */
hce::awt<void> hce::sleep(const hce::chrono::time_point& timeout);
hce::awt<void> hce::sleep(const hce::chrono::duration& dur);
```

## Network, Shared Memory and Data Transmittion 

The framework includes an asynchronous TCP/UDP networking service in `hce/network.hpp`. It lets coroutines open client connections, accept server connections, and perform non-blocking send/receive without blocking the scheduler or requiring manual `hce::block()` / `hce::yield()` glue.

The `hce::network` implementation requires an implementation of `hce::interface::network::backend` to be provided and installed with `hce::service<hce::network>::get().install_backend(std::unique_ptr<hce::interface::network::backend>)`.

The extended feature library `hce-network` provides an epoll-based backend. 

The service is registered automatically with the `lifecycle`. Access it with:
```cpp 
#include "hce/network.hpp"
#include "hce/network/epoll_backend.hpp"

int foo() {
    // ...
    auto& net = hce::service<hce::network>::get();

    // install a viable backend
    net.install_backend(
        std::unique_ptr<hce::interface::network::backend>(
            new hce::impl::network::epoll_backend));

    // ...
```

See the networking header [inc/hce/network.hpp](inc/hce/network.hpp);

Worker thread count is controlled by `hce::config::network::thread_count()`. A value of `0` defaults to hardware concurrency. The backend assigns accepted/connected sockets to IO threads for affinity.

The `hce::network` service is also used when negotiating construction of shared memory interprocess connections. Shared memory communication is found in [inc/hce/interprocess.hpp](inc/hce/interprocess.hpp).

[See the data transmission primer for more information and examples of networking and interprocess shared memory communication](transmit.md).

## Modules
This project supports the concept of dynamically loaded plugins running coroutines via the module system. Here is the module API in `hce/module.hpp`:
```cpp
namespace hce {

/**
 @brief an interface to be implementated by shared library code which can be imported and run in the host hce environment
 */
struct module {
    module();
    virtual ~module(){}

    /**
     @brief the start point of the module returning its root coroutine
     The interpretation of the context pointer and the meaning of result of the 
     coroutine is implementation specific.

     @param context a pointer to be interpretted and used by the implementation
     @return a coroutine which will start and run the module implementation, returning a code
     */
    virtual hce::co<int> start(void* context) = 0;

    /**
     @brief import a shared library as an hce module and start it

     The shared library will be opened, the module's environment pointers 
     to services (threadpool, blocking, timing, etc) updated, a module 
     constructed and and its `start()` implementation called and the resulting 
     coroutine scheduled. The module will be destroyed and the library closed 
     before the awaitable completes.

     In addition to the `start()` API, module code must provide the following 
     extern "C" functions:
     ```
     // Return a pointer to the hce::module implementation. IE, the returned 
     // void* will be cast to an hce::module* and module->start() called.
     void* hce_module_create(); 

     // destroy the pointer returned from hce_module_create()
     void hce_module_destroy(void*);
     ```

     @param path to a .so or .dll 
     @param context a pointer to pass to hce::module::start()
     @param the scheduler to start the imported module on 
     @return an awaitable which blocks until the the result of start() completes
     */
    static hce::awt<int> import(std::filesystem::path path, void* context, hce::scheduler&);

    /// variant which supplies scheduler from hce::scheduler::get()
    static hce::awt<int> import(std::filesystem::path path, void* context);
};

}
```

Implementation is fairly simple. You will need a host which is compiled against the `hce` library that initializes the framework and imports the module. An example host that communicates to the module:
```cpp
#include <string>
#include <hce/core.hpp>
#include <hce/channel.hpp>

hce::co<void> op(hce::chan<std::string> ch) {
    co_await ch.send(std::string("hello world"));
    co_return;
}

int main() {
    auto lf = hce::initialize();
    auto ch = hce::chan<std::string>::make();
    auto local_awt = hce::schedule(op(ch));
    // awaitable destructors block main thread till completion
    auto module_awt = hce::module::import("/path/to/my/module.so", (void*)&ch);

    if(code == 0) {
        std::cout << so_lib_name << " ran successfully" << std::endl;
    } else {
        std::cout << so_lib_name << " failed with code: " << code << std::endl;
    }

    return code;
}
```

Write a dynamically linked library and compile it against the same `hce` library with the necessary API and `hce::module` implementation:
```cpp
#include <iostream>
#include <string>
#include <hce/core.hpp>
#include <hce/channel.hpp>
#include <hce/module.hpp>

struct example_module : public hce::module {
    virtual ~example_module(){} 

    hce::co<int> start(void* context) {
        return op(*((hce::chan<std::string>*)context));
    }

private:
    static inline hce::co<int> op(hce::chan<std::string> ch) {
        std::string s;

        if(co_await ch.recv(s)) {
            std::cout << "channel receive succeeded: " << s << std::endl;
            co_return 0;
        } else {
            std::cout << "channel receive failed" << std::endl;
            co_return 1;
        }
    }
};

extern "C" void* hce_module_create() {
    return new example_module;
}

extern "C" void hce_module_destroy(void* module) {
    delete (example_module*)module;
}
```

Compile and execute the host, example output:
```
$ ./a.out 
hello world
$
```

Compile examples with `make hce_ex` and execute `ex/example_002` to see a working module ([host](ex/src/example_002.cpp), [module](ex/src/example_002_shared.cpp)).

A more advanced implementation would define some shared interface between the host and module that gets initialized by the context pointer.  

## C API Interoperability 
This library provides an optional `hcec` library which exposes core functionality of the `hce` framework to raw `C`. See the [hcec primer for details](hcec.md).

## Realtime with PREEMPT_RT 
Read the [PREEMPT_RT soft realtime integration primer](realtime.md) for information on how to use this project with scheduling determinism.

## Unit Tests
### Prerequisites
- `python3`
- `cmake`
- `gcc` or `clang` compiler toolchain

### Build and Run
Build and execute tests with `validate` script from this repository's root directory (example with `gcc`):
```
./validate gcc basic
```

The `cmake` unit test target is `hce_ut`, and this can be built and executed separately from the `validate` frontend with 
```
cmake -Bbuild
cmake --build build --parallel --target hce_ut 
./build/tst/hce_ut
```

For `C` API `hcec_ut` tests:
```
cmake -Bbuild
cmake --build build --parallel --target hcec_ut 
./build/tst/hcec_ut
```

## Memory Options 
This library implements *quite a few* configurable optimizations for dynamically allocated memory. See [the memory primer](memory.md) for more information.

## Debug Logging
This project utilizes the [emilk/loguru](https://github.com/emilk/loguru) project for debug logging, writing to stdout and stderr by default. Logging features are provided primarily for the development of this library, but work has been done to make it fairly robust and may be applicable for user development and production code debugging purposes. See the [logging primer](logging.md) for more information.
