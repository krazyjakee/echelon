#include "core/config.hpp"

#include <windows.h>

namespace echelon {

namespace {

bool read_bool(const char* section, const char* key, bool fallback, const std::string& path) {
    return GetPrivateProfileIntA(section, key, fallback ? 1 : 0, path.c_str()) != 0;
}

uint16_t read_u16(const char* section, const char* key, uint16_t fallback, const std::string& path) {
    const UINT val = GetPrivateProfileIntA(section, key, fallback, path.c_str());
    return val > 0 && val <= 65535 ? static_cast<uint16_t>(val) : fallback;
}

std::string read_string(const char* section, const char* key, const char* fallback, const std::string& path) {
    char buf[512]{};
    GetPrivateProfileStringA(section, key, fallback, buf, sizeof(buf), path.c_str());
    return std::string(buf);
}

} // namespace

std::string get_module_dir() {
    HMODULE self = nullptr;
    GetModuleHandleExA(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCSTR>(&get_module_dir),
        &self);

    char path[MAX_PATH]{};
    const DWORD len = GetModuleFileNameA(self, path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return ".";
    }

    std::string full(path, len);
    const auto sep = full.find_last_of("\\/");
    return sep == std::string::npos ? "." : full.substr(0, sep);
}

Config load_config(const std::string& ini_path) {
    Config cfg{};
    cfg.enable_logging      = read_bool("General", "EnableLogging", cfg.enable_logging, ini_path);

    cfg.skip_intros         = read_bool("General", "SkipIntros", cfg.skip_intros, ini_path);
    cfg.skip_ubisoft_connect = read_bool("General", "SkipUbisoftConnect", cfg.skip_ubisoft_connect, ini_path);
    cfg.multiple_instances  = read_bool("General", "MultipleInstances", cfg.multiple_instances, ini_path);

    cfg.fix_cpu_affinity    = read_bool("Performance", "FixCpuAffinity", cfg.fix_cpu_affinity, ini_path);
    cfg.disable_eco_qos     = read_bool("Performance", "DisableEcoQoS", cfg.disable_eco_qos, ini_path);
    cfg.force_d3dx_ref_math = read_bool("Determinism", "ForceD3DXRefMath", cfg.force_d3dx_ref_math, ini_path);

    cfg.dpi_aware           = read_bool("Window", "DpiAware", cfg.dpi_aware, ini_path);
    cfg.auto_resolution     = read_bool("Video", "AutoResolution", cfg.auto_resolution, ini_path);
    cfg.auto_quality        = read_bool("Video", "AutoQuality", cfg.auto_quality, ini_path);
    cfg.borderless_window   = read_bool("Window", "Borderless", cfg.borderless_window, ini_path);

    cfg.width               = read_u16("Window", "Width", 0, ini_path);
    cfg.height              = read_u16("Window", "Height", 0, ini_path);
    cfg.monitor             = read_u16("Window", "Monitor", 0, ini_path);
    if (cfg.width < 320 || cfg.height < 200 || cfg.width > 16384 || cfg.height > 16384)
        cfg.width = cfg.height = 0;

    cfg.enable_lan_fix      = read_bool("Network", "EnableLanFix", cfg.enable_lan_fix, ini_path);
    cfg.native_menu         = read_bool("Network", "NativeMenu", cfg.native_menu, ini_path);
    cfg.hotkeys             = read_bool("Network", "Hotkeys", cfg.hotkeys, ini_path);
    cfg.direct_host         = read_bool("Network", "Host", false, ini_path);
    cfg.direct_ip           = read_string("Network", "DirectIP", "", ini_path);
    cfg.direct_port         = read_u16("Network", "DirectPort", cfg.direct_port, ini_path);

    cfg.enable_noray        = read_bool("Noray", "Enabled", cfg.enable_noray, ini_path);
    cfg.noray_host          = read_string("Noray", "Host", cfg.noray_host.c_str(), ini_path);
    cfg.noray_port          = read_u16("Noray", "Port", cfg.noray_port, ini_path);
    cfg.registrar_port      = read_u16("Noray", "RegistrarPort", cfg.registrar_port, ini_path);
    cfg.noray_auto_host     = read_bool("Noray", "AutoHost", false, ini_path);
    cfg.relay_only          = read_bool("Noray", "RelayOnly", false, ini_path);
    cfg.noray_join_oid      = read_string("Noray", "JoinCode", "", ini_path);
    cfg.enable_nohub        = read_bool("Nohub", "Enabled", cfg.enable_nohub, ini_path);
    cfg.original_find_game  = read_bool("Nohub", "OriginalUI", cfg.original_find_game, ini_path);
    cfg.nohub_host          = read_string("Nohub", "Host", cfg.nohub_host.c_str(), ini_path);
    cfg.nohub_port          = read_u16("Nohub", "Port", cfg.nohub_port, ini_path);
    cfg.nohub_game          = read_string("Nohub", "Game", cfg.nohub_game.c_str(), ini_path);
    return cfg;
}

} // namespace echelon
