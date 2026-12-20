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

#include <memory>
#include <vector>
#include <mutex>
#include <unordered_map>
#include <string>
#include <span>
#include <filesystem>

namespace {

// shim to hold allocated values and enable clean destruction
struct result {
    virtual ~result() = default;
    virtual void* value() = 0;
};

template <typename T>
struct typed_result {
    virtual ~result() = default;
    void* value() override { return (void*)&value; }

    T value;
};

template <>
struct typed_result<void> {
    virtual ~result() = default;
    void* value() override { return nullptr; }
};

// correctly destruct memory
void hce_destroy_result(void* v) {
    if(v) { delete reinterpret_cast<result*>(v); }
}

// awaitable shim to guarantee all results are void*
struct awaitable_box {
    virtual ~awaitable_box() = default;
    virtual bool valid() = 0;
    virtual void* join() = 0;
    virtual hce::awt<void*> await() = 0;
    virtual void detach() = 0;
};

template <typename T>
struct typed_awaitable_box : awaitable_box {
    explicit typed_awaitable_box(hce::awt<T> awt) : awt_(std::move(awt)) {}
    
    bool valid() override { return awt_.valid(); }

    void* join() override {
        if(valid()) {
            auto t = new box<T>;
            t->value = awt_;
            return t;
        } else {
            return nullptr;
        }
    }

    hce::awt<void*> await() override {
        return hce::schedule([](void* v) -> hce::co<void*> {
            auto& self = *((typed_awaitable_box<T>*)v);
            if(self.valid()) {
                auto t = new box<T>;
                t->value = co_await self.awt_;
                co_return (void*)t;
            } else {
                co_return nullptr;
            }
        }, this);
    }

    void detach() override {
        awt_.detach();
    }

    hce::awt<T> awt_;
};

template <>
struct typed_awaitable_box<void> : awaitable_box {
    explicit typed_awaitable_box(hce::awt<void> awt) : awt_(std::move(awt)) {}
    bool valid() override { return awt_.valid(); }

    void* join() override { 
        if(valid()) {
            awt_.wait(); 
        }

        return nullptr; 
    }

    hce::awt<void*> await() override {
        return hce::schedule([](void* v) -> hce::co<void*> {
            if(valid()) {
                auto& self = *((typed_awaitable_box<T>*)v);
                co_await self.awt_;
            }

            co_return nullptr;
        }, this);
    }

    void detach() override {
        awt_.detach();
    }

