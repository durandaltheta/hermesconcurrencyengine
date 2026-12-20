# HCEC — Hermes Concurrency Engine C API

## Purpose

**hcec** is a thin, C-callable shim over the Hermes Concurrency Engine (HCE). It exposes the core concurrency primitives of HCE (scheduling, scopes, channels, timers, networking, IPC, modules, and blocking offload) as a pure C API.

The primary motivation for this layer is **language interop**. Because the public surface is a stable C ABI (opaque handles, function pointers, and plain data), any language that can call C can drive HCE coroutines and behaviors without needing a C++ compiler or C++ runtime knowledge. Typical uses include:

- Embedding HCE inside a C codebase.
- Calling HCE from languages that offer C FFI (Rust, Go, Python via ctypes/cffi, Zig, Nim, etc.).
- Building higher-level language bindings on top of a small, well-defined C surface.
- Sharing concurrency infrastructure between C++ and non-C++ components in the same process.

The shim deliberately does **not** initialize or tear down the HCE framework. The process must already have an active `hce::lifecycle` (normally created by a small C++ translation unit that calls `hce::initialize()` and keeps the lifecycle alive for the lifetime of the process). This keeps the C API free of C++ construction/destruction concerns and makes the ownership model explicit.

### Design model

- Almost every operation returns an **`hce_awt_t`** (an opaque, move-only awaitable).
- Awaitables are consumed by either `hce_scope_add` or `hce_join`.
- Nothing is detached by default; explicit `hce_detach` is provided when fire-and-forget is desired.
- **`hce_join` is the only function that blocks a C thread.** All other functions are non-blocking and return an awaitable (or a handle).
- When an awaitable yields a value, `hce_join` returns a `void*` that must later be released with `hce_destroy_result`. Use `hce_result_ptr` to obtain a stable pointer to the stored value.

## Usage

### Prerequisites

1. Build and link against the HCE library (including the `hcec` sources).
2. Ensure a C++ translation unit in the process calls `hce::initialize()` (and keeps the returned lifecycle object alive).
3. Include `hcec/hcec.h`.

### Basic scheduling and joining

```c
#include "hcec/hcec.h"

void work(void* arg) {
    int* counter = (int*)arg;
    if (counter) (*counter)++;
}

int main(void) {
    int value = 10;
    hce_awt_t awt = hce_schedule(work, &value);   // or hce_threadpool_schedule
    void* result = hce_join(awt);                 // blocks until work finishes
    hce_destroy_result(result);
    // value is now 11
    return 0;
}
```

### Scopes (structured concurrency)

```c
hce_scope_t scope = hce_scope_create();
hce_scope_add(scope, hce_schedule(work, &a));
hce_scope_add(scope, hce_threadpool_schedule(work, &b));
hce_awt_t all = hce_scope_await(scope);   // completes when every added awaitable finishes
hce_join(all);
hce_scope_destroy(scope);
```

### Channels (`hce::chan<void*>`)

```c
hce_chan_t ch = hce_chan_make(0);   // 0 = unbuffered, >0 = buffered, <0 = unlimited

void* received = NULL;

// Both sides must be started before either is joined on an unbuffered channel.
// hce_chan_recv writes the value into *out on success and the awaitable
// yields a non-NULL result (true) on success.
hce_awt_t recv_awt = hce_chan_recv(ch, &received);
hce_awt_t send_awt = hce_chan_send(ch, (void*)0x42);

void* success = hce_join(recv_awt);   // non-NULL on success
hce_join(send_awt);
hce_destroy_result(success);

// received now holds the value (0x42)
hce_chan_close(ch);
hce_chan_destroy(ch);
```

`hce_chan_recv` returns an awaitable that completes with a non-NULL result on success and writes the received `void*` into the caller-supplied `void**`. This matches the out-parameter style of `hce_chan_try_recv` and avoids relying on the join result box for the payload.

Non-blocking variants return `1` (success), `0` (would block), or `-1` (closed/error). On success, `hce_chan_try_recv` writes the value to `*val`.


### Timers and sleep

```c
hce_awt_t sleep_awt = hce_sleep_us(8000);   // 8 ms
hce_join(sleep_awt);

const int sid = 42;
hce_awt_t timer = hce_timer_start_us(sid, 20000);
// ... optionally hce_timer_cancel(sid);
void* res = hce_join(timer);
hce_destroy_result(res);
```

### Blocking offload

```c
void blocking_work(void* arg) {
    // may block the OS thread
    int* v = (int*)arg;
    *v = 99;
}

hce_awt_t awt = hce_block(blocking_work, &value);
hce_join(awt);
```

### Networking (TCP/UDP)

```c
hce_address_t addr = { .host = "127.0.0.1", .port = 8080, .type = HCE_NET_TCP };
hce_awt_t conn_awt = hce_net_connect(&addr);
// result of join is an hce_conn_t (or NULL on failure)
// use hce_conn_send / hce_conn_recv, then hce_conn_destroy
```

Similar patterns exist for `hce_net_listen` / `hce_net_accept`, IPC (`hce_ipc_host` / `hce_ipc_join`), and dynamic modules (`hce_module_import`).

### Callbacks and composition

```c
void on_done(void* user_arg, void* awt_result) {
    // awt_result is the value produced by the preceding awaitable
}

hce_awt_t work = hce_schedule(some_work, arg);
hce_awt_t cb   = hce_schedule_callback(work, on_done, user_arg);
hce_join(cb);   // completes after both the work and the callback finish
```

### Resource management rules

- Every `hce_awt_t` must be consumed exactly once by `hce_join`, `hce_scope_add`, `hce_detach`, or `hce_destroy_awt`.
- Every non-NULL result returned by `hce_join` must be passed to `hce_destroy_result`.
- Handles (`hce_chan_t`, `hce_conn_t`, `hce_scope_t`, etc.) have explicit destroy functions and must not be used after destruction.
- The C API never starts or stops the HCE lifecycle; that remains the responsibility of C++ code.

## Interop notes

Because the API consists solely of opaque pointers, C function pointers, and POD types, it is straightforward to wrap from other languages:

- **Rust**: `extern "C"` declarations + safe wrappers that enforce the ownership rules.
- **Python**: `ctypes` or `cffi` bindings.
- **Go**: `cgo`.
- **Zig / Nim / D / etc.**: direct C ABI import.

The awaitable + join / scope model maps cleanly onto the structured-concurrency or future/promise patterns of the host language, while still allowing the host to stay entirely in C or the foreign language for the business logic.

## Status

The C API is under active development in PR #25. The header, implementation, and unit tests exercise the core scheduling, scope, channel, timer, and blocking paths. Networking and IPC coverage continues to evolve.

`hce_chan_recv` takes a `void**` out-parameter and yields a non-NULL result on success; the received value is written to `*out`. Always consult the latest `inc/hcec/hcec.h` for the authoritative function signatures.
