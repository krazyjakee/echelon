#pragma once

#include <cstdint>
#include <string>

namespace echelon::net {
// Menu commands are consumed by the networking thread. No sockets, DNS or
// clipboard access on the game's Flash callback thread.
enum class Request { host_code, join_code, host_ip, join_ip, host_public, find_game, status, disconnect };
enum class Role { none, host, guest };
struct Connection {
    uint64_t id = 0;
    Role role = Role::none;
};
Connection connection();
// A nonempty reply is a temporary notice for this action only.
std::string request(Request action, std::string settings = {});
std::string session_status(bool in_find_match = false);
}
