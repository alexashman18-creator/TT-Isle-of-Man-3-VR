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

    // Resolution & image clarity (VR sharpness)
    bool force_vr_resolution = true;
    float render_scale = 1.0f;    // Multiplier on OpenXR recommended per-eye size (e.g. 2688x2880)
    int render_width = 0;         // Optional explicit override (0 = auto from RenderScale)
    int render_height = 0;        // Optional explicit override (0 = auto from RenderScale)
    bool fxaa_enabled = true;     // Single-pass AFR-safe FXAA in VR blit shader
    float sharpen_strength = 0.60f;  // AMD FidelityFX CAS sharpening (0.0 = off, 0.0..1.0)

    int recenter_key_vk = 0x79;  // VK_F10
    int tracking_toggle_key_vk = 0x7A;  // VK_F11
    int projection_toggle_key_vk = 0x78;  // VK_F9 (F12 clashes with Steam screenshots)
    unsigned int log_interval_ms = 2000;
};

VrConfig LoadOrCreateVrConfig(const std::wstring& ini_path);

}  // namespace tt3_vr
