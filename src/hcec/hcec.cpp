// SPDX-License-Identifier: MIT
// Author: Blayne Dennis
// C API shim implementation for Hermes Concurrency Engine

#include "hcec/hcec.h"

#include <hce/core.hpp>
#include <hce/channel.hpp>
#include <hce/scheduler.hpp>
#include <hce/threadpool.hpp>
#include <hce/blocking.hpp>
#include <hce/timer.hpp>
#include <hce/module.hpp>
#include <hce/network.hpp>
#include <hce/interprocess.hpp>
#include <hce/chrono.hpp>
#include <hce/atomic.hpp>

#include <memory>
#include <vector>
#include <mutex>
#include <unordered_map>
#include <string>
#include <span>
#include <filesystem>

namespace {

// Result box so hce_join / callbacks can return a void* that the caller
// destroys with hce_destroy_result.
struct result {
    virtual ~result() = default;
    virtual void* value() = 0;
};

template <typename T>
struct typed_result : result {
    T value_;
    explicit typed_result(T v) : value_(std::move(v)) {}
    void* value() override { return &value_; }
};

template <>
struct typed_result<void> : result {
    void* value() override { return nullptr; }
};

// Type-erased awaitable so every hce_awt_t can be joined or turned into
// an hce::awt<void*>.
struct awaitable_box {
    virtual ~awaitable_box() = default;
    virtual bool valid() const = 0;
    virtual void* join() = 0;
    virtual hce::awt<void*> as_void_ptr() = 0;
    virtual void detach() = 0;
};

template <typename T>
struct typed_box : awaitable_box {
    explicit typed_box(hce::awt<T> awt) : awt_(std::move(awt)) {}

    bool valid() const override { return awt_.valid(); }

    void* join() override {
        if (!valid()) return nullptr;
        if constexpr (std::is_void_v<T>) {
            awt_.wait();
            return nullptr;
        } else {
            T v = awt_;
            auto* r = new typed_result<T>(std::move(v));
            return r;
        }
    }

    hce::awt<void*> as_void_ptr() override {
        // Schedule a small coroutine that awaits the original and boxes the result.
        // Use a free function style to avoid capture issues.
        struct helper {
            static hce::co<void*> run(typed_box* self) {
                if (!self || !self->valid()) co_return nullptr;
                if constexpr (std::is_void_v<T>) {
                    co_await std::move(self->awt_);
                    co_return nullptr;
                } else {
                    T v = co_await std::move(self->awt_);
                    co_return new typed_result<T>(std::move(v));
                }
            }
        };
        return hce::schedule(helper::run(this));
    }

    void detach() override { awt_.detach(); }

