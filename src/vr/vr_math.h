// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors
// RigidViewMatrix & CarryWithHead derived from itsloopyo/tt-isle-of-man-ride-on-the-edge-3-headtracking (MIT).

#pragma once

#include <algorithm>
#include <cmath>
#include <cstring>

namespace tt3_vr {

struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

struct Quat {
    float x = 0.0f, y = 0.0f, z = 0.0f, w = 1.0f;
};

inline Quat QuatNormalize(const Quat& q) {
    const float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (n < 1e-6f) return {0.0f, 0.0f, 0.0f, 1.0f};
    const float inv = 1.0f / n;
    return {q.x * inv, q.y * inv, q.z * inv, q.w * inv};
}

inline Quat QuatConj(const Quat& q) {
    return {-q.x, -q.y, -q.z, q.w};
}

inline Quat QuatMul(const Quat& a, const Quat& b) {
    return {
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
    };
}

inline Vec3 QuatRotate(const Quat& q, const Vec3& v) {
    const Quat vq{v.x, v.y, v.z, 0.0f};
    const Quat r = QuatMul(QuatMul(q, vq), QuatConj(q));
    return {r.x, r.y, r.z};
}

// Extract yaw-only rotation around +Y (right-handed, -Z forward).
inline Quat QuatYawOnly(const Quat& q) {
    const Vec3 fwd = QuatRotate(q, {0.0f, 0.0f, -1.0f});
    const float len = std::sqrt(fwd.x * fwd.x + fwd.z * fwd.z);
    if (len < 1e-5f) return {0.0f, 0.0f, 0.0f, 1.0f};
    const float yaw = std::atan2(-fwd.x, -fwd.z);
    const float half = 0.5f * yaw;
    return {0.0f, std::sin(half), 0.0f, std::cos(half)};
}

// Extract roll angle in radians (positive = head tilted right around -Z forward).
inline float QuatRollRad(const Quat& q) {
    const Vec3 right = QuatRotate(q, {1.0f, 0.0f, 0.0f});
    return std::atan2(-right.y, std::sqrt(right.x * right.x + right.z * right.z));
}

// Convert unit quaternion to row-major 3x3 rotation matrix.
inline void QuatToMat3(const Quat& q_in, float m[9]) {
    const Quat q = QuatNormalize(q_in);
    const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
    const float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
    const float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;

    m[0] = 1.0f - 2.0f * (yy + zz);
    m[1] = 2.0f * (xy - wz);
    m[2] = 2.0f * (xz + wy);

    m[3] = 2.0f * (xy + wz);
    m[4] = 1.0f - 2.0f * (xx + zz);
    m[5] = 2.0f * (yz - wx);

    m[6] = 2.0f * (xz - wy);
    m[7] = 2.0f * (yz + wx);
    m[8] = 1.0f - 2.0f * (xx + yy);
}

// Compose M_out = M_clean * [R(q_rel) | p_rel] where M is row-major 3x4.
inline void ComposeCameraPose(const float clean[12], const Quat& q_rel, const Vec3& p_rel, float out[12]) {
    float r_rel[9];
    QuatToMat3(q_rel, r_rel);

    for (int row = 0; row < 3; ++row) {
        const float c0 = clean[row * 4 + 0];
        const float c1 = clean[row * 4 + 1];
        const float c2 = clean[row * 4 + 2];
        for (int col = 0; col < 3; ++col) {
            out[row * 4 + col] = c0 * r_rel[0 * 3 + col]
                               + c1 * r_rel[1 * 3 + col]
                               + c2 * r_rel[2 * 3 + col];
        }
        out[row * 4 + 3] = clean[row * 4 + 3] + c0 * p_rel.x + c1 * p_rel.y + c2 * p_rel.z;
    }
}

// PlayAll Matrix44 (row-major, column-vector) rigid inverse of Matrix34.
inline void RigidViewMatrix44(const float world[12], float view[16]) {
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

// Carry an actor (helmet shell) from clean camera frame into tracked head-center frame.
inline void CarryWithHead(const float clean[12], const float tracked[12], float object[12]) {
    float to_cam[16];
    RigidViewMatrix44(clean, to_cam);

    float local[12];
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 4; ++c) {
            float sum = (c == 3) ? to_cam[r * 4 + 3] : 0.0f;
            for (int k = 0; k < 3; ++k) sum += to_cam[r * 4 + k] * object[k * 4 + c];
            local[r * 4 + c] = sum;
        }
    }
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 4; ++c) {
            float sum = (c == 3) ? tracked[r * 4 + 3] : 0.0f;
            for (int k = 0; k < 3; ++k) sum += tracked[r * 4 + k] * local[k * 4 + c];
            object[r * 4 + c] = sum;
        }
    }
}

// Replace X/Y asymmetric FOV in PlayAll's row-major column-vector projection matrix
// while preserving the engine's exact Z depth convention (rows 2 & 3).
// fov_multiplier > 1.0 widens the rendered FOV (zooms out slightly); < 1.0 narrows it.
inline void ApplyOpenXrFovToProjection(float proj[16],
                                       float angle_left, float angle_right,
                                       float angle_up, float angle_down,
                                       float fov_multiplier = 1.0f) {
    const float mul = std::clamp(fov_multiplier, 0.65f, 1.35f);
    const float l = std::tan(angle_left) * mul;
    const float r = std::tan(angle_right) * mul;
    const float u = std::tan(angle_up) * mul;
    const float d = std::tan(angle_down) * mul;
    const float w = r - l;
    const float h = u - d;
    if (std::fabs(w) < 1e-5f || std::fabs(h) < 1e-5f) return;

    const float z_sign = (proj[14] < 0.0f) ? 1.0f : -1.0f;
    proj[0] = 2.0f / w;
    proj[1] = 0.0f;
    proj[2] = z_sign * (r + l) / w;
    proj[3] = 0.0f;

    proj[4] = 0.0f;
    proj[5] = 2.0f / h;
    proj[6] = z_sign * (u + d) / h;
    proj[7] = 0.0f;
}

}  // namespace tt3_vr
