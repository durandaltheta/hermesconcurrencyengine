/* hcec.h
 *
 * C API shim for Hermes Concurrency Engine (HCE).
 *
 * Requirements:
 *   - The process must already have an active hce::lifecycle.
 *     This shim does not initialize or shut down the framework.
 *     Compile and link your own C++ translation unit that calls
 *     hce::initialize() and keeps the lifecycle alive.
 *
 * Concurrency model:
 *   - Almost every operation is non-blocking and returns an hce_awt_t
 *     (an opaque, move-only awaitable).
 *   - Nothing is detached by default; call hce_detach() explicitly for
 *     fire-and-forget semantics.
 *   - hce_join() is the ONLY function that blocks a C thread.
 *
 * Ownership & lifetime rules:
 *   1. Awaitables (hce_awt_t):
 *      Every non-NULL hce_awt_t must be consumed EXACTLY ONCE by one of:
 *        - hce_join()
 *        - hce_scope_add()
 *        - hce_detach()
 *        - hce_destroy_awt()
 *        - or by being boxed via hce_box_awt() and then consumed by the
 *          scheduler loop inside hce_schedule / hce_threadpool_schedule
 *      Using an awaitable after it has been consumed is undefined behavior.
 *
 *   2. Boxed results (hce_box_t):
 *      - A box may contain either a void* (final value) or an hce_awt_t
 *        (to be awaited by the engine).
 *      - Void operations and simple schedules that return a final NULL pointer
 *        produce NULL from hce_join() (no allocation).
 *      - Valued operations allocate a heap result box and return a non-NULL
 *        hce_box_t from hce_join(). The caller MUST free every non-NULL result
 *        box with hce_destroy_box().
 *      - Call hce_unbox_ptr(result) to obtain a pointer to the stored value
 *        (e.g., bool*, int*, hce_conn_t*, hce_acceptor_t*, hce_ipc_conn_t*).
 *        That pointer is valid ONLY until hce_destroy_box(result) is called.
 *      - For handle-yielding operations, hce_destroy_box() frees ONLY the
 *        result box — NOT the handle stored inside it. Extract the handle
 *        before calling hce_destroy_box(), and later destroy the handle
 *        with its corresponding *_destroy() function.
 *      - Boxes returned by a scheduled hce_function_t that report
 *        hce_box_is_awt() true are owned by the engine; the function must
 *        not destroy them. The engine extracts the awaitable, destroys the
 *        box, awaits, and feeds the result box back into the next call.
 *      - The final non-awt box returned by the function is destroyed by the
 *        engine after extracting its pointer for the coroutine result.
 *
 *   3. Channels:
 *      Channels transport opaque void* pointers. The channel does NOT own
 *      the pointed-to memory; payload lifetime is external and managed by
 *      the caller.
 *
 *   4. I/O buffers:
 *      Caller-supplied buffers passed to hce_conn_send/recv and
 *      hce_ipc_send/recv must remain valid until the returned awaitable
 *      completes.
 *
 *   5. Timer SIDs:
 *      Timer integer IDs are mapped internally to hce::sid objects under a
 *      spinlock. Entries are automatically reclaimed when the timer completes
 *      (timeout or cancellation). Call hce_timer_destroy_sid() to explicitly
 *      cancel and reclaim an entry (e.g., if its awaitable was discarded with
 *      hce_destroy_awt()).
 *
 * Error reporting:
 *   - Errors are recorded in thread-local storage on the calling thread and
 *     can be queried with hce_last_error(), hce_last_sys_error(), and
 *     hce_last_error_message().
 *   - Async errors that occur on scheduler/worker threads (such as network or
 *     IPC std::error_code failures, closed channels, or C++ exceptions) are
 *     captured on the awaitable and propagated to the calling thread's
 *     thread-local error state when hce_join() returns (and to the callback
 *     thread immediately before a callback runs).
 *   - Destroy and query helpers (hce_destroy_*, hce_unbox_ptr,
 *     hce_last_error*) do NOT overwrite or clear the calling thread's last
 *     error, so you may inspect errors after freeing a result box.
 */

#ifndef HCEC_H
#define HCEC_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

/* ------------------------------------------------------------------ */
/*  Opaque types                                                      */
/* ------------------------------------------------------------------ */

