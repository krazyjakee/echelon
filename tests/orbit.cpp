// Drives the in-process launcher API the way conviction_game.exe does: registry
// lookup, LoadLibraryA, GetProcAddress, then cdecl calls with thiscall listeners.
#include <windows.h>
#include <shlobj.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "orbit line %d: %s (error %lu)\n", \
    __LINE__, #x, GetLastError()); ExitProcess(1); } } while (false)

namespace {
constexpr unsigned kProduct = 2;

// One virtual method each, so the callback sits in vtable slot 0 with the
// MSVC thiscall convention used by the game.
struct Login {
    unsigned id = 0;
    std::string user;
    virtual void done(unsigned request, const char* name, const char*, const char*) { id = request; user = name; }
};
struct List {
    unsigned id = 0, count = ~0u;
    std::vector<void*> entries;
    // The list holds 4-byte objects. The game passes each element's address.
    virtual void done(unsigned request, void** list, unsigned n) {
        id = request;
        count = n;
        entries.clear();
        for (unsigned i = 0; i < n; ++i) entries.push_back(list + i);
    }
};
struct Open {
    unsigned id = 0;
    int result = -1;
    void* object = nullptr;
    virtual void done(unsigned request, int code, void* handle) { id = request; result = code; object = handle; }
};
struct Bytes {
    unsigned id = 0, count = ~0u;
    virtual void done(unsigned request, unsigned n) { id = request; count = n; }
};
struct Removed {
    unsigned id = 0;
    int result = -1;
    virtual void done(unsigned request, int code) { id = request; result = code; }
};

struct Server {
    unsigned id = 0;
    HANDLE pipe = INVALID_HANDLE_VALUE;
    virtual void done(unsigned request, HANDLE handle) { id = request; pipe = handle; }
};

// The game opens the server pipe for overlapped I/O.
DWORD transfer(HANDLE pipe, bool write, void* data, DWORD size) {
    OVERLAPPED overlapped{};
    overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    DWORD done = 0;
    BOOL ok = write ? WriteFile(pipe, data, size, &done, &overlapped) : ReadFile(pipe, data, size, &done, &overlapped);
    if (!ok && GetLastError() == ERROR_IO_PENDING) {
        if (WaitForSingleObject(overlapped.hEvent, 5000) == WAIT_OBJECT_0) GetOverlappedResult(pipe, &overlapped, &done, FALSE);
        else CancelIo(pipe);
    }
    CloseHandle(overlapped.hEvent);
    return done;
}

template<class Fn>
Fn api(HMODULE orbit, const char* name) {
    auto fn = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(orbit, name)));
    CHECK(fn);
    return fn;
}

void write_save(const std::wstring& path, const wchar_t* name, const std::string& payload) {
    std::vector<char> data(0x228);
    const DWORD declared = 0x224;
    std::memcpy(data.data(), &declared, 4);
    std::memcpy(data.data() + 0x28, name, std::wcslen(name) * 2);
    data.insert(data.end(), payload.begin(), payload.end());
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD put;
    CHECK(file != INVALID_HANDLE_VALUE && WriteFile(file, data.data(), DWORD(data.size()), &put, nullptr));
    CloseHandle(file);
}

}

