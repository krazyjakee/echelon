#include "net/bridge.hpp"
#include "net/matchmaking.hpp"
#include "net/raw_ws2.hpp"
#include "core/log.hpp"
#include "platform/instances.hpp"

#include <MinHook.h>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace scconline::net {

// Agora session replies carry an address count (including a sentinel) and
// typed IPv4/port pairs. Collapse the list to the actual sender (port 9103 = 23 8f).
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
constexpr uint32_t peer = 0xc0000201; // RFC 5737 TEST-NET-1 virtual peer inside the game
constexpr int min_buffer = 256 * 1024;
bool g_config_server = true;
bool g_lan_mod_present = false;

Channel* channel_for(SOCKET s) {
    if (s == INVALID_SOCKET) return nullptr;
    for (auto c : bridge.channels) {
        if (c->game.load() == s) return c;
    }
    return nullptr;
}

void track_sync_socket_if_needed(SOCKET s) {
    if (s == INVALID_SOCKET) return;
    if (bridge.sync.game.load() == s && bridge.sync.bound_port.load() != 0) return;
    sockaddr_in local{};
    int len = sizeof(local);
    if (raw_ws2::getsockname(s, raw(local), &len) == 0 && local.sin_family == AF_INET && local.sin_port) {
        bridge.sync.local.store(local.sin_addr.s_addr);
        bridge.sync.bound_port.store(local.sin_port);
        bridge.sync.game.store(s);
    }
}

// Deduplicate multi-adapter discovery probes when ConvictionLAN AllAdapters=1 fans out
// one 255.255.255.255 broadcast across every local NIC.
std::mutex g_bcast_mutex;
ULONGLONG g_last_bcast_ms = 0;
int g_last_bcast_len = 0;
unsigned char g_last_bcast_head[32]{};

bool suppress_duplicate_discovery(const char* data, int length) {
    if (!g_lan_mod_present || !data || length <= 0) return false;
    const auto now = GetTickCount64();
    const int prefix = length < 32 ? length : 32;
    std::lock_guard<std::mutex> lock(g_bcast_mutex);
    if (now - g_last_bcast_ms <= 50 && g_last_bcast_len == length &&
        std::memcmp(g_last_bcast_head, data, prefix) == 0) {
        return true;
    }
    g_last_bcast_ms = now;
    g_last_bcast_len = length;
    std::memcpy(g_last_bcast_head, data, prefix);
    return false;
}

int WSAAPI bind_game(SOCKET s, const sockaddr* addr, int length) {
    if (addr && length >= static_cast<int>(sizeof(sockaddr_in)) && addr->sa_family == AF_INET) {
        const auto& local = *reinterpret_cast<const sockaddr_in*>(addr);
        for (auto c : bridge.channels) {
            if (local.sin_port != htons(c->port)) continue;
            int type = 0, size = sizeof(type);
            if (::getsockopt(s, SOL_SOCKET, SO_TYPE, reinterpret_cast<char*>(&type), &size) ||
                type != SOCK_DGRAM) {
                break;
            }
            const bool is_sync = c == &bridge.sync;
            // Online game sockets use loopback ephemeral ports so Wine/adapter pinning
            // never blocks bridge delivery. Sync keeps its bound port so LAN/ZeroTier
            // still work when idle, falling back only on port conflict.
            auto actual = (!is_sync && bridge.requested) ? address(INADDR_LOOPBACK, 0) : local;
            if (instances::slot() > 1) actual.sin_port = 0;
            if (raw_ws2::bind(s, raw(actual), sizeof(actual))) {
                if (WSAGetLastError() != WSAEADDRINUSE || !actual.sin_port) return SOCKET_ERROR;
                actual.sin_port = 0;
                if (raw_ws2::bind(s, raw(actual), sizeof(actual))) return SOCKET_ERROR;
            }
            int actual_size = sizeof(actual);
            if (raw_ws2::getsockname(s, raw(actual), &actual_size)) return SOCKET_ERROR;
            c->bound_port.store(actual.sin_port);
            if (!is_sync) {
                int buffer = 0;
                size = sizeof(buffer);
                if (!::getsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<char*>(&buffer), &size) &&
                    buffer < min_buffer) {
                    raw_ws2::setsockopt(s, SOL_SOCKET, SO_RCVBUF,
                                        reinterpret_cast<const char*>(&min_buffer), size);
                }
            }
            c->local.store(local.sin_addr.s_addr);
            c->game.store(s);
            SCC_INFO("Tracked UDP %u (channel %c, proxy port %u)", c->port, c->tag, ntohs(c->proxy.sin_port));
            if (!bridge.requested && c->bound_port != htons(c->port)) {
                SCC_INFO("UDP %u is in use on this PC, using port %u for online play",
                         c->port, ntohs(c->bound_port.load()));
            }
            return 0;
        }
    }
    return raw_ws2::bind(s, addr, length);
}

