# Data Transmission

This document covers byte-oriented and message-oriented communication outside a single process. Two concrete implementations are provided:

- **Network** (`hce/network.hpp`) — asynchronous TCP/UDP over sockets, backed by an epoll-based service.
- **Interprocess** (`hce/interprocess.hpp`) — extremely fast shared-memory transfer between processes on the same machine. A short-lived TCP connection is used only for negotiation; all payload traffic then moves through shared memory.

Both produce objects that implement the common `hce::transmit::connection` interface defined in `hce/transmit.hpp`. Protocols and the `pump` helper are written against that interface, so the same framing and message-pump code works unchanged over either transport.

---
## Initialization 
A network backend must be installed into the network service after the `hce` framework is initialized. An epoll based backend is provided as part of `hce-network`.
```
#include "hce/network.hpp"
#include "hce/network/epoll_backend.hpp"

int foo() {
    // ...
    auto& net = hce::service<hce::network>::get();

    // install a viable backend
    net.install_backend(
        std::unique_ptr<hce::interface::network::backend>(
            new hce::impl::network::epoll_backend));
```

## Networking

### Address

```cpp
struct hce::network::address {
    std::string host;
    uint16_t port = 0;
    enum struct type_e { tcp, udp } type = type_e::tcp;
};
```

### Client

`connect` returns an awaitable that yields a movable `connection` (or an error):

```cpp
#include "hce/network.hpp"

hce::co<void> client() {
    auto& net = hce::service<hce::network>::get();

    auto conn_exp = co_await net.connect({
        .host = "127.0.0.1",
        .port = 8080,
        .type = hce::network::address::type_e::tcp
    });

    if (!conn_exp) {
        // handle conn_exp.error()
        co_return;
    }

    auto conn = std::move(conn_exp.value());

    std::vector<std::byte> payload{/* ... */};
    auto send_ec = co_await conn.send_all(payload);
    if (send_ec) {
        // handle error
        co_return;
    }

    std::vector<std::byte> buf(1024);
    auto recv_exp = co_await conn.recv_all(buf);
    if (!recv_exp) {
        // handle recv_exp.error()
        co_return;
    }

    conn.close();
}
```

### Server

`listen` is synchronous and returns an `acceptor` (or an error). `accept` is an awaitable that yields a ready, non-blocking `connection` already assigned to an IO thread:

```cpp
#include "hce/network.hpp"

hce::co<void> server() {
    auto& net = hce::service<hce::network>::get();

    auto acc_exp = net.listen({
        .host = "0.0.0.0",
        .port = 8080,
        .type = hce::network::address::type_e::tcp
    });

    if (!acc_exp) {
        // handle acc_exp.error()
        co_return;
    }

    auto acc = std::move(acc_exp.value());

    while (true) {
        auto conn_exp = co_await acc.accept();
        if (!conn_exp) {
            // handle error or shutdown
            break;
        }

        auto conn = std::move(conn_exp.value());
        // schedule a handler coroutine for this connection
        hce::schedule(handle_client(std::move(conn)));
    }
}
```

### Connection I/O (network)

On a `hce::network::connection` (which implements `hce::transmit::connection`):

- `send(std::span<const std::byte>)` / `recv(std::span<std::byte>)` — single attempt; returns bytes transferred or an error. `EAGAIN`/`EWOULDBLOCK` causes the awaitable to re-register interest.
- `send_all` / `recv_all` — retry until the full span is transferred or an error occurs.
- `close()` — closes the underlying socket.
- `valid()` — true while the socket is open.
- `shutdown_read()` / `shutdown_write()` — half-close the socket.

Both `connection` and `acceptor` are movable (not copyable) and own their sockets. The low-level socket interface is available via `get_socket()` if you need the raw file descriptor or additional options.

All network awaitables suspend the calling coroutine and resume it from the IO backend when the socket is ready, keeping the scheduler free for other work.

---

## Interprocess Shared Memory

Shared-memory transfer between processes on the same device is extremely fast — comparable to mutex-synchronized channel communication inside a single process — and far faster than any network hop.

Because the data lives in shared memory, **everything that is sent or received must be POD** (Plain Old Data). Non-POD types, smart pointers, or anything with internal pointers/ownership cannot be transferred this way.

A short-lived TCP connection is used only to negotiate the shared-memory segment. After negotiation succeeds, both sides receive an `hce::interprocess::connection` and the TCP connection can be discarded.

### Configuration

```cpp
struct hce::interprocess::config {
    /// Maximum size of the byte ring used for transmission (each direction).
    /// Rounded up to the next power of two.
    size_t ring_bytes = 1u << 20; // 1 MiB default
};
```

### Host (server side)

The host creates and owns the shared-memory segment.

