#pragma once

#include <winsock2.h>
#include <ws2tcpip.h>

namespace scconline::net::raw_ws2 {

using BindFn = int(WSAAPI*)(SOCKET, const sockaddr*, int);
using ConnectFn = int(WSAAPI*)(SOCKET, const sockaddr*, int);
using CloseSocketFn = int(WSAAPI*)(SOCKET);
using SetSockOptFn = int(WSAAPI*)(SOCKET, int, int, const char*, int);
using GetSockNameFn = int(WSAAPI*)(SOCKET, sockaddr*, int*);
using GetPeerNameFn = int(WSAAPI*)(SOCKET, sockaddr*, int*);
using SendToFn = int(WSAAPI*)(SOCKET, const char*, int, int, const sockaddr*, int);
using WSASendToFn = int(WSAAPI*)(SOCKET, LPWSABUF, DWORD, LPDWORD, DWORD, const sockaddr*, int,
                                 LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE);
using RecvFromFn = int(WSAAPI*)(SOCKET, char*, int, int, sockaddr*, int*);
using WSARecvFromFn = int(WSAAPI*)(SOCKET, LPWSABUF, DWORD, LPDWORD, LPDWORD, sockaddr*, LPINT,
                                   LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE);
using WSAGetOverlappedResultFn = BOOL(WSAAPI*)(SOCKET, LPWSAOVERLAPPED, LPDWORD, BOOL, LPDWORD);
using GetHostByNameFn = hostent*(WSAAPI*)(const char*);
using GetAddrInfoFn = int(WSAAPI*)(PCSTR, PCSTR, const ADDRINFOA*, PADDRINFOA*);

extern BindFn bind;
extern ConnectFn connect;
extern CloseSocketFn closesocket;
extern SetSockOptFn setsockopt;
extern GetSockNameFn getsockname;
extern GetPeerNameFn getpeername;
extern SendToFn sendto;
extern WSASendToFn WSASendTo;
extern RecvFromFn recvfrom;
extern WSARecvFromFn WSARecvFrom;
extern WSAGetOverlappedResultFn WSAGetOverlappedResult;
extern GetHostByNameFn gethostbyname;
extern GetAddrInfoFn getaddrinfo;

void init();

} // namespace scconline::net::raw_ws2
