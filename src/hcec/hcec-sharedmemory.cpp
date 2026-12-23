// SPDX-License-Identifier: MIT
// Author: Blayne Dennis
// C API shim implementation for Hermes Concurrency Engine

#include "hcec/hcec-sharedmemory.h"
#include "hcec/hcec-detail.hpp"

using namespace hce::detail;

namespace { // anonymous 

struct ipc_impl { hce::sharedmemory::connection conn; };

hce::co<void*> ipc_host_body(
    hce::network::connection tcp,
    std::shared_ptr<error_info> err)
{
    try {
        auto exp = co_await hce::schedule(hce::sharedmemory::host(std::move(tcp)));
        if (!exp) {
            if (err) err->set_ec(HCE_ERR_IO, exp.error());
            co_return nullptr;
        }
        co_return new ipc_impl{std::move(exp.value())};
    } catch (const std::exception& e) {
        record_exception(err, e);
        co_return nullptr;
    } catch (...) {
        record_unknown_exception(err);
        co_return nullptr;
    }
}

hce::co<void*> ipc_join_body(
    hce::network::connection tcp,
    std::shared_ptr<error_info> err)
{
    try {
        auto exp = co_await hce::schedule(hce::sharedmemory::join(std::move(tcp)));
        if (!exp) {
            if (err) err->set_ec(HCE_ERR_IO, exp.error());
            co_return nullptr;
        }
        co_return new ipc_impl{std::move(exp.value())};
    } catch (const std::exception& e) {
        record_exception(err, e);
        co_return nullptr;
    } catch (...) {
        record_unknown_exception(err);
        co_return nullptr;
    }
}

} // anonymous

extern "C" { 

// ---------------------------------------------------------------------------
// Shared Memory 
// ---------------------------------------------------------------------------

hce_awt_t hce_ipc_host(hce_conn_t tcp) {
    clear_tl_error();
    if (!tcp) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_ipc_host: null TCP connection");
        return nullptr;
    }
    std::unique_ptr<conn_impl> tcp_guard(reinterpret_cast<conn_impl*>(tcp));
    try {
        auto tcp_conn = std::move(tcp_guard->conn);
        tcp_guard.reset();
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(ipc_host_body(std::move(tcp_conn), err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_ipc_host");
        return nullptr;
    }
}

hce_awt_t hce_ipc_join(hce_conn_t tcp) {
    clear_tl_error();
    if (!tcp) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_ipc_join: null TCP connection");
        return nullptr;
    }
    std::unique_ptr<conn_impl> tcp_guard(reinterpret_cast<conn_impl*>(tcp));
    try {
        auto tcp_conn = std::move(tcp_guard->conn);
        tcp_guard.reset();
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(ipc_join_body(std::move(tcp_conn), err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_ipc_join");
        return nullptr;
    }
}

void hce_ipc_destroy(hce_ipc_conn_t ipc) {
    delete reinterpret_cast<ipc_impl*>(ipc);
}

hce_awt_t hce_ipc_send(hce_ipc_conn_t ipc, const void* data, size_t len) {
    clear_tl_error();
    if (!ipc) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_ipc_send: null IPC connection");
        return nullptr;
    }
    if (len > 0 && !data) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_ipc_send: null data with non-zero length");
        return nullptr;
    }
    try {
        auto& c = reinterpret_cast<ipc_impl*>(ipc)->conn;
        auto span = std::span<const std::byte>(static_cast<const std::byte*>(data), len);
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(send_body(c.send(span), err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_ipc_send");
        return nullptr;
    }
}

hce_awt_t hce_ipc_recv(hce_ipc_conn_t ipc, void* buf, size_t len) {
    clear_tl_error();
    if (!ipc) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_ipc_recv: null IPC connection");
        return nullptr;
    }
    if (len > 0 && !buf) {
        set_tl_error(HCE_ERR_INVALID_ARG, 0, "hce_ipc_recv: null buffer with non-zero length");
        return nullptr;
    }
    if (len > static_cast<size_t>(std::numeric_limits<int>::max())) {
        set_tl_error(HCE_ERR_INVALID_ARG, EOVERFLOW, "hce_ipc_recv: length exceeds INT_MAX");
        return nullptr;
    }
    try {
        auto& c = reinterpret_cast<ipc_impl*>(ipc)->conn;
        auto span = std::span<std::byte>(static_cast<std::byte*>(buf), len);
        auto err = std::make_shared<error_info>();
        return wrap(hce::schedule(recv_body(c.recv(span), err)), err);
    } catch (const std::exception& e) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, e.what() ? e.what() : "std::exception");
        return nullptr;
    } catch (...) {
        set_tl_error(HCE_ERR_EXCEPTION, 0, "unknown C++ exception in hce_ipc_recv");
        return nullptr;
    }
}

}
