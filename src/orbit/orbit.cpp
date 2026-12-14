#include "orbit/orbit.hpp"
#include "core/imports.hpp"
#include "core/log.hpp"

#include <windows.h>
#include <shlobj.h>

#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

// The game loads ubiorbitapi_r2.dll from the launcher's InstallDir and resolves
// its C exports by name. Every export is cdecl with the session first. Listener
// interfaces have one MSVC thiscall callback in vtable slot 0, and the launcher
// delivers responses from Update. Result codes use 0 for success.
namespace echelon::orbit {
namespace {

constexpr unsigned kConvictionId = 2;  // -upc_uplay_id passed by the launcher
constexpr DWORD kHeaderSize = 0x228;   // size field, reserved, hash, UTF-16 name
constexpr DWORD kNameOffset = 0x28;
constexpr size_t kNameChars = (kHeaderSize - kNameOffset) / sizeof(wchar_t);
constexpr int kOk = 0;
constexpr int kFailed = 3;
const auto kFakeKey = reinterpret_cast<HKEY>(static_cast<uintptr_t>(0x4543484C));

HMODULE self = nullptr;
std::mutex mutex;
std::deque<std::function<void()>> pending;
std::set<unsigned> imported;
unsigned next_request = 1;
std::string account;
int session_tag;

struct SavegameInfo {
    unsigned product, id;
    DWORD size;
    std::wstring name;
};
std::shared_ptr<std::vector<SavegameInfo>> last_list;

struct Reader {
    HANDLE file;
};

struct Writer {
    HANDLE file;
    std::wstring path, temp, name;
    DWORD written = 0;
};

template<class... A>
void notify(void* listener, A... args) {
    if (!listener) return;
    using Callback = void(__thiscall*)(void*, A...);
    reinterpret_cast<Callback>((*static_cast<void***>(listener))[0])(listener, args...);
}

void queue(std::function<void()> fn) {
    std::lock_guard lock(mutex);
    pending.push_back(std::move(fn));
}

std::wstring echelon_dir() {
    wchar_t base[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_APPDATA | CSIDL_FLAG_CREATE, nullptr, 0, base)))
        return {};
    std::wstring dir = std::wstring(base) + L"\\Echelon";
    CreateDirectoryW(dir.c_str(), nullptr);
    dir += L"\\savegames";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

std::wstring product_dir(unsigned product) {
    auto dir = echelon_dir();
    if (dir.empty()) return {};
    dir += L"\\" + std::to_wstring(product);
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

std::wstring save_path(unsigned product, unsigned id) {
    auto dir = product_dir(product);
    return dir.empty() ? dir : dir + L"\\" + std::to_wstring(id) + L".save";
}

bool read_header(HANDLE file, std::wstring* name, DWORD* payload) {
    LARGE_INTEGER size{};
    BYTE header[kHeaderSize];
    DWORD got = 0;
    if (!GetFileSizeEx(file, &size) || size.QuadPart < kHeaderSize || size.QuadPart > MAXDWORD) return false;
    if (!ReadFile(file, header, kHeaderSize, &got, nullptr) || got != kHeaderSize) return false;
    DWORD declared;
    std::memcpy(&declared, header, sizeof(declared));
    if (declared != kHeaderSize - 4) return false;
    if (name) {
        wchar_t text[kNameChars + 1]{};
        std::memcpy(text, header + kNameOffset, kNameChars * sizeof(wchar_t));
        *name = text;
    }
    if (payload) *payload = static_cast<DWORD>(size.QuadPart - kHeaderSize);
    return true;
}

bool read_header(const std::wstring& path, std::wstring* name, DWORD* payload) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    const bool ok = read_header(file, name, payload);
    CloseHandle(file);
    return ok;
}

template<class Fn>
void each_file(const std::wstring& pattern, Fn fn) {
    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileW(pattern.c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) fn(data);
    } while (FindNextFileW(find, &data));
    FindClose(find);
}

