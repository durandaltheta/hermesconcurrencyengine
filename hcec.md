# HCEC — Hermes Concurrency Engine C API

## Purpose

**hcec** is a thin, C-callable shim over the Hermes Concurrency Engine (HCE). It exposes the core concurrency primitives of HCE (scheduling, scopes, channels, timers, networking, IPC, modules, and blocking offload) as a pure C API.

The primary motivation for this layer is **language interop**. Because the public surface is a stable C ABI (opaque handles, function pointers, and plain data), any language that can call C can drive HCE coroutines and behaviors without needing a C++ compiler or C++ runtime knowledge. Typical uses include:

- Embedding HCE inside a C codebase.
- Calling HCE from languages that offer C FFI (Rust, Go, Python via ctypes/cffi, Zig, Nim, etc.).
- Building higher-level language bindings on top of a small, well-defined C surface.
- Sharing concurrency infrastructure between C++ and non-C++ components in the same process.

The shim deliberately does **not** initialize or tear down the HCE framework. The process must already have an active `hce::lifecycle` (normally created by a small C++ translation unit that calls `hce::initialize()` and keeps the lifecycle object alive for the lifetime of the process). This keeps the C API free of C++ construction/destruction concerns and makes the ownership model explicit.

### Design model

- Almost every operation is non-blocking and returns an **`hce_awt_t`** (an opaque, move-only awaitable).
- Awaitables are consumed **exactly once** by `hce_join`, `hce_scope_add`, `hce_detach`, `hce_destroy_awt`, or by being boxed with `hce_box_awt` and returned from a scheduled function (where the engine consumes it as part of recursive/suspending scheduling).
- Nothing is detached by default; call `hce_detach` explicitly for fire-and-forget execution.
- **`hce_join` is the only function that blocks a C thread.** All other functions are non-blocking and return an awaitable or handle.

## Ownership & boxed allocations

Understanding the ownership rules makes writing leak-free C and FFI bindings straightforward:

1. **Awaitables (`hce_awt_t`)**
   - Move-only handle. Every non-NULL `hce_awt_t` must be consumed exactly once.
   - Using an `hce_awt_t` after it has been consumed is undefined behavior.

2. **Boxed results (`hce_box_t`)**
   - A box may contain either a final `void*` value or an `hce_awt_t` (to be awaited by the engine during recursive scheduling).
   - Void operations and schedules that return a final NULL pointer produce `NULL` from `hce_join()` (no allocation).
   - Valued operations allocate a heap result box and return a non-NULL `hce_box_t` from `hce_join()`. The caller **must** free every non-NULL result box with `hce_destroy_box()`.
   - Call `hce_unbox_ptr(result)` to obtain a pointer to the stored value (e.g. `bool*`, `int*`, `hce_conn_t*`, `hce_acceptor_t*`, `hce_ipc_conn_t*`). That pointer is valid **only** until `hce_destroy_box(result)` is called.
   - For handle-yielding operations, `hce_destroy_box()` frees **only** the result box — **not** the handle stored inside it. Extract the handle before calling `hce_destroy_box()`, and later destroy the handle with its corresponding `*_destroy()` function.
   - Boxes returned by a scheduled `hce_function_t` that report `hce_box_is_awt()` true are owned by the engine; the function must **not** destroy them. The engine extracts the awaitable, destroys the box, co-awaits it, and feeds the result box back into the next call of the function.
   - The final non-awt box returned by the scheduled function is destroyed by the engine after extracting the pointer.
   - Helper constructors: `hce_box_awt(awt)` and `hce_box_ptr(ptr)`. Query helpers: `hce_box_is_awt`, `hce_box_is_ptr`, `hce_unbox_awt`, `hce_unbox_ptr`.

3. **Channels**
   - Channels transport opaque `void*` values (`hce::chan<void*>`). The channel does **not** own or free the pointed-to memory; payload ownership is entirely external.

4. **I/O buffers and IPC upgrade**
   - Caller-supplied buffers passed to `hce_conn_send`/`hce_conn_recv` and `hce_ipc_send`/`hce_ipc_recv` (and `out` passed to `hce_chan_recv`) must remain valid until the returned awaitable completes.
   - `hce_ipc_host(tcp)` and `hce_ipc_join(tcp)` **immediately consume and destroy** the `hce_conn_t` handle (even if the IPC handshake later fails). Do not call `hce_conn_destroy(tcp)` afterwards.

