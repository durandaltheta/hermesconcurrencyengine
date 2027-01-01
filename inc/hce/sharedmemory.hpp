#pragma once 
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis

#include <cstddef>
#include <system_error>

#include "hce/core.hpp"
#include "hce/transmit.hpp"
#include "hce/network.hpp"

namespace hce {

/**
 @brief interprocess mechanisms used to transfer data across programs running on the same device/hardware over shared memory.

 Shared memory transfer is *extremely* fast compared to network communication, 
 comparable to mutex synchronized thread-to-thread channel communication.

 Because the transferred data is shared memory, everything sent and received 
 needs to be POD (Plain Old Data).
 */
namespace sharedmemory {

struct connection;

struct config {
    /// the maximum size of data used in the byte ring for transmission
    size_t ring_bytes = 1u << 20; // each direction, rounded up to 2^n
};

/**
 @brief the host side of the interprocess shared memory communication.

 Creates and manages a segment of shared memory that will be used to send and 
 receive bytes over the returned hce::interprocess::connection. 

 @param tcp a tcp connection with some client 
 @param cfg the configuration for this interprocess 
 */
hce::co<hce::expected<sharedmemory::connection, std::error_code>>
host(network::connection tcp, sharedmemory::config cfg = {});

/**
 @brief connects to a host side of the interprocess communication.

 Connects to a shared memory host and returns a connection object which can 
 send and receive bytes over shared memory.

 @param tcp a tcp connection with some host
 */
hce::co<hce::expected<sharedmemory::connection, std::error_code>>
join(network::connection tcp);

/**
 @brief a shared memory interprocess connection
 */
struct connection : transmit::connection {
    struct config {
        /**
         The number of hce::yield attempts before blocking. The higher this 
         number the more reliable rapid communication can happen between two 
         processes by repeatedly attempting to finish a send/recv instead of 
         blocking. However, the higher this number the higher coroutine churn, 
         potentially wasting CPU.

         This is a configurable trade-off left to the user's needs.
         */
        int spin = 16; 
    };

    connection() = default;
    connection(connection&&) noexcept;
    connection& operator=(connection&&) noexcept;
    ~connection();

    static std::string info_name();
    std::string name() const override;

    /// configure the connection
    void configure(const config& cfg);

    /// return the configuration
    const config& get_config();

    hce::awt<std::error_code> send(std::span<const std::byte>) override;
    hce::awt<std::error_code> send_all(std::span<const std::byte>) override;
    hce::awt<hce::expected<size_t, std::error_code>>
        recv(std::span<std::byte>) override;
    hce::awt<hce::expected<size_t, std::error_code>>
        recv_all(std::span<std::byte>) override;
    void shutdown_read() override;
    void shutdown_write() override;
    void close() override;
    bool valid() const override;

private:
    struct state;
    struct write_op;
    struct read_op;

    hce::co<std::error_code> write_co(
            std::shared_ptr<state> st_,
            const config&,
            std::span<const std::byte> data,
            bool all);

    hce::co<hce::expected<size_t, std::error_code>> read_co(
            std::shared_ptr<state> st_,
            const config&,
            std::span<std::byte> data,
            bool all);

    explicit connection(std::shared_ptr<state> st);
    std::shared_ptr<state> st_;
    config cfg_;

    friend hce::co<hce::expected<connection, std::error_code>>
    host(network::connection tcp, sharedmemory::config cfg);

    friend hce::co<hce::expected<connection, std::error_code>>
    join(network::connection tcp);
};

} // sharedmemory
} // hce