void test_orbit() {
    // Without Ubisoft Connect, InstallDir points at Echelon's own folder.
    HKEY key;
    CHECK(!RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Ubisoft\\Launcher", 0, KEY_READ, &key));
    char install[MAX_PATH]{};
    DWORD size = sizeof(install);
    CHECK(!RegQueryValueExA(key, "InstallDir", nullptr, nullptr, reinterpret_cast<BYTE*>(install), &size));
    CHECK(!RegCloseKey(key) && size == std::strlen(install) + 1);
    char module[MAX_PATH];
    GetModuleFileNameA(GetModuleHandleA("systemdetection.dll"), module, MAX_PATH);
    *std::strrchr(module, '\\') = 0;
    CHECK(!_stricmp(install, module));

    // A launcher install with an existing save, imported on first use.
    wchar_t cwd[MAX_PATH], appdata[MAX_PATH];
    CHECK(SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appdata)));
    const std::wstring saves = std::wstring(appdata) + L"\\Echelon\\savegames\\2";
    CHECK(GetFileAttributesW(saves.c_str()) == INVALID_FILE_ATTRIBUTES);
    CHECK(GetLastError() == ERROR_PATH_NOT_FOUND || GetLastError() == ERROR_FILE_NOT_FOUND);
    GetCurrentDirectoryW(MAX_PATH, cwd);
    const std::wstring launcher = std::wstring(cwd) + L"\\launcher";
    for (auto dir : {launcher, launcher + L"\\savegames", launcher + L"\\savegames\\account",
                     launcher + L"\\savegames\\account\\2"})
        CreateDirectoryW(dir.c_str(), nullptr);
    const std::string profile = "\xAD\xBE\xAD\x0B profile payload";
    write_save(launcher + L"\\savegames\\account\\2\\1.save", L"tester@profile.sav", profile);
    DWORD disposition;
    CHECK(!RegCreateKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Ubisoft\\Launcher", 0, nullptr, 0, KEY_WRITE,
                           nullptr, &key, &disposition));
    CHECK(disposition == REG_CREATED_NEW_KEY);
    CHECK(!RegSetValueExW(key, L"InstallDir", 0, REG_SZ, reinterpret_cast<const BYTE*>(launcher.c_str()),
                          DWORD((launcher.size() + 1) * 2)));
    RegCloseKey(key);
    HMODULE orbit = LoadLibraryA((std::string(install) + "\\ubiorbitapi_r2.dll").c_str());
    CHECK(orbit == GetModuleHandleA("systemdetection.dll"));
    CHECK(GetProcAddress(orbit, "GetHardwareInstance"));
    CHECK(GetProcAddress(orbit, "MgOrbitdllNotARealExport"));
    CHECK(LoadLibraryA("version.dll"));

    using Session = void*;
    auto get_session = api<Session (__cdecl*)()>(orbit, "MgOrbitdllGetSession");
    auto start = api<bool (__cdecl*)(Session, unsigned, unsigned, const char*, const char*)>(orbit, "MgOrbitdllStartLauncher");
    auto update = api<void (__cdecl*)(Session)>(orbit, "MgOrbitdllUpdate");
    auto request = api<unsigned (__cdecl*)(Session)>(orbit, "MgOrbitdllGetRequestUniqueId");
    auto login = api<void (__cdecl*)(Session, unsigned, Login*)>(orbit, "MgOrbitdllGetLoginDetails");
    auto list = api<void (__cdecl*)(Session, unsigned, List*, unsigned)>(orbit, "MgOrbitdllGetSavegameList");
    auto reader = api<void (__cdecl*)(Session, unsigned, Open*, unsigned, unsigned)>(orbit, "MgOrbitdllGetSavegameReader");
    auto writer = api<void (__cdecl*)(Session, unsigned, Open*, unsigned, unsigned, bool)>(orbit, "MgOrbitdllGetSavegameWriter");
    auto remove = api<void (__cdecl*)(Session, unsigned, Removed*, unsigned, unsigned)>(orbit, "MgOrbitdllRemoveSavegame");
    auto read = api<void (__cdecl*)(void*, unsigned, Bytes*, unsigned, void*, unsigned)>(orbit, "MgOrbitdllSaveGameReaderRead");
    auto close_reader = api<void (__cdecl*)(void*)>(orbit, "MgOrbitdllSaveGameReaderClose");
    auto set_name = api<bool (__cdecl*)(void*, const wchar_t*)>(orbit, "MgOrbitdllSaveGameWriterSetName");
    auto write = api<void (__cdecl*)(void*, unsigned, Bytes*, const void*, unsigned)>(orbit, "MgOrbitdllSaveGameWriterWrite");
    auto close_writer = api<void (__cdecl*)(void*, bool)>(orbit, "MgOrbitdllSaveGameWriterClose");
    auto info_name = api<const wchar_t* (__cdecl*)(void*)>(orbit, "MgOrbitdllSaveGameInfoGetName");
    auto info_id = api<unsigned (__cdecl*)(void*)>(orbit, "MgOrbitdllSaveGameInfoGetSavegameId");
    auto info_product = api<unsigned (__cdecl*)(void*)>(orbit, "MgOrbitdllSaveGameInfoGetProductId");
    auto info_size = api<unsigned (__cdecl*)(void*)>(orbit, "MgOrbitdllSaveGameInfoGetSize");

    Session session = get_session();
    CHECK(session && !start(session, kProduct, 1, "", ""));
    const unsigned first = request(session);
    CHECK(request(session) == first + 1);

    // Responses arrive from Update, like the launcher's pipe.
    Login account;
    login(session, 10, &account);
    CHECK(account.id == 0);
    update(session);
    CHECK(account.id == 10 && account.user == "tester");

    List saves_list;
    list(session, 11, &saves_list, kProduct);
    update(session);
    CHECK(saves_list.id == 11 && saves_list.count == 1);
    void* info = saves_list.entries[0];
    CHECK(!std::wcscmp(info_name(info), L"tester@profile.sav") && info_id(info) == 1);
    CHECK(info_product(info) == kProduct && info_size(info) == profile.size());

    Open opened;
    reader(session, 12, &opened, kProduct, 1);
    update(session);
    CHECK(opened.id == 12 && opened.result == 0 && opened.object);
    char buffer[64]{};
    Bytes got;
    read(opened.object, 13, &got, 4, buffer, sizeof(buffer));
    update(session);
    CHECK(got.id == 13 && got.count == profile.size() - 4 && !std::memcmp(buffer, profile.data() + 4, got.count));
    close_reader(opened.object);

    Open created;
    writer(session, 14, &created, kProduct, 3, true);
    update(session);
    CHECK(created.result == 0 && created.object && set_name(created.object, L"tester@slot3.sav"));
    Bytes put;
    write(created.object, 15, &put, "hello ", 6);
    update(session);
    CHECK(put.id == 15 && put.count == 6);
    write(created.object, 16, &put, "world", 5);
    update(session);
    CHECK(put.count == 5);
    close_writer(created.object, false);

    list(session, 17, &saves_list, kProduct);
    update(session);
    CHECK(saves_list.count == 2);
    Open again;
    reader(session, 18, &again, kProduct, 3);
    update(session);
    CHECK(again.result == 0);
    std::memset(buffer, 0, sizeof(buffer));
    read(again.object, 19, &got, 0, buffer, sizeof(buffer));
    update(session);
    CHECK(got.count == 11 && !std::strcmp(buffer, "hello world"));
    close_reader(again.object);

    Removed removed;
    remove(session, 20, &removed, kProduct, 3);
    update(session);
    CHECK(removed.id == 20 && removed.result == 0);
    reader(session, 21, &again, kProduct, 3);
    update(session);
    CHECK(again.result != 0 && !again.object);
    list(session, 22, &saves_list, kProduct);
    update(session);
    CHECK(saves_list.count == 1);

    // PlayerPosition frames are acknowledged with their sequence number, even
    // when a frame arrives in pieces.
    auto server = api<void (__cdecl*)(Session, unsigned, Server*, unsigned, unsigned)>(orbit, "MgOrbitdllGetOrbitServer");
    Server channel;
    server(session, 30, &channel, kProduct, 416);
    update(session);
    CHECK(channel.id == 30 && channel.pipe && channel.pipe != INVALID_HANDLE_VALUE);
    BYTE hello[] = {0, 4, 0, 0, 3, 1, 2, 3, 4};
    BYTE position[] = {0, 20, 0, 0, 1, 0x45, 0x15, 0x0a, 0x63, 0x45, 0x29, 0xc0, 0, 0x0a, 0x0b, 0x0c, 0x0d,
                       0xe0, 0x4e, 0xee, 0xda, 0x46, 0x1d, 0x7e, 0};
    CHECK(transfer(channel.pipe, true, hello, sizeof(hello)) == sizeof(hello));
    CHECK(transfer(channel.pipe, true, position, 7) == 7);
    Sleep(50);
    CHECK(transfer(channel.pipe, true, position + 7, sizeof(position) - 7) == sizeof(position) - 7);
    BYTE ack[9]{};
    CHECK(transfer(channel.pipe, false, ack, sizeof(ack)) == sizeof(ack));
    const BYTE expected[] = {0, 4, 0, 0, 5, 0x0a, 0x0b, 0x0c, 0x0d};
    CHECK(!std::memcmp(ack, expected, sizeof(ack)));
    CloseHandle(channel.pipe);

    // The launcher copy is left untouched.
    CHECK(GetFileAttributesW((launcher + L"\\savegames\\account\\2\\1.save").c_str()) != INVALID_FILE_ATTRIBUTES);
    RegDeleteKeyA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Ubisoft\\Launcher");
    CHECK(DeleteFileW((saves + L"\\1.save").c_str()));
}
