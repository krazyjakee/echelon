#pragma once
#include "net/socket.hpp"
#include "core/config.hpp"
#include <array>
#include <atomic>

namespace echelon::net {
// Only these two game channels are exposed to the peer. The peer never
// supplies a local destination IP or port.
struct Channel {
    uint16_t port;
    Socket socket;
    sockaddr_in proxy = address(INADDR_LOOPBACK, 0);
    std::atomic<SOCKET> game{INVALID_SOCKET};
    std::atomic<uint32_t> local{0};
    std::atomic<uint16_t> bound_port{0};
    explicit Channel(uint16_t number) : port(number) {}
};

struct Bridge {
    Channel discovery{46000}, gameplay{9103};
    std::array<Channel*, 2> channels{&discovery, &gameplay};
    std::atomic<bool> requested{false};
};

void install_network(const Config& cfg);
void run_sessions(const Config& cfg, Bridge& bridge);
int fix_session(char* data, int length, int capacity, uint32_t sender);
}
