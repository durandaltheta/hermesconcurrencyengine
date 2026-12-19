#include "hce/interprocess.hpp"

namespace hce {
namespace interprocess {

hce::co<hce::expected<interprocess::connection, std::error_code>>
host(network::connection tcp, config cfg) {
    return {};
}

/**
 @brief connects to a host side of the interprocess communication.

 Connects to a shared memory host and returns a connection object which can 
 send and receive bytes over shared memory.

 @param tcp a tcp connection with some host
 */
hce::co<hce::expected<interprocess::connection, std::error_code>>
join(network::connection tcp) {
    return {};
}


connection::connection(connection::connection&& other) noexcept {
}

connection::connection& operator=(connection::connection&& other) noexcept {
}

connection::~connection() {
}

std::string connection::info_name(){
    return "hce::interprocess::connection";
}

std::string connection::name() const {
    return connection::info_name();
}

hce::awt<std::error_code> 
connection::send(std::span<const std::byte>) override {
    return {};
}

hce::awt<std::error_code> 
connection::send_all(std::span<const std::byte>) override {
    return {};
}

hce::awt<hce::expected<size_t, std::error_code>>
connection::recv(std::span<std::byte>) override {
    return {};
}

hce::awt<hce::expected<size_t, std::error_code>>
connection::recv_all(std::span<std::byte>) override {
    return {};
}

void connection::shutdown_read() override { 
}

void connection::shutdown_write() override {
}

void connection::close() override {
}

bool connection::valid() const override {
}

} //interprocess
} // hce
