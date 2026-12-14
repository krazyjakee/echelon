#include "net/bridge.hpp"
#include "net/matchmaking.hpp"
#include "core/imports.hpp"
#include "core/log.hpp"
#include "platform/instances.hpp"
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace echelon::net {

// Agora session replies carry an address count (including a sentinel)
// and typed IPv4/port pairs. Collapse the list to the actual sender.
// Port bytes 23 8f encode 9103 in network order.
int fix_session(char* data, int length, int capacity, uint32_t sender) {
    constexpr int start = 0x5c;
    constexpr int stride = 8;
    if (!data || length <= 500 || capacity < length) return length;
    auto bytes = reinterpret_cast<unsigned char*>(data);
    int count = bytes[start - 1];
    if (count > 9) return length;
    int entries = count ? count - 1 : 0;
    if (!entries && capacity - length < stride) return length;
    for (int i = 0; i < entries; ++i) {
        auto row = bytes + start + i * stride;
        if (row[0] != 7 || row[5] != 5) return length;
    }
    int tail = start + entries * stride;
    std::memmove(bytes + start + stride, bytes + tail, length - tail);
    bytes[start - 1] = 2;
    bytes[start] = 7;
    std::memcpy(bytes + start + 1, &sender, sizeof(sender));
    bytes[start + 5] = 5;
    bytes[start + 6] = 0x23;
    bytes[start + 7] = 0x8f;
    return length + (1 - entries) * stride;
}

namespace {
Bridge bridge;
constexpr uint32_t peer = 0xc0000201; // TEST-NET-1 virtual address inside the game
constexpr int min_buffer = 256 * 1024;
Channel* channel_for(SOCKET s) {
    for (auto c : bridge.channels)
        if (c->game.load() == s && s != INVALID_SOCKET) return c;
    return nullptr;
}

int WSAAPI bind_game(SOCKET s, const sockaddr* addr, int length) {
    if (addr && length >= int(sizeof(sockaddr_in)) && addr->sa_family == AF_INET) {
        auto& local = *reinterpret_cast<const sockaddr_in*>(addr);
        for (auto c : bridge.channels) {
            if (local.sin_port != htons(c->port)) continue;
            int type, size = sizeof(type);
            if (getsockopt(s, SOL_SOCKET, SO_TYPE, reinterpret_cast<char*>(&type), &size)
                || type != SOCK_DGRAM) break;
            // Wine may pin a specific adapter bind to a Linux device, which
            // cannot reach loopback. Online sockets only need the local bridge.
            auto actual = bridge.requested ? address(INADDR_LOOPBACK, 0) : local;
            // Another copy of the game on this PC may own the port. The
            // bridge follows the bound port, so online play still works.
            if (instances::slot() > 1) actual.sin_port = 0;
            if (bind(s, raw(actual), sizeof(actual))) {
                if (WSAGetLastError() != WSAEADDRINUSE || !actual.sin_port) return SOCKET_ERROR;
                actual.sin_port = 0;
                if (bind(s, raw(actual), sizeof(actual))) return SOCKET_ERROR;
            }
            int actual_size = sizeof(actual);
            if (getsockname(s, raw(actual), &actual_size)) return SOCKET_ERROR;
            c->bound_port = actual.sin_port;
            int buffer = 0;
            size = sizeof(buffer);
            if (!getsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<char*>(&buffer), &size)
                && buffer < min_buffer)
                setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&min_buffer), size);
            c->local = local.sin_addr.s_addr;
            c->game = s;
            ECHELON_INFO("Game UDP %u bound, proxy port %u", c->port, ntohs(c->proxy.sin_port));
            if (!bridge.requested && c->bound_port != htons(c->port))
                ECHELON_INFO("UDP %u is in use on this PC, using port %u for online play", c->port, ntohs(c->bound_port));
            return 0;
        }
    }
    return bind(s, addr, length);
}