    hce::awt<T> awt_;
};

hce_awt_t make_awt(std::unique_ptr<awaitable_box> box) {
    return reinterpret_cast<hce_awt_t>(box.release());
}

template <typename T>
hce_awt_t wrap(hce::awt<T> awt) {
    return make_awt(std::make_unique<typed_box<T>>(std::move(awt)));
}

struct scope_impl {
    std::vector<hce_awt_t> awts;
    hce::spinlock mtx;
};

struct chan_impl { hce::chan<void*> ch; };
struct conn_impl { hce::network::connection conn; };
struct acceptor_impl { hce::network::acceptor acc; };
struct ipc_impl { hce::interprocess::connection conn; };

hce::spinlock sid_mtx;
std::unordered_map<int, hce::sid> sid_map;

hce::sid& get_or_make_sid(int id) {
    std::lock_guard<hce::spinlock> lk(sid_mtx);
    auto& s = sid_map[id];
    if (!s) s.make();
    return s;
}

// Free-function coroutines
hce::co<void> run_fn(hce_function_t f, void* arg) {
    if (f) f(arg);
    co_return;
}

hce::co<void> scope_body(std::vector<hce_awt_t> awts) {
    for (auto awt : awts) {
        if (awt) {
            auto* box = reinterpret_cast<awaitable_box*>(awt);
            auto result_awt = co_await box->as_void_ptr();
            hce_destroy_result(result_awt);
            delete box;
        }
    }
    co_return;
}

hce::co<void*> callback_body(hce_awt_t awt, hce_function2_t done, void* done_arg) {
    auto* box = reinterpret_cast<awaitable_box*>(awt);
    void* result = co_await box->as_void_ptr();
    if (done) done(done_arg, result);
    hce_destroy_result(result);
    delete box;
    co_return nullptr;
}

hce::co<void*> chan_recv_body(hce::chan<void*> ch, void** out) {
    void* v = nullptr;
    bool ok = co_await ch.recv(v);
    if (ok && out) *out = v;
    co_return ok ? reinterpret_cast<void*>(1) : nullptr;
}

hce::co<bool> chan_send_body(hce::chan<void*> ch, void* val) {
    bool ok = co_await ch.send(val);
    co_return ok;
}


hce::network::address to_address(const hce_address_t* a) {
    hce::network::address addr;
    if (a) {
        addr.host = a->host ? a->host : "";
        addr.port = a->port;
        addr.type = (a->type == HCE_NET_UDP)
            ? hce::network::address::type_e::udp
            : hce::network::address::type_e::tcp;
    }
    return addr;
}

hce::co<void*> connect_body(hce::awt<hce::expected<hce::network::connection, std::error_code>> awt) {
    auto exp = co_await std::move(awt);
    if (!exp) co_return nullptr;
    co_return new conn_impl{std::move(exp.value())};
}

hce::co<void*> listen_body(hce::expected<hce::network::acceptor, std::error_code> exp) {
    if (!exp) co_return nullptr;
    co_return new acceptor_impl{std::move(exp.value())};
}

hce::co<void*> accept_body(hce::awt<hce::expected<hce::network::connection, std::error_code>> awt) {
    auto exp = co_await std::move(awt);
    if (!exp) co_return nullptr;
    co_return new conn_impl{std::move(exp.value())};
}

hce::co<int> send_body(hce::awt<std::error_code> awt) {
    auto ec = co_await std::move(awt);
    co_return ec ? -1 : 0;
}

hce::co<int> recv_body(hce::awt<hce::expected<size_t, std::error_code>> awt) {
    auto exp = co_await std::move(awt);
    if (!exp) co_return -1;
    co_return static_cast<int>(exp.value());
}

hce::co<void*> ipc_host_body(hce::network::connection tcp) {
    auto exp = co_await hce::schedule(hce::interprocess::host(std::move(tcp)));
    if (!exp) co_return nullptr;
    co_return new ipc_impl{std::move(exp.value())};
}

hce::co<void*> ipc_join_body(hce::network::connection tcp) {
    auto exp = co_await hce::schedule(hce::interprocess::join(std::move(tcp)));
    if (!exp) co_return nullptr;
    co_return new ipc_impl{std::move(exp.value())};
}

} // namespace

