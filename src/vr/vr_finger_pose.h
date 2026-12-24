// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors
// Procedural finger pose for the Free-movement VR hands (pure math, unit-testable).

#pragma once

#include <algorithm>
#include <cmath>

namespace tt3_vr {

struct FingerInputs {
    float grip = 0.0f;         // squeeze 0..1 -> middle / ring / pinky curl
    float trigger = 0.0f;      // trigger 0..1 -> index curl
    bool thumb_touch = false;  // any thumb surface touched (A/B/X/Y, stick, thumbrest)
    bool index_touch = false;  // trigger touched -> index rests partly curled
    bool grabbed = false;      // hand held on the handlebars -> full wrap
};

struct FingerPose {
    // Per-finger curl 0 (relaxed open) .. 1 (fully closed); [0]=thumb .. [4]=pinky
    float curl[5] = {0, 0, 0, 0, 0};
    bool initialized = false;
    double last_time_s = 0.0;
};

// Target curl values before smoothing.
inline void FingerTargets(const FingerInputs& in, float out[5]) {
    const float grip = std::clamp(in.grip, 0.0f, 1.0f);
    const float trig = std::clamp(in.trigger, 0.0f, 1.0f);
    // Index: trigger pull curls it; resting on the trigger gives a partial curl; lifted = straight (point).
    float index = std::max(trig, in.index_touch ? 0.35f : 0.0f);
    if (in.grabbed) {
        out[0] = 1.0f;          // thumb wraps over the bar
        out[1] = index;         // index stays on the front brake lever (trigger)
        out[2] = 1.0f;          // middle / ring / pinky wrap the grip fully
        out[3] = 1.0f;
        out[4] = 1.0f;
        return;
    }
    out[0] = in.thumb_touch ? 1.0f : 0.0f;  // thumb rests down when touching, lifts when not
    out[1] = index;
    out[2] = grip;
    out[3] = grip;
    out[4] = grip;
}

// ~40 ms exponential low-pass. Returns false if nothing changed (caller may skip work).
inline void SmoothFingerPose(FingerPose& p, const FingerInputs& in, double now_s, float tau_s = 0.040f) {
    float tgt[5];
    FingerTargets(in, tgt);
    if (!p.initialized) {
        for (int i = 0; i < 5; ++i) p.curl[i] = tgt[i];
        p.initialized = true;
        p.last_time_s = now_s;
        return;
    }
    float dt = static_cast<float>(now_s - p.last_time_s);
    p.last_time_s = now_s;
    if (dt <= 0.0f) return;            // second eye of the same frame: keep pose
    dt = std::min(dt, 0.25f);
    const float a = 1.0f - std::exp(-dt / std::max(tau_s, 1e-4f));
    for (int i = 0; i < 5; ++i) p.curl[i] += (tgt[i] - p.curl[i]) * a;
}

// Joint flexion angles (degrees) for phalanx 0..2 of a finger at curl c.
// Fingers: MCP, PIP, DIP. Thumb: CMC opposition + MCP + IP (handled by caller via thumb flag).
inline void FingerJointAngles(int finger, float c, float out_deg[3]) {
    c = std::clamp(c, 0.0f, 1.0f);
    if (finger == 0) {
        // Thumb: lifted = relaxed slight bend; down = resting on the controller.
        out_deg[0] = 5.0f + 25.0f * c;
        out_deg[1] = 8.0f + 32.0f * c;
        out_deg[2] = 5.0f + 35.0f * c;
        return;
    }
    // Relaxed open hand keeps a slight natural curl.
    out_deg[0] = 6.0f + (80.0f - 6.0f) * c;
    out_deg[1] = 10.0f + (100.0f - 10.0f) * c;
    out_deg[2] = 5.0f + (70.0f - 5.0f) * c;
}

}  // namespace tt3_vr