typedef struct hce_awt_s*        hce_awt_t;
typedef struct hce_box_s*        hce_box_t;   /* result box from hce_join */
typedef struct hce_scope_s*      hce_scope_t;
typedef struct hce_chan_s*       hce_chan_t;
typedef struct hce_conn_s*       hce_conn_t;
typedef struct hce_acceptor_s*   hce_acceptor_t;
typedef struct hce_ipc_conn_s*   hce_ipc_conn_t;

/* ------------------------------------------------------------------ */
/*  Function pointer types                                            */
/* ------------------------------------------------------------------ */

/* Scheduled function: receives user arg and previous result box (NULL on first call).
 * Returns a box that is either an awaitable (engine will co_await it and call again)
 * or a final pointer value (engine stops and co_returns the unboxed pointer). */
typedef hce_box_t (*hce_function_t)(void*, hce_box_t);

/* ------------------------------------------------------------------ */
/*  Coarse error reporting (thread-local)                             */
/* ------------------------------------------------------------------ */

typedef enum {
    HCE_OK = 0,
    HCE_ERR_INVALID_ARG,   /* NULL pointer, invalid handle, or out-of-range size */
    HCE_ERR_CLOSED,        /* Channel or endpoint is closed */
    HCE_ERR_IO,            /* Network or IPC I/O failure (see hce_last_sys_error) */
    HCE_ERR_SYSTEM,        /* OS / module / framework failure */
    HCE_ERR_EXCEPTION,     /* C++ exception caught at the C ABI boundary */
    HCE_ERR_UNKNOWN        /* Unclassified error */
} hce_error_t;

/* Returns the coarse error code for the most recent operation on the calling
 * thread (HCE_OK if no error occurred). Does not modify error state. */
hce_error_t hce_last_error(void);

/* Returns the underlying platform/std::error_code integer value (e.g. errno)
 * associated with the last error on the calling thread, or 0 if none.
 * Does not modify error state. */
int hce_last_sys_error(void);

/* Returns a NUL-terminated descriptive message for the last error on the
 * calling thread ("" when HCE_OK; never returns NULL).
 * The returned pointer remains valid on the calling thread until the next
 * hcec operation that updates or clears error state on that thread. */
const char* hce_last_error_message(void);

/* Resets the calling thread's error state to HCE_OK / 0 / "". */
void hce_clear_error(void);

/* ------------------------------------------------------------------ */
/*  The only thread-blocking primitive & result/awaitable lifecycle   */
/* ------------------------------------------------------------------ */

/* Blocks the calling thread until the awaitable completes.
 *
 * Consumes and destroys `awt`.
 * Propagates any async error recorded on `awt` into the calling thread's
 * last-error state.
 *
 * Returns:
 *   - NULL for void awaitables (or if `awt` is NULL/invalid, with
 *     HCE_ERR_INVALID_ARG set).
 *   - A heap-allocated result box (non-NULL hce_box_t) for valued awaitables.
 *     The caller MUST free it with hce_destroy_box().
 */
hce_box_t hce_join(hce_awt_t awt);

/* Frees a result box returned by hce_join(). Safe to pass NULL.
 * Does NOT free any handle (e.g. hce_conn_t) stored inside the box.
 * Does NOT modify the calling thread's last-error state. */
void hce_destroy_box(hce_box_t result);

/* Box constructors. Caller owns the returned box and must eventually
 * destroy it with hce_destroy_box() unless it is returned from a scheduled
 * function (in which case the engine takes ownership). */
hce_box_t hce_box_awt(hce_awt_t awt);
hce_box_t hce_box_ptr(void* ptr);

bool hce_box_is_awt(hce_box_t box);
bool hce_box_is_ptr(hce_box_t box);

/* Extract the awaitable from an awt box. Returns NULL if not an awt box.
 * Does NOT consume/destroy the box; caller still owns the box. */
hce_awt_t hce_unbox_awt(hce_box_t box);

/* Returns a pointer to the value stored inside a non-NULL result box
 * (or NULL if `result` is NULL, an awt box, or void).
 *
 * The returned pointer is valid ONLY until hce_destroy_box(result).
 * For handle results (hce_conn_t, hce_acceptor_t, hce_ipc_conn_t), the
 * returned pointer is the address of the stored handle (e.g. hce_conn_t*);
 * dereference it to obtain the handle.
 * Does NOT modify the calling thread's last-error state. */
