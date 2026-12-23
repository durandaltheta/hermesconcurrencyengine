
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 
#ifndef HCEC_NETWORK_H
#define HCEC_NETWORK_H

#include "hcec/hcec-core.h"

#ifdef __cplusplus
extern "C" {
#endif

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

#ifdef __cplusplus
}
#endif

#endif /* HCEC_NETWORK_H */
