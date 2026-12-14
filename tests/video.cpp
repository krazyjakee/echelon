#include "video/defaults.hpp"
#include <cstdio>
#include <fstream>

using namespace echelon::video;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "video.cpp:%d: %s\n", \
    __LINE__, #x); ExitProcess(1); } } while (false)

void test_defaults() {
    echelon::Config cfg;
    auto monitor = MonitorFromPoint({}, MONITOR_DEFAULTTOPRIMARY);
    auto size = launch_resolution(cfg, L"game", monitor);
    CHECK(size.width == UINT(GetSystemMetrics(SM_CXSCREEN)));
    CHECK(size.height == UINT(GetSystemMetrics(SM_CYSCREEN)));
    cfg.width = 1920;
    cfg.height = 1080;
    size = launch_resolution(cfg, L"\"test game\" -resolution=2560x1440 -window", monitor);
    CHECK(size.width == 2560 && size.height == 1440);
    CHECK(recommended_quality(4095, size) == Quality::high);
    CHECK(recommended_quality(1024, size) == Quality::medium);
    CHECK(recommended_quality(256, size) == Quality::low);
    CHECK(recommended_quality(0, size) == Quality::unknown);
    for (auto command : {L"game", L"game -resolution=2560", L"game -resolution=0x600",
                         L"game -resolution=800x600oops", L"game -resolution=99999x1440",
                         L"game -resolution=800xx600"}) {
        size = launch_resolution(cfg, command, monitor);
        CHECK(size.width == 1920 && size.height == 1080);
    }

    // Work only on a local fixture in the integration driver's temp directory.
    const wchar_t* path = L".\\video-test.ini";
    std::ofstream("video-test.ini") << "[Engine.Display]\nMaxFPS=120\n";
    CHECK(update_profile(path, {2560, 1440}, Quality::high));
    CHECK(GetPrivateProfileIntW(L"DefaultVideoOptions", L"FullscreenViewportX", 0, path) == 2560);
    CHECK(GetPrivateProfileIntW(L"DefaultVideoOptions", L"FullscreenViewportY", 0, path) == 1440);
    CHECK(GetPrivateProfileIntW(L"Engine.Display", L"MaxFPS", 0, path) == 120);
    path = L".\\video-profiles.ini";
    std::ofstream("video-profiles.ini") <<
        "[Engine.Display]\nMaxFPS=120\n"
        "[DefaultVideoOptions]\nFullscreenViewportX=800\nFullscreenViewportY=600\n"
        "VisualQuality=3\nShadowQuality=2\n"
        "[UserVideoOptions.first]\nFullscreenViewportX=800\nFullscreenViewportY=600\n"
        "VisualQuality=3\nShadowQuality=2\nUseVSync=True\n"
        "[UserVideoOptions.second]\nFullscreenViewportX=1024\nFullscreenViewportY=600\n"
        "VisualQuality=3\nWindowedViewportX=1000\nWindowedViewportY=700\n"
        "[UserVideoOptions.third]\nVisualQuality=3\nShadowQuality=0\n"
        "[UserVideoOptions.custom]\nVisualQuality=3\nMultiSampleType=4\n";
    const auto defaults = L"DefaultVideoOptions";
    const auto first = L"UserVideoOptions.first";
    const auto second = L"UserVideoOptions.second";
    const auto third = L"UserVideoOptions.third";
    auto get = [&](const wchar_t* section, const wchar_t* key) {
        return GetPrivateProfileIntW(section, key, -1, path);
    };
    auto check_size = [&](const wchar_t* section, UINT x, UINT y) {
        CHECK(get(section, L"FullscreenViewportX") == x);
        CHECK(get(section, L"FullscreenViewportY") == y);
    };
    CHECK(update_profile(path, {2560, 1440}, Quality::high));
    for (auto section : {defaults, first, third}) check_size(section, 2560, 1440);
    check_size(second, 1024, 600);
    CHECK(get(second, L"WindowedViewportX") == 1000 && get(second, L"WindowedViewportY") == 700);
    CHECK(get(second, L"VisualQuality") == 2 && get(first, L"ShadowQuality") == 2);
    CHECK(get(third, L"VisualQuality") == 3 && get(third, L"ShadowQuality") == 0);
    CHECK(get(L"UserVideoOptions.custom", L"VisualQuality") == 3);
    CHECK(get(L"UserVideoOptions.custom", L"MultiSampleType") == 4);
    CHECK(get(L"Engine.Display", L"MaxFPS") == 120);
    wchar_t vsync[16]{};
    GetPrivateProfileStringW(first, L"UseVSync", nullptr, vsync, 16, path);
    CHECK(!wcscmp(vsync, L"True"));

    // Simulate the game's Reset to Defaults copying the current pair.
    CHECK(WritePrivateProfileStringW(second, L"FullscreenViewportX", L"2560", path));
    CHECK(WritePrivateProfileStringW(second, L"FullscreenViewportY", L"1440", path));
    CHECK(update_profile(path, {1920, 1080}, Quality::unknown));
    check_size(second, 1920, 1080);
    CHECK(get(first, L"VisualQuality") == 2);
    CHECK(update_profile(path, {}, Quality::medium));
    check_size(first, 1920, 1080);
    CHECK(get(first, L"ShadowQuality") == 1);
    CHECK(get(third, L"ShadowQuality") == 0);
}
