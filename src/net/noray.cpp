#include "net/noray.hpp"
#include "core/log.hpp"
#include <charconv>

namespace scconline::net {
namespace {

bool port_number(std::string_view text, uint16_t& port) {
    const auto end = text.data() + text.size();
    auto result = std::from_chars(text.data(), end, port);
    return result.ec == std::errc{} && result.ptr == end && port;
}

} // namespace

bool valid_code(std::string_view text) {
    constexpr auto alphabet = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-";
    return !text.empty() && text.size() <= 256 && text.find_first_not_of(alphabet) == text.npos;
}

bool parse_endpoint(std::string_view text, uint16_t port, sockaddr_in& result) {
    auto colon = text.find(':');
    if (colon != text.npos && !port_number(text.substr(colon + 1), port)) return false;
    auto ip = text.substr(0, colon);
    if (!port || ip.size() > 15 || ip.find('\0') != ip.npos) return false;
    auto candidate = address(0, port);
    if (InetPtonA(AF_INET, std::string(ip).c_str(), &candidate.sin_addr) != 1) return false;
    const auto host = ntohl(candidate.sin_addr.s_addr);
    if (!host || host >= 0xe0000000) return false;
    result = candidate;
    return true;
}

bool NorayClient::start(const Config& cfg, SOCKET udp) {
    if (!tcp.open(cfg.noray_host, cfg.noray_port, &registrar) || !tcp.send("register-host\n")) return false;
    registrar.sin_port = htons(cfg.registrar_port);
    for (int i = 0; i < 2; ++i) {
        std::string line;
        if (!tcp.read(line, GetTickCount64() + 3000)) return false;
        if (line.starts_with("set-oid ")) oid = line.substr(8);
        if (line.starts_with("set-pid ")) pid = line.substr(8);
    }
    if (!valid_code(oid) || !valid_code(pid)) return false;

    for (int i = 0; i < 10; ++i) {
        refresh(udp);
        fd_set ready{};
        FD_SET(udp, &ready);
        timeval wait{0, 400000};
        if (select(0, &ready, nullptr, nullptr, &wait) <= 0) continue;
        sockaddr_in from{};
        int length = sizeof(from);
        char reply[512];
        if (raw_ws2::recvfrom(udp, reply, sizeof(reply), 0, raw(from), &length) == 2 &&
            same(from, registrar) && std::string_view(reply, 2) == "OK") {
            return true;
        }
    }
    SCC_ERROR("Noray UDP registration timed out on port %u", cfg.registrar_port);
    return false;
}

void NorayClient::refresh(SOCKET udp) const {
    send_udp(udp, registrar, pid);
}

bool NorayClient::request(std::string_view code, bool relay) {
    if (!valid_code(code)) return false;
    return tcp.send((relay ? "connect-relay " : "connect ") + std::string(code) + "\n");
}

bool NorayClient::receive(sockaddr_in& target, bool& relay) {
    std::string line;
    if (!tcp.read(line, GetTickCount64() + 3000)) return false;
    relay = line.starts_with("connect-relay ");
    if (relay) {
        uint16_t port = 0;
        if (!port_number(std::string_view(line).substr(14), port)) return false;
        target = registrar;
        target.sin_port = htons(port);
        return true;
    }
    return line.starts_with("connect ") && parse_endpoint(std::string_view(line).substr(8), 0, target);
}

} // namespace scconline::net
