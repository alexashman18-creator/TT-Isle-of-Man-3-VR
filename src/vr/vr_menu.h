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
};

class VrMenu {
public:
    static constexpr uint32_t kWidth = 768;
    static constexpr uint32_t kHeight = 656;

    VrMenu();

    bool IsOpen() const { return open_; }
    void Toggle(const EyePoseState views[2]);
    void Close();

    // Update menu navigation from Quest 3 controller and keyboard; returns actions to apply.
    VrMenuActions Update(const XrControllerState& ctrl, VrConfig& cfg);

    // Renders/returns pointer to RGBA8 pixel buffer (kWidth * kHeight).
    const uint32_t* Render(const VrConfig& cfg, bool gameplay_vr_active, const char* state_label);
    const XrPosef& OverlayPose() const { return overlay_pose_; }

    void SetStatusMessage(const char* msg);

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
    std::vector<uint32_t> pixels_;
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
