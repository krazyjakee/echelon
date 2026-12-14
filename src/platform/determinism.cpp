#include "platform/determinism.hpp"
#include "core/imports.hpp"
#include "core/log.hpp"

namespace echelon::determinism {
namespace {
// The Steam build imports the math API from D3DX10, and uses D3DX9
// for textures and shaders. The return value is D3DX_CPU_OPTIMIZATION.
using Optimize = int (WINAPI*)(BOOL);
template<int Version> Optimize optimize = nullptr;

template<int Version> int WINAPI reference_math(BOOL) {
    return optimize<Version>(FALSE);
}

template<int Version> bool configure(const char* library) {
    auto module = GetModuleHandleA(library);
    if (!module) return false;
    constexpr auto symbol = "D3DXCpuOptimizations";
    auto fn = reinterpret_cast<Optimize>(reinterpret_cast<void*>(GetProcAddress(module, symbol)));
    if (!fn) return false;
    optimize<Version> = fn;
    hook(library, symbol, reference_math<Version>);
    const int mode = fn(FALSE);
    ECHELON_INFO("%s reference math requested (result %d)", library, mode);
    return true;
}
}

bool apply_d3dx_ref_math() {
    const bool dx10 = configure<10>("d3dx10_41.dll");
    const bool dx9 = configure<9>("d3dx9_41.dll");
    if (!dx10 && !dx9) ECHELON_WARN("D3DX math API unavailable");
    return dx10 || dx9;
}
}
