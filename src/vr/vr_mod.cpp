// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors
// Camera and helmet hook architecture derived from itsloopyo/tt-isle-of-man-ride-on-the-edge-3-headtracking (MIT).

#include "vr/vr_mod.h"

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cctype>
#include <mutex>
#include <string>

#include "MinHook.h"
#include "build_profile.h"
#include "logging.h"
#include "safe_memory.h"
#include "vr/openxr_d3d11.h"
#include "vr/vr_config.h"
#include "vr/vr_crash.h"
#include "vr/vr_aob.h"
#include "vr/vr_hands.h"
#include "vr/vr_haptics.h"
#include "vr/vr_input.h"
#include "vr/vr_math.h"
#include "vr/vr_menu.h"

namespace tt3_vr {

namespace {

using DoUpdateFn = int(__fastcall*)(void*, void*, unsigned);
using InitFromCameraFn = void(__fastcall*)(void*, const void*, const void*, const void*);
using SetViewProjectionFn = void(__fastcall*)(void*, const float*, const float*);
using SetProjectionFn = void(__fastcall*)(void*, const float*);
using RebuildFrustumFn = void(__fastcall*)(void*);
using HelmetPlacementFn = int(__fastcall*)(void*);
using ActorSetWorldMatrixFn = void(__fastcall*)(void*, const float*);
using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using GetWindowClientSizeFn = void(__fastcall*)(HWND, int*, int*);
using Dx11DeviceResetWindowFn = int(__fastcall*)(void*, void*);
using GetVideoDeviceFn = void*(__fastcall*)();
using Dx11SetDeviceResetNeededFn = void(__fastcall*)(void*, void*);
using DeferredRenderLoopRenderFn = void(__fastcall*)(void*, void*);
using RenderLayerFlushFn = void(__fastcall*)(void*, bool);
using VideoDeviceLockCtxFn = void(__fastcall*)(void* video_device);
using RenderGBufferFn = void(__fastcall*)(void*, void*, const void*, const void*, bool);
using ToneMapperRenderFn = void(__fastcall*)(void*, void*, void*, const void*, std::uint16_t, const void*);
using HudRendererRenderFn = void(__fastcall*)(void*, void*, void*, void*, void*, const void*, int, bool);
using OMSetRenderTargetsFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, ID3D11RenderTargetView* const*, ID3D11DepthStencilView*);
using KtuGetPlayerFn = void*(__fastcall*)(void*, int);
using ActorGetWorldMatrixFn = const float*(__fastcall*)(void*);
using AaCvarUpdateValueFn = void(__fastcall*)(void*, std::uint16_t, std::uint8_t);
using GraphicOptionsApplyFn = void(__fastcall*)(void* graphic_options);

DoUpdateFn g_orig_do_update = nullptr;
InitFromCameraFn g_orig_init_from_camera = nullptr;
SetViewProjectionFn g_set_view_projection = nullptr;
SetProjectionFn g_set_projection = nullptr;
SetProjectionFn g_orig_set_projection = nullptr;
RebuildFrustumFn g_rebuild_frustum = nullptr;
using IKHandUpdateTargetFn = void(__fastcall*)(void*, const float*);
using IKSolve2BonesFn = void(__fastcall*)(void*, void*, void*, const float*, float*, bool, float, const float*);
HelmetPlacementFn g_orig_helmet_placement = nullptr;
IKHandUpdateTargetFn g_orig_ik_hand_update_target = nullptr;
IKSolve2BonesFn g_orig_ik_solve_2bones = nullptr;
std::atomic<std::uintptr_t> g_local_player_bike{0};
float g_last_clean_cam[12]{};
bool g_has_clean_cam = false;
XrControllerState g_latest_ctrl_for_ik{};
VrInput::GrabState g_latest_grab_for_ik{};
ActorSetWorldMatrixFn g_orig_actor_set_world_matrix = nullptr;
PresentFn g_orig_present = nullptr;
GetWindowClientSizeFn g_orig_get_window_client_size = nullptr;
Dx11DeviceResetWindowFn g_orig_dx11_device_reset_window = nullptr;
GetVideoDeviceFn g_get_video_device = nullptr;
Dx11SetDeviceResetNeededFn g_set_device_reset_needed = nullptr;
DeferredRenderLoopRenderFn g_orig_drl_render = nullptr;
RenderLayerFlushFn g_render_layer_flush = nullptr;
std::uintptr_t g_render_layer_static = 0;
std::uintptr_t g_render_pass_pool_count_addr = 0;
VideoDeviceLockCtxFn g_dx11_lock_context = nullptr;
VideoDeviceLockCtxFn g_dx11_unlock_context = nullptr;
std::uintptr_t g_game_context_static = 0;
std::uintptr_t g_ux_manager_static = 0;
IDXGISwapChain* g_active_swapchain = nullptr;
RenderGBufferFn g_orig_render_gbuffer = nullptr;
KtuGetPlayerFn g_ktu_get_player = nullptr;
ActorGetWorldMatrixFn g_actor_get_world_matrix = nullptr;
AaCvarUpdateValueFn g_aa_cvar_update_value = nullptr;
GraphicOptionsApplyFn g_graphic_options_apply = nullptr;
std::uintptr_t g_game_base = 0;
std::atomic<int> g_trace_present_n{0};
std::atomic<int> g_trace_drl_n{0};
std::atomic<int> g_trace_initcam_n{0};
std::atomic<int> g_trace_gbuffer_n{0};
std::atomic<int> g_trace_tonemap_n{0};
std::atomic<int> g_trace_hud_n{0};

OffsetTable g_offsets{};
std::uintptr_t g_node_transforms_static = 0;
std::uintptr_t g_game_engine_static = 0;
std::uintptr_t g_gui_manager_static = 0;
std::uintptr_t g_playall_engine_static = 0;
const bool* g_lock_culling_query = nullptr;

VrConfig g_cfg{};
std::wstring g_exe_dir;
OpenXrD3D11 g_xr;
VrInput g_input;
VrMenu g_menu;
ResolvedFeatures g_features{};
bool g_tip_active = false;
bool g_tip_auto_triggered = false;
ULONGLONG g_tip_start_tick = 0;
VrHapticsSynth g_haptics;
// AutoQuality only adjusts RenderScale (floor 0.85, ceiling 1.00) at safe reset points; never VRS.
ULONGLONG g_auto_quality_last_step = 0;
ULONGLONG g_auto_scale_last_step = 0;
int g_auto_over_budget_ticks = 0;
int g_auto_under_budget_ticks = 0;
float g_bike_speed_mps = 0.0f;
float g_prev_bike_pos[3] = {0.0f, 0.0f, 0.0f};
ULONGLONG g_prev_bike_pos_tick = 0;
bool g_has_prev_bike_pos = false;

thread_local bool t_in_drl_pass = false;
thread_local int t_current_eye = 0;
thread_local bool t_in_our_set_vp = false;

// Feature 4 (Comfort: CameraShakeScale) & Feature 5 (Telemetry)
bool g_has_smooth_cam = false;
float g_smooth_cam[12]{};
float g_last_bike_world[12]{};
bool g_has_bike_world = false;
LARGE_INTEGER g_qpf{};
LARGE_INTEGER g_last_present_qpc{};
std::mutex g_pose_mutex;

std::atomic<bool> g_vr_camera_enabled{false};
std::atomic<bool> g_manual_override_active{false};
std::atomic<bool> g_override_proj{true};
std::atomic<bool> g_recenter_requested{true};
std::atomic<bool> g_focus_requested{false};
std::atomic<bool> g_main_view_rendered_this_frame{false};
std::atomic<bool> g_vr_resize_triggered{false};
HWND g_game_hwnd = nullptr;

Quat g_ref_inv_yaw{0.0f, 0.0f, 0.0f, 1.0f};
Vec3 g_ref_pos{0.0f, 0.0f, 0.0f};
bool g_has_reference = false;
bool g_recentered_in_gameplay = false;

std::uint64_t g_frame_counter = 0;
std::uint64_t g_last_log_frame = 0;
int g_rendered_eye = 0;
EyePoseState g_rendered_pose{};
EyePoseState g_rendered_poses[2]{};

// Dual-eye same-frame stereo state (main/render thread)
std::uintptr_t g_dual_view_ptr = 0;
std::uintptr_t g_dual_cam_addr = 0;
float g_dual_clean_cam[12]{};
float g_dual_orig_proj[16]{};
float g_dual_eye0_proj_check[4]{};  // P[0], P[2], P[5], P[6] written for Eye 0
float g_dual_eye0_pos_check[3]{};
EyePoseState g_dual_views[2]{};
bool g_dual_ready = false;
bool g_dual_left_captured = false;
bool g_logged_dual_active = false;
bool g_logged_proj_once = false;
bool g_logged_applied_proj_once = false;
bool g_was_cinema_mode = true;
bool g_last_auto_gameplay = false;
const char* g_last_state_reason = "boot";
ULONGLONG g_last_log_tick = 0;

bool g_prev_recenter = false;
bool g_prev_tracking_toggle = false;
bool g_prev_projection_toggle = false;
bool g_prev_menu_toggle = false;
bool g_prev_stick_combo = false;

thread_local std::uintptr_t t_renderer = 0;
thread_local std::uintptr_t t_placing_helmet = 0;
thread_local bool t_in_present = false;
thread_local bool t_in_device_reset = false;

// Device-reset tracking. A runtime PlayAll DeviceReset while a level is rendering crashed the
// game (23 Dec, TT3.exe+0xC24C0B null read inside DeferredRenderLoop::Render), so the default
// keeps the VR render size from startup and never asks for a reset mid-game. While a reset is
// pending or running, and for a few frames after it, our render detours pass straight through.
std::atomic<bool> g_reset_pending{false};
std::atomic<ULONGLONG> g_reset_pending_tick{0};
std::atomic<std::uint64_t> g_last_reset_end_frame{0};
std::atomic<bool> g_reset_ever_completed{false};
std::atomic<int> g_detect_loading_active{-1};
std::atomic<bool> g_detect_in_race_level{false};
std::atomic<bool> g_post_switch_reinit_done{false};
std::atomic<bool> g_pending_render_scale_change{false};
ULONGLONG g_arm_calib_pulse_until = 0;
std::atomic<std::uint64_t> g_vr_enable_frame{0};
constexpr std::uint64_t kPostResetSettleFrames = 8;
constexpr std::uint64_t kPostVrEnableDualSettleFrames = 3;

bool ResetBusy() {
    if (t_in_device_reset) return true;
    if (g_reset_pending.load()) {
        // Don't stay "pending" forever if the engine never performed the reset.
        if (GetTickCount64() - g_reset_pending_tick.load() < 3000) return true;
        g_reset_pending.store(false);
    }
    return false;
}

bool DualStereoSettled() {
    if (ResetBusy()) return false;
    if (g_frame_counter < g_vr_enable_frame.load() + kPostVrEnableDualSettleFrames) return false;
    if (!g_reset_ever_completed.load()) return true;
    return g_frame_counter >= g_last_reset_end_frame.load() + kPostResetSettleFrames;
}

float g_auto_render_scale_override = 0.0f;  // Runtime-only AutoQuality scale; never saved to TT3VR.ini
std::atomic<int> g_desired_game_aa{1};      // 0=Off, 1=FXAA, 2=TAA, 3=FXAA_TAA
std::atomic<int> g_last_seen_game_aa{-1};
std::atomic<bool> g_detect_ux_menu_open{false};
ULONGLONG g_last_game_aa_check_tick = 0;

// One-shot per level load and post-reset AA transition through PlayAll's CVar::UpdateValue.
// A raw write to view 0 (+0x88) leaves view 1 (+0x98) stale and skips the CVar change listeners,
// so the startup FXAA_TAA pipeline never rebuilds until the user toggles AA in the game menu.
std::atomic<bool> g_aa_level_applied{false};
std::atomic<bool> g_aa_need_post_reset_reapply{false};
std::atomic<int> g_aa_transition_step{0};   // 0=idle, 1=bounced, waiting to apply desired
std::uint64_t g_aa_transition_step2_frame = 0;
constexpr std::uint64_t kAaTransitionDelayFrames = 4;

const char* GameAaName(int mode) {
    static const char* kNames[4] = {"Off", "FXAA", "TAA", "FXAA_TAA"};
    return kNames[std::clamp(mode, 0, 3)];
}

bool ApplyGameAntiAliasingValue(int target) {
    if (!g_game_base || !g_offsets.aa_cvar_value_rva || g_offsets.aa_cvar_value_rva < 0x88u) return false;
    target = std::clamp(target, 0, 3);

    const std::uintptr_t cvar_addr = g_game_base + g_offsets.aa_cvar_value_rva - 0x88u;
    const std::uintptr_t v0_addr   = cvar_addr + 0x88u;
    const std::uintptr_t v1_addr   = cvar_addr + 0x98u;
    const std::uintptr_t clamp_addr = cvar_addr + 0xA8u;
    const std::uintptr_t user_addr  = cvar_addr + 0xB8u;
    const std::uintptr_t cap0_addr  = cvar_addr + 0xC8u;
    const std::uintptr_t cap1_addr  = cvar_addr + 0xD8u;
    const std::uintptr_t ovr0_addr  = cvar_addr + 0x120u;
    const std::uintptr_t ovr1_addr  = cvar_addr + 0x121u;
    const std::uintptr_t ovrg_addr  = cvar_addr + 0x122u;

    std::int32_t from_v0 = -1;
    if (!SafeRead(v0_addr, from_v0)) return false;

    // Validate the CVar object vtable before invoking the game's UpdateValue setter.
    bool setter_valid = false;
    if (g_aa_cvar_update_value) {
        std::uintptr_t vtable = 0;
        std::uintptr_t v60 = 0;
        if (SafeRead(cvar_addr, vtable) && vtable > 0x10000u && SafeRead(vtable + 0x60u, v60)
            && v60 == reinterpret_cast<std::uintptr_t>(g_aa_cvar_update_value)) {
            setter_valid = true;
        }
    }

    if (setter_valid) {
        SafeWrite(user_addr, static_cast<std::int32_t>(target));
        std::int32_t clamp_cap = 0;
        if (SafeRead(clamp_addr, clamp_cap) && clamp_cap < target) {
            SafeWrite(clamp_addr, static_cast<std::int32_t>(target));
        }
        std::uint8_t flag = 0;
        if (SafeRead(ovrg_addr, flag) && flag != 0) SafeWrite(ovrg_addr, static_cast<std::uint8_t>(0));
        if (SafeRead(ovr0_addr, flag) && flag != 0) SafeWrite(ovr0_addr, static_cast<std::uint8_t>(0));
        if (SafeRead(ovr1_addr, flag) && flag != 0) SafeWrite(ovr1_addr, static_cast<std::uint8_t>(0));

        auto* cvar_ptr = reinterpret_cast<void*>(cvar_addr);
        g_aa_cvar_update_value(cvar_ptr, 0, 1);
        g_aa_cvar_update_value(cvar_ptr, 1, 1);

        std::int32_t after_v0 = -1, after_v1 = -1;
        SafeRead(v0_addr, after_v0);
        SafeRead(v1_addr, after_v1);
        if (after_v0 != target || after_v1 != target) {
            std::int32_t cap0 = 0, cap1 = 0;
            if (SafeRead(cap0_addr, cap0) && cap0 < target) SafeWrite(cap0_addr, static_cast<std::int32_t>(target));
            if (SafeRead(cap1_addr, cap1) && cap1 < target) SafeWrite(cap1_addr, static_cast<std::int32_t>(target));
            g_aa_cvar_update_value(cvar_ptr, 0, 1);
            g_aa_cvar_update_value(cvar_ptr, 1, 1);
        }
        Log::Line("[aa] applied via game setter (views=2, from=%d to=%d)", from_v0, target);
        return true;
    }

    const bool w0 = SafeWrite(v0_addr, static_cast<std::int32_t>(target));
    const bool w1 = SafeWrite(v1_addr, static_cast<std::int32_t>(target));
    SafeWrite(user_addr, static_cast<std::int32_t>(target));
    if (w0 || w1) {
        Log::Line("[aa] applied via raw write (views=2, from=%d to=%d)", from_v0, target);
        return true;
    }
    return false;
}

bool ApplyGameGraphicOptions() {
    if (!g_game_base || !g_offsets.profile_engine_ptr_rva || !g_graphic_options_apply) return false;
    if (g_game_engine_static) {
        std::uintptr_t engine = 0;
        std::uintptr_t renderer = 0;
        if (!SafeRead(g_game_engine_static, engine) || engine <= 0x10000u ||
            !SafeRead(engine + 0xB8u, renderer) || renderer <= 0x10000u) {
            return false;
        }
    }
    std::uintptr_t profile_holder = 0;
    std::uintptr_t profile_base = 0;
    std::uintptr_t options_ptr = 0;
    if (!SafeRead(g_game_base + g_offsets.profile_engine_ptr_rva, profile_holder) || profile_holder <= 0x10000u) return false;
    if (!SafeRead(profile_holder + 0x78u, profile_base) || profile_base <= 0x10000u) return false;
    if (!SafeRead(profile_base + 0x800u, options_ptr) || options_ptr <= 0x10000u) return false;

    const std::uintptr_t graphic_options_addr = options_ptr + 0xE8u;
    std::int32_t profile_aa = -1;
    if (!SafeRead(graphic_options_addr + 0x18u, profile_aa) || profile_aa < 0 || profile_aa > 3) return false;

    g_graphic_options_apply(reinterpret_cast<void*>(graphic_options_addr));
    Log::Line("[aa] re-applied game GraphicOptions (profile_aa=%d)", profile_aa);
    return true;
}

void TickGameAntiAliasingTransition(bool rendered_3d) {
    if (!g_features.aa_cvar_ok) return;
    if (g_aa_transition_step.load() == 1) {
        if (g_frame_counter >= g_aa_transition_step2_frame) {
            const int desired = std::clamp(g_desired_game_aa.load(), 0, 3);
            if (ApplyGameAntiAliasingValue(desired)) g_last_seen_game_aa.store(desired);
            g_aa_transition_step.store(0);
            g_aa_level_applied.store(true);
            g_aa_need_post_reset_reapply.store(false);
        }
        return;
    }
    if (ResetBusy() || g_detect_loading_active.load() != 0 || g_detect_ux_menu_open.load() || !DualStereoSettled()) {
        return;
    }


    if (!g_vr_camera_enabled.load() || !rendered_3d) return;

    const bool reinit_ready = (!g_cfg.force_vr_resolution || g_cfg.cinema_resolution != 0 || g_post_switch_reinit_done.load());
    const bool want_level_oneshot = g_detect_in_race_level.load() && reinit_ready && !g_aa_level_applied.load();
    const bool want_post_reset = g_aa_need_post_reset_reapply.load() && (!g_detect_in_race_level.load() || reinit_ready);
    if (!want_level_oneshot && !want_post_reset) return;

    ApplyGameGraphicOptions();
    const int desired = std::clamp(g_desired_game_aa.load(), 0, 3);
    if (g_cfg.game_aa_bounce) {
        // Legacy path (GameAaBounce=1): switch AA to the opposite value, then back a few frames later.
        const int bounce = (desired == 0) ? 1 : 0;
        if (ApplyGameAntiAliasingValue(bounce)) {
            g_last_seen_game_aa.store(bounce);
            g_aa_transition_step.store(1);
            g_aa_transition_step2_frame = g_frame_counter + kAaTransitionDelayFrames;
            Log::Line("[aa] GameAaBounce=1: switched %d -> %d, restoring %s in %llu frames", desired, bounce, GameAaName(desired),
                      static_cast<unsigned long long>(kAaTransitionDelayFrames));
        }
        return;
    }
    // Apply the wanted AA directly. The old path first switched AA to the opposite value and
    // back a few frames later, which briefly turned AA off. GraphicOptions::Apply above rebuilds
    // the post-process chain, so the direct apply is enough.
    if (ApplyGameAntiAliasingValue(desired)) {
        g_last_seen_game_aa.store(desired);
        g_aa_level_applied.store(true);
        g_aa_need_post_reset_reapply.store(false);
        Log::Line("[aa] re-applied %s directly (no off/on switch)", GameAaName(desired));
    }
}

void EnsureGameAntiAliasing(const char* reason, bool allow_user_change) {
    if (!g_game_base || !g_offsets.aa_cvar_value_rva) return;
    if (g_aa_transition_step.load() != 0) return;

    const std::uintptr_t addr = g_game_base + g_offsets.aa_cvar_value_rva;
    const std::uintptr_t addr_v1 = addr + 0x10u;
    std::int32_t cur = -1;
    if (!SafeRead(addr, cur) || cur < 0 || cur > 3) return;
    std::int32_t cur_v1 = cur;
    SafeRead(addr_v1, cur_v1);

    const int prev_seen = g_last_seen_game_aa.exchange(cur);
    int desired = std::clamp(g_desired_game_aa.load(), 0, 3);

    if (allow_user_change && prev_seen >= 0 && cur != prev_seen) {
        // User changed AA inside the game's own options menu; respect their choice.
        g_desired_game_aa.store(cur);
        g_cfg.game_anti_aliasing = cur;
        g_aa_level_applied.store(true);
        g_aa_need_post_reset_reapply.store(false);
        Log::Line("[render] game AA changed in game menu: %d -> %d (%s)", prev_seen, cur, GameAaName(cur));
        return;
    }

    if (std::strcmp(reason, "post-reset") == 0) {
        Log::Line("[render] game AA = %d (v1=%d, %s); scheduled post-reset reapply", cur, cur_v1, GameAaName(cur));
        return;
    }

    if (cur != desired || (!allow_user_change && cur_v1 != desired)) {
        if (!ResetBusy() && g_detect_loading_active.load() == 0) {
            if (ApplyGameAntiAliasingValue(desired)) {
                g_last_seen_game_aa.store(desired);
                Log::Line("[render] game AA re-asserted %d -> %d (%s, %s)", cur, desired, GameAaName(desired), reason);
            }
        }
    }
}

float EffectiveRenderScale() {
    if (g_cfg.auto_quality && g_auto_render_scale_override > 0.1f) {
        return std::clamp(g_auto_render_scale_override, 0.50f, 1.50f);
    }
    return g_cfg.render_scale;
}

bool ComputeTargetVrRenderSize(int& out_w, int& out_h) {
    if (!g_cfg.force_vr_resolution) return false;
    int w = 0;
    int h = 0;
    if (g_cfg.render_width > 0 && g_cfg.render_height > 0) {
        w = g_cfg.render_width;
        h = g_cfg.render_height;
    } else if (g_xr.IsInitialized() && g_xr.RecommendedWidth() > 0 && g_xr.RecommendedHeight() > 0) {
        const float eff_scale = EffectiveRenderScale();
        w = static_cast<int>(std::lround(static_cast<double>(g_xr.RecommendedWidth()) * eff_scale));
        h = static_cast<int>(std::lround(static_cast<double>(g_xr.RecommendedHeight()) * eff_scale));
    } else {
        return false;
    }
    w = std::clamp(w, 640, 4096) & ~1;
    h = std::clamp(h, 480, 4096) & ~1;
    out_w = w;
    out_h = h;
    return true;
}

int __fastcall Dx11DeviceResetWindowDetour(void* video_device, void* win32_window) {
    t_in_device_reset = true;
    const int res = g_orig_dx11_device_reset_window(video_device, win32_window);
    t_in_device_reset = false;
    g_last_reset_end_frame.store(g_frame_counter);
    g_reset_ever_completed.store(true);
    g_reset_pending.store(false);
    g_dual_ready = false;
    g_dual_left_captured = false;
    Log::Line("[vr] PlayAll DeviceReset finished (frame=%llu); mod render passes held back for %llu frames",
              static_cast<unsigned long long>(g_frame_counter),
              static_cast<unsigned long long>(kPostResetSettleFrames));
    g_aa_transition_step.store(0);
    g_aa_need_post_reset_reapply.store(true);
    EnsureGameAntiAliasing("post-reset", false);
    return res;
}

void __fastcall GetWindowClientSizeDetour(HWND hwnd, int* out_w, int* out_h) {
    g_orig_get_window_client_size(hwnd, out_w, out_h);
    if (!t_in_device_reset || !g_cfg.force_vr_resolution || !out_w || !out_h) return;
    // CinemaResolution=desktop (legacy): keep the game's desktop resolution while in cinema.
    // Default CinemaResolution=vr: force the VR render size on every reset from startup, so the
    // resolution never changes mid-game.
    if (g_cfg.cinema_resolution == 1 && !g_vr_camera_enabled.load()) return;
    if (*out_w < 640 || *out_h < 480) return;
    int target_w = 0, target_h = 0;
    if (!ComputeTargetVrRenderSize(target_w, target_h)) return;
    if (*out_w != target_w || *out_h != target_h) {
        Log::Line("[vr] Engine render resolution override: %dx%d -> %dx%d (scale=%.2f)",
                  *out_w, *out_h, target_w, target_h, g_cfg.render_scale);
        *out_w = target_w;
        *out_h = target_h;
    }
}

std::wstring GetExePath() {
    wchar_t buf[MAX_PATH * 4]{};
    DWORD len = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(sizeof(buf) / sizeof(buf[0])));
    return std::wstring(buf, len);
}

std::wstring GetExeDir() {
    const std::wstring path = GetExePath();
    const std::size_t slash = path.find_last_of(L"\\/");
    return (slash == std::wstring::npos) ? L"." : path.substr(0, slash);
}

bool IsTargetGameProcess() {
    const std::wstring path = GetExePath();
    const std::size_t slash = path.find_last_of(L"\\/");
    const std::wstring name = (slash == std::wstring::npos) ? path : path.substr(slash + 1);
    return _wcsicmp(name.c_str(), L"TT3.exe") == 0;
}

void SetVrCameraEnabled(bool on, const char* why);

void PollHotkeys() {
    const bool rec = (GetAsyncKeyState(g_cfg.recenter_key_vk) & 0x8000) != 0;
    const int trk_vk = g_cfg.tracking_toggle_key_vk;
    const int prj_vk = g_cfg.projection_toggle_key_vk;
    const int menu_vk = g_cfg.menu_toggle_key_vk;
    const bool trk = trk_vk > 0 && (GetAsyncKeyState(trk_vk) & 0x8000) != 0;
    const bool prj = prj_vk > 0 && (GetAsyncKeyState(prj_vk) & 0x8000) != 0;
    const bool mnu = menu_vk > 0 && (GetAsyncKeyState(menu_vk) & 0x8000) != 0;

    if (rec && !g_prev_recenter) {
        g_recenter_requested.store(true);
        g_focus_requested.store(true);
        Log::Line("[hotkey] Recenter & steering calibration requested");
    }
    if (trk && !g_prev_tracking_toggle) {
        if (g_cfg.auto_switch_vr && g_manual_override_active.load()) {
            // Second press: hand control back to auto switching.
            g_manual_override_active.store(false);
            SetVrCameraEnabled(g_last_auto_gameplay, "f11_resume_auto");
            if (!g_last_auto_gameplay) g_vr_camera_enabled.store(false);
            Log::Line("[hotkey] F11 (VK 0x%X) -> manual override released, AUTO switching resumed (state=%s)",
                      trk_vk, g_last_auto_gameplay ? "STEREO 3D VR" : "CINEMA QUAD 2D");
        } else {
            const bool next = !g_vr_camera_enabled.load();
            if (g_cfg.auto_switch_vr) g_manual_override_active.store(true);
            SetVrCameraEnabled(next, "f11");
            if (!next) g_vr_camera_enabled.store(false);
            Log::Line("[hotkey] F11 (VK 0x%X) -> VR camera tracking: %s (%s)",
                      trk_vk, next ? "ON" : "OFF",
                      g_cfg.auto_switch_vr ? "temporary override until the next menu/riding change or another F11 press"
                                           : "manual");
        }
    }
    if (prj && !g_prev_projection_toggle && !g_cfg.allow_projection_toggle) {
        g_override_proj.store(true);
        Log::Line("[hotkey] F9 ignored: projection override stays ON (set AllowProjectionToggle=1 for debug toggling)");
    } else if (prj && !g_prev_projection_toggle) {
        const bool next = !g_override_proj.load();
        g_override_proj.store(next);
        Log::Line("[hotkey] Projection toggle (VK 0x%X) -> OpenXR projection override: %s",
                  prj_vk, next ? "ON" : "OFF");
    }
    if (mnu && !g_prev_menu_toggle) {
        EyePoseState views[2]{};
        {
            std::lock_guard<std::mutex> lk(g_pose_mutex);
            g_xr.GetLatestViews(views);
        }
        g_menu.Toggle(views);
        g_input.NotifyMenuToggled();
        Log::Line("[menu] VR Settings Menu -> %s (hotkey F8)", g_menu.IsOpen() ? "OPEN" : "CLOSED");
    }
    g_prev_recenter = rec;
    g_prev_tracking_toggle = trk;
    g_prev_projection_toggle = prj;
    g_prev_menu_toggle = mnu;
}

bool IsMainView(std::uintptr_t view, std::uintptr_t camera) {
    if (t_renderer == 0) return false;
    if (view != t_renderer + g_offsets.renderer_main_view) return false;
    std::int32_t split_mode = -1;
    std::uintptr_t main_camera = 0;
    return SafeRead(t_renderer + g_offsets.renderer_split_mode, split_mode)
        && split_mode == 0
        && SafeRead(t_renderer + g_offsets.renderer_main_camera, main_camera)
        && main_camera == camera;
}

struct Matrix34Raw { float m[12]; };

