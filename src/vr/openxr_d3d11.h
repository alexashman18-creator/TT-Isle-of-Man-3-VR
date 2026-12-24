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

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>
#include "vr/vr_hands.h"

namespace tt3_vr {

struct HudQuadLayerParams {
    ID3D11ShaderResourceView* srv = nullptr;
    uint32_t width = 0;
    uint32_t height = 0;
    XrPosef pose{};
    float size_width_m = 0.75f;
    float size_height_m = 0.42f;
};

struct EyePoseState {
    XrPosef pose{};
    XrFovf fov{};
    bool valid = false;
};

struct XrControllerState {
    bool active = false;
    float left_stick_x = 0.0f;
    float left_stick_y = 0.0f;
    float right_stick_x = 0.0f;
    float right_stick_y = 0.0f;
    float left_trigger = 0.0f;
    float right_trigger = 0.0f;
    float left_grip = 0.0f;
    float right_grip = 0.0f;
    bool btn_a = false;
    bool btn_b = false;
    bool btn_x = false;
    bool btn_y = false;
    bool btn_menu = false;
    bool left_stick_click = false;
    bool right_stick_click = false;

    bool left_pose_valid = false;
    XrPosef left_grip_pose{};
    bool right_pose_valid = false;
    XrPosef right_grip_pose{};

    // Capacitive touch (finger animation for Free-movement hands)
    bool left_thumb_touch = false;    // X/Y, left stick or left thumbrest touched
    bool right_thumb_touch = false;   // A/B, right stick or right thumbrest touched
    bool left_index_touch = false;    // left trigger touched
    bool right_index_touch = false;   // right trigger touched
};

class OpenXrD3D11 {
public:
    OpenXrD3D11() = default;
    ~OpenXrD3D11();

    // Idempotent: may be called every frame. On transient failures (headset not yet
    // detected, runtime not running, session setup failed) it returns false and retries
    // on a throttled timer (every 2 s) on subsequent calls, until it succeeds.
    bool Initialize(const std::wstring& exe_dir, ID3D11Device* device, ID3D11DeviceContext* context);
    void Shutdown();

    // Returns true once after the OpenXR session/instance was lost (e.g. Virtual Desktop
    // disconnected) and torn down; the mod is then back in the retry loop.
    bool ConsumeSessionLost();

    bool IsInitialized() const { return initialized_; }
    bool IsSessionRunning() const { return session_running_; }
    bool IsSessionFocused() const { return session_state_ == XR_SESSION_STATE_FOCUSED; }

    void PollEvents();
    // Stops all further frame submission / XR calls (game exiting, swapchain or device gone).
    void StopForShutdown(const char* why, bool teardown_on_render_thread = false);
    bool IsStopped() const { return stopped_; }
    // Releases retired (deferred-destroy) D3D resources whose grace period has passed.
    void PumpRetiredResources(bool force = false);
    bool ConsumeFocusJustEntered();

    // Copies/blits backbuffer into eye_index (0=Left, 1=Right) OpenXR swapchain,
    // records the pose/fov it was rendered with, and submits a stereo frame to OpenXR.
    // Optionally composites an RGBA8 overlay quad (e.g. in-game VR menu) on top.
    bool SubmitEyeAndEndFrame(ID3D11Texture2D* backbuffer,
                              int eye_index,
                              const EyePoseState& rendered_eye,
                              bool use_cinema_quad = false,
                              bool fxaa_enabled = false,
                              float sharpen_strength = 0.0f,
                              const uint32_t* overlay_rgba = nullptr,
                              uint32_t overlay_w = 0,
                              uint32_t overlay_h = 0,
                              const XrPosef* overlay_pose = nullptr,
                              float vignette_strength = 0.0f,
                              const HudQuadLayerParams* hud_layer = nullptr,
                              const HandsRenderParams* hands_params = nullptr);

