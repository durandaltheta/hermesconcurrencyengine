
// SPDX-License-Identifier: MIT
// Author: Blayne Dennis
// C API shim implementation for Hermes Concurrency Engine

#include "hcec/hcec-network.h"
#include "hcec/hcec-detail.hpp"

using namespace hce::detail;

extern "C" {

// ---------------------------------------------------------------------------
// Networking
// ---------------------------------------------------------------------------

hce_awt_t hce_net_connect(const hce_address_t* addr) {
    clear_tl_error();
    if (!addr) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_net_connect: null address");
        return nullptr;
    }
    try {
        auto& net = hce::service<hce::network>::get();
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(connect_body(net.connect(to_address(addr)), err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_net_connect");
        return nullptr;
    }
}

hce_awt_t hce_net_listen(const hce_address_t* addr, int backlog) {
    clear_tl_error();
    if (!addr) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_net_listen: null address");
        return nullptr;
    }
    try {
        auto& net = hce::service<hce::network>::get();
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(listen_body(net.listen(to_address(addr), backlog), err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_net_listen");
        return nullptr;
    }
}

hce_awt_t hce_net_accept(hce_acceptor_t acc) {
    clear_tl_error();
    if (!acc) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_net_accept: null acceptor");
        return nullptr;
    }
    try {
        auto& a = reinterpret_cast<acceptor_impl*>(acc)->acc;
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(accept_body(a.accept(), err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_net_accept");
        return nullptr;
    }
}

void hce_conn_destroy(hce_conn_t conn) {
    delete reinterpret_cast<conn_impl*>(conn);
}

void hce_acceptor_destroy(hce_acceptor_t acc) {
    delete reinterpret_cast<acceptor_impl*>(acc);
}

hce_awt_t hce_conn_send(hce_conn_t conn, const void* data, size_t len) {
    clear_tl_error();
    if (!conn) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_conn_send: null connection");
        return nullptr;
    }
    if (len > 0 && !data) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_conn_send: null data with non-zero length");
        return nullptr;
    }
    try {
        auto& c = reinterpret_cast<conn_impl*>(conn)->conn;
        auto span = std::span<const std::byte>(static_cast<const std::byte*>(data), len);
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(send_body(c.send(span), err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_conn_send");
        return nullptr;
    }
}

hce_awt_t hce_conn_recv(hce_conn_t conn, void* buf, size_t len) {
    clear_tl_error();
    if (!conn) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_conn_recv: null connection");
        return nullptr;
    }
    if (len > 0 && !buf) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_conn_recv: null buffer with non-zero length");
        return nullptr;
    }
    if (len > static_cast<size_t>(std::numeric_limits<int>::max())) {
        set_tl_error(HCE_ERR_INVALID_ARG, EOVERFLOW, "hce_conn_recv: length exceeds INT_MAX");
        return nullptr;
    }
    try {
        auto& c = reinterpret_cast<conn_impl*>(conn)->conn;
        auto span = std::span<std::byte>(static_cast<std::byte*>(buf), len);
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(recv_body(c.recv(span), err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_conn_recv");
        return nullptr;
    }
}

} // extern "C"
