#pragma once

#include <cstdint>
#include <string>

namespace scconline::net {

enum class Request {
    host_code,
    join_code,
    host_ip,
    join_ip,
    host_public,
    find_game,
    disconnect,
    status,
};

enum class Role { none, host, guest };

struct Connection {
    Role role = Role::none;
    uint64_t id = 0;
};

std::string request(Request input, std::string settings = {});
std::string session_status(bool in_find_match = false);
Connection connection();

} // namespace scconline::net
