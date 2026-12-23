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

    // Called every frame with fresh Quest 3 controller state, HMD relative pose, and recenter yaw inverse.
    void UpdateFrame(const XrControllerState& ctrl,
                     const Quat& hmd_rel_q,
                     const Vec3& hmd_rel_p,
                     const Quat& ref_inv_yaw,
                     bool suppress_game_input);

    // Captures neutral roll/handlebar pose on recenter.
    void CalibrateNeutral(const Quat& hmd_rel_q,
                          const XrControllerState& ctrl,
                          const Quat& ref_inv_yaw);

    // Returns current haptic amplitudes (0..1) scaled by HapticsIntensity for OpenXR.
    void GetHapticAmplitudes(float& out_left, float& out_right) const;

    // Debug/telemetry values
    float LastSteerX() const;
    float LastThrottle() const;
    float LastBrake() const;
    float LastBarRollRad() const;
    bool GetCalibratedBarPose(XrVector3f& out_center, XrQuaternionf& out_yaw_q) const;

private:
    static uint16_t ParseButtonMask(const std::string& name);
};

}  // namespace tt3_vr
