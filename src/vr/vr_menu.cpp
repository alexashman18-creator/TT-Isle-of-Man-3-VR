// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors

#include "vr/vr_menu.h"

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "vr/vr_math.h"
#include "logging.h"

namespace tt3_vr {

namespace {

// Pack RGBA8 (little-endian 0xAABBGGRR)
constexpr uint32_t RGBA(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return (static_cast<uint32_t>(a) << 24)
         | (static_cast<uint32_t>(b) << 16)
         | (static_cast<uint32_t>(g) << 8)
         | static_cast<uint32_t>(r);
}

// Compact 5x7 uppercase/symbol bitmap font (ASCII 32..95; lowercase folds to uppercase)
// Each glyph has 7 rows, 5 bits wide (MSB = bit 4 = left pixel).
const uint8_t kFont5x7[64][7] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // ' ' 32
    {0x04,0x04,0x04,0x04,0x04,0x00,0x04}, // '!' 33
    {0x0A,0x0A,0x00,0x00,0x00,0x00,0x00}, // '"' 34
    {0x0A,0x1F,0x0A,0x0A,0x1F,0x0A,0x00}, // '#' 35
    {0x04,0x0F,0x14,0x0E,0x05,0x1E,0x04}, // '$' 36
    {0x18,0x19,0x02,0x04,0x08,0x13,0x03}, // '%' 37
    {0x08,0x14,0x14,0x08,0x15,0x12,0x0D}, // '&' 38
    {0x04,0x04,0x00,0x00,0x00,0x00,0x00}, // ''' 39
    {0x02,0x04,0x08,0x08,0x08,0x04,0x02}, // '(' 40
    {0x08,0x04,0x02,0x02,0x02,0x04,0x08}, // ')' 41
    {0x00,0x0A,0x04,0x1F,0x04,0x0A,0x00}, // '*' 42
    {0x00,0x04,0x04,0x1F,0x04,0x04,0x00}, // '+' 43
    {0x00,0x00,0x00,0x00,0x00,0x04,0x08}, // ',' 44
    {0x00,0x00,0x00,0x1F,0x00,0x00,0x00}, // '-' 45
    {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}, // '.' 46
    {0x01,0x02,0x02,0x04,0x08,0x08,0x10}, // '/' 47
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, // '0' 48
    {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, // '1' 49
    {0x0E,0x11,0x01,0x06,0x08,0x10,0x1F}, // '2' 50
    {0x1F,0x02,0x04,0x06,0x01,0x11,0x0E}, // '3' 51
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, // '4' 52
    {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}, // '5' 53
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, // '6' 54
    {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, // '7' 55
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, // '8' 56
    {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}, // '9' 57
    {0x00,0x04,0x04,0x00,0x04,0x04,0x00}, // ':' 58
    {0x00,0x04,0x04,0x00,0x04,0x04,0x08}, // ';' 59
    {0x02,0x04,0x08,0x10,0x08,0x04,0x02}, // '<' 60
    {0x00,0x00,0x1F,0x00,0x1F,0x00,0x00}, // '=' 61
    {0x08,0x04,0x02,0x01,0x02,0x04,0x08}, // '>' 62
    {0x0E,0x11,0x01,0x02,0x04,0x00,0x04}, // '?' 63
    {0x0E,0x11,0x17,0x15,0x17,0x10,0x0E}, // '@' 64
    {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, // 'A' 65
    {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}, // 'B' 66
    {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, // 'C' 67
    {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}, // 'D' 68
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, // 'E' 69
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}, // 'F' 70
    {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}, // 'G' 71
    {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}, // 'H' 72
    {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, // 'I' 73
    {0x07,0x02,0x02,0x02,0x02,0x12,0x0C}, // 'J' 74
    {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, // 'K' 75
    {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}, // 'L' 76
    {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, // 'M' 77
    {0x11,0x19,0x15,0x13,0x11,0x11,0x11}, // 'N' 78
    {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, // 'O' 79
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, // 'P' 80
    {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, // 'Q' 81
    {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}, // 'R' 82
    {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, // 'S' 83
    {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}, // 'T' 84
    {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, // 'U' 85
    {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}, // 'V' 86
    {0x11,0x11,0x11,0x15,0x15,0x1B,0x11}, // 'W' 87
    {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}, // 'X' 88
    {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}, // 'Y' 89
    {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}, // 'Z' 90
    {0x0E,0x08,0x08,0x08,0x08,0x08,0x0E}, // '[' 91
    {0x10,0x08,0x08,0x04,0x02,0x02,0x01}, // '\' 92
    {0x0E,0x02,0x02,0x02,0x02,0x02,0x0E}, // ']' 93
    {0x04,0x0A,0x11,0x00,0x00,0x00,0x00}, // '^' 94
    {0x00,0x00,0x00,0x00,0x00,0x00,0x1F}, // '_' 95
};

enum MenuItemId {
    // --- Main page items ---
    ITEM_MAIN_RECENTER = 0,
    ITEM_MAIN_TARGET_FPS,
    ITEM_MAIN_QUALITY,
    ITEM_MAIN_BIKE_SMOOTH,
    ITEM_MAIN_CAM_SMOOTH,
    ITEM_MAIN_ARMS,
    ITEM_MAIN_CALIB_ARMS,
    ITEM_MAIN_WORLD_SCALE,
    ITEM_MAIN_ADVANCED,
    ITEM_MAIN_RESUME,

    // --- Advanced page items ---
    ITEM_ADV_BACK = 100,
    // Display & Performance
    ITEM_ADV_HDR_PERF,
    ITEM_AUTO_QUALITY,
    ITEM_TARGET_FPS,
    ITEM_RENDER_SCALE,
    ITEM_GAME_AA,
    ITEM_FXAA,
    ITEM_SHARPEN,
    ITEM_AUTO_SWITCH,
    ITEM_FPS_OVERLAY,
    // View & Seat
    ITEM_ADV_HDR_VIEW,
    ITEM_IPD_SCALE,
    ITEM_FOV_MUL,
    ITEM_SEAT_FWD,
    ITEM_SEAT_UP,
    ITEM_WORLD_SCALE,
    // Comfort
    ITEM_ADV_HDR_COMFORT,
    ITEM_CAM_SMOOTH,
    ITEM_HORIZON_LOCK,
    ITEM_VIGNETTE,
    // Controls & Arms
    ITEM_ADV_HDR_CTRL,
    ITEM_GRAB_BARS,
    ITEM_GRAB_GRIP_MODE,
    ITEM_GRAB_RADIUS,
    ITEM_GRAB_STEER_SENS,
    ITEM_GRAB_STEER_RANGE,
    ITEM_GRAB_TWIST,
    ITEM_TWIST_BRAKE,
    ITEM_TWIST_BRAKE_STRENGTH,
    ITEM_GRAB_REAR_BRAKE,
    ITEM_LEAN_TURN,
    ITEM_HANDLEBAR,
    ITEM_OVERRIDE_PAD,
    // Haptics
    ITEM_ADV_HDR_HAPTICS,
    ITEM_HAPTICS,
    ITEM_HAPTICS_ENGINE,
    ITEM_HAPTICS_KERB,
    ITEM_HAPTICS_SLIP,
    ITEM_HAPTICS_LANDING,
    ITEM_SHOW_CONTROLS_TIP,
    ITEM_ADV_SAVE,
};

struct MenuEntry {
    int id;
    const char* label;
    const char* hint;
    bool is_header;
};

constexpr MenuEntry kMainEntries[] = {
    {ITEM_MAIN_RECENTER,    "RECENTER & CALIBRATE", "Center your VR view and riding posture", false},
    {ITEM_MAIN_TARGET_FPS,  "TARGET FPS",           "Frame rate goal for Auto Quality (match Virtual Desktop)", false},
    {ITEM_MAIN_QUALITY,     "QUALITY PRESET",       "72Hz Sweet Spot (1.00) | 90Hz Balanced (0.90) | 90Hz Perf (0.85)", false},
    {ITEM_MAIN_BIKE_SMOOTH, "BIKE SMOOTHING",       "Locks camera 1:1 to bike frame (Off = original camera)", false},
    {ITEM_MAIN_CAM_SMOOTH,  "CAMERA SMOOTHING",     "Smooths pitch/roll jitter while keeping real lean", false},
    {ITEM_MAIN_ARMS,        "ARMS",                 "In-Game: animated on bars | Tracked: real game arms follow Touch | Boxes: fallback", false},
    {ITEM_MAIN_CALIB_ARMS,  "CALIBRATE ARMS",       "Calibrate arm reach for In-Game Tracked or Simple VR Boxes", false},
    {ITEM_MAIN_WORLD_SCALE, "WORLD SCALE",          "Adjust overall cockpit and world scale (first-person)", false},
    {ITEM_MAIN_ADVANCED,    "ADVANCED SETTINGS >",  "Display, AA, view/seat, comfort, controls, haptics", false},
    {ITEM_MAIN_RESUME,      "SAVE & RESUME",        "Save settings to TT3VR.ini and close menu", false},
};

constexpr MenuEntry kAdvEntries[] = {
    {ITEM_ADV_BACK,             "< BACK TO MAIN",           "Return to the main quick-settings page", false},
    {ITEM_ADV_HDR_PERF,         "-- DISPLAY & PERFORMANCE --", "", true},
    {ITEM_AUTO_QUALITY,         "AUTO QUALITY",             "Lowers runtime render scale between rides to hold FPS (never saved)", false},
    {ITEM_TARGET_FPS,           "TARGET FPS",               "Auto uses Virtual Desktop Hz, or lock 72 / 80 / 90", false},
    {ITEM_RENDER_SCALE,         "RENDER SCALE",             "1.00 for sharp 72 Hz; 0.85-0.90 for 90 Hz", false},
    {ITEM_GAME_AA,              "ANTI-ALIASING (GAME)",     "Game's own AA kept active across resets (FXAA recommended)", false},
    {ITEM_FXAA,                 "EXTRA EDGE SMOOTH (MOD)",  "Optional 2nd FXAA pass in VR blit. Keep OFF when Game AA is ON", false},
    {ITEM_SHARPEN,              "CAS SHARPENING",           "Noise-gated sharpening (0.35-0.45 avoids foliage grain)", false},
    {ITEM_AUTO_SWITCH,          "AUTO CINEMA/VR",           "Switch to flat 2D screen in menus and map automatically", false},
    {ITEM_FPS_OVERLAY,          "FPS / FRAMETIME HUD",      "Show compact corner FPS, CPU ms and GPU ms readout in headset", false},
    {ITEM_ADV_HDR_VIEW,         "-- VIEW & SEAT --",        "", true},
    {ITEM_IPD_SCALE,            "IPD DEPTH SCALE",          "First-person 3D depth multiplier (third-person uses natural 1.0x)", false},
    {ITEM_FOV_MUL,              "FOV MULTIPLIER",           "Fine-tune VR field of view", false},
    {ITEM_SEAT_FWD,             "SEAT FORWARD (M)",         "Move rider camera forward or back (first-person)", false},
    {ITEM_SEAT_UP,              "SEAT HEIGHT (M)",          "Move rider camera up or down (first-person)", false},
    {ITEM_WORLD_SCALE,          "WORLD SCALE",              "Overall cockpit and world scale (first-person)", false},
    {ITEM_ADV_HDR_COMFORT,      "-- COMFORT --",            "", true},
    {ITEM_CAM_SMOOTH,           "CAMERA SMOOTHING",         "Smooths pitch/roll jitter and vertical bounce", false},
    {ITEM_HORIZON_LOCK,         "HORIZON LOCK",             "Counter bike lean roll toward the horizon (0%=natural lean)", false},
    {ITEM_VIGNETTE,             "SPEED VIGNETTE",           "Darkens peripheral edges at speed for motion comfort", false},
    {ITEM_ADV_HDR_CTRL,         "-- CONTROLS & ARMS --",    "", true},
    {ITEM_GRAB_BARS,            "GRAB HANDLEBARS",          "Grip near bars to hold them (In-Game Tracked & Simple VR Boxes)", false},
    {ITEM_GRAB_GRIP_MODE,       "GRAB GRIP MODE",           "Hold grip or toggle grip on/off to stay on bars", false},
    {ITEM_GRAB_RADIUS,          "GRAB RADIUS (M)",          "Distance to handlebar grips to grab", false},
    {ITEM_GRAB_STEER_SENS,      "GRAB STEER SENS",          "Handlebar steering sensitivity", false},
    {ITEM_GRAB_STEER_RANGE,     "GRAB STEER RANGE",         "Degrees of bar turn for full lock", false},
    {ITEM_GRAB_TWIST,           "GRAB TWIST THROTTLE",      "Twist right wrist for throttle while gripping bars", false},
    {ITEM_TWIST_BRAKE,          "TWIST BRAKE",              "Twist right wrist forward for front brake while gripping", false},
    {ITEM_TWIST_BRAKE_STRENGTH, "TWIST BRAKE STRENGTH",     "Multiplier on twist-forward braking force", false},
    {ITEM_GRAB_REAR_BRAKE,      "GRAB REAR BRAKE BTN",      "Button used for rear brake when Grab Handlebars is ON", false},
    {ITEM_LEAN_TURN,            "LEAN-TO-TURN",             "Steer slightly by leaning your head into corners", false},
    {ITEM_HANDLEBAR,            "VIRTUAL BAR STEER",        "Steer by tilting Touch controllers without grabbing", false},
    {ITEM_OVERRIDE_PAD,         "REPLACE REAL GAMEPAD",     "Hide physical Xbox pad while Touch controllers are active", false},
    {ITEM_ADV_HDR_HAPTICS,      "-- HAPTICS --",            "", true},
    {ITEM_HAPTICS,              "OVERALL HAPTICS",          "Master strength for Quest 3 controller rumble", false},
    {ITEM_HAPTICS_ENGINE,       "ENGINE RUMBLE",            "Continuous engine vibration at speed", false},
    {ITEM_HAPTICS_KERB,         "KERB RUMBLE",              "Sharp jolt when riding over track kerbs", false},
    {ITEM_HAPTICS_SLIP,         "TYRE SLIP RUMBLE",         "Buzz when tyres break traction", false},
    {ITEM_HAPTICS_LANDING,      "LANDING IMPACT",           "Heavy thud after crests and jumps", false},
    {ITEM_SHOW_CONTROLS_TIP,    "SHOW CONTROLS TIP",        "Show the quick headset controls banner again", false},
    {ITEM_ADV_SAVE,             "SAVE TO TT3VR.INI",        "Save all current settings to disk", false},
};

constexpr int kMainCount = static_cast<int>(sizeof(kMainEntries) / sizeof(kMainEntries[0]));

// Main page entries: keep CALIBRATE ARMS visible (greyed out as N/A when Arms = In-Game Rider).
int BuildMainView(const VrConfig& /*cfg*/, MenuEntry out[kMainCount]) {
    for (int i = 0; i < kMainCount; ++i) {
        out[i] = kMainEntries[i];
    }
    return kMainCount;
}
constexpr int kAdvCount  = static_cast<int>(sizeof(kAdvEntries) / sizeof(kAdvEntries[0]));
constexpr int kAdvVisibleRows = 15;

// Dependent items are greyed out (with an explanation in the hint bar) rather than silently fighting master settings.
const char* DisabledReason(int id, const VrConfig& cfg) {
    const bool tracked_or_boxes = (cfg.arm_mode == 2 || cfg.arm_mode == 0);
    const bool generated_arms = (cfg.arm_mode == 0);
    const bool boxes_grab_active = generated_arms && cfg.grab_bars;
    switch (id) {
        case ITEM_MAIN_CALIB_ARMS:
            return tracked_or_boxes ? nullptr : "N/A with In-Game (On Bars) — switch Arms to In-Game Tracked";
        case ITEM_GRAB_BARS:
            return tracked_or_boxes ? nullptr : "N/A with In-Game (On Bars) — switch Arms to In-Game Tracked";
        case ITEM_GRAB_GRIP_MODE:
        case ITEM_GRAB_RADIUS:
            if (!tracked_or_boxes) return "N/A with In-Game (On Bars) — switch Arms to In-Game Tracked";
            if (!cfg.grab_bars) return "Set by Grab Handlebars: OFF";
            return nullptr;
        case ITEM_GRAB_STEER_SENS:
        case ITEM_GRAB_STEER_RANGE:
        case ITEM_GRAB_TWIST:
        case ITEM_GRAB_REAR_BRAKE:
            if (!generated_arms) return "Simple VR Boxes grab-steering only (use HandlebarMode with In-Game Tracked)";
            if (!cfg.grab_bars) return "Set by Grab Handlebars: OFF";
            return nullptr;
        case ITEM_TWIST_BRAKE:
            if (!generated_arms) return "Simple VR Boxes grab-steering only";
            if (!cfg.grab_bars) return "Set by Grab Handlebars: OFF";
            if (cfg.grab_twist_throttle) return "Unavailable while Grab Twist Throttle is ON";
            return nullptr;
        case ITEM_TWIST_BRAKE_STRENGTH:
            if (!boxes_grab_active) return "N/A: requires Arms = Simple VR Boxes + Grab Handlebars ON";
            if (cfg.grab_twist_throttle || !cfg.twist_brake) return "Requires Twist Brake ON (and Twist Throttle OFF)";
            return nullptr;
        case ITEM_HANDLEBAR:
            return boxes_grab_active ? "Overridden while Simple VR Boxes Grab Handlebars is ON" : nullptr;
        default:
            return nullptr;
    }
}

int DetectQualityPreset(const VrConfig& cfg) {
    if (std::fabs(cfg.render_scale - 1.00f) < 0.02f && !cfg.auto_quality && cfg.target_refresh_hz == 72
        && cfg.game_anti_aliasing == 1 && !cfg.fxaa_enabled && std::fabs(cfg.sharpen_strength - 0.45f) < 0.03f) return 0;
    if (std::fabs(cfg.render_scale - 0.90f) < 0.02f && cfg.auto_quality && cfg.target_refresh_hz == 90
        && cfg.game_anti_aliasing == 1 && !cfg.fxaa_enabled && std::fabs(cfg.sharpen_strength - 0.40f) < 0.03f) return 1;
    if (std::fabs(cfg.render_scale - 0.85f) < 0.02f && cfg.auto_quality && cfg.target_refresh_hz == 90
        && cfg.game_anti_aliasing == 1 && !cfg.fxaa_enabled && std::fabs(cfg.sharpen_strength - 0.40f) < 0.03f) return 2;
    return 3;  // Custom
}

void ApplyQualityPreset(VrConfig& cfg, int preset) {
    cfg.foveated_mode = 0;
    cfg.foveated_inner_radius = 0.0f;
    cfg.motion_foveation = false;
    cfg.game_anti_aliasing = 1;  // Game FXAA
    cfg.fxaa_enabled = false;    // No double-blur mod FXAA
    if (preset == 0) {
        cfg.target_refresh_hz = 72;
        cfg.render_scale = 1.00f;
        cfg.sharpen_strength = 0.45f;
        cfg.auto_quality = false;
    } else if (preset == 1) {
        cfg.target_refresh_hz = 90;
        cfg.render_scale = 0.90f;
        cfg.sharpen_strength = 0.40f;
        cfg.auto_quality = true;
    } else {
        cfg.target_refresh_hz = 90;
        cfg.render_scale = 0.85f;
        cfg.sharpen_strength = 0.40f;
        cfg.auto_quality = true;
    }
}

void CycleTargetRefresh(VrConfig& cfg, int dir) {
    static constexpr int kRates[4] = {0, 90, 72, 80};
    int cur = 0;
    for (int i = 0; i < 4; ++i) if (cfg.target_refresh_hz == kRates[i]) cur = i;
    cur = (cur + dir + 4) % 4;
    cfg.target_refresh_hz = kRates[cur];
}

}  // namespace

VrMenu::VrMenu() : pixels_(static_cast<size_t>(kWidth) * kHeight, 0) {
    overlay_pose_.orientation = {0.0f, 0.0f, 0.0f, 1.0f};
    overlay_pose_.position = {0.0f, 0.0f, -1.45f};
}

void VrMenu::Toggle(const EyePoseState views[2]) {
    if (open_) {
        Close();
        return;
    }
    open_ = true;
    page_ = 0;
    selected_ = 0;
    scroll_top_ = 0;
    dirty_ = true;
    calib_hold_since_ = 0;
    calib_done_ = false;
    calib_failed_ = false;
    calib_wait_release_ = false;
    changed_since_open_ = false;
    prev_a_ = true;
    prev_b_ = true;

    if (views && views[0].valid && views[1].valid) {
        const Vec3 mid{
            0.5f * (views[0].pose.position.x + views[1].pose.position.x),
            0.5f * (views[0].pose.position.y + views[1].pose.position.y),
            0.5f * (views[0].pose.position.z + views[1].pose.position.z),
        };
        const Quat q0{views[0].pose.orientation.x, views[0].pose.orientation.y,
                      views[0].pose.orientation.z, views[0].pose.orientation.w};
        const Quat yaw = QuatYawOnly(q0);
        const Vec3 fwd = QuatRotate(yaw, {0.0f, 0.0f, -1.45f});
        overlay_pose_.orientation = {yaw.x, yaw.y, yaw.z, yaw.w};
        overlay_pose_.position = {mid.x + fwd.x, mid.y - 0.04f, mid.z + fwd.z};
    } else {
        overlay_pose_.orientation = {0.0f, 0.0f, 0.0f, 1.0f};
        overlay_pose_.position = {0.0f, 0.0f, -1.45f};
    }
}

void VrMenu::Close() {
    open_ = false;
    dirty_ = true;
}

void VrMenu::SetStatusMessage(const char* msg) {
    status_msg_ = msg ? msg : "";
    status_expire_tick_ = GetTickCount64() + 2500;
    dirty_ = true;
}

VrMenuActions VrMenu::Update(const XrControllerState& ctrl, VrConfig& cfg) {
    VrMenuActions act{};
    if (!open_) return act;

    const uint64_t now = GetTickCount64();

    int dir_y = 0;
    int dir_x = 0;
    if (ctrl.left_stick_y > 0.55f || (GetAsyncKeyState(VK_UP) & 0x8000) != 0) dir_y = -1;
    else if (ctrl.left_stick_y < -0.55f || (GetAsyncKeyState(VK_DOWN) & 0x8000) != 0) dir_y = +1;

    // Right stick left/right (plus keyboard arrows / A) changes values; left stick is scroll-only.
    if (ctrl.right_stick_x < -0.55f || (GetAsyncKeyState(VK_LEFT) & 0x8000) != 0) dir_x = -1;
    else if (ctrl.right_stick_x > 0.55f || (GetAsyncKeyState(VK_RIGHT) & 0x8000) != 0) dir_x = +1;

    const bool btn_a = ctrl.btn_a || ((GetAsyncKeyState(VK_RETURN) & 0x8000) != 0);
    const bool btn_b = ctrl.btn_b || ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0);

    bool step_y = false;
    if (dir_y == 0) {
        last_nav_dir_y_ = 0;
        next_repeat_y_ = 0;
    } else if (dir_y != last_nav_dir_y_) {
        last_nav_dir_y_ = dir_y;
        next_repeat_y_ = now + 220;
        step_y = true;
    } else if (now >= next_repeat_y_) {
        next_repeat_y_ = now + 95;
        step_y = true;
    }

    bool step_x = false;
    if (dir_x == 0) {
        last_nav_dir_x_ = 0;
        next_repeat_x_ = 0;
    } else if (dir_x != last_nav_dir_x_) {
        last_nav_dir_x_ = dir_x;
        next_repeat_x_ = now + 220;
        step_x = true;
    } else if (now >= next_repeat_x_) {
        next_repeat_x_ = now + 90;
        step_x = true;
    }

    const bool press_a = btn_a && !prev_a_;
    const bool press_b = btn_b && !prev_b_;
    prev_a_ = btn_a;
    prev_b_ = btn_b;

    if (page_ == 2) {
        // Manual arm calibration prompt.
        dirty_ = true;
        if (press_b) {
            page_ = 0;
            calib_hold_since_ = 0;
            return act;
        }
        const bool both = ctrl.left_trigger > 0.75f && ctrl.right_trigger > 0.75f
                       && ctrl.left_pose_valid && ctrl.right_pose_valid && head_pose_valid_;
        if (!both) {
            calib_hold_since_ = 0;
            // Redo: after a result, both triggers must be released before a new hold counts.
            if (ctrl.left_trigger < 0.3f && ctrl.right_trigger < 0.3f) calib_wait_release_ = false;
            return act;
        }
        if (calib_wait_release_) return act;
        if (calib_hold_since_ == 0) {
            calib_hold_since_ = now;
            return act;
        }
        if (now - calib_hold_since_ < 500) return act;
        calib_hold_since_ = 0;

        const Quat hq{head_pose_.orientation.x, head_pose_.orientation.y, head_pose_.orientation.z, head_pose_.orientation.w};
        const Quat body_yaw = QuatYawOnly(hq);
        const XrPosef* hp[2] = {&ctrl.left_grip_pose, &ctrl.right_grip_pose};
        float len[2] = {0.0f, 0.0f};
        float lat[2] = {0.0f, 0.0f};
        const Vec3 right_axis = QuatRotate(body_yaw, {1.0f, 0.0f, 0.0f});
        for (int h = 0; h < 2; ++h) {
            const float side = (h == 0) ? -1.0f : 1.0f;
            // Shoulders estimated from the HMD: 0.18 m down, half the shoulder width to each side, ShoulderBack behind.
            const Vec3 sh_off = QuatRotate(body_yaw, {side * 0.5f * cfg.shoulder_width, -0.18f, cfg.shoulder_back});
            const Quat cq{hp[h]->orientation.x, hp[h]->orientation.y, hp[h]->orientation.z, hp[h]->orientation.w};
            const Vec3 w_off = QuatRotate(cq, {0.0f, -0.005f, 0.105f});  // same wrist offset as the arm renderer
            const Vec3 v{hp[h]->position.x + w_off.x - head_pose_.position.x,
                         hp[h]->position.y + w_off.y - head_pose_.position.y,
                         hp[h]->position.z + w_off.z - head_pose_.position.z};
            const Vec3 d{v.x - sh_off.x, v.y - sh_off.y, v.z - sh_off.z};
            len[h] = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
            lat[h] = v.x * right_axis.x + v.y * right_axis.y + v.z * right_axis.z;
        }
        const float avg = 0.5f * (len[0] + len[1]);
        if (avg < 0.35f || avg > 0.90f || std::fabs(len[0] - len[1]) > 0.15f) {
            calib_failed_ = true;
            Log::Line("[arms] Manual calibration rejected: shoulder-to-wrist L=%.3f m R=%.3f m (stretch both arms out evenly)", len[0], len[1]);
            return act;
        }
        calib_failed_ = false;
        // Arm length shoulder->wrist; base model is 0.28 + 0.26 = 0.54 m, split kept at 28:26.
        cfg.arm_length_scale = std::clamp(std::round(avg / 0.54f * 100.0f) / 100.0f, 0.65f, 1.60f);
        const float sep = lat[1] - lat[0];
        if (sep > 0.24f && sep < 0.70f) {
            cfg.shoulder_width = std::clamp(std::round(sep * 100.0f) / 100.0f, 0.26f, 0.50f);
        }
        cfg.shoulder_drop = 0.18f;
        cfg.arm_length_calibrated = true;
        cfg.arms_visible = true;
        calib_len_ = avg;
        calib_width_ = cfg.shoulder_width;
        calib_scale_ = cfg.arm_length_scale;
        calib_done_ = true;
        calib_wait_release_ = true;
        act.arm_calib_saved = true;
        Log::Line("[arms] Manual calibration: shoulder-to-wrist L=%.3f m R=%.3f m -> ArmLengthScale=%.2f (upper %.3f m, forearm %.3f m), ShoulderWidth=%.2f m, ShoulderDrop=0.18, ArmLengthCalibrated=1",
                  len[0], len[1], cfg.arm_length_scale, 0.28f * cfg.arm_length_scale, 0.26f * cfg.arm_length_scale, cfg.shoulder_width);
        act.arm_calib_haptic = true;
        act.config_changed = true;
        return act;
    }

    if (press_b) {
        if (page_ == 1) {
            page_ = 0;
            MenuEntry mv[kMainCount]{};
            const int mc = BuildMainView(cfg, mv);
            selected_ = 0;
            for (int i = 0; i < mc; ++i) if (mv[i].id == ITEM_MAIN_ADVANCED) selected_ = i;
            scroll_top_ = 0;
            dirty_ = true;
            return act;
        }
        Close();
        return act;
    }

    MenuEntry main_view[kMainCount]{};
    const int main_count = BuildMainView(cfg, main_view);
    const MenuEntry* entries = (page_ == 0) ? main_view : kAdvEntries;
    const int count = (page_ == 0) ? main_count : kAdvCount;
    if (selected_ >= count) selected_ = count - 1;
    auto main_index_of = [&](int id) {
        for (int i = 0; i < main_count; ++i) if (main_view[i].id == id) return i;
        return 0;
    };

    if (step_y) {
        int next = selected_;
        for (int tries = 0; tries < count; ++tries) {
            next = (next + dir_y + count) % count;
            if (!entries[next].is_header) break;
        }
        selected_ = next;
        if (page_ == 1) {
            if (selected_ < scroll_top_) scroll_top_ = selected_;
            else if (selected_ >= scroll_top_ + kAdvVisibleRows) scroll_top_ = selected_ - kAdvVisibleRows + 1;
        }
        dirty_ = true;
    }

    const int cur_id = entries[std::clamp(selected_, 0, count - 1)].id;

    if ((press_a || step_x) && DisabledReason(cur_id, cfg) == nullptr) {
        const int delta = step_x ? dir_x : +1;
        bool changed = false;

        switch (cur_id) {
            case ITEM_MAIN_RECENTER:
                if (press_a) {
                    act.recenter_requested = true;
                    SetStatusMessage("RECENTERED & CALIBRATED!");
                }
                break;
            case ITEM_MAIN_TARGET_FPS:
            case ITEM_TARGET_FPS:
                CycleTargetRefresh(cfg, delta);
                changed = true;
                break;
            case ITEM_MAIN_QUALITY: {
                int p = DetectQualityPreset(cfg);
                if (p == 3) p = (delta > 0) ? 0 : 2;
                else p = (p + delta + 3) % 3;
                ApplyQualityPreset(cfg, p);
                changed = true;
                break;
            }
            case ITEM_MAIN_BIKE_SMOOTH:
                cfg.bike_smoothing = !cfg.bike_smoothing;
                changed = true;
                break;
            case ITEM_MAIN_CAM_SMOOTH:
            case ITEM_CAM_SMOOTH:
                cfg.camera_smoothing = std::clamp(cfg.camera_smoothing + delta, 0, 3);
                if (cfg.camera_smoothing == 0) cfg.camera_shake_scale = 1.0f;
                else if (cfg.camera_smoothing == 1) cfg.camera_shake_scale = 0.60f;
                else if (cfg.camera_smoothing == 2) cfg.camera_shake_scale = 0.35f;
                else cfg.camera_shake_scale = 0.15f;
                changed = true;
                break;
            case ITEM_GRAB_BARS:
                cfg.grab_bars = !cfg.grab_bars;
                Log::Line("[menu] GrabBars -> %d (ArmMode=%s)",
                          cfg.grab_bars ? 1 : 0,
                          cfg.arm_mode == 2 ? "ingame_tracked" : (cfg.arm_mode == 1 ? "ingame" : "generated"));
                changed = true;
                break;
            case ITEM_MAIN_CALIB_ARMS:
                if (press_a && (cfg.arm_mode == 2 || cfg.arm_mode == 0)) {
                    page_ = 2;
                    calib_hold_since_ = 0;
                    calib_done_ = false;
                    calib_failed_ = false;
                    calib_wait_release_ = false;
                    dirty_ = true;
                }
                break;
            case ITEM_MAIN_ARMS: {
                // Cycle: 1 (In-Game On Bars) -> 2 (In-Game Tracked) -> 0 (Simple VR Boxes)
                static constexpr int kOrder[3] = {1, 2, 0};
                int idx = (cfg.arm_mode == 2) ? 1 : (cfg.arm_mode == 0 ? 2 : 0);
                idx = (idx + (delta < 0 ? 2 : 1)) % 3;
                cfg.arm_mode = kOrder[idx];
                if (cfg.arm_mode == 0) {
                    cfg.arms_visible = true;
                    cfg.hands_visible = true;
                    cfg.grab_bars = true;
                } else if (cfg.arm_mode == 2) {
                    cfg.arms_visible = false;
                    cfg.hands_visible = false;
                    cfg.grab_bars = true;
                } else {
                    cfg.arms_visible = false;
                    cfg.hands_visible = false;
                    cfg.grab_bars = false;
                }
                const char* mname = (cfg.arm_mode == 2) ? "ingame_tracked"
                                  : (cfg.arm_mode == 1) ? "ingame" : "generated";
                Log::Line("[menu] Arms -> %s (hands=%d arms=%d grab=%d)",
                          mname, cfg.hands_visible ? 1 : 0, cfg.arms_visible ? 1 : 0, cfg.grab_bars ? 1 : 0);
                changed = true;
                break;
            }

            case ITEM_MAIN_WORLD_SCALE:
            case ITEM_WORLD_SCALE:
                cfg.world_scale = std::clamp(cfg.world_scale + delta * 0.05f, 0.30f, 2.00f);
                changed = true;
                break;
            case ITEM_MAIN_ADVANCED:
                if (press_a) {
                    page_ = 1;
                    selected_ = 0;
                    scroll_top_ = 0;
                    dirty_ = true;
                }
                break;
            case ITEM_MAIN_RESUME:
                if (press_a) {
                    act.save_requested = true;
                    Close();
                }
                break;
            case ITEM_ADV_BACK:
                if (press_a) {
                    page_ = 0;
                    selected_ = main_index_of(ITEM_MAIN_ADVANCED);
                    scroll_top_ = 0;
                    dirty_ = true;
                }
                break;
            case ITEM_AUTO_QUALITY:
                cfg.auto_quality = !cfg.auto_quality;
                changed = true;
                break;
            case ITEM_RENDER_SCALE:
                cfg.render_scale = std::clamp(cfg.render_scale + delta * 0.05f, 0.65f, 1.30f);
                changed = true;
                break;
            case ITEM_GAME_AA:
                cfg.game_anti_aliasing = (cfg.game_anti_aliasing + delta + 4) % 4;
                changed = true;
                break;
            case ITEM_SHARPEN:
                cfg.sharpen_strength = std::clamp(cfg.sharpen_strength + delta * 0.05f, 0.0f, 1.0f);
                changed = true;
                break;
            case ITEM_FXAA:
                cfg.fxaa_enabled = !cfg.fxaa_enabled;
                changed = true;
                break;
            case ITEM_AUTO_SWITCH:
                cfg.auto_switch_vr = !cfg.auto_switch_vr;
                changed = true;
                break;
            case ITEM_FPS_OVERLAY:
                cfg.show_fps_overlay = !cfg.show_fps_overlay;
                changed = true;
                break;
            case ITEM_IPD_SCALE:
                cfg.ipd_scale = std::clamp(cfg.ipd_scale + delta * 0.05f, 0.50f, 2.00f);
                changed = true;
                break;
            case ITEM_FOV_MUL:
                cfg.fov_multiplier = std::clamp(cfg.fov_multiplier + delta * 0.02f, 0.80f, 1.25f);
                changed = true;
                break;
            case ITEM_SEAT_FWD:
                cfg.seat_offset_forward = std::clamp(cfg.seat_offset_forward + delta * 0.02f, -0.50f, 0.50f);
                changed = true;
                break;
            case ITEM_SEAT_UP:
                cfg.seat_offset_up = std::clamp(cfg.seat_offset_up + delta * 0.02f, -0.50f, 0.50f);
                changed = true;
                break;

            case ITEM_HORIZON_LOCK:
                cfg.horizon_lock = std::clamp(cfg.horizon_lock + delta * 0.10f, 0.0f, 1.0f);
                changed = true;
                break;
            case ITEM_VIGNETTE:
                cfg.vignette_strength = std::clamp(cfg.vignette_strength + delta * 0.10f, 0.0f, 1.0f);
                changed = true;
                break;

            case ITEM_GRAB_GRIP_MODE:
                cfg.grab_grip_mode = (cfg.grab_grip_mode == 0) ? 1 : 0;
                changed = true;
                break;
            case ITEM_GRAB_RADIUS:
                cfg.grab_radius = std::clamp(cfg.grab_radius + delta * 0.01f, 0.06f, 0.30f);
                changed = true;
                break;
            case ITEM_GRAB_STEER_SENS:
                cfg.grab_steer_sensitivity = std::clamp(cfg.grab_steer_sensitivity + delta * 0.05f, 0.30f, 2.00f);
                changed = true;
                break;
            case ITEM_GRAB_STEER_RANGE:
                cfg.grab_steer_range_deg = std::clamp(cfg.grab_steer_range_deg + delta * 2.0f, 10.0f, 60.0f);
                changed = true;
                break;
            case ITEM_GRAB_TWIST:
                cfg.grab_twist_throttle = !cfg.grab_twist_throttle;
                changed = true;
                break;
            case ITEM_TWIST_BRAKE:
                cfg.twist_brake = !cfg.twist_brake;
                changed = true;
                break;
            case ITEM_TWIST_BRAKE_STRENGTH:
                cfg.twist_brake_strength = std::clamp(cfg.twist_brake_strength + delta * 0.10f, 0.20f, 1.50f);
                changed = true;
                break;
            case ITEM_GRAB_REAR_BRAKE: {
                static const char* kRb[4] = {"X", "Y", "A", "B"};
                int idx = 0;
                for (int i = 0; i < 4; ++i) if (cfg.grab_rear_brake == kRb[i]) idx = i;
                cfg.grab_rear_brake = kRb[(idx + delta + 4) % 4];
                changed = true;
                break;
            }
            case ITEM_LEAN_TURN:
                cfg.lean_to_turn_enabled = !cfg.lean_to_turn_enabled;
                changed = true;
                break;
            case ITEM_HANDLEBAR:
                cfg.handlebar_mode_enabled = !cfg.handlebar_mode_enabled;
                changed = true;
                break;
            case ITEM_OVERRIDE_PAD:
                cfg.controller_override_real_pad = !cfg.controller_override_real_pad;
                changed = true;
                break;

            case ITEM_HAPTICS:
                cfg.haptics_intensity = std::clamp(cfg.haptics_intensity + delta * 0.10f, 0.0f, 1.0f);
                changed = true;
                break;
            case ITEM_HAPTICS_ENGINE:
                cfg.haptics_engine_strength = std::clamp(cfg.haptics_engine_strength + delta * 0.05f, 0.0f, 1.0f);
                changed = true;
                break;
            case ITEM_HAPTICS_KERB:
                cfg.haptics_kerb_strength = std::clamp(cfg.haptics_kerb_strength + delta * 0.05f, 0.0f, 1.0f);
                changed = true;
                break;
            case ITEM_HAPTICS_SLIP:
                cfg.haptics_slip_strength = std::clamp(cfg.haptics_slip_strength + delta * 0.05f, 0.0f, 1.0f);
                changed = true;
                break;
            case ITEM_HAPTICS_LANDING:
                cfg.haptics_landing_strength = std::clamp(cfg.haptics_landing_strength + delta * 0.05f, 0.0f, 1.0f);
                changed = true;
                break;
            case ITEM_SHOW_CONTROLS_TIP:
                if (press_a) {
                    act.show_controls_tip_requested = true;
                    Close();
                }
                break;
            case ITEM_ADV_SAVE:
                if (press_a) {
                    act.save_requested = true;
                    SetStatusMessage("SAVED TO TT3VR.INI!");
                }
                break;
            default:
                break;
        }

        if (changed) {
            act.config_changed = true;
            changed_since_open_ = true;
            dirty_ = true;
        }
    }

    return act;
}

void VrMenu::DrawRect(int x, int y, int w, int h, uint32_t color) {
    const int x0 = std::max(0, x);
    const int y0 = std::max(0, y);
    const int x1 = std::min<int>(kWidth, x + w);
    const int y1 = std::min<int>(kHeight, y + h);
    for (int py = y0; py < y1; ++py) {
        uint32_t* row = pixels_.data() + static_cast<size_t>(py) * kWidth;
        for (int px = x0; px < x1; ++px) row[px] = color;
    }
}

void VrMenu::DrawRectOutline(int x, int y, int w, int h, int t, uint32_t color) {
    DrawRect(x, y, w, t, color);
    DrawRect(x, y + h - t, w, t, color);
    DrawRect(x, y, t, h, color);
    DrawRect(x + w - t, y, t, h, color);
}

void VrMenu::DrawChar(int x, int y, char ch, int scale, uint32_t color) {
    unsigned char uc = static_cast<unsigned char>(ch);
    if (uc >= 'a' && uc <= 'z') uc = static_cast<unsigned char>(uc - 'a' + 'A');
    if (uc < 32 || uc > 95) uc = '?';
    const uint8_t* glyph = kFont5x7[uc - 32];
    for (int gy = 0; gy < 7; ++gy) {
        const uint8_t bits = glyph[gy];
        for (int gx = 0; gx < 5; ++gx) {
            if ((bits & (1u << (4 - gx))) != 0) {
                DrawRect(x + gx * scale, y + gy * scale, scale, scale, color);
            }
        }
    }
}

void VrMenu::DrawText(int x, int y, const char* text, int scale, uint32_t color) {
    if (!text) return;
    int cx = x;
    const int step = 6 * scale;
    for (const char* p = text; *p; ++p) {
        DrawChar(cx, y, *p, scale, color);
        cx += step;
    }
}


// ---- Arm calibration demo illustration (procedural, anti-aliased) ----
struct Col { float r, g, b; };
inline Col MkCol(uint8_t r, uint8_t g, uint8_t b) { return {static_cast<float>(r), static_cast<float>(g), static_cast<float>(b)}; }
inline Col MixCol(Col a, Col b, float t) { t = std::clamp(t, 0.0f, 1.0f); return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }

void VrMenuPutPixel(uint32_t* px, int x, int y, Col c, float a) {
    if (a <= 0.0f || x < 0 || y < 0 || x >= static_cast<int>(VrMenu::kWidth) || y >= static_cast<int>(VrMenu::kHeight)) return;
    a = std::min(a, 1.0f);
    uint32_t& d = px[static_cast<size_t>(y) * VrMenu::kWidth + x];
    const float dr = static_cast<float>(d & 0xFF), dg = static_cast<float>((d >> 8) & 0xFF), db = static_cast<float>((d >> 16) & 0xFF);
    const uint32_t r = static_cast<uint32_t>(dr + (c.r - dr) * a + 0.5f);
    const uint32_t g = static_cast<uint32_t>(dg + (c.g - dg) * a + 0.5f);
    const uint32_t b = static_cast<uint32_t>(db + (c.b - db) * a + 0.5f);
    d = (d & 0xFF000000u) | r | (g << 8) | (b << 16);
}

// Signed-distance coverage helpers (1 px anti-aliased edge).
inline float Cov(float sd) { return std::clamp(0.5f - sd, 0.0f, 1.0f); }

void FillDisc(uint32_t* px, float cx, float cy, float r, Col c, float alpha = 1.0f) {
    const int x0 = static_cast<int>(std::floor(cx - r - 1)), x1 = static_cast<int>(std::ceil(cx + r + 1));
    const int y0 = static_cast<int>(std::floor(cy - r - 1)), y1 = static_cast<int>(std::ceil(cy + r + 1));
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            const float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            VrMenuPutPixel(px, x, y, c, Cov(std::sqrt(dx * dx + dy * dy) - r) * alpha);
        }
}

void Ring(uint32_t* px, float cx, float cy, float r, float t, Col c, float alpha = 1.0f) {
    const int x0 = static_cast<int>(std::floor(cx - r - t - 1)), x1 = static_cast<int>(std::ceil(cx + r + t + 1));
    const int y0 = static_cast<int>(std::floor(cy - r - t - 1)), y1 = static_cast<int>(std::ceil(cy + r + t + 1));
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            const float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            VrMenuPutPixel(px, x, y, c, Cov(std::fabs(std::sqrt(dx * dx + dy * dy) - r) - t * 0.5f) * alpha);
        }
}

// Capsule: thick line segment with round caps.
void Capsule(uint32_t* px, float ax, float ay, float bx, float by, float r, Col c, float alpha = 1.0f) {
    const float minx = std::min(ax, bx) - r - 1, maxx = std::max(ax, bx) + r + 1;
    const float miny = std::min(ay, by) - r - 1, maxy = std::max(ay, by) + r + 1;
    const float vx = bx - ax, vy = by - ay;
    const float len2 = std::max(vx * vx + vy * vy, 1e-6f);
    for (int y = static_cast<int>(std::floor(miny)); y <= static_cast<int>(std::ceil(maxy)); ++y)
        for (int x = static_cast<int>(std::floor(minx)); x <= static_cast<int>(std::ceil(maxx)); ++x) {
            const float wx = x + 0.5f - ax, wy = y + 0.5f - ay;
            const float t = std::clamp((wx * vx + wy * vy) / len2, 0.0f, 1.0f);
            const float dx = wx - vx * t, dy = wy - vy * t;
            VrMenuPutPixel(px, x, y, c, Cov(std::sqrt(dx * dx + dy * dy) - r) * alpha);
        }
}

void RoundRect(uint32_t* px, float cx, float cy, float hw, float hh, float rad, Col c, float alpha = 1.0f) {
    for (int y = static_cast<int>(std::floor(cy - hh - 1)); y <= static_cast<int>(std::ceil(cy + hh + 1)); ++y)
        for (int x = static_cast<int>(std::floor(cx - hw - 1)); x <= static_cast<int>(std::ceil(cx + hw + 1)); ++x) {
            const float qx = std::fabs(x + 0.5f - cx) - (hw - rad), qy = std::fabs(y + 0.5f - cy) - (hh - rad);
            const float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f);
            const float sd = std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - rad;
            VrMenuPutPixel(px, x, y, c, Cov(sd) * alpha);
        }
}

// Side-profile demo figure (facing right, toward the instructions). anim_t: seconds. held: trigger-hold progress 0..1.
void DrawCalibFigure(uint32_t* px, float cx, float cy, float anim_t, float held, bool success) {
    const Col body = MkCol(150, 200, 245);
    const Col body_dark = MkCol(96, 150, 210);
    const Col far_arm = MkCol(78, 120, 172);
    const Col suit = MkCol(38, 52, 78);
    const Col accent = MkCol(200, 40, 40);
    const Col ctrl_body = MkCol(28, 32, 42);
    const Col ctrl_edge = MkCol(120, 140, 170);
    const float pulse = 0.5f + 0.5f * std::sin(anim_t * 6.2831853f * 1.1f);
    const Col trig = MixCol(MkCol(255, 170, 40), MkCol(255, 240, 170), pulse);
    const Col tc = (success || held > 0.0f) ? MkCol(105, 240, 174) : trig;

    FillDisc(px, cx, cy + 10, 150, MkCol(20, 36, 62), 0.85f);
    Ring(px, cx, cy + 10, 150, 2.0f, MkCol(56, 130, 210), 0.7f);

    // Arms swing from hanging down to straight forward (to the right) at shoulder height.
    const float period = 3.2f;
    float ph = std::fmod(anim_t, period) / period;
    float raise;
    if (success) raise = 1.0f;
    else if (ph < 0.45f) { const float u = ph / 0.45f; raise = u * u * (3.0f - 2.0f * u); }
    else raise = 1.0f;
    // Shoulder angle from straight down: 0 deg = down, 90 deg = straight forward.
    const float ang = raise * 1.5707963f;
    const float ca = std::cos(ang), sa = std::sin(ang);

    const float bx = cx - 48.0f;            // body centre (profile), leaves room for the arms to the right
    const float sh_x = bx + 2.0f, sh_y = cy - 30.0f;
    const float upper = 50.0f, fore = 50.0f;

    auto draw_arm = [&](float ox, float oy, Col col, Col glove, bool controller) {
        const float sx = sh_x + ox, sy = sh_y + oy;
        const float ex = sx + sa * upper, ey = sy + ca * upper;
        const float hx = ex + sa * fore, hy = ey + ca * fore;
        FillDisc(px, sx, sy, 14, col);
        Capsule(px, sx, sy, ex, ey, 10.5f, col);
        FillDisc(px, ex, ey, 9.5f, col);
        Capsule(px, ex, ey, hx, hy, 9.0f, col);
        FillDisc(px, hx, hy, 12.5f, glove);
        if (!controller) return;
        // Controller in profile: handle continues down from the fist (along the forearm's perpendicular,
        // i.e. downward when the arm is forward), tracking ring at the front, trigger on the front face.
        // Handle direction: rotate the arm direction by -90 deg so it points down when arm points right.
        const float hdx = -ca, hdy = sa;   // perpendicular, downward when arm points right (+x)
        const float gx = hx + hdx * 8.0f, gy = hy + hdy * 8.0f;
        Capsule(px, gx, gy, gx + hdx * 24.0f, gy + hdy * 24.0f, 6.5f, ctrl_body);
        const float rx = hx + sa * 12.0f, ry = hy + ca * 12.0f - 6.0f;
        Ring(px, rx, ry, 13.0f, 4.5f, ctrl_edge);
        FillDisc(px, rx, ry, 10.0f, ctrl_body);
        // Trigger: front face of the handle, highlighted and pulsing.
        const float tx = hx + sa * 13.0f + hdx * 12.0f, ty = hy + ca * 13.0f + hdy * 12.0f;
        if (!success && held <= 0.0f) Ring(px, tx, ty, 6.0f + 4.0f * pulse, 2.0f, tc, 0.55f * (1.0f - pulse) + 0.15f);
        FillDisc(px, tx, ty, 5.0f, tc);
    };

    // Legs (profile: slight stride), boots point right
    Capsule(px, bx - 4, cy + 62, bx - 10, cy + 134, 12, body_dark);
    Capsule(px, bx + 6, cy + 62, bx + 10, cy + 134, 12, body);
    RoundRect(px, bx - 4, cy + 140, 18, 7, 6, suit);
    RoundRect(px, bx + 17, cy + 140, 18, 7, 6, suit);

    // Far arm behind the torso
    draw_arm(-7.0f, 2.0f, far_arm, MkCol(24, 28, 36), false);

    // Torso profile with side stripe
    RoundRect(px, bx, cy + 18, 27, 58, 20, suit);
    Capsule(px, bx + 4, cy - 20, bx + 4, cy + 56, 3.5f, accent);
    // Neck, head, visor and chin facing right
    Capsule(px, bx, cy - 36, bx + 1, cy - 50, 9, body_dark);
    FillDisc(px, bx + 2, cy - 74, 29, body);
    RoundRect(px, bx + 15, cy - 77, 15, 8, 6, MkCol(20, 30, 50));   // visor toward the right
    RoundRect(px, bx + 4, cy - 99, 18, 5, 4, accent);
    FillDisc(px, bx + 30, cy - 66, 4.0f, body);                      // nose/chin hint

    // Near arm in front of the torso, with the controller
    draw_arm(0.0f, 0.0f, body, MkCol(30, 34, 44), true);

    // Forward arrow above the outstretched hand
    if (raise > 0.98f && !success) {
        const float ax0 = bx + 118.0f, ax1 = bx + 160.0f, ay = sh_y - 44.0f;
        Capsule(px, ax0, ay, ax1, ay, 2.5f, MkCol(255, 213, 79), 0.9f);
        Capsule(px, ax1, ay, ax1 - 10.0f, ay - 8.0f, 2.5f, MkCol(255, 213, 79), 0.9f);
        Capsule(px, ax1, ay, ax1 - 10.0f, ay + 8.0f, 2.5f, MkCol(255, 213, 79), 0.9f);
    }

    // Small front-view inset (top-left): hands shoulder-width apart, controllers as circles facing the viewer.
    {
        const float ix = cx - 104.0f, iy = cy - 104.0f;
        FillDisc(px, ix, iy, 44.0f, MkCol(12, 20, 34), 0.95f);
        Ring(px, ix, iy, 44.0f, 2.0f, MkCol(56, 130, 210), 0.8f);
        FillDisc(px, ix, iy - 22.0f, 9.0f, body);
        RoundRect(px, ix, iy + 4.0f, 17.0f, 17.0f, 8.0f, suit);
        for (int s = -1; s <= 1; s += 2) {
            const float hx = ix + s * 17.0f, hy = iy - 2.0f + (1.0f - raise) * 22.0f;
            Capsule(px, ix + s * 15.0f, iy - 10.0f, hx, hy, 4.5f, body);
            FillDisc(px, hx, hy, 8.0f, ctrl_body);
            Ring(px, hx, hy, 8.0f, 2.0f, ctrl_edge);
            FillDisc(px, hx, hy, 3.0f, tc);
        }
    }

    if (success) {
        const float bxx = cx + 105, by = cy + 105;
        FillDisc(px, bxx, by, 34, MkCol(10, 14, 22));
        FillDisc(px, bxx, by, 30, MkCol(46, 190, 120));
        Capsule(px, bxx - 14, by + 1, bxx - 4, by + 12, 4.5f, MkCol(255, 255, 255));
        Capsule(px, bxx - 4, by + 12, bxx + 16, by - 11, 4.5f, MkCol(255, 255, 255));
    }
}
const uint32_t* VrMenu::RenderArmCalibration(const VrConfig& cfg) {
    DrawRect(0, 0, kWidth, kHeight, RGBA(10, 14, 22, 240));
    DrawRectOutline(0, 0, kWidth, kHeight, 4, RGBA(56, 152, 255, 255));
    DrawRect(4, 4, kWidth - 8, 50, RGBA(20, 44, 82, 255));
    DrawText(22, 18, "TT3 VR  -  CALIBRATE ARMS", 2, RGBA(255, 255, 255));

    const uint64_t now = GetTickCount64();
    const float anim_t = static_cast<float>(now % 1000000ULL) / 1000.0f;
    const float prog = calib_hold_since_ ? std::clamp(static_cast<float>(now - calib_hold_since_) / 500.0f, 0.0f, 1.0f) : 0.0f;
    // Demo figure on the left, instructions on the right.
    DrawCalibFigure(pixels_.data(), 190.0f, 350.0f, anim_t, calib_done_ ? 1.0f : prog, calib_done_);

    auto centre_text = [&](int x0, int x1, int y, const char* t, int scale, uint32_t col) {
        const int w = static_cast<int>(std::strlen(t)) * 6 * scale - scale;
        DrawText(x0 + (x1 - x0 - w) / 2, y, t, scale, col);
    };
    const int rx0 = 372, rx1 = kWidth - 20;
    char line[96]{};
    if (calib_done_) {
        centre_text(rx0, rx1, 150, "ARMS CALIBRATED", 3, RGBA(105, 240, 174));
        std::snprintf(line, sizeof(line), "ARM LENGTH %.2f M", calib_len_);
        centre_text(rx0, rx1, 215, line, 2, RGBA(225, 235, 248));
        std::snprintf(line, sizeof(line), "(SCALE %.2f)", calib_scale_);
        centre_text(rx0, rx1, 243, line, 2, RGBA(225, 235, 248));
        std::snprintf(line, sizeof(line), "SHOULDER WIDTH %.2f M", calib_width_);
        centre_text(rx0, rx1, 285, line, 2, RGBA(225, 235, 248));
        centre_text(rx0, rx1, 330, "SAVED TO TT3VR.INI", 2, RGBA(160, 185, 215));
        centre_text(rx0, rx1, 420, "HOLD BOTH TRIGGERS", 2, RGBA(255, 213, 79));
        centre_text(rx0, rx1, 446, "AGAIN TO REDO", 2, RGBA(255, 213, 79));
        centre_text(rx0, rx1, 490, "B: DONE", 2, RGBA(255, 213, 79));
    } else {
        centre_text(rx0, rx1, 120, "STRETCH BOTH ARMS", 3, RGBA(255, 255, 255));
        centre_text(rx0, rx1, 154, "STRAIGHT OUT IN", 3, RGBA(255, 255, 255));
        centre_text(rx0, rx1, 188, "FRONT", 3, RGBA(255, 255, 255));
        centre_text(rx0, rx1, 236, "AND PRESS BOTH TRIGGERS", 2, RGBA(255, 213, 79));
        centre_text(rx0, rx1, 270, "HOLD FOR HALF A SECOND", 2, RGBA(190, 210, 235));
        DrawRect(rx0, 320, rx1 - rx0, 26, RGBA(24, 34, 52, 255));
        DrawRect(rx0, 320, static_cast<int>((rx1 - rx0) * prog), 26, RGBA(105, 240, 174, 255));
        DrawRectOutline(rx0, 320, rx1 - rx0, 26, 2, RGBA(56, 130, 210, 255));
        if (calib_failed_) {
            centre_text(rx0, rx1, 366, "COULDN'T MEASURE -", 2, RGBA(255, 138, 128));
            centre_text(rx0, rx1, 392, "STRETCH BOTH ARMS OUT EVENLY", 2, RGBA(255, 138, 128));
        }
        std::snprintf(line, sizeof(line), "CURRENT: ARM SCALE %.2f", cfg.arm_length_scale);
        centre_text(rx0, rx1, 440, line, 2, RGBA(160, 185, 215));
        std::snprintf(line, sizeof(line), "SHOULDER WIDTH %.2f M%s", cfg.shoulder_width, cfg.arm_length_calibrated ? "  (CALIBRATED)" : "");
        centre_text(rx0, rx1, 468, line, 2, RGBA(160, 185, 215));
        centre_text(rx0, rx1, 520, "B: CANCEL", 2, RGBA(255, 213, 79));
    }
    return pixels_.data();
}

const uint32_t* VrMenu::Render(const VrConfig& cfg, bool gameplay_vr_active, const char* state_label) {
    if (page_ == 2) return RenderArmCalibration(cfg);
    DrawRect(0, 0, kWidth, kHeight, RGBA(10, 14, 22, 240));
    DrawRectOutline(0, 0, kWidth, kHeight, 4, RGBA(56, 152, 255, 255));

    // Header
    DrawRect(4, 4, kWidth - 8, 50, RGBA(20, 44, 82, 255));
    DrawText(22, 18, page_ == 0 ? "TT3 VR  -  QUICK SETTINGS" : "TT3 VR  -  ADVANCED SETTINGS", 2, RGBA(255, 255, 255));
    const char* mode_txt = gameplay_vr_active ? "STEREO VR" : "2D CINEMA";
    DrawText(kWidth - 155, 18, mode_txt, 2, gameplay_vr_active ? RGBA(105, 240, 174) : RGBA(255, 213, 79));

    MenuEntry main_view[kMainCount]{};
    const int main_count = BuildMainView(cfg, main_view);
    const MenuEntry* entries = (page_ == 0) ? main_view : kAdvEntries;
    const int count = (page_ == 0) ? main_count : kAdvCount;
    const int vis_rows = (page_ == 0) ? main_count : kAdvVisibleRows;
    const int row_h_main = (main_count > 10) ? 42 : 46;
    const int start_y = 66;
    const int row_h = (page_ == 0) ? row_h_main : 31;

    const int max_top = std::max(0, count - vis_rows);
    scroll_top_ = std::clamp(scroll_top_, 0, max_top);
    const int vis_end = std::min(count, scroll_top_ + vis_rows);

    char valbuf[64]{};
    for (int i = scroll_top_; i < vis_end; ++i) {
        const int ry = start_y + (i - scroll_top_) * row_h;
        const MenuEntry& e = entries[i];
        const bool sel = (i == selected_);

        if (e.is_header) {
            DrawRect(14, ry + 2, kWidth - 40, row_h - 4, RGBA(18, 30, 50, 220));
            DrawText(24, ry + 8, e.label, 2, RGBA(110, 195, 255));
            continue;
        }

        if (sel) {
            DrawRect(14, ry, kWidth - 40, row_h - 4, RGBA(40, 92, 158, 235));
            DrawRect(14, ry, 6, row_h - 4, RGBA(100, 220, 255, 255));
        } else if ((i & 1) == 1) {
            DrawRect(14, ry, kWidth - 40, row_h - 4, RGBA(20, 26, 38, 175));
        }

        const char* dis_reason = DisabledReason(e.id, cfg);
        const bool disabled = (dis_reason != nullptr);
        const int text_y = ry + (row_h - 18) / 2;
        const uint32_t lbl_col = disabled
            ? (sel ? RGBA(155, 165, 180) : RGBA(110, 122, 140))
            : (sel ? RGBA(255, 255, 255) : RGBA(215, 225, 238));
        DrawText(28, text_y, e.label, 2, lbl_col);

        valbuf[0] = '\0';
        uint32_t val_col = RGBA(130, 210, 255);
        switch (e.id) {
            case ITEM_MAIN_RECENTER:
                std::snprintf(valbuf, sizeof(valbuf), "[ PRESS A ]");
                val_col = RGBA(105, 240, 174);
                break;
            case ITEM_MAIN_TARGET_FPS:
            case ITEM_TARGET_FPS:
                if (cfg.target_refresh_hz == 0) std::snprintf(valbuf, sizeof(valbuf), "< AUTO >");
                else std::snprintf(valbuf, sizeof(valbuf), "< %d HZ >", cfg.target_refresh_hz);
                val_col = RGBA(105, 240, 174);
                break;
            case ITEM_MAIN_QUALITY: {
                static const char* kQ[4] = {"72HZ SWEET SPOT", "90HZ BALANCED", "90HZ PERF", "CUSTOM"};
                const int p = DetectQualityPreset(cfg);
                std::snprintf(valbuf, sizeof(valbuf), "< %s >", kQ[p]);
                val_col = (p == 0 || p == 1) ? RGBA(105, 240, 174) : RGBA(255, 213, 79);
                break;
            }
            case ITEM_MAIN_BIKE_SMOOTH:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.bike_smoothing ? "ON" : "OFF");
                val_col = cfg.bike_smoothing ? RGBA(105, 240, 174) : RGBA(255, 138, 128);
                break;
            case ITEM_MAIN_CAM_SMOOTH:
            case ITEM_CAM_SMOOTH: {
                static const char* kS[4] = {"OFF", "LOW", "MED", "HIGH"};
                std::snprintf(valbuf, sizeof(valbuf), "< %s >", kS[std::clamp(cfg.camera_smoothing, 0, 3)]);
                val_col = cfg.camera_smoothing > 0 ? RGBA(105, 240, 174) : RGBA(180, 190, 205);
                break;
            }
            case ITEM_MAIN_CALIB_ARMS:
                if (cfg.arm_mode != 2 && cfg.arm_mode != 0) {
                    std::snprintf(valbuf, sizeof(valbuf), "N/A");
                    val_col = RGBA(110, 122, 140);
                } else {
                    std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.arm_length_calibrated ? "[ PRESS A ] DONE" : "[ PRESS A ]");
                    val_col = RGBA(105, 240, 174);
                }
                break;
            case ITEM_MAIN_ARMS: {
                const char* label = (cfg.arm_mode == 2) ? "IN-GAME TRACKED"
                                  : (cfg.arm_mode == 1) ? "IN-GAME (ON BARS)" : "SIMPLE VR BOXES";
                std::snprintf(valbuf, sizeof(valbuf), "< %s >", label);
                val_col = (cfg.arm_mode == 2) ? RGBA(105, 240, 174)
                        : (cfg.arm_mode == 1) ? RGBA(120, 210, 255) : RGBA(255, 213, 79);
                break;
            }
            case ITEM_MAIN_WORLD_SCALE:
            case ITEM_WORLD_SCALE:
                std::snprintf(valbuf, sizeof(valbuf), "< %.2fX >", cfg.world_scale);
                break;
            case ITEM_MAIN_ADVANCED:
                std::snprintf(valbuf, sizeof(valbuf), "[ OPEN ]");
                val_col = RGBA(255, 213, 79);
                break;
            case ITEM_MAIN_RESUME:
                std::snprintf(valbuf, sizeof(valbuf), "[ PRESS A ]");
                val_col = RGBA(105, 240, 174);
                break;
            case ITEM_ADV_BACK:
                std::snprintf(valbuf, sizeof(valbuf), "[ PRESS A ]");
                val_col = RGBA(255, 213, 79);
                break;
            case ITEM_AUTO_QUALITY:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.auto_quality ? "ON" : "OFF");
                val_col = cfg.auto_quality ? RGBA(105, 240, 174) : RGBA(255, 138, 128);
                break;
            case ITEM_RENDER_SCALE:
                std::snprintf(valbuf, sizeof(valbuf), "< %d%% >", static_cast<int>(cfg.render_scale * 100.0f + 0.5f));
                break;
            case ITEM_GAME_AA: {
                static const char* kAa[4] = {"OFF", "FXAA", "TAA", "FXAA+TAA"};
                std::snprintf(valbuf, sizeof(valbuf), "< %s >", kAa[std::clamp(cfg.game_anti_aliasing, 0, 3)]);
                val_col = cfg.game_anti_aliasing > 0 ? RGBA(105, 240, 174) : RGBA(255, 138, 128);
                break;
            }
            case ITEM_SHARPEN:
                std::snprintf(valbuf, sizeof(valbuf), "< %d%% >", static_cast<int>(cfg.sharpen_strength * 100.0f + 0.5f));
                break;
            case ITEM_FXAA:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.fxaa_enabled ? "ON" : "OFF");
                val_col = cfg.fxaa_enabled ? RGBA(255, 213, 79) : RGBA(180, 190, 205);
                break;
            case ITEM_AUTO_SWITCH:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.auto_switch_vr ? "ON" : "OFF");
                break;
            case ITEM_FPS_OVERLAY:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.show_fps_overlay ? "ON" : "OFF");
                val_col = cfg.show_fps_overlay ? RGBA(105, 240, 174) : RGBA(180, 192, 210);
                break;
            case ITEM_IPD_SCALE:
                std::snprintf(valbuf, sizeof(valbuf), "< %.2fX >", cfg.ipd_scale);
                break;
            case ITEM_FOV_MUL:
                std::snprintf(valbuf, sizeof(valbuf), "< %.2fX >", cfg.fov_multiplier);
                break;
            case ITEM_SEAT_FWD:
                std::snprintf(valbuf, sizeof(valbuf), "< %+.2f >", cfg.seat_offset_forward);
                break;
            case ITEM_SEAT_UP:
                std::snprintf(valbuf, sizeof(valbuf), "< %+.2f >", cfg.seat_offset_up);
                break;

            case ITEM_HORIZON_LOCK:
                std::snprintf(valbuf, sizeof(valbuf), "< %d%% >", static_cast<int>(cfg.horizon_lock * 100.0f + 0.5f));
                break;
            case ITEM_VIGNETTE:
                std::snprintf(valbuf, sizeof(valbuf), "< %d%% >", static_cast<int>(cfg.vignette_strength * 100.0f + 0.5f));
                break;

            case ITEM_GRAB_BARS:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.grab_bars ? "ON" : "OFF");
                break;
            case ITEM_GRAB_GRIP_MODE:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.grab_grip_mode == 0 ? "HOLD" : "TOGGLE");
                break;
            case ITEM_GRAB_RADIUS:
                std::snprintf(valbuf, sizeof(valbuf), "< %.2f >", cfg.grab_radius);
                break;
            case ITEM_GRAB_STEER_SENS:
                std::snprintf(valbuf, sizeof(valbuf), "< %.2f >", cfg.grab_steer_sensitivity);
                break;
            case ITEM_GRAB_STEER_RANGE:
                std::snprintf(valbuf, sizeof(valbuf), "< %.0f >", cfg.grab_steer_range_deg);
                break;
            case ITEM_GRAB_TWIST:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.grab_twist_throttle ? "ON" : "OFF");
                break;
            case ITEM_TWIST_BRAKE:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.twist_brake ? "ON" : "OFF");
                break;
            case ITEM_TWIST_BRAKE_STRENGTH:
                std::snprintf(valbuf, sizeof(valbuf), "< %.2f >", cfg.twist_brake_strength);
                break;
            case ITEM_GRAB_REAR_BRAKE:
                std::snprintf(valbuf, sizeof(valbuf), "< %s >", cfg.grab_rear_brake.c_str());
                break;
            case ITEM_LEAN_TURN:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.lean_to_turn_enabled ? "ON" : "OFF");
                break;
            case ITEM_HANDLEBAR:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.handlebar_mode_enabled ? "ON" : "OFF");
                break;
            case ITEM_OVERRIDE_PAD:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.controller_override_real_pad ? "ON" : "OFF");
                break;

            case ITEM_HAPTICS:
                std::snprintf(valbuf, sizeof(valbuf), "< %d%% >", static_cast<int>(cfg.haptics_intensity * 100.0f + 0.5f));
                break;
            case ITEM_HAPTICS_ENGINE:
                std::snprintf(valbuf, sizeof(valbuf), "< %d%% >", static_cast<int>(cfg.haptics_engine_strength * 100.0f + 0.5f));
                break;
            case ITEM_HAPTICS_KERB:
                std::snprintf(valbuf, sizeof(valbuf), "< %d%% >", static_cast<int>(cfg.haptics_kerb_strength * 100.0f + 0.5f));
                break;
            case ITEM_HAPTICS_SLIP:
                std::snprintf(valbuf, sizeof(valbuf), "< %d%% >", static_cast<int>(cfg.haptics_slip_strength * 100.0f + 0.5f));
                break;
            case ITEM_HAPTICS_LANDING:
                std::snprintf(valbuf, sizeof(valbuf), "< %d%% >", static_cast<int>(cfg.haptics_landing_strength * 100.0f + 0.5f));
                break;
            case ITEM_SHOW_CONTROLS_TIP:
                std::snprintf(valbuf, sizeof(valbuf), "[ PRESS A ]");
                val_col = RGBA(120, 200, 255);
                break;
            case ITEM_ADV_SAVE:
                std::snprintf(valbuf, sizeof(valbuf), "[ PRESS A ]");
                val_col = RGBA(105, 240, 174);
                break;
            default:
                break;
        }
        if (disabled) val_col = RGBA(110, 122, 140);
        const int vw = static_cast<int>(std::strlen(valbuf)) * 12;
        DrawText(kWidth - 36 - vw, text_y, valbuf, 2, val_col);
    }

    // Scrollbar on Advanced page
    if (page_ == 1 && count > vis_rows) {
        const int bar_h = vis_rows * row_h;
        DrawRect(kWidth - 18, start_y, 6, bar_h, RGBA(30, 42, 62, 220));
        const int thumb_h = std::max(28, bar_h * vis_rows / count);
        const int thumb_y = start_y + (bar_h - thumb_h) * scroll_top_ / std::max(1, max_top);
        DrawRect(kWidth - 18, thumb_y, 6, thumb_h, RGBA(100, 210, 255, 255));
    }

    // Dedicated one-line plain-English hint bar
    const MenuEntry& cur_e = entries[std::clamp(selected_, 0, count - 1)];
    DrawRect(14, kHeight - 92, kWidth - 28, 36, RGBA(16, 30, 52, 240));
    DrawRectOutline(14, kHeight - 92, kWidth - 28, 36, 1, RGBA(56, 130, 210, 200));
    const uint64_t now = GetTickCount64();
    const char* cur_disabled = DisabledReason(cur_e.id, cfg);
    if (!status_msg_.empty() && now < status_expire_tick_) {
        DrawText(24, kHeight - 81, status_msg_.c_str(), 2, RGBA(105, 240, 174));
    } else if (cur_disabled) {
        DrawText(24, kHeight - 79, cur_disabled, 1, RGBA(255, 210, 130));
    } else if (cur_e.hint && cur_e.hint[0]) {
        DrawText(24, kHeight - 79, cur_e.hint, 1, RGBA(215, 232, 250));
    }

    // Footer
    DrawRect(4, kHeight - 46, kWidth - 8, 42, RGBA(14, 22, 36, 250));
    char foot[128]{};
    std::snprintf(foot, sizeof(foot),
                  page_ == 0
                      ? "L-STICK: SCROLL  R-STICK/A: CHANGE  B/L3+R3: CLOSE  [%s]"
                      : "L-STICK: SCROLL  R-STICK/A: CHANGE  B: BACK  [%s]",
                  state_label ? state_label : "OK");
    DrawText(20, kHeight - 31, foot, 1, RGBA(160, 185, 215));

    dirty_ = false;
    return pixels_.data();
}


