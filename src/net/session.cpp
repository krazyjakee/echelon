#include "net/bridge.hpp"
#include "net/session.hpp"
#include "net/noray.hpp"
#include "net/nohub.hpp"
#include "core/log.hpp"

#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>

namespace scconline::net {
namespace {

std::mutex command_lock;
std::optional<Request> pending;
std::string pending_settings;
std::string status_text = "Choose a game or invite a friend.";
Connection partner;
std::string find_status;
bool ready = false;
bool searching = false;
std::atomic<bool> session_active{false};

void report(std::string text, std::string in_find_match = {}) {
    std::lock_guard<std::mutex> guard(command_lock);
    status_text = std::move(text);
    find_status = std::move(in_find_match);
}

std::optional<Request> take_request(std::string& settings) {
    std::lock_guard<std::mutex> guard(command_lock);
    auto next = pending;
    settings = std::move(pending_settings);
    searching = next == Request::find_game;
    pending.reset();
    return next;
}

enum class Mode { off, host, direct, advertise, publish, join };
struct Action {
    Mode mode = Mode::off;
    std::string target;
};

std::string clipboard() {
    std::string result;
    if (OpenClipboard(nullptr)) {
        auto memory = GetClipboardData(CF_TEXT);
        if (memory) {
            auto text = static_cast<const char*>(GlobalLock(memory));
            if (text) {
                auto length = strnlen(text, (std::min)(GlobalSize(memory), SIZE_T(257)));
                if (length <= 256) result.assign(text, length);
                GlobalUnlock(memory);
            }
        }
        CloseClipboard();
    }
    auto first = result.find_first_not_of(" \t\r\n");
    if (first == result.npos) return {};
    return result.substr(first, result.find_last_not_of(" \t\r\n") - first + 1);
}

bool copy_code(const std::string& text) {
    HWND owner = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    bool copied = false;
    if (owner && OpenClipboard(owner)) {
        auto memory = GlobalAlloc(GMEM_MOVEABLE, text.size() + 1);
        if (memory) {
            if (auto out = GlobalLock(memory)) {
                std::memcpy(out, text.c_str(), text.size() + 1);
                GlobalUnlock(memory);
                copied = EmptyClipboard() && SetClipboardData(CF_TEXT, memory);
            }
            if (!copied) GlobalFree(memory);
        }
        CloseClipboard();
    }
    if (owner) DestroyWindow(owner);
    return copied;
}

bool menu_action(const Config& cfg, Request input, const std::string& settings, Action& action) {
    switch (input) {
    case Request::disconnect: action = {}; return true;
    case Request::host_ip: action = {Mode::host, {}}; return true;
    case Request::host_public:
        if (!cfg.enable_noray || !cfg.enable_nohub) return false;
        action = {Mode::publish, settings};
        return true;
    case Request::find_game: {
        if (!cfg.enable_noray || !cfg.enable_nohub) return false;
        NohubClient directory;
        std::string oid;
        auto result = directory.find(cfg, oid, settings);
        if (result == Match::found) {
            SCC_INFO("Found a public game via nohub");
            action = {Mode::join, oid};
            return true;
        }
        if (result == Match::empty) {
            SCC_INFO("No open games on nohub");
            report(settings.empty() ? "No games found. Try again or choose Host Public." :
                   "No matching games. Try again or choose Public Match.");
        } else {
            SCC_WARN("Could not query nohub");
            report("Search failed. Check your connection and try again.");
        }
        return false;
    }
    case Request::host_code:
        if (!cfg.enable_noray) return false;
        action = {Mode::advertise, {}};
        return true;
    case Request::join_ip: {
        sockaddr_in parsed{};
        auto ip = clipboard();
        if (!parse_endpoint(ip, cfg.direct_port, parsed)) {
            report("Copy your friend's IP address and try again.");
            return false;
        }
        action = {Mode::direct, ip};
        return true;
    }
    case Request::join_code: {
        auto code = clipboard();
        if (!cfg.enable_noray || !valid_code(code)) {
            report("Copy your friend's invite code and try again.");
            return false;
        }
        action = {Mode::join, code};
        return true;
    }
    case Request::status: return false;
    }
    return false;
}

bool hotkey(const Config& cfg, Action& action) {
    static unsigned previous = 0;
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    unsigned keys = 0;
    for (int i = 0; i < 4; ++i) {
        if (GetAsyncKeyState(VK_F7 + i) & 0x8000) keys |= 1u << i;
    }
    unsigned pressed = keys & ~previous;
    previous = keys;
    if (!pressed || pid != GetCurrentProcessId()) return false;
    if (pressed & 8) action = {};
    else if (pressed & 1) action = {Mode::host, {}};
    else if ((pressed & 2) && cfg.enable_noray) action = {Mode::advertise, {}};
    else if (pressed & 4) {
        auto text = clipboard();
        sockaddr_in check{};
        if (parse_endpoint(text, cfg.direct_port, check)) action = {Mode::direct, text};
        else if (cfg.enable_noray && valid_code(text)) action = {Mode::join, text};
        else {
            SCC_WARN("Clipboard does not contain an IPv4 address or Noray code");
            return false;
        }
    } else return false;
    return true;
}

// One external socket carries all three local channels:
//   'D' discovery (46000), 'G' gameplay (9103), 'S' Conviction.Sync (default 9113)
// A hello contains a random challenge echoed in acknowledgements and frames.
// This verifies reachability, not peer identity.
constexpr int header = 13;
constexpr std::string_view magic = "ECH2";

class Session {
    Config cfg;
    Bridge& bridge;
    Action action;
    Socket udp;
    NorayClient noray;
    NohubClient listing;
    sockaddr_in peer{};
    uint64_t local_token = 0, remote_token = 0;
    bool relay = false, connected = false, awaiting_relay = false;
    ULONGLONG started = 0, last_heard = 0, next_probe = 0, refresh = 0;
    std::array<char, 65536> packet{};
    // Session thread only. Count successful sends to the peer and to the local game.
    struct Counts { unsigned tx = 0, rx = 0; };
    Counts discovery, gameplay, sync;
    unsigned failed = 0;
    ULONGLONG next_sample = 0, last_game = 0;

