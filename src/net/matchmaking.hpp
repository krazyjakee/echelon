#pragma once

#include <winsock2.h>
#include <ws2tcpip.h>

namespace scconline::net {

const char* resolve_matchmaking_host(const char* host);
int connect_matchmaking(SOCKET s, const sockaddr* dest, int length);

} // namespace scconline::net