5. **Timer SIDs**
   - `hce_timer_start_us(sid, us)` stores `sid → hce::sid` in a spinlock-protected map.
   - Entries are **automatically reclaimed** when the timer completes (timeout or cancellation).
   - Call `hce_timer_destroy_sid(sid)` to explicitly cancel and reclaim an entry immediately (for example, if you discarded a timer's awaitable with `hce_destroy_awt`). `hce_timer_sid_count()` reports the number of tracked entries.

## Coarse error reporting

HCEC provides a thread-local coarse error mechanism:

- `hce_error_t hce_last_error(void)` — coarse error category (`HCE_OK`, `HCE_ERR_INVALID_ARG`, `HCE_ERR_CLOSED`, `HCE_ERR_IO`, `HCE_ERR_SYSTEM`, `HCE_ERR_EXCEPTION`, `HCE_ERR_UNKNOWN`).
- `int hce_last_sys_error(void)` — underlying `std::error_code::value()` (e.g. POSIX `errno`) when applicable, or `0`.
- `const char* hce_last_error_message(void)` — NUL-terminated descriptive message (`""` when `HCE_OK`, never `NULL`). Valid on the calling thread until the next `hcec` call that updates or clears error state.
- `void hce_clear_error(void)` — resets the calling thread's error state to `HCE_OK`.

Async errors that occur on scheduler or worker threads (such as network/IPC `std::error_code` failures, closed channels, or C++ exceptions) are captured on the awaitable and **automatically propagated** into the calling thread's last-error state when `hce_join` returns. During recursive scheduling, the error is also installed into the thread-local state before the scheduled function is re-invoked with the result box, so the function can observe it via `hce_last_error()`.

Destroy and query helpers (`hce_destroy_*`, `hce_unbox_ptr`, `hce_last_error*`, `hce_timer_destroy_sid`, `hce_timer_sid_count`) do **not** clobber the calling thread's last error, so you can safely free a result box before inspecting `hce_last_error()`:

```c
hce_box_t box = hce_join(hce_net_connect(&addr));
hce_conn_t conn = box ? *(hce_conn_t*)hce_unbox_ptr(box) : NULL;
hce_destroy_box(box);
if (!conn) {
    fprintf(stderr, "connect failed (err=%d sys=%d): %s\n",
            hce_last_error(), hce_last_sys_error(), hce_last_error_message());
}
```

## Usage

### Prerequisites

1. Build and link against the HCE library (including the `hcec` target).
2. Ensure a C++ translation unit in the process calls `hce::initialize()` (and keeps the returned lifecycle object alive).
3. Include `hcec/hcec.h`.

### Function signature for scheduled work

Scheduled functions have the type:

```c
typedef hce_box_t (*hce_function_t)(void* arg, hce_box_t prev);
```

- On the first call, `prev` is `NULL`.
- While the function returns a box for which `hce_box_is_awt()` is true, the engine extracts the awaitable, destroys the box, co-awaits it, and calls the function again with the result box of that await.
- When the function returns a non-awt box (or `NULL`), the engine extracts the pointer via `hce_unbox_ptr`, destroys the box, and the scheduled coroutine completes with that pointer.
- Returning `NULL` (or a box containing a NULL pointer) produces a void-style completion (`hce_join` returns `NULL`).

### Basic scheduling and joining

```c
#include "hcec/hcec.h"

hce_box_t work(void* arg, hce_box_t /*prev*/) {
    int* counter = (int*)arg;
    if (counter) (*counter)++;
    return NULL;   // final NULL pointer → void completion
}

int main(void) {
    int value = 10;
    hce_awt_t awt = hce_schedule(work, &value);   // or hce_threadpool_schedule
    hce_join(awt);                                // returns NULL
    // value is now 11
    return 0;
}
```

### Recursive / suspending scheduling

A scheduled function can suspend by returning an awaitable box. The engine co-awaits it and re-invokes the function with the result.

```c
struct state {
    int* v;
    int phase;
};

hce_box_t multi_step(void* arg, hce_box_t prev) {
    struct state* st = arg;
    if (st->phase == 0) {
        st->phase = 1;
        // Suspend on another scheduled work
        return hce_box_awt(hce_schedule(work, st->v));
    }
    // prev is the result box of the inner awaitable (owned by us here;
    // destroy it if non-NULL, or the engine will if we return it as final)
    if (prev) hce_destroy_box(prev);
    return NULL;   // done
}

// Usage:
// struct state st = { .v = &value, .phase = 0 };
// hce_join(hce_schedule(multi_step, &st));
```

The same pattern works with channels, timers, network operations, etc.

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
// Both hce_chan_send and hce_chan_recv yield a boxed bool (true = success,
// false = channel closed with HCE_ERR_CLOSED).
hce_awt_t recv_awt = hce_chan_recv(ch, &received);
hce_awt_t send_awt = hce_chan_send(ch, (void*)0x42);

hce_box_t recv_box = hce_join(recv_awt);
hce_box_t send_box = hce_join(send_awt);
bool recv_ok = recv_box && *(bool*)hce_unbox_ptr(recv_box);
bool send_ok = send_box && *(bool*)hce_unbox_ptr(send_box);
hce_destroy_box(recv_box);
hce_destroy_box(send_box);

// received now holds (void*)0x42 (caller owns any pointed-to memory)
hce_chan_close(ch);
hce_chan_destroy(ch);
```

Non-blocking variants return `1` (success), `0` (would block), or `-1` (closed / invalid argument, setting `HCE_ERR_CLOSED` or `HCE_ERR_INVALID_ARG`). On success, `hce_chan_try_recv` writes the value to `*val`.

### Timers and sleep

```c
hce_awt_t sleep_awt = hce_sleep_us(8000);   // 8 ms (void awaitable)
hce_join(sleep_awt);

const int sid = 42;
hce_awt_t timer = hce_timer_start_us(sid, 20000);
// ... optionally hce_timer_cancel(sid);
hce_box_t box = hce_join(timer);
bool timed_out = box && *(bool*)hce_unbox_ptr(box);
hce_destroy_box(box);
// SID 42 has been automatically reclaimed from the internal SID map.
```

### Blocking offload

`hce_block` runs the function once on a dedicated blocking worker. It does **not** support suspension (returning an awt box is an error).

```c
hce_box_t blocking_work(void* arg, hce_box_t /*prev*/) {
    int* v = (int*)arg;
    if (v) *v = 99;
    return NULL;
}

hce_awt_t awt = hce_block(blocking_work, &value);
hce_join(awt);
```

### Networking (TCP/UDP) and IPC

```c
hce_address_t addr = { .host = "127.0.0.1", .port = 8080, .type = HCE_NET_TCP };
hce_box_t conn_box = hce_join(hce_net_connect(&addr));
hce_conn_t conn = conn_box ? *(hce_conn_t*)hce_unbox_ptr(conn_box) : NULL;
hce_destroy_box(conn_box);

if (conn) {
    const char msg[] = "hello";
    hce_box_t sbox = hce_join(hce_conn_send(conn, msg, sizeof(msg)));
    int sret = sbox ? *(int*)hce_unbox_ptr(sbox) : -1;  // 0 = ok, -1 = error
    hce_destroy_box(sbox);
    hce_conn_destroy(conn);
}
```

Similar patterns exist for `hce_net_listen` / `hce_net_accept`, IPC (`hce_ipc_host` / `hce_ipc_join` / `hce_ipc_send` / `hce_ipc_recv`), and dynamic modules (`hce_module_import`).

## Interop notes

Because the API consists solely of opaque pointers, C function pointers, and POD types, it is straightforward to wrap from other languages:

- **Rust**: `extern "C"` declarations + RAII wrappers that enforce the ownership rules.
- **Python**: `ctypes` or `cffi` bindings.
- **Go**: `cgo`.
- **Zig / Nim / D / etc.**: direct C ABI import.

Always consult `inc/hcec/hcec.h` for the authoritative function signatures and ownership contracts.
