#pragma once

#include "core/build.hpp"
#include <cstdint>
#include <string>

namespace scconline {

struct ModulePaths {
    std::string folder;
    std::string stem;
    std::string ini;
};

struct Config {
    // [Online]
    bool enabled = true;
    bool native_menu = true;
    bool hotkeys = true;
    uint16_t sync_port = 9113;
    bool config_server = true;
    bool multiple_instances = false;
    bool enable_logging = true;
    bool diagnostics = false;

    // [Direct]
    uint16_t direct_port = 49103;
    bool direct_host = false;
    std::string direct_ip;

    // [Noray]
    bool enable_noray = true;
    std::string noray_host = "foxssake.studio";
    uint16_t noray_port = 8890;
    uint16_t registrar_port = 8809;
    bool noray_auto_host = false;
    bool relay_only = false;
    std::string noray_join_oid;

    // [Nohub]
    bool enable_nohub = true;
    bool original_find_game = true;
    std::string nohub_host = "foxssake.studio";
    uint16_t nohub_port = 12980;
    std::string nohub_game;
};

ModulePaths resolve_module_paths(HMODULE module);
Config load_config(const ModulePaths& paths, GameBuild build);

void set_config(const Config& cfg);
void reload_live_config(const ModulePaths& paths, GameBuild build);
Config get_config();

} // namespace scconline
