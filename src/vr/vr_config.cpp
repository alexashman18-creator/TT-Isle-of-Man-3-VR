// SPDX-License-Identifier: MIT
#include "vr/vr_config.h"

#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace tt3_vr {

namespace {
constexpr const char* kDefaultVrIni =
    "; TT3 VR — Native OpenXR + DX11 VR Mod (TT3VR.asi)\n"
    "; Hotkeys in-game:\n"
    ";   F10 = Recenter VR view (zeros head position and yaw)\n"
    ";   F11 = Toggle VR camera tracking ON/OFF\n"
    ";   F9  = Toggle OpenXR asymmetric eye projection ON/OFF\n"
    "; All three hotkeys are configurable below (Windows virtual-key codes).\n"
    "\n"
    "[VR]\n"
    "Enabled=1\n"
    "; 0 = AFR (Alternate-Frame Rendering)\n"
    "RenderMode=0\n"
    "; World scale multiplier (1.0 = 1:1 metres)\n"
    "WorldScale=1.0\n"
    "; 0.0 = use headset OpenXR IPD; >0 = override IPD in metres (e.g. 0.064)\n"
    "IPD_Override=0.0\n"
    "; 1 = replace game projection matrix with OpenXR per-eye asymmetric FOV\n"
    "OverrideProjection=1\n"
    "; 1 = carry rider helmet shell with head pose to prevent clipping\n"
    "CarryHelmet=1\n"
    "; 1 = force SyncInterval=0 on desktop Present while VR is active\n"
    "DisableGameVSync=1\n"
    "; 1 = render TT3 natively at OpenXR per-eye resolution (Borderless/Windowed mode)\n"
    "ForceVrResolution=1\n"
    "; Multiplier on headset recommended per-eye resolution (1.0 = 1:1 native, e.g. 2688x2880; 0.85 for higher FPS; 1.15 for supersampling)\n"
    "RenderScale=1.0\n"
    "; Optional explicit render width/height in pixels (0 = auto from OpenXR recommended size * RenderScale)\n"
    "RenderWidth=0\n"
    "RenderHeight=0\n"
    "; 1 = single-pass AFR-safe FXAA in the VR blit shader (0 = off; set 0 if using in-game FXAA)\n"
    "FXAA=1\n"
    "; AMD FidelityFX CAS contrast-adaptive sharpening strength (0.0 = off, 0.5-0.8 = crisp VR)\n"
    "Sharpen=0.60\n"
    "; Virtual-Key code for recenter (0x79 = F10, 0x24 = Home)\n"
    "RecenterKeyVK=0x79\n"
    "; Virtual-Key code for VR camera tracking toggle (0x7A = F11)\n"
    "TrackingToggleKeyVK=0x7A\n"
    "; Virtual-Key code for projection toggle (0x78 = F9; F12 = 0x7B clashes with Steam screenshots)\n"
    "ProjectionToggleKeyVK=0x78\n"
    "LogIntervalMs=2000\n";

float ReadFloat(const wchar_t* sec, const wchar_t* key, float def, const wchar_t* path) {
    wchar_t buf[64]{};
    GetPrivateProfileStringW(sec, key, L"", buf, 64, path);
    if (buf[0] == L'\0') return def;
    wchar_t* end = nullptr;
    const float v = std::wcstof(buf, &end);
    return (end != buf) ? v : def;
}

int ReadIntHexOrDec(const wchar_t* sec, const wchar_t* key, int def, const wchar_t* path) {
    wchar_t buf[64]{};
    GetPrivateProfileStringW(sec, key, L"", buf, 64, path);
    if (buf[0] == L'\0') return def;
    wchar_t* end = nullptr;
    const long v = std::wcstol(buf, &end, 0);
    return (end != buf) ? static_cast<int>(v) : def;
}
}  // namespace

VrConfig LoadOrCreateVrConfig(const std::wstring& ini_path) {
    if (GetFileAttributesW(ini_path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        FILE* f = _wfopen(ini_path.c_str(), L"w");
        if (f) {
            std::fputs(kDefaultVrIni, f);
            std::fclose(f);
        }
    }
    VrConfig c{};
    c.enabled = GetPrivateProfileIntW(L"VR", L"Enabled", 1, ini_path.c_str()) != 0;
    c.render_mode = GetPrivateProfileIntW(L"VR", L"RenderMode", 0, ini_path.c_str());
    c.world_scale = ReadFloat(L"VR", L"WorldScale", 1.0f, ini_path.c_str());
    c.ipd_override = ReadFloat(L"VR", L"IPD_Override", 0.0f, ini_path.c_str());
    c.override_projection = GetPrivateProfileIntW(L"VR", L"OverrideProjection", 1, ini_path.c_str()) != 0;
    c.carry_helmet = GetPrivateProfileIntW(L"VR", L"CarryHelmet", 1, ini_path.c_str()) != 0;
    c.disable_game_vsync = GetPrivateProfileIntW(L"VR", L"DisableGameVSync", 1, ini_path.c_str()) != 0;

    c.force_vr_resolution = GetPrivateProfileIntW(L"VR", L"ForceVrResolution", 1, ini_path.c_str()) != 0;
    c.render_scale = std::clamp(ReadFloat(L"VR", L"RenderScale", 1.0f, ini_path.c_str()), 0.50f, 1.50f);
    c.render_width = ReadIntHexOrDec(L"VR", L"RenderWidth", 0, ini_path.c_str());
    c.render_height = ReadIntHexOrDec(L"VR", L"RenderHeight", 0, ini_path.c_str());
    c.fxaa_enabled = GetPrivateProfileIntW(L"VR", L"FXAA", 1, ini_path.c_str()) != 0;
    c.sharpen_strength = std::clamp(ReadFloat(L"VR", L"Sharpen", 0.60f, ini_path.c_str()), 0.0f, 1.0f);

    c.recenter_key_vk = ReadIntHexOrDec(L"VR", L"RecenterKeyVK", 0x79, ini_path.c_str());
    c.tracking_toggle_key_vk = ReadIntHexOrDec(L"VR", L"TrackingToggleKeyVK", 0x7A, ini_path.c_str());
    c.projection_toggle_key_vk = ReadIntHexOrDec(L"VR", L"ProjectionToggleKeyVK", 0x78, ini_path.c_str());
    c.log_interval_ms = GetPrivateProfileIntW(L"VR", L"LogIntervalMs", 2000, ini_path.c_str());
    if (c.log_interval_ms < 250) c.log_interval_ms = 250;
    return c;
}

}  // namespace tt3_vr
