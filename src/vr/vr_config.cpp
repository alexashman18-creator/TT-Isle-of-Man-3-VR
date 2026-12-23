// SPDX-License-Identifier: MIT
#include <cctype>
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
    ";   F8  = Open/Close In-Game VR Settings Menu (or click L3+R3 on Quest controllers)\n"
    ";   F10 = Recenter VR view & calibrate lean/handlebar neutral pose\n"
    ";   F11 = Temporary stereo/cinema override; press again to resume auto switching\n"
    ";        (the override also ends at the next menu/riding state change)\n"
    ";   F9  = Disabled by default (projection override always on in stereo)\n"
    "\n"
    "[VR]\n"
    "Enabled=1\n"
    "; 0 = AFR (Alternate-Frame Rendering)\n"
    "RenderMode=0\n"
    "; 1 = Boot in 2D Cinema Quad and auto-switch to Stereo 3D VR when riding (no hotkey faff)\n"
    "; Menu detection signal: level (loaded level is a menu level), hfsm (game-flow state), or both\n"
    "AutoSwitchSignal=level\n"
    "AutoSwitchVrMode=1\n"
    "; World scale multiplier for head movement (1.0 = 1:1 metres)\n"
    "WorldScale=1.00\n"
    "; Stereo 3D depth multiplier on eye separation (1.0 = real IPD, 1.25 = richer 3D depth)\n"
    "IPDScale=1.25\n"
    "; 0.0 = use headset OpenXR IPD; >0 = override IPD in metres (e.g. 0.064)\n"
    "IPD_Override=0.0\n"
    "; FOV/zoom multiplier (1.00 = 1:1 OpenXR FOV; >1.00 = wider view, <1.00 = narrower)\n"
    "FovMultiplier=1.00\n"
    "; Seat / eye position offsets in metres relative to bike camera\n"
    "; Negative SeatOffsetForward moves you back away from the windscreen (e.g. -0.08 = 8cm back)\n"
    "SeatOffsetForward=-0.08\n"
    "SeatOffsetUp=0.00\n"
    "SeatOffsetRight=0.00\n"
    "; 1 = replace game projection matrix with OpenXR per-eye asymmetric FOV\n"
    "OverrideProjection=1\n"
    "; 1 = carry rider helmet shell with head pose to prevent clipping\n"
    "CarryHelmet=1\n"
    "; 1 = force SyncInterval=0 on desktop Present while VR is active\n"
    "DisableGameVSync=1\n"
    "; 1 = render TT3 natively at OpenXR per-eye resolution (Borderless/Windowed mode)\n"
    "ForceVrResolution=1\n"
    "; Multiplier on headset recommended per-eye resolution (1.0 = 1:1 native, e.g. 2688x2880)\n"
    "RenderScale=0.75\n"
    "RenderWidth=0\n"
    "RenderHeight=0\n"
    "; 1 = single-pass AFR-safe FXAA in the VR blit shader\n"
    "FXAA=1\n"
    "; AMD FidelityFX CAS contrast-adaptive sharpening strength (0.0 = off, 0.5-0.8 = crisp VR)\n"
    "Sharpen=0.60\n"
    "MenuToggleKeyVK=0x77\n"
    "RecenterKeyVK=0x79\n"
    "TrackingToggleKeyVK=0x7A\n"
    "ProjectionToggleKeyVK=0x78\n"
    "LogIntervalMs=2000\n"
    "\n"
    "[Controller]\n"
    "; 1 = Emulate XInput gamepad from Quest 3 OpenXR Touch controllers (no extra drivers)\n"
    "Enabled=1\n"
    "; XInput player slot (0 = Player 1)\n"
    "Slot=0\n"
    "; 0 = Merge with real Xbox pad on Slot 0; 1 = Replace Slot 0 while Touch active (avoids VD gamepad double-input)\n"
    "OverrideRealPad=0\n"
    "StickDeadzone=0.08\n"
    "TriggerDeadzone=0.05\n"
    "GripThreshold=0.55\n"
    "; Rumble intensity forwarded from XInputSetState to Quest 3 haptics (0.0 = off, 1.0 = full)\n"
    "HapticsIntensity=0.80\n"
    "; Button mappings: A, B, X, Y, LB, RB, START, BACK, L3, R3, DPAD_UP, DPAD_DOWN, DPAD_LEFT, DPAD_RIGHT, NONE\n"
    "MapA=A\n"
    "MapB=B\n"
    "MapX=X\n"
    "MapY=Y\n"
    "MapLeftGrip=LB\n"
    "MapRightGrip=RB\n"
    "MapMenu=START\n"
    "MapLeftStickClick=BACK\n"
    "MapRightStickClick=R3\n"
    "\n"
    "[Steering]\n"
    "; Optional immersive steering modes (both default OFF; toggleable in the F8/L3+R3 VR menu)\n"
    "LeanToTurn=0\n"
    "LeanDeadzoneDeg=4.0\n"
    "LeanSensitivity=1.00\n"
    "LeanLateralWeight=0.50\n"
    "HandlebarMode=0\n"
    "HandlebarDeadzoneDeg=2.0\n"
    "HandlebarRangeDeg=30.0\n"
    "HandlebarTwistThrottle=0\n"
    "HandlebarTwistRangeDeg=45.0\n"
    "; 0 = Blend immersive steering with left stick; 1 = Override left stick when active\n"
    "OverrideStick=0\n";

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