bool ReadCameraWorldTransform(std::uintptr_t camera_addr, float out[12]) {
    std::int32_t node = -1;
    std::uintptr_t transforms = 0;
    if (!SafeRead(camera_addr + g_offsets.camera_node_index, node) || node < 0) return false;
    if (!SafeRead(g_node_transforms_static, transforms) || transforms == 0) return false;
    Matrix34Raw mat{};
    if (!SafeRead(transforms + static_cast<std::uintptr_t>(node) * g_offsets.node_transform_stride, mat)) {
        return false;
    }
    std::memcpy(out, mat.m, sizeof(mat.m));
    return true;
}

bool WriteCameraWorldTransform(std::uintptr_t camera_addr, const float in[12]) {
    if (!camera_addr) return false;
    std::int32_t node = -1;
    std::uintptr_t transforms = 0;
    if (!SafeRead(camera_addr + g_offsets.camera_node_index, node) || node < 0) return false;
    if (!SafeRead(g_node_transforms_static, transforms) || transforms == 0) return false;
    Matrix34Raw mat{};
    std::memcpy(mat.m, in, sizeof(mat.m));
    return SafeWrite(transforms + static_cast<std::uintptr_t>(node) * g_offsets.node_transform_stride, mat);
}

std::uintptr_t PlayerGraphicsCamera() {
    std::uintptr_t engine = 0;
    if (!SafeRead(g_game_engine_static, engine) || engine == 0) return 0;
    std::int32_t count = 0;
    std::uintptr_t players = 0;
    if (!SafeRead(engine + g_offsets.engine_player_count, count) || count <= 0) return 0;
    if (!SafeRead(engine + g_offsets.engine_players, players) || players == 0) return 0;
    // engine+0x3F0 points to an INLINE array of Player structs (stride 0x280, see
    // KTUGameEngine::GetPlayerStruct), so player 0 IS `players`. The previous code
    // dereferenced it once more, reading the struct's first qword (a flag byte) as a
    // pointer, so the player camera was never found and auto-VR never saw "riding".
    const std::uintptr_t player0 = players;
    std::uintptr_t ktu_cam = 0;
    if (!SafeRead(player0 + g_offsets.player_camera, ktu_cam) || ktu_cam == 0) return 0;
    std::uintptr_t gfx_cam = 0;
    if (!SafeRead(ktu_cam + g_offsets.ktu_camera_graphics_camera, gfx_cam)) return 0;
    return gfx_cam;
}

struct DetectInputs {
    std::uintptr_t gui_mgr = 0;
    std::uintptr_t cur_menu = 0;
    int gui_paused = -1;
    std::uintptr_t pa_engine = 0;
    int app_paused = -1;
    std::uintptr_t loading = 0;
    int loading_active = -1;
    std::int32_t player_count = -1;
    std::uintptr_t ktu_cam = 0;
    std::uintptr_t player_cam = 0;
    std::uintptr_t main_cam = 0;      // last main-view camera passed to InitFromCamera
    int main_view_seen = 0;
    ULONGLONG last_main_view_tick = 0;
    char level_name[256] = {};
    int is_main_menu = -1;
    char hfsm_state[128] = {};
    int hfsm_ok = 0;
    int cinema_level = 0;       // ENTRY / INTROMOVIE / MAIN / empty level name
    int helmet_recent = 0;      // HelmetPlacement ran within the last 0.5 s
    int helmet_required = 0;    // helmet signal confirmed to fire while riding (fallback-safe)
    int gbuf_recent = 0;        // RenderGBuffer ran within the last 0.25 s
    int drl_passes = 0;         // RenderPass pool count after DeferredRenderLoop::Render
    int scene_frames = 0;       // consecutive frames with RenderGBuffer + >= 30 passes
    std::uintptr_t ux_screen = 0;
    std::uintptr_t ux_selection = 0;
    float time_factor = -1.0f;
};
std::atomic<ULONGLONG> g_last_helmet_tick{0};
std::atomic<ULONGLONG> g_last_gbuffer_tick{0};
std::atomic<bool> g_gbuffer_seen_this_frame{false};
std::atomic<std::uint16_t> g_last_drl_pass_count{0};
std::atomic<int> g_consecutive_scene_frames{0};
bool g_dual_ever_active = false;  // after dual stereo has run once, re-entry from cinema needs only a few scene frames
// Same-frame dual-eye stereo runs ONLY at the clean boundary after Pass 0's
// DeferredRenderLoop::Render returns: single RenderLayerDX11::Flush(false) to join worker
// threads and reset the 512-slot pool to 0, then VideoDeviceDX11::LockContext() around
// CaptureLeftEye(bb), with automatic per-frame and session-wide AFR fallback.
// Mid-graph VRS/HUD hooks remain disabled so nothing ever flushes or mutates D3D11 inside
// RenderGBuffer, ToneMapper, or HudRenderer.
constexpr bool kAllowUnsafeMidFrameDual = true;
constexpr bool kAllowUnsafeMidFrameD3D = false;
std::atomic<bool> g_dual_session_disabled{false};
int g_dual_consecutive_failures = 0;
constexpr int kDualMaxConsecutiveFailures = 5;
bool g_helmet_seen_while_riding = false;
DetectInputs g_det{};
std::uintptr_t g_last_main_view_cam = 0;
ULONGLONG g_last_main_view_tick = 0;

std::uintptr_t PlayerKtuCamera() {
    std::uintptr_t engine = 0;
    if (!SafeRead(g_game_engine_static, engine) || engine == 0) return 0;
    std::int32_t count = 0;
    std::uintptr_t players = 0;
    if (!SafeRead(engine + g_offsets.engine_player_count, count) || count <= 0) return 0;
    if (!SafeRead(engine + g_offsets.engine_players, players) || players == 0) return 0;
    std::uintptr_t ktu_cam = 0;
    SafeRead(players + g_offsets.player_camera, ktu_cam);
    return ktu_cam;
}


// ---- Menu detection via the loaded level (GameEngine::IsMainMenu) and the game-flow HFSM ----
// Verified in disassembly (steam-win64-20241212):
//   GameEngine::IsMainMenu (RVA 0x74ae80): lm=[this+0x50]; lvl=[lm+0x40]; name = lvl ? lvl+0x38 : "";
//                                          tail-calls LevelManager::IsMainLevel(lm, name)
//   LevelManager::IsMainLevel (RVA 0x7bf6c0): count=[this+0x24] (int), array=[this+0x28], stride 0x20;
//                                          true if any entry std::string contains the level name.
//   HFSM::GetCurrentState (RVA 0x3843b0): [this+0x78]; callers pass PlayAll GameEngine::s_pInstance,
//                                          so the PlayAll engine IS the game-flow HFSM.
//   State::GetName (RVA 0x426b40): returns this+0x40 (std::string).
bool ReadStdString(std::uintptr_t str, char* out, std::size_t cap) {
    out[0] = '\0';
    std::uint64_t size = 0, capacity = 0;
    if (!SafeRead(str + 0x10, size) || !SafeRead(str + 0x18, capacity)) return false;
    if (capacity < size || capacity > (1u << 20) || size > (1u << 16)) return false;
    std::uintptr_t data = str;
    if (capacity >= 16) {
        if (!SafeRead(str, data) || data < 0x10000) return false;
    }
    const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(size, cap - 1));
    if (n > 0) {
        SIZE_T got = 0;
        if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(data), out, n, &got) || got != n) {
            out[0] = '\0';
            return false;
        }
    }
    out[n] = '\0';
    return true;
}

// Returns 1 = main menu level, 0 = not, -1 = unknown (also unknown if the level is not loaded yet).
int QueryIsMainMenu(std::uintptr_t pa_engine, char* level_name, std::size_t cap) {
    level_name[0] = '\0';
    if (pa_engine == 0) return -1;
    std::uintptr_t lm = 0, lvl = 0;
    if (!SafeRead(pa_engine + 0x50, lm) || lm == 0) return -1;
    if (!SafeRead(lm + 0x40, lvl) || lvl == 0) return -1;
    if (!ReadStdString(lvl + 0x38, level_name, cap)) return -1;
    std::int32_t count = 0;
    std::uintptr_t arr = 0;
    if (!SafeRead(lm + 0x24, count) || count < 0 || count > 256) return -1;
    if (count == 0) return 0;
    if (!SafeRead(lm + 0x28, arr) || arr == 0) return -1;
    bool readable_any = false;
    for (std::int32_t i = 0; i < count; ++i) {
        char entry[512];
        if (!ReadStdString(arr + static_cast<std::uintptr_t>(i) * 0x20, entry, sizeof(entry))) continue;
        readable_any = true;
        if (std::strstr(entry, level_name) != nullptr) return 1;  // empty name is contained => menu
    }
    return readable_any ? 0 : -1;
}

bool ReadHfsmStateName(std::uintptr_t pa_engine, char* out, std::size_t cap) {
    out[0] = '\0';
    if (pa_engine == 0) return false;
    std::uintptr_t st = 0;
    if (!SafeRead(pa_engine + 0x78, st) || st == 0) return false;
    return ReadStdString(st + 0x40, out, cap);
}

// Boot level / attract ride (ENTRY), intro movies, main menu (MAIN) and "no level yet" are
// always shown on the cinema screen, never in stereo VR.
bool LevelIsCinemaOnly(const char* name) {
    if (!name || !name[0]) return true;
    char up[256];
    std::size_t i = 0;
    for (; name[i] && i < sizeof(up) - 1; ++i) up[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[i])));
    up[i] = '\0';
    // Normalise backslashes to slashes.
    for (std::size_t k = 0; k < i; ++k) if (up[k] == '\\') up[k] = '/';
    auto component_or_file = [&](const char* stem) {
        const std::string sl = std::string("/") + stem + "/";
        const std::string fl = std::string("/") + stem + ".PLM";
        const std::string bare = std::string(stem) + ".PLM";
        return std::strstr(up, sl.c_str()) != nullptr || std::strstr(up, fl.c_str()) != nullptr
            || std::strcmp(up, bare.c_str()) == 0;
    };
    if (std::strstr(up, "INTROMOVIE") != nullptr) return true;
    return component_or_file("ENTRY") || component_or_file("MAIN");
}

bool HfsmStateIsNonRiding(const char* name) {
    if (!name || !name[0]) return false;
    char lower[128];
    std::size_t i = 0;
    for (; name[i] && i < sizeof(lower) - 1; ++i) lower[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(name[i])));
    lower[i] = '\0';
    for (const char* k : {"menu", "mainmenu", "main_menu", "loading", "garage", "map", "pause", "replay", "photo", "paddock"}) {
        if (std::strstr(lower, k)) return true;
    }
    return false;
}

// Determines whether the player is actively riding in gameplay (vs main menu, pause menu, loading, replay).
// Riding = player graphics camera exists AND it was the camera used by the main view recently,
//          AND not paused (GUI pause or engine pause) AND loading screen not active.
// GetCurrentMenu is logged but only blocks VR if AutoSwitchMenuBlocksVr=1 (unverified whether it
// stays null during riding).
bool DetectGameplayState(const char*& out_reason) {
    DetectInputs d{};
    d.main_cam = g_last_main_view_cam;
    d.last_main_view_tick = g_last_main_view_tick;
    const ULONGLONG now = GetTickCount64();
    d.main_view_seen = (g_last_main_view_tick != 0 && now - g_last_main_view_tick < 500) ? 1 : 0;

    bool riding = true;
    const char* reason = "riding_gameplay";
    auto fail = [&](const char* r) { if (riding) { riding = false; reason = r; } };

    if (SafeRead(g_gui_manager_static, d.gui_mgr) && d.gui_mgr != 0) {
        SafeRead(d.gui_mgr + g_offsets.gui_current_menu, d.cur_menu);
        std::uint8_t v = 0;
        if (SafeRead(d.gui_mgr + g_offsets.gui_is_paused, v)) d.gui_paused = v;
    }
    if (SafeRead(g_playall_engine_static, d.pa_engine) && d.pa_engine != 0) {
        std::uint8_t v = 0;
        if (SafeRead(d.pa_engine + g_offsets.engine_app_paused, v)) d.app_paused = v;
        if (SafeRead(d.pa_engine + g_offsets.engine_loading_screen, d.loading) && d.loading != 0) {
            std::uint8_t la = 0;
            if (SafeRead(d.loading + g_offsets.loading_screen_active, la)) d.loading_active = la;
            g_detect_loading_active.store(d.loading_active);
        }
    }
    {
        std::uintptr_t engine = 0;
        if (SafeRead(g_game_engine_static, engine) && engine != 0) {
            SafeRead(engine + g_offsets.engine_player_count, d.player_count);
        }
    }
    d.ktu_cam = PlayerKtuCamera();
    d.player_cam = PlayerGraphicsCamera();

    d.is_main_menu = QueryIsMainMenu(d.pa_engine, d.level_name, sizeof(d.level_name));
    d.hfsm_ok = ReadHfsmStateName(d.pa_engine, d.hfsm_state, sizeof(d.hfsm_state)) ? 1 : 0;

    if (g_game_context_static) {
        std::uintptr_t gc = 0;
        if (SafeRead(g_game_context_static, gc) && gc != 0) {
            float tf = -1.0f;
            if (SafeRead(gc + g_offsets.game_context_time_factor, tf)) d.time_factor = tf;
        }
    }
    if (g_ux_manager_static) {
        std::uintptr_t ux = 0;
        if (SafeRead(g_ux_manager_static, ux) && ux != 0) {
            SafeRead(ux + g_offsets.ux_current_selection, d.ux_selection);
            SafeRead(ux + g_offsets.ux_current_screen, d.ux_screen);
        }
    }
    g_detect_ux_menu_open.store(d.ux_screen != 0 || d.cur_menu != 0);

    if (d.gui_mgr == 0) fail("no_gui_mgr");
    if (d.gui_paused > 0) fail("game_paused");
    if (d.time_factor >= 0.0f && d.time_factor <= 0.001f) fail("time_paused");
    if (d.ux_selection != 0) fail("ux_menu_open");
    if (d.ux_screen != 0) fail("ux_screen_open");
    if (d.app_paused > 0) fail("app_paused");
    if (d.loading_active > 0) fail("loading_screen");
    if (g_cfg.auto_switch_menu_blocks_vr && d.cur_menu != 0) fail("menu_open");
    if (d.player_cam == 0) fail("no_player_cam");
    if (!d.main_view_seen) fail("no_recent_main_view");
    else if (d.player_cam != 0 && d.main_cam != d.player_cam) fail("non_player_cam");

    // The main menu's 3D background renders through player 0's camera, so also require that the
    // loaded level is not a menu level (GameEngine::IsMainMenu) and/or the game-flow state is not a menu.
    const int sig = g_cfg.auto_switch_signal;  // 0=level, 1=hfsm, 2=both
    if (sig != 1 && d.is_main_menu != 0) fail(d.is_main_menu > 0 ? "main_menu_level" : "level_unknown");
    if (sig != 0 && d.hfsm_ok && HfsmStateIsNonRiding(d.hfsm_state)) fail("hfsm_menu_state");

    // Boot/attract (ENTRY), intro movies, main menu and no level: always cinema.
    d.cinema_level = LevelIsCinemaOnly(d.level_name) ? 1 : 0;
    if (d.cinema_level) fail(d.level_name[0] ? "cinema_level" : "no_level");

    // Require real 3D scene rendering (RenderGBuffer active + >= 30 render passes for 60
    // consecutive frames) so pre-race videos and black loading transitions never trigger VR.
    {
        const ULONGLONG gbt = g_last_gbuffer_tick.load();
        d.gbuf_recent = (gbt != 0 && now - gbt < 250) ? 1 : 0;
        d.drl_passes = static_cast<int>(g_last_drl_pass_count.load());
        d.scene_frames = g_consecutive_scene_frames.load();
        if (!d.gbuf_recent || d.drl_passes < 30 || d.scene_frames < 60) {
            fail("non_scene_or_video");
        }
    }

    // HelmetPlacement recency: only enforced once the hook has been seen firing while all the
    // other riding signals were true, so if it never fires while riding it can never block VR.
    {
        const ULONGLONG ht = g_last_helmet_tick.load();
        d.helmet_recent = (ht != 0 && now - ht < 500) ? 1 : 0;
        if (riding && d.helmet_recent && !d.cinema_level) g_helmet_seen_while_riding = true;
        d.helmet_required = g_helmet_seen_while_riding ? 1 : 0;
        // Allow cycling to no-helmet/handlebar/chase cameras without dropping out of VR
    }

    if (d.cinema_level != 0 || d.loading_active > 0) {
        g_detect_in_race_level.store(false);
        g_post_switch_reinit_done.store(false);
        g_aa_level_applied.store(false);
        g_aa_transition_step.store(0);
    } else if (d.loading_active == 0 && d.gbuf_recent && d.drl_passes >= 30 && d.level_name[0] != '\0') {
        g_detect_in_race_level.store(true);
    }

    g_det = d;
    out_reason = reason;
    return riding;
}

void LogDetectDiagnostics(bool gameplay, const char* reason, bool changed) {
    static ULONGLONG last_tick = 0;
    static std::uintptr_t prev_cur_menu = 0;
    static int prev_gui_paused = -1;
    static char prev_hfsm[64] = "";
    const DetectInputs& d = g_det;
    const bool signal_edge = (d.cur_menu != prev_cur_menu)
                          || (d.gui_paused != prev_gui_paused)
                          || (std::strcmp(d.hfsm_state, prev_hfsm) != 0);
    prev_cur_menu = d.cur_menu;
    prev_gui_paused = d.gui_paused;
    std::strncpy(prev_hfsm, d.hfsm_state, sizeof(prev_hfsm) - 1);
    prev_hfsm[sizeof(prev_hfsm) - 1] = '\0';

    const ULONGLONG now = GetTickCount64();
    if (!changed && !signal_edge && (!g_cfg.verbose_log || now - last_tick < 2000)) return;
    last_tick = now;
    Log::Line("[detect] %s riding=%d reason=%s | gui=%p curMenu=%p guiPaused=%d | paEng=%p appPaused=%d loading=%p loadingActive=%d"
              " | players=%d ktuCam=%p playerGfxCam=%p mainViewCam=%p mainViewRecent=%d | auto=%d override=%d vrCam=%d"
              " | levelName=%s isMainMenu=%d hfsmState=%s signal=%s | cinemaLevel=%d helmetRecent=%d helmetRequired=%d gbufRecent=%d drlPasses=%d sceneFrames=%d uxScreen=%p uxSel=%p timeScale=%.2f",
              changed ? "CHANGE" : "tick",
              gameplay ? 1 : 0, reason,
              reinterpret_cast<void*>(d.gui_mgr), reinterpret_cast<void*>(d.cur_menu), d.gui_paused,
              reinterpret_cast<void*>(d.pa_engine), d.app_paused,
              reinterpret_cast<void*>(d.loading), d.loading_active,
              d.player_count, reinterpret_cast<void*>(d.ktu_cam), reinterpret_cast<void*>(d.player_cam),
              reinterpret_cast<void*>(d.main_cam), d.main_view_seen,
              g_cfg.auto_switch_vr ? 1 : 0, g_manual_override_active.load() ? 1 : 0,
              g_vr_camera_enabled.load() ? 1 : 0,
              d.level_name[0] ? d.level_name : "-", d.is_main_menu,
              d.hfsm_ok ? d.hfsm_state : "-",
              g_cfg.auto_switch_signal == 1 ? "hfsm" : (g_cfg.auto_switch_signal == 2 ? "both" : "level"),
              d.cinema_level, d.helmet_recent, d.helmet_required, d.gbuf_recent, d.drl_passes, d.scene_frames,
              reinterpret_cast<void*>(d.ux_screen), reinterpret_cast<void*>(d.ux_selection), d.time_factor);
}

void SetVrCameraEnabled(bool on, const char* why) {
    const bool prev = g_vr_camera_enabled.exchange(on);
    if (on) {
        // Entering stereo always uses the OpenXR per-eye projection (otherwise: double image).
        if (!g_override_proj.exchange(true)) {
            Log::Line("[vr] Projection override forced ON for stereo (%s)", why);
        }
        if (!prev) {
            g_vr_enable_frame.store(g_frame_counter);
            if (!g_recentered_in_gameplay) {
                g_recenter_requested.store(true);
                g_recentered_in_gameplay = true;
            }
            g_focus_requested.store(true);
        }
    }
}

// Runs once per Present while the VR session runs.
void UpdateAutoSwitch() {
    const char* reason = "?";
    const bool raw = DetectGameplayState(reason);

    // Debounce: a new state must be stable for a short time before it is applied.
    static bool stable = false;
    static bool candidate = false;
    static ULONGLONG candidate_since = 0;
    const ULONGLONG now = GetTickCount64();
    bool changed = false;
    if (raw != candidate) {
        candidate = raw;
        candidate_since = now;
    }
    if (candidate != stable) {
        const ULONGLONG need = candidate ? 3000 : 150;  // enter VR after 3.0 s stable 3D riding, leave after 150 ms
        if (now - candidate_since >= need) {
            stable = candidate;
            changed = true;
        }
    }
    g_last_state_reason = reason;

    if (changed) {
        g_last_auto_gameplay = stable;
        if (g_manual_override_active.load()) {
            g_manual_override_active.store(false);
            Log::Line("[auto] Game state changed -> manual F11 override released, auto mode resumed");
        }
        if (g_cfg.auto_switch_vr) {
            SetVrCameraEnabled(stable, "auto");
            Log::Line("[auto] State -> %s (reason=%s)", stable ? "STEREO 3D VR" : "CINEMA QUAD 2D", reason);
        }
    } else if (g_cfg.auto_switch_vr && !g_manual_override_active.load()
               && g_vr_camera_enabled.load() != stable) {
        // e.g. auto mode re-enabled from the VR menu
        SetVrCameraEnabled(stable, "auto_resync");
    }
    LogDetectDiagnostics(stable, reason, changed);
}

void UpdateRecenterIfNeeded(const EyePoseState views[2]) {
    if (!g_recenter_requested.exchange(false) && g_has_reference) return;

    const Vec3 mid_pos{
        0.5f * (views[0].pose.position.x + views[1].pose.position.x),
        0.5f * (views[0].pose.position.y + views[1].pose.position.y),
        0.5f * (views[0].pose.position.z + views[1].pose.position.z),
    };
    const Quat q0{views[0].pose.orientation.x, views[0].pose.orientation.y,
                  views[0].pose.orientation.z, views[0].pose.orientation.w};
    const Quat yaw = QuatYawOnly(q0);
    g_ref_inv_yaw = QuatConj(yaw);
    g_ref_pos = mid_pos;
    g_has_reference = true;

    const Quat q_rel = QuatNormalize(QuatMul(g_ref_inv_yaw, q0));
    g_input.CalibrateNeutral(q_rel, g_xr.GetControllerState(), g_ref_inv_yaw);
    Log::Line("[vr] Recentered origin at (%.3f, %.3f, %.3f)", mid_pos.x, mid_pos.y, mid_pos.z);
}

std::atomic<bool> g_in_helmet_view{true};
std::atomic<bool> g_is_third_person_cam{false};
bool g_dual_is_third_person = false;

// Ensure a PlayAll 3x4 camera world matrix has orthonormal unit-length basis columns
// (prevents scaled/sheared chase camera nodes from distorting eye separation or RigidViewMatrix44).
void OrthonormalizeCamera34(float m[12], float out_scales[3]) {
    auto len3 = [](float x, float y, float z) { return std::sqrt(x * x + y * y + z * z); };
    const float sx = len3(m[0], m[4], m[8]);
    const float sy = len3(m[1], m[5], m[9]);
    const float sz = len3(m[2], m[6], m[10]);
    if (out_scales) { out_scales[0] = sx; out_scales[1] = sy; out_scales[2] = sz; }
    if (sx < 1e-5f || sy < 1e-5f || sz < 1e-5f) return;

    Vec3 c2{m[2] / sz, m[6] / sz, m[10] / sz};
    Vec3 c1{m[1] / sy, m[5] / sy, m[9] / sy};
    Vec3 c0{c1.y * c2.z - c1.z * c2.y, c1.z * c2.x - c1.x * c2.z, c1.x * c2.y - c1.y * c2.x};
    const float l0 = len3(c0.x, c0.y, c0.z);
    if (l0 < 1e-5f) return;
    c0 = {c0.x / l0, c0.y / l0, c0.z / l0};
    c1 = {c2.y * c0.z - c2.z * c0.y, c2.z * c0.x - c2.x * c0.z, c2.x * c0.y - c2.y * c0.x};
    m[0] = c0.x; m[4] = c0.y; m[8]  = c0.z;
    m[1] = c1.x; m[5] = c1.y; m[9]  = c1.z;
    m[2] = c2.x; m[6] = c2.y; m[10] = c2.z;
}

void ComputeRelativePose(const EyePoseState views[2], int eye_or_center, bool is_third_person, Quat& out_q, Vec3& out_p) {
    const Vec3 mid_pos{
        0.5f * (views[0].pose.position.x + views[1].pose.position.x),
        0.5f * (views[0].pose.position.y + views[1].pose.position.y),
        0.5f * (views[0].pose.position.z + views[1].pose.position.z),
    };

    const XrPosef& src = (eye_or_center == 1) ? views[1].pose : views[0].pose;
    const Quat q_raw{src.orientation.x, src.orientation.y, src.orientation.z, src.orientation.w};
    out_q = QuatNormalize(QuatMul(g_ref_inv_yaw, q_raw));

    const Vec3 head_delta{mid_pos.x - g_ref_pos.x, mid_pos.y - g_ref_pos.y, mid_pos.z - g_ref_pos.z};
    const Vec3 rot_head = QuatRotate(g_ref_inv_yaw, head_delta);

    if (is_third_person) {
        // Third-person chase cameras: use the exact same OpenXR eye-offset vector math as helmet view
        // scaled to a comfortable chase depth (~0.65x real IPD, ~4.1 cm separation at ~3.5 m bike distance
        // for effortless stereo fusion without cockpit SeatOffset) and gentle head translation.
        constexpr float kChaseIpdScale = 0.65f;
        Vec3 eye_off{0.0f, 0.0f, 0.0f};
        if (eye_or_center >= 0) {
            if (g_cfg.ipd_override > 0.0f) {
                const float half = (eye_or_center == 1 ? +0.5f : -0.5f) * g_cfg.ipd_override * kChaseIpdScale;
                const Vec3 right = QuatRotate(q_raw, {1.0f, 0.0f, 0.0f});
                eye_off = {right.x * half, right.y * half, right.z * half};
            } else {
                eye_off = {
                    (src.position.x - mid_pos.x) * kChaseIpdScale,
                    (src.position.y - mid_pos.y) * kChaseIpdScale,
                    (src.position.z - mid_pos.z) * kChaseIpdScale,
                };
            }
        }
        const Vec3 rot_eye = QuatRotate(g_ref_inv_yaw, eye_off);
        constexpr float kChasePosScale = 0.25f;
        out_p = {
            rot_head.x * kChasePosScale + rot_eye.x,
            rot_head.y * kChasePosScale + rot_eye.y,
            rot_head.z * kChasePosScale + rot_eye.z,
        };
        return;
    }

    Vec3 eye_off{0.0f, 0.0f, 0.0f};
    if (eye_or_center >= 0) {
        if (g_cfg.ipd_override > 0.0f) {
            const float half = (eye_or_center == 1 ? +0.5f : -0.5f) * g_cfg.ipd_override * g_cfg.ipd_scale;
            const Vec3 right = QuatRotate(q_raw, {1.0f, 0.0f, 0.0f});
            eye_off = {right.x * half, right.y * half, right.z * half};
        } else {
            eye_off = {
                (src.position.x - mid_pos.x) * g_cfg.ipd_scale,
                (src.position.y - mid_pos.y) * g_cfg.ipd_scale,
                (src.position.z - mid_pos.z) * g_cfg.ipd_scale,
            };
        }
    }

    const Vec3 rot_eye = QuatRotate(g_ref_inv_yaw, eye_off);

    // SeatOffsetForward: negative moves back away from windscreen (+Z in right-handed -Z forward camera).
    out_p = {
        (rot_head.x + rot_eye.x) * g_cfg.world_scale + g_cfg.seat_offset_right,
        (rot_head.y + rot_eye.y) * g_cfg.world_scale + g_cfg.seat_offset_up,
        (rot_head.z + rot_eye.z) * g_cfg.world_scale - g_cfg.seat_offset_forward,
    };
}

int __fastcall DoUpdateDetour(void* renderer, void* context, unsigned flags) {
    ++g_frame_counter;
    PollHotkeys();
    t_renderer = reinterpret_cast<std::uintptr_t>(renderer);
    const int res = g_orig_do_update(renderer, context, flags);
    t_renderer = 0;
    return res;
}

