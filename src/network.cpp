//SPDX-License-Identifier: MIT
//Author: Blayne Dennis

#include "hce/network.hpp"

#include <sstream>
#include <arpa/inet.h>
#include <netdb.h>

namespace hce {
namespace detail::network {

// ---------------------------------------------------------------------------
// Helpers — result objects that cross the resume boundary.
// ---------------------------------------------------------------------------

struct error_result {
    std::error_code ec;
};

struct size_result {
    hce::expected<size_t, std::error_code> value;
};

struct connection_result {
    hce::expected<hce::network::connection, std::error_code> value;
};

} 

// ---------------------------------------------------------------------------
// connection
// ---------------------------------------------------------------------------

network::connection::connection(connection&& other) noexcept
    : socket(std::move(other.socket))
{}

network::connection&
network::connection::operator=(connection&& other) noexcept {
    if(this != &other) {
        socket = std::move(other.socket);
    }
    return *this;
}

network::connection::~connection() {
    close();
}

void network::connection::shutdown_read() {
    ::shutdown(get_socket().fd(), SHUT_RD);
}

void network::connection::shutdown_write() {
    ::shutdown(get_socket().fd(), SHUT_WR);
}

void network::connection::close() {
    socket.close();
}

bool network::connection::valid() const {
    return socket.valid();
}

hce::interface::network::socket& network::connection::get_socket() {
    return socket;
}

// ---- send ----------------------------------------------------------------

struct send_awaitable :
    hce::awaitable::lockable<
        hce::spinlock,
        hce::awt<std::error_code>::interface>
{
    send_awaitable(detail::network::socket& s,
                   std::span<const std::byte> d) :
        hce::awaitable::lockable<
            hce::spinlock,
            hce::awt<std::error_code>::interface>(
                slk_,
                hce::awaitable::await::policy::defer,
                hce::awaitable::resume::policy::lock),
        sock(s),
        data(d)
    {
        this->set_on_destroy(*this);
        this->set_on_suspend(&send_awaitable::on_suspend_impl);
        this->set_on_destroy(*this);
        this->set_on_ready(&send_awaitable::on_ready_impl);
        this->set_on_destroy(*this);
        this->set_on_resume(&send_awaitable::on_resume_impl);
        this->set_on_destroy(*this);
        this->set_get_result(&send_awaitable::get_result_impl);
    }

    static bool on_ready_impl(void* v) {
        auto self = (send_awaitable*)v;
        return self->ready_;
    }

    static void on_suspend_impl(void* v) {
        hce::awaitable::interface::on_suspend_default(v);

        auto self = (send_awaitable*)v;
        auto& backend = hce::service<network>::get().get_backend();
        backend.register_op(
            self->sock.fd(),
            hce::interface::network::backend::interest::write,
            self,
            [](int, std::error_code ec, uint32_t, void* user) {
                auto* self = static_cast<send_awaitable*>(user);
                auto* r = new detail::network::error_result;
                r->ec = ec;

                if(!ec) {
                    std::error_code io_ec;
                    ssize_t n = self->sock.send(self->data, io_ec);
                    if(n < 0) {
                        r->ec = io_ec;
                    } else if(n == 0) {
                        r->ec = std::make_error_code(
                            std::errc::resource_unavailable_try_again);
                    } else {
                        self->bytes = static_cast<size_t>(n);
                    }
                }

                self->resume(r);
            });
    }

    static void on_resume_impl(void* v, void* m) {
        auto self = (send_awaitable*)v;
        auto* r = static_cast<detail::network::error_result*>(m);
        self->result = r->ec;
        delete r;
        self->ready_ = true;
    }

    static std::error_code get_result_impl(void* v) {
        auto self = (send_awaitable*)v;
        return self->result;
    }

    hce::spinlock slk_;
    detail::network::socket& sock;
    std::span<const std::byte> data;
    bool ready_ = false;
    std::error_code result;
    size_t bytes = 0;
};

std::string network::connection::info_name() {
    return "hce::network::connection";
}

std::string network::connection::name() const {
    return network::connection::info_name();
}

hce::awt<std::error_code>
network::connection::send(std::span<const std::byte> data) {
    return hce::awt<std::error_code>(new send_awaitable(socket, data));
}

// ---- send_all ------------------------------------------------------------

struct send_all_awaitable :
    hce::awaitable::lockable<
        hce::spinlock,
        hce::awt<std::error_code>::interface>
{
    send_all_awaitable(detail::network::socket& s,
                       std::span<const std::byte> d) :
        hce::awaitable::lockable<
            hce::spinlock,
            hce::awt<std::error_code>::interface>(
                slk_,
                hce::awaitable::await::policy::defer,
                hce::awaitable::resume::policy::lock),
        sock(s),
        data(d)
    {
        this->set_on_destroy(*this);
        this->set_on_suspend(&send_all_awaitable::on_suspend_impl);
        this->set_on_destroy(*this);
        this->set_on_ready(&send_all_awaitable::on_ready_impl);
        this->set_on_destroy(*this);
        this->set_on_resume(&send_all_awaitable::on_resume_impl);
        this->set_on_destroy(*this);
        this->set_get_result(&send_all_awaitable::get_result_impl);
    }

    bool try_progress() {
        while(offset < data.size()) {
            std::error_code ec;
            ssize_t n = sock.send(data.subspan(offset), ec);

            if(n > 0) {
                offset += static_cast<size_t>(n);
                continue;
            }

            if(!ec || ec == std::errc::resource_unavailable_try_again) {
                return false;               // need writability
            }

            // hard error
            result = ec;
            ready_ = true;
            return true;
        }

        result = {};
        ready_ = true;
        return true;                        // all sent
    }

    static bool on_ready_impl(void* v) {
        auto self = (send_all_awaitable*)v;
        return self->ready_ || self->try_progress();
    }

    static void on_suspend_impl(void* v) {
        hce::awaitable::interface::on_suspend_default(v);

        auto self = (send_all_awaitable*)v;
        auto& backend = hce::service<network>::get().get_backend();
        backend.register_op(
            self->sock.fd(),
            hce::interface::network::backend::interest::write,
            self,
            [](int, std::error_code ec, uint32_t, void* user) {
                auto* self = static_cast<send_all_awaitable*>(user);

                if(ec) {
                    auto* r = new detail::network::error_result;
                    r->ec = ec;
                    self->resume(r);
                    return;
                }

                if(self->try_progress()) {
                    auto* r = new detail::network::error_result;
                    r->ec = self->result;
                    self->resume(r);
                } else {
                    // still need more — re-register
                    self->on_suspend();
                }
            });
    }

    static void on_resume_impl(void* v, void* m) {
        auto self = (send_all_awaitable*)v;
        auto* r = static_cast<detail::network::error_result*>(m);
        self->result = r->ec;
        delete r;
        self->ready_ = true;
    }

    static std::error_code get_result_impl(void* v) {
        auto self = (send_all_awaitable*)v;
        return self->result;
    }

    hce::spinlock slk_;
    detail::network::socket& sock;
    std::span<const std::byte> data;
    size_t offset = 0;
    bool ready_ = false;
    std::error_code result;
};

hce::awt<std::error_code>
network::connection::send_all(std::span<const std::byte> data) {
    return hce::awt<std::error_code>(new send_all_awaitable(socket, data));
}

// ---- recv ----------------------------------------------------------------

struct recv_awaitable :
    hce::awaitable::lockable<
        hce::spinlock,
        hce::awt<hce::expected<size_t, std::error_code>>::interface>
{
    recv_awaitable(detail::network::socket& s, std::span<std::byte> b) :
        hce::awaitable::lockable<
            hce::spinlock,
            hce::awt<hce::expected<size_t, std::error_code>>::interface>(
                slk_,
                hce::awaitable::await::policy::defer,
                hce::awaitable::resume::policy::lock),
        sock(s),
        buf(b)
    {
        this->set_on_destroy(*this);
        this->set_on_suspend(&recv_awaitable::on_suspend_impl);
        this->set_on_destroy(*this);
        this->set_on_ready(&recv_awaitable::on_ready_impl);
        this->set_on_destroy(*this);
        this->set_on_resume(&recv_awaitable::on_resume_impl);
        this->set_on_destroy(*this);
        this->set_get_result(&recv_awaitable::get_result_impl);
    }

    static bool on_ready_impl(void* v) {
        auto self = (recv_awaitable*)v;
        return self->ready_;
    }

    static void on_suspend_impl(void* v) {
        hce::awaitable::interface::on_suspend_default(v);

        auto self = (recv_awaitable*)v;
        auto& backend = hce::service<network>::get().get_backend();
        backend.register_op(
            self->sock.fd(),
            hce::interface::network::backend::interest::read,
            self,
            [](int, std::error_code ec, uint32_t, void* user) {
                auto* self = static_cast<recv_awaitable*>(user);
                auto* r = new detail::network::size_result;
                if(ec) {
                    r->value = hce::unexpected(ec);
                } else {
                    std::error_code io_ec;
                    ssize_t n = self->sock.recv(self->buf, io_ec);
                    if(n < 0) {
                        r->value = hce::unexpected(io_ec);
                    } else {
                        r->value = static_cast<size_t>(n);
                    }
                }
                self->resume(r);
            });
    }

    static void on_resume_impl(void* v, void* m) {
        auto self = (recv_awaitable*)v;
        auto* r = static_cast<detail::network::size_result*>(m);
        self->result = std::move(r->value);
        delete r;
        self->ready_ = true;
    }

    static hce::expected<size_t, std::error_code> get_result_impl(void* v) {
        auto self = (recv_awaitable*)v;
        return self->result;
    }

    hce::spinlock slk_;
    detail::network::socket& sock;
    std::span<std::byte> buf;
    bool ready_ = false;
    hce::expected<size_t, std::error_code> result;
};

hce::awt<hce::expected<size_t, std::error_code>>
network::connection::recv(std::span<std::byte> data) {
    return hce::awt<hce::expected<size_t, std::error_code>>(
        new recv_awaitable(socket, data));
}

// ---- recv_all ------------------------------------------------------------

struct recv_all_awaitable :
    hce::awaitable::lockable<
        hce::spinlock,
        hce::awt<hce::expected<size_t, std::error_code>>::interface>
{
    recv_all_awaitable(detail::network::socket& s, std::span<std::byte> b) :
        hce::awaitable::lockable<
            hce::spinlock,
            hce::awt<hce::expected<size_t, std::error_code>>::interface>(
                slk_,
                hce::awaitable::await::policy::defer,
                hce::awaitable::resume::policy::lock),
        sock(s),
        buf(b)
    {
        this->set_on_destroy(*this);
        this->set_on_suspend(&recv_all_awaitable::on_suspend_impl);
        this->set_on_destroy(*this);
        this->set_on_ready(&recv_all_awaitable::on_ready_impl);
        this->set_on_destroy(*this);
        this->set_on_resume(&recv_all_awaitable::on_resume_impl);
        this->set_on_destroy(*this);
        this->set_get_result(&recv_all_awaitable::get_result_impl);
    }

    bool try_progress() {
        while(offset < buf.size()) {
            std::error_code ec;
            ssize_t n = sock.recv(buf.subspan(offset), ec);

            if(n > 0) {
                offset += static_cast<size_t>(n);
                continue;
            }

            if(n == 0 && !ec) {             // EOF
                result = offset;
                ready_ = true;
                return true;
            }

            if(!ec || ec == std::errc::resource_unavailable_try_again) {
                return false;               // need readability
            }

            result = hce::unexpected(ec);
            ready_ = true;
            return true;
        }

        result = offset;
        ready_ = true;
        return true;
    }

    static bool on_ready_impl(void* v) {
        auto self = (recv_all_awaitable*)v;
        return self->ready_ || self->try_progress();
    }

    static void on_suspend_impl(void* v) {
        hce::awaitable::interface::on_suspend_default(v);

        auto self = (recv_all_awaitable*)v;
        auto& backend = hce::service<network>::get().get_backend();
        backend.register_op(
            self->sock.fd(),
            hce::interface::network::backend::interest::read,
            self,
            [](int, std::error_code ec, uint32_t, void* user) {
                auto* self = static_cast<recv_all_awaitable*>(user);

                if(ec) {
                    auto* r = new detail::network::size_result;
                    r->value = hce::unexpected(ec);
                    self->resume(r);
                    return;
                }

                if(self->try_progress()) {
                    auto* r = new detail::network::size_result;
                    r->value = std::move(self->result);
                    self->resume(r);
                } else {
                    self->on_suspend();
                }
            });
    }

    static void on_resume_impl(void* v, void* m) {
        auto self = (recv_all_awaitable*)v;
        auto* r = static_cast<detail::network::size_result*>(m);
        self->result = std::move(r->value);
        delete r;
        self->ready_ = true;
    }

    static hce::expected<size_t, std::error_code> get_result_impl(void* v) {
        auto self = (recv_all_awaitable*)v;
        return self->result;
    }

    hce::spinlock slk_;
    detail::network::socket& sock;
    std::span<std::byte> buf;
    size_t offset = 0;
    bool ready_ = false;
    hce::expected<size_t, std::error_code> result;
};

hce::awt<hce::expected<size_t, std::error_code>>
network::connection::recv_all(std::span<std::byte> data) {
    return hce::awt<hce::expected<size_t, std::error_code>>(
        new recv_all_awaitable(socket, data));
}

// ---------------------------------------------------------------------------
// acceptor
// ---------------------------------------------------------------------------

network::acceptor::acceptor(acceptor&& other) noexcept
    : socket(std::move(other.socket))
{}

network::acceptor&
network::acceptor::operator=(acceptor&& other) noexcept {
    if(this != &other) {
        socket = std::move(other.socket);
    }
    return *this;
}

network::acceptor::~acceptor() {
    close();
}

void network::acceptor::close() {
    socket.close();
}

hce::interface::network::socket& network::acceptor::get_socket() {
    return socket;
}

struct accept_awaitable :
    hce::awaitable::lockable<
        hce::spinlock,
        hce::awt<hce::expected<network::connection,
                               std::error_code>>::interface>
{
    explicit accept_awaitable(detail::network::socket& s) :
        hce::awaitable::lockable<
            hce::spinlock,
            hce::awt<hce::expected<network::connection,
                                   std::error_code>>::interface>(
                slk_,
                hce::awaitable::await::policy::defer,
                hce::awaitable::resume::policy::lock),
        sock(s)
    {
        this->set_on_destroy(*this);
        this->set_on_suspend(&accept_awaitable::on_suspend_impl);
        this->set_on_destroy(*this);
        this->set_on_ready(&accept_awaitable::on_ready_impl);
        this->set_on_destroy(*this);
        this->set_on_resume(&accept_awaitable::on_resume_impl);
        this->set_on_destroy(*this);
        this->set_get_result(&accept_awaitable::get_result_impl);
    }

    static bool on_ready_impl(void* v) {
        auto self = (accept_awaitable*)v;
        return self->ready_;
    }

    static void on_suspend_impl(void* v) {
        hce::awaitable::interface::on_suspend_default(v);

        auto self = (accept_awaitable*)v;
        auto& backend = hce::service<network>::get().get_backend();
        backend.register_op(
            self->sock.fd(),
            hce::interface::network::backend::interest::read,
            self,
            [](int, std::error_code ec, uint32_t, void* user) {
                auto* self = static_cast<accept_awaitable*>(user);
                auto* r = new detail::network::connection_result;
                if(ec) {
                    r->value = hce::unexpected(ec);
                } else {
                    sockaddr_storage addr{};
                    socklen_t len = sizeof(addr);
                    int cfd = ::accept4(self->sock.fd(),
                                        reinterpret_cast<sockaddr*>(&addr),
                                        &len,
                                        SOCK_NONBLOCK | SOCK_CLOEXEC);
                    if(cfd < 0) {
                        r->value = hce::unexpected(std::error_code(
                            errno, std::system_category()));
                    } else {
                        network::connection conn;
                        static_cast<detail::network::socket&>(conn.get_socket()) 
                            = detail::network::socket(cfd);
                        r->value = std::move(conn);
                    }
                }
                self->resume(r);
            });
    }

    static void on_resume_impl(void* v, void* m) {
        auto self = (accept_awaitable*)v;
        auto* r = static_cast<detail::network::connection_result*>(m);
        self->result = std::move(r->value);
        delete r;
        self->ready_ = true;
    }

    static hce::expected<network::connection, std::error_code> get_result_impl(void* v) {
        auto self = (accept_awaitable*)v;
        return std::move(self->result);
    }

    hce::spinlock slk_;
    detail::network::socket& sock;
    bool ready_ = false;
    hce::expected<network::connection, std::error_code> result;
};

hce::awt<hce::expected<network::connection, std::error_code>>
network::acceptor::accept() {
    return hce::awt<hce::expected<network::connection, std::error_code>>(
        new accept_awaitable(socket));
}

// ---------------------------------------------------------------------------
// network service
// ---------------------------------------------------------------------------

network::network() {
}

network::~network() {
    if(backend) {
        backend->stop();
    }
}

std::string network::info_name() {
    return "hce::network";
}

std::string network::name() const {
    return network::info_name();
}

// ---- connect -------------------------------------------------------------

struct connect_awaitable :
    hce::awaitable::lockable<
        hce::spinlock,
        hce::awt<hce::expected<network::connection,
                               std::error_code>>::interface>
{
    explicit connect_awaitable(const network::address& a) :
        hce::awaitable::lockable<
            hce::spinlock,
            hce::awt<hce::expected<network::connection,
                                   std::error_code>>::interface>(
                slk_,
                hce::awaitable::await::policy::defer,
                hce::awaitable::resume::policy::lock),
        addr(a)
    {
        this->set_on_destroy(*this);
        this->set_on_suspend(&connect_awaitable::on_suspend_impl);
        this->set_on_destroy(*this);
        this->set_on_ready(&connect_awaitable::on_ready_impl);
        this->set_on_destroy(*this);
        this->set_on_resume(&connect_awaitable::on_resume_impl);
        this->set_on_destroy(*this);
        this->set_get_result(&connect_awaitable::get_result_impl);
    }

    // Returns true if the operation is already finished (success or hard error).
    bool try_connect() {
        if(ready_) return true;

        addrinfo hints{};
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = (addr.type == network::address::type_e::udp)
            ? SOCK_DGRAM
            : SOCK_STREAM;

        addrinfo* res = nullptr;
        int rc = ::getaddrinfo(addr.host.c_str(),
                               std::to_string(addr.port).c_str(),
                               &hints, &res);
        if(rc != 0) {
            result = hce::unexpected(std::make_error_code(
                std::errc::host_unreachable));
            ready_ = true;
            return true;
        }

        int fd = ::socket(res->ai_family,
                          res->ai_socktype | SOCK_NONBLOCK | SOCK_CLOEXEC,
                          res->ai_protocol);
        if(fd < 0) {
            ::freeaddrinfo(res);
            result = hce::unexpected(std::error_code(
                errno, std::system_category()));
            ready_ = true;
            return true;
        }

        static_cast<detail::network::socket&>(pending.get_socket())
            = detail::network::socket(fd);

        int cr = ::connect(fd, res->ai_addr, res->ai_addrlen);
        ::freeaddrinfo(res);

        if(cr == 0) {
            // Immediate success (typical for UDP, possible for TCP on localhost)
            result = std::move(pending);
            ready_ = true;
            return true;
        }

        if(errno != EINPROGRESS) {
            result = hce::unexpected(std::error_code(
                errno, std::system_category()));
            ready_ = true;
            return true;
        }

        // EINPROGRESS — need writability
        return false;
    }

    static bool on_ready_impl(void* v) {
        auto self = (connect_awaitable*)v;
        return self->try_connect();
    }

    static void on_suspend_impl(void* v) {
        hce::awaitable::interface::on_suspend_default(v);

        auto self = (connect_awaitable*)v;
        // try_connect() already created the socket and saw EINPROGRESS.
        // Just register for write.
        auto& backend = hce::service<network>::get().get_backend();
        int fd = static_cast<detail::network::socket&>(self->pending.get_socket()).fd();

        backend.register_op(
            fd,
            hce::interface::network::backend::interest::write,
            self,
            [](int fd, std::error_code ec, uint32_t, void* user) {
                auto* self = static_cast<connect_awaitable*>(user);
                auto* r = new detail::network::connection_result;
                if(ec) {
                    r->value = hce::unexpected(ec);
                } else {
                    int err = 0;
                    socklen_t len = sizeof(err);
                    if(::getsockopt(fd, SOL_SOCKET, SO_ERROR,
                                     &err, &len) < 0 || err != 0) {
                        r->value = hce::unexpected(std::error_code(
                            err ? err : errno, std::system_category()));
                    } else {
                        r->value = std::move(self->pending);
                    }
                }
                self->resume(r);
            });
    }

    static void on_resume_impl(void* v, void* m) {
        auto self = (connect_awaitable*)v;
        auto* r = static_cast<detail::network::connection_result*>(m);
        self->result = std::move(r->value);
        delete r;
        self->ready_ = true;
    }

    static hce::expected<network::connection, std::error_code> get_result_impl(void* v) {
        auto self = (connect_awaitable*)v;
        return std::move(self->result);
    }

    hce::spinlock slk_;
    network::address addr;
    network::connection pending;
    bool ready_ = false;
    hce::expected<network::connection, std::error_code> result;
};

hce::awt<hce::expected<network::connection, std::error_code>>
network::connect(const address& addr) {
    return hce::awt<hce::expected<network::connection, std::error_code>>(
        new connect_awaitable(addr));
}

// ---- listen --------------------------------------------------------------

hce::expected<network::acceptor, std::error_code>
network::listen(const address& addr, int backlog) {
    const bool is_udp = (addr.type == address::type_e::udp);
    int socktype = is_udp ? SOCK_DGRAM : SOCK_STREAM;

    int fd = ::socket(AF_INET, socktype | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return hce::unexpected(std::error_code(errno, std::system_category()));
    }

    int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

    sockaddr_in sa{};
    sa.sin_family = AF_INET;
    sa.sin_port = htons(addr.port);
    if (addr.host.empty() || addr.host == "0.0.0.0") {
        sa.sin_addr.s_addr = INADDR_ANY;
    } else if (::inet_pton(AF_INET, addr.host.c_str(), &sa.sin_addr) != 1) {
        ::close(fd);
        return hce::unexpected(std::make_error_code(std::errc::invalid_argument));
    }

    if (::bind(fd, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) < 0) {
        ::close(fd);
        return hce::unexpected(std::error_code(errno, std::system_category()));
    }

    // UDP has no listen()
    if (!is_udp && ::listen(fd, backlog) < 0) {
        ::close(fd);
        return hce::unexpected(std::error_code(errno, std::system_category()));
    }

    acceptor a;
    a.socket = detail::network::socket(fd);
    return a;
}
    
void network::install_backend(std::unique_ptr<hce::interface::network::backend> b) {
    backend = std::move(b);
    backend->start();
}

hce::interface::network::backend& network::get_backend() {
    return *backend;
}

} // hce