void* hce_unbox_ptr(hce_box_t result);


/* Destroys an unconsumed hce_awt_t without joining it. Safe to pass NULL.
 * Note: For timers discarded with hce_destroy_awt(), call
 * hce_timer_destroy_sid() to reclaim the SID map entry immediately.
 * Does NOT modify the calling thread's last-error state. */
void hce_destroy_awt(hce_awt_t awt);

/* Detaches an awaitable for fire-and-forget execution and destroys the
 * hce_awt_t handle (it can no longer be joined). Safe to pass NULL. */
void hce_detach(hce_awt_t awt);

/* ------------------------------------------------------------------ */
/*  Scopes (structured concurrency)                                   */
/* ------------------------------------------------------------------ */

/* Creates a new empty scope. Caller owns the handle and must destroy it
 * with hce_scope_destroy(). */
hce_scope_t hce_scope_create(void);

/* Destroys a scope and any unawaited hce_awt_t handles still inside it.
 * Safe to pass NULL. Does NOT modify the calling thread's last-error state. */
void hce_scope_destroy(hce_scope_t scope);

/* Transfers ownership of `awt` into `scope`.
 * If `scope` is NULL, sets HCE_ERR_INVALID_ARG and does NOT consume `awt`.
 * If `awt` is NULL, sets HCE_ERR_INVALID_ARG and does nothing. */
void hce_scope_add(hce_scope_t scope, hce_awt_t awt);

/* Drains all awaitables currently in `scope` and returns a void awaitable
 * that completes when every one of them has completed. Non-blocking.
 * If any child awaitable failed, the first error is propagated when the
 * returned awaitable is joined.
 * Returns NULL (with HCE_ERR_INVALID_ARG) if `scope` is NULL. */
hce_awt_t hce_scope_await(hce_scope_t scope);

/* ------------------------------------------------------------------ */
/*  Scheduling                                                        */
/* ------------------------------------------------------------------ */

/* Schedules a C function on the default HCE scheduler or threadpool.
 *
 * The function is invoked at least once with (arg, NULL). While the returned
 * box satisfies hce_box_is_awt(), the engine extracts the awaitable, destroys
 * the box, co_awaits it, and invokes the function again with the result box
 * of that await. When a non-awt box is returned, the engine extracts the
 * pointer via hce_unbox_ptr, destroys the box, and the scheduled coroutine
 * co_returns that pointer.
 *
 * The returned awaitable, when joined, yields a box containing that final
 * pointer (or NULL if the final pointer was NULL).
 *
 * `f` may be NULL (completes immediately as a no-op, join returns NULL).
 */
hce_awt_t hce_schedule(hce_function_t f, void* arg);
hce_awt_t hce_threadpool_schedule(hce_function_t f, void* arg);

/* ------------------------------------------------------------------ */
/*  Blocking offload (hce::block)                                     */
/* ------------------------------------------------------------------ */

/* Runs a C function on a dedicated blocking worker thread.
 * The function is called once with (arg, NULL).
 *
 * Return value:
 *   - If the function returns a pointer box (hce_box_ptr), the unboxed
 *     pointer becomes the result of the awaitable. hce_join() yields a
 *     box containing that pointer, or NULL if the pointer was NULL
 *     (void-style completion or explicit null).
 *   - If the function returns an awt box, that is an error (blocking
 *     offload does not support suspension); the awaitable is destroyed,
 *     HCE_ERR_INVALID_ARG is recorded, and the result is NULL.
 *   - If f is NULL, the operation completes immediately with a NULL result.
 *
 * Safe to call from a coroutine or from a plain C thread. */
hce_awt_t hce_block(hce_function_t f, void* arg);

/* ------------------------------------------------------------------ */
/*  Channels (hce::chan<void*>)                                       */
/* ------------------------------------------------------------------ */

/* Creates a channel transporting opaque void* values.
 *   capacity == 0 : unbuffered (rendezvous)
 *   capacity  > 0 : bounded buffer of `capacity` slots
 *   capacity  < 0 : unlimited buffer
 * The channel does NOT take ownership of payload memory.
 * Caller must destroy the handle with hce_chan_destroy(). */
hce_chan_t hce_chan_make(int capacity);

