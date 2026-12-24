// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors

#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include "vr/openxr_d3d11.h"
#include "vr/vr_config.h"

namespace tt3_vr {

struct VrMenuActions {
    bool recenter_requested = false;
    bool config_changed = false;
    bool save_requested = false;
    bool arm_calib_saved = false;   // manual arm calibration finished: persist cfg to TT3VR.ini
    bool arm_calib_haptic = false;  // manual arm calibration finished: short confirm pulse
    bool show_controls_tip_requested = false;  // re-display the headset controls tip
};

class VrMenu {
public:
    static constexpr uint32_t kWidth = 768;
    static constexpr uint32_t kHeight = 656;

    VrMenu();

    bool IsOpen() const { return open_; }
    void Toggle(const EyePoseState views[2]);
    void OpenArmCalibration(const EyePoseState views[2]);
    void Close();

    // Update menu navigation from Quest 3 controller and keyboard; returns actions to apply.
    VrMenuActions Update(const XrControllerState& ctrl, VrConfig& cfg);

    // Renders/returns pointer to RGBA8 pixel buffer (kWidth * kHeight).
    const uint32_t* Render(const VrConfig& cfg, bool gameplay_vr_active, const char* state_label);
    // Compact head-locked overlays rendered when the VR menu is closed.
    const uint32_t* RenderControlsTip(uint32_t& out_w, uint32_t& out_h);
    const uint32_t* RenderFpsHud(float fps, float cpu_ms, float gpu_ms, uint32_t& out_w, uint32_t& out_h);
    const XrPosef& OverlayPose() const { return overlay_pose_; }

    void SetStatusMessage(const char* msg);

    // Latest HMD pose (OpenXR LOCAL space) for manual arm-length calibration.
    void SetHeadPose(const XrPosef& head, bool valid) { head_pose_ = head; head_pose_valid_ = valid; }
    bool IsArmCalibrating() const { return open_ && page_ == 2; }

private:
    void DrawRect(int x, int y, int w, int h, uint32_t color);
    void DrawRectOutline(int x, int y, int w, int h, int t, uint32_t color);
    void DrawChar(int x, int y, char ch, int scale, uint32_t color);
    void DrawText(int x, int y, const char* text, int scale, uint32_t color);

    bool open_ = false;
    bool dirty_ = true;
    int page_ = 0;  // 0 = Main, 1 = Advanced
    int selected_ = 0;
    int scroll_top_ = 0;
    bool changed_since_open_ = false;

    XrPosef overlay_pose_{};
    XrPosef head_pose_{};
    bool head_pose_valid_ = false;

    // Manual arm calibration (page 2)
    uint64_t calib_hold_since_ = 0;
    bool calib_done_ = false;
    bool calib_wait_release_ = false;
    bool calib_failed_ = false;
    float calib_len_ = 0.0f;
    float calib_width_ = 0.0f;
    float calib_scale_ = 0.0f;
    const uint32_t* RenderArmCalibration(const VrConfig& cfg);
    std::vector<uint32_t> pixels_;
    std::vector<uint32_t> tip_pixels_;
    std::vector<uint32_t> fps_pixels_;
    std::string status_msg_;
    uint64_t status_expire_tick_ = 0;

    // Input repeat state
    bool prev_a_ = false;
    bool prev_b_ = false;
    int last_nav_dir_y_ = 0;
    int last_nav_dir_x_ = 0;
    uint64_t next_repeat_y_ = 0;
    uint64_t next_repeat_x_ = 0;
};

}  // namespace tt3_vr
