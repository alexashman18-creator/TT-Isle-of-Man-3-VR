// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors

#include "vr/vr_haptics.h"

#include <algorithm>
#include <cmath>

namespace tt3_vr {

namespace {

constexpr float kPi = 3.14159265358979323846f;

float WrapAngle(float a) {
    while (a > kPi) a -= 2.0f * kPi;
    while (a < -kPi) a += 2.0f * kPi;
    return a;
}

// Synthesize realistic 6-speed Superbike normalized RPM (0..1) from speed (km/h) & throttle.
float SynthesizeSuperbikeRpm(float speed_kmh, float throttle) {
    if (speed_kmh < 4.0f) {
        // Idle + standstill throttle blip
        return std::clamp(0.14f + throttle * 0.65f, 0.12f, 0.92f);
    }
    // 6-speed TT Superbike approximate top speeds per gear (km/h)
    static constexpr float kGearTop[6] = {135.0f, 185.0f, 230.0f, 270.0f, 305.0f, 338.0f};
    static constexpr float kGearMin[6] = {  0.0f,  95.0f, 145.0f, 190.0f, 235.0f, 275.0f};
    int gear = 0;
    for (int g = 0; g < 6; ++g) {
        gear = g;
        if (speed_kmh <= kGearTop[g] * 0.96f) break;
    }
    const float span = std::max(10.0f, kGearTop[gear] - kGearMin[gear]);
    const float base = std::clamp((speed_kmh - kGearMin[gear]) / span, 0.0f, 1.0f);
    // Remap to active rev range [0.32..0.98] + slight throttle load boost
    return std::clamp(0.32f + base * 0.64f + throttle * 0.06f, 0.15f, 1.0f);
}

}  // namespace

void VrHapticsSynth::Reset() {
    has_prev_ = false;
    prev_vy_ = 0.0f;
    prev_roll_ = 0.0f;
    prev_yaw_ = 0.0f;
    speed_mps_ = 0.0f;
    rpm_norm_ = 0.0f;
    turn_intensity_ = 0.0f;
    kerb_energy_ = 0.0f;
    landing_env_ = 0.0f;
    airborne_time_ = 0.0f;
    airborne_ = false;
}

void VrHapticsSynth::Update(float dt_sec,
                            bool riding,
                            const float world_3x4[12],
                            bool has_world,
                            float throttle,
                            float brake,
                            float xinput_left,
                            float xinput_right,
                            const VrConfig& cfg,
                            float& out_left,
                            float& out_right) {
    out_left = xinput_left;
    out_right = xinput_right;

    if (!riding || !has_world || dt_sec <= 1e-4f || dt_sec > 0.25f) {
        if (!riding) Reset();
        return;
    }

    phase_sec_ += dt_sec;
    if (phase_sec_ > 1000.0f) phase_sec_ -= 1000.0f;

    const float px = world_3x4[3];
    const float py = world_3x4[7];
    const float pz = world_3x4[11];

    // Right-handed +Y up, -Z forward: right axis = col 0, forward = -col 2
    const float rx = world_3x4[0], ry = world_3x4[4], rz = world_3x4[8];
    const float fx = -world_3x4[2], fz = -world_3x4[10];
    const float roll = std::atan2(-ry, std::sqrt(rx * rx + rz * rz));
    const float yaw = std::atan2(fx, fz);

    if (!has_prev_) {
        prev_pos_[0] = px; prev_pos_[1] = py; prev_pos_[2] = pz;
        prev_vy_ = 0.0f;
        prev_roll_ = roll;
        prev_yaw_ = yaw;
        has_prev_ = true;
        return;
    }

    const float dx = px - prev_pos_[0];
    const float dy = py - prev_pos_[1];
    const float dz = pz - prev_pos_[2];
    const float step_dist = std::sqrt(dx * dx + dy * dy + dz * dz);

    // Teleport / respawn guard
    if (step_dist > 8.0f) {
        Reset();
        return;
    }

    const float inst_speed = std::clamp(step_dist / dt_sec, 0.0f, 125.0f);
    const float vy = dy / dt_sec;
    const float ay = (vy - prev_vy_) / dt_sec;
    const float roll_rate = (roll - prev_roll_) / dt_sec;
    const float yaw_rate = WrapAngle(yaw - prev_yaw_) / dt_sec;

    prev_pos_[0] = px; prev_pos_[1] = py; prev_pos_[2] = pz;
    prev_vy_ = vy;
    prev_roll_ = roll;
    prev_yaw_ = yaw;

    // Smooth speed and turn intensity
    const float alpha_spd = std::clamp(dt_sec * 12.0f, 0.0f, 1.0f);
    speed_mps_ += (inst_speed - speed_mps_) * alpha_spd;
    const float speed_kmh = speed_mps_ * 3.6f;

    const float lean_norm = std::clamp(std::fabs(roll) / 0.85f, 0.0f, 1.0f);
    const float yaw_norm = std::clamp(std::fabs(yaw_rate) / 1.8f, 0.0f, 1.0f);
    const float inst_turn = std::clamp(std::max(lean_norm, yaw_norm), 0.0f, 1.0f);
    turn_intensity_ += (inst_turn - turn_intensity_) * std::clamp(dt_sec * 6.0f, 0.0f, 1.0f);

    // 1. Engine-rev buzz (continuous low-amplitude vibration scaled by RPM & throttle)
    const float target_rpm = SynthesizeSuperbikeRpm(speed_kmh, throttle);
    rpm_norm_ += (target_rpm - rpm_norm_) * std::clamp(dt_sec * 10.0f, 0.0f, 1.0f);
    const float engine_pulse = 0.75f + 0.25f * std::sin(phase_sec_ * (35.0f + rpm_norm_ * 95.0f));
    const float engine_amp = cfg.haptics_engine_strength * (0.04f + 0.22f * rpm_norm_ * rpm_norm_ * (0.55f + 0.45f * throttle)) * engine_pulse;

    // 2. Airborne & landing thump (vertical acceleration crest -> compression impact)
    if (speed_mps_ > 14.0f && ay < -6.0f) {
        airborne_time_ += dt_sec;
        if (airborne_time_ > 0.09f) airborne_ = true;
    } else if (ay > 12.0f) {
        if (airborne_ || ay > 22.0f) {
            const float impact = std::clamp((ay - 10.0f) / 35.0f, 0.25f, 1.0f);
            landing_env_ = std::max(landing_env_, impact);
        }
        airborne_ = false;
        airborne_time_ = 0.0f;
    } else {
        airborne_time_ = std::max(0.0f, airborne_time_ - dt_sec * 2.0f);
        if (airborne_time_ <= 0.0f) airborne_ = false;
    }
    landing_env_ = std::max(0.0f, landing_env_ - dt_sec * 4.5f);
    const float landing_amp = cfg.haptics_landing_strength * landing_env_;

    // 3. Kerb / rumble-strip & road-bump pulses (high-frequency vertical + roll chatter at speed)
    if (speed_mps_ > 8.0f && !airborne_) {
        const float chatter = std::clamp((std::fabs(ay) - 3.5f) / 18.0f, 0.0f, 1.0f)
                            + 0.35f * std::clamp((std::fabs(roll_rate) - 0.8f) / 3.5f, 0.0f, 1.0f);
        kerb_energy_ += (std::clamp(chatter, 0.0f, 1.0f) - kerb_energy_) * std::clamp(dt_sec * 16.0f, 0.0f, 1.0f);
    } else {
        kerb_energy_ *= std::max(0.0f, 1.0f - dt_sec * 10.0f);
    }
    const float kerb_mod = 0.5f + 0.5f * std::sin(phase_sec_ * (55.0f + speed_mps_ * 1.4f));
    const float kerb_amp = cfg.haptics_kerb_strength * kerb_energy_ * 0.55f * kerb_mod;

    // 4. Wheel slip buzz (high throttle at steep lean OR hard braking at speed)
    float slip = 0.0f;
    if (speed_mps_ > 10.0f && !airborne_) {
        const float accel_slip = std::max(0.0f, throttle - 0.55f) * 2.2f * std::max(0.0f, lean_norm - 0.35f) * 1.5f;
        const float brake_slip = std::max(0.0f, brake - 0.60f) * 2.5f * std::clamp(speed_mps_ / 50.0f, 0.2f, 1.0f);
        slip = std::clamp(std::max(accel_slip, brake_slip), 0.0f, 1.0f);
    }
    const float slip_mod = 0.6f + 0.4f * std::sin(phase_sec_ * 82.0f);
    const float slip_amp = cfg.haptics_slip_strength * slip * 0.48f * slip_mod;

    // Combine with directional emphasis: right grip feels more throttle/rear slip, left feels more front brake/kerb
    const float synth_l = std::clamp(engine_amp * 0.85f + kerb_amp + slip_amp * 0.85f + landing_amp, 0.0f, 1.0f);
    const float synth_r = std::clamp(engine_amp * 1.10f + kerb_amp * 0.90f + slip_amp * 1.05f + landing_amp, 0.0f, 1.0f);

    const float master = std::clamp(cfg.haptics_intensity, 0.0f, 1.0f);
    out_left = std::clamp(std::max(xinput_left, synth_l * master) + 0.25f * std::min(xinput_left, synth_l * master), 0.0f, 1.0f);
    out_right = std::clamp(std::max(xinput_right, synth_r * master) + 0.25f * std::min(xinput_right, synth_r * master), 0.0f, 1.0f);
}

}  // namespace tt3_vr