    Counts& counts(const Channel& channel) {
        if (&channel == &bridge.discovery) return discovery;
        return &channel == &bridge.sync ? sync : gameplay;
    }

    void sample(ULONGLONG now) {
        SCC_INFO("Tunnel totals tx/rx D=%u/%u G=%u/%u S=%u/%u failed=%u game_idle_ms=%lld",
                 discovery.tx, discovery.rx, gameplay.tx, gameplay.rx, sync.tx, sync.rx,
                 failed, last_game ? static_cast<long long>(now - last_game) : -1LL);
        next_sample = now + 1000;
    }

    bool orchestrated() const {
        return action.mode == Mode::advertise || action.mode == Mode::publish || action.mode == Mode::join;
    }

    Channel* channel_by_tag(char kind) {
        for (auto c : bridge.channels) {
            if (c->tag == kind) return c;
        }
        return nullptr;
    }

    bool emit(char type, uint64_t token, int size = 0) {
        std::memcpy(packet.data(), magic.data(), magic.size());
        packet[4] = type;
        std::memcpy(packet.data() + 5, &token, 8);
        if (!send_udp(udp, peer, {packet.data(), static_cast<size_t>(header + size)})) {
            SCC_WARN("UDP transport send failed (%d)", WSAGetLastError());
            ++failed;
            return false;
        }
        return true;
    }

