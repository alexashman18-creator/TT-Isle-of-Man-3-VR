// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors

#include "vr/vr_menu.h"

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "vr/vr_math.h"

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
    ITEM_RECENTER = 0,
    ITEM_STEREO_MODE,
    ITEM_AUTO_SWITCH,
    ITEM_FOVEATED,
    ITEM_FOVEATED_RADIUS,
    ITEM_RENDER_SCALE,
    ITEM_SHARPEN,
    ITEM_FXAA,
    ITEM_IPD_SCALE,
    ITEM_FOV_MUL,
    ITEM_SEAT_FWD,
    ITEM_SEAT_UP,
    ITEM_WORLD_SCALE,
    ITEM_HUD_MODE,
    ITEM_HUD_DIST,
    ITEM_HUD_SIZE,
    ITEM_HUD_HEIGHT,
    ITEM_HANDS_VISIBLE,
    ITEM_HANDS_SNAP,
    ITEM_ARMS_VISIBLE,
    ITEM_ARM_MODE,
    ITEM_GRAB_BARS,
    ITEM_GRAB_GRIP_MODE,
    ITEM_GRAB_RADIUS,
    ITEM_GRAB_STEER_SENS,
    ITEM_GRAB_STEER_RANGE,
    ITEM_GRAB_TWIST,
    ITEM_TWIST_BRAKE,
    ITEM_TWIST_BRAKE_STRENGTH,
    ITEM_GRAB_REAR_BRAKE,
    ITEM_GRAB_READY,
    ITEM_GRAB_READY_STRENGTH,
    ITEM_SHOULDER_WIDTH,
    ITEM_SHOULDER_DROP,
    ITEM_ARM_LENGTH,
    ITEM_HORIZON_LOCK,
    ITEM_VIGNETTE,
    ITEM_CAM_SHAKE,
    ITEM_HAPTICS,
    ITEM_HAPTICS_ENGINE,
    ITEM_HAPTICS_KERB,
    ITEM_HAPTICS_SLIP,
    ITEM_HAPTICS_LANDING,
    ITEM_LEAN_TURN,
    ITEM_LEAN_SENS,
    ITEM_HANDLEBAR,
    ITEM_BAR_RANGE,
    ITEM_BAR_CURVE,
    ITEM_BAR_SMOOTH,
    ITEM_BAR_TWIST,
    ITEM_OVERRIDE_PAD,
    ITEM_SAVE,
    ITEM_COUNT
};

