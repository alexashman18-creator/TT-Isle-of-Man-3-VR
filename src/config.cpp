// SPDX-License-Identifier: MIT
#include "config.h"

#include <windows.h>
#include <cstdio>
#include <cstdlib>

namespace tt3_vr {

namespace {
constexpr const char* kDefaultIni =
    "; TT3 VR Phase 1 Feasibility Test (TT3VRTest.asi)\n"
    "; Hotkeys in-game:\n"
    ";   F7 = Cycle static lateral eye offset: OFF -> LEFT -> RIGHT -> OFF\n"
    ";   F8 = Toggle Alternate-Frame Rendering (AFR: alternates Left/Right every frame)\n"
    ";   F9 = Cycle offset scale: 1.0x (real IPD) <-> 5.0x (exaggerated visibility test)\n"
    "\n"
    "[StereoTest]\n"
    "; Interpupillary distance in game units (metres). Half-IPD (+/- 0.032) is applied per eye.\n"
    "IPD_Meters=0.064\n"
    "; Multiplier for visibility testing (1.0 = realistic 64mm IPD; 5.0 = 320mm).\n"
    "EyeOffsetScale=1.0\n"
    "; Camera matrix and frame timing log interval in milliseconds.\n"
    "LogIntervalMs=500\n";

float ReadFloat(const wchar_t* section, const wchar_t* key, float def, const wchar_t* path) {
    wchar_t buf[64]{};
    GetPrivateProfileStringW(section, key, L"", buf, 64, path);
    if (buf[0] == L'\0') return def;
    wchar_t* end = nullptr;
    const float v = std::wcstof(buf, &end);
    return (end != buf) ? v : def;
}
}  // namespace

TestConfig LoadOrCreateConfig(const std::wstring& ini_path) {
    if (GetFileAttributesW(ini_path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        FILE* f = _wfopen(ini_path.c_str(), L"w");
        if (f) {
            std::fputs(kDefaultIni, f);
            std::fclose(f);
        }
    }
    TestConfig cfg{};
    cfg.ipd_meters = ReadFloat(L"StereoTest", L"IPD_Meters", 0.064f, ini_path.c_str());
    cfg.eye_offset_scale = ReadFloat(L"StereoTest", L"EyeOffsetScale", 1.0f, ini_path.c_str());
    cfg.log_interval_ms = GetPrivateProfileIntW(L"StereoTest", L"LogIntervalMs", 500, ini_path.c_str());
    if (cfg.log_interval_ms < 50) cfg.log_interval_ms = 50;
    return cfg;
}

}  // namespace tt3_vr