    // Same-frame dual-eye stereo: captures Eye 0 (Left) backbuffer into a persistent GPU texture
    // between Pass 0 and Pass 1, then submits both Left and Right eyes in one xrEndFrame.
    bool CaptureLeftEye(ID3D11Texture2D* backbuffer);
    bool SubmitDualEyesAndEndFrame(ID3D11Texture2D* right_backbuffer,
                                   const EyePoseState& left_pose,
                                   const EyePoseState& right_pose,
                                   bool fxaa_enabled = false,
                                   float sharpen_strength = 0.0f,
                                   const uint32_t* overlay_rgba = nullptr,
                                   uint32_t overlay_w = 0,
                                   uint32_t overlay_h = 0,
                                   const XrPosef* overlay_pose = nullptr,
                                   float vignette_strength = 0.0f,
                                   const HudQuadLayerParams* hud_layer = nullptr,
                                   const HandsRenderParams* hands_params = nullptr);
    void RecordDualCpuTimings(double eye0_ms, double eye1_ms);
    void MarkDualEye0GpuEnd();
    double LastGpuGameMs() const { return last_gpu_game_ms_; }
    double RuntimeRefreshHz() const { return runtime_refresh_hz_; }

    // Latest predicted poses/FOVs for the next game frame.
    bool GetLatestViews(EyePoseState out_views[2]) const;

    // Latest synced Quest 3 Touch controller state.
    XrControllerState GetControllerState() const;

    // Queue haptic rumble amplitudes (0.0..1.0) for left & right Touch controllers.
    void SetHapticRumble(float left_amp, float right_amp);
    // Cinema: true = show the centre 16:9 band of a tall (VR-sized) backbuffer; false = whole frame pillarboxed.
    void SetCinemaCrop16x9(bool crop) { cinema_crop_16x9_ = crop; }

    uint32_t RecommendedWidth() const { return rec_width_; }
    uint32_t RecommendedHeight() const { return rec_height_; }
    uint32_t BackbufferWidth() const { return copy_w_; }
    uint32_t BackbufferHeight() const { return copy_h_; }
    ID3D11Device* Device() const { return device_; }
    ID3D11DeviceContext* Context() const { return context_; }

private:
    bool LoadLoaderAndProcs(const std::wstring& exe_dir);
    bool CreateInstanceAndLoadProcs();
    bool TryFinishSetup();
    void NoteRetryableFailure(const char* what, XrResult r);
    void TearDownXr(bool destroy_instance, bool lost);
    bool CreateBlitPipeline();
    bool InitActions();
    void SyncActions(XrTime predicted_display_time);
    void ApplyPendingHaptics();
    bool EnsureOverlaySwapchain(uint32_t w, uint32_t h);
    bool EnsureHudSwapchain(uint32_t w, uint32_t h);
    bool EnsureStagingCopy(ID3D11Texture2D* backbuffer);
    bool EnsureLeftEyeCopy(ID3D11Texture2D* backbuffer);
    bool EnsurePerfQueries();
    void ReleasePerfQueries();
    bool EnsureCinemaSwapchain();
    bool BlitCinemaLetterbox(ID3D11Texture2D* backbuffer, ID3D11RenderTargetView* dst_rtv);
    void RetireResource(IUnknown* r);
    bool BlitSrvToRtv(ID3D11ShaderResourceView* src_srv, uint32_t src_w, uint32_t src_h,
                      ID3D11RenderTargetView* dst_rtv, uint32_t dst_w, uint32_t dst_h,
                      bool fxaa_enabled, float sharpen_strength,
                      float vignette_strength = 0.0f, bool hud_alpha_mode = false);
    bool BlitTextureToRtv(ID3D11Texture2D* src_tex, ID3D11RenderTargetView* dst_rtv,
                          uint32_t w, uint32_t h, bool fxaa_enabled, float sharpen_strength,
                          float vignette_strength = 0.0f);
    bool SubmitFrameInternal(ID3D11Texture2D* backbuffer,
                             bool dual_eye,
                             int eye_index,
                             const EyePoseState& left_or_single_pose,
                             const EyePoseState& right_pose,
                             bool use_cinema_quad,
                             bool fxaa_enabled,
                             float sharpen_strength,
                             const uint32_t* overlay_rgba,
                             uint32_t overlay_w,
                             uint32_t overlay_h,
                             const XrPosef* overlay_pose,
                             float vignette_strength,
                             const HudQuadLayerParams* hud_layer,
                             const HandsRenderParams* hands_params);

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