constexpr int kVisibleRows = 18;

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
    dirty_ = true;
    changed_since_open_ = false;
    prev_a_ = true;  // Ignore button still held from trigger
    prev_b_ = true;

    // Place menu 1.45m in front of current head position & yaw in LOCAL space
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

    // Combine Quest 3 Left Stick + Keyboard arrows
    int dir_y = 0;
    int dir_x = 0;
    if (ctrl.left_stick_y > 0.55f || (GetAsyncKeyState(VK_UP) & 0x8000) != 0) dir_y = -1;
    else if (ctrl.left_stick_y < -0.55f || (GetAsyncKeyState(VK_DOWN) & 0x8000) != 0) dir_y = +1;

    if (ctrl.left_stick_x < -0.55f || (GetAsyncKeyState(VK_LEFT) & 0x8000) != 0) dir_x = -1;
    else if (ctrl.left_stick_x > 0.55f || (GetAsyncKeyState(VK_RIGHT) & 0x8000) != 0) dir_x = +1;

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
        next_repeat_x_ = now + 85;
        step_x = true;
    }

    if (step_y) {
        selected_ = (selected_ + dir_y + ITEM_COUNT) % ITEM_COUNT;
        if (selected_ < scroll_top_) scroll_top_ = selected_;
        if (selected_ >= scroll_top_ + kVisibleRows) scroll_top_ = selected_ - kVisibleRows + 1;
        dirty_ = true;
    }

    const bool press_a = btn_a && !prev_a_;
    const bool press_b = btn_b && !prev_b_;
    prev_a_ = btn_a;
    prev_b_ = btn_b;

    if (press_b) {
        if (changed_since_open_) {
            act.save_requested = true;
        }
        Close();
        return act;
    }

    auto adjust_f = [&](float& val, float step, float lo, float hi) {
        if (!step_x) return;
        val = std::clamp(val + static_cast<float>(dir_x) * step, lo, hi);
        act.config_changed = true;
        changed_since_open_ = true;
        dirty_ = true;
    };
    auto toggle_b = [&](bool& val) {
        if (!step_x && !press_a) return;
        val = !val;
        act.config_changed = true;
        changed_since_open_ = true;
        dirty_ = true;
    };

    switch (selected_) {
        case ITEM_RECENTER:
            if (press_a) {
                act.recenter_requested = true;
                SetStatusMessage("RECENTERED & CALIBRATED!");
            }
            break;
        case ITEM_STEREO_MODE:
            if (step_x || press_a) {
                cfg.stereo_mode = (cfg.stereo_mode == 1) ? 0 : 1;
                act.config_changed = true;
                changed_since_open_ = true;
                dirty_ = true;
            }
            break;
        case ITEM_AUTO_SWITCH: toggle_b(cfg.auto_switch_vr); break;
        case ITEM_FOVEATED:
            if (step_x || press_a) {
                const int d = step_x ? dir_x : 1;
                cfg.foveated_mode = (cfg.foveated_mode + d + 4) % 4;
                act.config_changed = true;
                changed_since_open_ = true;
                dirty_ = true;
            }
            break;
        case ITEM_FOVEATED_RADIUS:
            if (step_x) {
                if (cfg.foveated_inner_radius < 0.01f && dir_x > 0) cfg.foveated_inner_radius = 0.25f;
                else if (cfg.foveated_inner_radius <= 0.16f && dir_x < 0) cfg.foveated_inner_radius = 0.0f;
                else cfg.foveated_inner_radius = std::clamp(cfg.foveated_inner_radius + dir_x * 0.04f, 0.0f, 0.70f);
                act.config_changed = true;
                changed_since_open_ = true;
                dirty_ = true;
            }
            break;
        case ITEM_RENDER_SCALE: adjust_f(cfg.render_scale, 0.05f, 0.50f, 1.25f); break;
        case ITEM_SHARPEN: adjust_f(cfg.sharpen_strength, 0.05f, 0.00f, 1.00f); break;
        case ITEM_FXAA: toggle_b(cfg.fxaa_enabled); break;
        case ITEM_IPD_SCALE: adjust_f(cfg.ipd_scale, 0.05f, 0.50f, 2.00f); break;
        case ITEM_FOV_MUL: adjust_f(cfg.fov_multiplier, 0.02f, 0.70f, 1.30f); break;
        case ITEM_SEAT_FWD: adjust_f(cfg.seat_offset_forward, 0.02f, -0.50f, 0.50f); break;
        case ITEM_SEAT_UP: adjust_f(cfg.seat_offset_up, 0.02f, -0.30f, 0.30f); break;
        case ITEM_WORLD_SCALE: adjust_f(cfg.world_scale, 0.05f, 0.50f, 1.50f); break;
        case ITEM_HUD_MODE:
            if (step_x || press_a) {
                const int d = step_x ? dir_x : 1;
                cfg.hud_mode = (cfg.hud_mode + d + 3) % 3;
                act.config_changed = true;
                changed_since_open_ = true;
                dirty_ = true;
            }
            break;
        case ITEM_HUD_DIST: adjust_f(cfg.hud_distance, 0.05f, 0.35f, 3.00f); break;
        case ITEM_HUD_SIZE: adjust_f(cfg.hud_size, 0.05f, 0.30f, 2.50f); break;
        case ITEM_HUD_HEIGHT: adjust_f(cfg.hud_height, 0.03f, -0.80f, 0.80f); break;
        case ITEM_HANDS_VISIBLE: toggle_b(cfg.hands_visible); break;
        case ITEM_HANDS_SNAP: toggle_b(cfg.hands_snap_to_bars); break;
        case ITEM_ARMS_VISIBLE: toggle_b(cfg.arms_visible); break;
        case ITEM_ARM_MODE:
            if (step_x || press_a) {
                cfg.arm_mode = cfg.arm_mode == 1 ? 0 : 1;
                act.config_changed = true; changed_since_open_ = true; dirty_ = true;
            }
            break;
        case ITEM_GRAB_BARS: toggle_b(cfg.grab_bars); break;
        case ITEM_GRAB_GRIP_MODE:
            if (step_x || press_a) {
                cfg.grab_grip_mode = cfg.grab_grip_mode == 1 ? 0 : 1;
                act.config_changed = true; changed_since_open_ = true; dirty_ = true;
            }
            break;
        case ITEM_GRAB_RADIUS: adjust_f(cfg.grab_radius, 0.01f, 0.05f, 0.40f); break;
        case ITEM_GRAB_STEER_SENS: adjust_f(cfg.grab_steer_sensitivity, 0.10f, 0.25f, 3.00f); break;
        case ITEM_GRAB_STEER_RANGE: adjust_f(cfg.grab_steer_range_deg, 2.5f, 10.0f, 90.0f); break;
        case ITEM_GRAB_TWIST: toggle_b(cfg.grab_twist_throttle); break;
        case ITEM_TWIST_BRAKE: toggle_b(cfg.twist_brake); break;
        case ITEM_TWIST_BRAKE_STRENGTH: adjust_f(cfg.twist_brake_strength, 0.10f, 0.00f, 1.00f); break;
        case ITEM_GRAB_REAR_BRAKE:
            if (step_x || press_a) {
                static const char* kRb[] = {"X", "Y", "A", "B", "L3", "R3", "NONE"};
                int cur = 0;
                for (int k = 0; k < 7; ++k) if (cfg.grab_rear_brake == kRb[k]) cur = k;
                const int dir = (step_x && dir_x < 0) ? -1 : 1;
                cfg.grab_rear_brake = kRb[(cur + dir + 7) % 7];
                act.config_changed = true; changed_since_open_ = true; dirty_ = true;
            }
            break;
        case ITEM_GRAB_READY: toggle_b(cfg.grab_ready_haptic); break;
        case ITEM_GRAB_READY_STRENGTH: adjust_f(cfg.grab_ready_strength, 0.05f, 0.00f, 1.00f); break;
        case ITEM_SHOULDER_WIDTH: adjust_f(cfg.shoulder_width, 0.01f, 0.20f, 0.60f); break;
        case ITEM_SHOULDER_DROP: adjust_f(cfg.shoulder_drop, 0.01f, 0.05f, 0.45f); break;
        case ITEM_ARM_LENGTH: adjust_f(cfg.arm_length_scale, 0.05f, 0.70f, 1.40f); break;
        case ITEM_HORIZON_LOCK: adjust_f(cfg.horizon_lock, 0.10f, 0.00f, 1.00f); break;
        case ITEM_VIGNETTE: adjust_f(cfg.vignette_strength, 0.10f, 0.00f, 1.00f); break;
        case ITEM_CAM_SHAKE: adjust_f(cfg.camera_shake_scale, 0.05f, 0.00f, 1.00f); break;
        case ITEM_HAPTICS: adjust_f(cfg.haptics_intensity, 0.10f, 0.00f, 1.00f); break;
        case ITEM_HAPTICS_ENGINE: adjust_f(cfg.haptics_engine_strength, 0.10f, 0.00f, 1.00f); break;
        case ITEM_HAPTICS_KERB: adjust_f(cfg.haptics_kerb_strength, 0.10f, 0.00f, 1.00f); break;
        case ITEM_HAPTICS_SLIP: adjust_f(cfg.haptics_slip_strength, 0.10f, 0.00f, 1.00f); break;
        case ITEM_HAPTICS_LANDING: adjust_f(cfg.haptics_landing_strength, 0.10f, 0.00f, 1.00f); break;
        case ITEM_LEAN_TURN: toggle_b(cfg.lean_to_turn_enabled); break;
        case ITEM_LEAN_SENS: adjust_f(cfg.lean_sensitivity, 0.10f, 0.40f, 2.50f); break;
        case ITEM_HANDLEBAR: toggle_b(cfg.handlebar_mode_enabled); break;
        case ITEM_BAR_RANGE: adjust_f(cfg.handlebar_range_deg, 2.5f, 10.0f, 60.0f); break;
        case ITEM_BAR_CURVE: adjust_f(cfg.handlebar_curve, 0.05f, 1.00f, 2.50f); break;
        case ITEM_BAR_SMOOTH: adjust_f(cfg.handlebar_smoothing, 0.02f, 0.00f, 0.50f); break;
        case ITEM_BAR_TWIST: toggle_b(cfg.handlebar_twist_throttle); break;
        case ITEM_OVERRIDE_PAD: toggle_b(cfg.controller_override_real_pad); break;
        case ITEM_SAVE:
            if (press_a) {
                act.save_requested = true;
                changed_since_open_ = false;
                SetStatusMessage("SAVED TO TT3VR.INI!");
            }
            break;
        default: break;
    }

    return act;
}

