// SPDX-License-Identifier: MIT
#include "logging.h"

#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace tt3_vr {

namespace {
std::mutex g_mutex;
FILE* g_file = nullptr;
}

void Log::Open(const std::wstring& path) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file) {
        std::fclose(g_file);
        g_file = nullptr;
    }
    g_file = _wfopen(path.c_str(), L"w");
}

void Log::Line(const char* fmt, ...) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_file) return;

    SYSTEMTIME st{};
    GetLocalTime(&st);
    std::fprintf(g_file, "[%02u:%02u:%02u.%03u] ",
                 st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);

    va_list args;
    va_start(args, fmt);
    std::vfprintf(g_file, fmt, args);
    va_end(args);

    std::fputc('\n', g_file);
    std::fflush(g_file);
}

void Log::Close() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file) {
        std::fclose(g_file);
        g_file = nullptr;
    }
}

}  // namespace tt3_vr
