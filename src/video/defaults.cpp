#include "video/defaults.hpp"
#include "core/log.hpp"
#include <dxgi.h>
#include <shlobj.h>
#include <shellapi.h>
#include <cwchar>
#include <vector>

namespace echelon::video {
namespace {
constexpr auto defaults = L"DefaultVideoOptions";
constexpr auto prefix = L"UserVideoOptions.";

struct Change {
    std::wstring section;
    const wchar_t* key;
    std::wstring value;
};

struct Setting {
    const wchar_t* key;
    const wchar_t* stock;
    const wchar_t* tiers[3];
};

// Conviction saves the preset and the individual options separately.
constexpr Setting graphics[] = {
    {L"VisualQuality",           L"3",    {L"0",     L"1",     L"2"}},
    {L"ShadowQuality",           L"2",    {L"0",     L"1",     L"2"}},
    {L"TextureQuality",          L"2",    {L"0",     L"1",     L"2"}},
    {L"EnvDetail",               L"2",    {L"0",     L"1",     L"2"}},
    {L"RealtimeReflections",     L"True", {L"False", L"True",  L"True"}},
    {L"MaxAnisotropy",           L"4",    {L"1",     L"2",     L"4"}},
    {L"DynamicAmbientOcclusion", L"1",    {L"0",     L"0",     L"1"}},
};

std::wstring read(const wchar_t* path, const wchar_t* section, const wchar_t* key) {
    wchar_t value[128]{};
    GetPrivateProfileStringW(section, key, L"", value, 128, path);
    return value;
}

bool commit(const std::wstring& path, const std::vector<Change>& changes) {
    if (changes.empty()) return true;
    // A failed write must not leave a partial resolution or mismatched defaults.
    auto temp = path + L".echelon." + std::to_wstring(GetCurrentProcessId());
    if (!CopyFileW(path.c_str(), temp.c_str(), TRUE)) return false;
    for (const auto& change : changes) {
        if (!WritePrivateProfileStringW(change.section.c_str(), change.key,
                                        change.value.c_str(), temp.c_str())) {
            DeleteFileW(temp.c_str());
            return false;
        }
    }
    if (MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    DeleteFileW(temp.c_str());
    return false;
}

UINT video_memory(UINT index) {
    IDXGIFactory* factory = nullptr;
    if (FAILED(CreateDXGIFactory(__uuidof(IDXGIFactory), reinterpret_cast<void**>(&factory)))) return 0;
    IDXGIAdapter* adapter = nullptr;
    DXGI_ADAPTER_DESC desc{};
    if (SUCCEEDED(factory->EnumAdapters(index, &adapter))) {
        if (FAILED(adapter->GetDesc(&desc))) desc = {};
        adapter->Release();
    }
    factory->Release();
    return desc.DedicatedVideoMemory >> 20;
}
}

Resolution launch_resolution(const Config& cfg, const wchar_t* command, HMONITOR monitor) {
    int count = 0;
    auto args = CommandLineToArgvW(command, &count);
    Resolution requested{};
    for (int i = 1; i < count; ++i) {
        if (_wcsnicmp(args[i], L"-resolution=", 12)) continue;
        Resolution pair{};
        wchar_t separator, suffix;
        if (swscanf(args[i] + 12, L"%5u%lc%5u%lc", &pair.width, &separator, &pair.height, &suffix) == 3 &&
            (separator == L'x' || separator == L'X') && pair.valid()) requested = pair;
    }
    LocalFree(args);
    if (requested.valid()) return requested;
    Resolution configured{cfg.width, cfg.height};
    if (configured.valid()) return configured;
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    if (!GetMonitorInfoW(monitor, &info) ||
        !EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode)) return {};
    return {mode.dmPelsWidth, mode.dmPelsHeight};
}

Quality recommended_quality(UINT video_mb, Resolution size) {
    // Account for render targets as well as textures. Zero can mean shared
    // memory or an unavailable adapter, so leave the game's choice intact.
    if (!video_mb || !size.valid()) return Quality::unknown;
    const UINT pixels = size.width * size.height;
    const UINT high_mb = pixels > 4000000 ? 3072 : pixels > 2100000 ? 2048 : 1024;
    if (video_mb >= high_mb) return Quality::high;
    return video_mb >= 512 ? Quality::medium : Quality::low;
}

bool update_profile(const std::wstring& path, Resolution size, Quality quality) {
    std::vector<wchar_t> sections(32768);
    if (GetPrivateProfileSectionNamesW(sections.data(), sections.size(), path.c_str()) >= sections.size() - 2)
        return false;
    std::vector<Change> changes;
    // Compare against the previous defaults before modifying any section.
    // Width and height move as one pair. A custom graphics mix stays together.
    auto update = [&](const wchar_t* section, bool is_default) {
        auto inherits = [&](const wchar_t* key, const wchar_t* stock) {
            if (is_default) return true;
            auto saved = read(path.c_str(), section, key);
            auto old = read(path.c_str(), defaults, key);
            return saved.empty() || !_wcsicmp(saved.c_str(), old.empty() ? stock : old.c_str());
        };
        auto set = [&](const wchar_t* key, const std::wstring& value) {
            if (_wcsicmp(read(path.c_str(), section, key).c_str(), value.c_str()))
                changes.push_back({section, key, value});
        };
        if (size.valid()) {
            if (inherits(L"FullscreenViewportX", L"800") && inherits(L"FullscreenViewportY", L"600")) {
                set(L"FullscreenViewportX", std::to_wstring(size.width));
                set(L"FullscreenViewportY", std::to_wstring(size.height));
            }
            if (inherits(L"WindowedViewportX", L"1280") && inherits(L"WindowedViewportY", L"720")) {
                set(L"WindowedViewportX", std::to_wstring(size.width));
                set(L"WindowedViewportY", std::to_wstring(size.height));
            }
        }
        // The stock preset is itself labelled Custom. A player who changed
        // only AA or HDR should keep that label and their chosen mix.
        if (quality == Quality::unknown || !inherits(L"MultiSampleType", L"0") ||
            !inherits(L"UseHDR", L"True")) return;
        for (auto& option : graphics)
            if (!inherits(option.key, option.stock)) return;
        for (auto& option : graphics)
            set(option.key, option.tiers[static_cast<int>(quality)]);
    };
    update(defaults, true);
    for (auto section = sections.data(); *section; section += wcslen(section) + 1)
        if (!_wcsnicmp(section, prefix, wcslen(prefix))) update(section, false);
    return commit(path, changes);
}

bool configure_defaults(const Config& cfg, HMONITOR monitor) {
    if (!cfg.auto_resolution && !cfg.auto_quality) return false;
    wchar_t exe[MAX_PATH]{}, data[MAX_PATH]{};
    auto len = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (!len || len >= MAX_PATH) return false;
    auto name = wcsrchr(exe, L'\\');
    if (!name || _wcsicmp(name + 1, L"conviction_game.exe")) return false;
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_COMMON_APPDATA, nullptr, 0, data))) return false;
    auto folder = std::wstring(data) + L"\\Ubisoft\\Conviction";
    auto path = folder + L"\\ConvictionUserPC.ini";
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        auto source = std::wstring(exe, name + 1) + L"ConvictionUserPC.ini";
        SHCreateDirectoryExW(nullptr, folder.c_str(), nullptr);
        if (!CopyFileW(source.c_str(), path.c_str(), TRUE)) {
            ECHELON_WARN("Could not initialize ConvictionUserPC.ini");
            return false;
        }
    }
    auto size = launch_resolution(cfg, GetCommandLineW(), monitor);
    auto quality = Quality::unknown;
    if (cfg.auto_quality) {
        UINT adapter = GetPrivateProfileIntW(L"Engine.Display", L"AdapterNumber", 0, path.c_str());
        auto mb = video_memory(adapter);
        quality = recommended_quality(mb, size);
        ECHELON_INFO("Video adapter %u, %u MiB dedicated, quality tier %d", adapter, mb, int(quality));
    }
    if (!update_profile(path, cfg.auto_resolution ? size : Resolution{}, quality)) {
        ECHELON_WARN("Could not update ConvictionUserPC.ini");
        return false;
    }
    if (!cfg.auto_resolution || !size.valid()) return false;
    ECHELON_INFO("Video resolution default %ux%u", size.width, size.height);
    return true;
}
}
