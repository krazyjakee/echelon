#pragma once
#include "net/socket.hpp"
#include <string>

namespace echelon::net {
// Bounded, newline-delimited control messages for Noray and nohub.
class Lines {
    Socket tcp;
    std::string buffer;
public:
    bool open(const std::string& host, uint16_t port, sockaddr_in* remote = nullptr);
    SOCKET socket_handle() const { return tcp.value; }
    bool buffered() const { return buffer.find('\n') != std::string::npos; }
    bool send(std::string_view data) { return send_all(tcp, data); }
    bool read(std::string& line, ULONGLONG deadline);
    void close() { tcp.close(); buffer.clear(); }
};
}