int WSAAPI local_name(SOCKET s, sockaddr* result, int* length) {
    int rc = raw_ws2::getsockname(s, result, length);
    if (!rc && result && length && *length >= static_cast<int>(sizeof(sockaddr_in)) && result->sa_family == AF_INET) {
        if (auto c = channel_for(s); c && c->bound_port != htons(c->port)) {
            auto& local = *reinterpret_cast<sockaddr_in*>(result);
            local.sin_addr.s_addr = c->local.load();
            local.sin_port = htons(c->port);
        }
    }
    return rc;
}

int WSAAPI options(SOCKET s, int level, int key, const char* value, int size) {
    if (level == SOL_SOCKET && key == SO_RCVBUF && value && size == sizeof(int)) {
        auto c = channel_for(s);
        if (c && c != &bridge.sync) {
            int desired = 0;
            std::memcpy(&desired, value, size);
            if (desired >= 0 && desired < min_buffer) value = reinterpret_cast<const char*>(&min_buffer);
        }
    }
    return raw_ws2::setsockopt(s, level, key, value, size);
}

bool is_discovery_broadcast(const sockaddr_in& dest) {
    if (dest.sin_addr.s_addr == INADDR_BROADCAST) return true;
    if (!g_lan_mod_present) return false;
    // ConvictionLAN AllAdapters=1 rewrites 255.255.255.255 into directed subnet broadcasts.
    const uint32_t host = ntohl(dest.sin_addr.s_addr);
    return (host >> 24) != 127 && host != peer;
}

const sockaddr* route(SOCKET s, const sockaddr* target, int& size, bool& routed_broadcast) {
    routed_broadcast = false;
    if (!bridge.requested || !target || size < static_cast<int>(sizeof(sockaddr_in)) || target->sa_family != AF_INET) {
        return target;
    }
    const auto& dest = *reinterpret_cast<const sockaddr_in*>(target);
    // Conviction.Sync may have bound UDP 9113 before SCCOnline loaded; detect it on send.
    if (dest.sin_addr.s_addr == htonl(peer) && dest.sin_port == htons(bridge.sync.port)) {
        track_sync_socket_if_needed(s);
        size = sizeof(sockaddr_in);
        return raw(bridge.sync.proxy);
    }
    auto c = channel_for(s);
    if (c && dest.sin_port == htons(c->port)) {
        if (dest.sin_addr.s_addr == htonl(peer)) {
            size = sizeof(sockaddr_in);
            return raw(c->proxy);
        }
        if (c == &bridge.discovery && is_discovery_broadcast(dest)) {
            routed_broadcast = (dest.sin_addr.s_addr != INADDR_BROADCAST);
            size = sizeof(sockaddr_in);
            return raw(c->proxy);
        }
    }
    return target;
}

int WSAAPI connect_game(SOCKET s, const sockaddr* dest, int n) {
    bool ignored = false;
    dest = route(s, dest, n, ignored);
    if (g_config_server) return connect_matchmaking(s, dest, n);
    return raw_ws2::connect(s, dest, n);
}

int WSAAPI peer_name(SOCKET s, sockaddr* addr, int* length) {
    int rc = raw_ws2::getpeername(s, addr, length);
    if (!rc && addr && length && *length >= static_cast<int>(sizeof(sockaddr_in)) && addr->sa_family == AF_INET) {
        auto& result = *reinterpret_cast<sockaddr_in*>(addr);
        if (auto c = channel_for(s); c && same(result, c->proxy)) result = address(peer, c->port);
    }
    return rc;
}

