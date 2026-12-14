#pragma once
#include <windows.h>

namespace echelon {

// Match resolved addresses, including imports by ordinal. Only the main EXE
// is changed, so our own calls and other DLLs continue using normal Win32.
bool replace_import(const char* library, const char* name, void* replacement);

template<class Fn>
bool hook(const char* library, const char* name, Fn replacement) {
    return replace_import(library, name, reinterpret_cast<void*>(replacement));
}

bool replace_slot(void** slot, void* replacement);
}