void ApplyEyeToViewContext(std::uintptr_t view_addr,
                           const float clean[12],
                           const float orig_proj[16],
                           const EyePoseState views[2],
                           int eye,
                           bool is_third_person,
                           float* out_tracked = nullptr,
                           float* out_proj_check = nullptr) {
    Quat q_rel{};
    Vec3 p_rel{};
    ComputeRelativePose(views, eye, is_third_person, q_rel, p_rel);

    float tracked[12]{};
    ComposeCameraPose(clean, q_rel, p_rel, tracked);

    const std::uintptr_t transform = view_addr + g_offsets.view_transform;
    float proj[16]{};
    std::memcpy(proj, orig_proj, sizeof(proj));

    if (g_override_proj.load()) {
        ApplyOpenXrFovToProjection(proj,
                                   views[eye].fov.angleLeft, views[eye].fov.angleRight,
                                   views[eye].fov.angleUp, views[eye].fov.angleDown,
                                   g_cfg.fov_multiplier);
        if (!g_logged_applied_proj_once) {
            g_logged_applied_proj_once = true;
            Log::Line("[vr] Applied OpenXR projection matrix (eye=%s fov_mul=%.2f):",
                      eye == 0 ? "L" : "R", g_cfg.fov_multiplier);
            for (int r = 0; r < 4; ++r) {
                Log::Line("  P'[%d] = %.5f  %.5f  %.5f  %.5f", r,
                          proj[r*4+0], proj[r*4+1], proj[r*4+2], proj[r*4+3]);
            }
        }
    }

    float view_mat[16]{};
    RigidViewMatrix44(tracked, view_mat);
    t_in_our_set_vp = true;
    g_set_view_projection(reinterpret_cast<void*>(transform), view_mat, proj);
    t_in_our_set_vp = false;

    const float eye_pos[3] = {tracked[3], tracked[7], tracked[11]};
    std::memcpy(reinterpret_cast<void*>(view_addr + g_offsets.view_eye), eye_pos, sizeof(eye_pos));
    if (g_lock_culling_query && !*g_lock_culling_query) {
        std::memcpy(reinterpret_cast<void*>(view_addr + g_offsets.view_culling_eye), eye_pos, sizeof(eye_pos));
    }
    g_rebuild_frustum(reinterpret_cast<void*>(view_addr));
    if (out_tracked) std::memcpy(out_tracked, tracked, sizeof(tracked));
    if (out_proj_check) {
        out_proj_check[0] = proj[0];
        out_proj_check[1] = proj[2];
        out_proj_check[2] = proj[5];
        out_proj_check[3] = proj[6];
    }
}

std::uint16_t ReadRenderPassPoolCount() {
    std::uint16_t cnt = 0;
    if (g_render_pass_pool_count_addr && SafeRead(g_render_pass_pool_count_addr, cnt)) {
        return cnt;
    }
    return 0;
}

void FlushPlayAllRenderLayer() {
    std::uintptr_t rl = 0;
    if (!g_render_layer_static || !SafeRead(g_render_layer_static, rl) || rl == 0) return;
    // Call virtual IRenderLayer::Flush(false) via vtable slot 9 (+0x48), which is
    // RenderLayerDX11::Flush (0x00CBEE10). Unlike base RenderLayer::Flush (0x00C25A90),
    // it executes the recorded DX11 command lists AND calls 0x140C2E750 to reset the
    // 512-slot per-frame RenderPass pool counter (0x141C4B2A8) back to 0.
    std::uintptr_t vtbl = 0;
    std::uintptr_t fn_addr = 0;
    if (SafeRead(rl, vtbl) && vtbl != 0 && SafeRead(vtbl + 0x48, fn_addr) && fn_addr != 0) {
        reinterpret_cast<RenderLayerFlushFn>(fn_addr)(reinterpret_cast<void*>(rl), false);
    } else if (g_render_layer_flush) {
        g_render_layer_flush(reinterpret_cast<void*>(rl), false);
    }
}

void __fastcall SetProjectionDetour(void* transform_ptr, const float* proj_mat) {
    if (!t_in_our_set_vp && t_in_drl_pass && g_vr_camera_enabled.load()
        && g_dual_view_ptr != 0 && proj_mat != nullptr
        && reinterpret_cast<std::uintptr_t>(transform_ptr) == (g_dual_view_ptr + g_offsets.view_transform)) {
        const int tp = g_dual_is_third_person ? 1 : 0;
        const int eye = (t_current_eye == 1) ? 1 : 0;
        float p_in[16]{};
        if (SafeRead(reinterpret_cast<std::uintptr_t>(proj_mat), p_in)) {
            static int s_sp_logs[2] = {0, 0};
            if (s_sp_logs[tp] < 6) {
                ++s_sp_logs[tp];
                Log::Line("[stereo3p] SetProjection inside DRL (tp=%d eye=%d gbuf=%d): inP=(%.4f,%.4f,%.4f,%.4f,p11=%.4f,p14=%.2f,p15=%.2f)",
                          tp, eye, g_gbuffer_seen_this_frame.load() ? 1 : 0,
                          p_in[0], p_in[2], p_in[5], p_in[6], p_in[11], p_in[14], p_in[15]);
            }
            // If the engine overwrites the main ViewContext with a 3D perspective projection during DRL
            // (third-person chase camera resets projection to symmetric origP before RenderGBuffer!),
            // preserve our asymmetric OpenXR FOV so the eyes never diverge into a double image.
            if (p_in[14] < -0.5f && g_override_proj.load() && g_dual_views[eye].valid) {
                float fixed_proj[16]{};
                std::memcpy(fixed_proj, p_in, sizeof(fixed_proj));
                ApplyOpenXrFovToProjection(fixed_proj,
                                           g_dual_views[eye].fov.angleLeft, g_dual_views[eye].fov.angleRight,
                                           g_dual_views[eye].fov.angleUp, g_dual_views[eye].fov.angleDown,
                                           g_cfg.fov_multiplier);
                static int s_guard_logs[2] = {0, 0};
                if (s_guard_logs[tp] < 4) {
                    ++s_guard_logs[tp];
                    Log::Line("[stereo3p] Guarded SetProjection in DRL (tp=%d eye=%d): (%.4f,%.4f) -> (%.4f,%.4f)",
                              tp, eye, p_in[0], p_in[2], fixed_proj[0], fixed_proj[2]);
                }
                g_orig_set_projection(transform_ptr, fixed_proj);
                return;
            }
        }
    }
    g_orig_set_projection(transform_ptr, proj_mat);
}

void __fastcall RenderGBufferDetour(void* self, void* rl, const void* rci, const void* vis_mode, bool b) {
    g_last_gbuffer_tick.store(GetTickCount64());
    g_gbuffer_seen_this_frame.store(true);
    const int n = g_trace_gbuffer_n.fetch_add(1);
    if (n < 3) {
        Log::Line("[trace] RenderGBuffer#%d enter (vis_mode=%p in_drl=%d)",
                  n, vis_mode, t_in_drl_pass ? 1 : 0);
    }
    if (t_in_drl_pass && g_vr_camera_enabled.load() && g_dual_view_ptr != 0) {
        const int tp = g_dual_is_third_person ? 1 : 0;
        const int eye = (t_current_eye == 1) ? 1 : 0;
        float vp[16]{};
        if (SafeRead(g_dual_view_ptr + g_offsets.view_transform + g_offsets.transform_projection, vp)
            && g_override_proj.load() && g_dual_views[eye].valid && vp[14] < -0.5f) {
            float exp_proj[16]{};
            std::memcpy(exp_proj, vp, sizeof(exp_proj));
            ApplyOpenXrFovToProjection(exp_proj,
                                       g_dual_views[eye].fov.angleLeft, g_dual_views[eye].fov.angleRight,
                                       g_dual_views[eye].fov.angleUp, g_dual_views[eye].fov.angleDown,
                                       g_cfg.fov_multiplier);
            const float diff = std::fabs(vp[0] - exp_proj[0]) + std::fabs(vp[2] - exp_proj[2])
                             + std::fabs(vp[5] - exp_proj[5]) + std::fabs(vp[6] - exp_proj[6]);
            if (diff > 0.005f) {
                static int s_direct_fix[2] = {0, 0};
                if (s_direct_fix[tp] < 4) {
                    ++s_direct_fix[tp];
                    Log::Line("[stereo3p] RenderGBuffer caught direct proj overwrite (tp=%d eye=%d): (%.4f,%.4f) -> (%.4f,%.4f)",
                              tp, eye, vp[0], vp[2], exp_proj[0], exp_proj[2]);
                }
                if (g_set_projection) {
                    t_in_our_set_vp = true;
                    g_set_projection(reinterpret_cast<void*>(g_dual_view_ptr + g_offsets.view_transform), exp_proj);
                    t_in_our_set_vp = false;
                } else {
                    std::memcpy(reinterpret_cast<void*>(g_dual_view_ptr + g_offsets.view_transform + g_offsets.transform_projection),
                                exp_proj, sizeof(exp_proj));
                }
                if (g_rebuild_frustum) g_rebuild_frustum(reinterpret_cast<void*>(g_dual_view_ptr));
                std::memcpy(vp, exp_proj, sizeof(vp));
            }
        }
        static bool s_logged_gbuf_proj[2][2] = {{false, false}, {false, false}};
        if (!s_logged_gbuf_proj[tp][eye]) {
            s_logged_gbuf_proj[tp][eye] = true;
            float veye[3]{};
            SafeRead(g_dual_view_ptr + g_offsets.view_eye, veye);
            Log::Line("[stereo3p] RenderGBuffer (tp=%d eye=%d): P=(%.4f,%.4f,%.4f,%.4f,p14=%.2f,p15=%.2f) eye=(%.3f,%.3f,%.3f)",
                      tp, eye, vp[0], vp[2], vp[5], vp[6], vp[14], vp[15], veye[0], veye[1], veye[2]);
        }
    }
    g_orig_render_gbuffer(self, rl, rci, vis_mode, b);
    if (n < 3) {
        Log::Line("[trace] RenderGBuffer#%d exit", n);
    }
}

void LogBikeCamJitter(const float cam[12]) {
    if (!g_cfg.verbose_log || !g_has_bike_world || !g_vr_camera_enabled.load()) return;
    // Compute camera offset in bike-local coordinates so bike travel cancels out and only
    // bike-vs-camera relative jitter (in mm) is measured.
    const float dx = cam[3]  - g_last_bike_world[3];
    const float dy = cam[7]  - g_last_bike_world[7];
    const float dz = cam[11] - g_last_bike_world[11];
    const float lx = dx * g_last_bike_world[0] + dy * g_last_bike_world[4] + dz * g_last_bike_world[8];
    const float ly = dx * g_last_bike_world[1] + dy * g_last_bike_world[5] + dz * g_last_bike_world[9];
    const float lz = dx * g_last_bike_world[2] + dy * g_last_bike_world[6] + dz * g_last_bike_world[10];
    static bool s_has_prev = false;
    static float s_prev[3] = {0.0f, 0.0f, 0.0f};
    static double s_acc_mm = 0.0, s_max_mm = 0.0;
    static int s_n = 0;
    static ULONGLONG s_last_log = 0;
    if (s_has_prev) {
        const float jx = lx - s_prev[0], jy = ly - s_prev[1], jz = lz - s_prev[2];
        const double j_mm = std::sqrt(static_cast<double>(jx * jx + jy * jy + jz * jz)) * 1000.0;
        if (j_mm < 500.0) {  // ignore camera view switch teleports
            s_acc_mm += j_mm;
            if (j_mm > s_max_mm) s_max_mm = j_mm;
            ++s_n;
        }
    }
    s_prev[0] = lx; s_prev[1] = ly; s_prev[2] = lz;
    s_has_prev = true;
    const ULONGLONG now = GetTickCount64();
    if (s_last_log == 0) s_last_log = now;
    if (now - s_last_log >= 2000 && s_n > 0) {
        Log::Line("[sync] bike-cam jitter: avg=%.2f mm max=%.2f mm (bike_smooth=%d cam_smooth=%d)",
                  s_acc_mm / s_n, s_max_mm, g_cfg.bike_smoothing ? 1 : 0, g_cfg.camera_smoothing);
        s_acc_mm = 0.0; s_max_mm = 0.0; s_n = 0;
        s_last_log = now;
    }
}

void ApplyComfortToCamera(float clean[12]) {
    if (!g_cfg.bike_smoothing) {
        // BikeSmoothing=OFF: exact 37d36b4 original behaviour
        const float shake_scale = std::clamp(g_cfg.camera_shake_scale, 0.0f, 1.0f);
        if (shake_scale < 0.999f) {
            if (!g_has_smooth_cam) {
                std::memcpy(g_smooth_cam, clean, sizeof(g_smooth_cam));
                g_has_smooth_cam = true;
            } else {
                const float dx = clean[3] - g_smooth_cam[3];
                const float dy = clean[7] - g_smooth_cam[7];
                const float dz = clean[11] - g_smooth_cam[11];
                if (dx * dx + dy * dy + dz * dz > 36.0f) {
                    std::memcpy(g_smooth_cam, clean, sizeof(g_smooth_cam));
                } else {
                    const float alpha_pos = 0.25f + 0.65f * shake_scale;
                    const float alpha_rot = 0.14f + 0.60f * shake_scale;
                    for (int r = 0; r < 3; ++r) {
                        for (int c = 0; c < 3; ++c) {
                            g_smooth_cam[r * 4 + c] += (clean[r * 4 + c] - g_smooth_cam[r * 4 + c]) * alpha_rot;
                        }
                        g_smooth_cam[r * 4 + 3] += (clean[r * 4 + 3] - g_smooth_cam[r * 4 + 3]) * alpha_pos;
                    }
                    for (int i = 0; i < 12; ++i) {
                        clean[i] = g_smooth_cam[i] + (clean[i] - g_smooth_cam[i]) * shake_scale;
                    }
                    Vec3 c2{clean[2], clean[6], clean[10]};
                    const float l2 = std::sqrt(c2.x * c2.x + c2.y * c2.y + c2.z * c2.z);
                    if (l2 > 1e-5f) { c2.x /= l2; c2.y /= l2; c2.z /= l2; }
                    Vec3 c1{clean[1], clean[5], clean[9]};
                    Vec3 c0{c1.y * c2.z - c1.z * c2.y, c1.z * c2.x - c1.x * c2.z, c1.x * c2.y - c1.y * c2.x};
                    const float l0 = std::sqrt(c0.x * c0.x + c0.y * c0.y + c0.z * c0.z);
                    if (l0 > 1e-5f) { c0.x /= l0; c0.y /= l0; c0.z /= l0; }
                    c1 = {c2.y * c0.z - c2.z * c0.y, c2.z * c0.x - c2.x * c0.z, c2.x * c0.y - c2.y * c0.x};
                    clean[0] = c0.x; clean[4] = c0.y; clean[8]  = c0.z;
                    clean[1] = c1.x; clean[5] = c1.y; clean[9]  = c1.z;
                    clean[2] = c2.x; clean[6] = c2.y; clean[10] = c2.z;
                }
            }
        } else {
            g_has_smooth_cam = false;
        }
        LogBikeCamJitter(clean);
    } else {
        // BikeSmoothing=ON: lock VR camera translation 100% 1:1 to THIS frame's rendered bike/camera
        // position (eliminating translational lag that makes the bike mesh judder relative to view!),
        // and only damp high-frequency pitch/roll micro-shake according to CameraSmoothing.
        static constexpr float kSmoothStrength[4] = {0.0f, 0.30f, 0.55f, 0.78f};
        const float damp = kSmoothStrength[std::clamp(g_cfg.camera_smoothing, 0, 3)];
        if (damp > 0.01f) {
            if (!g_has_smooth_cam) {
                std::memcpy(g_smooth_cam, clean, sizeof(g_smooth_cam));
                g_has_smooth_cam = true;
            } else {
                const float dx = clean[3] - g_smooth_cam[3];
                const float dy = clean[7] - g_smooth_cam[7];
                const float dz = clean[11] - g_smooth_cam[11];
                if (dx * dx + dy * dy + dz * dz > 36.0f) {
                    std::memcpy(g_smooth_cam, clean, sizeof(g_smooth_cam));
                } else {
                    const float a_yaw = std::clamp(0.75f - 0.20f * damp, 0.45f, 0.90f);
                    const float a_pr  = std::clamp(0.32f - 0.20f * damp, 0.08f, 0.40f);
                    g_smooth_cam[2]  += (clean[2]  - g_smooth_cam[2])  * a_yaw;
                    g_smooth_cam[6]  += (clean[6]  - g_smooth_cam[6])  * a_pr;
                    g_smooth_cam[10] += (clean[10] - g_smooth_cam[10]) * a_yaw;
                    for (int r = 0; r < 3; ++r) {
                        g_smooth_cam[r * 4 + 0] += (clean[r * 4 + 0] - g_smooth_cam[r * 4 + 0]) * a_pr;
                        g_smooth_cam[r * 4 + 1] += (clean[r * 4 + 1] - g_smooth_cam[r * 4 + 1]) * a_pr;
                    }
                    // Keep translation locked 1:1 to this frame's bike/camera transform
                    g_smooth_cam[3] = clean[3]; g_smooth_cam[7] = clean[7]; g_smooth_cam[11] = clean[11];
                    const float raw_mix = std::clamp(1.0f - damp, 0.15f, 1.0f);
                    clean[6]  = g_smooth_cam[6]  + (clean[6]  - g_smooth_cam[6])  * raw_mix;
                    clean[2]  = g_smooth_cam[2]  + (clean[2]  - g_smooth_cam[2])  * std::max(raw_mix, 0.70f);
                    clean[10] = g_smooth_cam[10] + (clean[10] - g_smooth_cam[10]) * std::max(raw_mix, 0.70f);
                    for (int r = 0; r < 3; ++r) {
                        clean[r * 4 + 0] = g_smooth_cam[r * 4 + 0] + (clean[r * 4 + 0] - g_smooth_cam[r * 4 + 0]) * raw_mix;
                        clean[r * 4 + 1] = g_smooth_cam[r * 4 + 1] + (clean[r * 4 + 1] - g_smooth_cam[r * 4 + 1]) * raw_mix;
                    }
                    Vec3 c2{clean[2], clean[6], clean[10]};
                    const float l2 = std::sqrt(c2.x * c2.x + c2.y * c2.y + c2.z * c2.z);
                    if (l2 > 1e-5f) { c2.x /= l2; c2.y /= l2; c2.z /= l2; }
                    Vec3 c1{clean[1], clean[5], clean[9]};
                    Vec3 c0{c1.y * c2.z - c1.z * c2.y, c1.z * c2.x - c1.x * c2.z, c1.x * c2.y - c1.y * c2.x};
                    const float l0 = std::sqrt(c0.x * c0.x + c0.y * c0.y + c0.z * c0.z);
                    if (l0 > 1e-5f) { c0.x /= l0; c0.y /= l0; c0.z /= l0; }
                    c1 = {c2.y * c0.z - c2.z * c0.y, c2.z * c0.x - c2.x * c0.z, c2.x * c0.y - c2.y * c0.x};
                    clean[0] = c0.x; clean[4] = c0.y; clean[8]  = c0.z;
                    clean[1] = c1.x; clean[5] = c1.y; clean[9]  = c1.z;
                    clean[2] = c2.x; clean[6] = c2.y; clean[10] = c2.z;
                }
            }
        } else {
            g_has_smooth_cam = false;
        }
        LogBikeCamJitter(clean);
    }

    // 2. HorizonLock (counter camera roll around forward axis relative to world +Y up)
    const float hlock = std::clamp(g_cfg.horizon_lock, 0.0f, 1.0f);
    if (hlock > 0.001f) {
        const Vec3 right{clean[0], clean[4], clean[8]};
        const Vec3 up{clean[1], clean[5], clean[9]};
        // Roll angle: positive when right axis dips below horizontal (bike leaning right)
        const float roll = std::atan2(-right.y, up.y);
        // Counter-rotate (right, up) around forward axis by roll * hlock
        // Rotate (right, up) around forward (-col2) by counter:
        // right' = right * cos - up * sin; up' = right * sin + up * cos
        // Wait: when bike leans right (right.y < 0, roll > 0), counter < 0, we want right'.y -> 0 (push right up, +up).
        // Let's use right' = right * cos(roll*hlock) + up * sin(roll*hlock)
        //           up'    = -right * sin(roll*hlock) + up * cos(roll*hlock)
        // Check: right'.y = right.y * cos(r) + up.y * sin(r) = (-sin r)(cos r) + (cos r)(sin r) = 0! Exact!
        const float ang = roll * hlock;
        const float c_ang = std::cos(ang);
        const float s_ang = std::sin(ang);
        const Vec3 nr{right.x * c_ang + up.x * s_ang, right.y * c_ang + up.y * s_ang, right.z * c_ang + up.z * s_ang};
        const Vec3 nu{-right.x * s_ang + up.x * c_ang, -right.y * s_ang + up.y * c_ang, -right.z * s_ang + up.z * c_ang};
        clean[0] = nr.x; clean[4] = nr.y; clean[8]  = nr.z;
        clean[1] = nu.x; clean[5] = nu.y; clean[9]  = nu.z;
    }
}

void UpdateBikeTelemetryWorld(const float fallback_cam[12]) {
    // Prefer player bike Actor::GetWorldMatrix() via KTUGameEngine::GetPlayer(0); fallback to camera transform.
    bool got_actor = false;
    std::uintptr_t ge = 0;
    std::int32_t player_count = 0;
    if (g_ktu_get_player && g_actor_get_world_matrix && g_game_engine_static
        && SafeRead(g_game_engine_static, ge) && ge != 0
        && SafeRead(ge + g_offsets.engine_player_count, player_count) && player_count > 0) {
        void* player_actor = g_ktu_get_player(reinterpret_cast<void*>(ge), 0);
        std::uintptr_t actor_node = 0;
        if (player_actor
            && SafeRead(reinterpret_cast<std::uintptr_t>(player_actor) + 0x70u, actor_node)
            && actor_node != 0) {
            const float* mat = g_actor_get_world_matrix(player_actor);
            if (mat) {
                float tmp[12]{};
                if (SafeRead(reinterpret_cast<std::uintptr_t>(mat), tmp)) {
                    std::memcpy(g_last_bike_world, tmp, sizeof(tmp));
                    got_actor = true;
                }
            }
        }
    }
    if (!got_actor) {
        std::memcpy(g_last_bike_world, fallback_cam, sizeof(g_last_bike_world));
    }
    g_has_bike_world = true;
}

void __fastcall InitFromCameraDetour(void* view, const void* camera, const void* viewport, const void* offset) {
    const int trace_n = g_xr.IsSessionRunning() ? g_trace_initcam_n.fetch_add(1) : 99;
    if (trace_n < 5) {
        Log::Line("[trace] InitFromCamera#%d enter (vr_cam=%d)", trace_n, g_vr_camera_enabled.load() ? 1 : 0);
    }
    g_orig_init_from_camera(view, camera, viewport, offset);

    if (!g_xr.IsSessionRunning()) return;
    if (ResetBusy()) {
        g_dual_ready = false;
        g_dual_left_captured = false;
        return;
    }

    const auto view_addr = reinterpret_cast<std::uintptr_t>(view);
    const auto cam_addr = reinterpret_cast<std::uintptr_t>(camera);
    if (!IsMainView(view_addr, cam_addr)) return;

    g_last_main_view_cam = cam_addr;
    g_last_main_view_tick = GetTickCount64();

    if (!g_vr_camera_enabled.load()) {
        g_dual_ready = false;
        g_dual_left_captured = false;
        return;
    }

    EyePoseState views[2]{};
    {
        std::lock_guard<std::mutex> lk(g_pose_mutex);
        if (!g_xr.GetLatestViews(views)) return;
        UpdateRecenterIfNeeded(views);
    }

    float clean[12]{};
    if (!ReadCameraWorldTransform(cam_addr, clean)) return;
    float clean_scales[3] = {1.0f, 1.0f, 1.0f};
    OrthonormalizeCamera34(clean, clean_scales);
    UpdateBikeTelemetryWorld(clean);

    // Detect third-person (chase) camera: helmet/cockpit/nose views sit on the bike (<1.5m from bike origin),
    // while Near Chase and Far Chase sit ~2.5-4.5m behind it with rider+0x116B != 0.
    float bike_dist = 0.0f;
    if (g_has_bike_world) {
        const float dx = clean[3]  - g_last_bike_world[3];
        const float dy = clean[7]  - g_last_bike_world[7];
        const float dz = clean[11] - g_last_bike_world[11];
        bike_dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    }
    const bool in_helmet = g_in_helmet_view.load();
    const bool is_third_person = (!in_helmet && g_has_bike_world && bike_dist > 1.55f) || (g_has_bike_world && bike_dist > 2.20f);
    const bool prev_tp = g_is_third_person_cam.exchange(is_third_person);
    if (prev_tp != is_third_person) {
        Quat qL{}, qR{}; Vec3 pL{}, pR{};
        ComputeRelativePose(views, 0, is_third_person, qL, pL);
        ComputeRelativePose(views, 1, is_third_person, qR, pR);
        float tL[12]{}, tR[12]{};
        ComposeCameraPose(clean, qL, pL, tL);
        ComposeCameraPose(clean, qR, pR, tR);
        const float ex = tR[3] - tL[3], ey = tR[7] - tL[7], ez = tR[11] - tL[11];
        const float sep = std::sqrt(ex * ex + ey * ey + ez * ez);
        Log::Line("[cam] mode=%s (helmet=%d bike_dist=%.2fm) clean_scale=(%.3f,%.3f,%.3f) eyeL=(%.3f,%.3f,%.3f) eyeR=(%.3f,%.3f,%.3f) sep=%.4fm",
                  is_third_person ? "third-person" : "first-person", in_helmet ? 1 : 0, bike_dist,
                  clean_scales[0], clean_scales[1], clean_scales[2],
                  tL[3], tL[7], tL[11], tR[3], tR[7], tR[11], sep);
    }
    ApplyComfortToCamera(clean);
    if (!is_third_person) {
        std::lock_guard<std::mutex> lk(g_pose_mutex);
        std::memcpy(g_last_clean_cam, clean, sizeof(g_last_clean_cam));
        g_has_clean_cam = true;
    }

    const std::uintptr_t transform = view_addr + g_offsets.view_transform;
    float orig_proj[16]{};
    std::memcpy(orig_proj, reinterpret_cast<const void*>(transform + g_offsets.transform_projection), sizeof(orig_proj));

    if (!g_logged_proj_once) {
        g_logged_proj_once = true;
        Log::Line("[vr] Engine original projection matrix:");
        for (int r = 0; r < 4; ++r) {
            Log::Line("  P[%d] = %.5f  %.5f  %.5f  %.5f", r,
                      orig_proj[r*4+0], orig_proj[r*4+1], orig_proj[r*4+2], orig_proj[r*4+3]);
        }
    }

    const bool use_dual = kAllowUnsafeMidFrameDual
                       && (g_cfg.stereo_mode == 1)
                       && (g_orig_drl_render != nullptr)
                       && !g_dual_session_disabled.load()
                       && DualStereoSettled()
                       && (g_consecutive_scene_frames.load() >= (g_dual_ever_active ? 3 : 60));
    const int eye = use_dual ? 0 : static_cast<int>(g_frame_counter & 1u);

    float eye0_tracked[12]{};
    float eye0_pchk[4]{};
    ApplyEyeToViewContext(view_addr, clean, orig_proj, views, eye, is_third_person, eye0_tracked, eye0_pchk);

    g_main_view_rendered_this_frame.store(true);
    {
        std::lock_guard<std::mutex> lk(g_pose_mutex);
        g_rendered_eye = eye;
        g_rendered_pose = views[eye];
        g_rendered_poses[0] = views[0];
        g_rendered_poses[1] = views[1];
    }

    if (use_dual) {
        g_dual_view_ptr = view_addr;
        g_dual_cam_addr = cam_addr;
        std::memcpy(g_dual_clean_cam, clean, sizeof(clean));
        std::memcpy(g_dual_orig_proj, orig_proj, sizeof(orig_proj));
        std::memcpy(g_dual_eye0_proj_check, eye0_pchk, sizeof(eye0_pchk));
        g_dual_eye0_pos_check[0] = eye0_tracked[3];
        g_dual_eye0_pos_check[1] = eye0_tracked[7];
        g_dual_eye0_pos_check[2] = eye0_tracked[11];
        g_dual_views[0] = views[0];
        g_dual_views[1] = views[1];
        g_dual_is_third_person = is_third_person;
        g_dual_ready = true;
        g_dual_left_captured = false;
    } else {
        g_dual_ready = false;
        g_dual_left_captured = false;
    }

    // Diagnostic: once-per-second stereo view & projection comparison in third-person (and once in helmet cam).
    {
        static ULONGLONG s_last_tp_diag_tick = 0;
        static bool s_logged_fp_ref = false;
        const ULONGLONG now_d = GetTickCount64();
        const bool want_log = is_third_person
            ? (s_last_tp_diag_tick == 0 || (now_d - s_last_tp_diag_tick) >= 1000)
            : !s_logged_fp_ref;
        if (want_log) {
            if (is_third_person) s_last_tp_diag_tick = now_d;
            else s_logged_fp_ref = true;
            Quat qL{}, qR{}; Vec3 pL{}, pR{};
            ComputeRelativePose(views, 0, is_third_person, qL, pL);
            ComputeRelativePose(views, 1, is_third_person, qR, pR);
            float tL[12]{}, tR[12]{};
            ComposeCameraPose(clean, qL, pL, tL);
            ComposeCameraPose(clean, qR, pR, tR);
            const float ex = tR[3] - tL[3], ey = tR[7] - tL[7], ez = tR[11] - tL[11];
            const float sep = std::sqrt(ex * ex + ey * ey + ez * ez);
            const float d_right = ex * tL[0] + ey * tL[4] + ez * tL[8];
            const float d_up    = ex * tL[1] + ey * tL[5] + ez * tL[9];
            const float d_fwd   = -(ex * tL[2] + ey * tL[6] + ez * tL[10]);
            float pL_m[16]{}, pR_m[16]{};
            std::memcpy(pL_m, orig_proj, sizeof(pL_m));
            std::memcpy(pR_m, orig_proj, sizeof(pR_m));
            if (g_override_proj.load()) {
                ApplyOpenXrFovToProjection(pL_m, views[0].fov.angleLeft, views[0].fov.angleRight,
                                           views[0].fov.angleUp, views[0].fov.angleDown, g_cfg.fov_multiplier);
                ApplyOpenXrFovToProjection(pR_m, views[1].fov.angleLeft, views[1].fov.angleRight,
                                           views[1].fov.angleUp, views[1].fov.angleDown, g_cfg.fov_multiplier);
            }
            Log::Line("[stereo-diag] %s dual=%d dist=%.2fm posL=(%.3f,%.3f,%.3f) posR=(%.3f,%.3f,%.3f) fwdL=(%.3f,%.3f,%.3f) rightL=(%.3f,%.3f,%.3f) sep=%.4fm(R=%.4f,U=%.4f,F=%.4f)",
                      is_third_person ? "TP" : "FP", use_dual ? 1 : 0, bike_dist,
                      tL[3], tL[7], tL[11], tR[3], tR[7], tR[11],
                      -tL[2], -tL[6], -tL[10], tL[0], tL[4], tL[8],
                      sep, d_right, d_up, d_fwd);
            Log::Line("[stereo-diag] %s origP=(%.4f,%.4f,%.4f,%.4f,n=%.4f,z=%.1f) PL=(%.4f,%.4f,%.4f,%.4f) PR=(%.4f,%.4f,%.4f,%.4f)",
                      is_third_person ? "TP" : "FP",
                      orig_proj[0], orig_proj[2], orig_proj[5], orig_proj[6], orig_proj[11], orig_proj[14],
                      pL_m[0], pL_m[2], pL_m[5], pL_m[6],
                      pR_m[0], pR_m[2], pR_m[5], pR_m[6]);
        }
    }

    const ULONGLONG now = GetTickCount64();
    if (now - g_last_log_tick >= g_cfg.log_interval_ms) {
        const double dt = (g_last_log_tick == 0) ? 0.0 : (now - g_last_log_tick) / 1000.0;
        const double fps = (dt > 0.0) ? static_cast<double>(g_frame_counter - g_last_log_frame) / dt : 0.0;
        g_last_log_tick = now;
        g_last_log_frame = g_frame_counter;
        Log::Line("[vr] frame=%llu fps=%.1f mode=%s bb=%ux%u ipd_sc=%.2f fov_mul=%.2f seat=(%.2f,%.2f) steer=%.2f thr=%.2f",
                  static_cast<unsigned long long>(g_frame_counter), fps,
                  use_dual ? "dual" : (eye == 0 ? "afr-L" : "afr-R"),
                  g_xr.BackbufferWidth(), g_xr.BackbufferHeight(),
                  g_cfg.ipd_scale, g_cfg.fov_multiplier,
                  g_cfg.seat_offset_forward, g_cfg.seat_offset_up,
                  g_input.LastSteerX(), g_input.LastThrottle());
    }
}

