#include "core/imports.hpp"
#include "core/log.hpp"
#include <cstddef>

namespace echelon {
bool replace_slot(void** slot, void* replacement) {
    DWORD protection;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &protection)) return false;
    InterlockedExchangePointer(slot, replacement);
    DWORD ignored;
    VirtualProtect(slot, sizeof(void*), protection, &ignored);
    return true;
}

bool replace_import(const char* library, const char* name, void* replacement) {
    auto module = GetModuleHandleA(library);
    if (!module) return false;
    auto original = reinterpret_cast<void*>(GetProcAddress(module, name));
    if (!original) return false;
    auto base = reinterpret_cast<std::byte*>(GetModuleHandleW(nullptr));
    auto dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto pe = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    const auto& imports = pe->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!imports.VirtualAddress) return false;

    bool found = false;
    auto descriptor = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + imports.VirtualAddress);
    for (; descriptor->Name; ++descriptor) {
        if (_stricmp(reinterpret_cast<char*>(base + descriptor->Name), library)) continue;
        auto entry = reinterpret_cast<void**>(base + descriptor->FirstThunk);
        for (; *entry; ++entry) {
            if (*entry == original && replace_slot(entry, replacement)) found = true;
        }
    }
    if (found) ECHELON_INFO("Hooked %s!%s", library, name);
    return found;
}
}
