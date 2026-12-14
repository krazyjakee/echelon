// Small Windows process exercising SCCOnline.asi through its public API and WinSock hooks.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s (error %lu, wsa %d)\n", \
    __LINE__, #x, GetLastError(), WSAGetLastError()); ExitProcess(1); } } while (false)

namespace {

struct Socket {
    SOCKET value = INVALID_SOCKET;
    Socket() = default;
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    ~Socket() { if (value != INVALID_SOCKET) closesocket(value); }
    operator SOCKET() const { return value; }
};

sockaddr_in address(uint32_t ip, uint16_t port) {
    sockaddr_in r{};
    r.sin_family = AF_INET;
    r.sin_port = htons(port);
    r.sin_addr.s_addr = htonl(ip);
    return r;
}

bool same(const sockaddr_in& a, const sockaddr_in& b) {
    return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port;
}

sockaddr* raw(sockaddr_in& a) { return reinterpret_cast<sockaddr*>(&a); }
const sockaddr* raw(const sockaddr_in& a) { return reinterpret_cast<const sockaddr*>(&a); }

bool bind_udp(Socket& s, sockaddr_in& addr) {
    s.value = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    int len = sizeof(addr);
    return s != INVALID_SOCKET && !bind(s, raw(addr), len) && !getsockname(s, raw(addr), &len);
}

bool send_udp(SOCKET s, const sockaddr_in& to, std::string_view data) {
    int n = static_cast<int>(data.size());
    return sendto(s, data.data(), n, 0, raw(to), sizeof(to)) == n;
}

bool send_all(SOCKET s, std::string_view data) {
    while (!data.empty()) {
        int sent = send(s, data.data(), static_cast<int>(data.size()), 0);
        if (sent <= 0) return false;
        data.remove_prefix(sent);
    }
    return true;
}

} // namespace

const char* log_name = ".log\\SCCOnline.log";

std::string read_file(const char* name) {
    std::ifstream f(name);
    return {std::istreambuf_iterator<char>(f), {}};
}

void wait_for(const char* message) {
    for (int i = 0; i < 400; ++i) {
        std::ifstream f(log_name);
        std::string text((std::istreambuf_iterator<char>(f)), {});
        if (text.find(message) != text.npos) return;
        Sleep(50);
    }
    std::fprintf(stderr, "timed out waiting for %s\n", message);
    ExitProcess(1);
}

void test_matchmaking() {
    auto host = gethostbyname("gconnect.ubi.com");
    CHECK(host && host->h_addr_list[0]);
    auto local = address(INADDR_LOOPBACK, 3074);
    CHECK(!std::memcmp(host->h_addr_list[0], &local.sin_addr, 4));
    addrinfo *result = nullptr, hints{};
    hints.ai_family = AF_INET;
    CHECK(!getaddrinfo("gconnect.ubi.com", "3074", &hints, &result));
    CHECK(same(*reinterpret_cast<sockaddr_in*>(result->ai_addr), local));
    freeaddrinfo(result);
    Socket s;
    s.value = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(!connect(s, raw(local), sizeof(local)));
    CHECK(send_all(s, "GET /MatchMakingConfig.aspx?action=g_mmc&gid=1 HTTP/1.1\r\nHost: gconnect.ubi.com\r\n\r\n"));
    std::string response;
    char buf[4096];
    int n;
    while ((n = recv(s, buf, sizeof(buf), 0)) > 0) response.append(buf, n);
    CHECK(response.starts_with("HTTP/1.1 200"));
    CHECK(response.find("SPLINTERCELL5PC") != response.npos);
    CHECK(response.ends_with("</RESPONSE>"));
    auto length = std::stoul(response.substr(response.find("Content-Length: ") + 16));
    CHECK(length == response.size() - response.find("\r\n\r\n") - 4);
}

std::string invite_code() {
    CHECK(OpenClipboard(nullptr));
    HANDLE memory = GetClipboardData(CF_TEXT);
    CHECK(memory);
    auto text = static_cast<const char*>(GlobalLock(memory));
    CHECK(text && std::strlen(text) == 21);
    std::string code(text);
    GlobalUnlock(memory);
    CloseClipboard();
    return code;
}

