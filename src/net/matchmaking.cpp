#include "net/matchmaking.hpp"
#include "net/socket.hpp"
#include "core/imports.hpp"
#include "core/log.hpp"
#include <mutex>
#include <string>

namespace echelon::net {
namespace {
// GameConnect's LAN menu expects a service directory, even for local games.
// Only the discovery request is answered. No accounts or login traffic.
std::string response() {
    std::string xml = "<RESPONSE xmlns=\"\">";
    auto field = [&](std::string key, std::string value) {
        xml += "<" + key + "><VALUE>" + value + "</VALUE></" + key + ">";
    };
    field("AuthenticationServer", "lb-agora.ubisoft.com:3081");
    field("CreateAccount", "https://secure.ubi.com/login/CreateUser.aspx?lang=%s");
    field("LobbyServer", "lb-lsg-prod.ubisoft.com:3105");
    field("MmpTitleId", "0xA004");
    field("SandboxUrl", "prudp:/address=lb-rdv-as-prod01.ubisoft.com;port=23931");
    field("SandboxUrlWS", "ne1-z3-as-rdv03.ubisoft.com:23930");
    field("SerialName", "SPLINTERCELL5PC");
    field("uplay_DownloadServiceUrl", "https://secure.ubi.com/UplayServices/UplayFacade/DownloadServicesRESTXML.svc/REST/XML/?url=");
    field("uplay_DynContentBaseUrl", "http://static8.cdn.ubi.com/u/Uplay/");
    field("uplay_DynContentSecureBaseUrl", "http://static8.cdn.ubi.com/");
    field("uplay_PackageBaseUrl", "http://static8.cdn.ubi.com/u/Uplay/Packages/1.0.1/");
    field("uplay_WebServiceBaseUrl", "https://secure.ubi.com/UplayServices/UplayFacade/ProfileServicesFacadeRESTXML.svc/REST/");
    xml += "</RESPONSE>";
    return "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\nContent-Length: "
        + std::to_string(xml.size()) + "\r\n\r\n" + xml;
}

sockaddr_in listener = address(INADDR_LOOPBACK, 0);
DWORD WINAPI serve(void* param) {
    Socket server;
    server.value = reinterpret_cast<SOCKET>(param);
    const auto message = response();
    for (;;) {
        Socket client;
        client.value = accept(server, nullptr, nullptr);
        if (client == INVALID_SOCKET) return 0;
        const DWORD timeout = 2000;
        for (auto option : {SO_RCVTIMEO, SO_SNDTIMEO})
            setsockopt(client, SOL_SOCKET, option, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
        char data[1024];
        std::string request;
        while (request.size() < 8192 && request.find("\r\n\r\n") == std::string::npos) {
            int bytes = recv(client, data, sizeof(data), 0);
            if (bytes <= 0) break;
            request.append(data, bytes);
        }
        if (request.starts_with("GET ") && request.find("MatchMakingConfig.aspx") != std::string::npos)
            send_all(client, message);
        else
            send_all(client, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n");
        shutdown(client, SD_SEND);
    }
}

bool start_server() {
    static std::mutex lock;
    std::lock_guard guard(lock);
    if (listener.sin_port) return true;
    Socket server;
    server.value = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    auto local = listener;
    int size = sizeof(local);
    if (server == INVALID_SOCKET || bind(server, raw(local), size) ||
        listen(server, 4) || getsockname(server, raw(local), &size)) return false;
    HANDLE worker = CreateThread(nullptr, 0, serve, reinterpret_cast<void*>(server.value), 0, nullptr);
    if (!worker) return false;
    CloseHandle(worker);
    server.value = INVALID_SOCKET;
    listener = local;
    ECHELON_INFO("LAN configuration server listening on loopback port %u", ntohs(local.sin_port));
    return true;
}

const char* resolve(const char* host) {
    return host && !_stricmp(host, "gconnect.ubi.com") ? "127.0.0.1" : host;
}
hostent* WSAAPI lookup(const char* host) { return gethostbyname(resolve(host)); }
int WSAAPI lookup_info(const char* host, const char* port, const addrinfo* hints, addrinfo** result) {
    return getaddrinfo(resolve(host), port, hints, result);
}

}

int connect_matchmaking(SOCKET s, const sockaddr* dest, int length) {
    if (dest && length >= int(sizeof(sockaddr_in)) && dest->sa_family == AF_INET) {
        auto& target = *reinterpret_cast<const sockaddr_in*>(dest);
        int type, size = sizeof(type);
        if (target.sin_port == htons(3074) && target.sin_addr.s_addr == htonl(INADDR_LOOPBACK)
            && !getsockopt(s, SOL_SOCKET, SO_TYPE, reinterpret_cast<char*>(&type), &size) && type == SOCK_STREAM) {
            if (start_server()) return connect(s, raw(listener), sizeof(listener));
            ECHELON_ERROR("Could not start the LAN configuration server");
            WSASetLastError(WSAECONNREFUSED);
            return SOCKET_ERROR;
        }
    }
    return connect(s, dest, length);
}
void install_matchmaking() {
    hook("WS2_32.dll", "gethostbyname", lookup);
    hook("WS2_32.dll", "getaddrinfo", lookup_info);
}
}
