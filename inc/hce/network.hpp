#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis

#include "hce/owner.hpp"
#include "hce/expected.hpp"
#include "hce/printable.hpp"
#include "hce/transmit.hpp"
#include "hce/network/config.hpp"
#include "hce/network/interface.hpp"
#include "hce/network/epoll_backend.hpp"
#include "hce/network/socket.hpp"
#include "hce/atomic.hpp"
#include "hce/coroutine.hpp"
#include "hce/scheduler.hpp"
#include "hce/channel.hpp"

namespace hce {

/**
 @brief a tcp networking service 

 Allows coroutines to form network connections, send, and receive.
 */
struct network : service<network>, printable {
    struct address {
        enum struct type_e {
            tcp,
            udp
        };

        std::string host;
        uint16_t port = 0;
        type_e type = type_e::tcp;
    };

    struct acceptor;

    /**
     @brief a connected TCP stream. 

     Movable, owns the socket. 
     */
    struct connection : public hce::transmit::connection {
        connection() = default;
        connection(const connection&) = delete;
        connection(connection&&) noexcept;
        connection& operator=(const connection&) = delete;
        connection& operator=(connection&&) noexcept;
        ~connection();

        static std::string info_name();
        std::string name() const override;

        hce::awt<std::error_code> send(std::span<const std::byte> data) override;
        hce::awt<std::error_code> send_all(std::span<const std::byte> data) override;
        hce::awt<hce::expected<size_t, std::error_code>> recv(std::span<std::byte> data) override;
        hce::awt<hce::expected<size_t, std::error_code>> recv_all(std::span<std::byte> data) override;
        void shutdown_read() override;
        void shutdown_write() override;
        void close() override;
        bool valid() const override;

        /// return the socket via its interface
        hce::interface::network::socket& get_socket();

    private:
        detail::network::socket socket;

        friend struct acceptor;
        friend struct network;
    };

    /**
     @brief listening server socket 
     */
    struct acceptor {
        acceptor() = default;
        acceptor(const acceptor&) = delete;
        acceptor(acceptor&&) noexcept;
        ~acceptor();

        acceptor& operator=(const acceptor&) = delete;
        acceptor& operator=(acceptor&&) noexcept;

        /**
         @brief accept one connection 

         The returned connection is already non-blocking and affinity-assigned 
         to an IO thread.

         @return an expected connection and error code
         */
        hce::awt<hce::expected<connection, std::error_code>> accept();

        /**
         @brief close the socket connection
         */
        void close();

        /// return the socket via its interface
        hce::interface::network::socket& get_socket();

    private:
        detail::network::socket socket;

        friend struct network;
    };

    network(const network&) = delete;
    network(network&&) = delete;
    virtual ~network();

    static std::string info_name();
    std::string name() const;

    network& operator=(const network&) = delete;
    network& operator=(network&&) = delete;

    /**
     @brief establish a client connection 

     @param addr the address to connect to
     @return an expected connection and error code
     */
    hce::awt<hce::expected<connection, std::error_code>> connect(const address& addr);

    /**
     @brief establish a server connection

     @param addr the address to connect to
     @param backlog the maximum length to which the queue of pending connections for sockfd may grow.
     @return an expected acceptor and error code
     */
    hce::expected<acceptor, std::error_code> listen(const address& addr, int backlog = SOMAXCONN);

    /// install a backend
    void install_backend(std::unique_ptr<hce::interface::network::backend> b);

    /// return the backend via its interface
    hce::interface::network::backend& get_backend();

private:
    network();

    std::unique_ptr<hce::interface::network::backend> backend;

    friend hce::owner<network>;
};

}
