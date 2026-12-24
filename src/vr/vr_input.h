// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors

#pragma once

#include <windows.h>
#include <cstdint>
#include "vr/openxr_d3d11.h"
#include "vr/vr_config.h"
#include "vr/vr_math.h"

namespace tt3_vr {

class VrInput {
public:
    bool InstallXInputHooks();
    void UpdateConfig(const VrConfig& cfg);

    // Drops all virtual Quest controller state so the XInput hook passes the real
    // gamepad through unchanged (used while there is no OpenXR session).
    void ReleaseVirtualPad();
    void NotifyMenuToggled();

    // Called every frame with fresh Quest 3 controller state, HMD relative pose, and recenter yaw inverse.
    void UpdateFrame(const XrControllerState& ctrl,
                     const Quat& hmd_rel_q,
                     const Vec3& hmd_rel_p,
                     const Quat& ref_inv_yaw,
                     bool suppress_game_input,
                     bool riding = true);

    // Latest HMD pose in OpenXR LOCAL space (shoulder estimation + bar fallback).
    void SetHeadPose(const XrPosef& head, bool valid);

    // Captures neutral roll/handlebar pose on recenter.
    void CalibrateNeutral(const Quat& hmd_rel_q,
                          const XrControllerState& ctrl,
                          const Quat& ref_inv_yaw);

    // Returns current haptic amplitudes (0..1) scaled by HapticsIntensity for OpenXR.
    void GetHapticAmplitudes(float& out_left, float& out_right) const;

    // Fires a short grab/release or grab-ready haptic pulse on hand (0=left, 1=right).
    void TriggerArmHaptic(int hand, float amplitude, uint32_t duration_ms, bool is_ready = false);

    // Debug/telemetry values
    float LastSteerX() const;
    float LastThrottle() const;
    float LastBrake() const;
    float LastBarRollRad() const;
    bool GetCalibratedBarPose(XrVector3f& out_center, XrQuaternionf& out_yaw_q) const;

    // Detachable arms / grabbable bars: state produced by UpdateFrame.
    struct GrabState {
        bool enabled = false;          // GrabBars on and riding (not suppressed by the VR menu)
        bool held[2] = {false, false}; // [0]=left, [1]=right hand attached to its grip
        bool in_range[2] = {false, false};
        bool steer_active = false;     // both hands held: steering comes from the hands
        float bar_angle_rad = 0.0f;    // visual bar turn (about the bar's forward axis), 0 when not steering
        float steer = 0.0f;            // -1..1 steering output while steer_active
        XrPosef grip_pose[2]{};        // current virtual grip poses (bar turned by the hands)
        bool grip_pose_valid = false;
        XrPosef head_pose{};           // latest HMD pose (LOCAL space) for shoulder estimation
        bool head_pose_valid = false;
        float arm_calib_scale = 1.0f;  // from hand span at Recenter & Calibrate
        float tick[2] = {0.0f, 0.0f};  // pending grab/release tick amplitude per hand
        float ready[2] = {0.0f, 0.0f}; // pending grab-ready pulse amplitude per hand
    };
    bool GetGrabState(GrabState& out) const;

    // Sets live right-wrist twist throttle [0..1] from ArmMode=ingame_tracked (merged with RT).
    void SetTrackedTwistThrottle(float throttle_01);

private:
    static uint16_t ParseButtonMask(const std::string& name);
};

}  // namespace tt3_vr
