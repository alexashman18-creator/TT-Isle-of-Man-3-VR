// SPDX-License-Identifier: MIT
#include "vr/vr_config.h"

#include <windows.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cwchar>
#include <string>

namespace tt3_vr {

namespace {

constexpr const char* kDefaultVrIni =
    "; TT3 VR — Native OpenXR + DX11 VR Mod (TT3VR.asi)\r\n"
    "; Recommended Virtual Desktop refresh rate: 72 Hz (locked 72 FPS at 100% native resolution)\r\n"
    "; Recommended in-game camera: Helmet View (short-click L3 to cycle camera, hold L3 for Map)\r\n"
    "; Hotkeys in-game:\r\n"
    ";   F8  (or L3+R3 on Quest 3) = Toggle In-Game VR Settings Menu\r\n"
    ";   F10 = Recenter VR view & calibrate riding posture\r\n"
    ";   F11 = Temporary override between 2D Cinema Quad and Stereo 3D VR\r\n"
    "\r\n"
    "[VR]\r\n"
    "; 1 = VR mod on, 0 = mod does nothing (flat game)\r\n"
    "Enabled=1\r\n"
    "; Headset refresh rate you use in Virtual Desktop (72 recommended; 80 or 90 need a lower RenderScale)\r\n"
    "TargetRefreshHz=72\r\n"
    "; dual = both eyes rendered every frame (recommended); afr = alternate eyes per frame\r\n"
    "StereoMode=dual\r\n"
    "; 1 = boot in the flat 2D cinema screen and switch to stereo VR when riding starts\r\n"
    "AutoSwitchVrMode=1\r\n"
    "; 1 = an open game menu counts as not riding, so auto-switch shows the flat screen\r\n"
    "AutoSwitchMenuBlocksVr=1\r\n"
    "; How riding is detected: both (default), hfsm or level\r\n"
    "AutoSwitchSignal=both\r\n"
    "; Cockpit and world scale in first person (0.40 default; smaller = bigger world)\r\n"
    "WorldScale=0.40\r\n"
    "; Stereo depth multiplier in first person (1.0 = natural, default 2.00)\r\n"
    "IPDScale=2.00\r\n"
    "; Eye separation in metres to use instead of the headset IPD (0 = use headset)\r\n"
    "IPD_Override=0.0\r\n"
    "; VR field of view multiplier (1.00 = headset FOV)\r\n"
    "FovMultiplier=0.98\r\n"
    "; Move the rider camera forward (+) or back (-) in metres\r\n"
    "SeatOffsetForward=-0.06\r\n"
    "; Move the rider camera up (+) or down (-) in metres\r\n"
    "SeatOffsetUp=0.00\r\n"
    "; Move the rider camera right (+) or left (-) in metres\r\n"
    "SeatOffsetRight=0.00\r\n"
    "; 1 = use the headset's per-eye projection (needed for correct stereo)\r\n"
    "OverrideProjection=1\r\n"
    "; 1 = allow F9 to turn the per-eye projection off (debug only)\r\n"
    "AllowProjectionToggle=0\r\n"
    "; 1 = helmet follows your head in helmet view\r\n"
    "CarryHelmet=1\r\n"
    "; 1 = turn off the game's VSync so VR pacing controls frame timing\r\n"
    "DisableGameVSync=1\r\n"
    "; 1 = render at the headset's per-eye resolution\r\n"
    "ForceVrResolution=1\r\n"
    "; vr = keep the VR render size in menus (no resize); desktop = desktop size in menus\r\n"
    "CinemaResolution=vr\r\n"
    "; aspect = keep 16:9 shape on the cinema screen; stretch = fill it\r\n"
    "CinemaFit=aspect\r\n"
    "; Multiplier on per-eye resolution (1.00 = native; 0.95 = launcher Performance option)\r\n"
    "RenderScale=1.00\r\n"
    "; Explicit render width in pixels (0 = auto from headset size x RenderScale)\r\n"
    "RenderWidth=0\r\n"
    "; Explicit render height in pixels (0 = auto from headset size x RenderScale)\r\n"
    "RenderHeight=0\r\n"
    "; 1 = extra edge smoothing in the mod's VR blit (0 = off; game FXAA is set by GameAntiAliasing)\r\n"
    "FXAA=0\r\n"
    "; Mod CAS sharpening strength (0.0 = off, 0.20-0.30 recommended)\r\n"
    "Sharpen=0.25\r\n"
"; Game anti-aliasing the mod applies: Off, FXAA, TAA or FXAA_TAA\r\n"
"GameAntiAliasing=FXAA\r\n"
    "; 0 = reapply AA directly (default); 1 = old method that switches AA off and back on (use if startup looks blurry)\r\n"
    "GameAaBounce=0\r\n"
    "; Key to open the VR settings menu (0x77 = F8; or click L3+R3)\r\n"
    "MenuToggleKeyVK=0x77\r\n"
    "; Key to recenter the VR view and calibrate posture (0x79 = F10)\r\n"
    "RecenterKeyVK=0x79\r\n"
    "; Key for a temporary switch between cinema screen and stereo VR (0x7A = F11)\r\n"
    "TrackingToggleKeyVK=0x7A\r\n"
    "; Key for the debug projection toggle (0x78 = F9; needs AllowProjectionToggle=1)\r\n"
    "ProjectionToggleKeyVK=0x78\r\n"
    "; Milliseconds between status lines in TT3VR.log\r\n"
    "LogIntervalMs=2000\r\n"
    "; 1 = extra diagnostic logging\r\n"
    "VerboseLog=0\r\n"
    "; 1 = the first-run controls tip has been shown\r\n"
    "FirstRunTipShown=0\r\n"
    "; 1 = show FPS and frame time in the headset\r\n"
    "ShowFpsOverlay=0\r\n"
    "\r\n"
    "[Controller]\r\n"
    "; 1 = VR mod on, 0 = mod does nothing (flat game)\r\n"
    "Enabled=1\r\n"
    "; Controller slot (0 = first controller)\r\n"
    "Slot=0\r\n"
    "; 1 = hide a physical Xbox pad while Touch controllers are active\r\n"
    "OverrideRealPad=0\r\n"
    "; Thumbstick deadzone (0.0-0.5)\r\n"
    "StickDeadzone=0.08\r\n"
    "; Trigger deadzone (0.0-0.5)\r\n"
    "TriggerDeadzone=0.05\r\n"
    "; Grip squeeze level that counts as a grab (0.0-1.0)\r\n"
    "GripThreshold=0.55\r\n"
    "; Master strength of controller rumble (0.0-1.0)\r\n"
    "HapticsIntensity=0.60\r\n"
    "; Xbox button sent by the A button\r\n"
    "MapA=A\r\n"
    "; Xbox button sent by the B button\r\n"
    "MapB=B\r\n"
    "; Xbox button sent by the X button\r\n"
    "MapX=X\r\n"
    "; Xbox button sent by the Y button\r\n"
    "MapY=Y\r\n"
    "; Xbox button sent by the left grip\r\n"
    "MapLeftGrip=LB\r\n"
    "; Xbox button sent by the right grip\r\n"
    "MapRightGrip=RB\r\n"
    "; Xbox button sent by the menu button\r\n"
    "MapMenu=START\r\n"
    "; Xbox button sent by clicking the left stick\r\n"
    "MapLeftStickClick=RB\r\n"
    "; Xbox button sent by clicking the right stick\r\n"
    "MapRightStickClick=R3\r\n"
    "\r\n"
    "[Steering]\r\n"
    "; 1 = steer by leaning your head into corners\r\n"
    "LeanToTurn=0\r\n"
    "; 1 = you set LeanToTurn yourself, so switching ARMS no longer changes it\r\n"
    "LeanToTurnManual=0\r\n"
    "; Head lean ignored below this angle (degrees)\r\n"
    "LeanDeadzoneDeg=1.5\r\n"
    "; Lean steering sensitivity multiplier\r\n"
    "LeanSensitivity=1.00\r\n"
    "; Head lean angle that gives full steering (degrees)\r\n"
    "LeanRangeDeg=18.0\r\n"
    "; Lean steering response curve (1.0 = linear)\r\n"
    "LeanCurve=1.15\r\n"
    "; How much sideways head movement adds to lean steering\r\n"
    "LeanLateralWeight=0.20\r\n"
    "; Lean steering smoothing time (seconds)\r\n"
    "LeanSmoothing=0.03\r\n"
    "; 1 = steer by turning the controllers like handlebars\r\n"
    "HandlebarMode=0\r\n"
    "; 1 = you set HandlebarMode yourself, so switching ARMS no longer changes it\r\n"
    "HandlebarModeManual=0\r\n"
    "; Controller bar turn ignored below this angle (degrees)\r\n"
    "HandlebarDeadzoneDeg=0.60\r\n"
    "; Controller bar turn that gives full steering (degrees)\r\n"
    "HandlebarRangeDeg=18.00\r\n"
    "; Handlebar steering response curve (1.0 = linear)\r\n"
    "HandlebarCurve=1.15\r\n"
    "; Handlebar steering smoothing time (seconds)\r\n"
    "HandlebarSmoothing=0.03\r\n"
    "; 1 = twist the right wrist back on the bar to accelerate (In-Game Tracked arms only)\r\n"
    "HandlebarTwistThrottle=0\r\n"
    "; Wrist twist angle that gives full throttle (degrees)\r\n"
    "HandlebarTwistRangeDeg=45.0\r\n"
    "; 0 = blend lean/handlebar steering with the left stick; 1 = immersive steering overrides the stick\r\n"
    "OverrideStick=0\r\n"
    "\r\n"
    "[Foveated]\r\n"
    "; 1 = lower render scale between rides to hold the target FPS (runtime only, never saved)\r\n"
    "AutoQuality=0\r\n"
    "\r\n"
    "[HUD]\r\n"
    "; HUD placement: dash, floating or game\r\n"
    "HudMode=dash\r\n"
    "; HUD distance from the eyes (metres)\r\n"
    "HudDistance=0.85\r\n"
    "; HUD size multiplier\r\n"
    "HudSize=0.80\r\n"
    "; HUD vertical offset (metres)\r\n"
    "HudHeight=-0.22\r\n"
    "\r\n"
    "[Hands]\r\n"
    "; 1 = show mod VR hands (legacy)\r\n"
    "HandsVisible=0\r\n"
    "; 1 = snap mod VR hands to the bars (legacy)\r\n"
    "HandsSnapToBars=0\r\n"
    "\r\n"
    "[Arms]\r\n"
    "; 1 = show mod VR arms (legacy)\r\n"
    "ArmsVisible=0\r\n"
    "; ingame = game rider arms on the bars (default); ingame_tracked = arms follow your controllers\r\n"
    "ArmMode=ingame\r\n"
    "; 1 = squeeze grip near the bars to hold them (In-Game Tracked arms)\r\n"
    "GrabBars=0\r\n"
    "; Distance from the grip within which a squeeze grabs the bar (metres)\r\n"
    "GrabRadius=0.22\r\n"
    "; Shoulder width used for arm IK (metres)\r\n"
    "ShoulderWidth=0.38\r\n"
    "; How far shoulders sit below the headset (metres)\r\n"
    "ShoulderDrop=0.22\r\n"
    "; How far shoulders sit behind the headset (metres)\r\n"
    "ShoulderBack=0.08\r\n"
    "; Arm length multiplier (set by CALIBRATE ARMS)\r\n"
    "ArmLengthScale=1.00\r\n"
    "; Left hand rotation offset pitch,yaw,roll (degrees)\r\n"
    "HandRotOffsetL=0.0,0.0,0.0\r\n"
    "; Right hand rotation offset pitch,yaw,roll (degrees)\r\n"
    "HandRotOffsetR=0.0,0.0,0.0\r\n"
    "; Steering sensitivity when both hands hold the bars\r\n"
    "GrabSteerSensitivity=1.05\r\n"
    "; Bar turn angle that gives full steering when holding the bars (degrees)\r\n"
    "GrabSteerRangeDeg=32.00\r\n"
    "; 1 = twist throttle while grabbing the bars\r\n"
    "GrabTwistThrottle=0\r\n"
    "; Button used for rear brake while grabbing (e.g. X)\r\n"
    "GrabRearBrake=X\r\n"
    "; hold = hold grip to stay on bars; toggle = squeeze to grab/release\r\n"
    "GrabGripMode=hold\r\n"
    "; 1 = small pulse when a hand is close enough to grab the bar\r\n"
    "GrabReadyHaptic=1\r\n"
    "; Strength of the grab-ready pulse (0.0-1.0)\r\n"
    "GrabReadyStrength=0.25\r\n"
    "; 1 = twist the left wrist to use the front brake while both hands hold the bars\r\n"
    "TwistBrake=0\r\n"
    "; Left wrist twist ignored below this angle (degrees)\r\n"
    "TwistBrakeDeadzoneDeg=6.00\r\n"
    "; Left wrist twist that gives full brake (degrees)\r\n"
    "TwistBrakeRangeDeg=25.00\r\n"
    "; Twist brake strength multiplier\r\n"
    "TwistBrakeStrength=1.00\r\n"
    "; Twist brake response curve (1.0 = linear)\r\n"
    "TwistBrakeCurve=1.00\r\n"
    "; 1 = also hide extra rider arm parts\r\n"
    "HideRiderArmsExtra=0\r\n"
    "; 1 = arm length was calibrated; the automatic estimate is not used\r\n"
    "ArmLengthCalibrated=0\r\n"
    "\r\n"
    "[Comfort]\r\n"
    "; 1 = lock the camera to the bike frame (0 = original camera)\r\n"
    "BikeSmoothing=1\r\n"
    "; Camera smoothing level for pitch/roll jitter\r\n"
    "CameraSmoothing=0\r\n"
    "; Counter bike lean toward the horizon (0.00 = natural lean)\r\n"
    "HorizonLock=0.00\r\n"
    "; Speed vignette strength (0.00 = off)\r\n"
    "VignetteStrength=0.00\r\n"
    "; Camera shake multiplier (1.00 = game default)\r\n"
    "CameraShakeScale=1.00\r\n"
    "\r\n"
    "[Haptics]\r\n"
    "; Engine rumble strength (0.0-1.0)\r\n"
    "EngineStrength=0.45\r\n"
    "; Kerb rumble strength (0.0-1.0)\r\n"
    "KerbStrength=0.80\r\n"
    "; Tyre slip rumble strength (0.0-1.0)\r\n"
    "SlipStrength=0.65\r\n"
    "; Landing impact rumble strength (0.0-1.0)\r\n"
    "LandingStrength=0.95\r\n";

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

void AppendIfMissing(const wchar_t* sec, const wchar_t* key, const wchar_t* def_val, const wchar_t* path) {
    wchar_t probe[16]{};
    GetPrivateProfileStringW(sec, key, L"", probe, 16, path);
    if (probe[0] == L'\0') {
        WritePrivateProfileStringW(sec, key, def_val, path);
    }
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
    {
        std::string sm = ReadStr(L"VR", L"StereoMode", "dual", p);
        for (auto& ch : sm) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        c.stereo_mode = (sm == "afr" || sm == "0") ? 0 : 1;
        AppendIfMissing(L"VR", L"StereoMode", L"dual", p);
    }
    c.auto_switch_vr = ReadIntHexOrDec(L"VR", L"AutoSwitchVrMode", 1, p) != 0;
    c.world_scale = std::clamp(ReadFloat(L"VR", L"WorldScale", 0.40f, p), 0.1f, 5.0f);
    c.ipd_scale = std::clamp(ReadFloat(L"VR", L"IPDScale", 2.00f, p), 0.2f, 3.0f);
    c.ipd_override = std::clamp(ReadFloat(L"VR", L"IPD_Override", 0.0f, p), 0.0f, 0.20f);
    c.fov_multiplier = std::clamp(ReadFloat(L"VR", L"FovMultiplier", 0.98f, p), 0.65f, 1.35f);
    c.seat_offset_forward = std::clamp(ReadFloat(L"VR", L"SeatOffsetForward", -0.06f, p), -0.60f, 0.60f);
    c.seat_offset_up = std::clamp(ReadFloat(L"VR", L"SeatOffsetUp", 0.0f, p), -0.40f, 0.40f);
    c.seat_offset_right = std::clamp(ReadFloat(L"VR", L"SeatOffsetRight", 0.0f, p), -0.40f, 0.40f);
    c.override_projection = ReadIntHexOrDec(L"VR", L"OverrideProjection", 1, p) != 0;
    c.allow_projection_toggle = ReadIntHexOrDec(L"VR", L"AllowProjectionToggle", 0, p) != 0;
    c.auto_switch_menu_blocks_vr = ReadIntHexOrDec(L"VR", L"AutoSwitchMenuBlocksVr", 1, p) != 0;
    AppendIfMissing(L"VR", L"AutoSwitchMenuBlocksVr", L"1", p);
    {
        std::string sig = ReadStr(L"VR", L"AutoSwitchSignal", "both", p);
        for (auto& ch : sig) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        c.auto_switch_signal = (sig == "hfsm") ? 1 : (sig == "level") ? 0 : 2;
        AppendIfMissing(L"VR", L"AutoSwitchSignal", L"both", p);
    }
    c.carry_helmet = ReadIntHexOrDec(L"VR", L"CarryHelmet", 1, p) != 0;
    c.disable_game_vsync = ReadIntHexOrDec(L"VR", L"DisableGameVSync", 1, p) != 0;

    c.force_vr_resolution = ReadIntHexOrDec(L"VR", L"ForceVrResolution", 1, p) != 0;
    {
        std::string cr = ReadStr(L"VR", L"CinemaResolution", "vr", p);
        for (auto& ch : cr) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        c.cinema_resolution = (cr == "desktop") ? 1 : 0;
        std::string cf = ReadStr(L"VR", L"CinemaFit", "aspect", p);
        for (auto& ch : cf) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        c.cinema_fit = (cf == "aspect") ? 1 : 0;
    }
    c.render_scale = std::clamp(ReadFloat(L"VR", L"RenderScale", 1.00f, p), 0.5f, 1.5f);
    c.render_width = std::clamp(ReadIntHexOrDec(L"VR", L"RenderWidth", 0, p), 0, 4096);
    c.render_height = std::clamp(ReadIntHexOrDec(L"VR", L"RenderHeight", 0, p), 0, 4096);
    c.fxaa_enabled = ReadIntHexOrDec(L"VR", L"FXAA", 0, p) != 0;
    c.sharpen_strength = std::clamp(ReadFloat(L"VR", L"Sharpen", 0.25f, p), 0.0f, 1.0f);
    {
        std::string gaa = ReadStr(L"VR", L"GameAntiAliasing", "FXAA", p);
        for (auto& ch : gaa) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (gaa == "off" || gaa == "0") c.game_anti_aliasing = 0;
        else if (gaa == "taa" || gaa == "2") c.game_anti_aliasing = 2;
        else if (gaa == "fxaa_taa" || gaa == "fxaa+taa" || gaa == "3") c.game_anti_aliasing = 3;
        else c.game_anti_aliasing = 1;
        AppendIfMissing(L"VR", L"GameAntiAliasing", L"FXAA", p);
        c.game_aa_bounce = ReadIntHexOrDec(L"VR", L"GameAaBounce", 0, p) != 0;
        AppendIfMissing(L"VR", L"GameAaBounce", L"0", p);
    }

    c.menu_toggle_key_vk = ReadIntHexOrDec(L"VR", L"MenuToggleKeyVK", 0x77, p);
    c.recenter_key_vk = ReadIntHexOrDec(L"VR", L"RecenterKeyVK", 0x79, p);
    c.tracking_toggle_key_vk = ReadIntHexOrDec(L"VR", L"TrackingToggleKeyVK", 0x7A, p);
    c.projection_toggle_key_vk = ReadIntHexOrDec(L"VR", L"ProjectionToggleKeyVK", 0x78, p);
    const int log_ms = ReadIntHexOrDec(L"VR", L"LogIntervalMs", 2000, p);
    c.log_interval_ms = static_cast<unsigned int>(std::clamp(log_ms, 250, 60000));
    c.verbose_log = ReadIntHexOrDec(L"VR", L"VerboseLog", 0, p) != 0;
    c.first_run_tip_shown = ReadIntHexOrDec(L"VR", L"FirstRunTipShown", 0, p) != 0;
    c.show_fps_overlay = ReadIntHexOrDec(L"VR", L"ShowFpsOverlay", 0, p) != 0;

    c.controller_enabled = ReadIntHexOrDec(L"Controller", L"Enabled", 1, p) != 0;
    c.controller_slot = std::clamp(ReadIntHexOrDec(L"Controller", L"Slot", 0, p), 0, 3);
    c.controller_override_real_pad = ReadIntHexOrDec(L"Controller", L"OverrideRealPad", 0, p) != 0;
    c.stick_deadzone = std::clamp(ReadFloat(L"Controller", L"StickDeadzone", 0.08f, p), 0.0f, 0.5f);
    c.trigger_deadzone = std::clamp(ReadFloat(L"Controller", L"TriggerDeadzone", 0.05f, p), 0.0f, 0.5f);
    c.grip_threshold = std::clamp(ReadFloat(L"Controller", L"GripThreshold", 0.55f, p), 0.1f, 0.95f);
    c.haptics_intensity = std::clamp(ReadFloat(L"Controller", L"HapticsIntensity", 0.60f, p), 0.0f, 1.0f);

    c.map_a = ReadStr(L"Controller", L"MapA", "A", p);
    c.map_b = ReadStr(L"Controller", L"MapB", "B", p);
    c.map_x = ReadStr(L"Controller", L"MapX", "X", p);
    c.map_y = ReadStr(L"Controller", L"MapY", "Y", p);
    c.map_left_grip = ReadStr(L"Controller", L"MapLeftGrip", "LB", p);
    c.map_right_grip = ReadStr(L"Controller", L"MapRightGrip", "RB", p);
    c.map_menu = ReadStr(L"Controller", L"MapMenu", "START", p);
    c.map_left_stick_click = ReadStr(L"Controller", L"MapLeftStickClick", "RB", p);
    c.map_right_stick_click = ReadStr(L"Controller", L"MapRightStickClick", "R3", p);

    c.lean_to_turn_enabled = ReadIntHexOrDec(L"Steering", L"LeanToTurn", 0, p) != 0;
    c.lean_to_turn_manual = ReadIntHexOrDec(L"Steering", L"LeanToTurnManual", 0, p) != 0;
    AppendIfMissing(L"Steering", L"LeanToTurnManual", L"0", p);
    c.lean_deadzone_deg = std::clamp(ReadFloat(L"Steering", L"LeanDeadzoneDeg", 1.5f, p), 0.0f, 20.0f);
    AppendIfMissing(L"Steering", L"LeanDeadzoneDeg", L"1.5", p);
    c.lean_sensitivity = std::clamp(ReadFloat(L"Steering", L"LeanSensitivity", 1.0f, p), 0.2f, 3.0f);
    c.lean_range_deg = std::clamp(ReadFloat(L"Steering", L"LeanRangeDeg", 18.0f, p), 5.0f, 45.0f);
    AppendIfMissing(L"Steering", L"LeanRangeDeg", L"18.0", p);
    c.lean_curve = std::clamp(ReadFloat(L"Steering", L"LeanCurve", 1.15f, p), 1.0f, 2.5f);
    AppendIfMissing(L"Steering", L"LeanCurve", L"1.15", p);
    c.lean_lateral_weight = std::clamp(ReadFloat(L"Steering", L"LeanLateralWeight", 0.20f, p), 0.0f, 2.0f);
    c.lean_smoothing = std::clamp(ReadFloat(L"Steering", L"LeanSmoothing", 0.03f, p), 0.0f, 0.30f);
    AppendIfMissing(L"Steering", L"LeanSmoothing", L"0.03", p);

    c.handlebar_mode_enabled = ReadIntHexOrDec(L"Steering", L"HandlebarMode", 0, p) != 0;
    c.handlebar_mode_manual = ReadIntHexOrDec(L"Steering", L"HandlebarModeManual", 0, p) != 0;
    AppendIfMissing(L"Steering", L"HandlebarModeManual", L"0", p);
    c.handlebar_deadzone_deg = std::clamp(ReadFloat(L"Steering", L"HandlebarDeadzoneDeg", 0.6f, p), 0.0f, 15.0f);
    AppendIfMissing(L"Steering", L"HandlebarDeadzoneDeg", L"0.60", p);
    c.handlebar_range_deg = std::clamp(ReadFloat(L"Steering", L"HandlebarRangeDeg", 18.0f, p), 6.0f, 75.0f);
    AppendIfMissing(L"Steering", L"HandlebarRangeDeg", L"18.00", p);
    c.handlebar_curve = std::clamp(ReadFloat(L"Steering", L"HandlebarCurve", 1.15f, p), 1.0f, 2.5f);
    AppendIfMissing(L"Steering", L"HandlebarCurve", L"1.15", p);
    // HandlebarSmoothing is now a time constant in seconds (was a per-frame blend factor); keep it low-latency.
    c.handlebar_smoothing = std::clamp(ReadFloat(L"Steering", L"HandlebarSmoothing", 0.03f, p), 0.0f, 0.30f);
    AppendIfMissing(L"Steering", L"HandlebarSmoothing", L"0.03", p);
    c.handlebar_twist_throttle = ReadIntHexOrDec(L"Steering", L"HandlebarTwistThrottle", 0, p) != 0;
    c.handlebar_twist_range_deg = std::clamp(ReadFloat(L"Steering", L"HandlebarTwistRangeDeg", 45.0f, p), 15.0f, 90.0f);
    c.steering_override_stick = ReadIntHexOrDec(L"Steering", L"OverrideStick", 0, p) != 0;

    // [Foveated] section kept for AutoQuality only; dead foveated keys are ignored.
    c.auto_quality = ReadIntHexOrDec(L"Foveated", L"AutoQuality", 0, p) != 0;
    AppendIfMissing(L"Foveated", L"AutoQuality", L"0", p);
    c.target_refresh_hz = std::clamp(ReadIntHexOrDec(L"VR", L"TargetRefreshHz", 72, p), 0, 144);
    AppendIfMissing(L"VR", L"TargetRefreshHz", L"72", p);
    c.camera_smoothing = std::clamp(ReadIntHexOrDec(L"Comfort", L"CameraSmoothing", 0, p), 0, 3);
    AppendIfMissing(L"Comfort", L"CameraSmoothing", L"0", p);
    c.bike_smoothing = ReadIntHexOrDec(L"Comfort", L"BikeSmoothing", 1, p) != 0;
    AppendIfMissing(L"Comfort", L"BikeSmoothing", L"1", p);

    // [HUD]
    {
        std::string hm = ReadStr(L"HUD", L"HudMode", "dash", p);
        for (auto& ch : hm) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (hm == "floating" || hm == "1") c.hud_mode = 1;
        else if (hm == "game" || hm == "2") c.hud_mode = 2;
        else c.hud_mode = 0;
        AppendIfMissing(L"HUD", L"HudMode", L"dash", p);
    }
    c.hud_distance = std::clamp(ReadFloat(L"HUD", L"HudDistance", 0.85f, p), 0.35f, 3.00f);
    AppendIfMissing(L"HUD", L"HudDistance", L"0.85", p);
    c.hud_size = std::clamp(ReadFloat(L"HUD", L"HudSize", 0.80f, p), 0.30f, 2.50f);
    AppendIfMissing(L"HUD", L"HudSize", L"0.80", p);
    c.hud_height = std::clamp(ReadFloat(L"HUD", L"HudHeight", -0.22f, p), -0.80f, 0.80f);
    AppendIfMissing(L"HUD", L"HudHeight", L"-0.22", p);

    // [Hands]
    c.hands_visible = ReadIntHexOrDec(L"Hands", L"HandsVisible", 0, p) != 0;
    AppendIfMissing(L"Hands", L"HandsVisible", L"0", p);
    c.hands_snap_to_bars = ReadIntHexOrDec(L"Hands", L"HandsSnapToBars", 0, p) != 0;
    AppendIfMissing(L"Hands", L"HandsSnapToBars", L"0", p);

    // [Arms]
    // Simple VR boxes have been removed; keep procedural hands/arms disabled.
    c.hands_visible = false;
    c.arms_visible = false;
    {
        std::string am = ReadStr(L"Arms", L"ArmMode", "ingame", p);
        for (auto& ch : am) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (am == "ingame_tracked" || am == "tracked" || am == "2") {
            c.arm_mode = 2;
        } else {
            // Map ingame and any legacy generated/free/fallback/boxes/0 values cleanly to ingame (1).
            c.arm_mode = 1;
        }
        AppendIfMissing(L"Arms", L"ArmMode", L"ingame", p);
    }
    c.hide_rider_arms_extra = ReadIntHexOrDec(L"Arms", L"HideRiderArmsExtra", 0, p) != 0;
    AppendIfMissing(L"Arms", L"HideRiderArmsExtra", L"0", p);
    c.arm_length_calibrated = ReadIntHexOrDec(L"Arms", L"ArmLengthCalibrated", 0, p) != 0;
    AppendIfMissing(L"Arms", L"ArmLengthCalibrated", L"0", p);
    c.grab_bars = ReadIntHexOrDec(L"Arms", L"GrabBars", 0, p) != 0;
    AppendIfMissing(L"Arms", L"GrabBars", L"0", p);
    c.grab_radius = std::clamp(ReadFloat(L"Arms", L"GrabRadius", 0.22f, p), 0.10f, 0.45f);
    AppendIfMissing(L"Arms", L"GrabRadius", L"0.22", p);
    c.shoulder_width = std::clamp(ReadFloat(L"Arms", L"ShoulderWidth", 0.38f, p), 0.20f, 0.60f);
    AppendIfMissing(L"Arms", L"ShoulderWidth", L"0.38", p);
    c.shoulder_drop = std::clamp(ReadFloat(L"Arms", L"ShoulderDrop", 0.22f, p), 0.05f, 0.45f);
    AppendIfMissing(L"Arms", L"ShoulderDrop", L"0.22", p);
    c.shoulder_back = std::clamp(ReadFloat(L"Arms", L"ShoulderBack", 0.08f, p), -0.10f, 0.30f);
    AppendIfMissing(L"Arms", L"ShoulderBack", L"0.08", p);
    c.arm_length_scale = std::clamp(ReadFloat(L"Arms", L"ArmLengthScale", 1.0f, p), 0.65f, 1.60f);
    AppendIfMissing(L"Arms", L"ArmLengthScale", L"1.00", p);
    auto parse_vec3 = [](const std::string& s, float out[3]) {
        float a = 0.0f, b = 0.0f, d = 0.0f;
        if (std::sscanf(s.c_str(), "%f , %f , %f", &a, &b, &d) == 3) {
            out[0] = std::clamp(a, -180.0f, 180.0f);
            out[1] = std::clamp(b, -180.0f, 180.0f);
            out[2] = std::clamp(d, -180.0f, 180.0f);
        }
    };
    parse_vec3(ReadStr(L"Arms", L"HandRotOffsetL", "0.0,0.0,0.0", p), c.hand_rot_offset_l);
    AppendIfMissing(L"Arms", L"HandRotOffsetL", L"0.0,0.0,0.0", p);
    parse_vec3(ReadStr(L"Arms", L"HandRotOffsetR", "0.0,0.0,0.0", p), c.hand_rot_offset_r);
    AppendIfMissing(L"Arms", L"HandRotOffsetR", L"0.0,0.0,0.0", p);
    c.grab_steer_sensitivity = std::clamp(ReadFloat(L"Arms", L"GrabSteerSensitivity", 1.05f, p), 0.25f, 3.00f);
    AppendIfMissing(L"Arms", L"GrabSteerSensitivity", L"1.00", p);
    c.grab_steer_range_deg = std::clamp(ReadFloat(L"Arms", L"GrabSteerRangeDeg", 32.0f, p), 10.0f, 90.0f);
    AppendIfMissing(L"Arms", L"GrabSteerRangeDeg", L"30.0", p);
    c.grab_twist_throttle = ReadIntHexOrDec(L"Arms", L"GrabTwistThrottle", 0, p) != 0;
    AppendIfMissing(L"Arms", L"GrabTwistThrottle", L"0", p);
    c.grab_rear_brake = ReadStr(L"Arms", L"GrabRearBrake", "X", p);
    for (auto& ch : c.grab_rear_brake) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    AppendIfMissing(L"Arms", L"GrabRearBrake", L"X", p);
    {
        std::string gm = ReadStr(L"Arms", L"GrabGripMode", "hold", p);
        for (auto& ch : gm) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        c.grab_grip_mode = (gm == "hold" || gm == "0") ? 0 : 1;
        AppendIfMissing(L"Arms", L"GrabGripMode", L"toggle", p);
    }
    c.grab_ready_haptic = ReadIntHexOrDec(L"Arms", L"GrabReadyHaptic", 1, p) != 0;
    AppendIfMissing(L"Arms", L"GrabReadyHaptic", L"1", p);
    c.grab_ready_strength = std::clamp(ReadFloat(L"Arms", L"GrabReadyStrength", 0.25f, p), 0.0f, 1.0f);
    AppendIfMissing(L"Arms", L"GrabReadyStrength", L"0.25", p);
    c.twist_brake = ReadIntHexOrDec(L"Arms", L"TwistBrake", 0, p) != 0;
    AppendIfMissing(L"Arms", L"TwistBrake", L"1", p);
    c.twist_brake_deadzone_deg = std::clamp(ReadFloat(L"Arms", L"TwistBrakeDeadzoneDeg", 6.0f, p), 0.0f, 30.0f);
    AppendIfMissing(L"Arms", L"TwistBrakeDeadzoneDeg", L"6.0", p);
    c.twist_brake_range_deg = std::clamp(ReadFloat(L"Arms", L"TwistBrakeRangeDeg", 25.0f, p), 5.0f, 60.0f);
    AppendIfMissing(L"Arms", L"TwistBrakeRangeDeg", L"25.0", p);
    c.twist_brake_strength = std::clamp(ReadFloat(L"Arms", L"TwistBrakeStrength", 1.0f, p), 0.0f, 1.0f);
    AppendIfMissing(L"Arms", L"TwistBrakeStrength", L"1.00", p);
    c.twist_brake_curve = std::clamp(ReadFloat(L"Arms", L"TwistBrakeCurve", 1.0f, p), 0.5f, 3.0f);
    AppendIfMissing(L"Arms", L"TwistBrakeCurve", L"1.00", p);

    // [Comfort]
    c.horizon_lock = std::clamp(ReadFloat(L"Comfort", L"HorizonLock", 0.0f, p), 0.0f, 1.0f);
    AppendIfMissing(L"Comfort", L"HorizonLock", L"0.00", p);
    c.vignette_strength = std::clamp(ReadFloat(L"Comfort", L"VignetteStrength", 0.0f, p), 0.0f, 1.0f);
    AppendIfMissing(L"Comfort", L"VignetteStrength", L"0.00", p);
    c.camera_shake_scale = std::clamp(ReadFloat(L"Comfort", L"CameraShakeScale", 1.00f, p), 0.0f, 1.0f);
    AppendIfMissing(L"Comfort", L"CameraShakeScale", L"0.85", p);

    // [Haptics]
    c.haptics_engine_strength = std::clamp(ReadFloat(L"Haptics", L"EngineStrength", 0.45f, p), 0.0f, 1.0f);
    AppendIfMissing(L"Haptics", L"EngineStrength", L"0.35", p);
    c.haptics_kerb_strength = std::clamp(ReadFloat(L"Haptics", L"KerbStrength", 0.80f, p), 0.0f, 1.0f);
    AppendIfMissing(L"Haptics", L"KerbStrength", L"0.75", p);
    c.haptics_slip_strength = std::clamp(ReadFloat(L"Haptics", L"SlipStrength", 0.65f, p), 0.0f, 1.0f);
    AppendIfMissing(L"Haptics", L"SlipStrength", L"0.60", p);
    c.haptics_landing_strength = std::clamp(ReadFloat(L"Haptics", L"LandingStrength", 0.95f, p), 0.0f, 1.0f);
    AppendIfMissing(L"Haptics", L"LandingStrength", L"0.90", p);

    return c;
}

bool SaveVrConfig(const std::wstring& ini_path, const VrConfig& c) {
    const wchar_t* p = ini_path.c_str();
    WritePrivateProfileStringW(L"VR", L"StereoMode", c.stereo_mode == 1 ? L"dual" : L"afr", p);
    WriteInt(L"VR", L"AutoSwitchVrMode", c.auto_switch_vr ? 1 : 0, p);
    WriteFloat(L"VR", L"WorldScale", c.world_scale, p);
    WriteFloat(L"VR", L"IPDScale", c.ipd_scale, p);
    WriteFloat(L"VR", L"FovMultiplier", c.fov_multiplier, p);
    WriteFloat(L"VR", L"SeatOffsetForward", c.seat_offset_forward, p);
    WriteFloat(L"VR", L"SeatOffsetUp", c.seat_offset_up, p);
    WriteFloat(L"VR", L"SeatOffsetRight", c.seat_offset_right, p);
    WriteInt(L"VR", L"FXAA", c.fxaa_enabled ? 1 : 0, p);
    WriteInt(L"VR", L"FirstRunTipShown", c.first_run_tip_shown ? 1 : 0, p);
    WriteInt(L"VR", L"ShowFpsOverlay", c.show_fps_overlay ? 1 : 0, p);
    WriteFloat(L"VR", L"Sharpen", c.sharpen_strength, p);
    {
        static const wchar_t* kGameAaNames[4] = {L"Off", L"FXAA", L"TAA", L"FXAA_TAA"};
        WritePrivateProfileStringW(L"VR", L"GameAntiAliasing", kGameAaNames[std::clamp(c.game_anti_aliasing, 0, 3)], p);
    }
    WriteFloat(L"VR", L"RenderScale", c.render_scale, p);

    WriteInt(L"Controller", L"Enabled", c.controller_enabled ? 1 : 0, p);
    WriteInt(L"Controller", L"OverrideRealPad", c.controller_override_real_pad ? 1 : 0, p);
    WriteFloat(L"Controller", L"HapticsIntensity", c.haptics_intensity, p);

    WriteInt(L"Steering", L"LeanToTurn", c.lean_to_turn_enabled ? 1 : 0, p);
    WriteInt(L"Steering", L"LeanToTurnManual", c.lean_to_turn_manual ? 1 : 0, p);
    WriteFloat(L"Steering", L"LeanSensitivity", c.lean_sensitivity, p);
    WriteFloat(L"Steering", L"LeanRangeDeg", c.lean_range_deg, p);
    WriteFloat(L"Steering", L"LeanCurve", c.lean_curve, p);
    WriteFloat(L"Steering", L"LeanSmoothing", c.lean_smoothing, p);
    WriteInt(L"Steering", L"HandlebarMode", c.handlebar_mode_enabled ? 1 : 0, p);
    WriteInt(L"Steering", L"HandlebarModeManual", c.handlebar_mode_manual ? 1 : 0, p);
    WriteFloat(L"Steering", L"HandlebarDeadzoneDeg", c.handlebar_deadzone_deg, p);
    WriteFloat(L"Steering", L"HandlebarRangeDeg", c.handlebar_range_deg, p);
    WriteFloat(L"Steering", L"HandlebarCurve", c.handlebar_curve, p);
    WriteFloat(L"Steering", L"HandlebarSmoothing", c.handlebar_smoothing, p);
    WriteInt(L"Steering", L"HandlebarTwistThrottle", c.handlebar_twist_throttle ? 1 : 0, p);
    WriteInt(L"Steering", L"OverrideStick", c.steering_override_stick ? 1 : 0, p);

    WriteInt(L"Foveated", L"AutoQuality", c.auto_quality ? 1 : 0, p);
    WriteInt(L"VR", L"TargetRefreshHz", c.target_refresh_hz, p);
    WriteInt(L"Comfort", L"CameraSmoothing", c.camera_smoothing, p);
    WriteInt(L"Comfort", L"BikeSmoothing", c.bike_smoothing ? 1 : 0, p);

    static const wchar_t* kHudNames[3] = {L"dash", L"floating", L"game"};
    WritePrivateProfileStringW(L"HUD", L"HudMode", kHudNames[std::clamp(c.hud_mode, 0, 2)], p);
    WriteFloat(L"HUD", L"HudDistance", c.hud_distance, p);
    WriteFloat(L"HUD", L"HudSize", c.hud_size, p);
    WriteFloat(L"HUD", L"HudHeight", c.hud_height, p);

    WriteInt(L"Hands", L"HandsVisible", 0, p);
    WriteInt(L"Hands", L"HandsSnapToBars", 0, p);

    WriteInt(L"Arms", L"ArmsVisible", 0, p);
    const wchar_t* arm_mode_str = (c.arm_mode == 2) ? L"ingame_tracked" : L"ingame";
    WritePrivateProfileStringW(L"Arms", L"ArmMode", arm_mode_str, p);
    WriteInt(L"Arms", L"GrabBars", c.grab_bars ? 1 : 0, p);
    WriteFloat(L"Arms", L"GrabRadius", c.grab_radius, p);
    WriteFloat(L"Arms", L"ShoulderWidth", c.shoulder_width, p);
    WriteFloat(L"Arms", L"ShoulderDrop", c.shoulder_drop, p);
    WriteFloat(L"Arms", L"ShoulderBack", c.shoulder_back, p);
    WriteFloat(L"Arms", L"ArmLengthScale", c.arm_length_scale, p);
    {
        wchar_t buf[64]{};
        std::swprintf(buf, 64, L"%.1f,%.1f,%.1f", c.hand_rot_offset_l[0], c.hand_rot_offset_l[1], c.hand_rot_offset_l[2]);
        WritePrivateProfileStringW(L"Arms", L"HandRotOffsetL", buf, p);
        std::swprintf(buf, 64, L"%.1f,%.1f,%.1f", c.hand_rot_offset_r[0], c.hand_rot_offset_r[1], c.hand_rot_offset_r[2]);
        WritePrivateProfileStringW(L"Arms", L"HandRotOffsetR", buf, p);
    }
    WriteFloat(L"Arms", L"GrabSteerSensitivity", c.grab_steer_sensitivity, p);
    WriteFloat(L"Arms", L"GrabSteerRangeDeg", c.grab_steer_range_deg, p);
    WriteInt(L"Arms", L"GrabTwistThrottle", c.grab_twist_throttle ? 1 : 0, p);
    {
        std::wstring rb;
        for (char ch : c.grab_rear_brake) rb.push_back(static_cast<wchar_t>(ch));
        WritePrivateProfileStringW(L"Arms", L"GrabRearBrake", rb.empty() ? L"X" : rb.c_str(), p);
    }
    WritePrivateProfileStringW(L"Arms", L"GrabGripMode", c.grab_grip_mode == 0 ? L"hold" : L"toggle", p);
    WriteInt(L"Arms", L"GrabReadyHaptic", c.grab_ready_haptic ? 1 : 0, p);
    WriteFloat(L"Arms", L"GrabReadyStrength", c.grab_ready_strength, p);
    WriteInt(L"Arms", L"TwistBrake", c.twist_brake ? 1 : 0, p);
    WriteFloat(L"Arms", L"TwistBrakeDeadzoneDeg", c.twist_brake_deadzone_deg, p);
    WriteFloat(L"Arms", L"TwistBrakeRangeDeg", c.twist_brake_range_deg, p);
    WriteFloat(L"Arms", L"TwistBrakeStrength", c.twist_brake_strength, p);
    WriteFloat(L"Arms", L"TwistBrakeCurve", c.twist_brake_curve, p);
    WriteInt(L"Arms", L"HideRiderArmsExtra", c.hide_rider_arms_extra ? 1 : 0, p);
    WriteInt(L"Arms", L"ArmLengthCalibrated", c.arm_length_calibrated ? 1 : 0, p);

    WriteFloat(L"Comfort", L"HorizonLock", c.horizon_lock, p);
    WriteFloat(L"Comfort", L"VignetteStrength", c.vignette_strength, p);
    WriteFloat(L"Comfort", L"CameraShakeScale", c.camera_shake_scale, p);

    WriteFloat(L"Haptics", L"EngineStrength", c.haptics_engine_strength, p);
    WriteFloat(L"Haptics", L"KerbStrength", c.haptics_kerb_strength, p);
    WriteFloat(L"Haptics", L"SlipStrength", c.haptics_slip_strength, p);
    WriteFloat(L"Haptics", L"LandingStrength", c.haptics_landing_strength, p);
    return true;
}

}  // namespace tt3_vr