// Copy the newest Ubisoft Connect account's saves once, leaving the originals.
void import_saves(unsigned product) {
    {
        std::lock_guard lock(mutex);
        if (!imported.insert(product).second) return;
    }
    const auto dir = product_dir(product);
    if (dir.empty()) return;
    bool existing = false;
    each_file(dir + L"\\*.save", [&](const WIN32_FIND_DATAW&) { existing = true; });
    if (existing) return;

    HKEY key;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Ubisoft\\Launcher", 0, KEY_READ, &key)) return;
    wchar_t install[MAX_PATH]{};
    DWORD bytes = sizeof(install) - sizeof(wchar_t);
    const auto status = RegQueryValueExW(key, L"InstallDir", nullptr, nullptr,
                                         reinterpret_cast<BYTE*>(install), &bytes);
    RegCloseKey(key);
    if (status) return;
    std::wstring root = install;
    if (!root.empty() && root.back() != L'\\') root += L'\\';
    root += L"savegames\\";

    std::wstring best;
    ULONGLONG newest = 0;
    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileW((root + L"*").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || data.cFileName[0] == L'.') continue;
        const auto source = root + data.cFileName + L"\\" + std::to_wstring(product);
        each_file(source + L"\\*.save", [&](const WIN32_FIND_DATAW& save) {
            const auto time = (ULONGLONG(save.ftLastWriteTime.dwHighDateTime) << 32) | save.ftLastWriteTime.dwLowDateTime;
            if (time >= newest) { newest = time; best = source; }
        });
    } while (FindNextFileW(find, &data));
    FindClose(find);
    if (best.empty()) return;

    int copied = 0;
    each_file(best + L"\\*.save", [&](const WIN32_FIND_DATAW& save) {
        if (CopyFileW((best + L"\\" + save.cFileName).c_str(), (dir + L"\\" + save.cFileName).c_str(), TRUE))
            ++copied;
    });
    ECHELON_INFO("Imported %d Ubisoft Connect save(s) for product %u", copied, product);
}

std::vector<SavegameInfo> scan(unsigned product) {
    std::vector<SavegameInfo> saves;
    const auto dir = product_dir(product);
    if (dir.empty()) return saves;
    each_file(dir + L"\\*.save", [&](const WIN32_FIND_DATAW& data) {
        wchar_t* end = nullptr;
        const auto id = std::wcstoul(data.cFileName, &end, 10);
        if (end == data.cFileName || _wcsicmp(end, L".save")) return;
        SavegameInfo info{product, static_cast<unsigned>(id), 0, {}};
        if (read_header(dir + L"\\" + data.cFileName, &info.name, &info.size)) saves.push_back(std::move(info));
    });
    return saves;
}

// Saves are named "<account>@<file>". Reuse the imported account so the game
// finds its existing profile.
void choose_account() {
    if (!account.empty()) return;
    for (const auto& save : scan(kConvictionId)) {
        const auto at = save.name.find(L'@');
        if (at == 0 || at == std::wstring::npos) continue;
        const auto prefix = save.name.substr(0, at);
        const int len = WideCharToMultiByte(CP_UTF8, 0, prefix.c_str(), static_cast<int>(prefix.size()),
                                            nullptr, 0, nullptr, nullptr);
        account.assign(len, '\0');
        WideCharToMultiByte(CP_UTF8, 0, prefix.c_str(), static_cast<int>(prefix.size()), account.data(), len,
                            nullptr, nullptr);
        break;
    }
    if (account.empty()) {
        char name[257]{};
        DWORD size = sizeof(name);
        account = GetUserNameA(name, &size) && name[0] ? name : "Player";
    }
}

// Launcher API, called by the game through GetProcAddress.

void* __cdecl get_session() {
    import_saves(kConvictionId);
    choose_account();
    return &session_tag;
}

void __cdecl update(void*) {
    std::deque<std::function<void()>> ready;
    {
        std::lock_guard lock(mutex);
        ready.swap(pending);
    }
    for (auto& fn : ready) fn();
}

int __cdecl check_update(void*) {
    ECHELON_INFO("Orbit CheckUpdate");
    return 0;
}

// False tells the game it is already running under the launcher.
bool __cdecl start_launcher(void*, unsigned, unsigned, const char*, const char*) {
    ECHELON_INFO("Skipped Ubisoft Connect startup");
    return false;
}

void __cdecl start_process(void*, const wchar_t*, const wchar_t*, const wchar_t*) {
    ECHELON_INFO("Orbit StartProcess");
}