```cpp
#include "hce/network.hpp"
#include "hce/interprocess.hpp"

hce::co<void> host_handler(hce::network::connection tcp) {
    hce::interprocess::config cfg{.ring_bytes = 1u << 20};

    auto ip_exp = co_await hce::interprocess::host(std::move(tcp), cfg);
    if (!ip_exp) {
        // negotiation failed
        co_return;
    }

    auto ip_conn = std::move(ip_exp.value());
    // ip_conn is now a full hce::transmit::connection over shared memory
    // use it exactly like a network connection
}
```

Typical usage is to accept a TCP connection, then immediately hand it to `host()`.

### Join (client side)

```cpp
#include "hce/network.hpp"
#include "hce/interprocess.hpp"

hce::co<void> join_side() {
    auto& net = hce::service<hce::network>::get();
    auto tcp_exp = co_await net.connect({.host = "127.0.0.1", .port = 8080});
    if (!tcp_exp) co_return;

    auto ip_exp = co_await hce::interprocess::join(std::move(tcp_exp.value()));
    if (!ip_exp) {
        // negotiation failed
        co_return;
    }

    auto ip_conn = std::move(ip_exp.value());
    // now communicate over shared memory
}
```

### Connection I/O (interprocess)

`hce::interprocess::connection` implements the same `hce::transmit::connection` interface as the network connection:

- `send` / `send_all` / `recv` / `recv_all`
- `shutdown_read` / `shutdown_write`
- `close` / `valid`

All of the protocol and pump facilities described below work unchanged with an interprocess connection.

---

## Protocols

Raw `send`/`recv` give you bytes. Most real applications need *messages* — discrete, framed units of data (a request, a response, a record, a framed binary blob, etc.).

`hce/transmit.hpp` provides a small, optional **protocol** abstraction for this purpose. A protocol knows how to read one complete message from a connection and write one complete message to a connection. It sits on top of the byte-oriented `transmit::connection` API and is free to call `recv`/`recv_all`/`send`/`send_all` (or any other connection methods) as needed.

Because the interface is written against `transmit::connection`, the same protocol works for both network sockets and interprocess shared-memory connections.

### The `protocol` interface

```cpp
#include "hce/transmit.hpp"

template<typename RECV_T, typename SEND_T = RECV_T>
struct hce::transmit::protocol::interface {
    virtual ~interface() {}

    // Read one complete message. May call recv/recv_all internally.
    virtual hce::co<hce::expected<RECV_T, std::error_code>>
    recv(hce::transmit::connection& conn) = 0;

    // Write one complete message. May call send/send_all internally.
    virtual hce::co<std::error_code>
    send(hce::transmit::connection& conn, SEND_T msg) = 0;
};
```

`RECV_T` / `SEND_T` are the message types you want to work with at the application level. The protocol is responsible for any framing, length prefixes, delimiters, checksums, or serialization needed to turn a stream of bytes into a sequence of those values (and vice versa).

Protocols are ordinary C++ types. You can use the supplied helpers or write your own. Because the methods are coroutines, they compose naturally with the rest of the library.

### Length-prefixed framing (`length_prefixed`)

A common and simple framing scheme is a fixed-size length prefix followed by that many payload bytes. The library includes ready-to-use implementations.

#### Binary blobs

```cpp
struct hce::transmit::protocol::length_prefixed::byte
    : public hce::transmit::protocol::interface<std::vector<std::byte>>
{
    static constexpr size_t max_payload = 16 * 1024 * 1024; // safety limit

    hce::co<hce::expected<std::vector<std::byte>, std::error_code>>
    recv(hce::transmit::connection& conn) override;

    hce::co<std::error_code>
    send(hce::transmit::connection& conn, std::vector<std::byte> msg) override;
};
```

**Message layout** (network byte order):

```
[ uint32_t length ][ payload bytes... ]
```

- `recv` reads the 4-byte length, converts it from network order, allocates a buffer of that size, then reads exactly that many payload bytes.
- `send` writes the length (host → network order) followed by the payload.
- Payloads larger than `max_payload` are rejected with `std::errc::message_size`.
- Truncated or unexpected EOF is reported as an error (typically `std::errc::connection_reset` or the underlying error).

#### Example: length-prefixed echo (works for network or interprocess)

```cpp
#include "hce/core.hpp"
#include "hce/transmit.hpp"

hce::co<void> handle_client(hce::transmit::connection& conn) {
    hce::transmit::protocol::length_prefixed::byte proto;

    while (conn.valid()) {
        auto msg_exp = co_await hce::schedule(proto.recv(conn));
        if (!msg_exp) {
            // clean close or error
            break;
        }

        // Echo the message back.
        if (auto ec = co_await hce::schedule(proto.send(conn, std::move(msg_exp.value())))) {
            break;
        }
    }

    conn.close();
}
```

The same protocol type is used on the client side. You can pass either a `network::connection` or an `interprocess::connection`.

#### Base64 string framing

A higher-level helper that length-prefixes a base64 encoding of a string (or other `std::basic_string`):

```cpp
hce::transmit::protocol::length_prefixed::base64<> proto;
// send/recv std::string
```

The length prefix is the size of the base64 encoding. Decode failures surface as an error from `recv`. This is convenient when the payload is textual or when you want to avoid binary serialization frameworks, at the cost of the ~4/3 expansion.

