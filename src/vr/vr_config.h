// SPDX-License-Identifier: MIT
#pragma once

#include <string>

namespace tt3_vr {

struct VrConfig {
    bool enabled = true;
    int stereo_mode = 1;            // 0 = AFR (alternate-frame), 1 = Dual (same-frame stereo)
    bool auto_switch_vr = true;     // Start in 2D Cinema Quad; auto-enter Stereo VR when riding
    float world_scale = 0.40f;       // Overall head tracking translation scale
    float ipd_scale = 2.00f;        // Stereo depth multiplier on eye separation (1.0 = natural, >1.0 = deeper 3D)
    float ipd_override = 0.0f;      // 0 = use OpenXR runtime IPD; >0 = override in metres
    float fov_multiplier = 0.98f;    // FOV/zoom multiplier (1.0 = 1:1 OpenXR FOV, >1.0 = wider view)
    float seat_offset_forward = -0.06f; // Metres along forward axis (-0.08 = 8cm back from windscreen)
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
    // CinemaResolution: 0 = vr (default, safe): VR render resolution forced from startup, never resized
    // mid-game; cinema shows the centre 16:9 band. 1 = desktop: desktop size in cinema and a runtime
    // resize when VR starts (4a704df behaviour) - that resize crashed on 23 Dec.
    int cinema_resolution = 0;
    int cinema_fit = 1;                  // CinemaFit: 1 = aspect (default: whole frame pillarboxed, no cut-off), 0 = crop
    float render_scale = 1.00f;
    int render_width = 0;
    int render_height = 0;
    bool fxaa_enabled = false;           // Extra post-FXAA pass in VR blit (off by default when GameAntiAliasing=FXAA)
    float sharpen_strength = 0.25f;
    int game_anti_aliasing = 1;
    bool game_aa_bounce = false;             // 1 = old AA reapply that switches AA off and back on          // Game s_eAntiAliasingMode: 0=Off, 1=FXAA, 2=TAA, 3=FXAA_TAA

    // Hotkeys
    int recenter_key_vk = 0x79;          // VK_F10
    int tracking_toggle_key_vk = 0x7A;   // VK_F11
    int projection_toggle_key_vk = 0x78; // VK_F9
    int menu_toggle_key_vk = 0x77;       // VK_F8
    unsigned int log_interval_ms = 2000;
    bool verbose_log = false;            // Opt-in periodic [detect] tick & [sync] jitter logging
    bool first_run_tip_shown = false;    // One-time headset controls tip (FirstRunTipShown=0|1)
    bool show_fps_overlay = false;       // Optional corner FPS / CPU ms / GPU ms HUD (ShowFpsOverlay=0|1)

    // [Controller] Quest 3 OpenXR -> XInput emulation + Haptics
    bool controller_enabled = true;
    int controller_slot = 0;                 // XInput slot (0..3)
    bool controller_override_real_pad = false; // 0 = merge with real pad; 1 = replace slot when Touch active
    float stick_deadzone = 0.08f;
    float trigger_deadzone = 0.05f;
    float grip_threshold = 0.55f;
    float haptics_intensity = 0.60f;         // 0.0 = off, 1.0 = full OpenXR rumble

    // Configurable button mappings (XInput button names: A, B, X, Y, LB, RB, START, BACK, L3, R3, DPAD_UP/DOWN/LEFT/RIGHT, NONE)
    std::string map_a = "A";
    std::string map_b = "B";
    std::string map_x = "X";
    std::string map_y = "Y";
    std::string map_left_grip = "LB";
    std::string map_right_grip = "RB";
    std::string map_menu = "START";
    std::string map_left_stick_click = "RB";
    std::string map_right_stick_click = "R3";

    // [Steering] Optional immersive steering modes (default OFF)
    bool lean_to_turn_enabled = false;
    bool lean_to_turn_manual = false;    // 1 once the user set LeanToTurn by hand; ARMS switch then leaves it alone
    float lean_deadzone_deg = 1.5f;
    float lean_sensitivity = 1.0f;       // Multiplier on lean output (1.0 = LeanRangeDeg gives full steer)
    float lean_range_deg = 18.0f;        // Head roll (deg from calibrated neutral) for full lean steer
    float lean_curve = 1.15f;            // 1.0 = linear, >1.0 = gentle expo
    float lean_lateral_weight = 0.20f;   // Lateral head shift contribution (0.0 = roll only)
    float lean_smoothing = 0.03f;        // Time constant (s) of the lean output filter; 0 = raw

    bool handlebar_mode_enabled = false;
    bool handlebar_mode_manual = false;  // 1 once the user set HandlebarMode by hand; ARMS switch then leaves it alone
    float handlebar_deadzone_deg = 0.6f; // Smaller deadzone for precise center feel
    float handlebar_range_deg = 18.0f;   // Degrees of handlebar roll for full lock
    float handlebar_curve = 1.15f;       // 1.0 = linear, >1.0 = gentle expo (small turns stay responsive)
    float handlebar_smoothing = 0.03f;   // Time constant (s) of the handlebar output filter; 0 = raw
    bool handlebar_twist_throttle = false;
    float handlebar_twist_range_deg = 45.0f;
    bool steering_override_stick = false; // 0 = blend with left stick; 1 = override when active

