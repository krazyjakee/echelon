#include "net/raw_ws2.hpp"

namespace scconline::net::raw_ws2 {

BindFn bind = ::bind;
ConnectFn connect = ::connect;
CloseSocketFn closesocket = ::closesocket;
SetSockOptFn setsockopt = ::setsockopt;
GetSockNameFn getsockname = ::getsockname;
GetPeerNameFn getpeername = ::getpeername;
SendToFn sendto = ::sendto;
WSASendToFn WSASendTo = ::WSASendTo;
RecvFromFn recvfrom = ::recvfrom;
WSARecvFromFn WSARecvFrom = ::WSARecvFrom;
WSAGetOverlappedResultFn WSAGetOverlappedResult = ::WSAGetOverlappedResult;
GetHostByNameFn gethostbyname = ::gethostbyname;
GetAddrInfoFn getaddrinfo = ::getaddrinfo;

void init() {
    bind = ::bind;
    connect = ::connect;
    closesocket = ::closesocket;
    setsockopt = ::setsockopt;
    getsockname = ::getsockname;
    getpeername = ::getpeername;
    sendto = ::sendto;
    WSASendTo = ::WSASendTo;
    recvfrom = ::recvfrom;
    WSARecvFrom = ::WSARecvFrom;
    WSAGetOverlappedResult = ::WSAGetOverlappedResult;
    gethostbyname = ::gethostbyname;
    getaddrinfo = ::getaddrinfo;
}

} // namespace scconline::net::raw_ws2