void UpdateAutoQualityAndSpeed() {
    const ULONGLONG now = GetTickCount64();
    if (g_has_bike_world) {
        if (!g_has_prev_bike_pos) {
            g_prev_bike_pos[0] = g_last_bike_world[3];
            g_prev_bike_pos[1] = g_last_bike_world[7];
            g_prev_bike_pos[2] = g_last_bike_world[11];
            g_prev_bike_pos_tick = now;
            g_has_prev_bike_pos = true;
        } else if (now > g_prev_bike_pos_tick && (now - g_prev_bike_pos_tick) >= 40) {
            const float dt = static_cast<float>(now - g_prev_bike_pos_tick) * 0.001f;
            const float dx = g_last_bike_world[3] - g_prev_bike_pos[0];
            const float dy = g_last_bike_world[7] - g_prev_bike_pos[1];
            const float dz = g_last_bike_world[11] - g_prev_bike_pos[2];
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (dist < 100.0f && dt > 0.001f) {
                const float spd = dist / dt;
                g_bike_speed_mps = g_bike_speed_mps * 0.85f + spd * 0.15f;
            } else {
                g_bike_speed_mps = 0.0f;
            }
            g_prev_bike_pos[0] = g_last_bike_world[3];
            g_prev_bike_pos[1] = g_last_bike_world[7];
            g_prev_bike_pos[2] = g_last_bike_world[11];
            g_prev_bike_pos_tick = now;
        }
    }

    if (!g_cfg.auto_quality || !g_vr_camera_enabled.load() || !g_xr.IsSessionRunning()) return;
    if (now - g_auto_quality_last_step < 1000) return;
    g_auto_quality_last_step = now;

    const double gpu_ms = g_xr.LastGpuGameMs();
    if (gpu_ms <= 0.5) return;
    const double target_hz = (g_cfg.target_refresh_hz >= 60)
        ? static_cast<double>(g_cfg.target_refresh_hz)
        : (g_xr.RuntimeRefreshHz() >= 60.0 ? g_xr.RuntimeRefreshHz() : 90.0);
    const double budget_ms = 1000.0 / target_hz;

    // AutoQuality only nudges a runtime-only RenderScale override (floor 0.85, ceiling g_cfg.render_scale),
    // applies at the next safe reset point (menu/cinema), never mutates g_cfg.render_scale (so it is never
    // persisted to TT3VR.ini), and never touches VRS/foveated rendering.
    const float cur_eff = EffectiveRenderScale();
    const float ceil_scale = std::clamp(g_cfg.render_scale, 0.85f, 1.30f);
    if (gpu_ms > budget_ms * 0.90) {
        ++g_auto_over_budget_ticks;
        g_auto_under_budget_ticks = 0;
        if (g_auto_over_budget_ticks >= 6 && cur_eff > 0.855f && (now - g_auto_scale_last_step) > 20000) {
            g_auto_render_scale_override = std::max(0.85f, std::round((cur_eff - 0.05f) * 20.0f) / 20.0f);
            g_vr_resize_triggered.store(false);
            g_pending_render_scale_change.store(true);
            g_auto_scale_last_step = now;
            g_auto_over_budget_ticks = 0;
            Log::Line("[auto-quality] Sustained over budget (gpu=%.2f ms > %.2f ms @ %.0f Hz) -> queued runtime RenderScale=%.2f (ini stays %.2f)",
                      gpu_ms, budget_ms * 0.90, target_hz, g_auto_render_scale_override, g_cfg.render_scale);
        }
    } else if (gpu_ms < budget_ms * 0.74) {
        ++g_auto_under_budget_ticks;
        g_auto_over_budget_ticks = 0;
        if (g_auto_under_budget_ticks >= 8 && cur_eff < ceil_scale - 0.005f && (now - g_auto_scale_last_step) > 20000) {
            g_auto_render_scale_override = std::min(ceil_scale, std::round((cur_eff + 0.05f) * 20.0f) / 20.0f);
            if (std::fabs(g_auto_render_scale_override - g_cfg.render_scale) < 0.005f) {
                g_auto_render_scale_override = 0.0f;
            }
            g_vr_resize_triggered.store(false);
            g_pending_render_scale_change.store(true);
            g_auto_scale_last_step = now;
            g_auto_under_budget_ticks = 0;
            Log::Line("[auto-quality] Sustained headroom (gpu=%.2f ms < %.2f ms @ %.0f Hz) -> queued runtime RenderScale=%.2f (ini stays %.2f)",
                      gpu_ms, budget_ms * 0.74, target_hz, EffectiveRenderScale(), g_cfg.render_scale);
        }
    } else {
        g_auto_over_budget_ticks = 0;
        g_auto_under_budget_ticks = 0;
    }
}

void __fastcall DeferredRenderLoopRenderDetour(void* render_loop, void* render_desc) {
    const int trace_n = g_xr.IsSessionRunning() ? g_trace_drl_n.fetch_add(1) : 99;
    if (trace_n < 5) {
        Log::Line("[trace] DeferredRenderLoop::Render#%d enter (stereo=%d vr_cam=%d dual_ready=%d)",
                  trace_n, g_cfg.stereo_mode, g_vr_camera_enabled.load() ? 1 : 0, g_dual_ready ? 1 : 0);
    }

    if (ResetBusy()) {
        g_dual_ready = false;
        g_dual_left_captured = false;
        g_orig_drl_render(render_loop, render_desc);
        return;
    }

    const bool do_dual = kAllowUnsafeMidFrameDual
                      && (g_cfg.stereo_mode == 1)
                      && !g_dual_session_disabled.load()
                      && g_vr_camera_enabled.load()
                      && g_xr.IsSessionRunning()
                      && g_dual_ready
                      && DualStereoSettled()
                      && (render_loop != nullptr)
                      && (render_desc != nullptr)
                      && (g_dual_view_ptr != 0)
                      && (g_active_swapchain != nullptr)
                      && (g_consecutive_scene_frames.load() >= (g_dual_ever_active ? 3 : 60));

    if (!do_dual) {
        t_in_drl_pass = true;
        t_current_eye = g_rendered_eye;
        g_orig_drl_render(render_loop, render_desc);
        const std::uint16_t passes = ReadRenderPassPoolCount();
        g_last_drl_pass_count.store(passes);
        const bool had_gbuf = g_gbuffer_seen_this_frame.exchange(false);
        if (had_gbuf && passes >= 30) {
            const int prev_n = g_consecutive_scene_frames.load();
            if (prev_n < 1000) g_consecutive_scene_frames.store(prev_n + 1);
        } else {
            g_consecutive_scene_frames.store(0);
        }
        t_in_drl_pass = false;
        if (trace_n < 5) {
            Log::Line("[trace] DeferredRenderLoop::Render#%d exit (single-pass, passes=%u gbuf=%d)",
                      trace_n, static_cast<unsigned>(passes), had_gbuf ? 1 : 0);
        }
        return;
    }

    g_dual_ready = false;

    LARGE_INTEGER qpf{}, t0{}, t1{}, t2{}, t3{};
    QueryPerformanceFrequency(&qpf);
    QueryPerformanceCounter(&t0);

    // Diagnostic: detect if the engine modified ViewContext between InitFromCamera and DeferredRenderLoop::Render
    // (e.g. a chase-camera dynamic FOV/offset overwrite that would leave Pass 0 on flat projection while Pass 1 used VR).
    {
        static bool s_logged_vc_drift = false;
        if (!s_logged_vc_drift && g_dual_view_ptr) {
            float cur_p[16]{};
            float cur_eye[3]{};
            if (SafeRead(g_dual_view_ptr + g_offsets.view_transform + g_offsets.transform_projection, cur_p)
                && SafeRead(g_dual_view_ptr + g_offsets.view_eye, cur_eye)) {
                const float dp = std::fabs(cur_p[0] - g_dual_eye0_proj_check[0])
                               + std::fabs(cur_p[2] - g_dual_eye0_proj_check[1])
                               + std::fabs(cur_p[5] - g_dual_eye0_proj_check[2])
                               + std::fabs(cur_p[6] - g_dual_eye0_proj_check[3]);
                const float de = std::fabs(cur_eye[0] - g_dual_eye0_pos_check[0])
                               + std::fabs(cur_eye[1] - g_dual_eye0_pos_check[1])
                               + std::fabs(cur_eye[2] - g_dual_eye0_pos_check[2]);
                if (dp > 0.005f || de > 0.005f) {
                    s_logged_vc_drift = true;
                    Log::Line("[stereo-diag] WARNING: ViewContext modified before Pass 0 (tp=%d dp=%.4f de=%.4f curP=(%.4f,%.4f,%.4f,%.4f) expP=(%.4f,%.4f,%.4f,%.4f)) -> re-applying Eye 0",
                              g_dual_is_third_person ? 1 : 0, dp, de,
                              cur_p[0], cur_p[2], cur_p[5], cur_p[6],
                              g_dual_eye0_proj_check[0], g_dual_eye0_proj_check[1],
                              g_dual_eye0_proj_check[2], g_dual_eye0_proj_check[3]);
                }
            }
        }
    }

    // Pass 0: Always re-apply Eye 0 to ViewContext AND sync the camera node transform symmetrically
    // with Pass 1 so passes reading ViewContext+0x450 (camera->node) also see exact Eye 0 pose.
    float saved_cam_node[12]{};
    const bool has_saved_cam_node = g_dual_cam_addr && ReadCameraWorldTransform(g_dual_cam_addr, saved_cam_node);
    float eye0_world[12]{};
    ApplyEyeToViewContext(g_dual_view_ptr, g_dual_clean_cam, g_dual_orig_proj, g_dual_views, 0, g_dual_is_third_person, eye0_world);
    if (has_saved_cam_node) WriteCameraWorldTransform(g_dual_cam_addr, eye0_world);

    t_in_drl_pass = true;
    t_current_eye = 0;
    g_orig_drl_render(render_loop, render_desc);
    const std::uint16_t pool_before_flush = ReadRenderPassPoolCount();
    g_last_drl_pass_count.store(pool_before_flush);
    const bool had_gbuf_eye0 = g_gbuffer_seen_this_frame.exchange(false);
    if (!had_gbuf_eye0 || pool_before_flush < 30) {
        // Video / transition / non-scene frame: skip Pass 1 and stay single-pass (AFR) for this frame.
        if (has_saved_cam_node) WriteCameraWorldTransform(g_dual_cam_addr, saved_cam_node);
        g_consecutive_scene_frames.store(0);
        g_dual_left_captured = false;
        t_in_drl_pass = false;
        return;
    }

    // Flush Pass 0 ONCE at the clean post-DeferredRenderLoop boundary: joins worker threads,
    // executes Eye 0 onto the backbuffer, and resets the 512-slot RenderPass pool to 0.
    FlushPlayAllRenderLayer();
    // Eye 0 has been executed; restore the game's own camera node now so the chase camera's
    // follow/smoothing logic never reads an eye-offset position (third-person doubling).
    if (has_saved_cam_node) WriteCameraWorldTransform(g_dual_cam_addr, saved_cam_node);
    const std::uint16_t pool_after_flush = ReadRenderPassPoolCount();

    QueryPerformanceCounter(&t1);

    // Capture Left Eye backbuffer while holding PlayAll's VideoDeviceDX11 immediate-context lock
    // so CopyResource is fully serialized against engine/driver threads.
    bool captured = false;
    if (pool_after_flush < 256) {
        void* vdev = g_get_video_device ? g_get_video_device() : nullptr;
        const bool locked = (vdev != nullptr && g_dx11_lock_context != nullptr && g_dx11_unlock_context != nullptr);
        if (locked) g_dx11_lock_context(vdev);
        g_xr.MarkDualEye0GpuEnd();
        ID3D11Texture2D* bb = nullptr;
        if (SUCCEEDED(g_active_swapchain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&bb))) && bb) {
            captured = g_xr.CaptureLeftEye(bb);
            bb->Release();
        }
        if (locked) g_dx11_unlock_context(vdev);
    }

    if (!captured) {
        ++g_dual_consecutive_failures;
        static ULONGLONG s_last_pool_warn_tick = 0;
        const ULONGLONG now = GetTickCount64();
        if (now - s_last_pool_warn_tick >= 2000 || g_dual_consecutive_failures >= kDualMaxConsecutiveFailures) {
            s_last_pool_warn_tick = now;
            Log::Line("[vr] WARNING: Dual Pass 0 fallback to AFR (failures=%d/%d, pool=%u->%u / 512)",
                      g_dual_consecutive_failures, kDualMaxConsecutiveFailures,
                      static_cast<unsigned>(pool_before_flush), static_cast<unsigned>(pool_after_flush));
        }
        if (g_dual_consecutive_failures >= kDualMaxConsecutiveFailures) {
            g_dual_session_disabled.store(true);
            Log::Line("[vr] Dual stereo disabled for this session after %d consecutive fallbacks -> permanently using AFR",
                      g_dual_consecutive_failures);
        }
        if (has_saved_cam_node) WriteCameraWorldTransform(g_dual_cam_addr, saved_cam_node);
        g_dual_left_captured = false;
    } else {
        g_dual_consecutive_failures = 0;
        // Reconfigure ViewContext[0] AND camera node in-place for Right Eye (Eye 1) using the SAME frame's pose
        float eye1_world[12]{};
        ApplyEyeToViewContext(g_dual_view_ptr, g_dual_clean_cam, g_dual_orig_proj, g_dual_views, 1, g_dual_is_third_person, eye1_world);
        if (has_saved_cam_node) WriteCameraWorldTransform(g_dual_cam_addr, eye1_world);

        QueryPerformanceCounter(&t2);
        // Pass 1: Render Right Eye into backbuffer (pool starts clean at 0/512; engine flushes normally at EndFrame)
        t_current_eye = 1;
        g_orig_drl_render(render_loop, render_desc);
        if (has_saved_cam_node) WriteCameraWorldTransform(g_dual_cam_addr, saved_cam_node);
        if (g_dual_is_third_person) {
            static ULONGLONG s_last_3p = 0;
            const ULONGLONG now3 = GetTickCount64();
            if (now3 - s_last_3p >= 1000) {
                s_last_3p = now3;
                float node_now[12]{};
                const bool node_ok = g_dual_cam_addr && ReadCameraWorldTransform(g_dual_cam_addr, node_now);
                float view_eye[3]{};
                SafeRead(g_dual_view_ptr + g_offsets.view_eye, view_eye);
                float vp[16]{};
                SafeRead(g_dual_view_ptr + g_offsets.view_transform + g_offsets.transform_projection, vp);
                const float dn = node_ok ? std::sqrt((node_now[3]-saved_cam_node[3])*(node_now[3]-saved_cam_node[3]) + (node_now[7]-saved_cam_node[7])*(node_now[7]-saved_cam_node[7]) + (node_now[11]-saved_cam_node[11])*(node_now[11]-saved_cam_node[11])) : -1.0f;
                const float sep = std::sqrt((eye1_world[3]-eye0_world[3])*(eye1_world[3]-eye0_world[3]) + (eye1_world[7]-eye0_world[7])*(eye1_world[7]-eye0_world[7]) + (eye1_world[11]-eye0_world[11])*(eye1_world[11]-eye0_world[11]));
                const float dview = std::sqrt((view_eye[0]-eye1_world[3])*(view_eye[0]-eye1_world[3]) + (view_eye[1]-eye1_world[7])*(view_eye[1]-eye1_world[7]) + (view_eye[2]-eye1_world[11])*(view_eye[2]-eye1_world[11]));
                Log::Line("[stereo3p] dual=1 node_restored=%d node_vs_original=%.4fm eye_sep=%.4fm view_eye_vs_eye1=%.4fm projR=(%.4f,%.4f,%.4f,%.4f,p14=%.2f,p15=%.2f) ipd_scale=%.2f world_scale=%.2f chase_ipd=0.65",
                          has_saved_cam_node ? 1 : 0, dn, sep, dview, vp[0], vp[2], vp[5], vp[6], vp[14], vp[15], g_cfg.ipd_scale, g_cfg.world_scale);
            }
        }
        const std::uint16_t pool_after_eye1 = ReadRenderPassPoolCount();
        g_gbuffer_seen_this_frame.store(false);
        QueryPerformanceCounter(&t3);

        const double to_ms = 1000.0 / static_cast<double>(qpf.QuadPart);
        g_xr.RecordDualCpuTimings(static_cast<double>(t1.QuadPart - t0.QuadPart) * to_ms,
                                  static_cast<double>(t3.QuadPart - t2.QuadPart) * to_ms);
        g_dual_left_captured = true;
        g_dual_ever_active = true;

        if (!g_logged_dual_active) {
            g_logged_dual_active = true;
            Log::Line("[vr] Same-frame dual-eye stereo ACTIVE (safe post-Pass0 flush + LockContext; pass pool: eye0=%u -> flushed=%u -> eye1=%u / 512)",
                      static_cast<unsigned>(pool_before_flush),
                      static_cast<unsigned>(pool_after_flush),
                      static_cast<unsigned>(pool_after_eye1));
        }
    }
    t_in_drl_pass = false;
}

struct RiderArmsHideState {
    bool disabled = false;
    bool arms_hidden = false;
    std::uintptr_t rider = 0;
    std::uintptr_t arms_node = 0;
    uint16_t saved_arms_flags[2] = {0, 0};
    bool extra_hidden = false;
    std::uintptr_t extra_node = 0;
    uint16_t saved_extra_flags[2] = {0, 0};
    int last_logged_mode = -1;
    std::uintptr_t last_logged_node = 0;
    bool last_logged_helmet = false;
};
RiderArmsHideState g_rider_arms_hide;
std::atomic<ULONGLONG> g_last_in_helmet_tick{0};

// Identify local Player 0's rider in HelmetPlacement (0x5A3B30).
// HelmetPlacement runs for every rider in the race (player + AI / split-screen).
// Only Player 0's bike (rider+0x38) has a non-null camera manager (bike+0xA60) and view index 0 (bike+0x784).
bool IsLocalPlayerRider(std::uintptr_t rider) {
    constexpr std::uintptr_t kRiderBikeOff = 0x38u;
    constexpr std::uintptr_t kBikeViewIdxOff = 0x784u;
    constexpr std::uintptr_t kBikeCamMgrOff = 0xA60u;
    if (rider < 0x10000u) return false;
    std::uintptr_t bike = 0;
    if (!SafeRead(rider + kRiderBikeOff, bike) || bike < 0x10000u) return false;
    std::uintptr_t cam_mgr = 0;
    if (!SafeRead(bike + kBikeCamMgrOff, cam_mgr) || cam_mgr < 0x10000u) return false;
    uint16_t view_idx = 0xFFFFu;
    if (!SafeRead(bike + kBikeViewIdxOff, view_idx)) return false;
    return view_idx == 0;
}

void UpdateRiderArmsVisibility(std::uintptr_t rider) {
    constexpr std::uintptr_t kRiderArmsOnlyOff = 0x1000u;
    constexpr std::uintptr_t kRiderArmsExtraOff = 0x0FF8u;
    constexpr std::uintptr_t kRiderSavedFlagsOff = 0x1018u;
    constexpr std::uintptr_t kRiderNotHelmetViewOff = 0x116Bu;
    constexpr std::uintptr_t kNodeFlags0Off = 0x74u;
    constexpr std::uintptr_t kNodeFlags1Off = 0x76u;
    constexpr uint16_t kHideMask = 0x0010u | 0x0200u;
    constexpr uint16_t kVisibleBit = 0x0010u;

    if (g_rider_arms_hide.disabled || !IsLocalPlayerRider(rider)) return;

    auto disable_feature = [](const char* reason) {
        g_rider_arms_hide.disabled = true;
        g_rider_arms_hide.arms_hidden = false;
        g_rider_arms_hide.extra_hidden = false;
        Log::Line("[arms] Rider arms_only visibility control disabled (%s)", reason);
    };

    uint8_t not_in_helmet = 1;
    if (!SafeRead(rider + kRiderNotHelmetViewOff, not_in_helmet)) {
        disable_feature("SafeRead rider+0x116B failed");
        return;
    }
    const bool in_helmet_view = (not_in_helmet == 0);
    const ULONGLONG now_tick = GetTickCount64();
    if (in_helmet_view) {
        g_last_in_helmet_tick.store(now_tick);
        g_in_helmet_view.store(true);
        std::uintptr_t local_bike = 0;
        if (SafeRead(rider + 0x38u, local_bike) && local_bike != 0) {
            g_local_player_bike.store(local_bike);
        }
    } else if (now_tick - g_last_in_helmet_tick.load() > 150) {
        // Only clear g_in_helmet_view if no local rider reported in_helmet_view within 150 ms.
        // Prevents a second GPVehicleShaders instance (e.g. ghost/opponent bike) from clobbering it every frame.
        g_in_helmet_view.store(false);
    }

    // If another rider instance already owns the active hide state, ignore other riders completely.
    if ((g_rider_arms_hide.arms_hidden || g_rider_arms_hide.extra_hidden)
        && g_rider_arms_hide.rider != 0 && rider != g_rider_arms_hide.rider) {
        return;
    }

    std::uintptr_t arms_node = 0;
    if (!SafeRead(rider + kRiderArmsOnlyOff, arms_node)) {
        disable_feature("SafeRead rider+0x1000 failed");
        return;
    }
    uint16_t rider_saved_flags = 0;
    SafeRead(rider + kRiderSavedFlagsOff, rider_saved_flags);

    // ArmMode=ingame (1, default): keep the game's real motorcyclist arms_only mesh visible in first-person.
    // ArmMode=generated (0, fallback): hide arms_only in first-person so VrHandsRenderer replaces it.
    // Simple VR boxes removed: always keep the game's real rider arms_only mesh visible.
    const bool want_hide = false;

    if (in_helmet_view && (g_rider_arms_hide.last_logged_mode != g_cfg.arm_mode
                           || g_rider_arms_hide.last_logged_node != arms_node
                           || !g_rider_arms_hide.last_logged_helmet)) {
        uint16_t cur_f0 = 0;
        if (arms_node >= 0x10000u) SafeRead(arms_node + kNodeFlags0Off, cur_f0);
        g_rider_arms_hide.last_logged_mode = g_cfg.arm_mode;
        g_rider_arms_hide.last_logged_node = arms_node;
        g_rider_arms_hide.last_logged_helmet = true;
        Log::Line("[arms] Active state: ArmMode=%s VrHandsRenderer=%s in_helmet=1 rider=%p arms_only=%p flags=0x%04X saved=0x%04X",
                  g_cfg.arm_mode == 2 ? "ingame_tracked" : "ingame",
                  "OFF",
                  reinterpret_cast<void*>(rider),
                  reinterpret_cast<void*>(arms_node),
                  cur_f0, rider_saved_flags);
    }

    if (!want_hide && !g_rider_arms_hide.arms_hidden && !g_rider_arms_hide.extra_hidden) {
        // Active guard in In-Game Rider mode: if first-person arms_only somehow lost its visible bit, restore it.
        if (in_helmet_view && arms_node >= 0x10000u) {
            uint16_t f0 = 0;
            if (SafeRead(arms_node + kNodeFlags0Off, f0) && (f0 & kVisibleBit) == 0) {
                const uint16_t rf0 = (rider_saved_flags & kVisibleBit)
                    ? rider_saved_flags
                    : static_cast<uint16_t>(f0 | kVisibleBit);
                if (SafeWrite(arms_node + kNodeFlags0Off, rf0)) {
                    Log::Line("[arms] Ensured in-game rider arms_only visible node=%p (flags 0x%04X -> 0x%04X)",
                              reinterpret_cast<void*>(arms_node), f0, rf0);
                }
            }
        }
        return;
    }

    if (want_hide) {
        if (arms_node >= 0x10000u) {
            uint16_t f0 = 0, f1 = 0;
            if (!SafeRead(arms_node + kNodeFlags0Off, f0) || !SafeRead(arms_node + kNodeFlags1Off, f1)) {
                disable_feature("SafeRead arms_only flags failed");
                return;
            }
            const uint16_t nf0 = static_cast<uint16_t>(f0 & ~kHideMask);
            const uint16_t nf1 = static_cast<uint16_t>(f1 & ~kHideMask);
            if (!g_rider_arms_hide.arms_hidden || g_rider_arms_hide.arms_node != arms_node) {
                g_rider_arms_hide.rider = rider;
                g_rider_arms_hide.arms_node = arms_node;
                g_rider_arms_hide.saved_arms_flags[0] = (f0 != 0) ? f0 : rider_saved_flags;
                g_rider_arms_hide.saved_arms_flags[1] = (f1 != 0) ? f1 : rider_saved_flags;
                g_rider_arms_hide.arms_hidden = true;
                Log::Line("[arms] Hiding game rider arms_only node=%p in helmet view (flags 0x%04X/0x%04X -> 0x%04X/0x%04X, saved=0x%04X)",
                          reinterpret_cast<void*>(arms_node), f0, f1, nf0, nf1, rider_saved_flags);
            }
            if (nf0 != f0 && !SafeWrite(arms_node + kNodeFlags0Off, nf0)) {
                disable_feature("SafeWrite arms_only+0x74 failed");
                return;
            }
            if (nf1 != f1 && !SafeWrite(arms_node + kNodeFlags1Off, nf1)) {
                disable_feature("SafeWrite arms_only+0x76 failed");
                return;
            }
        }
        if (g_cfg.hide_rider_arms_extra) {
            std::uintptr_t extra_node = 0;
            if (SafeRead(rider + kRiderArmsExtraOff, extra_node) && extra_node >= 0x10000u) {
                uint16_t ef0 = 0, ef1 = 0;
                if (SafeRead(extra_node + kNodeFlags0Off, ef0) && SafeRead(extra_node + kNodeFlags1Off, ef1)) {
                    const uint16_t nef0 = static_cast<uint16_t>(ef0 & ~kHideMask);
                    const uint16_t nef1 = static_cast<uint16_t>(ef1 & ~kHideMask);
                    if (!g_rider_arms_hide.extra_hidden || g_rider_arms_hide.extra_node != extra_node) {
                        g_rider_arms_hide.extra_node = extra_node;
                        g_rider_arms_hide.saved_extra_flags[0] = (ef0 != 0) ? ef0 : rider_saved_flags;
                        g_rider_arms_hide.saved_extra_flags[1] = (ef1 != 0) ? ef1 : rider_saved_flags;
                        g_rider_arms_hide.extra_hidden = true;
                        Log::Line("[arms] Hiding extra rider mesh node=%p (HideRiderArmsExtra=1, flags 0x%04X/0x%04X -> 0x%04X/0x%04X)",
                                  reinterpret_cast<void*>(extra_node), ef0, ef1, nef0, nef1);
                    }
                    if (nef0 != ef0) SafeWrite(extra_node + kNodeFlags0Off, nef0);
                    if (nef1 != ef1) SafeWrite(extra_node + kNodeFlags1Off, nef1);
                }
            }
        }
    } else {
        if (g_rider_arms_hide.arms_hidden) {
            if (in_helmet_view && arms_node >= 0x10000u && arms_node == g_rider_arms_hide.arms_node) {
                const uint16_t rf0 = (rider_saved_flags != 0) ? rider_saved_flags : g_rider_arms_hide.saved_arms_flags[0];
                const uint16_t rf1 = (rider_saved_flags != 0) ? rider_saved_flags : g_rider_arms_hide.saved_arms_flags[1];
                if (SafeWrite(arms_node + kNodeFlags0Off, rf0) && SafeWrite(arms_node + kNodeFlags1Off, rf1)) {
                    Log::Line("[arms] Restored game rider arms_only node=%p (flags -> 0x%04X/0x%04X)",
                              reinterpret_cast<void*>(arms_node), rf0, rf1);
                }
            } else {
                Log::Line("[arms] Released game rider arms_only hide state (in_helmet=%d)", in_helmet_view ? 1 : 0);
            }
            g_rider_arms_hide.arms_hidden = false;
            g_rider_arms_hide.arms_node = 0;
            if (!g_rider_arms_hide.extra_hidden) g_rider_arms_hide.rider = 0;
        }
        if (g_rider_arms_hide.extra_hidden) {
            std::uintptr_t extra_node = 0;
            if (SafeRead(rider + kRiderArmsExtraOff, extra_node) && extra_node >= 0x10000u
                && extra_node == g_rider_arms_hide.extra_node) {
                const uint16_t rf0 = (rider_saved_flags != 0) ? rider_saved_flags : g_rider_arms_hide.saved_extra_flags[0];
                const uint16_t rf1 = (rider_saved_flags != 0) ? rider_saved_flags : g_rider_arms_hide.saved_extra_flags[1];
                SafeWrite(extra_node + kNodeFlags0Off, rf0);
                SafeWrite(extra_node + kNodeFlags1Off, rf1);
                Log::Line("[arms] Restored extra rider mesh node=%p (flags -> 0x%04X/0x%04X)",
                          reinterpret_cast<void*>(extra_node), rf0, rf1);
            }
            g_rider_arms_hide.extra_hidden = false;
            g_rider_arms_hide.extra_node = 0;
            if (!g_rider_arms_hide.arms_hidden) g_rider_arms_hide.rider = 0;
        }
    }
}


