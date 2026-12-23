// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors

#pragma once

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>

#define XR_USE_GRAPHICS_API_D3D11
#define XR_NO_PROTOTYPES
#include "openxr/openxr.h"
#include "openxr/openxr_platform.h"

#include <cstdint>
#include <string>
#include <vector>

namespace tt3_vr {

struct EyePoseState {
    XrPosef pose{};
    XrFovf fov{};
    bool valid = false;
};

class OpenXrD3D11 {
public:
    OpenXrD3D11() = default;
    ~OpenXrD3D11();

    bool Initialize(const std::wstring& exe_dir, ID3D11Device* device, ID3D11DeviceContext* context);
    void Shutdown();

    bool IsInitialized() const { return initialized_; }
    bool IsSessionRunning() const { return session_running_; }

    void PollEvents();
    bool ConsumeFocusJustEntered();

    // Copies/blits backbuffer into eye_index (0=Left, 1=Right) OpenXR swapchain,
    // records the pose/fov it was rendered with, and submits a stereo frame to OpenXR.
    bool SubmitEyeAndEndFrame(ID3D11Texture2D* backbuffer,
                              int eye_index,
                              const EyePoseState& rendered_eye,
                              bool use_cinema_quad = false,
                              bool fxaa_enabled = false,
                              float sharpen_strength = 0.0f);

    // Latest predicted poses/FOVs for the next game frame.
    bool GetLatestViews(EyePoseState out_views[2]) const;

    uint32_t RecommendedWidth() const { return rec_width_; }
    uint32_t RecommendedHeight() const { return rec_height_; }
    uint32_t BackbufferWidth() const { return copy_w_; }
    uint32_t BackbufferHeight() const { return copy_h_; }

private:
    bool LoadLoaderAndProcs(const std::wstring& exe_dir);
    bool CreateBlitPipeline();
    bool EnsureStagingCopy(ID3D11Texture2D* backbuffer);
    bool BlitTextureToRtv(ID3D11Texture2D* src_tex, ID3D11RenderTargetView* dst_rtv,
                          uint32_t w, uint32_t h, bool fxaa_enabled, float sharpen_strength);

    HMODULE loader_mod_ = nullptr;
    PFN_xrGetInstanceProcAddr pfn_get_proc_ = nullptr;
    PFN_xrCreateInstance pfn_create_instance_ = nullptr;
    PFN_xrDestroyInstance pfn_destroy_instance_ = nullptr;
    PFN_xrGetInstanceProperties pfn_get_instance_props_ = nullptr;
    PFN_xrGetSystem pfn_get_system_ = nullptr;
    PFN_xrGetSystemProperties pfn_get_system_props_ = nullptr;
    PFN_xrEnumerateViewConfigurationViews pfn_enum_view_cfg_ = nullptr;
    PFN_xrGetD3D11GraphicsRequirementsKHR pfn_get_d3d11_reqs_ = nullptr;
    PFN_xrCreateSession pfn_create_session_ = nullptr;
    PFN_xrDestroySession pfn_destroy_session_ = nullptr;
    PFN_xrBeginSession pfn_begin_session_ = nullptr;
    PFN_xrEndSession pfn_end_session_ = nullptr;
    PFN_xrCreateReferenceSpace pfn_create_ref_space_ = nullptr;
    PFN_xrDestroySpace pfn_destroy_space_ = nullptr;
    PFN_xrEnumerateSwapchainFormats pfn_enum_sc_formats_ = nullptr;
    PFN_xrCreateSwapchain pfn_create_swapchain_ = nullptr;
    PFN_xrDestroySwapchain pfn_destroy_swapchain_ = nullptr;
    PFN_xrEnumerateSwapchainImages pfn_enum_sc_images_ = nullptr;
    PFN_xrAcquireSwapchainImage pfn_acquire_sc_image_ = nullptr;
    PFN_xrWaitSwapchainImage pfn_wait_sc_image_ = nullptr;
    PFN_xrReleaseSwapchainImage pfn_release_sc_image_ = nullptr;
    PFN_xrPollEvent pfn_poll_event_ = nullptr;
    PFN_xrWaitFrame pfn_wait_frame_ = nullptr;
    PFN_xrBeginFrame pfn_begin_frame_ = nullptr;
    PFN_xrEndFrame pfn_end_frame_ = nullptr;
    PFN_xrLocateViews pfn_locate_views_ = nullptr;

    ID3D11Device* device_ = nullptr;
    ID3D11DeviceContext* context_ = nullptr;

    XrInstance instance_ = XR_NULL_HANDLE;
    XrSystemId system_id_ = XR_NULL_SYSTEM_ID;
    XrSession session_ = XR_NULL_HANDLE;
    XrSpace local_space_ = XR_NULL_HANDLE;
    XrSessionState session_state_ = XR_SESSION_STATE_UNKNOWN;

    uint32_t rec_width_ = 0;
    uint32_t rec_height_ = 0;
    int64_t swapchain_format_ = 0;

    struct EyeSwapchain {
        XrSwapchain handle = XR_NULL_HANDLE;
        std::vector<XrSwapchainImageD3D11KHR> images;
        std::vector<ID3D11RenderTargetView*> rtvs;
        bool has_submitted_once = false;
        EyePoseState submitted_pose{};
    };
    EyeSwapchain eyes_[2]{};

    EyePoseState latest_views_[2]{};
    bool initialized_ = false;
    bool session_running_ = false;
    bool focus_just_entered_ = false;
    bool failed_permanently_ = false;

    // Blit pipeline resources
    ID3D11VertexShader* blit_vs_ = nullptr;
    ID3D11PixelShader* blit_ps_ = nullptr;
    ID3D11SamplerState* blit_sampler_ = nullptr;
    ID3D11RasterizerState* blit_rs_ = nullptr;
    ID3D11DepthStencilState* blit_dss_ = nullptr;
    ID3D11BlendState* blit_bs_ = nullptr;
    ID3D11Buffer* blit_cb_ = nullptr;

    ID3D11Texture2D* copy_tex_ = nullptr;
    ID3D11ShaderResourceView* copy_srv_ = nullptr;
    uint32_t copy_w_ = 0;
    uint32_t copy_h_ = 0;
    DXGI_FORMAT copy_fmt_ = DXGI_FORMAT_UNKNOWN;
};

}  // namespace tt3_vr
