// Small Windows process exercising the release DLL through its public API.
#include "net/socket.hpp"
#include <d3d9.h>
#include <cstdio>
#include <array>
#include <cstring>
#include <fstream>
#include <string>
#include <iterator>

using namespace echelon::net;
extern "C" int WINAPI D3DXCpuOptimizations(BOOL);

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s (error %lu)\n", \
    __LINE__, #x, GetLastError()); ExitProcess(1); } } while (false)

const char* log_name = "echelon.log";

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
    auto window = CreateWindowW(L"STATIC", L"Echelon test", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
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
    press(VK_F8);
    wait_for("(copied)");
    CHECK(read_file(log_name).find(invite_code()) == std::string::npos);
    press(VK_F10);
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

void test_video() {
    auto hwnd = CreateWindowW(L"STATIC", L"Test", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                              10, 10, 640, 480, nullptr, nullptr, nullptr, nullptr);
    auto api = Direct3DCreate9(D3D_SDK_VERSION);
    CHECK(hwnd && api);
    D3DPRESENT_PARAMETERS p{};
    p.hDeviceWindow = hwnd;
    p.BackBufferWidth = 640;
    p.BackBufferHeight = 480;
    p.BackBufferFormat = D3DFMT_X8R8G8B8;
    p.SwapEffect = D3DSWAPEFFECT_DISCARD;
    IDirect3DDevice9* device = nullptr;
    CHECK(SUCCEEDED(api->CreateDevice(0, D3DDEVTYPE_HAL, hwnd, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &p, &device)));
    CHECK(p.Windowed && p.BackBufferWidth == 1080 && p.BackBufferHeight == 460);
    CHECK((GetWindowLongW(hwnd, GWL_STYLE) & WS_CAPTION) == 0);
    RECT rect;
    CHECK(GetWindowRect(hwnd, &rect) && rect.right - rect.left == GetSystemMetrics(SM_CXSCREEN));
    p.Windowed = FALSE;
    p.BackBufferWidth = 640;
    CHECK(SUCCEEDED(device->Reset(&p)));
    CHECK(p.Windowed && p.BackBufferWidth == 1080);
    device->Release();
    api->Release();
    DestroyWindow(hwnd);
}

void game_socket(Socket& s, bool host, uint16_t port) {
    auto local = address(host ? 0x7f000003 : INADDR_ANY, port);
    s.value = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    CHECK(!bind(s, raw(local), sizeof(local)));
    sockaddr_in reported{};
    int length = sizeof(reported);
    CHECK(!getsockname(s, raw(reported), &length) && same(reported, local));
    int buffer = 4096, size = sizeof(buffer);
    CHECK(!setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<char*>(&buffer), size));
    CHECK(!getsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<char*>(&buffer), &size));
    CHECK(buffer >= 256 * 1024);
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

void exchange(bool host) {
    Socket lan, game;
    game_socket(lan, host, 46000);
    game_socket(game, host, 9103);
    wait_for("Peer connected");
    auto broadcast = address(INADDR_BROADCAST, 46000);
    auto target = address(0xc0000201, 9103);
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
        CHECK(!connect(game, raw(target), sizeof(target)));
        CHECK(!getpeername(game, raw(sender), &size) && same(sender, target));
        CHECK(send(game, "hello", 5, 0) == 5);
        CHECK(recvfrom(game, bytes, sizeof(bytes), 0, raw(sender), &size) == 5);
        CHECK(same(sender, target) && std::string_view(bytes, 5) == "world");
    }
}

// The parent stands in for an unmodified first copy holding the game's
// semaphore and UDP port. A second copy must still start and play online.
void test_instances(bool child) {
    if (!child) {
        auto stock = reinterpret_cast<decltype(&CreateSemaphoreA)>(
            GetProcAddress(GetModuleHandleA("kernel32.dll"), "CreateSemaphoreA"));
        HANDLE held = stock(nullptr, 1, 1, "sc5_semaphore");
        CHECK(held && WaitForSingleObject(held, 0) == WAIT_OBJECT_0);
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
        CHECK(read_file("echelon.log").find("Game copy") == std::string::npos);
        CHECK(read_file("echelon.2.log").find("Game copy 2 on this PC") != std::string::npos);
        return;
    }
    SetLastError(0);
    HANDLE semaphore = CreateSemaphoreA(nullptr, 1, 1, "sc5_semaphore");
    CHECK(semaphore && GetLastError() != ERROR_ALREADY_EXISTS);
    CHECK(WaitForSingleObject(semaphore, 0) == WAIT_OBJECT_0);
    Socket game;
    game_socket(game, false, 9103);
    auto actual_name = reinterpret_cast<decltype(&getsockname)>(
        GetProcAddress(GetModuleHandleA("ws2_32.dll"), "getsockname"));
    sockaddr_in actual{};
    int length = sizeof(actual);
    CHECK(!actual_name(game, raw(actual), &length) && actual.sin_port && actual.sin_port != htons(9103));
    wait_for("UDP 9103 is in use on this PC");
}

int main(int argc, char** argv) {
    WSADATA wsa{};
    CHECK(argc == 2 && !WSAStartup(MAKEWORD(2, 2), &wsa));
    // The fixture creates launcher registry entries and simulated saves.
    CHECK(GetEnvironmentVariableA("ECHELON_TEST_PREFIX", nullptr, 0));
    const std::string mode = argv[1];
    if (mode == "noray-client") {
        // Transfer the private test invite through the clipboard, just as a player would.
        auto code = invite_code();
        CHECK(WritePrivateProfileStringA("Noray", "JoinCode", code.c_str(), ".\\echelon.ini"));
    }
    HMODULE dll = LoadLibraryA("systemdetection.dll");
    CHECK(dll);
    for (auto name : {"GetHardwareInstance", "GetScoreInstance"}) {
        auto factory = reinterpret_cast<void* (__cdecl*)()>(GetProcAddress(dll, name));
        CHECK(factory && !factory());
    }
    FreeLibrary(dll);
    if (mode == "instances-child") log_name = "echelon.2.log";
    wait_for("LAN ready");
    CHECK(GetModuleHandleA("systemdetection.dll"));
    if (mode.starts_with("instances")) {
        test_instances(mode != "instances");
        return 0;
    }
    if (mode == "defaults") {
        extern void test_defaults();
        test_defaults();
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
    if (mode == "orbit") {
        extern void test_orbit();
        test_orbit();
        return 0;
    }
    if (mode == "keys") test_hotkeys();
    else if (mode == "video") test_video();
    else if (mode == "local") {
        test_matchmaking();
        test_lan();
        D3DXCpuOptimizations(TRUE);
        DWORD_PTR mask, system;
        CHECK(GetProcessAffinityMask(GetCurrentProcess(), &mask, &system));
        CHECK(SetProcessAffinityMask(GetCurrentProcess(), mask & -mask));
        CHECK(GetProcessAffinityMask(GetCurrentProcess(), &mask, &system) && mask == system);
        CHECK(SetThreadAffinityMask(GetCurrentThread(), mask & -mask));
        CHECK(SetThreadAffinityMask(GetCurrentThread(), mask) == mask);
    } else exchange(mode == "host");
    return 0;
}