    // OpenXR input & haptics procs
    PFN_xrStringToPath pfn_string_to_path_ = nullptr;
    PFN_xrCreateActionSet pfn_create_action_set_ = nullptr;
    PFN_xrDestroyActionSet pfn_destroy_action_set_ = nullptr;
    PFN_xrCreateAction pfn_create_action_ = nullptr;
    PFN_xrDestroyAction pfn_destroy_action_ = nullptr;
    PFN_xrSuggestInteractionProfileBindings pfn_suggest_bindings_ = nullptr;
    PFN_xrAttachSessionActionSets pfn_attach_action_sets_ = nullptr;
    PFN_xrCreateActionSpace pfn_create_action_space_ = nullptr;
    PFN_xrLocateSpace pfn_locate_space_ = nullptr;
    PFN_xrSyncActions pfn_sync_actions_ = nullptr;
    PFN_xrGetActionStateBoolean pfn_get_action_bool_ = nullptr;
    PFN_xrGetActionStateFloat pfn_get_action_float_ = nullptr;
    PFN_xrGetActionStateVector2f pfn_get_action_vec2_ = nullptr;
    PFN_xrApplyHapticFeedback pfn_apply_haptic_ = nullptr;
    PFN_xrStopHapticFeedback pfn_stop_haptic_ = nullptr;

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

    // Menu overlay quad swapchain
    XrSwapchain overlay_sc_ = XR_NULL_HANDLE;
    std::vector<XrSwapchainImageD3D11KHR> overlay_images_;
    uint32_t overlay_w_ = 0;
    uint32_t overlay_h_ = 0;
    bool overlay_is_bgra_ = false;
    std::vector<uint32_t> overlay_scratch_;

    // Dedicated HUD Quad Swapchain (Feature 2: Dash / Floating HUD)
    XrSwapchain hud_sc_ = XR_NULL_HANDLE;
    std::vector<XrSwapchainImageD3D11KHR> hud_images_;
    std::vector<ID3D11RenderTargetView*> hud_rtvs_;
    uint32_t hud_w_ = 0;
    uint32_t hud_h_ = 0;

    // Dedicated 16:9 cinema quad swapchain (menus, logos, intros, replays)
    bool cinema_crop_16x9_ = false;
    static constexpr uint32_t kCinemaWidth = 1920;
    static constexpr uint32_t kCinemaHeight = 1080;
    XrSwapchain cinema_sc_ = XR_NULL_HANDLE;
    std::vector<XrSwapchainImageD3D11KHR> cinema_images_;
    std::vector<ID3D11RenderTargetView*> cinema_rtvs_;
    bool cinema_failed_ = false;

    bool stopped_ = false;
    uint64_t frame_serial_ = 0;
    struct RetiredResource {
        IUnknown* ptr = nullptr;
        uint64_t frame = 0;
        ULONGLONG tick = 0;
    };
    std::vector<RetiredResource> retired_;

    // 3D Gloved Hands Renderer (Feature 3, lazily initialized when enabled)
    bool EnsureHandsRenderer();
    VrHandsRenderer hands_renderer_;
    bool hands_init_attempted_ = false;

    // OpenXR Actions (Oculus Touch / Quest 3)
    bool actions_ready_ = false;
    XrActionSet action_set_ = XR_NULL_HANDLE;
    XrAction act_left_stick_ = XR_NULL_HANDLE;
    XrAction act_right_stick_ = XR_NULL_HANDLE;
    XrAction act_left_trigger_ = XR_NULL_HANDLE;
    XrAction act_right_trigger_ = XR_NULL_HANDLE;
    XrAction act_left_grip_ = XR_NULL_HANDLE;
    XrAction act_right_grip_ = XR_NULL_HANDLE;
    XrAction act_btn_a_ = XR_NULL_HANDLE;
    XrAction act_btn_b_ = XR_NULL_HANDLE;
    XrAction act_btn_x_ = XR_NULL_HANDLE;
    XrAction act_btn_y_ = XR_NULL_HANDLE;
    XrAction act_btn_menu_ = XR_NULL_HANDLE;
    XrAction act_l3_ = XR_NULL_HANDLE;
    XrAction act_r3_ = XR_NULL_HANDLE;
    XrAction act_left_pose_ = XR_NULL_HANDLE;
    XrAction act_right_pose_ = XR_NULL_HANDLE;
    XrAction act_haptic_left_ = XR_NULL_HANDLE;
    XrAction act_haptic_right_ = XR_NULL_HANDLE;
    XrAction act_left_thumb_touch_ = XR_NULL_HANDLE;
    XrAction act_right_thumb_touch_ = XR_NULL_HANDLE;
    XrAction act_left_trigger_touch_ = XR_NULL_HANDLE;
    XrAction act_right_trigger_touch_ = XR_NULL_HANDLE;
    XrSpace left_hand_space_ = XR_NULL_HANDLE;
    XrSpace right_hand_space_ = XR_NULL_HANDLE;