void test_hotkeys() {
    auto window = CreateWindowW(L"STATIC", L"SCCOnline test", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                10, 10, 640, 480, nullptr, nullptr, nullptr, nullptr);
    CHECK(window);
    SetForegroundWindow(window);
    Sleep(250);
    CHECK(GetForegroundWindow() == window);
    auto press = [](BYTE key) {
        keybd_event(key, 0, 0, 0);
        Sleep(150);
        keybd_event(key, 0, KEYEVENTF_KEYUP, 0);
        Sleep(100);
    };
    press(VK_F7);
    wait_for("Direct IP host waiting");
    press(VK_F10);
    wait_for("Returned to LAN");
    if (GetEnvironmentVariableA("SCCONLINE_TEST_NORAY", nullptr, 0)) {
        press(VK_F8);
        wait_for("(copied)");
        CHECK(read_file(log_name).find(invite_code()) == std::string::npos);
        press(VK_F10);
    }
    CHECK(OpenClipboard(window) && EmptyClipboard());
    const char target[] = "127.0.0.1:29302";
    HANDLE memory = GlobalAlloc(GMEM_MOVEABLE, sizeof(target));
    CHECK(memory);
    std::memcpy(GlobalLock(memory), target, sizeof(target));
    GlobalUnlock(memory);
    CHECK(SetClipboardData(CF_TEXT, memory));
    CloseClipboard();
    press(VK_F9);
    wait_for("Joining Direct IP");
    press(VK_F10);
    DestroyWindow(window);
}

void game_socket(Socket& s, bool host, uint16_t port, bool check_buf = true) {
    auto local = address(host ? 0x7f000003 : INADDR_ANY, port);
    s.value = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    CHECK(!bind(s, raw(local), sizeof(local)));
    sockaddr_in reported{};
    int length = sizeof(reported);
    CHECK(!getsockname(s, raw(reported), &length) && same(reported, local));
    if (check_buf) {
        int buffer = 4096, size = sizeof(buffer);
        CHECK(!setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<char*>(&buffer), size));
        CHECK(!getsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<char*>(&buffer), &size));
        CHECK(buffer >= 256 * 1024);
    }
    int timeout = 10000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<char*>(&timeout), sizeof(timeout));
}

void test_lan() {
    Socket listener, source;
    game_socket(listener, false, 46000);
    auto local = address(INADDR_LOOPBACK, 0);
    CHECK(bind_udp(source, local));
    auto dest = address(INADDR_LOOPBACK, 46000);
    char data[640]{};
    sockaddr_in sender{};
    int size = sizeof(sender);
    for (const auto& [entries, capacity, expected] : {
            std::array<int, 3>{1, 640, 608}, {1, 600, 600}, {10, 640, 600}, {2, 640, 600}}) {
        std::string packet(600, 'x');
        packet[0x5b] = static_cast<char>(entries);
        CHECK(send_udp(source, dest, packet));
        CHECK(recvfrom(listener, data, capacity, 0, raw(sender), &size) == expected);
        CHECK(same(sender, local));
        if (expected == 600) CHECK(!std::memcmp(data, packet.data(), 600));
        else {
            CHECK(data[0x5b] == 2 && data[0x5c] == 7 && data[0x64] == 'x');
            CHECK(!std::memcmp(data + 0x5d, &sender.sin_addr, 4));
        }
    }
}

