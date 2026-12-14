#include "net/lines.hpp"

namespace scconline::net {
namespace {

bool dial(SOCKET s, const sockaddr_in& addr) {
    u_long nonblocking = 1;
    if (ioctlsocket(s, FIONBIO, &nonblocking)) return false;
    if (raw_ws2::connect(s, raw(addr), sizeof(addr))) {
        if (WSAGetLastError() != WSAEWOULDBLOCK) return false;
        fd_set ready{}, failure{};
        FD_SET(s, &ready);
        FD_SET(s, &failure);
        timeval limit{5, 0};
        if (select(0, nullptr, &ready, &failure, &limit) <= 0 || FD_ISSET(s, &failure)) return false;
        int error = 0, size = sizeof(error);
        if (getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size) || error) return false;
    }
    nonblocking = 0;
    if (ioctlsocket(s, FIONBIO, &nonblocking)) return false;
    const DWORD timeout = 3000;
    for (int key : {SO_RCVTIMEO, SO_SNDTIMEO}) {
        if (raw_ws2::setsockopt(s, SOL_SOCKET, key, reinterpret_cast<const char*>(&timeout), sizeof(timeout))) {
            return false;
        }
    }
    return true;
}

} // namespace

bool Lines::open(const std::string& host, uint16_t port, sockaddr_in* remote) {
    close();
    addrinfo hints{}, *list = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (raw_ws2::getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &list)) return false;
    for (auto entry = list; entry; entry = entry->ai_next) {
        auto endpoint = *reinterpret_cast<sockaddr_in*>(entry->ai_addr);
        tcp.value = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (tcp != INVALID_SOCKET && dial(tcp, endpoint)) {
            if (remote) *remote = endpoint;
            break;
        }
        tcp.close();
    }
    freeaddrinfo(list);
    return tcp != INVALID_SOCKET;
}

bool Lines::read(std::string& line, ULONGLONG deadline) {
    for (;;) {
        auto end = buffer.find('\n');
        if (end != buffer.npos) {
            if (end > 1024) return false;
            line = buffer.substr(0, end);
            buffer.erase(0, end + 1);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            return true;
        }
        if (buffer.size() > 1024) return false;
        auto now = GetTickCount64();
        if (now >= deadline) return false;
        const auto ms = deadline - now;
        timeval timeout{static_cast<long>(ms / 1000), static_cast<long>(ms % 1000) * 1000};
        fd_set ready{};
        FD_SET(tcp.value, &ready);
        if (select(0, &ready, nullptr, nullptr, &timeout) <= 0) return false;
        char temp[512];
        int received = ::recv(tcp, temp, sizeof(temp), 0);
        if (received <= 0) return false;
        buffer.append(temp, received);
    }
}

} // namespace scconline::net
