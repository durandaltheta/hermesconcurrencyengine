# Networking

## Address

```cpp
struct hce::network::address {
    std::string host;
    uint16_t port = 0;
    enum struct type_e { tcp, udp } type = type_e::tcp;
};
```

## Client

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

## Server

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

## Connection I/O

On a `connection`:

- `send(std::span<const std::byte>)` / `recv(std::span<std::byte>)` — single attempt; returns bytes transferred or an error. `EAGAIN`/`EWOULDBLOCK` causes the awaitable to re-register interest.
- `send_all` / `recv_all` — retry until the full span is transferred or an error occurs.
- `close()` — closes the underlying socket.
- `valid()` — true while the socket is open.
- `shutdown_read()` / `shutdown_write()` — half-close the socket.

Both `connection` and `acceptor` are movable (not copyable) and own their sockets. The low-level socket interface is available via `get_socket()` if you need the raw file descriptor or additional options.

All network awaitables suspend the calling coroutine and resume it from the IO backend when the socket is ready, keeping the scheduler free for other work.

---

## Protocols

Raw `send`/`recv` give you bytes. Most real applications need *messages* — discrete, framed units of data (a request, a response, a record, a framed binary blob, etc.).

The networking service provides a small, optional **protocol** abstraction in `hce/transmit.hpp` for this purpose. A protocol is a type that knows how to read one complete message from a connection and write one complete message to a connection. It sits on top of the byte-oriented `connection` API and is free to call `recv`/`recv_all`/`send`/`send_all` (or any other connection methods) as needed.

`hce::transmit::protocol` is part of `transmit.hpp`, included by default in `network.hpp`.

### The `protocol` interface

```cpp
#include "hce/transmit.hpp"
#include "hce/network.hpp"

template<typename RECV_T, typename SEND_T = RECV_T>
struct hce::transmit::protocol {
    virtual ~protocol() {}

    // Read one complete message. May call recv/recv_all internally.
    virtual hce::co<hce::expected<RECV_T, std::error_code>>
    recv(hce::network::connection& conn) = 0;

    // Write one complete message. May call send/send_all internally.
    virtual hce::co<std::error_code>
    send(hce::network::connection& conn, SEND_T msg) = 0;
};
```

`T` is the message type you want to work with at the application level. The protocol is responsible for any framing, length prefixes, delimiters, checksums, or serialization needed to turn a stream of bytes into a sequence of `T` values (and vice versa).

Protocols are ordinary C++ types. You can use the supplied helpers or write your own. Because the methods are coroutines, they compose naturally with the rest of the library.

### Length-prefixed framing (`length_prefixed`)

A common and simple framing scheme is a fixed-size length prefix followed by that many payload bytes. The library includes a ready-to-use implementation for binary blobs:

```cpp
#include "hce/transmit.hpp"
#include "hce/network.hpp"

struct hce::transmit::protocol::length_prefixed::byte
    : public hce::transmit::protocol<std::vector<std::byte>>
{
    static constexpr size_t max_payload = 16 * 1024 * 1024; // safety limit

    hce::co<hce::expected<std::vector<std::byte>, std::error_code>>
    recv(hce::network::connection& conn) override;

    hce::co<std::error_code>
    send(hce::network::connection& conn, std::vector<std::byte> msg) override;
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

#### Example: length-prefixed echo

```cpp
#include "hce/core.hpp"
#include "hce/transmit.hpp"
#include "hce/network.hpp"