void exchange(bool host, SOCKET prebound_sync = INVALID_SOCKET, uint16_t sync_port = 9113) {
    Socket lan, game, own_sync;
    game_socket(lan, host, 46000);
    game_socket(game, host, 9103);
    SOCKET sync_sock = prebound_sync;
    if (sync_sock == INVALID_SOCKET) {
        game_socket(own_sync, false, sync_port, false);
        sync_sock = own_sync;
    }
    wait_for("Peer connected");
    auto broadcast = address(INADDR_BROADCAST, 46000);
    auto target = address(0xc0000201, 9103);
    auto sync_target = address(0xc0000201, sync_port);
    sockaddr_in sender{};
    int size = sizeof(sender);
    char bytes[1024]{};
    WSABUF b{sizeof(bytes), bytes};
    DWORD count = 0, flags = 0;
    if (host) {
        CHECK(recvfrom(lan, bytes, sizeof(bytes), 0, raw(sender), &size) == 4);
        CHECK(same(sender, address(0xc0000201, 46000)));
        CHECK(std::string_view(bytes, 4) == "find");
        bytes[0x5b] = 3;
        bytes[0x5c] = bytes[0x64] = 7;
        bytes[0x61] = bytes[0x69] = 5;
        bytes[0x6c] = 'X';
        b.len = 600;
        CHECK(!WSASendTo(lan, &b, 1, &count, 0, raw(broadcast), sizeof(broadcast), nullptr, nullptr));
        CHECK(count == 600);
        // Conviction.Sync UDP 9113 negotiation over the same tunnel
        CHECK(recvfrom(sync_sock, bytes, sizeof(bytes), 0, raw(sender), &size) == 8);
        CHECK(same(sender, sync_target) && std::string_view(bytes, 8) == "SYNCHELO");
        CHECK(send_udp(sync_sock, sync_target, "SYNCACK!"));
        // Gameplay UDP 9103
        CHECK(!WSARecvFrom(game, &b, 1, &count, &flags, raw(sender), &size, nullptr, nullptr));
        CHECK(count == 5 && std::string_view(bytes, count) == "hello" && same(sender, target));
        CHECK(send_udp(game, sender, "world"));
        Sleep(200);
    } else {
        WSAOVERLAPPED op{};
        op.hEvent = WSACreateEvent();
        CHECK(WSARecvFrom(lan, &b, 1, nullptr, &flags, raw(sender), &size, &op, nullptr) == SOCKET_ERROR);
        CHECK(WSAGetLastError() == WSA_IO_PENDING);
        Sleep(300);
        CHECK(send_udp(lan, broadcast, "find"));
        CHECK(WaitForSingleObject(op.hEvent, 10000) == WAIT_OBJECT_0);
        CHECK(WSAGetOverlappedResult(lan, &op, &count, FALSE, &flags));
        WSACloseEvent(op.hEvent);
        CHECK(count == 592 && bytes[0x5b] == 2 && bytes[0x64] == 'X');
        CHECK(!std::memcmp(bytes + 0x5d, &target.sin_addr, 4));
        CHECK(same(sender, address(0xc0000201, 46000)));
        // Conviction.Sync UDP 9113 negotiation over the same tunnel
        CHECK(send_udp(sync_sock, sync_target, "SYNCHELO"));
        CHECK(recvfrom(sync_sock, bytes, sizeof(bytes), 0, raw(sender), &size) == 8);
        CHECK(same(sender, sync_target) && std::string_view(bytes, 8) == "SYNCACK!");
        // Gameplay UDP 9103
        CHECK(!connect(game, raw(target), sizeof(target)));
        CHECK(!getpeername(game, raw(sender), &size) && same(sender, target));
        CHECK(send(game, "hello", 5, 0) == 5);
        CHECK(recvfrom(game, bytes, sizeof(bytes), 0, raw(sender), &size) == 5);
        CHECK(same(sender, target) && std::string_view(bytes, 5) == "world");
    }
    if (GetPrivateProfileIntA("Online", "Diagnostics", 0, ".\\SCCOnline.ini")) {
        wait_for("Tunnel totals tx/rx D=1/1 G=1/1 S=1/1 failed=0");
    }
}

