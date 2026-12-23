// SPDX-License-Identifier: MIT
#pragma once

#include <string>

namespace tt3_vr {

struct VrConfig {
    bool enabled = true;
    int render_mode = 0;            // legacy (0 = AFR)
    int stereo_mode = 1;            // 0 = AFR (alternate-frame), 1 = Dual (same-frame stereo)
    bool auto_switch_vr = true;     // Start in 2D Cinema Quad; auto-enter Stereo VR when riding
    float world_scale = 1.0f;       // Overall head tracking translation scale
    float ipd_scale = 1.25f;        // Stereo depth multiplier on eye separation (1.0 = natural, >1.0 = deeper 3D)
    float ipd_override = 0.0f;      // 0 = use OpenXR runtime IPD; >0 = override in metres
    float fov_multiplier = 1.0f;    // FOV/zoom multiplier (1.0 = 1:1 OpenXR FOV, >1.0 = wider view)
    float seat_offset_forward = -0.08f; // Metres along forward axis (-0.08 = 8cm back from windscreen)
    float seat_offset_up = 0.0f;        // Metres up (+ = higher)
    float seat_offset_right = 0.0f;     // Metres right (+ = right)
    bool override_projection = true;
    bool allow_projection_toggle = false;  // debug: let F9 turn the OpenXR projection off
    bool auto_switch_menu_blocks_vr = true; // treat KTUGuiManager::IsMenuOpen() (GetCurrentMenu()!=0) as "not riding"
    int auto_switch_signal = 2;  // 0=level (IsMainMenu), 1=hfsm (game-flow state), 2=both
    bool carry_helmet = true;
    bool disable_game_vsync = true;

    // Resolution & image clarity (VR sharpness)
    bool force_vr_resolution = true;
    float render_scale = 1.0f;
    int render_width = 0;
    int render_height = 0;
    bool fxaa_enabled = false;
    float sharpen_strength = 0.60f;

    // Hotkeys
    int recenter_key_vk = 0x79;          // VK_F10
    int tracking_toggle_key_vk = 0x7A;   // VK_F11
    int projection_toggle_key_vk = 0x78; // VK_F9
    int menu_toggle_key_vk = 0x77;       // VK_F8
    unsigned int log_interval_ms = 2000;

    // [Controller] Quest 3 OpenXR -> XInput emulation + Haptics
    bool controller_enabled = true;
    int controller_slot = 0;                 // XInput slot (0..3)
    bool controller_override_real_pad = false; // 0 = merge with real pad; 1 = replace slot when Touch active
    float stick_deadzone = 0.08f;
    float trigger_deadzone = 0.05f;
    float grip_threshold = 0.55f;
    float haptics_intensity = 0.80f;         // 0.0 = off, 1.0 = full OpenXR rumble

    // Configurable button mappings (XInput button names: A, B, X, Y, LB, RB, START, BACK, L3, R3, DPAD_UP/DOWN/LEFT/RIGHT, NONE)
    std::string map_a = "A";
    std::string map_b = "B";
    std::string map_x = "X";
    std::string map_y = "Y";
    std::string map_left_grip = "LB";
    std::string map_right_grip = "RB";
    std::string map_menu = "START";
    std::string map_left_stick_click = "BACK";
    std::string map_right_stick_click = "R3";

    // [Steering] Optional immersive steering modes (default OFF)
    bool lean_to_turn_enabled = false;
    float lean_deadzone_deg = 4.0f;
    float lean_sensitivity = 1.0f;       // 1.0 -> ~25 deg roll = full steer
    float lean_lateral_weight = 0.50f;   // Lateral head shift contribution (0.0 = roll only)

    bool handlebar_mode_enabled = false;
    float handlebar_deadzone_deg = 0.8f; // Smaller deadzone for precise center feel
    float handlebar_range_deg = 25.0f;   // Degrees of handlebar roll for full lock
    float handlebar_curve = 1.35f;       // 1.0 = linear, >1.0 = expo (finer center control)
    float handlebar_smoothing = 0.08f;   // 0.0 = raw/zero lag, 0.0..0.5 = light jitter filter
    bool handlebar_twist_throttle = false;
    float handlebar_twist_range_deg = 45.0f;
    bool steering_override_stick = false; // 0 = blend with left stick; 1 = override when active
};

VrConfig LoadOrCreateVrConfig(const std::wstring& ini_path);
bool SaveVrConfig(const std::wstring& ini_path, const VrConfig& cfg);

}  // namespace tt3_vr
