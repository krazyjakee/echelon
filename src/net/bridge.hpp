#pragma once

#include "net/socket.hpp"
#include "core/config.hpp"
#include <array>
#include <atomic>

namespace scconline::net {

// Three fixed local channels exposed through the peer tunnel:
//   'D' discovery (UDP 46000)
//   'G' gameplay  (UDP 9103)
//   'S' Conviction.Sync (default UDP 9113, auto-detected from Conviction.Sync.ini)
// The peer never chooses an arbitrary local IP or port.
struct Channel {
    char tag;
    uint16_t port;
    Socket socket;
    sockaddr_in proxy = address(INADDR_LOOPBACK, 0);
    std::atomic<SOCKET> game{INVALID_SOCKET};
    std::atomic<uint32_t> local{0};
    std::atomic<uint16_t> bound_port{0};
    Channel(char id, uint16_t number) : tag(id), port(number) {}
};

struct Bridge {
    Channel discovery{'D', 46000};
    Channel gameplay{'G', 9103};
    Channel sync{'S', 9113};
    std::array<Channel*, 3> channels{&discovery, &gameplay, &sync};
    std::atomic<bool> requested{false};
};

void install_network(const Config& cfg);
void run_sessions(Bridge& bridge);
int fix_session(char* data, int length, int capacity, uint32_t sender);

} // namespace scconline::net
