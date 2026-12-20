/* hcec.h
 *
 * C API shim for Hermes Concurrency Engine.
 *
 * Requirements:
 *   - The process must already have an active hce::lifecycle.
 *     This shim does not initialize or shut down the framework.
 *     Compile and link your own C++ translation unit that calls
 *     hce::initialize() and keeps the lifecycle alive.
 *
 * Model:
 *   - Almost every operation returns an hce_awt_t (move-only awaitable).
 *   - Awaitables are consumed by hce_scope_add or by hce_join.
 *   - Nothing is detached by default.
 *   - hce_join is the only function that blocks a C thread.
 *
 * Result convention (when an awaitable yields a value):
 *   hce_join returns a void* to the result (or NULL for void).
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
typedef struct hce_scope_s*      hce_scope_t;
typedef struct hce_chan_s*       hce_chan_t;
typedef struct hce_conn_s*       hce_conn_t;
typedef struct hce_acceptor_s*   hce_acceptor_t;
typedef struct hce_ipc_conn_s*   hce_ipc_conn_t;

/* ------------------------------------------------------------------ */
/*  Function pointer types                                            */
/* ------------------------------------------------------------------ */

typedef void (*hce_function_t)(void*);
typedef void (*hce_function2_t)(void*, void*);   /* arg, result */

/* ------------------------------------------------------------------ */
/*  The only thread-blocking primitive                                */
/* ------------------------------------------------------------------ */

/* Blocks the calling thread until the awaitable completes.
 *
 * This is a special function. All other functions in this header
 * are non-blocking and return an hce_awt_t (or a handle).
 *
 * Consumes the awaitable.
 * Returns a pointer to the result (or NULL for void).
 */
void* hce_join(hce_awt_t awt);

/// destroy any void* value returned by hce_join() (or other mechanisms internally)
void  hce_destroy_result(void* result);

/// For a non-void result box returned by hce_join, returns a pointer to the
/// stored value (or NULL). The pointer is valid until hce_destroy_result.
/// For pointer results (handles), the returned pointer is the address of the
/// stored pointer; dereference it to get the handle.
void* hce_result_ptr(void* result);

/// destroy any hce_awt_t
void  hce_destroy_awt(hce_awt_t awt);

/* ------------------------------------------------------------------ */
/*  Scopes                                                            */
/* ------------------------------------------------------------------ */

hce_scope_t hce_scope_create(void);
void        hce_scope_destroy(hce_scope_t scope);

/* Takes ownership of the awaitable. */
void hce_scope_add(hce_scope_t scope, hce_awt_t awt);

/* Returns an awaitable that completes when every awaitable
 * previously added to the scope has completed.
 * Non-blocking.
 */
hce_awt_t hce_scope_await(hce_scope_t scope);

/* ------------------------------------------------------------------ */
/*  Scheduling                                                        */
/* ------------------------------------------------------------------ */

/* Schedules a C function. Returns an awaitable that completes
 * when the function returns.
 */
hce_awt_t hce_schedule(hce_function_t f, void* arg);
hce_awt_t hce_threadpool_schedule(hce_function_t f, void* arg);

/* 
 * Awaits the `awt` then schedules `done` with the result of `awt` as the second argument. 
 *
 * This and hce_scope_await are the primary mechanisms for awaiting the result 
 * of some operation.
 *
 * `awt` parameter is automatically passed to hce_destroy_awt() after getting
 * the result and `awt_result` to `hce_destroy()` after 
 * `done(done_arg, awt_result) returns.
 *
 * The returned awaitable can be awaited by other mechanisms to join with the 
 * callback completing.
 */
hce_awt_t hce_schedule_callback(hce_awt_t awt, hce_function2_t done, void* done_arg);
hce_awt_t hce_threadpool_schedule_callback(hce_awt_t awt, hce_function2_t done, void* done_arg);

/**
 * Detach and destroy an awaitable (can no longer be joined)
 */
void hce_detach(hce_awt_t awt);


/* ------------------------------------------------------------------ */
/*  Blocking offload (hce::block)                                     */
/* ------------------------------------------------------------------ */

/* Runs a C function on a dedicated blocking worker thread.
 * Returns an awaitable that completes when the function returns.
 * Safe to call from a coroutine or from a plain C thread.
 */
hce_awt_t hce_block(hce_function_t f, void* arg);

/* ------------------------------------------------------------------ */
/*  Channels (hce::chan<void*>)                                       */
/* ------------------------------------------------------------------ */

hce_chan_t hce_chan_make(int capacity);   /* 0=unbuffered, <0=unlimited, >0=buffered */
void       hce_chan_destroy(hce_chan_t chan);

void hce_chan_close(hce_chan_t chan);
bool hce_chan_closed(hce_chan_t chan);

/* These return awaitables that yield a non-NULL result on success.
 * hce_chan_recv writes the received value to *out on success.
 */
hce_awt_t hce_chan_send(hce_chan_t chan, void* val);
hce_awt_t hce_chan_recv(hce_chan_t chan, void** out);

/* Non-blocking variants. Return codes:
 *   1  = success
 *   0  = would block
 *  -1  = closed / error
 * For try_recv, on success the value is written to *val.
 */
int hce_chan_try_send(hce_chan_t chan, void* val);
int hce_chan_try_recv(hce_chan_t chan, void** val);

/* ------------------------------------------------------------------ */
/*  Timers                                                            */
/* ------------------------------------------------------------------ */

/* Awaitable completes when the sleep finishes. */
hce_awt_t hce_sleep_us(uint64_t us);

/* Awaitable yields a bool (true = timed out, false = cancelled). */
hce_awt_t hce_timer_start_us(int sid, uint64_t us);
bool      hce_timer_cancel(int sid);
bool      hce_timer_running(int sid);

/* ------------------------------------------------------------------ */
/*  Modules                                                           */
/* ------------------------------------------------------------------ */

/* Awaitable yields an int (module start() return code). */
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

/* Awaitables yield the handle (or NULL on error). */
hce_awt_t hce_net_connect(const hce_address_t* addr);
hce_awt_t hce_net_listen(const hce_address_t* addr, int backlog);
hce_awt_t hce_net_accept(hce_acceptor_t acc);

void hce_conn_destroy(hce_conn_t conn);
void hce_acceptor_destroy(hce_acceptor_t acc);

/* Awaitables yield an int: >=0 bytes, <0 error. */
hce_awt_t hce_conn_send(hce_conn_t conn, const void* data, size_t len);
hce_awt_t hce_conn_recv(hce_conn_t conn, void* buf, size_t len);

/* ------------------------------------------------------------------ */
/*  Interprocess                                                      */
/* ------------------------------------------------------------------ */

/* Both consume the TCP connection. */
hce_awt_t hce_ipc_host(hce_conn_t tcp);
hce_awt_t hce_ipc_join(hce_conn_t tcp);

void hce_ipc_destroy(hce_ipc_conn_t ipc);

hce_awt_t hce_ipc_send(hce_ipc_conn_t ipc, const void* data, size_t len);
hce_awt_t hce_ipc_recv(hce_ipc_conn_t ipc, void* buf, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* HCEC_H */
