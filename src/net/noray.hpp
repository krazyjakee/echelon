#pragma once
#include "core/config.hpp"
#include "net/lines.hpp"
#include <string>

namespace echelon::net {
bool parse_endpoint(std::string_view text, uint16_t default_port, sockaddr_in& address);
bool valid_code(std::string_view text);

class NorayClient {
    Lines tcp;
    sockaddr_in registrar{};
    std::string pid;
public:
    std::string oid;
    bool start(const Config& cfg, SOCKET udp);
    bool request(std::string_view code, bool relay);
    bool receive(sockaddr_in& target, bool& relay);
    void refresh(SOCKET udp) const;
    SOCKET control() const { return tcp.socket_handle(); }
    bool buffered() const { return tcp.buffered(); }
};
}
