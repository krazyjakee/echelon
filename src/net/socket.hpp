#pragma once
#include <winsock2.h>
#include <ws2tcpip.h>
#include <cstdint>
#include <string_view>

namespace echelon::net {
struct Socket {
    SOCKET value = INVALID_SOCKET;
    Socket() = default;
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    ~Socket() { close(); }
    void close() {
        if (value != INVALID_SOCKET) closesocket(value);
        value = INVALID_SOCKET;
    }
    operator SOCKET() const { return value; }
};

inline sockaddr_in address(uint32_t ip, uint16_t port) {
    sockaddr_in result{};
    result.sin_family = AF_INET;
    result.sin_port = htons(port);
    result.sin_addr.s_addr = htonl(ip);
    return result;
}

inline bool same(const sockaddr_in& a, const sockaddr_in& b) {
    return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port;
}

inline sockaddr* raw(sockaddr_in& a) { return reinterpret_cast<sockaddr*>(&a); }
inline const sockaddr* raw(const sockaddr_in& a) { return reinterpret_cast<const sockaddr*>(&a); }

inline bool bind_udp(Socket& s, sockaddr_in& addr) {
    s.value = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    int length = sizeof(addr);
    if (s == INVALID_SOCKET || bind(s, raw(addr), length) || getsockname(s, raw(addr), &length))
        return false;
    const int size = 256 * 1024;
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&size), sizeof(size));
    return true;
}

inline bool send_udp(SOCKET s, const sockaddr_in& to, std::string_view data) {
    const int length = static_cast<int>(data.size());
    return sendto(s, data.data(), length, 0, raw(to), sizeof(to)) == length;
}

inline bool send_all(SOCKET s, std::string_view data) {
    while (!data.empty()) {
        int sent = send(s, data.data(), static_cast<int>(data.size()), 0);
        if (sent <= 0) return false;
        data.remove_prefix(sent);
    }
    return true;
}
}