extern "C" {

void* hce_join(hce_awt_t awt) {
    if (!awt) return nullptr;
    auto* box = reinterpret_cast<awaitable_box*>(awt);
    void* result = box->join();
    delete box;
    return result;
}

void hce_destroy_result(void* result) {
    delete reinterpret_cast<::result*>(result);
}

void* hce_result_ptr(void* result) {
    if (!result) return nullptr;
    return reinterpret_cast<::result*>(result)->value();
}

void hce_destroy_awt(hce_awt_t awt) {
    delete reinterpret_cast<awaitable_box*>(awt);
}

hce_scope_t hce_scope_create(void) {
    return reinterpret_cast<hce_scope_t>(new scope_impl);
}

void hce_scope_destroy(hce_scope_t scope) {
    if (!scope) return;
    auto* s = reinterpret_cast<scope_impl*>(scope);
    for (auto awt : s->awts) {
        if (awt) hce_destroy_awt(awt);
    }
    delete s;
}

void hce_scope_add(hce_scope_t scope, hce_awt_t awt) {
    if (!scope || !awt) return;
    auto* s = reinterpret_cast<scope_impl*>(scope);
    std::lock_guard<hce::spinlock> lk(s->mtx);
    s->awts.push_back(awt);
}

hce_awt_t hce_scope_await(hce_scope_t scope) {
    if (!scope) return nullptr;
    auto* s = reinterpret_cast<scope_impl*>(scope);
    std::vector<hce_awt_t> to_join;
    {
        std::lock_guard<hce::spinlock> lk(s->mtx);
        to_join.swap(s->awts);
    }
    return wrap(hce::schedule(scope_body(std::move(to_join))));
}

hce_awt_t hce_schedule(hce_function_t f, void* arg) {
    // Adapt void(*)(void*) to the library's void*(*)(void*)
    auto adapted = [](void* p) -> void* {
        auto* pair = static_cast<std::pair<hce_function_t, void*>*>(p);
        if (pair->first) pair->first(pair->second);
        delete pair;
        return nullptr;
    };
    auto* pair = new std::pair<hce_function_t, void*>(f, arg);
    return wrap(hce::scheduler::get().schedule(adapted, pair));
}

hce_awt_t hce_threadpool_schedule(hce_function_t f, void* arg) {
    return wrap(hce::threadpool::schedule(run_fn(f, arg)));
}

hce_awt_t hce_schedule_callback(hce_awt_t awt, hce_function2_t done, void* done_arg) {
    return wrap(hce::schedule(callback_body(awt, done, done_arg)));
}


hce_awt_t hce_block(hce_function_t f, void* arg) {
    return wrap(hce::service<hce::blocking>::get().block([f, arg] {
        if (f) f(arg);
    }));
}

hce_chan_t hce_chan_make(int capacity) {
    auto* c = new chan_impl;
    c->ch = hce::chan<void*>::make(capacity);
    return reinterpret_cast<hce_chan_t>(c);
}

void hce_chan_destroy(hce_chan_t chan) {
    delete reinterpret_cast<chan_impl*>(chan);
}

void hce_chan_close(hce_chan_t chan) {
    if (chan) reinterpret_cast<chan_impl*>(chan)->ch.close();
}

bool hce_chan_closed(hce_chan_t chan) {
    return !chan || reinterpret_cast<chan_impl*>(chan)->ch.closed();
}


hce_awt_t hce_chan_send(hce_chan_t chan, void* val) {
    if (!chan) return nullptr;
    return wrap(hce::schedule(chan_send_body(reinterpret_cast<chan_impl*>(chan)->ch, val)));
}

hce_awt_t hce_chan_recv(hce_chan_t chan, void** out) {
    if (!chan) return nullptr;
    return wrap(hce::schedule(chan_recv_body(reinterpret_cast<chan_impl*>(chan)->ch, out)));
}

int hce_chan_try_send(hce_chan_t chan, void* val) {
    if (!chan) return -1;
    auto& ch = reinterpret_cast<chan_impl*>(chan)->ch;
    auto y = ch.try_send(val);
    if (y == hce::channel::result::closed) return -1;
    if (y == hce::channel::result::success) return 1;
    return 0;
}

int hce_chan_try_recv(hce_chan_t chan, void** val) {
    if (!chan || !val) return -1;
    auto& ch = reinterpret_cast<chan_impl*>(chan)->ch;
    void* v = nullptr;
    auto y = ch.try_recv(v);
    if (y == hce::channel::result::closed) return -1;
    if (y == hce::channel::result::success) {
        *val = v;
        return 1;
    }
    return 0;
}

hce_awt_t hce_sleep_us(uint64_t us) {
    return wrap(hce::sleep(std::chrono::microseconds(us)));
}

hce_awt_t hce_timer_start_us(int sid, uint64_t us) {
    auto& s = get_or_make_sid(sid);
    return wrap(hce::timer::start(s, std::chrono::microseconds(us)));
}

bool hce_timer_cancel(int sid) {
    std::lock_guard<hce::spinlock> lk(sid_mtx);
    auto it = sid_map.find(sid);
    if (it == sid_map.end()) return false;
    return hce::timer::cancel(it->second);
}

bool hce_timer_running(int sid) {
    std::lock_guard<hce::spinlock> lk(sid_mtx);
    auto it = sid_map.find(sid);
    if (it == sid_map.end()) return false;
    return hce::timer::running(it->second);
}

hce_awt_t hce_module_import(const char* path, void* context) {
    if (!path) return nullptr;
    return wrap(hce::module::import(std::filesystem::path(path), context));
}

hce_awt_t hce_net_connect(const hce_address_t* addr) {
    auto& net = hce::service<hce::network>::get();
    return wrap(hce::schedule(connect_body(net.connect(to_address(addr)))));
}

hce_awt_t hce_net_listen(const hce_address_t* addr, int backlog) {
    auto& net = hce::service<hce::network>::get();
    return wrap(hce::schedule(listen_body(net.listen(to_address(addr), backlog))));
}

hce_awt_t hce_net_accept(hce_acceptor_t acc) {
    if (!acc) return nullptr;
    auto& a = reinterpret_cast<acceptor_impl*>(acc)->acc;
    return wrap(hce::schedule(accept_body(a.accept())));
}

void hce_conn_destroy(hce_conn_t conn) {
    delete reinterpret_cast<conn_impl*>(conn);
}

void hce_acceptor_destroy(hce_acceptor_t acc) {
    delete reinterpret_cast<acceptor_impl*>(acc);
}

hce_awt_t hce_conn_send(hce_conn_t conn, const void* data, size_t len) {
    if (!conn || !data) return nullptr;
    auto& c = reinterpret_cast<conn_impl*>(conn)->conn;
    auto span = std::span<const std::byte>(static_cast<const std::byte*>(data), len);
    return wrap(hce::schedule(send_body(c.send(span))));
}

hce_awt_t hce_conn_recv(hce_conn_t conn, void* buf, size_t len) {
    if (!conn || !buf) return nullptr;
    auto& c = reinterpret_cast<conn_impl*>(conn)->conn;
    auto span = std::span<std::byte>(static_cast<std::byte*>(buf), len);
    return wrap(hce::schedule(recv_body(c.recv(span))));
}

hce_awt_t hce_ipc_host(hce_conn_t tcp) {
    if (!tcp) return nullptr;
    auto tcp_conn = std::move(reinterpret_cast<conn_impl*>(tcp)->conn);
    delete reinterpret_cast<conn_impl*>(tcp);
    return wrap(hce::schedule(ipc_host_body(std::move(tcp_conn))));
}

hce_awt_t hce_ipc_join(hce_conn_t tcp) {
    if (!tcp) return nullptr;
    auto tcp_conn = std::move(reinterpret_cast<conn_impl*>(tcp)->conn);
    delete reinterpret_cast<conn_impl*>(tcp);
    return wrap(hce::schedule(ipc_join_body(std::move(tcp_conn))));
}

void hce_ipc_destroy(hce_ipc_conn_t ipc) {
    delete reinterpret_cast<ipc_impl*>(ipc);
}

hce_awt_t hce_ipc_send(hce_ipc_conn_t ipc, const void* data, size_t len) {
    if (!ipc || !data) return nullptr;
    auto& c = reinterpret_cast<ipc_impl*>(ipc)->conn;
    auto span = std::span<const std::byte>(static_cast<const std::byte*>(data), len);
    return wrap(hce::schedule(send_body(c.send(span))));
}

hce_awt_t hce_ipc_recv(hce_ipc_conn_t ipc, void* buf, size_t len) {
    if (!ipc || !buf) return nullptr;
    auto& c = reinterpret_cast<ipc_impl*>(ipc)->conn;
    auto span = std::span<std::byte>(static_cast<std::byte*>(buf), len);
    return wrap(hce::schedule(recv_body(c.recv(span))));
}

} // extern "C"
