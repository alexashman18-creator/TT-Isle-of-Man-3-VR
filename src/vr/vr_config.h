// SPDX-License-Identifier: MIT
#pragma once

#include <string>

namespace tt3_vr {

struct VrConfig {
    bool enabled = true;
    int render_mode = 0;  // 0 = AFR
    float world_scale = 1.0f;
    float ipd_override = 0.0f;  // 0 = use OpenXR runtime IPD
    bool override_projection = true;
    bool carry_helmet = true;
    bool disable_game_vsync = true;
    int recenter_key_vk = 0x79;  // VK_F10
    unsigned int log_interval_ms = 2000;
};

VrConfig LoadOrCreateVrConfig(const std::wstring& ini_path);

}  // namespace tt3_vr
