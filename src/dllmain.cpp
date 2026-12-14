#include "core/config.hpp"
#include "core/log.hpp"
#include "net/bridge.hpp"
#include "menu/native.hpp"
#include "orbit/orbit.hpp"
#include "platform/determinism.hpp"
#include "platform/instances.hpp"
#include "platform/performance.hpp"
#include "video/window.hpp"

#include <mutex>

namespace {
// Run outside DllMain. A game calling an export immediately after LoadLibrary
// must see the video hook before it creates its first D3D9 device.
std::once_flag startup;
echelon::Config cfg;
bool math_ready = false;
void initialize() {
    std::call_once(startup, [] {
        const auto dir = echelon::get_module_dir();
        cfg = echelon::load_config(dir + "\\echelon.ini");
        echelon::log::init(dir + "\\echelon", cfg.enable_logging);
        const int slot = echelon::instances::claim();
        ECHELON_INFO("Echelon " ECHELON_VERSION " initialized");
        if (slot > 1) ECHELON_INFO("Game copy %d on this PC", slot);
        if (cfg.multiple_instances && !echelon::instances::allow_multiple())
            ECHELON_WARN("Could not allow multiple game copies");
        const auto fusion = dir + "\\scripts\\SplinterCellConviction.FusionFix.ini";
        if (GetFileAttributesA(fusion.c_str()) != INVALID_FILE_ATTRIBUTES) {
            if (cfg.enable_lan_fix && GetPrivateProfileIntA("LAN", "FixLAN", 1, fusion.c_str()))
                ECHELON_WARN("Set FusionFix [LAN] FixLAN=0 to avoid conflicting discovery hooks");
            if ((cfg.borderless_window || cfg.width) &&
                GetPrivateProfileIntA("DISPLAY", "WindowedMode", 0, fusion.c_str()))
                ECHELON_WARN("Set FusionFix WindowedMode=0 when using Echelon window settings");
        }
        echelon::orbit::install(cfg);
        echelon::performance::apply_startup_fixes(cfg);
        math_ready = !cfg.force_d3dx_ref_math || echelon::determinism::apply_d3dx_ref_math();
        echelon::video::install(cfg);
    });
}

DWORD WINAPI worker(LPVOID) {
    initialize();
    echelon::menu::install(cfg);
    if (!math_ready) {
        // Some loaders initialize D3DX after loading the detection DLL.
        for (int attempt = 0; attempt < 50; ++attempt) {
            if (GetModuleHandleA("d3dx10_41.dll")) {
                echelon::determinism::apply_d3dx_ref_math();
                break;
            }
            Sleep(20);
        }
    }
    if (cfg.enable_lan_fix) echelon::net::install_network(cfg);
    return 0;
}
}

extern "C" void* __cdecl GetHardwareInstance() {
    initialize();
    return nullptr;
}

extern "C" void* __cdecl GetScoreInstance() {
    initialize();
    return nullptr;
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        HMODULE pinned;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                                reinterpret_cast<LPCWSTR>(&worker), &pinned)) return FALSE;
        HANDLE thread = CreateThread(nullptr, 0, worker, nullptr, 0, nullptr);
        if (!thread) return FALSE;
        CloseHandle(thread);
    }
    return TRUE;
}