    // [Foveated] NVIDIA Variable Rate Shading (NVAPI D3D11 VRS)
    bool auto_quality = false;            // Dynamically lowers/recovers RenderScale between rides to hold target Hz (never uses VRS)
    int target_refresh_hz = 72;           // 0 = Auto (runtime Hz), or 72 / 80 / 90 / 120
    int camera_smoothing = 0;            // 0=Off, 1=Low, 2=Med (default), 3=High (pitch/roll jitter damper)
    bool bike_smoothing = true;          // 1 = lock VR camera 1:1 to bike mesh + smooth jitter; 0 = 37d36b4 behaviour

    // [HUD] Separated HUD OpenXR quad layer
    int hud_mode = 0;                    // 0=dash, 1=floating, 2=game (original in-eye HUD)
    float hud_distance = 0.85f;          // Metres ahead (dash ~0.85, floating ~1.50)
    float hud_size = 0.80f;              // Width in metres
    float hud_height = -0.22f;           // Vertical offset in metres

    // [Hands] 3D gloved hands in VR
    bool hands_visible = false;
    bool hands_snap_to_bars = false;      // Snap hands to virtual handlebars when HandlebarMode is on

    // [Arms] Visible arms, free/snap arm mode and grabbable handlebars (detachable arms)
    bool arms_visible = false;            // Draw forearm + upper arm (two-bone IK) from shoulders to hands
    int arm_mode = 1;                    // 1 = ingame (real game arms fixed on bars, default), 2 = ingame_tracked (real game arms following Touch controllers)
    bool hide_rider_arms_extra = false;  // Also hide secondary rider+0xff8 mesh in first-person while ArmMode=generated
    bool arm_length_calibrated = false;  // 1 = manual "Calibrate arms" done; auto hand-span scaling is skipped
    bool grab_bars = false;              // Squeeze grip near a virtual grip to hold the bars; both hands held = hand steering
    float grab_radius = 0.22f;           // Metres from the 3D handlebar grip within which a squeeze snaps onto the bar
    float shoulder_width = 0.38f;        // Metres between shoulder joints
    float shoulder_drop = 0.22f;         // Metres below the eyes
    float shoulder_back = 0.08f;         // Metres behind the eyes
    float arm_length_scale = 1.0f;       // Scales arm reach to match real arms to in-game handlebars
    float hand_rot_offset_l[3] = {0.0f, 0.0f, 0.0f}; // Fine-tune left hand rest rotation (pitch, yaw, roll deg)
    float hand_rot_offset_r[3] = {0.0f, 0.0f, 0.0f}; // Fine-tune right hand rest rotation (pitch, yaw, roll deg)
    float grab_steer_sensitivity = 1.05f; // Multiplier on grabbed-bar steering output
    float grab_steer_range_deg = 32.0f;  // Degrees of bar turn for full steering lock while grabbing
    bool grab_twist_throttle = false;    // Right hand twist adds throttle while the right hand holds the bar
    std::string grab_rear_brake = "X";   // Rear brake while GrabBars=1: X, Y, A, B, L3, R3, DPAD_*, NONE
    int grab_grip_mode = 0;              // 0 = hold (squeeze grabs, release lets go), 1 = toggle (squeeze grabs, next squeeze releases)
    bool grab_ready_haptic = true;       // Soft pulse when a free hand enters its grip's grab radius
    float grab_ready_strength = 0.25f;   // Strength of the grab-ready pulse (0..1)
    bool twist_brake = false;             // TwistBrake: rolling the right wrist forward past closed throttle brakes (front brake)
    float twist_brake_deadzone_deg = 6.0f;  // Forward twist past neutral before braking starts
    float twist_brake_range_deg = 25.0f;    // Further forward twist over which brake rises from 0 to full
    float twist_brake_strength = 1.0f;      // Max front-brake output from twist (0..1)
    float twist_brake_curve = 1.0f;         // 1.0 = linear, >1.0 = softer initial bite

    // [Comfort] Motion comfort options
    float horizon_lock = 0.0f;           // 0.0 = bike lean, 1.0 = fully level horizon
    float vignette_strength = 0.0f;      // 0.0 = off, 1.0 = strong speed/turn peripheral vignette
    float camera_shake_scale = 1.00f;    // 1.0 = raw game shake, 0.0 = max damping

    // [Haptics] Telemetry-driven richer controller rumble
    float haptics_engine_strength = 0.45f;
    float haptics_kerb_strength = 0.80f;
    float haptics_slip_strength = 0.65f;
    float haptics_landing_strength = 0.95f;
};

VrConfig LoadOrCreateVrConfig(const std::wstring& ini_path);
bool SaveVrConfig(const std::wstring& ini_path, const VrConfig& cfg);

}  // namespace tt3_vr
