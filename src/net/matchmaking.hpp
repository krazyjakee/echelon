#pragma once
#include <winsock2.h>
namespace echelon::net {
void install_matchmaking();
int connect_matchmaking(SOCKET s, const sockaddr* dest, int length);
}