unsigned __cdecl request_id(void*) {
    std::lock_guard lock(mutex);
    return next_request++;
}

void __cdecl login_details(void*, unsigned id, void* listener) {
    queue([=] { notify(listener, id, account.c_str(), "", ""); });
}

// The game streams messages to the launcher's server over this pipe. Frames
// are a big-endian u16 payload length, a zero byte, a big-endian u16 type and
// big-endian fields. The game queues each PlayerPosition (type 1) and reports
// a lost connection once more than 20 are unacknowledged. An Acknowledge
// (type 5) carries the sequence number from the position's third field and
// retires it along with every older entry.
constexpr uint16_t kPlayerPosition = 1;
constexpr uint16_t kAcknowledge = 5;
constexpr size_t kFrameHeader = 5;

uint32_t big_endian(const BYTE* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

bool write_all(HANDLE pipe, OVERLAPPED& overlapped, const BYTE* data, DWORD size) {
    DWORD put = 0;
    ResetEvent(overlapped.hEvent);
    if (!WriteFile(pipe, data, size, &put, &overlapped) &&
        (GetLastError() != ERROR_IO_PENDING || !GetOverlappedResult(pipe, &overlapped, &put, TRUE)))
        return false;
    return put == size;
}

DWORD WINAPI serve_pipe(LPVOID param) {
    HANDLE pipe = param;
    OVERLAPPED reading{}, writing{};
    reading.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    writing.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::vector<BYTE> stream;
    bool seen[16]{};
    BYTE buffer[4096];
    for (;;) {
        DWORD got = 0;
        ResetEvent(reading.hEvent);
        if (!ReadFile(pipe, buffer, sizeof(buffer), &got, &reading) &&
            (GetLastError() != ERROR_IO_PENDING || !GetOverlappedResult(pipe, &reading, &got, TRUE)))
            break;
        stream.insert(stream.end(), buffer, buffer + got);
        size_t used = 0;
        while (stream.size() - used >= kFrameHeader) {
            const BYTE* frame = stream.data() + used;
            const size_t length = size_t(frame[0]) << 8 | frame[1];
            if (stream.size() - used < kFrameHeader + length) break;
            const uint16_t type = uint16_t(frame[3] << 8 | frame[4]);
            const BYTE* payload = frame + kFrameHeader;
            if (type < std::size(seen) && !seen[type]) {
                seen[type] = true;
                ECHELON_INFO("Orbit server message type %u (%u bytes)", type, static_cast<unsigned>(length));
            }
            if (type == kPlayerPosition && length >= 12) {
                const uint32_t sequence = big_endian(payload + 8);
                const BYTE ack[] = {0, 4, 0, 0, kAcknowledge, payload[8], payload[9], payload[10], payload[11]};
                if (!write_all(pipe, writing, ack, sizeof(ack)))
                    ECHELON_WARN("Orbit acknowledgement %u failed (error %lu)", sequence, GetLastError());
            }
            used += kFrameHeader + length;
        }
        stream.erase(stream.begin(), stream.begin() + used);
    }
    ECHELON_INFO("Orbit server connection closed (error %lu)", GetLastError());
    CloseHandle(reading.hEvent);
    CloseHandle(writing.hEvent);
    CloseHandle(pipe);
    return 0;
}

// The launcher hands the game a pipe handle to a per-product server.
HANDLE open_server() {
    wchar_t name[64];
    std::swprintf(name, 64, L"\\\\.\\pipe\\echelon_orbit_%lu_%lu", GetCurrentProcessId(), GetTickCount());
    HANDLE server = CreateNamedPipeW(name, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
                                     PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT, 1, 65536, 65536, 0, nullptr);
    if (server == INVALID_HANDLE_VALUE) return INVALID_HANDLE_VALUE;
    HANDLE client = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                FILE_FLAG_OVERLAPPED, nullptr);
    HANDLE thread = client == INVALID_HANDLE_VALUE ? nullptr : CreateThread(nullptr, 0, serve_pipe, server, 0, nullptr);
    if (!thread) {
        if (client != INVALID_HANDLE_VALUE) CloseHandle(client);
        CloseHandle(server);
        return INVALID_HANDLE_VALUE;
    }
    CloseHandle(thread);
    return client;
}

