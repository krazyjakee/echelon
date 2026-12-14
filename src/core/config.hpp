#pragma once

#include <cstdint>
#include <string>

namespace echelon {

struct Config {
    bool enable_logging = true;
    bool skip_intros = true;
    bool skip_ubisoft_connect = true;
    bool multiple_instances = true;

    // Platform & performance
    bool fix_cpu_affinity = true;
    bool disable_eco_qos = true;
    bool force_d3dx_ref_math = true;

    // Window & display
    bool dpi_aware = true;
    bool auto_resolution = true;
    bool auto_quality = true;
    bool borderless_window = false;
    uint16_t width = 0, height = 0, monitor = 0;

    // Networking: Direct IP & Noray
    bool enable_lan_fix = true;
    bool native_menu = true;
    bool hotkeys = true;
    std::string direct_ip;
    uint16_t direct_port = 49103;
    bool direct_host = false;

    bool enable_noray = true;
    std::string noray_host = "foxssake.studio";
    uint16_t noray_port = 8890;
    uint16_t registrar_port = 8809;
    bool noray_auto_host = false;
    bool relay_only = false;
    std::string noray_join_oid;

    bool enable_nohub = true;
    bool original_find_game = true;
    std::string nohub_host = "foxssake.studio";
    uint16_t nohub_port = 12980;
    std::string nohub_game = "echelon-c455-ech1";
};

std::string get_module_dir();
Config load_config(const std::string& ini_path);

} // namespace echelon
