#include "platform/instances.hpp"
#include "core/imports.hpp"

#include <windows.h>
#include <cstring>
#include <string>

namespace echelon::instances {
namespace {
int current = 0;

// The game creates this single-count semaphore after loading Echelon and
// exits if another process already owns it. An unnamed one is always free.
HANDLE WINAPI create_semaphore(LPSECURITY_ATTRIBUTES security, LONG initial, LONG maximum, LPCSTR name) {
    if (name && !std::strcmp(name, "sc5_semaphore")) name = nullptr;
    return CreateSemaphoreA(security, initial, maximum, name);
}
}

int claim() {
    // The game sets SO_REUSEADDR, so copies would silently share its fixed
    // ports. Count every copy in the session, whatever folder it runs from.
    for (int n = 1; n <= 16 && !current; ++n) {
        const auto name = "Local\\echelon_instance_" + std::to_string(n);
        HANDLE mutex = CreateMutexA(nullptr, FALSE, name.c_str());
        if (!mutex) break;
        // Keep the handle for the life of the process to hold this number.
        if (GetLastError() == ERROR_ALREADY_EXISTS) CloseHandle(mutex);
        else current = n;
    }
    return current;
}

int slot() { return current; }

bool allow_multiple() {
    return hook("KERNEL32.dll", "CreateSemaphoreA", create_semaphore);
}
}
