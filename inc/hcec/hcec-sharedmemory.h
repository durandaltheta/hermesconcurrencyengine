//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 
#ifndef HCEC_SHAREDMEMORY_H
#define HCEC_SHAREDMEMORY_H

#include "hcec/hcec-core.h"
#include "hcec/hcec-network.h"

#ifdef __cplusplus
extern "C" {
#endif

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

#endif /* HCEC_SHAREDMEMORY_H */
