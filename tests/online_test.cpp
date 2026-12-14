// Self-contained Windows test driver for SCCOnline.asi (MSVC and MinGW).
// Exercises exports, live ConvictionReload, offline gconnect.ubi.com config,
// and two-process Direct IP tunneling across Discovery (46000), Gameplay (9103),
// and Conviction.Sync (9113).
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

#define CHECK(x) do { \
    if (!(x)) { \
        std::fprintf(stderr, "online_test line %d failed: %s (err=%lu, wsa=%d)\n", \
                     __LINE__, #x, GetLastError(), WSAGetLastError()); \
        std::fflush(stderr); \
        ExitProcess(1); \
    } \
} while (false)

namespace {

sockaddr_in make_addr(uint32_t ip, uint16_t port) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(ip);
    return a;
}

bool wait_log(const std::string& path, const char* needle, int tries = 200) {
    for (int i = 0; i < tries; ++i) {
        std::ifstream f(path);
        std::string text((std::istreambuf_iterator<char>(f)), {});
        if (text.find(needle) != std::string::npos) return true;
        Sleep(50);
    }
    return false;
}

bool send_all_tcp(SOCKET s, std::string_view data) {
    while (!data.empty()) {
        int n = send(s, data.data(), static_cast<int>(data.size()), 0);
        if (n <= 0) return false;
        data.remove_prefix(n);
    }
    return true;
}

void write_file(const std::string& path, const std::string& contents) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    CHECK(f.good());
    f << contents;
    f.close();
}

void run_peer(bool host, const std::string& dir) {
    std::string asi = dir + "\\SCCOnline.asi";
    std::string log = dir + "\\.log\\SCCOnline.log";
    HMODULE mod = LoadLibraryA(asi.c_str());
    CHECK(mod != nullptr);

    using InitFn = void(__cdecl*)();
    using ReloadFn = int(__cdecl*)();
    auto init_asi = reinterpret_cast<InitFn>(GetProcAddress(mod, "InitializeASI"));
    auto reload = reinterpret_cast<ReloadFn>(GetProcAddress(mod, "ConvictionReload"));
    CHECK(init_asi != nullptr && reload != nullptr);
    init_asi();
    CHECK(wait_log(log, "Online co-op ready"));

    // Verify live ConvictionReload picks up INI changes.
    CHECK(WritePrivateProfileStringA("Online", "Hotkeys", "0", (dir + "\\SCCOnline.ini").c_str()));
    CHECK(reload() == 1);
    CHECK(wait_log(log, "Reloaded live settings (Hotkeys=0"));

    // Verify offline gconnect.ubi.com config server.
    if (host) {
        hostent* h = gethostbyname("gconnect.ubi.com");
        CHECK(h && h->h_addr_list[0]);
        auto local3074 = make_addr(INADDR_LOOPBACK, 3074);
        CHECK(std::memcmp(h->h_addr_list[0], &local3074.sin_addr, 4) == 0);
        SOCKET tcp = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        CHECK(tcp != INVALID_SOCKET);
        CHECK(connect(tcp, reinterpret_cast<sockaddr*>(&local3074), sizeof(local3074)) == 0);
        CHECK(send_all_tcp(tcp, "GET /MatchMakingConfig.aspx HTTP/1.1\r\nHost: gconnect.ubi.com\r\n\r\n"));
        std::string resp;
        char buf[2048];
        int n = 0;
        while ((n = recv(tcp, buf, sizeof(buf), 0)) > 0) resp.append(buf, n);
        closesocket(tcp);
        CHECK(resp.starts_with("HTTP/1.1 200") && resp.find("SPLINTERCELL5PC") != std::string::npos);
    }

    auto bind_channel = [](uint16_t port) {
        SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        CHECK(s != INVALID_SOCKET);
        auto a = make_addr(INADDR_ANY, port);
        CHECK(bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0);
        DWORD tv = 10000;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
        return s;
    };

    SOCKET lan = bind_channel(46000);
    SOCKET game = bind_channel(9103);
    SOCKET sync = bind_channel(9113);

    CHECK(wait_log(log, "Peer connected via Direct IP"));

    auto bcast = make_addr(INADDR_BROADCAST, 46000);
    auto peer_lan = make_addr(0xc0000201, 46000);
    auto peer_game = make_addr(0xc0000201, 9103);
    auto peer_sync = make_addr(0xc0000201, 9113);

    char buf[1024]{};
    sockaddr_in from{};
    int flen = sizeof(from);

    if (host) {
        // 1. Discovery
        int n = recvfrom(lan, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &flen);
        CHECK(n == 4 && std::string_view(buf, 4) == "find");
        CHECK(from.sin_addr.s_addr == peer_lan.sin_addr.s_addr && from.sin_port == peer_lan.sin_port);
        CHECK(sendto(lan, "here", 4, 0, reinterpret_cast<sockaddr*>(&bcast), sizeof(bcast)) == 4);

        // 2. Conviction.Sync UDP 9113
        n = recvfrom(sync, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &flen);
        CHECK(n == 8 && std::string_view(buf, 8) == "SYNCHELO");
        CHECK(from.sin_addr.s_addr == peer_sync.sin_addr.s_addr && from.sin_port == peer_sync.sin_port);
        CHECK(sendto(sync, "SYNCACK!", 8, 0, reinterpret_cast<sockaddr*>(&peer_sync), sizeof(peer_sync)) == 8);

        // 3. Gameplay UDP 9103
        n = recvfrom(game, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &flen);
        CHECK(n == 5 && std::string_view(buf, 5) == "hello");
        CHECK(from.sin_addr.s_addr == peer_game.sin_addr.s_addr && from.sin_port == peer_game.sin_port);
        CHECK(sendto(game, "world", 5, 0, reinterpret_cast<sockaddr*>(&peer_game), sizeof(peer_game)) == 5);
        Sleep(200);
    } else {
        // 1. Discovery
        CHECK(sendto(lan, "find", 4, 0, reinterpret_cast<sockaddr*>(&bcast), sizeof(bcast)) == 4);
        int n = recvfrom(lan, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &flen);
        CHECK(n == 4 && std::string_view(buf, 4) == "here");
        CHECK(from.sin_addr.s_addr == peer_lan.sin_addr.s_addr && from.sin_port == peer_lan.sin_port);

        // 2. Conviction.Sync UDP 9113
        CHECK(sendto(sync, "SYNCHELO", 8, 0, reinterpret_cast<sockaddr*>(&peer_sync), sizeof(peer_sync)) == 8);
        n = recvfrom(sync, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &flen);
        CHECK(n == 8 && std::string_view(buf, 8) == "SYNCACK!");
        CHECK(from.sin_addr.s_addr == peer_sync.sin_addr.s_addr && from.sin_port == peer_sync.sin_port);

        // 3. Gameplay UDP 9103
        CHECK(sendto(game, "hello", 5, 0, reinterpret_cast<sockaddr*>(&peer_game), sizeof(peer_game)) == 5);
        n = recvfrom(game, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &flen);
        CHECK(n == 5 && std::string_view(buf, 5) == "world");
        CHECK(from.sin_addr.s_addr == peer_game.sin_addr.s_addr && from.sin_port == peer_game.sin_port);
    }

    closesocket(sync);
    closesocket(game);
    closesocket(lan);
}

} // namespace