std::string ReadStr(const wchar_t* sec, const wchar_t* key, const char* def, const wchar_t* path) {
    wchar_t buf[64]{};
    GetPrivateProfileStringW(sec, key, L"", buf, 64, path);
    if (buf[0] == L'\0') return def;
    std::string out;
    for (int i = 0; buf[i] != L'\0' && i < 63; ++i) {
        if (buf[i] >= 32 && buf[i] < 127) out.push_back(static_cast<char>(buf[i]));
    }
    return out.empty() ? std::string(def) : out;
}

void WriteFloat(const wchar_t* sec, const wchar_t* key, float val, const wchar_t* path) {
    wchar_t buf[64]{};
    std::swprintf(buf, 64, L"%.2f", static_cast<double>(val));
    WritePrivateProfileStringW(sec, key, buf, path);
}

void WriteInt(const wchar_t* sec, const wchar_t* key, int val, const wchar_t* path) {
    wchar_t buf[64]{};
    std::swprintf(buf, 64, L"%d", val);
    WritePrivateProfileStringW(sec, key, buf, path);
}

}  // namespace

VrConfig LoadOrCreateVrConfig(const std::wstring& ini_path) {
    const DWORD attrs = GetFileAttributesW(ini_path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        FILE* f = _wfopen(ini_path.c_str(), L"wb");
        if (f) {
            std::fwrite(kDefaultVrIni, 1, std::char_traits<char>::length(kDefaultVrIni), f);
            std::fclose(f);
        }
    }

    const wchar_t* p = ini_path.c_str();
    VrConfig c{};
    c.enabled = ReadIntHexOrDec(L"VR", L"Enabled", 1, p) != 0;
    c.render_mode = ReadIntHexOrDec(L"VR", L"RenderMode", 0, p);
    c.auto_switch_vr = ReadIntHexOrDec(L"VR", L"AutoSwitchVrMode", 1, p) != 0;
    c.world_scale = std::clamp(ReadFloat(L"VR", L"WorldScale", 1.0f, p), 0.1f, 5.0f);
    c.ipd_scale = std::clamp(ReadFloat(L"VR", L"IPDScale", 1.25f, p), 0.2f, 3.0f);
    c.ipd_override = std::clamp(ReadFloat(L"VR", L"IPD_Override", 0.0f, p), 0.0f, 0.20f);
    c.fov_multiplier = std::clamp(ReadFloat(L"VR", L"FovMultiplier", 1.0f, p), 0.65f, 1.35f);
    c.seat_offset_forward = std::clamp(ReadFloat(L"VR", L"SeatOffsetForward", -0.08f, p), -0.60f, 0.60f);
    c.seat_offset_up = std::clamp(ReadFloat(L"VR", L"SeatOffsetUp", 0.0f, p), -0.40f, 0.40f);
    c.seat_offset_right = std::clamp(ReadFloat(L"VR", L"SeatOffsetRight", 0.0f, p), -0.40f, 0.40f);
    c.override_projection = ReadIntHexOrDec(L"VR", L"OverrideProjection", 1, p) != 0;
    c.allow_projection_toggle = ReadIntHexOrDec(L"VR", L"AllowProjectionToggle", 0, p) != 0;
    c.auto_switch_menu_blocks_vr = ReadIntHexOrDec(L"VR", L"AutoSwitchMenuBlocksVr", 0, p) != 0;
    {
        std::string sig = ReadStr(L"VR", L"AutoSwitchSignal", "level", p);
        for (auto& ch : sig) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        c.auto_switch_signal = (sig == "hfsm") ? 1 : (sig == "both") ? 2 : 0;
        // Append the new key to an existing ini without touching any other value.
        wchar_t probe[8]{};
        GetPrivateProfileStringW(L"VR", L"AutoSwitchSignal", L"", probe, 8, p);
        if (probe[0] == L'\0') WritePrivateProfileStringW(L"VR", L"AutoSwitchSignal", L"level", p);
    }
    c.carry_helmet = ReadIntHexOrDec(L"VR", L"CarryHelmet", 1, p) != 0;
    c.disable_game_vsync = ReadIntHexOrDec(L"VR", L"DisableGameVSync", 1, p) != 0;

    c.force_vr_resolution = ReadIntHexOrDec(L"VR", L"ForceVrResolution", 1, p) != 0;
    c.render_scale = std::clamp(ReadFloat(L"VR", L"RenderScale", 0.75f, p), 0.5f, 1.5f);
    c.render_width = std::clamp(ReadIntHexOrDec(L"VR", L"RenderWidth", 0, p), 0, 4096);
    c.render_height = std::clamp(ReadIntHexOrDec(L"VR", L"RenderHeight", 0, p), 0, 4096);
    c.fxaa_enabled = ReadIntHexOrDec(L"VR", L"FXAA", 1, p) != 0;
    c.sharpen_strength = std::clamp(ReadFloat(L"VR", L"Sharpen", 0.60f, p), 0.0f, 1.0f);

    c.menu_toggle_key_vk = ReadIntHexOrDec(L"VR", L"MenuToggleKeyVK", 0x77, p);
    c.recenter_key_vk = ReadIntHexOrDec(L"VR", L"RecenterKeyVK", 0x79, p);
    c.tracking_toggle_key_vk = ReadIntHexOrDec(L"VR", L"TrackingToggleKeyVK", 0x7A, p);
    c.projection_toggle_key_vk = ReadIntHexOrDec(L"VR", L"ProjectionToggleKeyVK", 0x78, p);
    const int log_ms = ReadIntHexOrDec(L"VR", L"LogIntervalMs", 2000, p);
    c.log_interval_ms = static_cast<unsigned int>(std::clamp(log_ms, 250, 60000));

    c.controller_enabled = ReadIntHexOrDec(L"Controller", L"Enabled", 1, p) != 0;
    c.controller_slot = std::clamp(ReadIntHexOrDec(L"Controller", L"Slot", 0, p), 0, 3);
    c.controller_override_real_pad = ReadIntHexOrDec(L"Controller", L"OverrideRealPad", 0, p) != 0;
    c.stick_deadzone = std::clamp(ReadFloat(L"Controller", L"StickDeadzone", 0.08f, p), 0.0f, 0.5f);
    c.trigger_deadzone = std::clamp(ReadFloat(L"Controller", L"TriggerDeadzone", 0.05f, p), 0.0f, 0.5f);
    c.grip_threshold = std::clamp(ReadFloat(L"Controller", L"GripThreshold", 0.55f, p), 0.1f, 0.95f);
    c.haptics_intensity = std::clamp(ReadFloat(L"Controller", L"HapticsIntensity", 0.80f, p), 0.0f, 1.0f);

    c.map_a = ReadStr(L"Controller", L"MapA", "A", p);
    c.map_b = ReadStr(L"Controller", L"MapB", "B", p);
    c.map_x = ReadStr(L"Controller", L"MapX", "X", p);
    c.map_y = ReadStr(L"Controller", L"MapY", "Y", p);
    c.map_left_grip = ReadStr(L"Controller", L"MapLeftGrip", "LB", p);
    c.map_right_grip = ReadStr(L"Controller", L"MapRightGrip", "RB", p);
    c.map_menu = ReadStr(L"Controller", L"MapMenu", "START", p);
    c.map_left_stick_click = ReadStr(L"Controller", L"MapLeftStickClick", "BACK", p);
    c.map_right_stick_click = ReadStr(L"Controller", L"MapRightStickClick", "R3", p);

    c.lean_to_turn_enabled = ReadIntHexOrDec(L"Steering", L"LeanToTurn", 0, p) != 0;
    c.lean_deadzone_deg = std::clamp(ReadFloat(L"Steering", L"LeanDeadzoneDeg", 4.0f, p), 0.0f, 20.0f);
    c.lean_sensitivity = std::clamp(ReadFloat(L"Steering", L"LeanSensitivity", 1.0f, p), 0.2f, 3.0f);
    c.lean_lateral_weight = std::clamp(ReadFloat(L"Steering", L"LeanLateralWeight", 0.50f, p), 0.0f, 2.0f);

    c.handlebar_mode_enabled = ReadIntHexOrDec(L"Steering", L"HandlebarMode", 0, p) != 0;
    c.handlebar_deadzone_deg = std::clamp(ReadFloat(L"Steering", L"HandlebarDeadzoneDeg", 2.0f, p), 0.0f, 15.0f);
    c.handlebar_range_deg = std::clamp(ReadFloat(L"Steering", L"HandlebarRangeDeg", 30.0f, p), 10.0f, 75.0f);
    c.handlebar_twist_throttle = ReadIntHexOrDec(L"Steering", L"HandlebarTwistThrottle", 0, p) != 0;
    c.handlebar_twist_range_deg = std::clamp(ReadFloat(L"Steering", L"HandlebarTwistRangeDeg", 45.0f, p), 15.0f, 90.0f);
    c.steering_override_stick = ReadIntHexOrDec(L"Steering", L"OverrideStick", 0, p) != 0;

    return c;
}

