# Synchronization

HCE provides coroutine-friendly synchronization primitives so you can coordinate threads and `hce::co<T>` coroutines without stalling the scheduler.

## Contents

- [General model](#general-model)
- [Mutex](#mutex)
- [Condition variable](#condition-variable)
- [Latch](#latch)
- [Barrier](#barrier)
- [Counting semaphore](#counting-semaphore)
- [Choosing a primitive](#choosing-a-primitive)

## General model

[↑ Contents](#contents)

C++20 coroutines suspend at `co_await`. If a coroutine directly calls a blocking standard-library primitive (`std::mutex::lock`, `std::condition_variable::wait`, etc.) it occupies a scheduler thread until the operation finishes. That defeats the purpose of the coroutine scheduler.

HCE synchronization objects avoid this in two ways:

1. **Wrappers around standard primitives** (`hce::mutex`, `hce::unique_lock`, `hce::condition_variable`).  
   They try the non-blocking path first. If that fails they offload the blocking work to an `hce::block` worker and return an `hce::awt<T>` that the coroutine can `co_await`. The scheduler thread is free to run other work while the worker blocks.

2. **Native HCE primitives** (`hce::latch`, `hce::barrier`, `hce::counting_semaphore`).  
   Untimed waiting parks the waiting coroutine’s awaitable interface and resumes it when the condition is met. No timers or blocking workers are used for the untimed path. Timed operations on the semaphore use the timer service (with registration under the lock to avoid lost wakeups). The returned `hce::awt<T>` is either immediately ready or suspends the caller until it is resumed.

In both cases the public API returns `hce::awt<T>`. From a coroutine you `co_await` it. From a normal thread you can let the awaitable go out of scope (its destructor joins) or convert it to the result type.

Prefer channels for pure coroutine-to-coroutine data flow. Use the primitives below when you need classic synchronization semantics or must interoperate with existing threaded code.

## Mutex

[↑ Contents](#contents)

```cpp
#include "hce/mutex.hpp"

template <typename LOCKABLE>
hce::awt<void> hce::mutex::lock(LOCKABLE& l);
```

`try_lock()` is attempted first. On success the awaitable is ready immediately. Otherwise the lock is taken on a blocking worker.

Works with any type that provides `try_lock()` / `lock()` (`std::mutex`, `std::timed_mutex`, `hce::spinlock`, …).

```cpp
std::mutex mtx;

hce::co<void> example() {
    co_await hce::mutex::lock(mtx);
    // critical section
    mtx.unlock();
    co_return;
}
```

### Unique lock

```cpp
namespace hce::unique_lock {

template <typename UNIQUE_LOCKABLE, typename LOCKABLE>
hce::awt<void> construct(UNIQUE_LOCKABLE& ul, LOCKABLE& l);

template <typename UNIQUE_LOCKABLE>
hce::awt<void> lock(UNIQUE_LOCKABLE& ul);

template <typename UNIQUE_LOCKABLE, typename DURATION>
hce::awt<bool> try_lock_for(UNIQUE_LOCKABLE& ul, const DURATION& dur);

template <typename UNIQUE_LOCKABLE, typename TIMEPOINT>
hce::awt<bool> try_lock_until(UNIQUE_LOCKABLE& ul, const TIMEPOINT& tp);

}
```

`construct` is the usual way to obtain a locked `std::unique_lock` from a coroutine: it locks, then adopts ownership. The other functions mirror the corresponding `std::unique_lock` members.

```cpp
std::mutex mtx;

hce::co<void> example() {
    std::unique_lock<std::mutex> ul;
    co_await hce::unique_lock::construct(ul, mtx);
    // ul owns the lock; its destructor unlocks
    co_return;
}
```

## Condition variable

[↑ Contents](#contents)

```cpp
#include "hce/condition_variable.hpp"

template <typename CONDITION_VARIABLE, typename LOCK>
hce::awt<void> hce::condition_variable::wait(CONDITION_VARIABLE& cv, LOCK& lk);

// plus predicate, wait_for, and wait_until overloads
```

All waits are offloaded to a blocking worker. The lock object (normally a `std::unique_lock`) is unlocked and re-locked by the condition variable exactly as in ordinary threaded code.

```cpp
std::mutex mtx;
std::condition_variable cv;
bool ready = false;

hce::co<void> waiter() {
    std::unique_lock<std::mutex> ul;
    co_await hce::unique_lock::construct(ul, mtx);
    co_await hce::condition_variable::wait(cv, ul, [&]{ return ready; });
    co_return;
}
```

Use these wrappers when you must interoperate with code that already expects a mutex or condition variable.

## Latch

[↑ Contents](#contents)

```cpp
#include "hce/latch.hpp"

template <typename LOCK = hce::spinlock>
struct hce::latch;
```

A single-use downward counter. Construct it with the expected count. `count_down` decrements it; when the counter reaches zero every waiter is released. After that the latch stays open.

```cpp
hce::awt<void> count_down(std::ptrdiff_t n = 1);
bool try_wait() const noexcept;
hce::awt<void> wait() const;
hce::awt<void> arrive_and_wait(std::ptrdiff_t n = 1);
static constexpr std::ptrdiff_t max() noexcept;
```

```cpp
hce::latch<> lat(2);

hce::co<void> worker() {
    // ... do work ...
    co_await lat.count_down();
    co_return;
}

hce::co<void> waiter() {
    co_await lat.wait();          // resumes when both workers have counted down
    co_return;
}
```

`arrive_and_wait(n)` is the equivalent of `count_down(n)` followed by `wait()`, implemented so only one awaitable is returned to the caller.

## Barrier

[↑ Contents](#contents)

```cpp
#include "hce/barrier.hpp"

template <typename LOCK = hce::spinlock>
struct hce::barrier;
```

A reusable barrier. A phase completes when the expected number of arrivals is reached. An optional completion function (stored as `std::function<void()>`) runs once per phase, under the lock, before waiters are resumed. An empty completion is a no-op.

```cpp
struct arrival_token { /* move-only */ };

explicit barrier(std::ptrdiff_t expected, std::function<void()> f = {});

hce::awt<arrival_token> arrive(std::ptrdiff_t n = 1);
hce::awt<void> wait(arrival_token&& arrival) const;
hce::awt<void> arrive_and_wait();
hce::awt<void> arrive_and_drop();
static constexpr std::ptrdiff_t max() noexcept;
```

```cpp
std::atomic<int> phase{0};
hce::barrier<> bar(2, [&]{ ++phase; });

hce::co<void> participant() {
    co_await bar.arrive_and_wait();   // both participants meet, completion runs, then both proceed
    co_return;
}
```

`arrive` returns a token that can later be passed to `wait`. `arrive_and_drop` arrives and permanently reduces the expected count for future phases.

## Counting semaphore

[↑ Contents](#contents)

```cpp
#include "hce/counting_semaphore.hpp"

template <std::ptrdiff_t least_max_value = /* impl max */, typename LOCK = hce::spinlock>
struct hce::counting_semaphore;

template <typename LOCK = hce::spinlock>
using hce::binary_semaphore = hce::counting_semaphore<1, LOCK>;
```

A counting semaphore. `release` increments the count and unblocks up to that many waiters. `acquire` decrements or waits. Timed variants return `bool`.

An optional `CALLABLE` may be supplied to `release` / `acquire` / the timed acquires. It is invoked under the lock immediately before waiters (or this caller) are unblocked. The default is a no-op.

```cpp
hce::awt<void> release(std::ptrdiff_t update = 1, CALLABLE&& callable = {});
hce::awt<void> acquire(CALLABLE&& callable = {});
bool try_acquire() noexcept;
hce::awt<bool> try_acquire_for(const std::chrono::duration<Rep, Period>& rel_time, CALLABLE&& callable = {});
hce::awt<bool> try_acquire_until(const std::chrono::time_point<Clock, Duration>& abs_time, CALLABLE&& callable = {});
static constexpr std::ptrdiff_t max() noexcept;
```

```cpp
hce::counting_semaphore<> sem(1);   // or hce::binary_semaphore<>

hce::co<void> worker() {
    co_await sem.acquire();
    // critical section
    co_await sem.release();
    co_return;
}
```

Untimed `acquire` parks the awaitable interface (no timer). Timed variants use the timer service; the timer sid is registered under the lock after a re-check of the count so a concurrent `release` cannot be lost. Immediate success paths never start a timer.

## Choosing a primitive

[↑ Contents](#contents)

| Need | Use |
|------|-----|
| Mutual exclusion with existing `std::mutex` / `std::unique_lock` | `hce::mutex` / `hce::unique_lock` |
| Wait for a condition with an existing `std::condition_variable` | `hce::condition_variable` |
| One-shot “everyone has arrived” | `hce::latch` |
| Repeated rendezvous across phases | `hce::barrier` |
| Bounded concurrency / resource pool | `hce::counting_semaphore` |
| Pure coroutine-to-coroutine data flow | channels |