int main(int argc, char** argv) {
    WSADATA wsa{};
    CHECK(WSAStartup(MAKEWORD(2, 2), &wsa) == 0);

    if (argc == 3) {
        const std::string role = argv[1];
        const std::string dir = argv[2];
        run_peer(role == "host", dir);
        return 0;
    }

    // Parent: spin up isolated host and guest directories and test all 3 channels.
    char exe[MAX_PATH]{};
    CHECK(GetModuleFileNameA(nullptr, exe, MAX_PATH) > 0);
    std::string self_path(exe);
    std::string base = self_path.substr(0, self_path.find_last_of("\\/"));

    std::string host_dir = base + "\\peer_host";
    std::string guest_dir = base + "\\peer_guest";
    CreateDirectoryA(host_dir.c_str(), nullptr);
    CreateDirectoryA(guest_dir.c_str(), nullptr);

    CHECK(CopyFileA((base + "\\SCCOnline.asi").c_str(), (host_dir + "\\SCCOnline.asi").c_str(), FALSE));
    CHECK(CopyFileA((base + "\\SCCOnline.asi").c_str(), (guest_dir + "\\SCCOnline.asi").c_str(), FALSE));

    write_file(host_dir + "\\SCCOnline.ini",
               "[Online]\nEnabled=1\nNativeMenu=0\nHotkeys=1\nSyncPort=9113\nLog=1\n"
               "[Direct]\nHost=1\nPort=29355\n");
    write_file(guest_dir + "\\SCCOnline.ini",
               "[Online]\nEnabled=1\nNativeMenu=0\nHotkeys=1\nSyncPort=9113\nLog=1\n"
               "[Direct]\nAddress=127.0.0.1:29355\nPort=29355\n");

    auto spawn = [&](const std::string& role, const std::string& dir) {
        std::string cmd = "\"" + self_path + "\" " + role + " \"" + dir + "\"";
        STARTUPINFOA si{sizeof(si)};
        PROCESS_INFORMATION pi{};
        CHECK(CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, TRUE, 0, nullptr, dir.c_str(), &si, &pi));
        CloseHandle(pi.hThread);
        return pi.hProcess;
    };

    HANDLE h_host = spawn("host", host_dir);
    HANDLE h_guest = spawn("guest", guest_dir);
    HANDLE procs[2] = {h_host, h_guest};
    DWORD wait_rc = WaitForMultipleObjects(2, procs, TRUE, 30000);

    DWORD host_code = 1, guest_code = 1;
    GetExitCodeProcess(h_host, &host_code);
    GetExitCodeProcess(h_guest, &guest_code);
    CloseHandle(h_host);
    CloseHandle(h_guest);

    auto dump_log = [](const char* label, const std::string& path) {
        std::ifstream f(path);
        std::string text((std::istreambuf_iterator<char>(f)), {});
        std::fprintf(stderr, "=== %s log (%s) ===\n%s\n", label, path.c_str(), text.c_str());
    };
    if (wait_rc != WAIT_OBJECT_0 || host_code != 0 || guest_code != 0) {
        std::fprintf(stderr, "wait_rc=0x%08lX host_code=0x%08lX guest_code=0x%08lX\n",
                     wait_rc, host_code, guest_code);
        dump_log("host", host_dir + "\\.log\\SCCOnline.log");
        dump_log("guest", guest_dir + "\\.log\\SCCOnline.log");
        std::fflush(stderr);
    }
    CHECK(wait_rc == WAIT_OBJECT_0);
    CHECK(host_code == 0);
    CHECK(guest_code == 0);

    std::printf("PASS SCCOnline exports, live reload, config server, and 3-channel (LAN + Game + Sync) Direct IP\n");
    return 0;
}