hce::co<void> handle_client(hce::network::connection conn) {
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

On the client side the same protocol type is used to send and receive complete messages:

```cpp
#include "hce/core.hpp"
#include "hce/transmit.hpp"
#include "hce/network.hpp"

hce::co<void> client() {
    auto& net = hce::service<hce::network>::get();
    auto conn_exp = co_await net.connect({.host = "127.0.0.1", .port = 8080});
    if (!conn_exp) co_return;

    auto conn = std::move(conn_exp.value());
    hce::transmit::protocol::length_prefixed::byte proto;

    std::vector<std::byte> payload{/* ... */};
    if (auto ec = co_await hce::schedule(proto.send(conn, payload))) {
        // handle error
        co_return;
    }

    auto reply = co_await hce::schedule(proto.recv(conn));
    // ... use reply
}
```

### Writing your own protocol

Any type that implements the two methods above is a valid protocol. Common patterns:

- **Line-based text** — read until `\n` (or `\r\n`), return `std::string`.
- **Fixed-size messages** — always read exactly `N` bytes.
- **Delimiter-framed** — read until a sentinel sequence.
- **Length-prefixed with a different integer size or endianness**.
- **Serialized objects** — length prefix + FlatBuffers / custom binary / etc., returning your domain type instead of `std::vector<std::byte>`.

A minimal line-based example (illustrative, there's already a `hce::transmit::protocol::length_prefixed::base64`):

```cpp
#include "hce/core.hpp"
#include "hce/transmit.hpp"
#include "hce/network.hpp"

struct line_protocol : hce::transmit::protocol<std::string> {
    hce::co<hce::expected<std::string, std::error_code>>
    recv(hce::network::connection& conn) override {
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
    send(hce::network::connection& conn, std::string msg) override {
        msg.push_back('\n');
        auto span = std::as_bytes(std::span(msg));
        co_return co_await conn.send_all(span);
    }
};
```

### The `pump` helper

Once you have a protocol, you often want to move messages between a connection and the rest of your application without manually writing the read/write loops. `hce::transmit::pump` does exactly that (included in `transmit.hpp`, included by default in `network.hpp`).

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
    /// (until `state.awt` completes). The connection is moved in and closed
    /// when both directions finish.
    template<typename T>
    static state launch(
        hce::transmit::protocol<T>& proto,
        hce::network::connection& conn,
        hce::chan<T> inbound,   // connection -> user
        hce::chan<T> outbound); // user -> connection
};
```

`launch` starts two concurrent directions and returns a `state` you can use to join and observe the outcome:

- **Reader** — repeatedly calls `proto.recv(conn)` and sends each complete message into the `inbound` channel. Stops on error, EOF, or when the channel is closed.
- **Writer** — receives messages from the `outbound` channel and calls `proto.send(conn, msg)`. Stops when the channel is closed or a send fails.

When a direction ends it performs the corresponding half-close (`shutdown_read` / `shutdown_write`) so the peer can observe a clean shutdown. When both directions finish, the connection is fully closed.

The `in` and `out` channels in `state` report why each direction stopped. An empty `std::optional` means the corresponding channel was closed by the user; a value means the connection ended with that error.

#### Example: pumping a length-prefixed connection into channels

```cpp
#include "hce/core.hpp"
#include "hce/transmit.hpp"
#include "hce/network.hpp"

hce::co<void> handle_client(hce::network::connection conn) {
    auto inbound  = hce::chan<std::vector<std::byte>>::make();
    auto outbound = hce::chan<std::vector<std::byte>>::make();
    hce::transmit::protocol::length_prefixed::byte proto;

    // Pump runs in the background; we talk only to the channels.
    auto state = hce::transmit::pump::launch<std::vector<std::byte>>(
        proto, conn, inbound, outbound);

    // Application logic talks to channels only.
    std::vector<std::byte> msg;
    while(co_await inbound.recv(msg)) {
        // process msg, possibly reply
        if (!co_await outbound.send(/* response */)) {
            break;
        }
    }

    outbound.close();
    co_await std::move(state.awt);
}
```

This pattern keeps protocol framing and connection lifetime management separate from application logic. The same channels can be used from multiple coroutines, combined with other `hce` primitives (timeouts, etc.), or forwarded to other services. The protocol object must outlive the pump (it is taken by reference).

#### Example: length-prefixed base64 echo 
The base64 protocol frames strings by first base64-encoding them, then applying a length prefix to the encoded form. The length on the wire is the size of the base64 data, not the original string.
```cpp 
#include "hce/core.hpp"
#include "hce/transmit.hpp"
#include "hce/network.hpp"

hce::co<void> handle_client(hce::network::connection conn) {
    hce::transmit::protocol::length_prefixed::base64<> proto;

    while(conn.valid()) {
        auto msg_exp = co_await hce::schedule(proto.recv(conn));

        if(!msg_exp) {
            // clean close, truncation, or decode failure
            break;
        }

        // Echo the original string back.
        if(auto ec = co_await hce::schedule(
                proto.send(conn, std::move(msg_exp.value())))) {
            break;
        }
    }

    conn.close();
}
```

Client side:
```cpp
#include "hce/core.hpp"
#include "hce/transmit.hpp"
#include "hce/network.hpp"

hce::co<void> client() {
    auto& net = hce::service<hce::network>::get();
    auto conn_exp = co_await net.connect({.host = "127.0.0.1", .port = 8080});

    if(!conn_exp) {
        co_return;
    }

    auto conn = std::move(conn_exp.value());
    hce::transmit::protocol::length_prefixed::base64<> proto;

    std::string payload = "Hello, base64-framed world!";

    if(auto ec = co_await hce::schedule(proto.send(conn, payload))) {
        // handle error
        co_return;
    }

    auto reply = co_await hce::schedule(proto.recv(conn));

    if(reply) {
        // reply.value() == payload
    }
}
```

The same protocol works with the pump (channels carry `std::string`):
```cpp
auto inbound  = hce::chan<std::string>::make();
auto outbound = hce::chan<std::string>::make();
hce::transmit::protocol::length_prefixed::base64<> proto;

auto state = hce::transmit::pump::launch<std::string>(
    proto, conn, inbound, outbound);

std::string msg;

while(co_await inbound.recv(msg)) {
    co_await outbound.send(std::move(msg));  // echo
}

outbound.close();
co_await std::move(state.awt);
```

##### Notes:
- The length prefix is the size of the base64 encoding (so a 16 MiB max_payload limit applies after the ~4/3 expansion).
- Decode failures (invalid base64 on the wire) surface as an error from recv.
- The default instantiation (base64<>) uses std::string; the template parameters let you use other std::basic_string specializations if needed.

### Summary

| Layer | Responsibility | Typical types |
|-------|----------------|---------------|
| Socket / epoll backend | Non-blocking readiness, thread affinity | internal |
| `connection` | Byte stream I/O (`send`/`recv`/`send_all`/`recv_all`) | `connection` |
| `protocol<T>` | Framing + serialization into application messages | `length_prefixed::byte`, `length_prefixed::base64`, user-defined |
| `pump` | Bidirectional message shuttle between connection and channels | `pump::state` |
| Application | Business logic | channels, coroutines |

Protocols are optional. You can stay at the byte level forever if that matches your protocol (e.g. raw UDP datagrams, or a custom binary format you prefer to parse yourself). When you want message-oriented communication, implement (or reuse) a `protocol<T>` and, if desired, let `pump` move the messages for you.
