#pragma once

#include "net/socket.hpp"
#include <string>
#include <string_view>

namespace scconline::net {

class Lines {
    Socket tcp;
    std::string buffer;
public:
    bool open(const std::string& host, uint16_t port, sockaddr_in* remote = nullptr);
    void close() { tcp.close(); buffer.clear(); }
    bool send(std::string_view text) const { return tcp != INVALID_SOCKET && send_all(tcp, text); }
    bool read(std::string& line, ULONGLONG deadline);
    bool buffered() const { return !buffer.empty(); }
    SOCKET socket() const { return tcp; }
};

} // namespace scconline::net
