#pragma once

#include <windows.h>
#include <cstdint>
#include <string>

namespace scconline {

enum class GameBuild {
    Unknown,
    Retail104,
    Ubi2015,
    Steam,
};

inline GameBuild detect_build() {
    auto base = reinterpret_cast<const unsigned char*>(GetModuleHandleW(nullptr));
    if (!base) return GameBuild::Unknown;
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return GameBuild::Unknown;
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return GameBuild::Unknown;
    const DWORD stamp = nt->FileHeader.TimeDateStamp;
    const DWORD size = nt->OptionalHeader.SizeOfImage;
    if (stamp == 0x4BF6EA5Eu && size == 0x1121000u) return GameBuild::Retail104;
    if (stamp == 0x55DC9376u && size == 0x1122000u) return GameBuild::Ubi2015;
    if (stamp == 0x4C097BE1u && size == 0x117A000u) return GameBuild::Steam;
    return GameBuild::Unknown;
}

inline const char* build_name(GameBuild build) {
    switch (build) {
    case GameBuild::Retail104: return "Retail 1.04";
    case GameBuild::Ubi2015: return "Ubisoft Connect 2015";
    case GameBuild::Steam: return "Steam";
    default: return "Unknown";
    }
}

inline const char* build_tag(GameBuild build) {
    switch (build) {
    case GameBuild::Retail104: return "retail";
    case GameBuild::Ubi2015: return "ubi2015";
    case GameBuild::Steam: return "steam";
    default: return "custom";
    }
}

inline std::string default_nohub_game(GameBuild build) {
    return std::string("scc-online-") + build_tag(build) + "-ech2";
}

} // namespace scconline
