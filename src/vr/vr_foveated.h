// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors

#pragma once

#include <d3d11.h>
#include <cstdint>

#define XR_NO_PROTOTYPES
#include "openxr/openxr.h"

namespace tt3_vr {

// Feature 1: Fixed Foveated Rendering via NVIDIA Variable Rate Shading (NVAPI D3D11).
// Completely isolated: if nvapi64.dll or VRS hardware is unavailable, all methods safely no-op.
class VrFoveated {
public:
    VrFoveated() = default;
    ~VrFoveated();

    // Initializes NVAPI dynamically from nvapi64.dll. Safe to call once on D3D11 init.
    bool Initialize(ID3D11Device* device);
    void Shutdown();

    bool IsAvailable() const { return available_; }
    bool IsActive() const { return active_; }

    // Bind per-eye VRS shading-rate image before scene geometry/lighting passes.
    // mode: 0=off, 1=low, 2=medium, 3=high. inner_radius: 0.0=preset default, else 0.18..0.70.
    void BeginScenePass(ID3D11DeviceContext* ctx,
                        int eye_index,
                        uint32_t width,
                        uint32_t height,
                        const XrFovf& fov,
                        int mode,
                        float inner_radius);

    // Unbind VRS before post-processing, tonemapping, UI/HUD, and swapchain blit.
    void EndScenePass(ID3D11DeviceContext* ctx);

private:
    bool RebuildEyePattern(int eye_index, uint32_t width, uint32_t height,
                           const XrFovf& fov, int mode, float inner_radius);
    void ReleasePatterns();

    ID3D11Device* device_ = nullptr;
    HMODULE nvapi_dll_ = nullptr;
    bool nvapi_inited_ = false;
    bool available_ = false;
    bool active_ = false;

    struct EyeVrs {
        ID3D11Texture2D* tex = nullptr;
        IUnknown* srrv = nullptr;  // ID3D11NvShadingRateResourceView*
        uint32_t width = 0;
        uint32_t height = 0;
        int mode = -1;
        float inner_radius = -1.0f;
        float cx = -1.0f;
        float cy = -1.0f;
    };
    EyeVrs eyes_[2]{};
};

}  // namespace tt3_vr