bool SaveVrConfig(const std::wstring& ini_path, const VrConfig& c) {
    const wchar_t* p = ini_path.c_str();
    WriteInt(L"VR", L"AutoSwitchVrMode", c.auto_switch_vr ? 1 : 0, p);
    WriteFloat(L"VR", L"WorldScale", c.world_scale, p);
    WriteFloat(L"VR", L"IPDScale", c.ipd_scale, p);
    WriteFloat(L"VR", L"FovMultiplier", c.fov_multiplier, p);
    WriteFloat(L"VR", L"SeatOffsetForward", c.seat_offset_forward, p);
    WriteFloat(L"VR", L"SeatOffsetUp", c.seat_offset_up, p);
    WriteFloat(L"VR", L"SeatOffsetRight", c.seat_offset_right, p);
    WriteInt(L"VR", L"FXAA", c.fxaa_enabled ? 1 : 0, p);
    WriteFloat(L"VR", L"Sharpen", c.sharpen_strength, p);
    WriteFloat(L"VR", L"RenderScale", c.render_scale, p);

    WriteInt(L"Controller", L"Enabled", c.controller_enabled ? 1 : 0, p);
    WriteInt(L"Controller", L"OverrideRealPad", c.controller_override_real_pad ? 1 : 0, p);
    WriteFloat(L"Controller", L"HapticsIntensity", c.haptics_intensity, p);

    WriteInt(L"Steering", L"LeanToTurn", c.lean_to_turn_enabled ? 1 : 0, p);
    WriteFloat(L"Steering", L"LeanSensitivity", c.lean_sensitivity, p);
    WriteInt(L"Steering", L"HandlebarMode", c.handlebar_mode_enabled ? 1 : 0, p);
    WriteInt(L"Steering", L"HandlebarTwistThrottle", c.handlebar_twist_throttle ? 1 : 0, p);
    WriteInt(L"Steering", L"OverrideStick", c.steering_override_stick ? 1 : 0, p);
    return true;
}

}  // namespace tt3_vr
