// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors

#pragma once

#include "vr/vr_config.h"

namespace tt3_vr {

// Feature 5: Telemetry-driven haptic synthesis (engine rev buzz, kerb pulses,
// wheel slip buzz, airborne/landing thump) merged with game XInput rumble.
// Also provides smoothed speed & turn intensity for Feature 4's comfort vignette.
class VrHapticsSynth {
public:
    void Reset();

    // Update once per frame using bike/camera world transform (row-major 3x4) + rider inputs.
    void Update(float dt_sec,
                bool riding,
                const float world_3x4[12],
                bool has_world,
                float throttle,
                float brake,
                float xinput_left,
                float xinput_right,
                const VrConfig& cfg,
                float& out_left,
                float& out_right);

    float SpeedKmh() const { return speed_mps_ * 3.6f; }
    float RpmNorm() const { return rpm_norm_; }
    float TurnIntensity() const { return turn_intensity_; }
    bool IsAirborne() const { return airborne_; }

private:
    bool has_prev_ = false;
    float prev_pos_[3]{};
    float prev_vy_ = 0.0f;
    float prev_roll_ = 0.0f;
    float prev_yaw_ = 0.0f;

    float speed_mps_ = 0.0f;
    float rpm_norm_ = 0.0f;
    float turn_intensity_ = 0.0f;
    float kerb_energy_ = 0.0f;
    float landing_env_ = 0.0f;
    float airborne_time_ = 0.0f;
    bool airborne_ = false;
    float phase_sec_ = 0.0f;
};

}  // namespace tt3_vr