int WSAAPI local_name(SOCKET s, sockaddr* result, int* length) {
    int rc = getsockname(s, result, length);
    if (!rc && *length >= int(sizeof(sockaddr_in)) && result->sa_family == AF_INET) {
        if (auto c = channel_for(s); c && c->bound_port != htons(c->port)) {
            auto& local = *reinterpret_cast<sockaddr_in*>(result);
            local.sin_addr.s_addr = c->local;
            local.sin_port = htons(c->port);
        }
    }
    return rc;
}

int WSAAPI options(SOCKET s, int level, int key, const char* value, int size) {
    if (level == SOL_SOCKET && key == SO_RCVBUF && value && size == sizeof(int) && channel_for(s)) {
        int desired;
        std::memcpy(&desired, value, size);
        if (desired >= 0 && desired < min_buffer) value = reinterpret_cast<const char*>(&min_buffer);
    }
    return setsockopt(s, level, key, value, size);
}

const sockaddr* route(SOCKET s, const sockaddr* target, int& size) {
    if (!bridge.requested || !target || size < int(sizeof(sockaddr_in)) || target->sa_family != AF_INET)
        return target;
    auto& dest = *reinterpret_cast<const sockaddr_in*>(target);
    auto c = channel_for(s);
    if (c && dest.sin_port == htons(c->port) &&
        (dest.sin_addr.s_addr == htonl(peer) ||
         (c == &bridge.discovery && dest.sin_addr.s_addr == INADDR_BROADCAST))) {
        size = sizeof(sockaddr_in);
        return raw(c->proxy);
    }
    return target;
}

int WSAAPI connect_game(SOCKET s, const sockaddr* dest, int n) {
    dest = route(s, dest, n);
    return connect_matchmaking(s, dest, n);
}

int WSAAPI peer_name(SOCKET s, sockaddr* addr, int* length) {
    int rc = getpeername(s, addr, length);
    if (!rc && *length >= int(sizeof(sockaddr_in)) && addr->sa_family == AF_INET) {
        auto& result = *reinterpret_cast<sockaddr_in*>(addr);
        if (auto c = channel_for(s); c && same(result, c->proxy)) result = address(peer, c->port);
    }
    return rc;
}

int WSAAPI transmit(SOCKET s, const char* buf, int length, int flags, const sockaddr* dest, int n) {
    dest = route(s, dest, n);
    return sendto(s, buf, length, flags, dest, n);
}
int WSAAPI transmit_wsa(SOCKET s, WSABUF* buffers, DWORD count, DWORD* sent, DWORD flags,
                        const sockaddr* dest, int n, WSAOVERLAPPED* op, LPWSAOVERLAPPED_COMPLETION_ROUTINE cb) {
    dest = route(s, dest, n);
    return WSASendTo(s, buffers, count, sent, flags, dest, n, op, cb);
}

struct Receive {
    SOCKET socket;
    char* data;
    ULONG capacity;
    sockaddr* from;
    int* size;
    LPWSAOVERLAPPED_COMPLETION_ROUTINE callback;

    DWORD finish(DWORD bytes) const {
        if (!from || !size || *size < int(sizeof(sockaddr_in)) || from->sa_family != AF_INET) return bytes;
        auto c = channel_for(socket);
        if (!c) return bytes;
        auto& source = *reinterpret_cast<sockaddr_in*>(from);
        if (same(source, c->proxy)) source = address(peer, c->port);
        // A discovery socket may predate matchmaking. Never mix unrelated
        // local games into the results used to join our online partner.
        else if (c == &bridge.discovery && bridge.requested) return 0;
        if (c == &bridge.discovery && bytes <= capacity)
            return fix_session(data, bytes, capacity, source.sin_addr.s_addr);
        return bytes;
    }
};

int WSAAPI receive(SOCKET s, char* buf, int capacity, int flags, sockaddr* from, int* size) {
    int result = recvfrom(s, buf, capacity, flags, from, size);
    if (result <= 0) return result;
    return Receive{s, buf, static_cast<ULONG>(capacity), from, size, nullptr}.finish(result);
}