// Native rider arm IK tracking (ArmMode=ingame_tracked):
// Hooks PlayAll's IKHand::UpdateTarget (RVA 0x002BB1F0) for Player 0's active rider only.
// Lets the engine compute its native handlebar grip target in rider model space, then
// smoothly blends between that exact 3D bar pose (when gripping) and the Quest 3 Touch
// controller pose (when released), feeding PlayAll's own 2-bone solver on the real arms_only skeleton.
struct NativeIkArmState {
    float free_blend[2] = {0.0f, 0.0f};      // 0.0 = on game's animated handlebar, 1.0 = following Touch
    bool held[2] = {true, true};             // start gripping bars until user releases
    bool grip_down[2] = {false, false};
    bool ready_armed[2] = {true, true};
    ULONGLONG grip_edge_tick[2] = {0, 0};
    ULONGLONG last_update_tick[2] = {0, 0};

    // Fixed canonical bone-axis basis B^T[hand] (3x3 row-major) mapping OpenXR Touch grip orientation
    // directly to the rider's Hand bone local axes: R_bone_local = R_ctrl_local * B^T[hand].
    // Derived once per hand as an exact signed orthogonal axis permutation (det = +1).
    float basis_bt[2][9] = {
        {1,0,0, 0,1,0, 0,0,1},
        {1,0,0, 0,1,0, 0,0,1},
    };
    bool has_ctrl_rest[2] = {false, false};
    bool rest_from_calib[2] = {false, false};
    Quat ctrl_rest_q[2] = {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f}};

    // Exact per-hand bone-axis convention derived directly from PlayAll's live bar_local matrix
    // (eliminates hardcoded right-hand sign/mirroring guesses that caused +/-180 deg wrist twist spasms).
    bool has_bone_axes[2] = {false, false};
    int bone_i_fwd[2] = {0, 0};
    float bone_s_fwd[2] = {1.0f, -1.0f};
    int bone_i_up[2] = {2, 2};
    float bone_s_up[2] = {1.0f, 1.0f};
    int bone_i_side[2] = {1, 1};
    float bone_det_sign[2] = {1.0f, 1.0f};
    float bone_r_n[2][9] = {
        {1,0,0, 0,1,0, 0,0,1},
        {1,0,0, 0,1,0, 0,0,1},
    };
    // Temporal smoothing & hemisphere continuity for free-hand pose (prevents jitter/double-cover flips).
    bool has_smooth_free[2] = {false, false};
    Quat smooth_out_q[2] = {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f}};
    Vec3 smooth_out_p[2]{};

    // High-res per-second free-hand jitter telemetry (L vs R comparison).
    int free_log_count[2] = {0, 0};
    ULONGLONG last_free_log_tick[2] = {0, 0};
    int free_calls_sec[2] = {0, 0};
    std::uintptr_t last_self_addr[2] = {0, 0};
    int distinct_self_sec[2] = {0, 0};
    bool has_prev_diag[2] = {false, false};
    Quat prev_ctrl_q[2] = {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f}};
    Quat prev_bar_q[2]  = {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f}};
    Quat prev_out_q[2]  = {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f}};
    Vec3 prev_out_p[2]{};
    float max_ctrl_step_deg[2] = {0.0f, 0.0f};
    float max_bar_step_deg[2]  = {0.0f, 0.0f};
    float max_out_step_deg[2]  = {0.0f, 0.0f};
    float max_pos_step_mm[2]   = {0.0f, 0.0f};

    // Latest tracked hand frame in rider model space (used by finger IK objects IKLeftIndex..IKRightPinky).
    Vec3 hand_wrist_pos[2]{};
    Vec3 hand_bar_wrist_pos[2]{};
    float hand_bar_to_out_r[2][9] = {
        {1,0,0, 0,1,0, 0,0,1},
        {1,0,0, 0,1,0, 0,0,1},
    };
    Vec3 hand_anat_fwd[2]{};
    Vec3 hand_anat_up[2]{};
    Vec3 hand_x_ctrl[2]{};
    Vec3 hand_y_ctrl[2]{};
    Vec3 hand_z_ctrl[2]{};

    // Live right-hand bar finger tips & throttle grip pivot (rider-local space) for wrapped twist throttle.
    Vec3 right_bar_tip[4]{};
    bool right_bar_tip_valid[4] = {false, false, false, false};
    Vec3 right_twist_pivot{};
    float right_twist_rot[9] = {1,0,0, 0,1,0, 0,0,1};
    bool right_twist_active = false;
    float hand_grip[2] = {0.0f, 0.0f};
    float hand_trigger[2] = {0.0f, 0.0f};
    bool hand_thumb_touch[2] = {true, true};
    bool hand_index_touch[2] = {true, true};
    float thumb_lift[2] = {0.0f, 0.0f};       // 0 = touching controller (curled down), 1 = lifted (thumbs-up)
    float index_curl[2] = {0.28f, 0.28f};     // 0 = extended point, 0.28 = resting on trigger, 1 = full pull
    bool hand_pose_ready[2] = {false, false};

    // Latest tracked hand world pose & bone rotation for IKSolve2BonesDetour (wrist 3-DOF check + direct thumb bones).
    Vec3 hand_world_pos[2]{};
    Vec3 hand_world_x[2]{};
    Vec3 hand_world_y[2]{};
    Vec3 hand_world_z[2]{};
    float hand_bone_world_r[2][9]{};
    bool hand_world_valid[2] = {false, false};

    bool logged_active[2] = {false, false};
    bool logged_finger = false;
    bool logged_solve[2] = {false, false};
    bool logged_thumb[2] = {false, false};

    // Optional right-hand twist throttle (active only when ArmMode=ingame_tracked & HandlebarTwistThrottle=1).
    bool twist_has_neutral = false;
    Quat twist_neutral_q{0.0f, 0.0f, 0.0f, 1.0f};
    float right_twist_rad = 0.0f;
    bool right_twist_visible = false;  // true only while twist is outside the 4 deg deadzone
    ULONGLONG last_twist_log_tick = 0;
    Vec3 right_bar_world_pos{};
    Vec3 right_bar_axis_world{1.0f, 0.0f, 0.0f};
    bool right_bar_world_valid = false;
    bool logged_twist = false;
    bool logged_reach[2] = {false, false};
};
NativeIkArmState g_ik_arms{};
bool g_arm_calib_auto_prompted = false;

bool ReadPlayAllShortString(std::uintptr_t str_addr, char out_buf[32], size_t& out_len) {
    out_len = 0;
    out_buf[0] = '\0';
    size_t len = 0, cap = 0;
    if (!SafeRead(str_addr + 0x10u, len) || !SafeRead(str_addr + 0x18u, cap)) return false;
    if (len == 0 || len >= 31 || cap < len || cap > 4096) return false;
    std::uintptr_t data_ptr = str_addr;
    if (cap > 15u) {
        if (!SafeRead(str_addr, data_ptr) || data_ptr < 0x10000u) return false;
    }
    for (size_t i = 0; i < len; ++i) {
        char ch = 0;
        if (!SafeRead(data_ptr + i, ch)) return false;
        out_buf[i] = ch;
    }
    out_buf[len] = '\0';
    out_len = len;
    return true;
}