void test_instances(bool child) {
    if (!child) {
        // Hold sc5_semaphore directly via unhooked name on a separate handle before child runs.
        HANDLE held = CreateSemaphoreA(nullptr, 1, 1, "sc5_semaphore");
        CHECK(held);
        Socket game;
        game_socket(game, false, 9103);
        char path[MAX_PATH];
        CHECK(GetModuleFileNameA(nullptr, path, MAX_PATH));
        std::string command = "game_test.exe instances-child";
        STARTUPINFOA startup{sizeof(startup)};
        PROCESS_INFORMATION info{};
        CHECK(CreateProcessA(path, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &info));
        CHECK(WaitForSingleObject(info.hThread, 40000) == WAIT_OBJECT_0);
        DWORD code = 1;
        CHECK(WaitForSingleObject(info.hProcess, 5000) == WAIT_OBJECT_0 && GetExitCodeProcess(info.hProcess, &code));
        CHECK(code == 0);
        CloseHandle(info.hThread);
        CloseHandle(info.hProcess);
        CHECK(read_file(".log\\SCCOnline.log").find("Game copy") == std::string::npos);
        CHECK(read_file(".log\\SCCOnline.2.log").find("Game copy 2 on this PC") != std::string::npos);
        return;
    }
    SetLastError(0);
    HANDLE semaphore = CreateSemaphoreA(nullptr, 1, 1, "sc5_semaphore");
    CHECK(semaphore && GetLastError() != ERROR_ALREADY_EXISTS);
    CHECK(WaitForSingleObject(semaphore, 0) == WAIT_OBJECT_0);
    Socket game;
    game_socket(game, false, 9103);
    wait_for("UDP 9103 is in use on this PC");
}

int main(int argc, char** argv) {
    WSADATA wsa{};
    CHECK(argc == 2 && !WSAStartup(MAKEWORD(2, 2), &wsa));
    const std::string mode = argv[1];

    // Simulate Conviction.Sync binding its UDP port *before* SCCOnline.asi loads!
    Socket prebound_sync;
    const uint16_t prebound_port = mode == "sync-prebound-client" ? 9114 : 9113;
    if (mode == "sync-prebound-host" || mode == "sync-prebound-client") {
        auto a = address(INADDR_ANY, prebound_port);
        prebound_sync.value = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        CHECK(prebound_sync != INVALID_SOCKET && !bind(prebound_sync, raw(a), sizeof(a)));
        DWORD tv = 10000;
        setsockopt(prebound_sync, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
    }

    if (mode == "noray-client") {
        auto code = invite_code();
        CHECK(WritePrivateProfileStringA("Noray", "JoinCode", code.c_str(), ".\\SCCOnline.ini"));
    }

    HMODULE dll = LoadLibraryA("SCCOnline.asi");
    CHECK(dll);
    auto init_asi = reinterpret_cast<void(__cdecl*)()>(GetProcAddress(dll, "InitializeASI"));
    auto reload = reinterpret_cast<int(__cdecl*)()>(GetProcAddress(dll, "ConvictionReload"));
    CHECK(init_asi && reload);
    init_asi();
    FreeLibrary(dll);
    if (mode == "instances-child") log_name = ".log\\SCCOnline.2.log";

    if (mode == "disabled") {
        wait_for("Disabled in SCCOnline.ini");
        CHECK(reload() == 1);
        return 0;
    }

    wait_for("Online co-op ready");
    CHECK(GetModuleHandleA("SCCOnline.asi"));

    if (mode.starts_with("instances")) {
        test_instances(mode != "instances");
        return 0;
    }
#ifdef __MINGW32__
    if (mode.starts_with("menu-")) {
        extern void test_menu(std::string);
        test_menu(mode);
        if (mode.ends_with("-host") || mode.ends_with("-client")) exchange(mode.ends_with("-host"));
        return 0;
    }
#endif
    if (mode == "keys") test_hotkeys();
    else if (mode == "local") {
        test_matchmaking();
        test_lan();
        // Verify live ConvictionReload
        CHECK(WritePrivateProfileStringA("Noray", "RelayOnly", "1", ".\\SCCOnline.ini"));
        CHECK(reload() == 1);
        wait_for("Reloaded live settings");
        CHECK(read_file(log_name).find("RelayOnly=1") != std::string::npos);
    } else if (mode == "sync-prebound-host" || mode == "sync-prebound-client") {
        exchange(mode == "sync-prebound-host", prebound_sync, prebound_port);
    } else {
        exchange(mode == "host");
    }
    return 0;
}