// Winsock copies the WSABUF descriptors before returning. Save the first
// data pointer, never the caller's potentially stack-allocated descriptor.
std::mutex pending_lock;
std::unordered_map<WSAOVERLAPPED*, Receive> pending;

Receive take(WSAOVERLAPPED* op) {
    std::lock_guard guard(pending_lock);
    auto item = pending.extract(op);
    return item.empty() ? Receive{} : item.mapped();
}

void CALLBACK completed(DWORD error, DWORD bytes, WSAOVERLAPPED* op, DWORD flags) {
    auto request = take(op);
    if (!error) bytes = request.finish(bytes);
    if (request.callback) request.callback(error, bytes, op, flags);
}

int WSAAPI receive_wsa(SOCKET s, WSABUF* buffers, DWORD count, DWORD* bytes, DWORD* flags,
                       sockaddr* from, int* size, WSAOVERLAPPED* op, LPWSAOVERLAPPED_COMPLETION_ROUTINE cb) {
    if (!channel_for(s) || !count || !buffers || !from)
        return WSARecvFrom(s, buffers, count, bytes, flags, from, size, op, cb);
    Receive request{s, buffers[0].buf, buffers[0].len, from, size, cb};
    if (op) {
        std::lock_guard guard(pending_lock);
        pending.insert_or_assign(op, request);
    }
    int rc = WSARecvFrom(s, buffers, count, bytes, flags, from, size, op, op && cb ? completed : cb);
    if (rc == SOCKET_ERROR) {
        int error = WSAGetLastError();
        if (op && error != WSA_IO_PENDING) take(op);
        WSASetLastError(error);
    } else if (bytes && (!op || !cb)) {
        *bytes = (op ? take(op) : request).finish(*bytes);
        if (op) op->InternalHigh = *bytes;
    }
    return rc;
}

BOOL WSAAPI result_wsa(SOCKET s, WSAOVERLAPPED* op, DWORD* bytes, BOOL wait, DWORD* flags) {
    BOOL success = WSAGetOverlappedResult(s, op, bytes, wait, flags);
    int error = WSAGetLastError();
    if (success || error != WSA_IO_INCOMPLETE) {
        std::lock_guard guard(pending_lock);
        auto it = pending.find(op);
        if (it != pending.end() && !it->second.callback && it->second.socket == s) {
            if (success && bytes) *bytes = it->second.finish(*bytes);
            pending.erase(it);
        }
    }
    if (!success) WSASetLastError(error);
    return success;
}

int WSAAPI close_game(SOCKET s) {
    if (auto c = channel_for(s)) {
        c->game = INVALID_SOCKET;
        std::lock_guard guard(pending_lock);
        std::erase_if(pending, [s](const auto& item) {
            return item.second.socket == s && !item.second.callback;
        });
    }
    return closesocket(s);
}
}

void install_network(const Config& cfg) {
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa)) {
        ECHELON_ERROR("WSAStartup failed");
        return;
    }
    install_matchmaking();
    for (auto c : bridge.channels) {
        if (!bind_udp(c->socket, c->proxy)) {
            ECHELON_ERROR("Could not bind loopback proxy for UDP %u", c->port);
            return;
        }
    }
    constexpr auto lib = "WS2_32.dll";
    bridge.requested = cfg.direct_host || !cfg.direct_ip.empty() ||
        (cfg.enable_noray && (cfg.noray_auto_host || !cfg.noray_join_oid.empty()));
    hook(lib, "connect", connect_game);
    hook(lib, "getpeername", peer_name);
    hook(lib, "getsockname", local_name);
    hook(lib, "closesocket", close_game);
    hook(lib, "setsockopt", options);
    hook(lib, "sendto", transmit);
    hook(lib, "WSASendTo", transmit_wsa);
    hook(lib, "recvfrom", receive);
    hook(lib, "WSAGetOverlappedResult", result_wsa);
    hook(lib, "WSARecvFrom", receive_wsa);
    if (!hook(lib, "bind", bind_game)) {
        ECHELON_ERROR("Could not hook game UDP bind");
        return;
    }
    run_sessions(cfg, bridge);
}
}