void __fastcall IKHandUpdateTargetDetour(void* self, const float* rider_inv_world) {
    g_orig_ik_hand_update_target(self, rider_inv_world);

    if (g_cfg.arm_mode != 2) return;
    if (!self || !rider_inv_world) return;
    if (!g_vr_camera_enabled.load() || g_is_third_person_cam.load() || !g_in_helmet_view.load()) return;
    if (!g_xr.IsSessionRunning()) return;

    const auto self_addr = reinterpret_cast<std::uintptr_t>(self);

    const std::uintptr_t local_bike = g_local_player_bike.load();
    if (local_bike == 0) return;
    std::uintptr_t ik_bike = 0;
    if (!SafeRead(self_addr + 0x48u, ik_bike) || ik_bike != local_bike) return;

    char name[32]{};
    size_t name_len = 0;
    if (!ReadPlayAllShortString(self_addr + 0x08u, name, name_len)) return;

    int hand = -1;
    int finger_idx = -1;  // 0=Index, 1=Middle, 2=Ring, 3=Pinky
    if (std::strcmp(name, "IKLeftHand") == 0) {
        hand = 0;
    } else if (std::strcmp(name, "IKRightHand") == 0) {
        hand = 1;
    } else if (std::strcmp(name, "IKLeftIndex") == 0)   { hand = 0; finger_idx = 0; }
      else if (std::strcmp(name, "IKLeftMiddle") == 0)  { hand = 0; finger_idx = 1; }
      else if (std::strcmp(name, "IKLeftRing") == 0)    { hand = 0; finger_idx = 2; }
      else if (std::strcmp(name, "IKLeftPinky") == 0)   { hand = 0; finger_idx = 3; }
      else if (std::strcmp(name, "IKRightIndex") == 0)  { hand = 1; finger_idx = 0; }
      else if (std::strcmp(name, "IKRightMiddle") == 0) { hand = 1; finger_idx = 1; }
      else if (std::strcmp(name, "IKRightRing") == 0)   { hand = 1; finger_idx = 2; }
      else if (std::strcmp(name, "IKRightPinky") == 0)  { hand = 1; finger_idx = 3; }
      else {
        return;
    }

    // Finger IK objects:
    //  - While held on bar (blend <= 0.001): record right grip finger tips for exact grip-axis twist,
    //    and rotate right fingers around the grip tube center during twist throttle so they stay wrapped.
    //  - While free (blend > 0.001): use the game's own anatomical bar_tip baseline rotated rigidly
    //    with the tracked hand bone, then uncurl smoothly along the hand's true anatomical fwd/up plane
    //    so all 4 fingers stay naturally aligned with consistent rest curvature and zero odd splay.
    if (finger_idx >= 0) {
        float bar_tip_x = 0.0f, bar_tip_y = 0.0f, bar_tip_z = 0.0f, orig_w = 0.0f;
        if (!SafeRead(self_addr + 0x80u + 3u * 4u, bar_tip_x)
            || !SafeRead(self_addr + 0x80u + 7u * 4u, bar_tip_y)
            || !SafeRead(self_addr + 0x80u + 11u * 4u, bar_tip_z)
            || !SafeRead(self_addr + 0xB0u, orig_w)) {
            return;
        }
        if (!std::isfinite(bar_tip_x) || !std::isfinite(bar_tip_y) || !std::isfinite(bar_tip_z)) return;

        const float blend = std::clamp(g_ik_arms.free_blend[hand], 0.0f, 1.0f);
        if (blend <= 0.001f) {
            // While gripping the bar, leave PlayAll's native finger IK targets untouched on BOTH hands
            // so the right fingers stay wrapped around the grip identically to the left with zero spasm.
            return;
        }
        if (!g_ik_arms.hand_pose_ready[hand]) return;

        const float grip = std::clamp(g_ik_arms.hand_grip[hand], 0.0f, 1.0f);
        const float trig = std::clamp(g_ik_arms.hand_trigger[hand], 0.0f, 1.0f);
        // Consistent rest pose across all 4 fingers (0.0 = natural relaxed open hand, 1.0 = closed fist).
        // Index follows max(grip, trigger) so gripping closes all 4 fingers cleanly together in line,
        // and pulling trigger curls the index finger smoothly without misaligning rest pose.
        const float curl = (finger_idx == 0) ? std::max(grip, trig) : grip;
        const float open = 1.0f - curl;

        // Rotate the game's exact anatomical bar_tip offset from bar_wrist into the tracked hand's frame.
        const Vec3& bw = g_ik_arms.hand_bar_wrist_pos[hand];
        const float bx = bar_tip_x - bw.x;
        const float by = bar_tip_y - bw.y;
        const float bz = bar_tip_z - bw.z;
        const float* rb2o = g_ik_arms.hand_bar_to_out_r[hand];
        const float cx = rb2o[0] * bx + rb2o[1] * by + rb2o[2] * bz;
        const float cy = rb2o[3] * bx + rb2o[4] * by + rb2o[5] * bz;
        const float cz = rb2o[6] * bx + rb2o[7] * by + rb2o[8] * bz;

        // Smooth anatomical uncurl arc along the hand bone's true forward & dorsal-up axes,
        // keeping the game's exact lateral knuckle spacing (zero odd splay or cross-plane drift).
        static constexpr float kExtFwd[4] = { 0.056f, 0.060f, 0.055f, 0.045f };
        static constexpr float kExtUp[4]  = { 0.036f, 0.038f, 0.035f, 0.030f };
        const float fwd_off = open * kExtFwd[finger_idx];
        const float up_off  = std::sin(open * 1.38f) * kExtUp[finger_idx];

        const Vec3& wp = g_ik_arms.hand_wrist_pos[hand];
        const Vec3& hf = g_ik_arms.hand_anat_fwd[hand];
        const Vec3& hu = g_ik_arms.hand_anat_up[hand];

        const float tx = wp.x + cx + hf.x * fwd_off + hu.x * up_off;
        const float ty = wp.y + cy + hf.y * fwd_off + hu.y * up_off;
        const float tz = wp.z + cz + hf.z * fwd_off + hu.z * up_off;

        const float out_x = bar_tip_x + (tx - bar_tip_x) * blend;
        const float out_y = bar_tip_y + (ty - bar_tip_y) * blend;
        const float out_z = bar_tip_z + (tz - bar_tip_z) * blend;
        const float out_w = std::clamp(orig_w + (1.0f - orig_w) * blend, 0.0f, 1.0f);

        SafeWrite(self_addr + 0x80u + 3u * 4u, out_x);
        SafeWrite(self_addr + 0x80u + 7u * 4u, out_y);
        SafeWrite(self_addr + 0x80u + 11u * 4u, out_z);
        SafeWrite(self_addr + 0xB0u, out_w);

        if (!g_ik_arms.logged_finger) {
            g_ik_arms.logged_finger = true;
            Log::Line("[ik_arms] Anatomical finger IK active (e.g. %s, curl=%.2f, grip=%.2f, trig=%.2f)", name, curl, grip, trig);
        }
        return;
    }

    float bar_local[12]{};
    for (int i = 0; i < 12; ++i) {
        if (!SafeRead(self_addr + 0x80u + static_cast<std::uintptr_t>(i) * 4u, bar_local[i])
            || !std::isfinite(bar_local[i])) {
            return;
        }
    }
    float r_inv[12]{};
    for (int i = 0; i < 12; ++i) {
        if (!SafeRead(reinterpret_cast<std::uintptr_t>(rider_inv_world) + static_cast<std::uintptr_t>(i) * 4u, r_inv[i])
            || !std::isfinite(r_inv[i])) {
            return;
        }
    }

    EyePoseState views[2]{};
    float clean_cam[12]{};
    bool has_clean = false;
    bool has_ref = false;
    Vec3 ref_pos{};
    Quat ref_inv_yaw{};
    XrControllerState ctrl{};
    VrInput::GrabState grab{};
    bool views_ok = false;
    {
        std::lock_guard<std::mutex> lk(g_pose_mutex);
        views_ok = g_xr.GetLatestViews(views);
        has_clean = g_has_clean_cam;
        if (has_clean) std::memcpy(clean_cam, g_last_clean_cam, sizeof(clean_cam));
        has_ref = g_has_reference;
        ref_pos = g_ref_pos;
        ref_inv_yaw = g_ref_inv_yaw;
        ctrl = g_latest_ctrl_for_ik;
        grab = g_latest_grab_for_ik;
    }
    if (!has_clean || !has_ref || !ctrl.active) return;

    const bool pose_valid = (hand == 0) ? ctrl.left_pose_valid : ctrl.right_pose_valid;
    if (!pose_valid) return;
    const XrPosef& cpose = (hand == 0) ? ctrl.left_grip_pose : ctrl.right_grip_pose;
    const float grip_val = (hand == 0) ? ctrl.left_grip : ctrl.right_grip;
    const float trig_val = (hand == 0) ? ctrl.left_trigger : ctrl.right_trigger;



    Vec3 head_mid = ref_pos;
    if (views_ok && views[0].valid && views[1].valid) {
        head_mid = {
            0.5f * (views[0].pose.position.x + views[1].pose.position.x),
            0.5f * (views[0].pose.position.y + views[1].pose.position.y),
            0.5f * (views[0].pose.position.z + views[1].pose.position.z),
        };
    }
    const Vec3 rot_head = QuatRotate(ref_inv_yaw, {
        head_mid.x - ref_pos.x,
        head_mid.y - ref_pos.y,
        head_mid.z - ref_pos.z,
    });
    const float eff_arm_scale = std::clamp(
        g_cfg.arm_length_scale * (g_cfg.arm_length_calibrated ? 1.0f : grab.arm_calib_scale),
        0.55f, 1.80f);
    const Vec3 hand_from_head = QuatRotate(ref_inv_yaw, {
        cpose.position.x - head_mid.x,
        cpose.position.y - head_mid.y,
        cpose.position.z - head_mid.z,
    });
    // Keep head translation scaled by WorldScale (matching InitFromCameraDetour),
    // but keep hand_from_head in true 1:1 PlayAll world metres scaled by eff_arm_scale
    // so low WorldScale values (e.g. 0.40) never crush arm reach into stubby arms!
    const Vec3 p_rel{
        rot_head.x * g_cfg.world_scale + hand_from_head.x * eff_arm_scale + g_cfg.seat_offset_right,
        rot_head.y * g_cfg.world_scale + hand_from_head.y * eff_arm_scale + g_cfg.seat_offset_up,
        rot_head.z * g_cfg.world_scale + hand_from_head.z * eff_arm_scale - g_cfg.seat_offset_forward,
    };
    if (!g_ik_arms.logged_reach[hand]) {
        g_ik_arms.logged_reach[hand] = true;
        Log::Line("[ik_arms] %s reach mapping: eff_arm_scale=%.2f (ArmLengthScale=%.2f, WorldScale=%.2f unapplied to reach)",
                  name, eff_arm_scale, g_cfg.arm_length_scale, g_cfg.world_scale);
    }
    const Quat q_raw{cpose.orientation.x, cpose.orientation.y, cpose.orientation.z, cpose.orientation.w};
    const Quat q_ctrl_cam = QuatNormalize(QuatMul(ref_inv_yaw, q_raw));
    Quat q_rel = q_ctrl_cam;
    if (!g_ik_arms.has_ctrl_rest[hand]) {
        g_ik_arms.ctrl_rest_q[hand] = q_ctrl_cam;
        g_ik_arms.has_ctrl_rest[hand] = true;
        Log::Line("[ik_arms] Captured %s initial fallback rest orientation: q=(%.3f,%.3f,%.3f,%.3f)",
                  hand == 0 ? "L" : "R", q_ctrl_cam.x, q_ctrl_cam.y, q_ctrl_cam.z, q_ctrl_cam.w);
    }

    float ctrl_world[12]{};
    ComposeCameraPose(clean_cam, q_rel, p_rel, ctrl_world);

    float ctrl_local[12]{};
    MulMatrix34(r_inv, ctrl_world, ctrl_local);
    for (int i = 0; i < 12; ++i) {
        if (!std::isfinite(ctrl_local[i])) return;
    }

    const Vec3 x_ctrl{ctrl_local[0], ctrl_local[4], ctrl_local[8]};
    const Vec3 y_ctrl{ctrl_local[1], ctrl_local[5], ctrl_local[9]};
    const Vec3 z_ctrl{ctrl_local[2], ctrl_local[6], ctrl_local[10]};

    constexpr float kPalmToWristM = 0.075f;
    const Vec3 bar_pos{bar_local[3], bar_local[7], bar_local[11]};
    Vec3 ctrl_wrist_pos{
        ctrl_local[3]  + z_ctrl.x * kPalmToWristM,
        ctrl_local[7]  + z_ctrl.y * kPalmToWristM,
        ctrl_local[11] + z_ctrl.z * kPalmToWristM,
    };

    const float dx = ctrl_wrist_pos.x - bar_pos.x;
    const float dy = ctrl_wrist_pos.y - bar_pos.y;
    const float dz = ctrl_wrist_pos.z - bar_pos.z;
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);

    constexpr float kMaxReachFromBarM = 0.85f;
    if (dist > kMaxReachFromBarM && dist > 1e-4f) {
        const float s = kMaxReachFromBarM / dist;
        ctrl_wrist_pos = {bar_pos.x + dx * s, bar_pos.y + dy * s, bar_pos.z + dz * s};
    }

    const ULONGLONG now = GetTickCount64();
    float dt = 0.0111f;
    if (g_ik_arms.last_update_tick[hand] != 0 && now > g_ik_arms.last_update_tick[hand]) {
        dt = std::clamp(static_cast<float>(now - g_ik_arms.last_update_tick[hand]) * 0.001f, 0.001f, 0.1f);
    }
    g_ik_arms.last_update_tick[hand] = now;

    if (g_menu.IsOpen()) {
        g_ik_arms.held[hand] = true;
    } else if (!g_cfg.grab_bars) {
        g_ik_arms.held[hand] = false;
    } else {
        constexpr ULONGLONG kGripDebounceMs = 80;
        const float thr_on = g_cfg.grip_threshold;
        const float thr_off = std::max(0.05f, thr_on * 0.65f);
        const float radius = std::clamp(std::max(g_cfg.grab_radius, 0.20f), 0.15f, 0.45f);

        bool pressed_edge = false;
        if (!g_ik_arms.grip_down[hand] && grip_val >= thr_on) {
            if (now - g_ik_arms.grip_edge_tick[hand] >= kGripDebounceMs || g_ik_arms.grip_edge_tick[hand] == 0) {
                g_ik_arms.grip_down[hand] = true;
                g_ik_arms.grip_edge_tick[hand] = now;
                pressed_edge = true;
            }
        } else if (g_ik_arms.grip_down[hand] && grip_val < thr_off) {
            g_ik_arms.grip_down[hand] = false;
            g_ik_arms.grip_edge_tick[hand] = now;
        }

        const bool in_range = (dist <= radius);
        bool want_grab_tick = false;
        bool want_release_tick = false;

        if (g_ik_arms.held[hand]) {
            if (g_cfg.grab_grip_mode == 0) {
                if (!g_ik_arms.grip_down[hand]) {
                    g_ik_arms.held[hand] = false;
                    want_release_tick = true;
                }
            } else if (pressed_edge) {
                g_ik_arms.held[hand] = false;
                want_release_tick = true;
            }
        } else if ((pressed_edge || (g_cfg.grab_grip_mode == 0 && g_ik_arms.grip_down[hand])) && in_range) {
            g_ik_arms.held[hand] = true;
            want_grab_tick = true;
        }

        if (want_grab_tick || want_release_tick) {
            g_input.TriggerArmHaptic(hand, want_grab_tick ? 0.65f : 0.40f, want_grab_tick ? 70u : 45u, false);
            g_ik_arms.ready_armed[hand] = false;
            if (want_grab_tick) {
                if (!g_ik_arms.rest_from_calib[hand]) {
                    g_ik_arms.ctrl_rest_q[hand] = q_ctrl_cam;
                    g_ik_arms.has_ctrl_rest[hand] = true;
                    Log::Line("[ik_arms] %s hand grabbed real bar (dist=%.2fm, radius=%.2fm, %s mode) — captured bar rest q=(%.3f,%.3f,%.3f,%.3f)",
                              hand == 0 ? "Left" : "Right", dist, radius, g_cfg.grab_grip_mode == 0 ? "hold" : "toggle",
                              q_ctrl_cam.x, q_ctrl_cam.y, q_ctrl_cam.z, q_ctrl_cam.w);
                } else {
                    Log::Line("[ik_arms] %s hand grabbed real bar (dist=%.2fm, radius=%.2fm, %s mode; keeping straight calib rest)",
                              hand == 0 ? "Left" : "Right", dist, radius, g_cfg.grab_grip_mode == 0 ? "hold" : "toggle");
                }
            } else {
                Log::Line("[ik_arms] %s hand released real bar (dist=%.2fm, radius=%.2fm, %s mode)",
                          hand == 0 ? "Left" : "Right", dist, radius, g_cfg.grab_grip_mode == 0 ? "hold" : "toggle");
            }
        }

        if (!g_ik_arms.held[hand]) {
            if (g_ik_arms.ready_armed[hand] && in_range) {
                g_ik_arms.ready_armed[hand] = false;
                if (g_cfg.grab_ready_haptic && g_cfg.grab_ready_strength > 0.001f) {
                    g_input.TriggerArmHaptic(hand, g_cfg.grab_ready_strength, 45u, true);
                }
            } else if (!g_ik_arms.ready_armed[hand] && dist > radius * 1.30f) {
                g_ik_arms.ready_armed[hand] = true;
            }
        }
    }

    // Fast, crisp snap-to-bars blend (~95 ms to 95%, tau = 32 ms).
    const float free_target = g_ik_arms.held[hand] ? 0.0f : 1.0f;
    const float alpha = 1.0f - std::exp(-dt / 0.032f);
    g_ik_arms.free_blend[hand] += (free_target - g_ik_arms.free_blend[hand]) * alpha;
    if (std::fabs(free_target - g_ik_arms.free_blend[hand]) < 0.002f) {
        g_ik_arms.free_blend[hand] = free_target;
    }
    const float blend = g_ik_arms.free_blend[hand];

    const bool thumb_touch = (hand == 0) ? ctrl.left_thumb_touch : ctrl.right_thumb_touch;
    const bool index_touch = (hand == 0) ? ctrl.left_index_touch : ctrl.right_index_touch;
    g_ik_arms.hand_x_ctrl[hand] = x_ctrl;
    g_ik_arms.hand_y_ctrl[hand] = y_ctrl;
    g_ik_arms.hand_z_ctrl[hand] = z_ctrl;
    g_ik_arms.hand_grip[hand] = grip_val;
    g_ik_arms.hand_trigger[hand] = trig_val;
    g_ik_arms.hand_thumb_touch[hand] = thumb_touch;
    g_ik_arms.hand_index_touch[hand] = index_touch;

    // Smooth thumb lift (~60 ms): touching anything -> 0.0 (down/curled), lifted off -> 1.0 (thumbs-up).
    const float thumb_target = thumb_touch ? 0.0f : 1.0f;
    const float thumb_alpha = 1.0f - std::exp(-dt / 0.060f);
    g_ik_arms.thumb_lift[hand] += (thumb_target - g_ik_arms.thumb_lift[hand]) * thumb_alpha;

    // Smooth index curl (~35 ms): off trigger = 0.0 (point), touching = 0.28, pulling = 0.28..1.0.
    const float idx_target = (trig_val > 0.04f)
        ? (0.28f + 0.72f * std::clamp(trig_val, 0.0f, 1.0f))
        : (index_touch ? 0.28f : 0.0f);
    const float idx_alpha = 1.0f - std::exp(-dt / 0.035f);
    g_ik_arms.index_curl[hand] += (idx_target - g_ik_arms.index_curl[hand]) * idx_alpha;

    // Save controller world basis & wrist world pos for IKSolve2BonesDetour (thumb bones + 3-DOF check).
    const Vec3 wx{ctrl_world[0], ctrl_world[4], ctrl_world[8]};
    const Vec3 wy{ctrl_world[1], ctrl_world[5], ctrl_world[9]};
    const Vec3 wz{ctrl_world[2], ctrl_world[6], ctrl_world[10]};
    g_ik_arms.hand_world_x[hand] = wx;
    g_ik_arms.hand_world_y[hand] = wy;
    g_ik_arms.hand_world_z[hand] = wz;
    g_ik_arms.hand_world_pos[hand] = {
        ctrl_world[3]  + wz.x * kPalmToWristM,
        ctrl_world[7]  + wz.y * kPalmToWristM,
        ctrl_world[11] + wz.z * kPalmToWristM,
    };
    // Compute camera-to-rider-local transform and 3-DOF camera-space delta from captured rest orientation.
    // R_target_local = (R_c2r * R(q_delta_cam) * R_c2r^T) * R_bar_local:
    //   - When controller matches captured rest grip (q_delta_cam == I): exact live bar_local pose (0 deg error).
    //   - Any 3D wrist rotation dR in camera space: exact 1:1 dR on both L & R hands with natural signs.
    Quat q_delta_cam = QuatNormalize(QuatMul(q_ctrl_cam, QuatConj(g_ik_arms.ctrl_rest_q[hand])));
    const float* rot_off = (hand == 0) ? g_cfg.hand_rot_offset_l : g_cfg.hand_rot_offset_r;
    if (std::fabs(rot_off[0]) > 1e-3f || std::fabs(rot_off[1]) > 1e-3f || std::fabs(rot_off[2]) > 1e-3f) {
        const float px = 0.5f * rot_off[0] * 0.0174532925f;
        const float py = 0.5f * rot_off[1] * 0.0174532925f;
        const float pz = 0.5f * rot_off[2] * 0.0174532925f;
        const Quat qx{std::sin(px), 0.0f, 0.0f, std::cos(px)};
        const Quat qy{0.0f, std::sin(py), 0.0f, std::cos(py)};
        const Quat qz{0.0f, 0.0f, std::sin(pz), std::cos(pz)};
        const Quat q_off = QuatNormalize(QuatMul(qy, QuatMul(qx, qz)));
        q_delta_cam = QuatNormalize(QuatMul(q_delta_cam, q_off));
    }
    float c2r[12]{};
    MulMatrix34(r_inv, clean_cam, c2r);
    float r_dc[9]{};
    QuatToMat3(q_delta_cam, r_dc);

    float bone_mat[12]{};
    {
        // Derive the exact per-hand bone-axis convention directly from PlayAll's live bar_local matrix
        // once per hand so SK_Hand_L and SK_Hand_R both get an exact, non-flipped neutral basis
        // matching the game's own rig (fixes right-hand +/-180 deg wrist twist spasm when free).
        if (!g_ik_arms.has_bone_axes[hand]) {
            float r_bc[9]{};
            for (int r = 0; r < 3; ++r) {
                for (int c = 0; c < 3; ++c) {
                    r_bc[r * 3 + c] = c2r[0 * 4 + r] * bar_local[0 * 4 + c]
                                    + c2r[1 * 4 + r] * bar_local[1 * 4 + c]
                                    + c2r[2 * 4 + r] * bar_local[2 * 4 + c];
                }
            }
            Vec3 cols[3];
            for (int c = 0; c < 3; ++c) {
                const float x = r_bc[0 * 3 + c], y = r_bc[1 * 3 + c], z = r_bc[2 * 3 + c];
                const float len = std::sqrt(x * x + y * y + z * z);
                const float inv = (len > 1e-5f) ? (1.0f / len) : 1.0f;
                cols[c] = {x * inv, y * inv, z * inv};
            }
            auto cross3 = [](const Vec3& a, const Vec3& b) -> Vec3 {
                return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
            };
            const Vec3 c1xc2 = cross3(cols[1], cols[2]);
            const float det = cols[0].x * c1xc2.x + cols[0].y * c1xc2.y + cols[0].z * c1xc2.z;
            const float det_sign = (det >= 0.0f) ? 1.0f : -1.0f;

            // Forward in camera space is -Z_cam = (0, 0, -1).
            int i_fwd = 0;
            float best_fwd = -1.0f;
            for (int c = 0; c < 3; ++c) {
                const float a = std::fabs(cols[c].z);
                if (a > best_fwd) { best_fwd = a; i_fwd = c; }
            }
            const float s_fwd = (-cols[i_fwd].z >= 0.0f) ? 1.0f : -1.0f;

            // Dorsal-up in camera space is +Y_cam = (0, +1, 0).
            int i_up = (i_fwd + 1) % 3;
            float best_up = -1.0f;
            for (int c = 0; c < 3; ++c) {
                if (c == i_fwd) continue;
                const float a = std::fabs(cols[c].y);
                if (a > best_up) { best_up = a; i_up = c; }
            }
            const float s_up = (cols[i_up].y >= 0.0f) ? 1.0f : -1.0f;
            const int i_side = 3 - i_fwd - i_up;

            // Build straight coaxial neutral hand in camera space with gentle +/-18 deg inward pronation.
            constexpr float kPronRad = 18.0f * 0.0174532925f;
            const float cp = std::cos(kPronRad);
            const float sp = (hand == 0 ? +1.0f : -1.0f) * std::sin(kPronRad);
            const Vec3 u_fwd{0.0f, 0.0f, -1.0f};
            const Vec3 u_up{-sp, cp, 0.0f};

            Vec3 n_cols[3]{};
            n_cols[i_fwd] = {s_fwd * u_fwd.x, s_fwd * u_fwd.y, s_fwd * u_fwd.z};
            n_cols[i_up]  = {s_up  * u_up.x,  s_up  * u_up.y,  s_up  * u_up.z};
            const Vec3 side_raw = cross3(n_cols[(i_side + 1) % 3], n_cols[(i_side + 2) % 3]);
            n_cols[i_side] = {det_sign * side_raw.x, det_sign * side_raw.y, det_sign * side_raw.z};

            for (int c = 0; c < 3; ++c) {
                g_ik_arms.bone_r_n[hand][0 * 3 + c] = n_cols[c].x;
                g_ik_arms.bone_r_n[hand][1 * 3 + c] = n_cols[c].y;
                g_ik_arms.bone_r_n[hand][2 * 3 + c] = n_cols[c].z;
            }
            g_ik_arms.bone_i_fwd[hand] = i_fwd;
            g_ik_arms.bone_s_fwd[hand] = s_fwd;
            g_ik_arms.bone_i_up[hand]  = i_up;
            g_ik_arms.bone_s_up[hand]  = s_up;
            g_ik_arms.bone_i_side[hand] = i_side;
            g_ik_arms.bone_det_sign[hand] = det_sign;
            g_ik_arms.has_bone_axes[hand] = true;

            // Compute angle between PlayAll's live bar_local and our derived neutral matrix.
            const float tr = cols[0].x * n_cols[0].x + cols[0].y * n_cols[0].y + cols[0].z * n_cols[0].z
                           + cols[1].x * n_cols[1].x + cols[1].y * n_cols[1].y + cols[1].z * n_cols[1].z
                           + cols[2].x * n_cols[2].x + cols[2].y * n_cols[2].y + cols[2].z * n_cols[2].z;
            const float ang_deg = std::acos(std::clamp(0.5f * (tr - 1.0f), -1.0f, 1.0f)) * 57.2957795f;
            static constexpr char kAxisCh[3] = {'X', 'Y', 'Z'};
            Log::Line("[ik_arms] %s bone basis from bar_local: det=%.2f c0=(%.2f,%.2f,%.2f) c1=(%.2f,%.2f,%.2f) c2=(%.2f,%.2f,%.2f) -> fwd=%c%c up=%c%c bar_vs_neutral=%.1f deg",
                      hand == 0 ? "L" : "R", det,
                      cols[0].x, cols[0].y, cols[0].z,
                      cols[1].x, cols[1].y, cols[1].z,
                      cols[2].x, cols[2].y, cols[2].z,
                      s_fwd > 0 ? '+' : '-', kAxisCh[i_fwd],
                      s_up  > 0 ? '+' : '-', kAxisCh[i_up],
                      ang_deg);
        }

        const float* r_n = g_ik_arms.bone_r_n[hand];
        // R_target_cam = R_dc * R_n
        float r_tc[9]{};
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                r_tc[r * 3 + c] = r_dc[r * 3 + 0] * r_n[0 * 3 + c]
                                + r_dc[r * 3 + 1] * r_n[1 * 3 + c]
                                + r_dc[r * 3 + 2] * r_n[2 * 3 + c];
            }
        }
        // bone_mat = R_c2r * R_target_cam
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                bone_mat[r * 4 + c] = c2r[r * 4 + 0] * r_tc[0 * 3 + c]
                                    + c2r[r * 4 + 1] * r_tc[1 * 3 + c]
                                    + c2r[r * 4 + 2] * r_tc[2 * 3 + c];
            }
        }
    }
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            g_ik_arms.hand_bone_world_r[hand][r * 3 + c] =
                r_inv[0 * 4 + r] * bone_mat[0 * 4 + c]
              + r_inv[1 * 4 + r] * bone_mat[1 * 4 + c]
              + r_inv[2 * 4 + r] * bone_mat[2 * 4 + c];
        }
    }

    // Optional right-hand twist throttle (only when ArmMode=ingame_tracked & HandlebarTwistThrottle=1 & gripping bar).
    // Uses gimbal-lock-free quaternion delta around the bike's right (+X) axis from the exact grab-time pose.
    if (hand == 1) {
        if (g_cfg.handlebar_twist_throttle && g_ik_arms.held[1] && !g_menu.IsOpen()) {
            const Quat q_ctrl{cpose.orientation.x, cpose.orientation.y, cpose.orientation.z, cpose.orientation.w};
            const Quat q_cur_rel = QuatNormalize(QuatMul(ref_inv_yaw, q_ctrl));
            if (!g_ik_arms.twist_has_neutral) {
                g_ik_arms.twist_neutral_q = q_cur_rel;
                g_ik_arms.twist_has_neutral = true;
            }
            // Controller-local swing-twist around the grip X axis (immune to steering yaw/lean).
            Quat q_d = QuatNormalize(QuatMul(QuatConj(g_ik_arms.twist_neutral_q), q_cur_rel));
            if (q_d.w < 0.0f) { q_d.x = -q_d.x; q_d.y = -q_d.y; q_d.z = -q_d.z; q_d.w = -q_d.w; }
            const float raw_twist_rad = 2.0f * std::atan2(q_d.x, q_d.w);
            const float twist_deg = std::clamp(raw_twist_rad * 57.2957795f, -15.0f, 75.0f);
            constexpr float kTwistDeadzoneDeg = 4.0f;
            const float range_deg = std::clamp(g_cfg.handlebar_twist_range_deg, 15.0f, 90.0f);
            float twist_thr = 0.0f;
            if (twist_deg > kTwistDeadzoneDeg) {
                twist_thr = std::clamp((twist_deg - kTwistDeadzoneDeg) / std::max(8.0f, range_deg - kTwistDeadzoneDeg), 0.0f, 1.0f);
            }
            g_input.SetTrackedTwistThrottle(twist_thr);
            if (twist_thr > 0.05f && (now - g_ik_arms.last_twist_log_tick >= 500 || g_ik_arms.last_twist_log_tick == 0)) {
                g_ik_arms.last_twist_log_tick = now;
                Log::Line("[ik_arms] TwistThrottle: delta=%.1f deg -> twist_thr=%.2f (RT=%.2f)", twist_deg, twist_thr, trig_val);
            }

            // Visible wrist roll shares the 4-degree deadzone and uses a smooth 45 ms low-pass filter
            // so the right hand stays rock-solid at rest (identical to the left hand) with zero jitter or lag.
            // ~1 deg hysteresis: once the visible roll starts (above 4 deg) it stays on until the
            // twist drops below 3 deg, so a wrist hovering at the deadzone edge cannot flicker.
            constexpr float kTwistHysteresisDeg = 1.0f;
            if (g_ik_arms.right_twist_visible) {
                if (twist_deg < kTwistDeadzoneDeg - kTwistHysteresisDeg) g_ik_arms.right_twist_visible = false;
            } else if (twist_deg > kTwistDeadzoneDeg) {
                g_ik_arms.right_twist_visible = true;
            }
            const float vis_deg = g_ik_arms.right_twist_visible
                ? std::clamp(twist_deg - kTwistDeadzoneDeg, 0.0f, 36.0f)
                : 0.0f;
            const float target_rad = vis_deg * 0.0174532925f;
            const float tw_alpha = 1.0f - std::exp(-dt / 0.045f);
            g_ik_arms.right_twist_rad += (target_rad - g_ik_arms.right_twist_rad) * tw_alpha;
            // Inside the deadzone the right hand must be exactly the game's pose, like the left.
            // Drop the filtered roll straight away instead of letting its tail decay through the
            // apply threshold, which made the hand jump between the twisted and native pose.
            if (!g_ik_arms.right_twist_visible) {
                // Back inside the deadzone: exactly the game's pose, like the left hand.
                g_ik_arms.right_twist_rad = 0.0f;
            }

            // Compute exact world position of the right grip (invert rigid r_inv: p_world = R_inv^T * (p_local - t_inv)).
            const float bx = bar_pos.x - r_inv[3];
            const float by = bar_pos.y - r_inv[7];
            const float bz = bar_pos.z - r_inv[11];
            g_ik_arms.right_bar_world_pos = {
                r_inv[0] * bx + r_inv[4] * by + r_inv[8]  * bz,
                r_inv[1] * bx + r_inv[5] * by + r_inv[9]  * bz,
                r_inv[2] * bx + r_inv[6] * by + r_inv[10] * bz,
            };
            g_ik_arms.right_bar_axis_world = {clean_cam[0], clean_cam[4], clean_cam[8]};
            g_ik_arms.right_bar_world_valid = true;
        } else {
            g_ik_arms.twist_has_neutral = false;
            g_ik_arms.right_twist_rad = 0.0f;
            g_ik_arms.right_twist_visible = false;
            g_ik_arms.right_bar_world_valid = false;
            g_input.SetTrackedTwistThrottle(0.0f);
        }
    }

    // While held on the bar (blend <= 0.001), keep the game's normal animated pose untouched —
    // except when right-hand twist throttle is active, roll the right hand target directly around the grip axis!
    if (blend <= 0.001f) {
        g_ik_arms.has_smooth_free[hand] = false;
        g_ik_arms.has_prev_diag[hand] = false;
        g_ik_arms.hand_wrist_pos[hand] = bar_pos;
        g_ik_arms.hand_pose_ready[hand] = false;
        g_ik_arms.hand_world_valid[hand] = false;
        if (hand == 1) g_ik_arms.right_twist_active = false;
        if (hand == 1 && g_cfg.handlebar_twist_throttle && g_ik_arms.held[1]
            && g_ik_arms.right_twist_visible) {
            // No minimum roll: the filtered roll starts at 0 and fades in, so there is no small pop.
            // Deterministic handlebar grip axis in rider space (+X_cam = bike right, no feedback from finger IK).
            const Vec3 ax{c2r[0], c2r[4], c2r[8]};
            const float ax_len = std::sqrt(ax.x * ax.x + ax.y * ax.y + ax.z * ax.z);
            if (ax_len > 1e-4f) {
                const float ux = ax.x / ax_len, uy = ax.y / ax_len, uz = ax.z / ax_len;
                const float c_tw = std::cos(g_ik_arms.right_twist_rad);
                const float s_tw = std::sin(g_ik_arms.right_twist_rad);
                const float omc = 1.0f - c_tw;
                const float rt[9] = {
                    c_tw + ux * ux * omc,      ux * uy * omc - uz * s_tw, ux * uz * omc + uy * s_tw,
                    uy * ux * omc + uz * s_tw, c_tw + uy * uy * omc,      uy * uz * omc - ux * s_tw,
                    uz * ux * omc - uy * s_tw, uz * uy * omc + ux * s_tw, c_tw + uz * uz * omc,
                };
                // Gentle grip-centered pivot 3.5 cm forward of the wrist along bike forward (-c2r col 2)
                // so the wrist rolls smoothly around the grip tube without ever orbiting off the bar.
                const Vec3 bike_fwd{-c2r[2], -c2r[6], -c2r[10]};
                const Vec3 pivot{
                    bar_pos.x + bike_fwd.x * 0.035f,
                    bar_pos.y + bike_fwd.y * 0.035f,
                    bar_pos.z + bike_fwd.z * 0.035f,
                };
                float tw_mat[12]{};
                for (int r = 0; r < 3; ++r) {
                    for (int c = 0; c < 3; ++c) {
                        tw_mat[r * 4 + c] = rt[r * 3 + 0] * bar_local[0 * 4 + c]
                                          + rt[r * 3 + 1] * bar_local[1 * 4 + c]
                                          + rt[r * 3 + 2] * bar_local[2 * 4 + c];
                    }
                }
                const float wx = bar_pos.x - pivot.x;
                const float wy = bar_pos.y - pivot.y;
                const float wz = bar_pos.z - pivot.z;
                tw_mat[3]  = pivot.x + rt[0] * wx + rt[1] * wy + rt[2] * wz;
                tw_mat[7]  = pivot.y + rt[3] * wx + rt[4] * wy + rt[5] * wz;
                tw_mat[11] = pivot.z + rt[6] * wx + rt[7] * wy + rt[8] * wz;
                for (int i = 0; i < 12; ++i) {
                    SafeWrite(self_addr + 0x80u + static_cast<std::uintptr_t>(i) * 4u, tw_mat[i]);
                }
                // Preserve PlayAll's native IK weight (never slam ik_w = 1.0f).
                if (!g_ik_arms.logged_twist) {
                    g_ik_arms.logged_twist = true;
                    Log::Line("[ik_arms] Visible right-hand twist throttle active (smooth grip roll, twist=%.1f deg, axis=(%.2f,%.2f,%.2f))",
                              g_ik_arms.right_twist_rad * 57.2957795f, ux, uy, uz);
                }
            }
        }
        if (!g_ik_arms.logged_active[hand]) {
            g_ik_arms.logged_active[hand] = true;
            Log::Line("[ik_arms] Native rider IK hook active (%s, bike=0x%llX, dist=%.2fm, held=1)",
                      name, static_cast<unsigned long long>(local_bike), dist);
        }
        return;
    }
    float bar_rot_pos[12]{};
    float bone_rot_pos[12]{};
    std::memcpy(bar_rot_pos, bar_local, sizeof(bar_rot_pos));
    std::memcpy(bone_rot_pos, bone_mat, sizeof(bone_rot_pos));
    const bool neg_det = (g_ik_arms.bone_det_sign[hand] < 0.0f);
    const int side_c = g_ik_arms.bone_i_side[hand];
    if (neg_det) {
        for (int r = 0; r < 3; ++r) {
            bar_rot_pos[r * 4 + side_c]  = -bar_rot_pos[r * 4 + side_c];
            bone_rot_pos[r * 4 + side_c] = -bone_rot_pos[r * 4 + side_c];
        }
    }
    const Quat q_bar = Mat34ToQuat(bar_rot_pos);
    const Quat q_ctrl_bone = Mat34ToQuat(bone_rot_pos);
    Quat target_q = QuatSlerp(q_bar, q_ctrl_bone, blend);
    const Vec3 target_p{
        bar_pos.x + (ctrl_wrist_pos.x - bar_pos.x) * blend,
        bar_pos.y + (ctrl_wrist_pos.y - bar_pos.y) * blend,
        bar_pos.z + (ctrl_wrist_pos.z - bar_pos.z) * blend,
    };

    // Temporal quaternion hemisphere continuity + clamped smoothing (tau=26ms rot, 18ms pos; max 15 deg/frame).
    Quat out_q = target_q;
    Vec3 out_p = target_p;
    if (!g_ik_arms.has_smooth_free[hand]) {
        g_ik_arms.smooth_out_q[hand] = target_q;
        g_ik_arms.smooth_out_p[hand] = target_p;
        g_ik_arms.has_smooth_free[hand] = true;
    } else {
        Quat prev_q = g_ik_arms.smooth_out_q[hand];
        float dot = prev_q.x * target_q.x + prev_q.y * target_q.y + prev_q.z * target_q.z + prev_q.w * target_q.w;
        if (dot < 0.0f) {
            dot = -dot;
            target_q = {-target_q.x, -target_q.y, -target_q.z, -target_q.w};
        }
        const float ang_rad = 2.0f * std::acos(std::clamp(dot, 0.0f, 1.0f));
        float rot_alpha = 1.0f - std::exp(-dt / 0.026f);
        constexpr float kMaxStepRad = 15.0f * 0.0174532925f;
        if (ang_rad > 1e-4f && ang_rad * rot_alpha > kMaxStepRad) {
            rot_alpha = kMaxStepRad / ang_rad;
        }
        out_q = QuatSlerp(prev_q, target_q, rot_alpha);
        const float pos_alpha = 1.0f - std::exp(-dt / 0.018f);
        const Vec3& pp = g_ik_arms.smooth_out_p[hand];
        out_p = {
            pp.x + (target_p.x - pp.x) * pos_alpha,
            pp.y + (target_p.y - pp.y) * pos_alpha,
            pp.z + (target_p.z - pp.z) * pos_alpha,
        };
        g_ik_arms.smooth_out_q[hand] = out_q;
        g_ik_arms.smooth_out_p[hand] = out_p;
    }

    float out_r[9]{};
    QuatToMat3(out_q, out_r);
    if (neg_det) {
        for (int r = 0; r < 3; ++r) {
            out_r[r * 3 + side_c] = -out_r[r * 3 + side_c];
        }
    }

    if (blend > 0.5f && g_ik_arms.free_log_count[hand] < 10) {
        auto qStepDeg = [](const Quat& a, const Quat& b) -> float {
            const float d = std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w);
            return 2.0f * std::acos(std::clamp(d, 0.0f, 1.0f)) * 57.2957795f;
        };
        ++g_ik_arms.free_calls_sec[hand];
        if (g_ik_arms.last_self_addr[hand] != self_addr) {
            g_ik_arms.last_self_addr[hand] = self_addr;
            ++g_ik_arms.distinct_self_sec[hand];
        }
        if (g_ik_arms.has_prev_diag[hand]) {
            g_ik_arms.max_ctrl_step_deg[hand] = std::max(g_ik_arms.max_ctrl_step_deg[hand], qStepDeg(g_ik_arms.prev_ctrl_q[hand], q_ctrl_cam));
            g_ik_arms.max_bar_step_deg[hand]  = std::max(g_ik_arms.max_bar_step_deg[hand],  qStepDeg(g_ik_arms.prev_bar_q[hand],  q_bar));
            g_ik_arms.max_out_step_deg[hand]  = std::max(g_ik_arms.max_out_step_deg[hand],  qStepDeg(g_ik_arms.prev_out_q[hand],  out_q));
            const float dpx = out_p.x - g_ik_arms.prev_out_p[hand].x;
            const float dpy = out_p.y - g_ik_arms.prev_out_p[hand].y;
            const float dpz = out_p.z - g_ik_arms.prev_out_p[hand].z;
            const float mm = std::sqrt(dpx * dpx + dpy * dpy + dpz * dpz) * 1000.0f;
            g_ik_arms.max_pos_step_mm[hand] = std::max(g_ik_arms.max_pos_step_mm[hand], mm);
        }
        g_ik_arms.prev_ctrl_q[hand] = q_ctrl_cam;
        g_ik_arms.prev_bar_q[hand]  = q_bar;
        g_ik_arms.prev_out_q[hand]  = out_q;
        g_ik_arms.prev_out_p[hand]  = out_p;
        g_ik_arms.has_prev_diag[hand] = true;

        if (g_ik_arms.last_free_log_tick[hand] == 0) g_ik_arms.last_free_log_tick[hand] = now;
        if (now - g_ik_arms.last_free_log_tick[hand] >= 1000) {
            g_ik_arms.last_free_log_tick[hand] = now;
            ++g_ik_arms.free_log_count[hand];
            float orig_w = -1.0f;
            SafeRead(self_addr + 0xB0u, orig_w);
            const float qdot = std::fabs(q_bar.x * out_q.x + q_bar.y * out_q.y + q_bar.z * out_q.z + q_bar.w * out_q.w);
            const float bar_vs_out_deg = 2.0f * std::acos(std::clamp(qdot, 0.0f, 1.0f)) * 57.2957795f;
            Log::Line("[ik_arms] %s free-hand: calls=%d selfs=%d orig_w=%.2f maxStep(ctrl=%.1f bar=%.1f out=%.1f deg pos=%.1f mm) bar_vs_out=%.1f deg",
                      hand == 0 ? "L" : "R",
                      g_ik_arms.free_calls_sec[hand], g_ik_arms.distinct_self_sec[hand], orig_w,
                      g_ik_arms.max_ctrl_step_deg[hand], g_ik_arms.max_bar_step_deg[hand],
                      g_ik_arms.max_out_step_deg[hand], g_ik_arms.max_pos_step_mm[hand],
                      bar_vs_out_deg);
            g_ik_arms.free_calls_sec[hand] = 0;
            g_ik_arms.distinct_self_sec[hand] = 0;
            g_ik_arms.max_ctrl_step_deg[hand] = 0.0f;
            g_ik_arms.max_bar_step_deg[hand] = 0.0f;
            g_ik_arms.max_out_step_deg[hand] = 0.0f;
            g_ik_arms.max_pos_step_mm[hand] = 0.0f;
        }
    }

    if (hand == 1) g_ik_arms.right_twist_active = false;
    g_ik_arms.hand_wrist_pos[hand] = out_p;
    g_ik_arms.hand_bar_wrist_pos[hand] = bar_pos;
    // R_bar_to_out = out_r * R_bar_local^T
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            g_ik_arms.hand_bar_to_out_r[hand][r * 3 + c] =
                out_r[r * 3 + 0] * bar_local[c * 4 + 0]
              + out_r[r * 3 + 1] * bar_local[c * 4 + 1]
              + out_r[r * 3 + 2] * bar_local[c * 4 + 2];
        }
    }
    // Extract true anatomical forward & dorsal-up axes directly from out_r using the derived bone basis.
    {
        const int ifwd = g_ik_arms.bone_i_fwd[hand];
        const float sfwd = g_ik_arms.bone_s_fwd[hand];
        const int iup = g_ik_arms.bone_i_up[hand];
        const float sup = g_ik_arms.bone_s_up[hand];
        g_ik_arms.hand_anat_fwd[hand] = { sfwd * out_r[0 * 3 + ifwd], sfwd * out_r[1 * 3 + ifwd], sfwd * out_r[2 * 3 + ifwd] };
        g_ik_arms.hand_anat_up[hand]  = { sup  * out_r[0 * 3 + iup],  sup  * out_r[1 * 3 + iup],  sup  * out_r[2 * 3 + iup]  };
    }
    g_ik_arms.hand_pose_ready[hand] = true;
    g_ik_arms.hand_world_valid[hand] = true;

    float out_mat[12] = {
        out_r[0], out_r[1], out_r[2], out_p.x,
        out_r[3], out_r[4], out_r[5], out_p.y,
        out_r[6], out_r[7], out_r[8], out_p.z,
    };
    for (int i = 0; i < 12; ++i) {
        SafeWrite(self_addr + 0x80u + static_cast<std::uintptr_t>(i) * 4u, out_mat[i]);
    }
    const float ik_w = 1.0f;
    SafeWrite(self_addr + 0xB0u, ik_w);

    if (!g_ik_arms.logged_active[hand]) {
        g_ik_arms.logged_active[hand] = true;
        Log::Line("[ik_arms] Native rider IK hook active (%s, bike=0x%llX, dist=%.2fm, blend=%.2f, palm_off=%.3fm)",
                  name, static_cast<unsigned long long>(local_bike), dist, blend, kPalmToWristM);
    }
}
// Helper: read C-string name from a PlayAll::Graphics::GraphNode* (+0x18).
bool ReadGraphNodeName(std::uintptr_t node, char out_name[64]) {
    out_name[0] = '\0';
    if (node < 0x10000u) return false;
    std::uintptr_t name_ptr = 0;
    if (!SafeRead(node + 0x18u, name_ptr) || name_ptr < 0x10000u) return false;
    for (int i = 0; i < 63; ++i) {
        char ch = 0;
        if (!SafeRead(name_ptr + static_cast<std::uintptr_t>(i), ch)) return false;
        out_name[i] = ch;
        if (ch == '\0') return true;
    }
    out_name[63] = '\0';
    return true;
}

// Helper: rotate a 3x4 world matrix around a world pivot by quaternion q_rot.
void RotateWorldMat34AroundPivot(float m[12], const Vec3& pivot, const Quat& q_rot) {
    float r[9]{};
    QuatToMat3(q_rot, r);
    // New rotation = R(q_rot) * R_old
    float nr[9]{};
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            nr[row * 3 + col] = r[row * 3 + 0] * m[0 * 4 + col]
                              + r[row * 3 + 1] * m[1 * 4 + col]
                              + r[row * 3 + 2] * m[2 * 4 + col];
        }
    }
    // New pos = pivot + R(q_rot) * (old_pos - pivot)
    const Vec3 d{m[3] - pivot.x, m[7] - pivot.y, m[11] - pivot.z};
    const Vec3 rd = QuatRotate(q_rot, d);
    m[0] = nr[0]; m[1] = nr[1]; m[2]  = nr[2];  m[3]  = pivot.x + rd.x;
    m[4] = nr[3]; m[5] = nr[4]; m[6]  = nr[5];  m[7]  = pivot.y + rd.y;
    m[8] = nr[6]; m[9] = nr[7]; m[10] = nr[8];  m[11] = pivot.z + rd.z;
}