    void receive_peer(ULONGLONG now) {
        sockaddr_in source{};
        int size = sizeof(source);
        int n = raw_ws2::recvfrom(udp, packet.data(), static_cast<int>(packet.size()), 0, raw(source), &size);
        if (n < header || std::memcmp(packet.data(), magic.data(), magic.size()) != 0) return;
        char kind = packet[4];
        uint64_t token = 0;
        std::memcpy(&token, packet.data() + 5, 8);
        if (!token) return;
        if (action.mode == Mode::host && !peer.sin_port && kind == 'H' && n == header) {
            peer = source;
            started = now;
            next_probe = 0;
        }
        if (!same(source, peer)) return;
        if (kind == 'H' && n == header) {
            if (connected && remote_token != token) return;
            remote_token = token;
            emit('A', token);
            return;
        }
        if (token != local_token) return;
        if (kind == 'A' && n == header && remote_token) {
            if (!connected) {
                SCC_INFO("Peer connected via %s", relay ? "Noray relay" :
                         orchestrated() ? "Noray punch" : "Direct IP");
                {
                    std::lock_guard<std::mutex> guard(command_lock);
                    ++partner.id;
                    partner.role = action.mode == Mode::join || action.mode == Mode::direct ?
                                   Role::guest : Role::host;
                    status_text = "Connected. Select Status to open the lobby.";
                    find_status = "Connected. Opening the lobby...";
                }
                listing.close();
                connected = true;
            }
            last_heard = now;
            return;
        }
        auto* channel = channel_by_tag(kind);
        if (!connected || n == header || !channel) return;
        last_heard = now;
        const bool is_sync = channel == &bridge.sync;
        if (!is_sync && channel->game == INVALID_SOCKET) return;
        auto game = address(INADDR_LOOPBACK, 0);
        const uint16_t bound = channel->bound_port.load();
        if (bound) {
            game.sin_port = bound;
            if (bound == htons(channel->port) && channel->local) game.sin_addr.s_addr = channel->local;
        } else if (is_sync) {
            // Conviction.Sync may have bound UDP 9113 before SCCOnline loaded.
            game.sin_port = htons(channel->port);
        } else {
            return;
        }
        if (!send_udp(channel->socket, game, {packet.data() + header, static_cast<size_t>(n - header)})) {
            ++failed;
        } else if (cfg.diagnostics) {
            ++counts(*channel).rx;
            if (channel == &bridge.gameplay) last_game = now;
        }
    }

    void receive_game(Channel& c) {
        sockaddr_in from{};
        int size = sizeof(from);
        int n = raw_ws2::recvfrom(c.socket, packet.data() + header, 65507 - header, 0, raw(from), &size);
        if (n <= 0 || !connected) return;
        const bool local_ip = from.sin_addr.s_addr == htonl(INADDR_LOOPBACK) ||
                              (c.local && from.sin_addr.s_addr == c.local);
        if (!local_ip) return;
        const uint16_t bound = c.bound_port.load();
        if (bound) {
            if (from.sin_port != bound) return;
        } else if (&c == &bridge.sync && from.sin_port == htons(c.port)) {
            c.bound_port.store(from.sin_port);
        } else {
            return;
        }
        if (emit(c.tag, remote_token, n) && cfg.diagnostics) ++counts(c).tx;
    }

    bool control(ULONGLONG now) {
        sockaddr_in endpoint{};
        bool via_relay = false;
        if (!noray.receive(endpoint, via_relay)) {
            SCC_WARN("Noray control closed or rejected the request");
            return false;
        }
        if (connected || (peer.sin_port && !via_relay)) return true;
        peer = endpoint;
        relay = via_relay;
        awaiting_relay = false;
        next_probe = remote_token = 0;
        started = now;
        report("Connecting to your partner...");
        SCC_INFO("Trying Noray %s", relay ? "relay" : "punch");
        return true;
    }

public:
    Session(Config config, Bridge& sockets, const Action& request)
        : cfg(std::move(config)), bridge(sockets), action(request) {}
    ~Session() {
        if (connected && cfg.diagnostics) sample(GetTickCount64());
        std::lock_guard<std::mutex> guard(command_lock);
        partner.role = Role::none;
        bridge.requested = false;
        session_active = false;
    }

