// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors

#pragma once

#include <d3d11.h>
#include <cstdint>

#define XR_NO_PROTOTYPES
#include "openxr/openxr.h"

#include "vr/vr_finger_pose.h"

namespace tt3_vr {

struct HandsRenderParams {
    bool visible = false;
    bool snap_to_bars = false;
    bool handlebar_mode = false;
    float bar_roll_rad = 0.0f;
    float throttle = 0.0f;
    bool left_valid = false;
    XrPosef left_pose{};
    bool right_valid = false;
    XrPosef right_pose{};
    // Calibrated neutral center in OpenXR LOCAL space (used when snapping to virtual handlebars)
    bool has_bar_center = false;
    XrVector3f bar_center{};
    XrQuaternionf bar_yaw_q{0.0f, 0.0f, 0.0f, 1.0f};

    // Detachable arms
    bool arms_visible = false;
    bool held[2] = {false, false};        // hand attached to its virtual grip (grabbable bars)
    XrPosef held_pose[2]{};               // grip pose for a held hand
    bool held_pose_valid = false;
    XrPosef head_pose{};                  // HMD pose (LOCAL) for shoulder estimation
    bool head_pose_valid = false;
    float shoulder_width = 0.38f;
    float shoulder_drop = 0.22f;
    float shoulder_back = 0.08f;
    float arm_length_scale = 1.0f;

    // Finger animation inputs per hand ([0] = left, [1] = right)
    float finger_grip[2] = {0.0f, 0.0f};
    float finger_trigger[2] = {0.0f, 0.0f};
    bool thumb_touch[2] = {false, false};
    bool index_touch[2] = {false, false};
};

// Feature 3: Renders shaded 3D gloved hands at Touch controller grip poses (or snapped to handlebars)
// directly into each OpenXR eye swapchain RTV with a dedicated self-occlusion depth buffer.
class VrHandsRenderer {
public:
    VrHandsRenderer() = default;
    ~VrHandsRenderer();

    bool Initialize(ID3D11Device* device, ID3D11DeviceContext* context);
    void Shutdown();
    bool IsReady() const { return ready_; }

    void RenderToEye(ID3D11RenderTargetView* eye_rtv,
                     uint32_t width,
                     uint32_t height,
                     const XrPosef& eye_pose,
                     const XrFovf& eye_fov,
                     const HandsRenderParams& params);

private:
    bool EnsureDepthBuffer(uint32_t width, uint32_t height);
    bool BuildHandMesh();
    bool BuildArmMeshes();
    void DrawMesh(ID3D11Buffer* vb, ID3D11Buffer* ib, uint32_t count, const float model[16], const float vp[16]);
    bool BuildSegmentMesh();
    void DrawFingers(int hand, const float hand_model[16], const float vp[16]);

    ID3D11Device* device_ = nullptr;
    ID3D11DeviceContext* context_ = nullptr;
    bool ready_ = false;

    ID3D11VertexShader* vs_ = nullptr;
    ID3D11PixelShader* ps_ = nullptr;
    ID3D11InputLayout* layout_ = nullptr;
    ID3D11Buffer* vb_ = nullptr;
    ID3D11Buffer* ib_ = nullptr;
    ID3D11Buffer* cb_ = nullptr;
    ID3D11RasterizerState* rs_right_ = nullptr;
    ID3D11RasterizerState* rs_left_ = nullptr;
    ID3D11DepthStencilState* dss_ = nullptr;
    ID3D11BlendState* bs_ = nullptr;
    uint32_t index_count_ = 0;

    ID3D11Buffer* arm_vb_[2] = {nullptr, nullptr};  // [0] forearm (wrist -> elbow), [1] upper arm (elbow -> shoulder)
    ID3D11Buffer* arm_ib_[2] = {nullptr, nullptr};
    uint32_t arm_index_count_[2] = {0, 0};

    ID3D11Buffer* seg_vb_ = nullptr;   // unit phalanx box: x,y in [-0.5,0.5], z in [0,1]
    ID3D11Buffer* seg_ib_ = nullptr;
    uint32_t seg_index_count_ = 0;
    FingerPose finger_pose_[2]{};

    ID3D11Texture2D* depth_tex_ = nullptr;
    ID3D11DepthStencilView* depth_dsv_ = nullptr;
    uint32_t depth_w_ = 0;
    uint32_t depth_h_ = 0;
};

}  // namespace tt3_vr