Quat AxisAngleQuat(const Vec3& axis, float angle_rad) {
    const float len = std::sqrt(axis.x * axis.x + axis.y * axis.y + axis.z * axis.z);
    if (len < 1e-5f) return {0.0f, 0.0f, 0.0f, 1.0f};
    const float half = 0.5f * angle_rad;
    const float s = std::sin(half) / len;
    return {axis.x * s, axis.y * s, axis.z * s, std::cos(half)};
}

// Recursively rotate a GraphNode subtree's world matrices around pivot by q_rot.
void RotateSubtreeWorld(std::uintptr_t node, std::uintptr_t world_arr, const Vec3& pivot, const Quat& q_rot, int depth) {
    if (node < 0x10000u || depth > 6) return;
    int32_t idx = -1;
    if (SafeRead(node + 0x50u, idx) && idx >= 0 && idx < 200000) {
        const std::uintptr_t mat_addr = world_arr + static_cast<std::uintptr_t>(idx) * 0x30u;
        float m[12]{};
        bool ok = true;
        for (int i = 0; i < 12; ++i) {
            if (!SafeRead(mat_addr + static_cast<std::uintptr_t>(i) * 4u, m[i]) || !std::isfinite(m[i])) {
                ok = false; break;
            }
        }
        if (ok) {
            RotateWorldMat34AroundPivot(m, pivot, q_rot);
            for (int i = 0; i < 12; ++i) {
                SafeWrite(mat_addr + static_cast<std::uintptr_t>(i) * 4u, m[i]);
            }
        }
    }
    std::uintptr_t child = 0;
    if (SafeRead(node + 0x28u, child)) {
        int sib_guard = 0;
        while (child >= 0x10000u && sib_guard++ < 16) {
            RotateSubtreeWorld(child, world_arr, pivot, q_rot, depth + 1);
            std::uintptr_t next = 0;
            if (!SafeRead(child + 0x30u, next)) break;
            child = next;
        }
    }
}

void __fastcall IKSolve2BonesDetour(void* start, void* mid, void* end,
                                    const float* target_pos, float* pole_hint,
                                    bool flag, float weight, const float* end_rotation) {
    g_orig_ik_solve_2bones(start, mid, end, target_pos, pole_hint, flag, weight, end_rotation);

    if (g_cfg.arm_mode != 2 || !end) return;
    if (!g_vr_camera_enabled.load() || g_is_third_person_cam.load() || !g_in_helmet_view.load()) return;
    if (!g_xr.IsSessionRunning() || g_offsets.node_transforms_ptr_rva == 0) return;

    const auto end_addr = reinterpret_cast<std::uintptr_t>(end);
    char end_name[64]{};
    if (!ReadGraphNodeName(end_addr, end_name)) {
        static bool s_logged_noname = false;
        if (!s_logged_noname) {
            s_logged_noname = true;
            Log::Line("[ik_arms] IKSolve2BonesDetour hit but ReadGraphNodeName failed (end=%p)", end);
        }
        return;
    }
    {
        static int s_seen_names = 0;
        static char s_seen[8][64]{};
        if (s_seen_names < 8) {
            bool known = false;
            for (int i = 0; i < s_seen_names; ++i) {
                if (std::strcmp(s_seen[i], end_name) == 0) { known = true; break; }
            }
            if (!known) {
                std::snprintf(s_seen[s_seen_names], 64, "%s", end_name);
                ++s_seen_names;
                Log::Line("[ik_arms] IKSolve2BonesDetour seen end bone #%d: '%s'", s_seen_names, end_name);
            }
        }
    }

    // Match PlayAll hand bone names: SK_Hand_L / SK_Hand_R (as well as LeftHand / RightHand).
    int hand = -1;
    if (std::strstr(end_name, "Hand") || std::strstr(end_name, "hand")) {
        const bool is_sub = (std::strstr(end_name, "Thumb") || std::strstr(end_name, "Index")
                          || std::strstr(end_name, "Middle") || std::strstr(end_name, "Ring")
                          || std::strstr(end_name, "Pinky") || std::strstr(end_name, "Finger"));
        if (!is_sub) {
            if (std::strstr(end_name, "_L") || std::strstr(end_name, "Left") || std::strstr(end_name, "left") || end_name[0] == 'L') hand = 0;
            else if (std::strstr(end_name, "_R") || std::strstr(end_name, "Right") || std::strstr(end_name, "right") || end_name[0] == 'R') hand = 1;
        }
    }
    if (hand < 0) return;

    const float blend = std::clamp(g_ik_arms.free_blend[hand], 0.0f, 1.0f);

    // (Visible right-hand twist throttle roll is now applied directly in IKHandUpdateTargetDetour.)

    // Only modify free-hand 3-DOF rotation and thumb lift when off the bars (blend > 0.001).
    if (blend <= 0.001f || !g_ik_arms.hand_world_valid[hand]) return;

    // Read global world-transform array pointer and verify this GraphNode is Player 0's hand (within 0.25m).
    std::uintptr_t world_arr = 0;
    if (!SafeRead(g_game_base + g_offsets.node_transforms_ptr_rva, world_arr) || world_arr < 0x10000u) return;

    int32_t end_idx = -1;
    if (!SafeRead(end_addr + 0x50u, end_idx) || end_idx < 0 || end_idx >= 200000) return;
    const std::uintptr_t end_mat_addr = world_arr + static_cast<std::uintptr_t>(end_idx) * 0x30u;
    float end_m[12]{};
    for (int i = 0; i < 12; ++i) {
        if (!SafeRead(end_mat_addr + static_cast<std::uintptr_t>(i) * 4u, end_m[i]) || !std::isfinite(end_m[i])) return;
    }
    const Vec3& hp = g_ik_arms.hand_world_pos[hand];
    const float ddx = end_m[3] - hp.x, ddy = end_m[7] - hp.y, ddz = end_m[11] - hp.z;
    if (ddx * ddx + ddy * ddy + ddz * ddz > 0.35f * 0.35f) return;

    if (!g_ik_arms.logged_solve[hand]) {
        g_ik_arms.logged_solve[hand] = true;
        Log::Line("[ik_arms] IKSimple2BonesSolver::Solve matched %s (hand=%d end_rot=%s weight=%.2f)",
                  end_name, hand, end_rotation ? "non-null" : "NULL", weight);
    }

    // Directly enforce our full 3-DOF controller wrist rotation on SK_Hand_L / SK_Hand_R while off the bars!
    if (blend > 0.05f) {
        const float* br = g_ik_arms.hand_bone_world_r[hand];
        float target_m[12] = {
            br[0], br[1], br[2], end_m[3],
            br[3], br[4], br[5], end_m[7],
            br[6], br[7], br[8], end_m[11],
        };
        const Quat q_cur = Mat34ToQuat(end_m);
        const Quat q_tgt = Mat34ToQuat(target_m);
        const Quat q_delta = QuatNormalize(QuatMul(QuatSlerp(q_cur, q_tgt, blend), QuatConj(q_cur)));
        RotateSubtreeWorld(end_addr, world_arr, {end_m[3], end_m[7], end_m[11]}, q_delta, 0);
    }

    // Direct thumb bone articulation (LeftHandThumb1..3 / RightHandThumb1..3):
    // Find child bone under end whose name contains "Thumb" (case-insensitive) and lift/extend it
    // smoothly (~60 ms) when the user lifts their thumb off the Quest 3 Touch controller.
    const float lift_eff = std::clamp(g_ik_arms.thumb_lift[hand] * blend, 0.0f, 1.0f);
    std::uintptr_t child = 0;
    if (!SafeRead(end_addr + 0x28u, child)) return;

    std::uintptr_t thumb1 = 0;
    int sib_guard = 0;
    while (child >= 0x10000u && sib_guard++ < 16) {
        char cname[64]{};
        if (ReadGraphNodeName(child, cname)) {
            if (!g_ik_arms.logged_thumb[hand]) {
                Log::Line("[ik_arms] %s child bone: %s", end_name, cname);
            }
            if (std::strstr(cname, "Thumb") || std::strstr(cname, "thumb")) {
                thumb1 = child;
            }
        }
        std::uintptr_t next = 0;
        if (!SafeRead(child + 0x30u, next)) break;
        child = next;
    }
    if (!g_ik_arms.logged_thumb[hand]) {
        g_ik_arms.logged_thumb[hand] = true;
        Log::Line("[ik_arms] Thumb bone search on %s -> %s", end_name, thumb1 ? "FOUND" : "NOT FOUND");
    }

    if (thumb1 >= 0x10000u && lift_eff > 0.005f) {
        // Lift thumb around hand's palm-outward axis (+X for right, -X for left) so thumb pitches UP (+Y_ctrl)
        // into a natural thumbs-up pose when off the controller, and curls back down when touching.
        const Vec3& wx = g_ik_arms.hand_world_x[hand];
        const Vec3& wz = g_ik_arms.hand_world_z[hand];
        const float side_sgn = (hand == 1) ? 1.0f : -1.0f;
        // Axis combining back-of-hand & slight forward twist so lifting rotates thumb UP (+Y) and slightly OUT.
        const Vec3 lift_axis{
            wx.x * side_sgn * 0.85f + wz.x * (side_sgn * 0.30f),
            wx.y * side_sgn * 0.85f + wz.y * (side_sgn * 0.30f),
            wx.z * side_sgn * 0.85f + wz.z * (side_sgn * 0.30f),
        };

        auto get_node_pos = [&](std::uintptr_t n, Vec3& out_p) -> bool {
            int32_t idx = -1;
            if (!SafeRead(n + 0x50u, idx) || idx < 0 || idx >= 200000) return false;
            const std::uintptr_t ma = world_arr + static_cast<std::uintptr_t>(idx) * 0x30u;
            return SafeRead(ma + 3u * 4u, out_p.x)
                && SafeRead(ma + 7u * 4u, out_p.y)
                && SafeRead(ma + 11u * 4u, out_p.z);
        };

        // Thumb1 (proximal / metacarpal): +42 deg lift toward thumbs-up
        Vec3 p1{};
        if (get_node_pos(thumb1, p1)) {
            RotateSubtreeWorld(thumb1, world_arr, p1, AxisAngleQuat(lift_axis, lift_eff * 0.73f), 0);
        }
        // Thumb2 (intermediate): +26 deg straighten
        std::uintptr_t thumb2 = 0;
        if (SafeRead(thumb1 + 0x28u, thumb2) && thumb2 >= 0x10000u) {
            Vec3 p2{};
            if (get_node_pos(thumb2, p2)) {
                RotateSubtreeWorld(thumb2, world_arr, p2, AxisAngleQuat(lift_axis, lift_eff * 0.45f), 0);
            }
            // Thumb3 (distal): +16 deg straighten
            std::uintptr_t thumb3 = 0;
            if (SafeRead(thumb2 + 0x28u, thumb3) && thumb3 >= 0x10000u) {
                Vec3 p3{};
                if (get_node_pos(thumb3, p3)) {
                    RotateSubtreeWorld(thumb3, world_arr, p3, AxisAngleQuat(lift_axis, lift_eff * 0.28f), 0);
                }
            }
        }
    }
}

int __fastcall HelmetPlacementDetour(void* rider) {
    g_last_helmet_tick.store(GetTickCount64());
    const std::uintptr_t rider_addr = reinterpret_cast<std::uintptr_t>(rider);
    const bool is_local = IsLocalPlayerRider(rider_addr);
    std::uintptr_t helmet = 0;
    if (is_local) {
        SafeRead(rider_addr + g_offsets.rider_helmet_actor, helmet);
    }
    t_placing_helmet = helmet;
    const int res = g_orig_helmet_placement(rider);
    t_placing_helmet = 0;
    if (is_local) {
        UpdateRiderArmsVisibility(rider_addr);
    }
    return res;
}

void __fastcall ActorSetWorldMatrixDetour(void* actor, const float* matrix) {
    if (!g_cfg.carry_helmet || g_is_third_person_cam.load() || !g_vr_camera_enabled.load() || !g_xr.IsSessionRunning()
        || t_placing_helmet == 0 || reinterpret_cast<std::uintptr_t>(actor) != t_placing_helmet) {
        g_orig_actor_set_world_matrix(actor, matrix);
        return;
    }

    EyePoseState views[2]{};
    {
        std::lock_guard<std::mutex> lk(g_pose_mutex);
        if (!g_xr.GetLatestViews(views) || !g_has_reference) {
            g_orig_actor_set_world_matrix(actor, matrix);
            return;
        }
    }

    const std::uintptr_t cam = PlayerGraphicsCamera();
    float clean[12]{};
    if (cam == 0 || !ReadCameraWorldTransform(cam, clean)) {
        g_orig_actor_set_world_matrix(actor, matrix);
        return;
    }

    Quat q_center{};
    Vec3 p_center{};
    ComputeRelativePose(views, -1, false, q_center, p_center);
    float tracked_center[12]{};
    ComposeCameraPose(clean, q_center, p_center, tracked_center);

    float carried[12]{};
    std::memcpy(carried, matrix, sizeof(carried));
    CarryWithHead(clean, tracked_center, carried);
    g_orig_actor_set_world_matrix(actor, carried);
}

void EnsureGameWindowFocus(const char* reason) {
    if (!g_game_hwnd || !IsWindow(g_game_hwnd)) return;
    HWND fg = GetForegroundWindow();
    if (fg == g_game_hwnd) {
        Log::Line("[input] Focus (%s): TT3 window already foreground", reason);
        return;
    }
    const DWORD fg_tid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
    const DWORD cur_tid = GetCurrentThreadId();
    bool attached = false;
    if (fg_tid != 0 && fg_tid != cur_tid) {
        attached = (AttachThreadInput(fg_tid, cur_tid, TRUE) != 0);
    }
    AllowSetForegroundWindow(ASFW_ANY);
    ShowWindow(g_game_hwnd, SW_SHOW);
    const BOOL ok = SetForegroundWindow(g_game_hwnd);
    BringWindowToTop(g_game_hwnd);
    SetFocus(g_game_hwnd);
    if (attached) {
        AttachThreadInput(fg_tid, cur_tid, FALSE);
    }
    Log::Line("[input] Focus (%s): SetForegroundWindow=%d fg_now_tt3=%d",
              reason, ok ? 1 : 0, (GetForegroundWindow() == g_game_hwnd) ? 1 : 0);
}

// Set when the game is exiting / its swapchain or device is going away: no more XR frames.
std::atomic<bool> g_xr_submit_stopped{false};
IDXGISwapChain* g_present_swapchain = nullptr;  // identity only, never dereferenced after change
ID3D11Device* g_present_device = nullptr;       // identity only
HWND g_present_hwnd = nullptr;

void StopVrSubmission(const char* why, bool on_render_thread = true) {
    if (g_xr_submit_stopped.exchange(true)) return;
    DisableCrashDiagnosticsForExit();
    g_xr.StopForShutdown(why, on_render_thread);
    g_active_swapchain = nullptr;
    g_dual_left_captured = false;
    g_dual_ready = false;
    g_input.ReleaseVirtualPad();
    Log::Line("[vr] Stopped VR frame submission: %s", why);
}

HRESULT STDMETHODCALLTYPE PresentDetour(IDXGISwapChain* pSwapChain, UINT SyncInterval, UINT Flags) {
    if (t_in_present || !g_cfg.enabled) {
        return g_orig_present(pSwapChain, SyncInterval, Flags);
    }
    t_in_present = true;

    if (!g_xr_submit_stopped.load()) {
        // Game window closed / destroyed -> the game is shutting down.
        if (g_present_hwnd && !IsWindow(g_present_hwnd)) {
            StopVrSubmission("game window closed");
        }
        // A different swapchain or device presented: the previous one is being torn down
        // (device reset with recreation, device lost). Drop cached pointers to it.
        ID3D11Device* sc_dev = nullptr;
        if (SUCCEEDED(pSwapChain->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&sc_dev))) && sc_dev) {
            sc_dev->Release();
        }
        if (g_present_swapchain && (g_present_swapchain != pSwapChain || (sc_dev && g_present_device && sc_dev != g_present_device))) {
            Log::Line("[dx11] Present on a new swapchain/device (%p -> %p); dropping cached swapchain state",
                      static_cast<void*>(g_present_swapchain), static_cast<void*>(pSwapChain));
            g_active_swapchain = nullptr;
            g_dual_left_captured = false;
            g_dual_ready = false;
            g_vr_resize_triggered.store(false);
        }
        if (sc_dev && FAILED(sc_dev->GetDeviceRemovedReason())) {
            StopVrSubmission("D3D11 device removed");
        }
        g_present_swapchain = pSwapChain;
        if (sc_dev) g_present_device = sc_dev;
    }

    if (g_xr_submit_stopped.load()) {
        g_active_swapchain = nullptr;
        t_in_present = false;
        return g_orig_present(pSwapChain, SyncInterval, Flags);
    }
    g_active_swapchain = pSwapChain;

    if (!g_game_hwnd) {
        DXGI_SWAP_CHAIN_DESC scd{};
        if (SUCCEEDED(pSwapChain->GetDesc(&scd)) && scd.OutputWindow) {
            g_game_hwnd = scd.OutputWindow;
            g_present_hwnd = scd.OutputWindow;
            Log::Line("[input] Captured TT3 OutputWindow HWND=%p", static_cast<void*>(g_game_hwnd));
        }
    }

    if (!g_xr.IsInitialized()) {
        ID3D11Device* dev = nullptr;
        if (SUCCEEDED(pSwapChain->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&dev))) && dev) {
            ID3D11DeviceContext* ctx = nullptr;
            dev->GetImmediateContext(&ctx);
            if (ctx) {
                g_xr.Initialize(g_exe_dir, dev, ctx);
                ctx->Release();
            }
            dev->Release();
        }
    }

    UINT effective_sync = SyncInterval;
    if (g_xr.IsInitialized()) {
        g_xr.PollEvents();
        if (g_xr.ConsumeFocusJustEntered()) {
            EnsureGameWindowFocus("xr_focused");
        }
        if (g_focus_requested.exchange(false)) {
            EnsureGameWindowFocus("auto_or_recenter");
        }
    }
    if (g_xr.ConsumeSessionLost()) {
        // OpenXR session/instance lost (e.g. Virtual Desktop disconnected): drop back to
        // normal desktop rendering and let the real gamepad through until VR reconnects.
        g_input.ReleaseVirtualPad();
        if (g_menu.IsOpen()) g_menu.Toggle(nullptr);
        g_main_view_rendered_this_frame.store(false);
        g_vr_resize_triggered.store(false);
        g_last_auto_gameplay = false;
        g_was_cinema_mode = true;
        g_has_reference = false;
        g_recentered_in_gameplay = false;
        if (g_cfg.auto_switch_vr) {
            g_manual_override_active.store(false);
            g_vr_camera_enabled.store(false);
        }
        Log::Line("[vr] OpenXR session lost; rendering normally to the desktop until the headset reconnects");
    }
    if (!g_xr.IsSessionRunning()) {
        // No running VR session (headset not detected yet, or session stopped): make sure
        // stale Quest controller / menu-suppression state never blocks the real gamepad.
        g_input.ReleaseVirtualPad();
    }
    if (!g_xr_submit_stopped.load() && g_xr.IsInitialized() && g_xr.IsSessionRunning()) {
            if (g_xr.Device() && g_xr.Context()) {
            }
            const int trace_p = g_trace_present_n.fetch_add(1);
            const bool rendered_3d = g_main_view_rendered_this_frame.exchange(false);
            if (trace_p < 5) {
                Log::Line("[trace] Present#%d enter (vr_cam=%d rendered_3d=%d stereo=%d)",
                          trace_p, g_vr_camera_enabled.load() ? 1 : 0, rendered_3d ? 1 : 0, g_cfg.stereo_mode);
            }
            UpdateAutoSwitch();
            UpdateAutoQualityAndSpeed();
            TickGameAntiAliasingTransition(rendered_3d);
            {
                const ULONGLONG now_aa = GetTickCount64();
                if (now_aa - g_last_game_aa_check_tick >= 1000) {
                    g_last_game_aa_check_tick = now_aa;
                    EnsureGameAntiAliasing("periodic", g_detect_ux_menu_open.load());
                }
            }

            // Controller state, VR Menu toggle (L3+R3), menu update, immersive steering & haptics
            const XrControllerState ctrl = g_xr.GetControllerState();
            EyePoseState views[2]{};
            bool views_ok = false;
            {
                std::lock_guard<std::mutex> lk(g_pose_mutex);
                views_ok = g_xr.GetLatestViews(views);
                if (views_ok) UpdateRecenterIfNeeded(views);
            }

            const bool stick_combo = ctrl.left_stick_click && ctrl.right_stick_click;
            if (stick_combo && !g_prev_stick_combo) {
                g_menu.Toggle(views_ok ? views : nullptr);
                g_input.NotifyMenuToggled();
                Log::Line("[menu] VR Settings Menu -> %s (L3+R3)", g_menu.IsOpen() ? "OPEN" : "CLOSED");
            }
            g_prev_stick_combo = stick_combo;

            if (g_menu.IsOpen()) {
                if (views_ok) {
                    XrPosef menu_head{};
                    menu_head.position = {0.5f * (views[0].pose.position.x + views[1].pose.position.x),
                                          0.5f * (views[0].pose.position.y + views[1].pose.position.y),
                                          0.5f * (views[0].pose.position.z + views[1].pose.position.z)};
                    menu_head.orientation = views[0].pose.orientation;
                    g_menu.SetHeadPose(menu_head, views[0].valid && views[1].valid);
                }
                const VrMenuActions ma = g_menu.Update(ctrl, g_cfg);
                if (ma.arm_calib_saved) {
                    if (g_has_reference) {
                        for (int h = 0; h < 2; ++h) {
                            const bool pv = (h == 0) ? ctrl.left_pose_valid : ctrl.right_pose_valid;
                            if (pv) {
                                const XrPosef& cp = (h == 0) ? ctrl.left_grip_pose : ctrl.right_grip_pose;
                                const Quat qr{cp.orientation.x, cp.orientation.y, cp.orientation.z, cp.orientation.w};
                                const Quat qc = QuatNormalize(QuatMul(g_ref_inv_yaw, qr));
                                g_ik_arms.ctrl_rest_q[h] = qc;
                                g_ik_arms.has_ctrl_rest[h] = true;
                                g_ik_arms.rest_from_calib[h] = true;
                                Log::Line("[ik_arms] Captured %s straight rest orientation at calibration: q=(%.3f,%.3f,%.3f,%.3f)",
                                          h == 0 ? "L" : "R", qc.x, qc.y, qc.z, qc.w);
                            }
                        }
                    }
                    const std::wstring ini_p = g_exe_dir + L"\\TT3VR.ini";
                    wchar_t buf[32]{};
                    std::swprintf(buf, 32, L"%.2f", g_cfg.arm_length_scale);
                    WritePrivateProfileStringW(L"Arms", L"ArmLengthScale", buf, ini_p.c_str());
                    std::swprintf(buf, 32, L"%.2f", g_cfg.shoulder_width);
                    WritePrivateProfileStringW(L"Arms", L"ShoulderWidth", buf, ini_p.c_str());
                    WritePrivateProfileStringW(L"Arms", L"ArmLengthCalibrated", g_cfg.arm_length_calibrated ? L"1" : L"0", ini_p.c_str());
                    Log::Line("[arms] Arms calibrated: saved ArmLengthScale=%.2f ShoulderWidth=%.2f to TT3VR.ini (other keys untouched)",
                              g_cfg.arm_length_scale, g_cfg.shoulder_width);
                }
                if (ma.arm_calib_haptic) g_arm_calib_pulse_until = GetTickCount64() + 220;
                if (ma.show_controls_tip_requested) {
                    g_tip_active = true;
                    g_tip_start_tick = GetTickCount64();
                }
                if (ma.recenter_requested) {
                    g_recenter_requested.store(true);
                    g_focus_requested.store(true);
                }
                if (ma.config_changed) {
                    g_input.UpdateConfig(g_cfg);
                    static float applied_scale = -1.0f;
                    if (applied_scale < 0.0f) applied_scale = g_cfg.render_scale;
                    if (!g_cfg.auto_quality && g_auto_render_scale_override > 0.1f) {
                        g_auto_render_scale_override = 0.0f;
                        g_vr_resize_triggered.store(false);
                        g_pending_render_scale_change.store(true);
                    }
                    if (std::fabs(applied_scale - g_cfg.render_scale) > 0.001f) {
                        applied_scale = g_cfg.render_scale;
                        g_auto_render_scale_override = 0.0f;
                        g_vr_resize_triggered.store(false);  // Present re-checks size and calls SetDeviceResetNeeded
                        g_pending_render_scale_change.store(true);
                        Log::Line("[menu] RenderScale -> %.2f; render resolution will be re-applied at next safe reset", g_cfg.render_scale);
                    }
                    if (g_cfg.auto_switch_vr) {
                        g_manual_override_active.store(false);
                    }
                    if (g_cfg.game_anti_aliasing != g_desired_game_aa.load()) {
                        g_desired_game_aa.store(g_cfg.game_anti_aliasing);
                        EnsureGameAntiAliasing("vr-menu", false);
                    }
                }
                if (ma.save_requested) {
                    SaveVrConfig(g_exe_dir + L"\\TT3VR.ini", g_cfg);
                    Log::Line("[config] Saved settings from VR Menu to TT3VR.ini");
                    Log::Line("[config] saved ArmMode=%s HandsVisible=%d ArmsVisible=%d GrabBars=%d RenderScale=%.2f AutoQuality=%d GameAA=%s",
                              g_cfg.arm_mode == 2 ? "ingame_tracked" : "ingame", g_cfg.hands_visible ? 1 : 0,
                              g_cfg.arms_visible ? 1 : 0, g_cfg.grab_bars ? 1 : 0,
                              g_cfg.render_scale, g_cfg.auto_quality ? 1 : 0, GameAaName(g_cfg.game_anti_aliasing));
                }
                if (!g_menu.IsOpen()) {
                    g_input.NotifyMenuToggled();
                }
            }

            Quat hmd_q{};
            Vec3 hmd_p{};
            if (views_ok && g_has_reference) {
                ComputeRelativePose(views, -1, false, hmd_q, hmd_p);
            }
            if (views_ok) {
                XrPosef head{};
                head.position = {0.5f * (views[0].pose.position.x + views[1].pose.position.x),
                                 0.5f * (views[0].pose.position.y + views[1].pose.position.y),
                                 0.5f * (views[0].pose.position.z + views[1].pose.position.z)};
                head.orientation = views[0].pose.orientation;
                g_input.SetHeadPose(head, views[0].valid && views[1].valid);
            }
            g_input.UpdateFrame(ctrl, hmd_q, hmd_p, g_ref_inv_yaw, g_menu.IsOpen(), g_vr_camera_enabled.load());
            {
                VrInput::GrabState gs_ik{};
                g_input.GetGrabState(gs_ik);
                std::lock_guard<std::mutex> lk(g_pose_mutex);
                g_latest_ctrl_for_ik = ctrl;
                g_latest_grab_for_ik = gs_ik;
            }

            const bool use_cinema = !g_vr_camera_enabled.load() || !rendered_3d;
            if (use_cinema != g_was_cinema_mode) {
                g_was_cinema_mode = use_cinema;
                g_has_smooth_cam = false;
                if (use_cinema) g_haptics.Reset();
                Log::Line("[vr] Display layer -> %s",
                          use_cinema ? "Cinema Quad (16:9 menu/2D)" : "Stereo 3D Projection");
            }

            // Frame delta time for telemetry haptics & comfort vignette
            if (g_qpf.QuadPart == 0) QueryPerformanceFrequency(&g_qpf);
            LARGE_INTEGER now_qpc{};
            QueryPerformanceCounter(&now_qpc);
            float dt_sec = 0.0111f;
            if (g_last_present_qpc.QuadPart != 0 && g_qpf.QuadPart > 0) {
                dt_sec = static_cast<float>(now_qpc.QuadPart - g_last_present_qpc.QuadPart)
                       / static_cast<float>(g_qpf.QuadPart);
            }
            g_last_present_qpc = now_qpc;

            float x_left = 0.0f, x_right = 0.0f;
            g_input.GetHapticAmplitudes(x_left, x_right);
            float h_left = x_left, h_right = x_right;
            g_haptics.Update(dt_sec, !use_cinema, g_last_bike_world, g_has_bike_world,
                             g_input.LastThrottle(), g_input.LastBrake(),
                             x_left, x_right, g_cfg, h_left, h_right);
            if (GetTickCount64() < g_arm_calib_pulse_until) {
                h_left = std::max(h_left, 0.6f);
                h_right = std::max(h_right, 0.6f);
            }
            g_xr.SetHapticRumble(h_left, h_right);

            // Feature 4: Dynamic speed/turn comfort vignette
            float vignette_now = 0.0f;
            if (!use_cinema && g_cfg.vignette_strength > 0.001f) {
                const float spd_f = std::clamp((g_haptics.SpeedKmh() - 35.0f) / 180.0f, 0.0f, 1.0f);
                const float turn_f = g_haptics.TurnIntensity();
                vignette_now = g_cfg.vignette_strength * std::clamp(0.18f + 0.55f * spd_f + 0.45f * turn_f, 0.0f, 1.0f);
            }

            // Feature 2: Separated HUD Quad Layer pose (dash or floating in LOCAL space)
            HandsRenderParams hands_params{};
            VrInput::GrabState grab_state{};
            g_input.GetGrabState(grab_state);
            // Simple VR boxes removed: VrHandsRenderer is permanently disabled (hands_params.visible = false).
            (void)grab_state;

            const uint32_t* overlay_rgba = nullptr;
            uint32_t overlay_w = 0, overlay_h = 0;
            const XrPosef* overlay_pose = nullptr;
            float overlay_width_m = 1.25f;
            bool overlay_head_locked = false;
            XrPosef head_overlay_pose{};
            head_overlay_pose.orientation = {0.0f, 0.0f, 0.0f, 1.0f};
            {
                const ULONGLONG tip_now = GetTickCount64();
                if (!g_cfg.first_run_tip_shown && !g_tip_auto_triggered && !g_menu.IsOpen()) {
                    g_tip_auto_triggered = true;
                    g_tip_active = true;
                    g_tip_start_tick = tip_now;
                }
                if (g_tip_active) {
                    const bool any_btn = ctrl.btn_a || ctrl.btn_b || ctrl.btn_x || ctrl.btn_y || ctrl.btn_menu
                                      || ctrl.left_stick_click || ctrl.right_stick_click
                                      || ctrl.left_trigger > 0.5f || ctrl.right_trigger > 0.5f;
                    const bool grace_done = (tip_now - g_tip_start_tick) >= 400;
                    if (g_menu.IsOpen() || (tip_now - g_tip_start_tick) >= 8000 || (grace_done && any_btn)) {
                        g_tip_active = false;
                        if (!g_cfg.first_run_tip_shown) {
                            g_cfg.first_run_tip_shown = true;
                            const std::wstring ini_p = g_exe_dir + L"\\TT3VR.ini";
                            WritePrivateProfileStringW(L"VR", L"FirstRunTipShown", L"1", ini_p.c_str());
                            Log::Line("[menu] First-run controls tip dismissed; saved FirstRunTipShown=1");
                        }
                    }
                }
            }
            if (!use_cinema && !g_is_third_person_cam.load()
                && g_cfg.arm_mode == 2 && !g_cfg.arm_length_calibrated
                && !g_arm_calib_auto_prompted && !g_menu.IsOpen() && views_ok) {
                g_arm_calib_auto_prompted = true;
                g_menu.OpenArmCalibration(views);
                Log::Line("[arms] Auto-opening arm-length calibration prompt (ArmMode=ingame_tracked, uncalibrated)");
            }
            if (g_menu.IsOpen()) {
                overlay_rgba = g_menu.Render(g_cfg, !use_cinema, g_last_state_reason);
                overlay_w = VrMenu::kWidth;
                overlay_h = VrMenu::kHeight;
                overlay_pose = &g_menu.OverlayPose();
            } else if (g_tip_active) {
                overlay_rgba = g_menu.RenderControlsTip(overlay_w, overlay_h);
                head_overlay_pose.position = {0.0f, -0.18f, -1.25f};
                overlay_pose = &head_overlay_pose;
                overlay_width_m = 0.88f;
                overlay_head_locked = true;
            } else if (g_cfg.show_fps_overlay) {
                static ULONGLONG last_fps_draw = 0;
                static const uint32_t* cached_fps_rgba = nullptr;
                static uint32_t cached_fps_w = 0, cached_fps_h = 0;
                const ULONGLONG fps_now = GetTickCount64();
                if (!cached_fps_rgba || (fps_now - last_fps_draw) >= 250) {
                    last_fps_draw = fps_now;
                    cached_fps_rgba = g_menu.RenderFpsHud(
                        static_cast<float>(g_xr.LastFps()),
                        static_cast<float>(g_xr.LastCpuFrameMs()),
                        static_cast<float>(g_xr.LastGpuGameMs()),
                        cached_fps_w, cached_fps_h);
                }
                overlay_rgba = cached_fps_rgba;
                overlay_w = cached_fps_w;
                overlay_h = cached_fps_h;
                head_overlay_pose.position = {-0.40f, 0.30f, -1.25f};
                overlay_pose = &head_overlay_pose;
                overlay_width_m = 0.30f;
                overlay_head_locked = true;
            }

            ID3D11Texture2D* bb = nullptr;
            if (SUCCEEDED(pSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&bb))) && bb) {
                int eye = 0;
                EyePoseState pose{};
                {
                    std::lock_guard<std::mutex> lk(g_pose_mutex);
                    eye = g_rendered_eye;
                    pose = g_rendered_pose;
                }
                if (g_cfg.force_vr_resolution && g_cfg.cinema_resolution == 0) {
                    // CinemaResolution=vr (default): the VR render size is forced from startup in every
                    // DeviceReset. Only if the backbuffer is still not at that size (e.g. OpenXR came up
                    // after the startup reset) ask for a reset, and only while NOT riding in stereo VR
                    // (cinema / menus / loading), never with dual stereo active.
                    static ULONGLONG last_reset_req = 0;
                    static bool logged_skip_in_vr = false;
                    D3D11_TEXTURE2D_DESC bbd{};
                    bb->GetDesc(&bbd);
                    int target_w = 0, target_h = 0;
                    if (ComputeTargetVrRenderSize(target_w, target_h) && bbd.Width > 640) {
                        const bool is_vr_size = static_cast<int>(bbd.Width) == target_w && static_cast<int>(bbd.Height) == target_h;
                        const bool need_post_switch_reinit = !g_post_switch_reinit_done.load() && g_detect_in_race_level.load();
                        const bool need_scale_reset = !is_vr_size || g_pending_render_scale_change.load();
                        if (!need_scale_reset && !need_post_switch_reinit) {
                            g_vr_resize_triggered.store(true);
                            logged_skip_in_vr = false;
                        } else {
                            const bool safe_point = use_cinema || !g_vr_camera_enabled.load()
                                                 || g_detect_loading_active.load() > 0;
                            const ULONGLONG now_rs = GetTickCount64();
                            if (!safe_point) {
                                if (!logged_skip_in_vr && need_scale_reset) {
                                    logged_skip_in_vr = true;
                                    Log::Line("[vr] Backbuffer %ux%u differs from VR target %dx%d during stereo VR; not resizing mid-ride",
                                              bbd.Width, bbd.Height, target_w, target_h);
                                }
                            } else if ((last_reset_req == 0 || now_rs - last_reset_req > 2000)
                                       && g_get_video_device && g_set_device_reset_needed && !ResetBusy()) {
                                void* vdev = g_get_video_device();
                                if (vdev) {
                                    last_reset_req = now_rs;
                                    g_dual_ready = false;
                                    g_dual_left_captured = false;
                                    g_reset_pending_tick.store(now_rs);
                                    g_reset_pending.store(true);
                                    g_pending_render_scale_change.store(false);
                                    logged_skip_in_vr = false;
                                    Log::Line("[vr] Triggering PlayAll DeviceReset (safe point, cinema=%d loading=%d reinit=%d): backbuffer %ux%u, VR target %dx%d",
                                              use_cinema ? 1 : 0, g_detect_loading_active.load(), need_post_switch_reinit ? 1 : 0,
                                              bbd.Width, bbd.Height, target_w, target_h);
                                    g_set_device_reset_needed(vdev, nullptr);
                                    if (need_post_switch_reinit) {
                                        g_post_switch_reinit_done.store(true);
                                        Log::Line("[render] applied post-switch reinit");
                                    }
                                }
                            }
                        }
                    }
                } else if (g_cfg.force_vr_resolution) {
                    // CinemaResolution=desktop (legacy 4a704df): desktop size in cinema, VR size in stereo.
                    // Kept only as an opt-in; the runtime resize crashed on 23 Dec.
                    static bool applied_vr_res = false;
                    static ULONGLONG last_reset_req = 0;
                    const bool want_vr_res = g_vr_camera_enabled.load() && !use_cinema;
                    D3D11_TEXTURE2D_DESC bbd{};
                    bb->GetDesc(&bbd);
                    int target_w = 0, target_h = 0;
                    const ULONGLONG now_rs = GetTickCount64();
                    if (want_vr_res != applied_vr_res) {
                        applied_vr_res = want_vr_res;
                        last_reset_req = 0;
                        g_vr_resize_triggered.store(false);
                    }
                    if (ComputeTargetVrRenderSize(target_w, target_h) && bbd.Width > 640) {
                        const bool is_vr_size = static_cast<int>(bbd.Width) == target_w && static_cast<int>(bbd.Height) == target_h;
                        bool need_reset = false;
                        if (want_vr_res) {
                            if (is_vr_size) g_vr_resize_triggered.store(true);
                            else need_reset = true;
                        } else if (is_vr_size && target_w != target_h) {
                            need_reset = true;
                        }
                        if (need_reset && (last_reset_req == 0 || now_rs - last_reset_req > 2000)
                            && g_get_video_device && g_set_device_reset_needed) {
                            void* vdev = g_get_video_device();
                            if (vdev) {
                                last_reset_req = now_rs;
                                g_vr_resize_triggered.store(true);
                                g_dual_ready = false;
                                g_dual_left_captured = false;
                                g_reset_pending_tick.store(now_rs);
                                g_reset_pending.store(true);
                                Log::Line("[vr] Triggering PlayAll DeviceReset (%s): backbuffer %ux%u, VR target %dx%d",
                                          want_vr_res ? "enter VR" : "back to cinema", bbd.Width, bbd.Height, target_w, target_h);
                                g_set_device_reset_needed(vdev, nullptr);
                            }
                        }
                    }
                }
                const bool submit_dual = (!use_cinema && g_features.dual_stereo_ok && g_dual_left_captured && DualStereoSettled());
                if (trace_p < 5) {
                    Log::Line("[trace] Present#%d submitting (dual=%d cinema=%d hands=%d)",
                              trace_p, submit_dual ? 1 : 0, use_cinema ? 1 : 0,
                              (hands_params.visible || hands_params.arms_visible) ? 1 : 0);
                }
                if (submit_dual) {
                    EyePoseState p0{}, p1{};
                    {
                        std::lock_guard<std::mutex> lk(g_pose_mutex);
                        p0 = g_rendered_poses[0];
                        p1 = g_rendered_poses[1];
                    }
                    g_dual_left_captured = false;
                    g_xr.SubmitDualEyesAndEndFrame(bb, p0, p1,
                                                   g_cfg.fxaa_enabled, g_cfg.sharpen_strength,
                                                   overlay_rgba, overlay_w, overlay_h, overlay_pose,
                                                   vignette_now, &hands_params,
                                                   overlay_width_m, overlay_head_locked);
                } else {
                    g_dual_left_captured = false;
                    g_xr.SubmitEyeAndEndFrame(bb, eye, pose, use_cinema,
                                              g_cfg.fxaa_enabled, g_cfg.sharpen_strength,
                                              overlay_rgba, overlay_w, overlay_h, overlay_pose,
                                              vignette_now, &hands_params,
                                              overlay_width_m, overlay_head_locked);
                }
                if (trace_p < 5) {
                    Log::Line("[trace] Present#%d submit complete", trace_p);
                }
                bb->Release();
            }
            if (g_cfg.disable_game_vsync) {
                effective_sync = 0;
            }
        }

    const HRESULT hr = g_orig_present(pSwapChain, effective_sync, Flags);
    t_in_present = false;
    return hr;
}

