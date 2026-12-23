// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors
// RigidViewMatrix derived from itsloopyo/tt-isle-of-man-ride-on-the-edge-3-headtracking (MIT).

#pragma once

#include <cstring>

namespace tt3_vr {

inline constexpr int kMatrix34Floats = 12;
inline constexpr int kMatrix44Floats = 16;

// PlayAll Matrix34 is row-major 3x4:
//   col 0 = Right (+X), col 1 = Up (+Y), col 2 = Back (-Forward, +Z), col 3 = World Position.
inline void ApplyCameraLocalOffset(const float clean[kMatrix34Floats],
                                   float local_x, float local_y, float local_z,
                                   float out[kMatrix34Floats]) {
    std::memcpy(out, clean, sizeof(float) * kMatrix34Floats);
    out[3]  = clean[3]  + local_x * clean[0] + local_y * clean[1] + local_z * clean[2];
    out[7]  = clean[7]  + local_x * clean[4] + local_y * clean[5] + local_z * clean[6];
    out[11] = clean[11] + local_x * clean[8] + local_y * clean[9] + local_z * clean[10];
}

// inverse([R t; 0 1]) = [R^T  -R^T t; 0 1]
inline void RigidViewMatrix(const float world[kMatrix34Floats], float view[kMatrix44Floats]) {
    for (int r = 0; r < 3; ++r) {
        float dot = 0.0f;
        for (int c = 0; c < 3; ++c) {
            const float val = world[c * 4 + r];
            view[r * 4 + c] = val;
            dot += val * world[c * 4 + 3];
        }
        view[r * 4 + 3] = -dot;
    }
    view[12] = 0.0f;
    view[13] = 0.0f;
    view[14] = 0.0f;
    view[15] = 1.0f;
}

}  // namespace tt3_vr