int WSAAPI transmit(SOCKET s, const char* buf, int length, int flags, const sockaddr* dest, int n) {
    bool routed_broadcast = false;
    dest = route(s, dest, n, routed_broadcast);
    if (routed_broadcast && suppress_duplicate_discovery(buf, length)) return length;
    return raw_ws2::sendto(s, buf, length, flags, dest, n);
}

int WSAAPI transmit_wsa(SOCKET s, WSABUF* buffers, DWORD count, DWORD* sent, DWORD flags,
                        const sockaddr* dest, int n, WSAOVERLAPPED* op, LPWSAOVERLAPPED_COMPLETION_ROUTINE cb) {
    bool routed_broadcast = false;
    dest = route(s, dest, n, routed_broadcast);
    if (routed_broadcast && count && buffers && suppress_duplicate_discovery(buffers[0].buf, static_cast<int>(buffers[0].len))) {
        if (sent) {
            DWORD total = 0;
            for (DWORD i = 0; i < count; ++i) total += buffers[i].len;
            *sent = total;
        }
        return 0;
    }
    return raw_ws2::WSASendTo(s, buffers, count, sent, flags, dest, n, op, cb);
}

struct Receive {
    SOCKET socket = INVALID_SOCKET;
    char* data = nullptr;
    ULONG capacity = 0;
    sockaddr* from = nullptr;
    int* size = nullptr;
    LPWSAOVERLAPPED_COMPLETION_ROUTINE callback = nullptr;

    DWORD finish(DWORD bytes) const {
        if (!from || !size || *size < static_cast<int>(sizeof(sockaddr_in)) || from->sa_family != AF_INET) {
            return bytes;
        }
        auto& source = *reinterpret_cast<sockaddr_in*>(from);
        if (same(source, bridge.sync.proxy)) {
            track_sync_socket_if_needed(socket);
            source = address(peer, bridge.sync.port);
            return bytes;
        }
        auto c = channel_for(socket);
        if (!c || c == &bridge.sync) return bytes;
        if (same(source, c->proxy)) {
            source = address(peer, c->port);
        } else if (c == &bridge.discovery && bridge.requested) {
            return 0;
        }
        if (c == &bridge.discovery && bytes <= capacity) {
            return static_cast<DWORD>(fix_session(data, static_cast<int>(bytes),
                                                  static_cast<int>(capacity), source.sin_addr.s_addr));
        }
        return bytes;
    }
};

int WSAAPI receive(SOCKET s, char* buf, int capacity, int flags, sockaddr* from, int* size) {
    int result = raw_ws2::recvfrom(s, buf, capacity, flags, from, size);
    if (result <= 0) return result;
    return static_cast<int>(Receive{s, buf, static_cast<ULONG>(capacity), from, size, nullptr}
                                .finish(static_cast<DWORD>(result)));
}

std::mutex pending_lock;
std::unordered_map<WSAOVERLAPPED*, Receive> pending;

Receive take(WSAOVERLAPPED* op) {
    std::lock_guard<std::mutex> guard(pending_lock);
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
    if (!count || !buffers || !from) {
        return raw_ws2::WSARecvFrom(s, buffers, count, bytes, flags, from, size, op, cb);
    }
    const bool tracked = channel_for(s) != nullptr || bridge.sync.game.load() == INVALID_SOCKET;
    if (!tracked) {
        return raw_ws2::WSARecvFrom(s, buffers, count, bytes, flags, from, size, op, cb);
    }
    Receive request{s, buffers[0].buf, buffers[0].len, from, size, cb};
    if (op) {
        std::lock_guard<std::mutex> guard(pending_lock);
        pending.insert_or_assign(op, request);
    }
    int rc = raw_ws2::WSARecvFrom(s, buffers, count, bytes, flags, from, size, op, op && cb ? completed : cb);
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
    BOOL success = raw_ws2::WSAGetOverlappedResult(s, op, bytes, wait, flags);
    int error = WSAGetLastError();
    if (success || error != WSA_IO_INCOMPLETE) {
        std::lock_guard<std::mutex> guard(pending_lock);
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
        c->game.store(INVALID_SOCKET);
        c->bound_port.store(0);
        std::lock_guard<std::mutex> guard(pending_lock);
        std::erase_if(pending, [s](const auto& item) {
            return item.second.socket == s && !item.second.callback;
        });
    }
    return raw_ws2::closesocket(s);
}

