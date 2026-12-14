#include "core/build.hpp"
#include "core/config.hpp"
#include "core/log.hpp"
#include "menu/native.hpp"
#include "net/bridge.hpp"
#include "platform/instances.hpp"

#include <windows.h>
#include <MinHook.h>
#include <atomic>
#include <mutex>

#ifndef SCCONLINE_VERSION
#define SCCONLINE_VERSION "0.2.0"
#endif

namespace {

HMODULE g_module = nullptr;
scconline::ModulePaths g_paths;
scconline::GameBuild g_build = scconline::GameBuild::Unknown;
std::once_flag g_started;
std::atomic<bool> g_active{false};

DWORD WINAPI worker(LPVOID) {
    g_paths = scconline::resolve_module_paths(g_module);
    g_build = scconline::detect_build();
    const auto cfg = scconline::load_config(g_paths, g_build);
    scconline::set_config(cfg);

    scconline::log::init(g_paths.folder, g_paths.stem, cfg.enable_logging);
    SCC_INFO("%s %s loaded (build: %s)", g_paths.stem.c_str(), SCCONLINE_VERSION, scconline::build_name(g_build));

    if (!cfg.enabled) {
        SCC_INFO("Disabled in %s.ini ([Online] Enabled=0)", g_paths.stem.c_str());
        return 0;
    }

    const int slot = scconline::instances::claim();
    if (slot > 1) SCC_INFO("Game copy %d on this PC", slot);

    if (MH_Initialize() != MH_OK) {
        SCC_ERROR("Could not initialize MinHook");
        return 0;
    }
    if (cfg.multiple_instances && !scconline::instances::allow_multiple()) {
        SCC_WARN("Could not enable multiple game instances");
    }

    g_active.store(true);
    scconline::menu::install(cfg);
    scconline::net::install_network(cfg);
    return 0;
}

void start_once() {
    std::call_once(g_started, [] {
        HANDLE thread = CreateThread(nullptr, 0, worker, nullptr, 0, nullptr);
        if (thread) CloseHandle(thread);
    });
}

} // namespace

// Ultimate ASI Loader entry point (called when DontLoadFromDllMain=1).
extern "C" __declspec(dllexport) void __cdecl InitializeASI() {
    start_once();
}

// Called by Conviction.Sync / SCC Mod Manager after SCCOnline.ini is saved live.
// Returns 1 to confirm live settings were reloaded.
extern "C" __declspec(dllexport) int __cdecl ConvictionReload() {
    if (!g_active.load()) return 1;
    scconline::reload_live_config(g_paths, g_build);
    const auto cfg = scconline::get_config();
    SCC_INFO("Reloaded live settings (Hotkeys=%d Noray=%d RelayOnly=%d Nohub=%d Pool=%s)",
             cfg.hotkeys ? 1 : 0, cfg.enable_noray ? 1 : 0, cfg.relay_only ? 1 : 0,
             cfg.enable_nohub ? 1 : 0, cfg.nohub_game.c_str());
    return 1;
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        DisableThreadLibraryCalls(module);
        HMODULE pinned = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                                reinterpret_cast<LPCWSTR>(&worker), &pinned)) {
            return FALSE;
        }
        // Start from a worker thread so direct LoadLibrary() works as well as UAL's InitializeASI().
        start_once();
    }
    return TRUE;
}