void __cdecl orbit_server(void*, unsigned id, void* listener, unsigned product, unsigned server) {
    HANDLE pipe = open_server();
    ECHELON_INFO("Orbit GetOrbitServer %u %u %u -> %p", id, product, server, pipe);
    queue([=] { notify(listener, id, pipe); });
}

void __cdecl network_traffic(void*, unsigned id, void*) { ECHELON_INFO("Orbit GetNetworkTraffic %u", id); }

const wchar_t* __cdecl loc_text(void*, const wchar_t* key, const char* locale) {
    ECHELON_INFO("Orbit GetLocText %ls %s", key ? key : L"", locale ? locale : "");
    return L"";
}

void __cdecl savegame_list(void*, unsigned id, void* listener, unsigned product) {
    import_saves(product);
    auto saves = std::make_shared<std::vector<SavegameInfo>>(scan(product));
    static size_t reported = SIZE_MAX;
    if (saves->size() != reported) {
        reported = saves->size();
        ECHELON_INFO("Savegame list for product %u: %u file(s)", product, static_cast<unsigned>(reported));
    }
    queue([=] {
        last_list = saves;  // Keep the entries valid after the callback.
        std::vector<SavegameInfo*> entries;
        for (auto& save : *saves) entries.push_back(&save);
        notify(listener, id, entries.empty() ? nullptr : entries.data(), static_cast<unsigned>(entries.size()));
    });
}

void __cdecl savegame_reader(void*, unsigned id, void* listener, unsigned product, unsigned save) {
    ECHELON_INFO("Orbit GetSavegameReader %u %u/%u", id, product, save);
    Reader* reader = nullptr;
    const auto path = save_path(product, save);
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        if (read_header(file, nullptr, nullptr)) reader = new Reader{file};
        else CloseHandle(file);
    }
    if (!reader) ECHELON_WARN("Savegame %u/%u could not be opened", product, save);
    queue([=] { notify(listener, id, reader ? kOk : kFailed, reader); });
}

void __cdecl reader_read(Reader* reader, unsigned id, void* listener, unsigned offset, void* buffer, unsigned size) {
    DWORD got = 0;
    if (reader && buffer) {
        LARGE_INTEGER position{};
        position.QuadPart = LONGLONG(kHeaderSize) + offset;
        if (!SetFilePointerEx(reader->file, position, nullptr, FILE_BEGIN) ||
            !ReadFile(reader->file, buffer, size, &got, nullptr))
            got = 0;
    }
    queue([=] { notify(listener, id, static_cast<unsigned>(got)); });
}

void __cdecl reader_close(Reader* reader) {
    if (!reader) return;
    CloseHandle(reader->file);
    delete reader;
}

void __cdecl savegame_writer(void*, unsigned id, void* listener, unsigned product, unsigned save, bool open) {
    ECHELON_INFO("Orbit GetSavegameWriter %u %u/%u %d", id, product, save, open);
    Writer* writer = nullptr;
    const auto path = save_path(product, save);
    if (!path.empty()) {
        const auto temp = path + L".tmp";
        HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        const BYTE header[kHeaderSize]{};
        DWORD put = 0;
        if (file != INVALID_HANDLE_VALUE && WriteFile(file, header, kHeaderSize, &put, nullptr) && put == kHeaderSize) {
            writer = new Writer{file, path, temp, {}};
            read_header(path, &writer->name, nullptr);
        } else if (file != INVALID_HANDLE_VALUE) {
            CloseHandle(file);
            DeleteFileW(temp.c_str());
        }
    }
    if (!writer) ECHELON_WARN("Savegame %u/%u could not be created", product, save);
    queue([=] { notify(listener, id, writer ? kOk : kFailed, writer); });
}

bool __cdecl writer_set_name(Writer* writer, const wchar_t* name) {
    if (!writer || !name) return false;
    writer->name.assign(name, wcsnlen(name, kNameChars - 1));
    return true;
}

void __cdecl writer_write(Writer* writer, unsigned id, void* listener, const void* buffer, unsigned size) {
    DWORD put = 0;
    if (writer && buffer && !WriteFile(writer->file, buffer, size, &put, nullptr)) put = 0;
    if (writer) writer->written += put;
    queue([=] { notify(listener, id, static_cast<unsigned>(put)); });
}