### Writing your own protocol

Any type that implements `protocol::interface<RECV_T, SEND_T>` can be used. A minimal line-based example:

```cpp
#include "hce/core.hpp"
#include "hce/transmit.hpp"

struct line_protocol : hce::transmit::protocol::interface<std::string> {
    hce::co<hce::expected<std::string, std::error_code>>
    recv(hce::transmit::connection& conn) override {
        std::string line;
        std::byte b;

        while (true) {
            auto exp = co_await conn.recv(std::span(&b, 1));
            if (!exp || exp.value() == 0) {
                co_return hce::unexpected(
                    exp ? std::make_error_code(std::errc::connection_reset)
                        : exp.error());
            }
            if (b == std::byte{'\n'}) break;
            line.push_back(static_cast<char>(b));
        }
        co_return line;
    }

    hce::co<std::error_code>
    send(hce::transmit::connection& conn, std::string msg) override {
        msg.push_back('\n');
        auto span = std::as_bytes(std::span(msg));
        co_return co_await conn.send_all(span);
    }
};
```

Other common patterns:

- **Serialized objects** — length prefix + FlatBuffers / custom binary / etc., returning your domain type instead of `std::vector<std::byte>`.
- **Fixed-size messages** — no length prefix; always read a known number of bytes.
- **Delimited text** — null-terminated, length-prefixed, or other framing.

---

## The `pump` helper

Once you have a protocol, you often want to move messages between a connection and the rest of your application without manually writing the read/write loops. `hce::transmit::pump` does exactly that.

```cpp
struct hce::transmit::pump {
    struct state {
        using result = std::optional<std::error_code>;

        /// Awaitable that completes when both directions have finished.
        hce::awt<void> awt;

        /// Result of the inbound (connection → user) direction.
        /// Empty optional means the channel was closed cleanly;
        /// a value means the connection ended with that error_code.
        hce::chan<result> in;

        /// Result of the outbound (user → connection) direction.
        hce::chan<result> out;
    };

    /// Launch a bidirectional pump.
    ///
    /// The protocol object must remain alive for the lifetime of the pump
    /// (until `state.awt` completes). The connection is used for the
    /// lifetime of the pump.
    template<typename T>
    static state launch(
        hce::transmit::protocol::interface<T>& proto,
        hce::transmit::connection& conn,
        hce::chan<T> inbound,   // connection -> user
        hce::chan<T> outbound); // user -> connection
};
```

`launch` starts two concurrent directions and returns a `state` you can use to join and observe the outcome:

- **Reader** — repeatedly calls `proto.recv(conn)` and sends each complete message into the `inbound` channel. Stops on error, EOF, or when the channel is closed.
- **Writer** — receives messages from the `outbound` channel and calls `proto.send(conn, msg)`. Stops when the channel is closed or a send fails.

When a direction ends it performs the corresponding half-close (`shutdown_read` / `shutdown_write`) so the peer can observe a clean shutdown. When both directions finish, the connection is fully closed.

### Example: pump-based echo (network or interprocess)

```cpp
#include "hce/core.hpp"
#include "hce/transmit.hpp"

hce::co<void> echo_via_pump(hce::transmit::connection& conn) {
    hce::transmit::protocol::length_prefixed::byte proto;

    auto inbound  = hce::chan<std::vector<std::byte>>::make();
    auto outbound = hce::chan<std::vector<std::byte>>::make();

    auto state = hce::transmit::pump::launch(proto, conn, inbound, outbound);

    std::vector<std::byte> msg;
    while (co_await inbound.recv(msg)) {
        co_await outbound.send(std::move(msg));
    }

    outbound.close();
    co_await std::move(state.awt);
}
```

The identical code works whether `conn` is a `network::connection` or an `interprocess::connection`.

---

## Summary

| Layer | Responsibility | Typical types |
|-------|----------------|---------------|
| Network backend | Non-blocking readiness, thread affinity | internal (epoll) |
| Interprocess backend | Shared-memory rings + TCP negotiation | internal |
| `transmit::connection` | Byte stream I/O (`send`/`recv`/`send_all`/`recv_all`) | `network::connection`, `interprocess::connection` |
| `protocol::interface<T>` | Framing + serialization into application messages | `length_prefixed::byte`, `length_prefixed::base64`, user-defined |
| `pump` | Bidirectional message shuttle between connection and channels | `pump::state` |
| Application | Business logic | channels, coroutines |

Protocols and the pump are optional. You can stay at the byte level forever if that matches your needs (raw UDP datagrams, a custom binary format you prefer to parse yourself, or simple POD blobs over shared memory). When you want message-oriented communication, implement (or reuse) a `protocol` and, if desired, let `pump` move the messages for you.

Shared-memory interprocess is the preferred path for same-machine communication when low latency and high throughput matter and both sides are under your control. Network remains the way to talk to remote hosts or to arbitrary third-party processes.
