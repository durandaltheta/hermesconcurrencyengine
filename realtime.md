# Real-Time Setup with Hermes Concurrency Engine (PREEMPT_RT)

This document describes how to configure Hermes Concurrency Engine (HCE) for soft real-time behavior on a Linux kernel with the PREEMPT_RT patches applied.

Soft real-time here means low and bounded latency for timer expirations and prioritized coroutine work, achieved by:

- Running the timer service thread at a high real-time priority so it is not preempted by ordinary work.
- Using `SCHED_FIFO` or `SCHED_RR` for scheduler threads that must respond promptly.
- Granting the process the ability to set real-time scheduling parameters (`CAP_SYS_NICE` or root).
- Tuning the timer busy-wait and early-wakeup thresholds so short timeouts are deterministic.

Hard real-time guarantees are outside the scope of this document and require additional system-level analysis (worst-case execution time, interrupt latency, etc.).

## Prerequisites

1. **PREEMPT_RT kernel**  
   Boot a kernel built with the PREEMPT_RT patches (or a distribution kernel that includes them). Verify with:
   ```bash
   uname -a | grep -i preempt
   cat /sys/kernel/realtime 2>/dev/null || true
   ```

2. **Capability to set real-time priorities**  
   The process must be allowed to call `pthread_setschedparam` with `SCHED_FIFO` / `SCHED_RR`. Two common approaches:

   - Run as root (simplest for development).
   - Grant the binary the capability (preferred for production):
     ```bash
     sudo setcap cap_sys_nice+ep /path/to/your/binary
     ```
     Confirm with `getcap /path/to/your/binary`.

   Without this capability, `hce::thread::set_priority` logs a warning and continues with the existing policy (usually `SCHED_OTHER`).

3. **CMake / compile-time configuration**  
   Many timer and scheduler defaults are controlled by CMake cache variables / compiler defines. The most relevant for real-time are:

   | Define | Purpose | Typical real-time value |
   |--------|---------|-------------------------|
   | `HCETIMERTHREADPRIORITY` | Base priority of the timer service thread | High value in the `SCHED_FIFO` range (e.g. 80–90) |
   | `HCETIMERTHREADPOLICY` | Scheduling policy of the timer thread | `SCHED_FIFO` or `SCHED_RR` |
   | `HCETIMERBUSYWAITMICROSECONDTHRESHOLD` | Busy-wait when remaining time ≤ this | 2000–5000 µs |
   | `HCETIMEREARLYWAKEUPMICROSECONDTHRESHOLD` | Short early-wakeup window | ~5000–10000 µs |
   | `HCETIMEREARLYWAKEUPMICROSECONDLONGTHRESHOLD` | Early wakeup for long sleeps | 100000–250000 µs |
   | `HCEDEFAULTSCHEDULERTHREADPRIORITY` | Default base priority for ordinary schedulers | 0 (or a modest RT priority) |
   | `HCEDEFAULTSCHEDULERTHREADPOLICY` | Default policy for ordinary schedulers | `SCHED_OTHER` (or `SCHED_FIFO` if all work is RT) |

   Example CMake invocation:
   ```bash
   cmake -S . -B build \
     -DHCETIMERTHREADPRIORITY=90 \
     -DHCETIMERTHREADPOLICY=SCHED_FIFO \
     -DHCETIMERBUSYWAITMICROSECONDTHRESHOLD=3000 \
     -DHCEDEFAULTSCHEDULERTHREADPOLICY=SCHED_OTHER
   ```

## Timer Service Thread – Deterministic Timers

The timer service is a singleton that owns a dedicated thread. It is started lazily on the first `hce::timer::start` / `hce::timer::init` call.

### How the thread is configured

On thread creation the framework calls:

```cpp
hce::thread::set_priority(thd_,
                          hce::config::timer::thread_priority(),
                          hce::config::timer::thread_policy());
```

- `thread_priority()` and `thread_policy()` read the values stored in the lifecycle configuration (populated from the CMake defines above, or overridden at runtime via a custom lifecycle config).
- For deterministic short timeouts the timer thread must run at a higher priority than any non-real-time work and should use `SCHED_FIFO` (or `SCHED_RR`).

### Busy-wait and early-wakeup for precision

When the time remaining until the next timer is ≤ `busy_wait_threshold`, the service busy-waits instead of sleeping. This eliminates most scheduling latency for short deadlines.

The default timeout algorithm also applies two early-wakeup thresholds:

- Short remaining time → wake a little early and enter the busy-wait window.
- Long remaining time → wake substantially earlier so the CPU does not enter deep power-saving states that would add jitter.

You can replace the algorithm by supplying a custom function pointer in the timer configuration if you need a different strategy.

### Recommended timer configuration for soft real-time

```cpp
#include <sched.h>   // SCHED_FIFO, SCHED_RR

// Option A: via CMake defines (shown above) so the defaults are already correct.

// Option B: override at runtime before any timer is started
auto& life = hce::service<hce::lifecycle>::get();
auto cfg = life.get_config();
cfg.tmr.priority = 90;                 // high RT priority
cfg.tmr.policy   = SCHED_FIFO;
cfg.tmr.busy_wait_threshold = std::chrono::microseconds(3000);
// optionally replace timeout_algorithm
life.set_config(cfg);

// Ensure the thread is running early
hce::timer::init();
```

After this point, `hce::timer::start` / `hce::sleep` will use the high-priority timer thread.

### Acquiring timer metrics

The timer service tracks total runtime and busy-wait time:

