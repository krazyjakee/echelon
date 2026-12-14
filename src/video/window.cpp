#include "video/window.hpp"
#include "video/defaults.hpp"
#include "core/imports.hpp"
#include "core/log.hpp"
#include <d3d9.h>
#include <mutex>

namespace echelon::video {
namespace {
using CreateDevice = HRESULT (WINAPI*)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD,
                                       D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
using Reset = HRESULT (WINAPI*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
CreateDevice create_device;
Reset reset;
HWND window;
UINT width, height, monitor;
bool borderless, use_game_resolution;
std::mutex table_lock;

struct Display {
    UINT remaining;
    HMONITOR handle;
};

BOOL CALLBACK find_monitor(HMONITOR display, HDC, LPRECT, LPARAM data) {
    auto& selection = *reinterpret_cast<Display*>(data);
    if (--selection.remaining) return TRUE;
    selection.handle = display;
    return FALSE;
}

HMONITOR display_for(HWND hwnd) {
    Display selected{monitor, nullptr};
    if (monitor) EnumDisplayMonitors(nullptr, nullptr, find_monitor, reinterpret_cast<LPARAM>(&selected));
    if (selected.handle) return selected.handle;
    return MonitorFromWindow(hwnd, hwnd ? MONITOR_DEFAULTTONEAREST : MONITOR_DEFAULTTOPRIMARY);
}

void prepare(HWND hwnd, D3DPRESENT_PARAMETERS& params) {
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(display_for(hwnd), &info)) return;
    auto bounds = info.rcMonitor;

    params.Windowed = TRUE;
    params.FullScreen_RefreshRateInHz = 0;
    if (params.SwapEffect == D3DSWAPEFFECT_FLIP) params.SwapEffect = D3DSWAPEFFECT_DISCARD;
    if (params.PresentationInterval != D3DPRESENT_INTERVAL_IMMEDIATE)
        params.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    // Once the game owns the defaults, keep its saved and newly applied choices.
    if (!use_game_resolution || !params.BackBufferWidth || !params.BackBufferHeight) {
        params.BackBufferWidth = width ? width : bounds.right - bounds.left;
        params.BackBufferHeight = height ? height : bounds.bottom - bounds.top;
    }

    auto style = GetWindowLongW(hwnd, GWL_STYLE);
    if (borderless) {
        style = (style & ~WS_OVERLAPPEDWINDOW) | WS_POPUP;
        auto ex = GetWindowLongW(hwnd, GWL_EXSTYLE);
        SetWindowLongW(hwnd, GWL_EXSTYLE, ex & ~(WS_EX_CLIENTEDGE | WS_EX_WINDOWEDGE));
    } else {
        style = (style & ~WS_POPUP) | WS_OVERLAPPEDWINDOW;
        RECT frame{0, 0, static_cast<LONG>(params.BackBufferWidth), static_cast<LONG>(params.BackBufferHeight)};
        AdjustWindowRectEx(&frame, style, FALSE, GetWindowLongW(hwnd, GWL_EXSTYLE));
        bounds = info.rcWork;
        LONG dx = (std::max)(0L, (bounds.right - bounds.left - (frame.right - frame.left)) / 2);
        LONG dy = (std::max)(0L, (bounds.bottom - bounds.top - (frame.bottom - frame.top)) / 2);
        InflateRect(&bounds, -dx, -dy);
    }
    SetWindowLongW(hwnd, GWL_STYLE, style);
    SetWindowPos(hwnd, HWND_NOTOPMOST, bounds.left, bounds.top, bounds.right - bounds.left,
                 bounds.bottom - bounds.top, SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

// These are the standard IDirect3D9::CreateDevice and IDirect3DDevice9::Reset
// slots. Keep other devices on their original path.
template<class Object, class Fn>
bool intercept(Object* object, unsigned index, Fn replacement, Fn& original) {
    std::lock_guard lock(table_lock);
    auto slot = *reinterpret_cast<void***>(object) + index;
    if (*slot == reinterpret_cast<void*>(replacement)) return true;
    auto current = reinterpret_cast<Fn>(*slot);
    if (original && current != original) return false;
    original = current;
    return replace_slot(slot, reinterpret_cast<void*>(replacement));
}

HRESULT WINAPI resize(IDirect3DDevice9* device, D3DPRESENT_PARAMETERS* params) {
    if (!params) return reset(device, params);
    D3DDEVICE_CREATION_PARAMETERS owner{};
    if (FAILED(device->GetCreationParameters(&owner)) ||
        (params->hDeviceWindow ? params->hDeviceWindow : owner.hFocusWindow) != window)
        return reset(device, params);
    auto saved = *params;
    prepare(window, *params);
    auto hr = reset(device, params);
    if (FAILED(hr)) *params = saved;
    return hr;
}

HRESULT WINAPI create(IDirect3D9* api, UINT adapter, D3DDEVTYPE type, HWND focus, DWORD flags,
                      D3DPRESENT_PARAMETERS* params, IDirect3DDevice9** output) {
    HWND hwnd = params && params->hDeviceWindow ? params->hDeviceWindow : focus;
    if (!params || !IsWindow(hwnd) || GetAncestor(hwnd, GA_ROOT) != hwnd ||
        (IsWindow(window) && window != hwnd) || type != D3DDEVTYPE_HAL)
        return create_device(api, adapter, type, focus, flags, params, output);
    auto saved = *params;
    auto style = GetWindowLongW(hwnd, GWL_STYLE);
    auto ex = GetWindowLongW(hwnd, GWL_EXSTYLE);
    RECT rect{};
    GetWindowRect(hwnd, &rect);
    prepare(hwnd, *params);
    auto hr = create_device(api, adapter, type, focus, flags, params, output);
    if (FAILED(hr)) {
        ECHELON_WARN("Window override failed (0x%lx), retrying original settings", hr);
        SetWindowLongW(hwnd, GWL_STYLE, style);
        SetWindowLongW(hwnd, GWL_EXSTYLE, ex);
        SetWindowPos(hwnd, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                     SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE);
        *params = saved;
        return create_device(api, adapter, type, focus, flags, params, output);
    }
    window = hwnd;
    if (!intercept(*output, 16, resize, reset)) ECHELON_WARN("Could not hook D3D9 Reset");
    ECHELON_INFO("D3D9 window %ux%u, borderless=%d", params->BackBufferWidth,
                 params->BackBufferHeight, borderless);
    return hr;
}

IDirect3D9* WINAPI factory(UINT sdk) {
    auto api = Direct3DCreate9(sdk);
    if (api && !intercept(api, 16, create, create_device))
        ECHELON_WARN("Could not hook D3D9 CreateDevice");
    return api;
}
}

void install(const Config& cfg) {
    monitor = cfg.monitor;
    use_game_resolution = configure_defaults(cfg, display_for(nullptr));
    if (!cfg.borderless_window && !cfg.width) return;
    width = cfg.width;
    height = cfg.height;
    borderless = cfg.borderless_window;
    if (!hook("d3d9.dll", "Direct3DCreate9", factory)) ECHELON_WARN("D3D9 factory unavailable");
}
}