// The launcher commits on close regardless of the flag.
void __cdecl writer_close(Writer* writer, bool) {
    if (!writer) return;
    BYTE header[kHeaderSize]{};
    const DWORD declared = kHeaderSize - 4;
    std::memcpy(header, &declared, sizeof(declared));
    std::memset(header + 8, '0', 32);
    std::memcpy(header + kNameOffset, writer->name.c_str(), writer->name.size() * sizeof(wchar_t));
    DWORD put = 0;
    bool ok = SetFilePointer(writer->file, 0, nullptr, FILE_BEGIN) == 0 &&
              WriteFile(writer->file, header, kHeaderSize, &put, nullptr) && put == kHeaderSize &&
              FlushFileBuffers(writer->file);
    CloseHandle(writer->file);
    ok = ok && MoveFileExW(writer->temp.c_str(), writer->path.c_str(),
                           MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (ok) {
        ECHELON_INFO("Saved %lu bytes", writer->written);
    } else {
        ECHELON_ERROR("Could not save (error %lu)", GetLastError());
        DeleteFileW(writer->temp.c_str());
    }
    delete writer;
}

// The list is an array of 4-byte SavegameInfo objects that each hold a
// pointer, and the game passes the address of an element.
SavegameInfo* entry(SavegameInfo* const* element) { return element ? *element : nullptr; }
const wchar_t* __cdecl info_name(SavegameInfo* const* element) {
    const auto info = entry(element);
    return info ? info->name.c_str() : L"";
}
unsigned __cdecl info_product(SavegameInfo* const* element) { return entry(element) ? entry(element)->product : 0; }
unsigned __cdecl info_id(SavegameInfo* const* element) { return entry(element) ? entry(element)->id : 0; }
unsigned __cdecl info_size(SavegameInfo* const* element) {
    return entry(element) ? static_cast<unsigned>(entry(element)->size) : 0;
}

void __cdecl remove_savegame(void*, unsigned id, void* listener, unsigned product, unsigned save) {
    const auto path = save_path(product, save);
    const bool ok = !path.empty() && (DeleteFileW(path.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND);
    ECHELON_INFO("Removed savegame %u/%u: %s", product, save, ok ? "ok" : "failed");
    queue([=] { notify(listener, id, ok ? kOk : kFailed); });
}

void* __cdecl unsupported() { return nullptr; }

struct Export {
    const char* name;
    void* fn;
};

const Export kExports[] = {
    {"MgOrbitdllGetSession", reinterpret_cast<void*>(get_session)},
    {"MgOrbitdllGetFakeSession", reinterpret_cast<void*>(get_session)},
    {"MgOrbitdllUpdate", reinterpret_cast<void*>(update)},
    {"MgOrbitdllCheckUpdate", reinterpret_cast<void*>(check_update)},
    {"MgOrbitdllStartLauncher", reinterpret_cast<void*>(start_launcher)},
    {"MgOrbitdllStartProcess", reinterpret_cast<void*>(start_process)},
    {"MgOrbitdllGetRequestUniqueId", reinterpret_cast<void*>(request_id)},
    {"MgOrbitdllGetLoginDetails", reinterpret_cast<void*>(login_details)},
    {"MgOrbitdllGetOrbitServer", reinterpret_cast<void*>(orbit_server)},
    {"MgOrbitdllGetNetworkTraffic", reinterpret_cast<void*>(network_traffic)},
    {"MgOrbitdllGetLocText", reinterpret_cast<void*>(loc_text)},
    {"MgOrbitdllGetSavegameList", reinterpret_cast<void*>(savegame_list)},
    {"MgOrbitdllGetSavegameReader", reinterpret_cast<void*>(savegame_reader)},
    {"MgOrbitdllGetSavegameWriter", reinterpret_cast<void*>(savegame_writer)},
    {"MgOrbitdllRemoveSavegame", reinterpret_cast<void*>(remove_savegame)},
    {"MgOrbitdllSaveGameReaderRead", reinterpret_cast<void*>(reader_read)},
    {"MgOrbitdllSaveGameReaderClose", reinterpret_cast<void*>(reader_close)},
    {"MgOrbitdllSaveGameWriterSetName", reinterpret_cast<void*>(writer_set_name)},
    {"MgOrbitdllSaveGameWriterWrite", reinterpret_cast<void*>(writer_write)},
    {"MgOrbitdllSaveGameWriterClose", reinterpret_cast<void*>(writer_close)},
    {"MgOrbitdllSaveGameInfoGetName", reinterpret_cast<void*>(info_name)},
    {"MgOrbitdllSaveGameInfoGetProductId", reinterpret_cast<void*>(info_product)},
    {"MgOrbitdllSaveGameInfoGetSavegameId", reinterpret_cast<void*>(info_id)},
    {"MgOrbitdllSaveGameInfoGetSize", reinterpret_cast<void*>(info_size)},
};

bool is_orbit(const char* path) {
    if (!path) return false;
    const char* file = path;
    for (const char* p = path; *p; ++p)
        if (*p == '\\' || *p == '/') file = p + 1;
    return !_strnicmp(file, "ubiorbitapi", 11);
}

HMODULE WINAPI load_library(LPCSTR name) {
    if (is_orbit(name)) {
        ECHELON_INFO("Serving launcher API in process");
        return self;
    }
    return LoadLibraryA(name);
}

FARPROC WINAPI get_proc_address(HMODULE module, LPCSTR name) {
    if (module == self && !IS_INTRESOURCE(name)) {
        for (const auto& entry : kExports) {
            if (!std::strcmp(entry.name, name)) return reinterpret_cast<FARPROC>(entry.fn);
        }
        if (!std::strncmp(name, "MgOrbitdll", 10)) {
            ECHELON_WARN("Unhandled launcher export %s", name);
            return reinterpret_cast<FARPROC>(reinterpret_cast<void*>(unsupported));
        }
    }
    return GetProcAddress(module, name);
}

// Without Ubisoft Connect installed, report Echelon's folder as InstallDir.
LSTATUS WINAPI open_key(HKEY root, LPCSTR subkey, DWORD options, REGSAM access, PHKEY result) {
    const auto status = RegOpenKeyExA(root, subkey, options, access, result);
    if (status != ERROR_SUCCESS && subkey && result && !_stricmp(subkey, "SOFTWARE\\Ubisoft\\Launcher")) {
        *result = kFakeKey;
        return ERROR_SUCCESS;
    }
    return status;
}

LSTATUS WINAPI query_value(HKEY key, LPCSTR name, LPDWORD reserved, LPDWORD type, LPBYTE data, LPDWORD size) {
    if (key != kFakeKey) return RegQueryValueExA(key, name, reserved, type, data, size);
    if (!name || _stricmp(name, "InstallDir")) return ERROR_FILE_NOT_FOUND;
    const auto dir = get_module_dir();
    const DWORD needed = static_cast<DWORD>(dir.size() + 1);
    if (type) *type = REG_SZ;
    if (!size) return data ? ERROR_INVALID_PARAMETER : ERROR_SUCCESS;
    if (data && *size < needed) {
        *size = needed;
        return ERROR_MORE_DATA;
    }
    if (data) std::memcpy(data, dir.c_str(), needed);
    *size = needed;
    return ERROR_SUCCESS;
}

LSTATUS WINAPI close_key(HKEY key) {
    return key == kFakeKey ? ERROR_SUCCESS : RegCloseKey(key);
}

} // namespace

void install(const Config& cfg) {
    if (!cfg.skip_ubisoft_connect) return;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&install), &self);
    if (!self) return;
    const bool loader = hook("KERNEL32.dll", "LoadLibraryA", load_library);
    const bool lookup = hook("KERNEL32.dll", "GetProcAddress", get_proc_address);
    hook("ADVAPI32.dll", "RegOpenKeyExA", open_key);
    hook("ADVAPI32.dll", "RegQueryValueExA", query_value);
    hook("ADVAPI32.dll", "RegCloseKey", close_key);
    if (!loader || !lookup) ECHELON_WARN("Ubisoft Connect bypass unavailable; the game will use the launcher");
}

} // namespace echelon::orbit