    bool start() {
        session_active = true;
        bridge.requested = true;
        if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&local_token), sizeof(local_token),
                            BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0 || !local_token) {
            return false;
        }
        auto local = address(INADDR_ANY, action.mode == Mode::host ? cfg.direct_port : 0);
        if (!bind_udp(udp, local)) {
            SCC_ERROR("UDP bind failed (%d)", WSAGetLastError());
            return false;
        }
        if (orchestrated()) {
            if (!noray.start(cfg, udp)) return false;
            if (action.mode == Mode::publish) {
                if (!listing.publish(cfg, noray.oid, action.target)) {
                    SCC_WARN("Could not publish a game to nohub");
                    return false;
                }
                SCC_INFO("Public game listed on nohub (pool %s)", cfg.nohub_game.c_str());
                report("Your game is public. Waiting for a partner...");
            } else if (action.mode == Mode::advertise) {
                bool copied = copy_invite();
                SCC_INFO("Noray host code (%s)", copied ? "copied" : "clipboard busy");
            } else {
                awaiting_relay = cfg.relay_only;
                if (!noray.request(action.target, awaiting_relay)) return false;
            }
        } else if (action.mode == Mode::direct) {
            if (!parse_endpoint(action.target, cfg.direct_port, peer)) return false;
            report("Connecting to your friend...");
            SCC_INFO("Joining Direct IP on port %u", ntohs(peer.sin_port));
        } else {
            report("Waiting for your friend. Share your IP address.");
            SCC_INFO("Direct IP host waiting on UDP %u", cfg.direct_port);
        }
        started = GetTickCount64();
        refresh = started + 10000;
        return true;
    }

    bool copy_invite(bool repeat = false) const {
        if (action.mode != Mode::advertise || connected) return false;
        bool copied = copy_code(noray.oid);
        if (copied && !repeat) {
            report("Code copied. Paste it in a message to your friend.");
        } else if (noray.oid.size() <= 25) {
            report((copied ? "Code copied again. " : "Can't copy. Share this code. ") + noray.oid);
        } else if (copied) {
            report("Code copied again. Send it to your friend.");
        } else {
            report("Can't copy the code. Select Status to try again.",
                   "Can't copy the code. Go back and select Status to retry.");
        }
        return copied;
    }

    bool poll() {
        fd_set read{};
        FD_SET(udp.value, &read);
        for (auto c : bridge.channels) FD_SET(c->socket.value, &read);
        if (orchestrated()) FD_SET(noray.control(), &read);
        auto directory = listing.control();
        if (directory != INVALID_SOCKET) FD_SET(directory, &read);
        timeval timeout{0, 30000};
        if (select(0, &read, nullptr, nullptr, &timeout) == SOCKET_ERROR) return false;
        auto now = GetTickCount64();
        if (directory != INVALID_SOCKET && FD_ISSET(directory, &read)) {
            SCC_WARN("Lost nohub listing");
            return false;
        }
        if (orchestrated()) {
            if ((noray.buffered() || FD_ISSET(noray.control(), &read)) && !control(now)) return false;
            if (!connected && now >= refresh) {
                noray.refresh(udp);
                refresh = now + 10000;
            }
        }
        if (FD_ISSET(udp.value, &read)) receive_peer(now);
        for (auto c : bridge.channels) {
            if (FD_ISSET(c->socket.value, &read)) receive_game(*c);
        }

        if (connected && cfg.diagnostics && now >= next_sample) sample(now);
        if (connected && now - last_heard > 20000) {
            SCC_WARN("Peer timed out");
            return false;
        }
        if (!connected && action.mode == Mode::join && !relay && !awaiting_relay && now - started >= 3500) {
            SCC_INFO("UDP punch timed out, requesting relay");
            if (!noray.request(action.target, true)) return false;
            awaiting_relay = true;
            peer = {};
            started = now;
        }
        if (!connected && (peer.sin_port || action.mode == Mode::join) && now - started > 12000) {
            SCC_WARN("Peer handshake timed out");
            if (action.mode != Mode::host) return false;
            peer = {};
            remote_token = 0;
        }
        if (peer.sin_port && now >= next_probe) {
            emit('H', local_token);
            next_probe = now + (connected ? 3000 : 150);
        }
        return true;
    }
};

} // namespace