    mutable std::mutex ctrl_mutex_;
    XrControllerState ctrl_state_{};
    std::atomic<float> haptic_left_amp_{0.0f};
    std::atomic<float> haptic_right_amp_{0.0f};
    bool prev_haptic_left_on_ = false;
    bool prev_haptic_right_on_ = false;

    EyePoseState latest_views_[2]{};
    bool initialized_ = false;
    bool session_running_ = false;
    bool focus_just_entered_ = false;
    bool failed_permanently_ = false;
    bool loader_loaded_ = false;
    bool procs_loaded_ = false;
    ULONGLONG next_retry_tick_ = 0;
    ULONGLONG last_wait_log_tick_ = 0;
    bool logged_wait_ = false;
    uint32_t retry_count_ = 0;
    bool session_lost_flag_ = false;

    // Blit pipeline resources
    ID3D11VertexShader* blit_vs_ = nullptr;
    ID3D11PixelShader* blit_ps_ = nullptr;
    ID3D11SamplerState* blit_sampler_ = nullptr;
    ID3D11SamplerState* blit_point_sampler_ = nullptr;
    ID3D11RasterizerState* blit_rs_ = nullptr;
    ID3D11DepthStencilState* blit_dss_ = nullptr;
    ID3D11BlendState* blit_bs_ = nullptr;
    ID3D11Buffer* blit_cb_ = nullptr;

    ID3D11Texture2D* copy_tex_ = nullptr;
    ID3D11ShaderResourceView* copy_srv_ = nullptr;
    uint32_t copy_w_ = 0;
    uint32_t copy_h_ = 0;
    DXGI_FORMAT copy_fmt_ = DXGI_FORMAT_UNKNOWN;

    // Persistent Left-Eye capture texture for same-frame dual-eye stereo
    ID3D11Texture2D* left_eye_tex_ = nullptr;
    ID3D11ShaderResourceView* left_eye_srv_ = nullptr;
    uint32_t left_eye_w_ = 0;
    uint32_t left_eye_h_ = 0;
    DXGI_FORMAT left_eye_fmt_ = DXGI_FORMAT_UNKNOWN;

    // Non-blocking D3D11 GPU timestamp query ring for [perf] diagnostics
    static constexpr int kPerfQueryCount = 4;
    struct PerfQuerySlot {
        ID3D11Query* disjoint = nullptr;
        ID3D11Query* ts_frame_start = nullptr;
        ID3D11Query* ts_eye0_end = nullptr;
        ID3D11Query* ts_blit_start = nullptr;
        ID3D11Query* ts_blit_end = nullptr;
        bool active = false;
        bool completed = false;
        bool has_eye0_end = false;
    };
    PerfQuerySlot perf_q_[kPerfQueryCount]{};
    bool perf_queries_ready_ = false;
    int perf_q_cur_ = 0;
    double last_eye0_cpu_ms_ = 0.0;
    double last_eye1_cpu_ms_ = 0.0;
    bool has_dual_cpu_ms_ = false;
    double last_gpu_game_ms_ = 0.0;
    double runtime_refresh_hz_ = 0.0;
    bool logged_runtime_hz_ = false;
    bool shutdown_permanent_ = false;
};

}  // namespace tt3_vr