namespace {
void BufFillRect(std::vector<uint32_t>& buf, int bw, int bh, int x, int y, int w, int h, uint32_t col) {
    int x0 = std::max(0, x), y0 = std::max(0, y);
    int x1 = std::min(bw, x + w), y1 = std::min(bh, y + h);
    for (int py = y0; py < y1; ++py) {
        uint32_t* row = buf.data() + static_cast<size_t>(py) * bw;
        for (int px = x0; px < x1; ++px) row[px] = col;
    }
}
void BufOutline(std::vector<uint32_t>& buf, int bw, int bh, int x, int y, int w, int h, int t, uint32_t col) {
    BufFillRect(buf, bw, bh, x, y, w, t, col);
    BufFillRect(buf, bw, bh, x, y + h - t, w, t, col);
    BufFillRect(buf, bw, bh, x, y, t, h, col);
    BufFillRect(buf, bw, bh, x + w - t, y, t, h, col);
}
void BufText(std::vector<uint32_t>& buf, int bw, int bh, int x, int y, const char* txt, int scale, uint32_t col) {
    int cx = x;
    for (const char* p = txt; *p; ++p) {
        char c = *p;
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        if (c >= 32 && c <= 95) {
            const uint8_t* g = kFont5x7[c - 32];
            for (int r = 0; r < 7; ++r) {
                for (int col_i = 0; col_i < 5; ++col_i) {
                    if (g[r] & (1u << (4 - col_i))) {
                        BufFillRect(buf, bw, bh, cx + col_i * scale, y + r * scale, scale, scale, col);
                    }
                }
            }
        }
        cx += 6 * scale;
    }
}
}  // namespace

