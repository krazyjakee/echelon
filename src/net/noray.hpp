#pragma once

#include "net/lines.hpp"
#include "core/config.hpp"
#include <string>
#include <string_view>

namespace scconline::net {

bool valid_code(std::string_view text);
bool parse_endpoint(std::string_view text, uint16_t port, sockaddr_in& result);

class NorayClient {
    Lines tcp;
    sockaddr_in registrar{};
public:
    std::string oid, pid;
    bool start(const Config& cfg, SOCKET udp);
    void refresh(SOCKET udp) const;
    bool request(std::string_view code, bool relay);
    bool receive(sockaddr_in& target, bool& relay);
    bool buffered() const { return tcp.buffered(); }
    SOCKET control() const { return tcp.socket(); }
};

} // namespace scconline::net