/* Destroys a channel handle. Safe to pass NULL.
 * Does NOT modify the calling thread's last-error state. */
void hce_chan_destroy(hce_chan_t chan);

/* Closes a channel, waking any blocked senders/receivers. */
void hce_chan_close(hce_chan_t chan);

/* Returns true if `chan` is NULL or closed. */
bool hce_chan_closed(hce_chan_t chan);

/* Async send / receive on a channel.
 * Both return a valued awaitable yielding a boxed `bool` (must be freed
 * with hce_destroy_box):
 *   *(bool*)hce_unbox_ptr(box) == true  : operation succeeded
 *   *(bool*)hce_unbox_ptr(box) == false : channel was closed (HCE_ERR_CLOSED)
 *
 * For hce_chan_recv: on success, if `out` is non-NULL, the received void*
 * is written to *out. `out` must remain valid until the awaitable completes.
 * Returns NULL (with HCE_ERR_INVALID_ARG) if `chan` is NULL.
 */
hce_awt_t hce_chan_send(hce_chan_t chan, void* val);
hce_awt_t hce_chan_recv(hce_chan_t chan, void** out);

/* Non-blocking channel operations. Return codes:
 *   1 = success (for try_recv, received pointer is written to *val)
 *   0 = would block (not an error; clears last error)
 *  -1 = closed (HCE_ERR_CLOSED) or invalid argument (HCE_ERR_INVALID_ARG)
 */
int hce_chan_try_send(hce_chan_t chan, void* val);
int hce_chan_try_recv(hce_chan_t chan, void** val);

/* ------------------------------------------------------------------ */
/*  Timers                                                            */
/* ------------------------------------------------------------------ */

/* Returns a void awaitable (hce_join returns NULL) that completes after
 * `us` microseconds. */
hce_awt_t hce_sleep_us(uint64_t us);

/* Starts a cancellable timer associated with integer ID `sid` for `us`
 * microseconds.
 *
 * Returns a valued awaitable yielding a boxed `bool` (must be freed with
 * hce_destroy_box):
 *   *(bool*)hce_unbox_ptr(box) == true  : timer timed out
 *   *(bool*)hce_unbox_ptr(box) == false : timer was cancelled
 *
 * SID lifetime:
 *   The internal map entry for `sid` is created synchronously before this
 *   function returns and is automatically reclaimed when the timer completes
 *   (whether joined, scoped, or detached). If a new timer is started with an
 *   existing `sid`, the map tracks the newer timer and the older timer's
 *   completion will not erase the newer entry.
 */
hce_awt_t hce_timer_start_us(int sid, uint64_t us);

/* Attempts to cancel the timer currently associated with `sid`.
 * Returns true if the timer was running and cancelled, false otherwise. */
bool hce_timer_cancel(int sid);

/* Returns true if a timer associated with `sid` is currently running. */
bool hce_timer_running(int sid);

/* Explicitly cancels (if still running) and removes `sid` from the internal
 * SID map. Safe to call even if `sid` is not present. Does NOT modify
 * the calling thread's last-error state. */
void hce_timer_destroy_sid(int sid);

/* Returns the number of entries currently held in the internal SID map
 * (useful for diagnostics and verifying SID reclamation). Does NOT modify
 * the calling thread's last-error state. */
size_t hce_timer_sid_count(void);

/* ------------------------------------------------------------------ */
/*  Modules                                                           */
/* ------------------------------------------------------------------ */

/* Imports a shared library module at `path` and runs its start(context).
 * Returns a valued awaitable yielding a boxed `int` (the module's start()
 * return code; must be freed with hce_destroy_box).
 * Returns NULL with HCE_ERR_INVALID_ARG if `path` is NULL/empty, or
 * HCE_ERR_SYSTEM if an explicit filesystem path does not exist. */
hce_awt_t hce_module_import(const char* path, void* context);

/* ------------------------------------------------------------------ */
/*  Networking                                                        */
/* ------------------------------------------------------------------ */

typedef enum {
    HCE_NET_TCP = 0,
    HCE_NET_UDP = 1
} hce_net_type_t;

typedef struct {
    const char*    host;   /* NULL or "" = any */
    uint16_t       port;
    hce_net_type_t type;
} hce_address_t;