const uint32_t* VrMenu::RenderControlsTip(uint32_t& out_w, uint32_t& out_h) {
    constexpr int W = 768, H = 224;
    out_w = W;
    out_h = H;
    if (tip_pixels_.size() != static_cast<size_t>(W) * H) {
        tip_pixels_.assign(static_cast<size_t>(W) * H, RGBA(14, 18, 28, 232));
        BufOutline(tip_pixels_, W, H, 0, 0, W, H, 3, RGBA(80, 175, 255, 255));
        BufFillRect(tip_pixels_, W, H, 3, 3, W - 6, 40, RGBA(24, 42, 72, 245));
        BufText(tip_pixels_, W, H, 22, 13, "TT3 VR  -  QUICK CONTROLS", 3, RGBA(255, 255, 255, 255));
        BufText(tip_pixels_, W, H, 24, 58,  "L3 + R3 (BOTH STICKS)  :  OPEN / CLOSE VR MENU", 2, RGBA(120, 230, 255, 255));
        BufText(tip_pixels_, W, H, 24, 90,  "L3 SHORT CLICK         :  CYCLE CAMERA VIEW", 2, RGBA(235, 240, 248, 255));
        BufText(tip_pixels_, W, H, 24, 122, "L3 HOLD (0.6 S)        :  OPEN IN-GAME MAP", 2, RGBA(235, 240, 248, 255));
        BufText(tip_pixels_, W, H, 24, 154, "F10 (KEYBOARD)         :  RECENTER VR VIEW", 2, RGBA(235, 240, 248, 255));
        BufText(tip_pixels_, W, H, 24, 192, "PRESS ANY BUTTON TO DISMISS  (AUTO-HIDES IN 8 S)", 2, RGBA(155, 175, 200, 255));
    }
    return tip_pixels_.data();
}

const uint32_t* VrMenu::RenderFpsHud(float fps, float cpu_ms, float gpu_ms, uint32_t& out_w, uint32_t& out_h) {
    constexpr int W = 352, H = 96;
    out_w = W;
    out_h = H;
    fps_pixels_.assign(static_cast<size_t>(W) * H, RGBA(10, 14, 22, 205));
    BufOutline(fps_pixels_, W, H, 0, 0, W, H, 2, RGBA(70, 130, 200, 220));
    char line1[64], line2[64];
    std::snprintf(line1, sizeof(line1), "FPS  %5.1f", fps);
    std::snprintf(line2, sizeof(line2), "CPU %4.1fMS  GPU %4.1fMS", cpu_ms, gpu_ms);
    const uint32_t fps_col = (fps >= 69.5f) ? RGBA(105, 240, 174, 255)
                           : (fps >= 58.0f) ? RGBA(255, 220, 100, 255)
                                            : RGBA(255, 110, 110, 255);
    BufText(fps_pixels_, W, H, 18, 16, line1, 3, fps_col);
    BufText(fps_pixels_, W, H, 18, 58, line2, 2, RGBA(220, 232, 245, 255));
    return fps_pixels_.data();
}

}  // namespace tt3_vr