hostent* WSAAPI lookup(const char* host) {
    return raw_ws2::gethostbyname(resolve_matchmaking_host(host));
}

int WSAAPI lookup_info(PCSTR host, PCSTR port, const ADDRINFOA* hints, PADDRINFOA* result) {
    return raw_ws2::getaddrinfo(resolve_matchmaking_host(host), port, hints, result);
}

template <class Fn>
bool hook_ws2(HMODULE ws2, const char* symbol, Fn replacement, Fn& original) {
    void* target = reinterpret_cast<void*>(GetProcAddress(ws2, symbol));
    if (!target) {
        SCC_WARN("ws2_32!%s not found", symbol);
        return false;
    }
    void* trampoline = nullptr;
    if (MH_CreateHook(target, reinterpret_cast<void*>(replacement), &trampoline) != MH_OK) {
        SCC_WARN("Could not create hook for ws2_32!%s", symbol);
        return false;
    }
    original = reinterpret_cast<Fn>(trampoline);
    if (MH_EnableHook(target) != MH_OK) {
        MH_RemoveHook(target);
        SCC_WARN("Could not enable hook for ws2_32!%s", symbol);
        return false;
    }
    return true;
}

} // namespace

void install_network(const Config& cfg) {
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa)) {
        SCC_ERROR("WSAStartup failed");
        return;
    }
    raw_ws2::init();
    bridge.sync.port = cfg.sync_port;
    g_config_server = cfg.config_server;
    g_lan_mod_present = GetModuleHandleA("ConvictionLAN.asi") != nullptr;
    if (g_lan_mod_present) {
        SCC_INFO("ConvictionLAN detected; coexisting via ws2_32 transport hooks");
    }
    if (GetModuleHandleA("Conviction.Sync.asi") != nullptr) {
        SCC_INFO("Conviction.Sync module present (UDP %u configured). Check Conviction.Sync.log for initialization.",
                 bridge.sync.port);
    }

    for (auto c : bridge.channels) {
        if (!bind_udp(c->socket, c->proxy)) {
            SCC_ERROR("Could not bind loopback proxy for UDP %u (channel %c)", c->port, c->tag);
            return;
        }
    }

    HMODULE ws2 = GetModuleHandleA("ws2_32.dll");
    if (!ws2) ws2 = LoadLibraryA("ws2_32.dll");
    if (!ws2) {
        SCC_ERROR("ws2_32.dll unavailable");
        return;
    }

    bridge.requested = cfg.direct_host || !cfg.direct_ip.empty() ||
        (cfg.enable_noray && (cfg.noray_auto_host || !cfg.noray_join_oid.empty()));

    if (g_config_server) {
        hook_ws2(ws2, "gethostbyname", &lookup, raw_ws2::gethostbyname);
        hook_ws2(ws2, "getaddrinfo", &lookup_info, raw_ws2::getaddrinfo);
    }
    hook_ws2(ws2, "connect", &connect_game, raw_ws2::connect);
    hook_ws2(ws2, "getpeername", &peer_name, raw_ws2::getpeername);
    hook_ws2(ws2, "getsockname", &local_name, raw_ws2::getsockname);
    hook_ws2(ws2, "closesocket", &close_game, raw_ws2::closesocket);
    hook_ws2(ws2, "setsockopt", &options, raw_ws2::setsockopt);
    hook_ws2(ws2, "sendto", &transmit, raw_ws2::sendto);
    hook_ws2(ws2, "WSASendTo", &transmit_wsa, raw_ws2::WSASendTo);
    hook_ws2(ws2, "recvfrom", &receive, raw_ws2::recvfrom);
    hook_ws2(ws2, "WSAGetOverlappedResult", &result_wsa, raw_ws2::WSAGetOverlappedResult);
    hook_ws2(ws2, "WSARecvFrom", &receive_wsa, raw_ws2::WSARecvFrom);
    if (!hook_ws2(ws2, "bind", &bind_game, raw_ws2::bind)) {
        SCC_ERROR("Could not hook ws2_32!bind");
        return;
    }
    SCC_INFO("Winsock transport hooks installed on ws2_32.dll");
    run_sessions(bridge);
}

} // namespace scconline::net