/* Async connect / listen / accept.
 *
 * All three return a valued awaitable yielding a boxed handle:
 *   - hce_net_connect : boxed hce_conn_t     (NULL on failure, HCE_ERR_IO)
 *   - hce_net_listen  : boxed hce_acceptor_t (NULL on failure, HCE_ERR_IO)
 *   - hce_net_accept  : boxed hce_conn_t     (NULL on failure, HCE_ERR_IO)
 *
 * Extract the handle with *(hce_conn_t*)hce_unbox_ptr(box) (or
 * hce_acceptor_t*), then free the box with hce_destroy_box(box).
 * The extracted handle is owned by the caller and must be destroyed with
 * hce_conn_destroy() / hce_acceptor_destroy() (or consumed by hce_ipc_*).
 *
 * Returns NULL immediately (with HCE_ERR_INVALID_ARG) if `addr` or `acc`
 * is NULL.
 */
hce_awt_t hce_net_connect(const hce_address_t* addr);
hce_awt_t hce_net_listen(const hce_address_t* addr, int backlog);
hce_awt_t hce_net_accept(hce_acceptor_t acc);

/* Destroys a network connection or acceptor handle. Safe to pass NULL.
 * Does NOT modify the calling thread's last-error state. */
void hce_conn_destroy(hce_conn_t conn);
void hce_acceptor_destroy(hce_acceptor_t acc);

/* Async send / receive on a network connection.
 * Caller's buffer (`data` / `buf`) must remain valid until the awaitable
 * completes.
 *
 * Both return a valued awaitable yielding a boxed `int` (must be freed
 * with hce_destroy_box):
 *   - hce_conn_send : 0 on success, -1 on error (HCE_ERR_IO + sys error)
 *   - hce_conn_recv : >= 0 bytes read (0 on EOF), -1 on error (HCE_ERR_IO)
 *
 * Returns NULL immediately (with HCE_ERR_INVALID_ARG) if `conn` is NULL,
 * if `len > 0` and `data`/`buf` is NULL, or (for recv) if `len > INT_MAX`.
 */
hce_awt_t hce_conn_send(hce_conn_t conn, const void* data, size_t len);
hce_awt_t hce_conn_recv(hce_conn_t conn, void* buf, size_t len);

/* ------------------------------------------------------------------ */
/*  Interprocess (shared-memory IPC upgraded from TCP)                */
/* ------------------------------------------------------------------ */

/* Upgrades an established TCP connection into a shared-memory IPC channel.
 *
 * IMPORTANT: Both functions IMMEDIATELY consume and destroy `tcp` (even if
 * the IPC handshake later fails). Do NOT call hce_conn_destroy(tcp) after
 * passing it to hce_ipc_host() or hce_ipc_join().
 *
 * Returns a valued awaitable yielding a boxed hce_ipc_conn_t (NULL on error,
 * with HCE_ERR_IO + sys error). Free the box with hce_destroy_box(), and
 * destroy any non-NULL handle with hce_ipc_destroy().
 * Returns NULL immediately (with HCE_ERR_INVALID_ARG) if `tcp` is NULL.
 */
hce_awt_t hce_ipc_host(hce_conn_t tcp);
hce_awt_t hce_ipc_join(hce_conn_t tcp);

/* Destroys an IPC connection handle. Safe to pass NULL.
 * Does NOT modify the calling thread's last-error state. */
void hce_ipc_destroy(hce_ipc_conn_t ipc);

/* Async send / receive on an IPC connection.
 * Caller's buffer (`data` / `buf`) must remain valid until the awaitable
 * completes.
 *
 * Both return a valued awaitable yielding a boxed `int` (must be freed
 * with hce_destroy_box):
 *   - hce_ipc_send : 0 on success, -1 on error (HCE_ERR_IO + sys error)
 *   - hce_ipc_recv : >= 0 bytes read (0 on EOF), -1 on error (HCE_ERR_IO)
 *
 * Returns NULL immediately (with HCE_ERR_INVALID_ARG) if `ipc` is NULL,
 * if `len > 0` and `data`/`buf` is NULL, or (for recv) if `len > INT_MAX`.
 */
hce_awt_t hce_ipc_send(hce_ipc_conn_t ipc, const void* data, size_t len);
hce_awt_t hce_ipc_recv(hce_ipc_conn_t ipc, void* buf, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* HCEC_H */