```cpp
auto ticks = hce::service<hce::timer>::get().get_ticks();
// ticks contains runflag, micro_runtime_ticks, micro_busywait_ticks

// Reset counters if you want a measurement interval
hce::service<hce::timer>::get().reset_ticks();
```

A high ratio of `micro_busywait_ticks` / `micro_runtime_ticks` indicates the busy-wait path is being used heavily (expected when many short timers are active).

## `hce::priority::scheduler` – Prioritized Coroutine Execution

`hce::priority::scheduler` is a manager that owns a collection of ordinary `hce::scheduler` instances whose OS thread priorities increase with the requested logical priority.

### Construction

```cpp
#include <hce/scheduler.hpp>
#include <sched.h>

hce::config::scheduler::config base;
base.priority = 40;                    // base (lowest) RT priority
base.policy   = SCHED_FIFO;            // or SCHED_RR
base.loglevel = 0;
base.reusable_coroutine_handle_limit = 512;

auto psch = hce::priority::scheduler::make(base);
```

- The supplied `priority` becomes the OS priority of the lowest-priority managed scheduler.
- Higher logical priorities receive `base.priority + offset`.
- The policy (`SCHED_FIFO` / `SCHED_RR`) is applied to every managed scheduler thread.
- Schedulers are created lazily on first use of a given priority.

### Selecting a scheduler by priority

```cpp
using prio = hce::config::scheduler::priority::policy;

// Logical priority 0 (lowest) → OS priority = base.priority
auto& low  = psch->get_scheduler(prio(0));

// Logical priority 10 → OS priority = base.priority + 10
auto& mid  = psch->get_scheduler(prio(10));

// Logical priority 20 → OS priority = base.priority + 20
auto& high = psch->get_scheduler(prio(20));

// Schedule work
auto awt = high.schedule(my_high_priority_coroutine());
```

`priority::policy` stores a value in the range 0–31. The maximum supported offset is therefore 31. 

The base priority in the `hce::config::scheduler::config` instance passed to `hce::priority::scheduler::make()` is used as an offset to the underlying system thread priority. Therefore if the user passes in `10` as the `hce::config::scheduler::config::priority` member, the priority of scheduler with `hce::config::scheduler::priority::policy(31)` will actually be system thread priority *41*. 

This allows the user to tune the priority range they actually want to maintain. If this precision is insufficient, the user can maintain their own set of `hce::scheduler::lifecycle` instances.

### Typical priority banding

| Logical priority | Typical use | Relative OS priority |
|------------------|-------------|----------------------|
| 0–5              | Background / non-critical | base |
| 6–15             | Normal application work | base + 6…15 |
| 16–25            | Low-latency control | base + 16…25 |
| 26–31            | Highest urgency (rare) | base + 26…31 |

Keep the highest scheduler priority strictly below the timer thread priority so that timer expirations are never delayed by coroutine work.

## Intelligent User Environment Setup

A practical soft-real-time process usually looks like this:

1. **Kernel & permissions** (done once per machine / binary)
   - PREEMPT_RT kernel.
   - `setcap cap_sys_nice+ep` on the binary, or run under a systemd unit with `AmbientCapabilities=CAP_SYS_NICE`.

2. **Compile-time defaults**
   - Set the CMake defines listed earlier so that the timer thread and any default schedulers already have sensible RT parameters.

3. **Process startup**
   ```cpp
   int main() {
       // Optional: raise the main thread if it also does critical work
       // (or leave it at SCHED_OTHER so it does not compete with RT threads)

       // Configure lifecycle before any service is used
       auto cfg = hce::lifecycle::config{};
       cfg.tmr.priority = 90;
       cfg.tmr.policy   = SCHED_FIFO;
       // ... other fields ...

       // Construct lifecycle with the config (or rely on the CMake defaults)
       // then start the timer early
       auto lifecycle = hce::initialize(cfg);
       hce::timer::init();

       // Create priority scheduler for application work
       hce::config::scheduler::config sch_cfg;
       sch_cfg.priority = 40;
       sch_cfg.policy   = SCHED_FIFO;
       auto psch = hce::priority::scheduler::make(sch_cfg);

       // Launch application coroutines on appropriate priority levels
       // ...
   }
   ```

4. **Isolation (optional but recommended)**
   - Pin RT threads to isolated CPUs (`isolcpus`, `taskset`, or `pthread_setaffinity_np`).
   - Disable deep C-states / frequency scaling on those CPUs if jitter is critical.
   - Avoid allocating memory or taking locks on the highest-priority paths.

5. **Verification**
   - Confirm priorities with `ps -eLo pid,tid,class,rtprio,comm` or `chrt -p <tid>`.
   - Measure timer jitter with a simple periodic coroutine and the tick counters shown above.
   - Use `cyclictest` (from rt-tests) on the same kernel to establish a baseline for the hardware/kernel combination.

## Summary Checklist

- [ ] PREEMPT_RT kernel booted
- [ ] `CAP_SYS_NICE` granted (or running as root)
- [ ] Timer thread priority/policy set high (`SCHED_FIFO`, priority > all application schedulers)
- [ ] Busy-wait and early-wakeup thresholds tuned for the expected timeout range
- [ ] `hce::priority::scheduler` created with a real-time base policy
- [ ] Application work scheduled onto the appropriate logical priority levels
- [ ] Timer metrics (`get_ticks`) monitored during validation
- [ ] Optional: CPU isolation and affinity applied

With the above configuration the timer service can deliver low-jitter timeouts and prioritized coroutines can preempt ordinary work, giving soft real-time behavior on a PREEMPT_RT system.
