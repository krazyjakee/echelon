#include "platform/instances.hpp"
#include "core/log.hpp"

#include <windows.h>
#include <MinHook.h>
#include <atomic>
#include <cstring>
#include <string>

namespace scconline::instances {
namespace {

std::atomic<int> g_slot{1};
HANDLE g_marker = nullptr;

using CreateSemaphoreAFn = HANDLE(WINAPI*)(LPSECURITY_ATTRIBUTES, LONG, LONG, LPCSTR);
CreateSemaphoreAFn g_orig_create_semaphore = nullptr;

HANDLE WINAPI hook_create_semaphore(LPSECURITY_ATTRIBUTES attrs, LONG initial, LONG maximum, LPCSTR name) {
    if (name && std::strcmp(name, "sc5_semaphore") == 0) {
        SCC_INFO("Dropped single-instance semaphore name for multi-copy launch");
        return g_orig_create_semaphore(attrs, initial, maximum, nullptr);
    }
    return g_orig_create_semaphore(attrs, initial, maximum, name);
}

} // namespace

int claim() {
    if (g_marker) return g_slot.load();
    for (int n = 1; n <= 16; ++n) {
        const std::string name = "Local\\SCCOnlineInstance_" + std::to_string(n);
        SetLastError(0);
        HANDLE handle = CreateMutexA(nullptr, FALSE, name.c_str());
        if (!handle) continue;
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            CloseHandle(handle);
            continue;
        }
        g_marker = handle;
        g_slot.store(n);
        return n;
    }
    return g_slot.load();
}

int slot() {
    return g_slot.load();
}

bool allow_multiple() {
    if (g_orig_create_semaphore) return true;
    HMODULE kernel32 = GetModuleHandleA("kernel32.dll");
    if (!kernel32) return false;
    void* target = reinterpret_cast<void*>(GetProcAddress(kernel32, "CreateSemaphoreA"));
    if (!target) return false;
    if (MH_CreateHook(target, reinterpret_cast<void*>(&hook_create_semaphore),
                      reinterpret_cast<void**>(&g_orig_create_semaphore)) != MH_OK) {
        return false;
    }
    if (MH_EnableHook(target) != MH_OK) {
        MH_RemoveHook(target);
        g_orig_create_semaphore = nullptr;
        return false;
    }
    return true;
}

} // namespace scconline::instances
