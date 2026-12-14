#pragma once
#include "core/config.hpp"
#include <windows.h>

namespace echelon::video {
struct Resolution {
    UINT width = 0, height = 0;
    bool valid() const { return width >= 320 && height >= 200 && width <= 16384 && height <= 16384; }
};

enum class Quality { unknown = -1, low, medium, high };

Resolution launch_resolution(const Config& cfg, const wchar_t* command, HMONITOR monitor);
Quality recommended_quality(UINT video_mb, Resolution size);
bool update_profile(const std::wstring& path, Resolution size, Quality quality);
bool configure_defaults(const Config& cfg, HMONITOR monitor);
}