Connection connection() {
    std::lock_guard<std::mutex> guard(command_lock);
    return partner;
}

std::string session_status(bool in_find_match) {
    std::lock_guard<std::mutex> guard(command_lock);
    if (!ready) return "Multiplayer is unavailable. Try again later.";
    if (in_find_match && !find_status.empty()) return find_status;
    return status_text;
}

std::string request(Request input, std::string settings) {
    std::lock_guard<std::mutex> guard(command_lock);
    if (!ready) return "Multiplayer is unavailable. Try again later.";
    if ((pending || searching) && input != Request::disconnect) {
        return input == Request::status ? "" : "Please wait...";
    }
    if (partner.role != Role::none && input != Request::disconnect && input != Request::status) {
        return "Choose Disconnect before starting another game.";
    }
    if (session_active && (input == Request::find_game || input == Request::host_public ||
                           (input == Request::host_code && !settings.empty()))) {
        return "Choose Disconnect before starting another game.";
    }
    pending = input;
    pending_settings = std::move(settings);
    if (input == Request::status) return {};
    if (input == Request::disconnect) partner.role = Role::none;
    find_status.clear();
    switch (input) {
    case Request::disconnect: status_text = "Disconnecting..."; break;
    case Request::find_game: status_text = "Looking for a game..."; break;
    case Request::host_public: status_text = "Starting a public game..."; break;
    case Request::host_code: status_text = "Creating your invite code..."; break;
    case Request::host_ip: status_text = "Starting your game..."; break;
    default: status_text = "Joining your friend..."; break;
    }
    return {};
}

void run_sessions(Bridge& bridge) {
    const Config startup = get_config();
    Action action;
    if (!startup.direct_ip.empty()) action = {Mode::direct, startup.direct_ip};
    else if (startup.direct_host) action.mode = Mode::host;
    else if (startup.enable_noray && !startup.noray_join_oid.empty()) action = {Mode::join, startup.noray_join_oid};
    else if (startup.enable_noray && startup.noray_auto_host) action.mode = Mode::advertise;

    std::unique_ptr<Session> session;
    bool change = action.mode != Mode::off;
    {
        std::lock_guard<std::mutex> guard(command_lock);
        ready = true;
    }
    SCC_INFO("Online co-op ready (sync channel UDP %u, pool %s)",
             bridge.sync.port, startup.nohub_game.c_str());
    ULONGLONG next_input = 0;
    for (;;) {
        const Config cfg = get_config();
        if (change) {
            session.reset();
            if (action.mode != Mode::off) {
                if (action.mode == Mode::join) report("Connecting to your partner...");
                session = std::make_unique<Session>(cfg, bridge, action);
                if (!session->start()) {
                    SCC_ERROR("Could not start online session");
                    report(action.mode == Mode::publish ? "Can't start a public game. Try again later." :
                           "Can't connect. Check your connection and try again.");
                    session.reset();
                }
            } else {
                report("Disconnected. You can start a new game.");
                SCC_INFO("Returned to LAN");
            }
            change = false;
        }
        if (session) {
            if (!session->poll()) {
                report("Lost connection. Try again.");
                session.reset();
            }
        } else {
            Sleep(40);
        }
        auto now = GetTickCount64();
        if (now >= next_input) {
            std::string settings;
            if (auto input = take_request(settings)) {
                if (*input == Request::status) {
                    if (session) session->copy_invite(true);
                } else if (session && (*input == Request::find_game || *input == Request::host_public)) {
                    report("Choose Disconnect before starting another game.");
                } else {
                    change = menu_action(cfg, *input, settings, action);
                }
                if (*input == Request::find_game) {
                    std::lock_guard<std::mutex> guard(command_lock);
                    searching = false;
                    if (pending == Request::disconnect) change = false;
                }
            } else if (cfg.hotkeys) {
                change = hotkey(cfg, action);
            }
            next_input = now + 30;
        }
    }
}

} // namespace scconline::net
