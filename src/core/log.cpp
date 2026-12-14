#include "core/log.hpp"

#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>

namespace echelon::log {

namespace {
std::mutex g_mutex;
FILE* g_file = nullptr;
bool g_enabled = false;
} // namespace

void init(const std::string& base, bool enabled) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_enabled = enabled;
    if (!g_enabled) {
        return;
    }
    if (g_file) {
        std::fclose(g_file);
        g_file = nullptr;
    }
    for (int n = 1; n <= 16 && !g_file; ++n) {
        const auto path = base + (n > 1 ? "." + std::to_string(n) : std::string()) + ".log";
        HANDLE handle = CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                    CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            if (GetLastError() == ERROR_SHARING_VIOLATION) continue;
            break;
        }
        int fd = _open_osfhandle(reinterpret_cast<intptr_t>(handle), _O_WRONLY | _O_TEXT);
        if (fd == -1) {
            CloseHandle(handle);
            break;
        }
        g_file = _fdopen(fd, "w");
        if (!g_file) _close(fd);
    }
    if (g_file) {
        std::setvbuf(g_file, nullptr, _IOLBF, 0);
    }
}

void shutdown() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file) {
        std::fclose(g_file);
        g_file = nullptr;
    }
    g_enabled = false;
}

void write(const char* level, const char* fmt, ...) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_enabled || !g_file) {
        return;
    }

    SYSTEMTIME st{};
    GetLocalTime(&st);
    std::fprintf(g_file, "[%02u:%02u:%02u.%03u] [%s] ",
                 st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, level);

    va_list args;
    va_start(args, fmt);
    std::vfprintf(g_file, fmt, args);
    va_end(args);

    std::fputc('\n', g_file);
    std::fflush(g_file);
}

} // namespace echelon::log
