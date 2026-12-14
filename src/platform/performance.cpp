#include "platform/performance.hpp"
#include "core/log.hpp"
#include "core/imports.hpp"
#include <bit>

#include <windows.h>

namespace echelon::performance {

namespace {

// Dynamically resolved to stay compatible with Wine/Proton and Windows 7+.
struct ProcessPowerThrottlingStateCompat {
    ULONG version;
    ULONG control_mask;
    ULONG state_mask;
};

constexpr DWORD kProcessPowerThrottling = 4;
constexpr ULONG kPowerThrottlingCurrentVersion = 1;
constexpr ULONG kPowerThrottlingExecutionSpeed = 0x1;

using SetProcessInformationFn = BOOL(WINAPI*)(HANDLE, DWORD, LPVOID, DWORD);

void disable_eco_qos() {
    HMODULE k32 = GetModuleHandleA("kernel32.dll");
    if (!k32) {
        return;
    }

    auto set_proc_info = reinterpret_cast<SetProcessInformationFn>(
        reinterpret_cast<void*>(GetProcAddress(k32, "SetProcessInformation")));
    if (!set_proc_info) {
        return;
    }

    ProcessPowerThrottlingStateCompat state{};
    state.version = kPowerThrottlingCurrentVersion;
    state.control_mask = kPowerThrottlingExecutionSpeed;
    state.state_mask = 0;

    if (set_proc_info(GetCurrentProcess(), kProcessPowerThrottling, &state, sizeof(state))) {
        ECHELON_INFO("Disabled Windows EcoQoS power throttling");
    }
}

BOOL WINAPI process_affinity(HANDLE process, DWORD_PTR mask) {
    DWORD_PTR current, system;
    if (std::has_single_bit(mask) && GetProcessId(process) == GetCurrentProcessId()
        && GetProcessAffinityMask(process, &current, &system) && (mask & system)) {
        mask = system;
    }
    return SetProcessAffinityMask(process, mask);
}

DWORD_PTR WINAPI thread_affinity(HANDLE thread, DWORD_PTR mask) {
    DWORD_PTR current, system;
    if (std::has_single_bit(mask) && GetProcessIdOfThread(thread) == GetCurrentProcessId()
        && GetProcessAffinityMask(GetCurrentProcess(), &current, &system) && (mask & current)) {
        mask = current;
    }
    return SetThreadAffinityMask(thread, mask);
}

void unlock_cpu_affinity() {
    hook("KERNEL32.dll", "SetProcessAffinityMask", process_affinity);
    hook("KERNEL32.dll", "SetThreadAffinityMask", thread_affinity);
    DWORD_PTR proc_mask = 0;
    DWORD_PTR sys_mask = 0;
    if (!GetProcessAffinityMask(GetCurrentProcess(), &proc_mask, &sys_mask) || sys_mask == 0) {
        ECHELON_WARN("GetProcessAffinityMask failed (err=%lu)", GetLastError());
        return;
    }

    if (std::has_single_bit(proc_mask) && proc_mask != sys_mask) {
        if (SetProcessAffinityMask(GetCurrentProcess(), sys_mask)) {
            ECHELON_INFO("Expanded process CPU affinity mask: 0x%Ix -> 0x%Ix", proc_mask, sys_mask);
        } else {
            ECHELON_WARN("SetProcessAffinityMask failed (err=%lu)", GetLastError());
        }
    } else {
        ECHELON_INFO("Process CPU affinity mask 0x%Ix", proc_mask);
    }
}

void enable_dpi_awareness() {
    HMODULE user32 = GetModuleHandleA("user32.dll");
    if (!user32) {
        return;
    }
    using SetContext = BOOL (WINAPI*)(HANDLE);
    auto context = reinterpret_cast<SetContext>(reinterpret_cast<void*>(
        GetProcAddress(user32, "SetProcessDpiAwarenessContext")));
    if (context && context(reinterpret_cast<HANDLE>(-4))) {
        ECHELON_INFO("Enabled per-monitor DPI awareness v2");
        return;
    }
    using SetProcessDPIAwareFn = BOOL(WINAPI*)();
    auto fn = reinterpret_cast<SetProcessDPIAwareFn>(GetProcAddress(user32, "SetProcessDPIAware"));
    if (fn && fn()) {
        ECHELON_INFO("Enabled DPI awareness");
    }
}

} // namespace

void apply_startup_fixes(const Config& cfg) {
    if (cfg.dpi_aware) {
        enable_dpi_awareness();
    }
    if (cfg.disable_eco_qos) {
        disable_eco_qos();
    }
    if (cfg.fix_cpu_affinity) {
        unlock_cpu_affinity();
    }
}

} // namespace echelon::performance