// Startup Present hook: the proven v0.4.5 path (dummy D3D11 device -> swapchain vtable -> hook Present).
// v0.4.6 replaced this with a DXGI factory hook, but it called CreateDXGIFactory1 through a
// CreateDXGIFactory2-style signature (flags, riid, out). riid became 0 and the IID pointer was passed
// as the output pointer, so DXGI wrote into read-only .rdata: access violation at startup, the init
// thread died, Present was never hooked and the game stayed in cinema mode (26 Dec 2026).
bool HookDxgiSwapChainPresent() {
    for (int i = 0; i < 100 && !GetModuleHandleW(L"d3d11.dll"); ++i) {
        Sleep(50);
    }
    Sleep(500);

    HWND hwnd = CreateWindowExW(0, L"STATIC", L"TT3VRDummy", WS_OVERLAPPEDWINDOW,
                                0, 0, 8, 8, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!hwnd) {
        Log::Line("[dx11] ERROR: CreateWindowExW failed");
        return false;
    }

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 1;
    sd.BufferDesc.Width = 8;
    sd.BufferDesc.Height = 8;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    IDXGISwapChain* dummy_sc = nullptr;
    ID3D11Device* dummy_dev = nullptr;
    ID3D11DeviceContext* dummy_ctx = nullptr;
    D3D_FEATURE_LEVEL fl{};
    const HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
        nullptr, 0, D3D11_SDK_VERSION,
        &sd, &dummy_sc, &dummy_dev, &fl, &dummy_ctx);

    if (FAILED(hr) || !dummy_sc) {
        Log::Line("[dx11] ERROR: D3D11CreateDeviceAndSwapChain dummy failed hr=0x%08X", static_cast<unsigned>(hr));
        DestroyWindow(hwnd);
        return false;
    }

    void** vtable = *reinterpret_cast<void***>(dummy_sc);
    void* present_addr = vtable[8];

    dummy_sc->Release();
    if (dummy_ctx) dummy_ctx->Release();
    if (dummy_dev) dummy_dev->Release();
    DestroyWindow(hwnd);

    if (MH_CreateHook(present_addr, reinterpret_cast<void*>(&PresentDetour),
                      reinterpret_cast<void**>(&g_orig_present)) != MH_OK
        || MH_EnableHook(present_addr) != MH_OK) {
        Log::Line("[dx11] ERROR: failed to hook IDXGISwapChain::Present at %p", present_addr);
        return false;
    }

    Log::Line("[dx11] SUCCESS: hooked IDXGISwapChain::Present at %p (alongside ReShade dxgi.dll)", present_addr);
    return true;
}

DWORD WINAPI InitThread(LPVOID) {
    g_exe_dir = GetExeDir();
    Log::Open(g_exe_dir + L"\\TT3VR.log");
    InstallCrashDiagnostics(g_exe_dir);
    Log::Line("=== TT3 VR — Native OpenXR + DX11 Mod (v0.4.7: Dual-Stereo, 72 Hz Sweet Spot, Free/Static Arms, Animated Hands, Telemetry Haptics) ===");

    g_cfg = LoadOrCreateVrConfig(g_exe_dir + L"\\TT3VR.ini");
    // When AutoSwitchVrMode=1, start in 2D Cinema Quad (VR camera OFF) until riding gameplay loads!
    g_vr_camera_enabled.store(!g_cfg.auto_switch_vr && g_cfg.enabled);
    g_override_proj.store(g_cfg.allow_projection_toggle ? g_cfg.override_projection : true);
    g_input.UpdateConfig(g_cfg);

    Log::Line("[config] Enabled=%d AutoSwitch=%d WorldScale=%.2f IPDScale=%.2f FovMul=%.2f Seat=(%.2f,%.2f,%.2f) ForceVrRes=%d RenderScale=%.2f FXAA=%d Sharpen=%.2f",
              g_cfg.enabled ? 1 : 0, g_cfg.auto_switch_vr ? 1 : 0,
              g_cfg.world_scale, g_cfg.ipd_scale, g_cfg.fov_multiplier,
              g_cfg.seat_offset_forward, g_cfg.seat_offset_up, g_cfg.seat_offset_right,
              g_cfg.force_vr_resolution ? 1 : 0, g_cfg.render_scale,
              g_cfg.fxaa_enabled ? 1 : 0, g_cfg.sharpen_strength);
    g_xr.SetCinemaCrop16x9(g_cfg.cinema_fit == 0);
    Log::Line("[config] CinemaResolution=%s CinemaFit=%s (vr = VR render size from startup, no mid-game resize)",
              g_cfg.cinema_resolution == 1 ? "desktop" : "vr", g_cfg.cinema_fit == 1 ? "aspect" : "crop");
    Log::Line("[config] Controller=%d Slot=%d OverrideReal=%d Haptics=%.2f LeanTurn=%d Handlebar=%d TwistThr=%d",
              g_cfg.controller_enabled ? 1 : 0, g_cfg.controller_slot,
              g_cfg.controller_override_real_pad ? 1 : 0, g_cfg.haptics_intensity,
              g_cfg.lean_to_turn_enabled ? 1 : 0, g_cfg.handlebar_mode_enabled ? 1 : 0,
              g_cfg.handlebar_twist_throttle ? 1 : 0);
    Log::Line("[config] Steering tune: Handlebar(dz=%.2f deg range=%.1f deg curve=%.2f tau=%.3fs) Lean(dz=%.2f deg range=%.1f deg curve=%.2f sens=%.2f lateral=%.2f tau=%.3fs) OverrideStick=%d",
              g_cfg.handlebar_deadzone_deg, g_cfg.handlebar_range_deg, g_cfg.handlebar_curve, g_cfg.handlebar_smoothing,
              g_cfg.lean_deadzone_deg, g_cfg.lean_range_deg, g_cfg.lean_curve, g_cfg.lean_sensitivity,
              g_cfg.lean_lateral_weight, g_cfg.lean_smoothing, g_cfg.steering_override_stick ? 1 : 0);
    Log::Line("[config] HudMode=%d(d=%.2f,s=%.2f,h=%.2f) Hands=%d(snap=%d) Comfort=(hlock=%.2f,vig=%.2f,shake=%.2f) Haptics=(eng=%.2f,kerb=%.2f,slip=%.2f,land=%.2f)",
              g_cfg.hud_mode, g_cfg.hud_distance, g_cfg.hud_size, g_cfg.hud_height,
              g_cfg.hands_visible ? 1 : 0, g_cfg.hands_snap_to_bars ? 1 : 0,
              g_cfg.horizon_lock, g_cfg.vignette_strength, g_cfg.camera_shake_scale,
              g_cfg.haptics_engine_strength, g_cfg.haptics_kerb_strength,
              g_cfg.haptics_slip_strength, g_cfg.haptics_landing_strength);
    const char* arm_mode_log = (g_cfg.arm_mode == 2) ? "ingame_tracked"
                             : (g_cfg.arm_mode == 1) ? "ingame" : "generated";
    Log::Line("[config] Arms=%d ArmMode=%s GrabBars=%d GripMode=%s Radius=%.2f SteerSens=%.2f SteerRange=%.1f Twist=%d RearBrake=%s ReadyHaptic=%d/%.2f Shoulders=(w%.2f,d%.2f,b%.2f) ArmLen=%.2f GameAA=%s",
              g_cfg.arms_visible ? 1 : 0, arm_mode_log, g_cfg.grab_bars ? 1 : 0,
              g_cfg.grab_grip_mode == 0 ? "hold" : "toggle", g_cfg.grab_radius, g_cfg.grab_steer_sensitivity,
              g_cfg.grab_steer_range_deg, g_cfg.grab_twist_throttle ? 1 : 0, g_cfg.grab_rear_brake.c_str(),
              g_cfg.grab_ready_haptic ? 1 : 0, g_cfg.grab_ready_strength, g_cfg.shoulder_width, g_cfg.shoulder_drop,
              g_cfg.shoulder_back, g_cfg.arm_length_scale, GameAaName(g_cfg.game_anti_aliasing));
    Log::Line("[arms] TwistBrake=%d Deadzone=%.1f deg Range=%.1f deg Strength=%.2f Curve=%.2f (only while GrabTwistThrottle=%d and both hands hold the bar; front brake via left trigger, max with trigger)",
              g_cfg.twist_brake ? 1 : 0, g_cfg.twist_brake_deadzone_deg, g_cfg.twist_brake_range_deg,
              g_cfg.twist_brake_strength, g_cfg.twist_brake_curve, g_cfg.grab_twist_throttle ? 1 : 0);

    if (!g_cfg.enabled) {
        Log::Line("[vr] Disabled in TT3VR.ini; staying dormant");
        return 0;
    }

    HMODULE game_mod = GetModuleHandleW(nullptr);
    PeFingerprint fp{};
    if (!ReadPeFingerprint(game_mod, fp) || !fp.Matches(kSteamProfile_20241212.Fingerprint)) {
        Log::Line("[build] WARNING: TT3.exe fingerprint differs (0x%08X / 0x%08X / 0x%08X); running AOB fallback scanner",
                  fp.TimeDateStamp, fp.SizeOfImage, fp.CheckSum);
    }

    g_offsets = kSteamProfile_20241212.Offsets;
    g_features = VerifyOrResolveOffsets(game_mod, g_offsets);
    if (!g_features.camera_ok) {
        Log::Line("[aob] ERROR: Core camera offsets could not be verified or relocated; staying dormant safely");
        return 0;
    }
    const auto base = reinterpret_cast<std::uintptr_t>(game_mod);
    g_game_base = base;
    if (g_features.aa_cvar_ok) {
        std::int32_t init_aa = -1;
        if (SafeRead(g_game_base + g_offsets.aa_cvar_value_rva, init_aa) && init_aa >= 1 && init_aa <= 3) {
            g_desired_game_aa.store(init_aa);
            g_last_seen_game_aa.store(init_aa);
            Log::Line("[render] startup game AA cvar = %d (%s); keeping as desired", init_aa, GameAaName(init_aa));
        } else {
            const int desired = std::clamp(g_cfg.game_anti_aliasing, 0, 3);
            g_desired_game_aa.store(desired);
            g_last_seen_game_aa.store(init_aa);
            Log::Line("[render] startup game AA cvar = %d; desired from ini = %d (%s)", init_aa, desired, GameAaName(desired));
        }
    }
    auto opt_addr = [base](std::uint32_t rva) -> std::uintptr_t { return rva ? (base + rva) : 0; };
    g_node_transforms_static = opt_addr(g_offsets.node_transforms_ptr_rva);
    g_game_engine_static = opt_addr(g_offsets.game_engine_ptr_rva);
    g_gui_manager_static = opt_addr(g_offsets.gui_manager_ptr_rva);
    g_playall_engine_static = opt_addr(g_offsets.playall_game_engine_ptr_rva);
    g_lock_culling_query = g_offsets.lock_culling_query_rva ? reinterpret_cast<const bool*>(base + g_offsets.lock_culling_query_rva) : nullptr;
    g_set_view_projection = g_offsets.set_view_projection_rva ? reinterpret_cast<SetViewProjectionFn>(base + g_offsets.set_view_projection_rva) : nullptr;
    g_rebuild_frustum = g_offsets.rebuild_frustum_rva ? reinterpret_cast<RebuildFrustumFn>(base + g_offsets.rebuild_frustum_rva) : nullptr;
    g_get_video_device = g_offsets.get_video_device_rva ? reinterpret_cast<GetVideoDeviceFn>(base + g_offsets.get_video_device_rva) : nullptr;
    g_set_device_reset_needed = g_offsets.dx11_set_device_reset_needed_rva ? reinterpret_cast<Dx11SetDeviceResetNeededFn>(base + g_offsets.dx11_set_device_reset_needed_rva) : nullptr;
    g_render_layer_static = opt_addr(g_offsets.render_layer_ptr_rva);
    g_render_layer_flush = g_offsets.render_layer_flush_rva ? reinterpret_cast<RenderLayerFlushFn>(base + g_offsets.render_layer_flush_rva) : nullptr;
    g_render_pass_pool_count_addr = opt_addr(g_offsets.render_pass_pool_count_rva);
    g_dx11_lock_context = g_offsets.dx11_lock_context_rva ? reinterpret_cast<VideoDeviceLockCtxFn>(base + g_offsets.dx11_lock_context_rva) : nullptr;
    g_dx11_unlock_context = g_offsets.dx11_unlock_context_rva ? reinterpret_cast<VideoDeviceLockCtxFn>(base + g_offsets.dx11_unlock_context_rva) : nullptr;
    g_game_context_static = opt_addr(g_offsets.game_context_ptr_rva);
    g_ux_manager_static = opt_addr(g_offsets.ux_manager_ptr_rva);
    g_ktu_get_player = g_offsets.ktu_get_player_rva ? reinterpret_cast<KtuGetPlayerFn>(base + g_offsets.ktu_get_player_rva) : nullptr;
    g_actor_get_world_matrix = g_offsets.actor_get_world_matrix_rva ? reinterpret_cast<ActorGetWorldMatrixFn>(base + g_offsets.actor_get_world_matrix_rva) : nullptr;
    g_aa_cvar_update_value = g_offsets.aa_cvar_update_value_rva ? reinterpret_cast<AaCvarUpdateValueFn>(base + g_offsets.aa_cvar_update_value_rva) : nullptr;
    g_graphic_options_apply = g_offsets.graphic_options_apply_rva ? reinterpret_cast<GraphicOptionsApplyFn>(base + g_offsets.graphic_options_apply_rva) : nullptr;

    if (MH_Initialize() != MH_OK) {
        Log::Line("[hook] ERROR: MH_Initialize failed");
        return 0;
    }

    auto hook = [base](std::uint32_t rva, void* detour, void** orig, const char* name) -> bool {
        if (rva == 0) { Log::Line("[hook] Skipping %s (offset unresolved)", name); return false; }
        void* target = reinterpret_cast<void*>(base + rva);
        if (MH_CreateHook(target, detour, orig) != MH_OK || MH_EnableHook(target) != MH_OK) {
            Log::Line("[hook] ERROR: failed to hook %s at %p", name, target);
            return false;
        }
        Log::Line("[hook] Hooked %s at %p", name, target);
        return true;
    };

    if (!hook(g_offsets.renderer_do_update_rva, reinterpret_cast<void*>(&DoUpdateDetour),
              reinterpret_cast<void**>(&g_orig_do_update), "Renderer::DoUpdate")) return 0;
    if (!hook(g_offsets.init_from_camera_rva, reinterpret_cast<void*>(&InitFromCameraDetour),
              reinterpret_cast<void**>(&g_orig_init_from_camera), "ViewContext::InitFromCamera")) return 0;
    if (g_features.helmet_ok) {
        hook(g_offsets.helmet_placement_rva, reinterpret_cast<void*>(&HelmetPlacementDetour),
             reinterpret_cast<void**>(&g_orig_helmet_placement), "HelmetPlacement");
        hook(g_offsets.actor_set_world_matrix_rva, reinterpret_cast<void*>(&ActorSetWorldMatrixDetour),
             reinterpret_cast<void**>(&g_orig_actor_set_world_matrix), "Actor::SetWorldMatrix");
    }
    if (g_features.ik_arms_ok) {
        hook(g_offsets.ik_hand_update_target_rva, reinterpret_cast<void*>(&IKHandUpdateTargetDetour),
             reinterpret_cast<void**>(&g_orig_ik_hand_update_target), "IKHand::UpdateTarget");
        if (g_offsets.ik_solve_2bones_rva != 0) {
            hook(g_offsets.ik_solve_2bones_rva, reinterpret_cast<void*>(&IKSolve2BonesDetour),
                 reinterpret_cast<void**>(&g_orig_ik_solve_2bones), "IKSimple2BonesSolver::Solve");
        }
    }
    if (!hook(g_offsets.deferred_render_gbuffer_rva, reinterpret_cast<void*>(&RenderGBufferDetour),
              reinterpret_cast<void**>(&g_orig_render_gbuffer), "DeferredRenderLoop::RenderGBuffer (scene detect)")) {
        Log::Line("[hook] WARNING: RenderGBuffer scene-detect hook failed");
    }
    g_set_projection = g_offsets.set_projection_rva ? reinterpret_cast<SetProjectionFn>(base + g_offsets.set_projection_rva) : nullptr;
    if (g_offsets.set_projection_rva != 0) {
        if (hook(g_offsets.set_projection_rva, reinterpret_cast<void*>(&SetProjectionDetour),
                 reinterpret_cast<void**>(&g_orig_set_projection), "ViewTransform::SetProjection")) {
            g_set_projection = g_orig_set_projection;
        }
    }
    if (!hook(g_offsets.deferred_render_loop_render_rva, reinterpret_cast<void*>(&DeferredRenderLoopRenderDetour),
              reinterpret_cast<void**>(&g_orig_drl_render), "DeferredRenderLoop::Render")) {
        Log::Line("[hook] WARNING: DeferredRenderLoop::Render hook failed; dual-eye stereo will fall back to AFR");
    }
    // Note: VRS (RenderGBuffer / ToneMapper::Render) and HUD (HudRenderer::Render / OMSetRenderTargets)
    if (g_cfg.force_vr_resolution) {
        hook(g_offsets.dx11_device_reset_window_rva, reinterpret_cast<void*>(&Dx11DeviceResetWindowDetour),
             reinterpret_cast<void**>(&g_orig_dx11_device_reset_window), "VideoDeviceDX11Windows::DeviceReset");
        hook(g_offsets.get_window_client_size_rva, reinterpret_cast<void*>(&GetWindowClientSizeDetour),
             reinterpret_cast<void**>(&g_orig_get_window_client_size), "GetWindowClientSize");
    }

    if (g_cfg.controller_enabled) {
        g_input.InstallXInputHooks();
    }

    HookDxgiSwapChainPresent();
    return 0;
}

}  // namespace

void InitializeVrMod() {
    if (!IsTargetGameProcess()) return;

    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                       reinterpret_cast<LPCWSTR>(&InitializeVrMod), &self);

    HANDLE thread = CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    if (thread) CloseHandle(thread);
}

// Process exit: stop submitting without touching D3D/XR objects (called from the crash handler
// on normal termination and from DLL_PROCESS_DETACH).
void NotifyProcessExiting() {
    g_xr_submit_stopped.store(true);
    DisableCrashDiagnosticsForExit();
    g_active_swapchain = nullptr;
}

}  // namespace tt3_vr
