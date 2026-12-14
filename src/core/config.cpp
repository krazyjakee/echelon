#include "core/config.hpp"

#include <windows.h>
#include <algorithm>
#include <cctype>
#include <mutex>

namespace scconline {

namespace {

std::mutex g_config_mutex;
Config g_config{};

std::string trim(std::string value) {
    auto not_space = [](unsigned char ch) { return !std::isspace(ch); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

bool read_bool(const char* section, const char* key, bool fallback, const std::string& path) {
    return GetPrivateProfileIntA(section, key, fallback ? 1 : 0, path.c_str()) != 0;
}

uint16_t read_u16(const char* section, const char* key, uint16_t fallback, const std::string& path) {
    const UINT val = GetPrivateProfileIntA(section, key, fallback, path.c_str());
    return val > 0 && val <= 65535 ? static_cast<uint16_t>(val) : fallback;
}

uint16_t read_u16_or_zero(const char* section, const char* key, uint16_t fallback, const std::string& path) {
    const UINT val = GetPrivateProfileIntA(section, key, fallback, path.c_str());
    return val <= 65535 ? static_cast<uint16_t>(val) : fallback;
}

std::string read_string(const char* section, const char* key, const char* fallback, const std::string& path) {
    char buf[512]{};
    GetPrivateProfileStringA(section, key, fallback, buf, sizeof(buf), path.c_str());
    return trim(std::string(buf));
}

uint16_t detect_sync_port(const std::string& folder, uint16_t configured) {
    if (configured >= 1024) return configured;
    const std::string sync_ini = folder + "\\Conviction.Sync.ini";
    if (GetFileAttributesA(sync_ini.c_str()) != INVALID_FILE_ATTRIBUTES) {
        const UINT val = GetPrivateProfileIntA("Sync", "Port", 9113, sync_ini.c_str());
        if (val >= 1024 && val <= 65535) return static_cast<uint16_t>(val);
    }
    return 9113;
}

} // namespace

ModulePaths resolve_module_paths(HMODULE module) {
    ModulePaths result{".", "SCCOnline", ".\\SCCOnline.ini"};
    if (!module) {
        GetModuleHandleExA(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCSTR>(&resolve_module_paths),
            &module);
    }
    char path[MAX_PATH]{};
    const DWORD len = GetModuleFileNameA(module, path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return result;

    std::string full(path, len);
    const auto sep = full.find_last_of("\\/");
    result.folder = sep == std::string::npos ? "." : full.substr(0, sep);
    std::string file = sep == std::string::npos ? full : full.substr(sep + 1);
    const auto dot = file.find_last_of('.');
    if (dot != std::string::npos && dot > 0) file.resize(dot);
    if (!file.empty()) result.stem = file;
    result.ini = result.folder + "\\" + result.stem + ".ini";
    return result;
}

Config load_config(const ModulePaths& paths, GameBuild build) {
    const auto& ini = paths.ini;
    Config cfg{};

    cfg.enabled            = read_bool("Online", "Enabled", cfg.enabled, ini);
    cfg.native_menu        = read_bool("Online", "NativeMenu", cfg.native_menu, ini);
    cfg.hotkeys            = read_bool("Online", "Hotkeys", cfg.hotkeys, ini);
    const uint16_t raw_sync = read_u16_or_zero("Online", "SyncPort", 0, ini);
    cfg.sync_port          = detect_sync_port(paths.folder, raw_sync);
    cfg.config_server      = read_bool("Online", "ConfigServer", cfg.config_server, ini);
    cfg.multiple_instances = read_bool("Online", "MultipleInstances", cfg.multiple_instances, ini);
    cfg.enable_logging     = read_bool("Online", "Log", cfg.enable_logging, ini);
    cfg.diagnostics        = read_bool("Online", "Diagnostics", false, ini);

    cfg.direct_port        = read_u16("Direct", "Port", cfg.direct_port, ini);
    cfg.direct_host        = read_bool("Direct", "Host", false, ini);
    cfg.direct_ip          = read_string("Direct", "Address", "", ini);

    cfg.enable_noray       = read_bool("Noray", "Enabled", cfg.enable_noray, ini);
    cfg.noray_host         = read_string("Noray", "Host", cfg.noray_host.c_str(), ini);
    cfg.noray_port         = read_u16("Noray", "Port", cfg.noray_port, ini);
    cfg.registrar_port     = read_u16("Noray", "RegistrarPort", cfg.registrar_port, ini);
    cfg.noray_auto_host    = read_bool("Noray", "AutoHost", false, ini);
    cfg.relay_only         = read_bool("Noray", "RelayOnly", false, ini);
    cfg.noray_join_oid     = read_string("Noray", "JoinCode", "", ini);

    cfg.enable_nohub       = read_bool("Nohub", "Enabled", cfg.enable_nohub, ini);
    cfg.original_find_game = read_bool("Nohub", "OriginalUI", cfg.original_find_game, ini);
    cfg.nohub_host         = read_string("Nohub", "Host", cfg.nohub_host.c_str(), ini);
    cfg.nohub_port         = read_u16("Nohub", "Port", cfg.nohub_port, ini);
    cfg.nohub_game         = read_string("Nohub", "Game", "", ini);
    if (cfg.nohub_game.empty()) cfg.nohub_game = default_nohub_game(build);

    return cfg;
}

void set_config(const Config& cfg) {
    std::lock_guard<std::mutex> lock(g_config_mutex);
    g_config = cfg;
}

void reload_live_config(const ModulePaths& paths, GameBuild build) {
    const Config fresh = load_config(paths, build);
    std::lock_guard<std::mutex> lock(g_config_mutex);
    // Keep startup-only (`restart`) fields fixed while applying live keys.
    g_config.hotkeys        = fresh.hotkeys;
    g_config.direct_port    = fresh.direct_port;
    g_config.enable_noray   = fresh.enable_noray;
    g_config.noray_host     = fresh.noray_host;
    g_config.noray_port     = fresh.noray_port;
    g_config.registrar_port = fresh.registrar_port;
    g_config.relay_only     = fresh.relay_only;
    g_config.enable_nohub   = fresh.enable_nohub;
    g_config.nohub_host     = fresh.nohub_host;
    g_config.nohub_port     = fresh.nohub_port;
    g_config.nohub_game     = fresh.nohub_game;
}

Config get_config() {
    std::lock_guard<std::mutex> lock(g_config_mutex);
    return g_config;
}

} // namespace scconline