    hce::awt<void> awt_;
};

hce_awt_t make_awt(std::unique_ptr<awaitable_box> box) {
    return reinterpret_cast<hce_awt_t>(box.release());
}

template <typename T>
hce_awt_t wrap(hce::awt<T> awt) {
    return make_awt(std::make_unique<typed_awaitable_box<T>>(std::move(awt)));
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
    if(!s) { s.make(); }
    return s;
}

// Free-function coroutines (avoids GCC lambda+coroutine symbol collision)

hce::co<void> scope_body(std::vector<hce_awt_t> awts) {
    for(auto awt : awts) {
        if(awt) { 
            hce_destroy_result(co_await reinterpret_cast<awaitable_box*>(awt)->await());
        }
    }

    co_return;
}

hce::co<void*> run_callback(hce_awt_t awt, hce_function2_t done, void* done_arg) {
    auto awt_box = co_await reinterpret_cast<awaitable_box*>(awt);
    auto result = awt_box->await();
    hce_destroy_awt(awt_box);

    if(done) { 
        done(done_arg, reinterpret_cast<box>(result)->value); 
    }

    hce_destroy_result(result);
    co_return;
}

hce::co<void*> chan_recv_body(hce::chan<void*> ch) {
    void* v = nullptr;
    bool ok = co_await ch.recv(v);
    co_return ok ? v : nullptr;
}

hce::network::address to_address(const hce_address_t* a) {
    hce::network::address addr;

    if(a) {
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
    if(!exp) { co_return nullptr; }
    co_return new conn_impl{std::move(exp.value())};
}

hce::co<void*> listen_body(hce::expected<hce::network::acceptor, std::error_code> exp) {
    if(!exp) { co_return nullptr; }
    co_return new acceptor_impl{std::move(exp.value())};
}

hce::co<void*> accept_body(hce::awt<hce::expected<hce::network::connection, std::error_code>> awt) {
    auto exp = co_await std::move(awt);
    if(!exp) { co_return nullptr; }
    co_return new conn_impl{std::move(exp.value())};
}

hce::co<int> send_body(hce::awt<std::error_code> awt) {
    auto ec = co_await std::move(awt);
    co_return ec ? -1 : 0;
}

hce::co<int> recv_body(hce::awt<hce::expected<size_t, std::error_code>> awt) {
    auto exp = co_await std::move(awt);
    if(!exp) { co_return -1; }
    co_return static_cast<int>(exp.value());
}

hce::co<void*> ipc_host_body(hce::network::connection tcp) {
    auto exp = co_await hce::schedule(hce::interprocess::host(std::move(tcp)));
    if(!exp) { co_return nullptr; }
    co_return new ipc_impl{std::move(exp.value())};
}

hce::co<void*> ipc_join_body(hce::network::connection tcp) {
    auto exp = co_await hce::schedule(hce::interprocess::join(std::move(tcp)));
    if(!exp) { co_return nullptr; }
    co_return new ipc_impl{std::move(exp.value())};
}

} // namespace

extern "C" {

void* hce_join(hce_awt_t awt) {
    if(!awt) { return nullptr; }
    auto* box = reinterpret_cast<awaitable_box*>(awt);
    void* result = box->join();
    hce_destroy_awt(box);
    hce_destroy_result(result);
    return result;
}

hce_scope_t hce_scope_create(void) {
    return reinterpret_cast<hce_scope_t>(new scope_impl);
}

void hce_scope_destroy(hce_scope_t scope) {
    if(!scope) { return; }
    auto* s = reinterpret_cast<scope_impl*>(scope);

    for (auto awt : s->awts) {
        if(awt) { hce_join(awt); }
    }

    delete s;
}

void hce_scope_add(hce_scope_t scope, hce_awt_t awt) {
    if(!scope || !awt) { return; }
    auto* s = reinterpret_cast<scope_impl*>(scope);
    std::lock_guard<hce::spinlock> lk(s->mtx);
    s->awts.push_back(awt);
}

hce_awt_t hce_scope_await(hce_scope_t scope) {
    if(!scope) { return nullptr; }
    auto* s = reinterpret_cast<scope_impl*>(scope);
    std::vector<hce_awt_t> to_join;

    {
        std::lock_guard<hce::spinlock> lk(s->mtx);
        to_join.swap(s->awts);
    }

    return wrap(hce::schedule(scope_body(std::move(to_join))));
}

hce_awt_t hce_schedule(hce_function_t f, void* arg) {
    return wrap(hce::schedule(f, arg));
}

hce_awt_t hce_threadpool_schedule(hce_function_t f, void* arg) {
    return wrap(hce::threadpool::schedule(f, arg));
}

hce_awt_t hce_schedule_callback(hce_awt_t awt, hce_function2_t done, void* done_arg) {
    return wrap(hce::schedule(run_callback(awt, done, done_arg)));
}

hce_awt_t hce_threadpool_schedule_callback(hce_awt_t awt, hce_function2_t done, void* done_arg) {
    return wrap(hce::threadpool::schedule(run_callback(awt, done, done_arg)));
}

void hce_detach(hce_awt_t awt) {
    auto box = co_await reinterpret_cast<awaitable_box*>(awt);
    box->detach();
    hce_destroy_awt(awt);
}

hce_awt_t hce_block(hce_function_t f, void* arg) {
    return wrap(hce::service<hce::blocking>::get().block([f, arg] {
        if(f) { f(arg); }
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
    if(chan) { reinterpret_cast<chan_impl*>(chan)->ch.close(); }
}

bool hce_chan_closed(hce_chan_t chan) {
    return !chan || reinterpret_cast<chan_impl*>(chan)->ch.closed();
}

hce_awt_t hce_chan_send(hce_chan_t chan, void* val) {
    if(!chan) { return nullptr; }
    return wrap(reinterpret_cast<chan_impl*>(chan)->ch.send(val));
}

hce_awt_t hce_chan_recv(hce_chan_t chan) {
    if(!chan) { return nullptr; }
    return wrap(hce::schedule(chan_recv_body(reinterpret_cast<chan_impl*>(chan)->ch)));
}

int hce_chan_try_send(hce_chan_t chan, void* val) {
    if(!chan) { return -1; }
    auto& ch = reinterpret_cast<chan_impl*>(chan)->ch;
    auto y = ch.try_send(val);
    (void)y;
    return ch.closed() ? -1 : 1;
}

int hce_chan_try_recv(hce_chan_t chan, void** val) {
    if(!chan || !val) { return -1; }
    auto& ch = reinterpret_cast<chan_impl*>(chan)->ch;
    void* v = nullptr;
    auto y = ch.try_recv(v);
    (void)y;
    if(ch.closed()) { return -1; }
    *val = v;
    return 1;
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
    if(it == sid_map.end()) { return false; }
    return hce::timer::cancel(it->second);
}

bool hce_timer_running(int sid) {
    std::lock_guard<hce::spinlock> lk(sid_mtx);
    auto it = sid_map.find(sid);
    if(it == sid_map.end()) { return false; }
    return hce::timer::running(it->second);
}

hce_awt_t hce_module_import(const char* path, void* context) {
    if(!path) { return nullptr; }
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
    if(!acc) { return nullptr; }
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
    if(!conn || !data) { return nullptr; }
    auto& c = reinterpret_cast<conn_impl*>(conn)->conn;
    auto span = std::span<const std::byte>(static_cast<const std::byte*>(data), len);
    return wrap(hce::schedule(send_body(c.send(span))));
}

hce_awt_t hce_conn_recv(hce_conn_t conn, void* buf, size_t len) {
    if(!conn || !buf) { return nullptr; }
    auto& c = reinterpret_cast<conn_impl*>(conn)->conn;
    auto span = std::span<std::byte>(static_cast<std::byte*>(buf), len);
    return wrap(hce::schedule(recv_body(c.recv(span))));
}

hce_awt_t hce_ipc_host(hce_conn_t tcp) {
    if(!tcp) { return nullptr; }
    auto tcp_conn = std::move(reinterpret_cast<conn_impl*>(tcp)->conn);
    delete reinterpret_cast<conn_impl*>(tcp);
    return wrap(hce::schedule(ipc_host_body(std::move(tcp_conn))));
}

hce_awt_t hce_ipc_join(hce_conn_t tcp) {
    if(!tcp) { return nullptr; }
    auto tcp_conn = std::move(reinterpret_cast<conn_impl*>(tcp)->conn);
    delete reinterpret_cast<conn_impl*>(tcp);
    return wrap(hce::schedule(ipc_join_body(std::move(tcp_conn))));
}

void hce_ipc_destroy(hce_ipc_conn_t ipc) {
    delete reinterpret_cast<ipc_impl*>(ipc);
}

hce_awt_t hce_ipc_send(hce_ipc_conn_t ipc, const void* data, size_t len) {
    if(!ipc || !data) { return nullptr; }
    auto& c = reinterpret_cast<ipc_impl*>(ipc)->conn;
    auto span = std::span<const std::byte>(static_cast<const std::byte*>(data), len);
    return wrap(hce::schedule(send_body(c.send(span))));
}

hce_awt_t hce_ipc_recv(hce_ipc_conn_t ipc, void* buf, size_t len) {
    if(!ipc || !buf) { return nullptr; }
    auto& c = reinterpret_cast<ipc_impl*>(ipc)->conn;
    auto span = std::span<std::byte>(static_cast<std::byte*>(buf), len);
    return wrap(hce::schedule(recv_body(c.recv(span))));
}

} // extern "C"