void VrMenu::DrawRect(int x, int y, int w, int h, uint32_t color) {
    const int x0 = std::max(0, x);
    const int y0 = std::max(0, y);
    const int x1 = std::min(static_cast<int>(kWidth), x + w);
    const int y1 = std::min(static_cast<int>(kHeight), y + h);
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
    if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    if (ch < 32 || ch > 95) ch = '?';
    const uint8_t* glyph = kFont5x7[ch - 32];
    for (int row = 0; row < 7; ++row) {
        const uint8_t bits = glyph[row];
        for (int col = 0; col < 5; ++col) {
            if (bits & (1u << (4 - col))) {
                DrawRect(x + col * scale, y + row * scale, scale, scale, color);
            }
        }
    }
}

void VrMenu::DrawText(int x, int y, const char* text, int scale, uint32_t color) {
    int cx = x;
    for (const char* p = text; *p; ++p) {
        DrawChar(cx, y, *p, scale, color);
        cx += 6 * scale;
    }
}

const uint32_t* VrMenu::Render(const VrConfig& cfg, bool gameplay_vr_active, const char* state_label) {
    const uint64_t now = GetTickCount64();
    if (!status_msg_.empty() && now > status_expire_tick_) {
        status_msg_.clear();
        dirty_ = true;
    }

    // Background panel
    DrawRect(0, 0, kWidth, kHeight, RGBA(14, 18, 28, 232));
    DrawRectOutline(0, 0, kWidth, kHeight, 3, RGBA(66, 165, 245, 255));
    DrawRect(0, 0, kWidth, 54, RGBA(24, 34, 54, 245));

    DrawText(22, 16, "TT3 VR SETTINGS", 3, RGBA(255, 255, 255));
    char hdr[64]{};
    std::snprintf(hdr, sizeof(hdr), "MODE: %s", gameplay_vr_active ? "STEREO VR" : "CINEMA 2D");
    DrawText(450, 20, hdr, 2, gameplay_vr_active ? RGBA(105, 240, 174) : RGBA(255, 213, 79));

    const char* labels[ITEM_COUNT] = {
        "RECENTER & CALIBRATE",
        "STEREO MODE",
        "AUTO VR SWITCH",
        "FOVEATED VRS (NVAPI)",
        "FOVEATED INNER RADIUS",
        "RENDER SCALE (RES)",
        "CAS SHARPENING",
        "MOD FXAA",
        "STEREO DEPTH (IPD)",
        "FOV MULTIPLIER",
        "SEAT FORWARD/BACK (M)",
        "SEAT UP/DOWN (M)",
        "WORLD SCALE",
        "HUD MODE",
        "HUD DISTANCE (M)",
        "HUD SIZE (M)",
        "HUD HEIGHT (M)",
        "VISIBLE GLOVED HANDS",
        "SNAP HANDS TO BARS",
        "VISIBLE ARMS",
        "ARM MODE",
        "GRAB BARS WITH GRIP",
        "GRAB GRIP MODE",
        "GRAB RADIUS (M)",
        "GRAB STEER SENSITIVITY",
        "GRAB STEER RANGE (DEG)",
        "GRAB TWIST THROTTLE",
        "TWIST FORWARD = BRAKE",
        "TWIST BRAKE STRENGTH",
        "REAR BRAKE WHEN GRAB ON",
        "GRAB-READY HAPTIC",
        "GRAB-READY STRENGTH",
        "SHOULDER WIDTH (M)",
        "SHOULDER DROP (M)",
        "ARM LENGTH SCALE",
        "HORIZON LOCK",
        "SPEED/TURN VIGNETTE",
        "CAMERA SHAKE SCALE",
        "MASTER RUMBLE",
        "RUMBLE: ENGINE REVS",
        "RUMBLE: KERB / BUMPS",
        "RUMBLE: WHEEL SLIP",
        "RUMBLE: JUMP LANDING",
        "LEAN-TO-TURN STEERING",
        "LEAN SENSITIVITY",
        "HANDLEBAR STEERING",
        "HANDLEBAR RANGE (DEG)",
        "HANDLEBAR CURVE (EXPO)",
        "HANDLEBAR SMOOTHING",
        "HANDLEBAR TWIST THR",
        "OVERRIDE REAL GAMEPAD",
        "SAVE TO TT3VR.INI",
    };

    char valbuf[64]{};
    const int start_y = 62;
    const int row_h = 29;

    const int max_top = std::max(0, ITEM_COUNT - kVisibleRows);
    scroll_top_ = std::clamp(scroll_top_, 0, max_top);
    const int vis_end = std::min<int>(ITEM_COUNT, scroll_top_ + kVisibleRows);

    for (int i = scroll_top_; i < vis_end; ++i) {
        const int row_idx = i - scroll_top_;
        const int ry = start_y + row_idx * row_h;
        const bool sel = (i == selected_);
        if (sel) {
            DrawRect(14, ry - 2, kWidth - 40, row_h - 2, RGBA(40, 92, 158, 230));
            DrawRect(14, ry - 2, 6, row_h - 2, RGBA(100, 220, 255, 255));
        } else if ((i & 1) == 1) {
            DrawRect(14, ry - 2, kWidth - 40, row_h - 2, RGBA(20, 26, 38, 180));
        }

        const uint32_t txt_col = sel ? RGBA(255, 255, 255) : RGBA(210, 220, 235);
        DrawText(28, ry + 6, labels[i], 2, txt_col);

        valbuf[0] = '\0';
        uint32_t val_col = RGBA(130, 210, 255);
        switch (i) {
            case ITEM_RECENTER:
                std::snprintf(valbuf, sizeof(valbuf), "[ PRESS A ]");
                val_col = RGBA(105, 240, 174);
                break;
            case ITEM_STEREO_MODE:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.stereo_mode == 1 ? "DUAL" : "AFR");
                val_col = cfg.stereo_mode == 1 ? RGBA(105, 240, 174) : RGBA(255, 213, 79);
                break;
            case ITEM_AUTO_SWITCH:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.auto_switch_vr ? "ON" : "OFF");
                val_col = cfg.auto_switch_vr ? RGBA(105, 240, 174) : RGBA(255, 138, 128);
                break;
            case ITEM_FOVEATED: {
                static const char* kFovLbl[4] = {"OFF", "LOW", "MEDIUM", "HIGH"};
                std::snprintf(valbuf, sizeof(valbuf), "< %s >", kFovLbl[std::clamp(cfg.foveated_mode, 0, 3)]);
                val_col = cfg.foveated_mode > 0 ? RGBA(105, 240, 174) : RGBA(180, 190, 205);
                break;
            }
            case ITEM_FOVEATED_RADIUS:
                if (cfg.foveated_inner_radius < 0.01f) std::snprintf(valbuf, sizeof(valbuf), "< AUTO >");
                else std::snprintf(valbuf, sizeof(valbuf), "< %.2f >", cfg.foveated_inner_radius);
                break;
            case ITEM_RENDER_SCALE:
                std::snprintf(valbuf, sizeof(valbuf), "< %.2f X >", cfg.render_scale);
                break;
            case ITEM_SHARPEN:
                std::snprintf(valbuf, sizeof(valbuf), "< %.2f >", cfg.sharpen_strength);
                break;
            case ITEM_FXAA:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.fxaa_enabled ? "ON" : "OFF");
                val_col = cfg.fxaa_enabled ? RGBA(255, 213, 79) : RGBA(105, 240, 174);
                break;
            case ITEM_IPD_SCALE:
                std::snprintf(valbuf, sizeof(valbuf), "< %.2f X >", cfg.ipd_scale);
                break;
            case ITEM_FOV_MUL:
                std::snprintf(valbuf, sizeof(valbuf), "< %.2f X >", cfg.fov_multiplier);
                break;
            case ITEM_SEAT_FWD:
                std::snprintf(valbuf, sizeof(valbuf), "< %+.2f M >", cfg.seat_offset_forward);
                break;
            case ITEM_SEAT_UP:
                std::snprintf(valbuf, sizeof(valbuf), "< %+.2f M >", cfg.seat_offset_up);
                break;
            case ITEM_WORLD_SCALE:
                std::snprintf(valbuf, sizeof(valbuf), "< %.2f X >", cfg.world_scale);
                break;
            case ITEM_HUD_MODE: {
                static const char* kHudLbl[3] = {"DASH", "FLOATING", "GAME"};
                std::snprintf(valbuf, sizeof(valbuf), "< %s >", kHudLbl[std::clamp(cfg.hud_mode, 0, 2)]);
                val_col = cfg.hud_mode < 2 ? RGBA(105, 240, 174) : RGBA(255, 213, 79);
                break;
            }
            case ITEM_HUD_DIST:
                std::snprintf(valbuf, sizeof(valbuf), "< %.2f M >", cfg.hud_distance);
                break;
            case ITEM_HUD_SIZE:
                std::snprintf(valbuf, sizeof(valbuf), "< %.2f M >", cfg.hud_size);
                break;
            case ITEM_HUD_HEIGHT:
                std::snprintf(valbuf, sizeof(valbuf), "< %+.2f M >", cfg.hud_height);
                break;
            case ITEM_HANDS_VISIBLE:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.hands_visible ? "ON" : "OFF");
                val_col = cfg.hands_visible ? RGBA(105, 240, 174) : RGBA(180, 190, 205);
                break;
            case ITEM_HANDS_SNAP:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.hands_snap_to_bars ? "ON" : "OFF");
                val_col = cfg.hands_snap_to_bars ? RGBA(105, 240, 174) : RGBA(180, 190, 205);
                break;
            case ITEM_ARMS_VISIBLE:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.arms_visible ? "ON" : "OFF");
                val_col = cfg.arms_visible ? RGBA(105, 240, 174) : RGBA(180, 190, 205);
                break;
            case ITEM_ARM_MODE:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.arm_mode == 1 ? "SNAP" : "FREE");
                break;
            case ITEM_GRAB_BARS:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.grab_bars ? "ON" : "OFF");
                val_col = cfg.grab_bars ? RGBA(105, 240, 174) : RGBA(180, 190, 205);
                break;
            case ITEM_GRAB_GRIP_MODE:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.grab_grip_mode == 0 ? "HOLD" : "TOGGLE");
                break;
            case ITEM_GRAB_RADIUS:
                std::snprintf(valbuf, sizeof(valbuf), "< %.2f M >", cfg.grab_radius);
                break;
            case ITEM_GRAB_STEER_SENS:
                std::snprintf(valbuf, sizeof(valbuf), "< %.2f >", cfg.grab_steer_sensitivity);
                break;
            case ITEM_GRAB_STEER_RANGE:
                std::snprintf(valbuf, sizeof(valbuf), "< %.1f DEG >", cfg.grab_steer_range_deg);
                break;
            case ITEM_GRAB_TWIST:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.grab_twist_throttle ? "ON" : "OFF");
                val_col = cfg.grab_twist_throttle ? RGBA(105, 240, 174) : RGBA(180, 190, 205);
                break;
            case ITEM_TWIST_BRAKE:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.twist_brake ? "ON" : "OFF");
                val_col = cfg.twist_brake ? RGBA(105, 240, 174) : RGBA(180, 190, 205);
                break;
            case ITEM_TWIST_BRAKE_STRENGTH:
                std::snprintf(valbuf, sizeof(valbuf), "< %d%% >", static_cast<int>(std::lround(cfg.twist_brake_strength * 100.0f)));
                break;
            case ITEM_GRAB_REAR_BRAKE:
                std::snprintf(valbuf, sizeof(valbuf), "< %s >", cfg.grab_rear_brake.c_str());
                break;
            case ITEM_GRAB_READY:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.grab_ready_haptic ? "ON" : "OFF");
                val_col = cfg.grab_ready_haptic ? RGBA(105, 240, 174) : RGBA(180, 190, 205);
                break;
            case ITEM_GRAB_READY_STRENGTH:
                std::snprintf(valbuf, sizeof(valbuf), "< %d%% >", static_cast<int>(std::lround(cfg.grab_ready_strength * 100.0f)));
                break;
            case ITEM_SHOULDER_WIDTH:
                std::snprintf(valbuf, sizeof(valbuf), "< %.2f M >", cfg.shoulder_width);
                break;
            case ITEM_SHOULDER_DROP:
                std::snprintf(valbuf, sizeof(valbuf), "< %.2f M >", cfg.shoulder_drop);
                break;
            case ITEM_ARM_LENGTH:
                std::snprintf(valbuf, sizeof(valbuf), "< %.2f >", cfg.arm_length_scale);
                break;
            case ITEM_HORIZON_LOCK:
                std::snprintf(valbuf, sizeof(valbuf), "< %d%% >", static_cast<int>(std::lround(cfg.horizon_lock * 100.0f)));
                break;
            case ITEM_VIGNETTE:
                std::snprintf(valbuf, sizeof(valbuf), "< %d%% >", static_cast<int>(std::lround(cfg.vignette_strength * 100.0f)));
                break;
            case ITEM_CAM_SHAKE:
                std::snprintf(valbuf, sizeof(valbuf), "< %d%% >", static_cast<int>(std::lround(cfg.camera_shake_scale * 100.0f)));
                break;
            case ITEM_HAPTICS:
                std::snprintf(valbuf, sizeof(valbuf), "< %d%% >", static_cast<int>(std::lround(cfg.haptics_intensity * 100.0f)));
                break;
            case ITEM_HAPTICS_ENGINE:
                std::snprintf(valbuf, sizeof(valbuf), "< %d%% >", static_cast<int>(std::lround(cfg.haptics_engine_strength * 100.0f)));
                break;
            case ITEM_HAPTICS_KERB:
                std::snprintf(valbuf, sizeof(valbuf), "< %d%% >", static_cast<int>(std::lround(cfg.haptics_kerb_strength * 100.0f)));
                break;
            case ITEM_HAPTICS_SLIP:
                std::snprintf(valbuf, sizeof(valbuf), "< %d%% >", static_cast<int>(std::lround(cfg.haptics_slip_strength * 100.0f)));
                break;
            case ITEM_HAPTICS_LANDING:
                std::snprintf(valbuf, sizeof(valbuf), "< %d%% >", static_cast<int>(std::lround(cfg.haptics_landing_strength * 100.0f)));
                break;
            case ITEM_LEAN_TURN:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.lean_to_turn_enabled ? "ON" : "OFF");
                val_col = cfg.lean_to_turn_enabled ? RGBA(105, 240, 174) : RGBA(180, 190, 205);
                break;
            case ITEM_LEAN_SENS:
                std::snprintf(valbuf, sizeof(valbuf), "< %.2f >", cfg.lean_sensitivity);
                break;
            case ITEM_HANDLEBAR:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.handlebar_mode_enabled ? "ON" : "OFF");
                val_col = cfg.handlebar_mode_enabled ? RGBA(105, 240, 174) : RGBA(180, 190, 205);
                break;
            case ITEM_BAR_RANGE:
                std::snprintf(valbuf, sizeof(valbuf), "< %.1f DEG >", cfg.handlebar_range_deg);
                break;
            case ITEM_BAR_CURVE:
                std::snprintf(valbuf, sizeof(valbuf), "< %.2f %s >", cfg.handlebar_curve, cfg.handlebar_curve <= 1.02f ? "LIN" : "EXP");
                break;
            case ITEM_BAR_SMOOTH:
                std::snprintf(valbuf, sizeof(valbuf), "< %.2f >", cfg.handlebar_smoothing);
                break;
            case ITEM_BAR_TWIST:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.handlebar_twist_throttle ? "ON" : "OFF");
                val_col = cfg.handlebar_twist_throttle ? RGBA(105, 240, 174) : RGBA(180, 190, 205);
                break;
            case ITEM_OVERRIDE_PAD:
                std::snprintf(valbuf, sizeof(valbuf), "%s", cfg.controller_override_real_pad ? "ON" : "OFF");
                val_col = cfg.controller_override_real_pad ? RGBA(255, 213, 79) : RGBA(180, 190, 205);
                break;
            case ITEM_SAVE:
                std::snprintf(valbuf, sizeof(valbuf), "[ PRESS A ]");
                val_col = RGBA(105, 240, 174);
                break;
            default: break;
        }
        DrawText(490, ry + 6, valbuf, 2, val_col);
    }

    // Crisp vertical scrollbar on right edge
    if (ITEM_COUNT > kVisibleRows) {
        const int sb_x = kWidth - 18;
        const int sb_y = start_y;
        const int sb_h = kVisibleRows * row_h - 4;
        DrawRect(sb_x, sb_y, 8, sb_h, RGBA(32, 42, 62, 220));
        const int thumb_h = std::max(28, (sb_h * kVisibleRows) / ITEM_COUNT);
        const int thumb_y = sb_y + ((sb_h - thumb_h) * scroll_top_) / std::max(1, max_top);
        DrawRect(sb_x, thumb_y, 8, thumb_h, RGBA(100, 200, 255, 255));
    }

    // Footer bar
    DrawRect(0, kHeight - 50, kWidth, 50, RGBA(20, 28, 44, 245));
    if (!status_msg_.empty()) {
        DrawText(22, kHeight - 36, status_msg_.c_str(), 2, RGBA(105, 240, 174));
    } else {
        char foot[96]{};
        std::snprintf(foot, sizeof(foot), "STICK/ARROWS: MOVE  A: SELECT  B/F8/L3+R3: CLOSE  [%s]",
                      state_label ? state_label : "OK");
        DrawText(20, kHeight - 34, foot, 2, RGBA(170, 190, 215));
    }

    dirty_ = false;
    return pixels_.data();
}

}  // namespace tt3_vr
