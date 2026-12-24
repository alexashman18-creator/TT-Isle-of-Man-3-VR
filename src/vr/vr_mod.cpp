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
#include "vr/vr_foveated.h"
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

DoUpdateFn g_orig_do_update = nullptr;
InitFromCameraFn g_orig_init_from_camera = nullptr;
SetViewProjectionFn g_set_view_projection = nullptr;
RebuildFrustumFn g_rebuild_frustum = nullptr;
HelmetPlacementFn g_orig_helmet_placement = nullptr;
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
ToneMapperRenderFn g_orig_tonemapper_render = nullptr;
HudRendererRenderFn g_orig_hud_render = nullptr;
OMSetRenderTargetsFn g_orig_om_set_rt = nullptr;
KtuGetPlayerFn g_ktu_get_player = nullptr;
ActorGetWorldMatrixFn g_actor_get_world_matrix = nullptr;
std::uintptr_t g_game_base = 0;
void* g_om_set_rt_target = nullptr;
bool g_om_set_rt_created = false;
bool g_om_set_rt_hooked = false;
bool g_vrs_hooks_created = false;
bool g_vrs_hooks_enabled = false;
bool g_hud_hook_created = false;
bool g_hud_hook_enabled = false;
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
VrFoveated g_foveated;
VrHapticsSynth g_haptics;
bool g_foveated_init_attempted = false;
// AutoQuality only adjusts RenderScale (floor 0.85, ceiling 1.00) at safe reset points; never VRS.
ULONGLONG g_auto_quality_last_step = 0;
ULONGLONG g_auto_scale_last_step = 0;
int g_auto_over_budget_ticks = 0;
int g_auto_under_budget_ticks = 0;
float g_bike_speed_mps = 0.0f;
float g_prev_bike_pos[3] = {0.0f, 0.0f, 0.0f};
ULONGLONG g_prev_bike_pos_tick = 0;
bool g_has_prev_bike_pos = false;

// Feature 2: Offscreen HUD capture target
ID3D11Texture2D* g_hud_tex = nullptr;
ID3D11RenderTargetView* g_hud_rtv = nullptr;
ID3D11ShaderResourceView* g_hud_srv = nullptr;
uint32_t g_hud_w = 0;
uint32_t g_hud_h = 0;
bool g_hud_cleared_this_frame = false;
bool g_hud_captured_this_frame = false;
bool g_logged_hud_active = false;
thread_local ID3D11RenderTargetView* t_redirect_hud_rtv = nullptr;
thread_local bool t_in_drl_pass = false;
thread_local int t_current_eye = 0;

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
float g_dual_clean_cam[12]{};
float g_dual_orig_proj[16]{};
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

const char* GameAaName(int mode) {
    static const char* kNames[4] = {"Off", "FXAA", "TAA", "FXAA_TAA"};
    return kNames[std::clamp(mode, 0, 3)];
}

void EnsureGameAntiAliasing(const char* reason, bool allow_user_change) {
    if (!g_game_base || !g_offsets.aa_cvar_value_rva) return;
    const std::uintptr_t addr = g_game_base + g_offsets.aa_cvar_value_rva;
    std::int32_t cur = -1;
    if (!SafeRead(addr, cur) || cur < 0 || cur > 3) return;

    const int prev_seen = g_last_seen_game_aa.exchange(cur);
    int desired = std::clamp(g_desired_game_aa.load(), 0, 3);

    if (allow_user_change && prev_seen >= 0 && cur != prev_seen) {
        // User changed AA inside the game's own options menu; respect their choice.
        g_desired_game_aa.store(cur);
        g_cfg.game_anti_aliasing = cur;
        Log::Line("[render] game AA changed in game menu: %d -> %d (%s)", prev_seen, cur, GameAaName(cur));
        return;
    }

    if (cur != desired) {
        if (SafeWrite(addr, static_cast<std::int32_t>(desired))) {
            g_last_seen_game_aa.store(desired);
            Log::Line("[render] game AA re-asserted %d -> %d (%s, %s)", cur, desired, GameAaName(desired), reason);
            cur = desired;
        }
    }
    if (std::strcmp(reason, "post-reset") == 0) {
        Log::Line("[render] game AA = %d (%s)", cur, GameAaName(cur));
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
        // Third-person chase cameras: build clean parallel stereo directly around the game's
        // chase camera transform using natural 1.0x real-world IPD along the head/camera right
        // vector (no IPDScale exaggeration, no cockpit SeatOffset, small comfortable head translation).
        Vec3 rot_eye{0.0f, 0.0f, 0.0f};
        if (eye_or_center >= 0) {
            float real_ipd = 0.064f;
            if (g_cfg.ipd_override > 0.0f) {
                real_ipd = g_cfg.ipd_override;
            } else {
                const float dx = views[1].pose.position.x - views[0].pose.position.x;
                const float dy = views[1].pose.position.y - views[0].pose.position.y;
                const float dz = views[1].pose.position.z - views[0].pose.position.z;
                const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (d >= 0.045f && d <= 0.085f) real_ipd = d;
            }
            const float half = (eye_or_center == 1 ? +0.5f : -0.5f) * real_ipd;
            const Vec3 right = QuatRotate(out_q, {1.0f, 0.0f, 0.0f});
            rot_eye = {right.x * half, right.y * half, right.z * half};
        }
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
                           bool is_third_person) {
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
    g_set_view_projection(reinterpret_cast<void*>(transform), view_mat, proj);

    const float eye_pos[3] = {tracked[3], tracked[7], tracked[11]};
    std::memcpy(reinterpret_cast<void*>(view_addr + g_offsets.view_eye), eye_pos, sizeof(eye_pos));
    if (g_lock_culling_query && !*g_lock_culling_query) {
        std::memcpy(reinterpret_cast<void*>(view_addr + g_offsets.view_culling_eye), eye_pos, sizeof(eye_pos));
    }
    g_rebuild_frustum(reinterpret_cast<void*>(view_addr));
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

struct RetiredHudTarget { IUnknown* ptr; ULONGLONG tick; };
RetiredHudTarget g_retired_hud[24]{};
int g_retired_hud_n = 0;

void RetireHudTarget(IUnknown* p) {
    if (!p) return;
    if (g_retired_hud_n >= 24) {
        // Extremely unlikely: flush the oldest.
        if (g_retired_hud[0].ptr) g_retired_hud[0].ptr->Release();
        for (int i = 1; i < g_retired_hud_n; ++i) g_retired_hud[i - 1] = g_retired_hud[i];
        --g_retired_hud_n;
    }
    g_retired_hud[g_retired_hud_n++] = {p, GetTickCount64()};
}

void PumpRetiredHudTargets() {
    const ULONGLONG now = GetTickCount64();
    int w = 0;
    for (int i = 0; i < g_retired_hud_n; ++i) {
        if (now - g_retired_hud[i].tick >= 1000) {
            if (g_retired_hud[i].ptr) g_retired_hud[i].ptr->Release();
        } else {
            g_retired_hud[w++] = g_retired_hud[i];
        }
    }
    g_retired_hud_n = w;
}

bool EnsureHudCaptureTarget(uint32_t w, uint32_t h) {
    if (w < 64 || h < 64) return false;
    if (g_hud_rtv && g_hud_srv && g_hud_w == w && g_hud_h == h) return true;
    // Deferred destruction: keep the old target alive for a few frames (see PumpRetiredHudTargets).
    RetireHudTarget(g_hud_srv);
    RetireHudTarget(g_hud_rtv);
    RetireHudTarget(g_hud_tex);
    g_hud_srv = nullptr;
    g_hud_rtv = nullptr;
    g_hud_tex = nullptr;
    g_hud_w = g_hud_h = 0;

    ID3D11Device* dev = g_xr.Device();
    if (!dev) return false;

    D3D11_TEXTURE2D_DESC td{};
    td.Width = w;
    td.Height = h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

    if (FAILED(dev->CreateTexture2D(&td, nullptr, &g_hud_tex)) || !g_hud_tex) return false;
    if (FAILED(dev->CreateRenderTargetView(g_hud_tex, nullptr, &g_hud_rtv)) || !g_hud_rtv) {
        g_hud_tex->Release(); g_hud_tex = nullptr;
        return false;
    }
    if (FAILED(dev->CreateShaderResourceView(g_hud_tex, nullptr, &g_hud_srv)) || !g_hud_srv) {
        g_hud_rtv->Release(); g_hud_rtv = nullptr;
        g_hud_tex->Release(); g_hud_tex = nullptr;
        return false;
    }
    g_hud_w = w;
    g_hud_h = h;
    Log::Line("[hud] Created offscreen HUD capture target: %ux%u RGBA8", w, h);
    return true;
}

thread_local bool t_in_om_set_rt = false;

void STDMETHODCALLTYPE OMSetRenderTargetsDetour(ID3D11DeviceContext* ctx,
                                                UINT num_views,
                                                ID3D11RenderTargetView* const* rtvs,
                                                ID3D11DepthStencilView* dsv) {
    if (t_in_om_set_rt) {
        g_orig_om_set_rt(ctx, num_views, rtvs, dsv);
        return;
    }
    t_in_om_set_rt = true;
    if (t_redirect_hud_rtv && num_views >= 1 && rtvs && rtvs[0]) {
        ID3D11RenderTargetView* redir[1] = {t_redirect_hud_rtv};
        g_orig_om_set_rt(ctx, 1, redir, nullptr);
    } else {
        g_orig_om_set_rt(ctx, num_views, rtvs, dsv);
    }
    t_in_om_set_rt = false;
}

void __fastcall RenderGBufferDetour(void* self, void* rl, const void* rci, const void* vis_mode, bool b) {
    g_last_gbuffer_tick.store(GetTickCount64());
    g_gbuffer_seen_this_frame.store(true);
    const int n = g_trace_gbuffer_n.fetch_add(1);
    if (n < 3) {
        Log::Line("[trace] RenderGBuffer#%d enter (vis_mode=%p in_drl=%d fov=%d)",
                  n, vis_mode, t_in_drl_pass ? 1 : 0, g_cfg.foveated_mode);
    }
    g_orig_render_gbuffer(self, rl, rci, vis_mode, b);
    if (n < 3) {
        Log::Line("[trace] RenderGBuffer#%d exit", n);
    }
}

void __fastcall ToneMapperRenderDetour(void* self, void* src, void* dst, const void* rc, std::uint16_t cam_idx, const void* desc) {
    const int n = g_trace_tonemap_n.fetch_add(1);
    if (n < 3) {
        Log::Line("[trace] ToneMapper#%d enter (vrs_active=%d)", n, g_foveated.IsActive() ? 1 : 0);
    }
    if (g_foveated.IsActive()) {
        FlushPlayAllRenderLayer();
        g_foveated.EndScenePass(g_xr.Context());
    }
    g_orig_tonemapper_render(self, src, dst, rc, cam_idx, desc);
    if (n < 3) {
        Log::Line("[trace] ToneMapper#%d exit", n);
    }
}

void __fastcall HudRendererRenderDetour(void* self, void* rt, void* list, void* loop,
                                        void* ctx, const void* cam_desc, int flags, bool b);

void SyncFeatureHooks(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    // 1. NVAPI VRS Foveated Rendering: initialize NVAPI VRS so we can bind it per-eye ONLY at
    // clean DeferredRenderLoop boundaries under VideoDeviceDX11::LockContext (no mid-graph hooks).
    if (g_cfg.foveated_mode > 0 && !g_foveated_init_attempted && dev) {
        g_foveated_init_attempted = true;
        if (g_foveated.Initialize(dev)) {
            Log::Line("[foveated] Safe boundary NVAPI VRS ready (mode=%d; bound per-eye under LockContext)", g_cfg.foveated_mode);
        }
    }
    const bool want_vrs = kAllowUnsafeMidFrameD3D && (g_cfg.foveated_mode > 0);
    if (want_vrs && !g_vrs_hooks_enabled && g_game_base != 0) {
        if (!g_foveated_init_attempted && dev) {
            g_foveated_init_attempted = true;
            g_foveated.Initialize(dev);
        }
        if (g_foveated.IsAvailable()) {
            void* gb_target = reinterpret_cast<void*>(g_game_base + g_offsets.deferred_render_gbuffer_rva);
            void* tm_target = reinterpret_cast<void*>(g_game_base + g_offsets.tonemapper_render_rva);
            if (!g_vrs_hooks_created) {
                const bool ok_gb = MH_CreateHook(gb_target, reinterpret_cast<void*>(&RenderGBufferDetour),
                                                 reinterpret_cast<void**>(&g_orig_render_gbuffer)) == MH_OK;
                const bool ok_tm = MH_CreateHook(tm_target, reinterpret_cast<void*>(&ToneMapperRenderDetour),
                                                 reinterpret_cast<void**>(&g_orig_tonemapper_render)) == MH_OK;
                g_vrs_hooks_created = ok_gb;
                if (!ok_gb) Log::Line("[foveated] WARNING: failed to create RenderGBuffer hook at %p", gb_target);
                if (!ok_tm) Log::Line("[foveated] WARNING: failed to create ToneMapper::Render hook at %p", tm_target);
            }
            if (g_vrs_hooks_created) {
                if (MH_EnableHook(gb_target) == MH_OK) {
                    MH_EnableHook(tm_target);
                    g_vrs_hooks_enabled = true;
                    Log::Line("[foveated] Enabled VRS pass hooks (RenderGBuffer=%p, ToneMapper=%p)", gb_target, tm_target);
                }
            }
        }
    } else if (!want_vrs && g_vrs_hooks_enabled && g_game_base != 0) {
        void* gb_target = reinterpret_cast<void*>(g_game_base + g_offsets.deferred_render_gbuffer_rva);
        void* tm_target = reinterpret_cast<void*>(g_game_base + g_offsets.tonemapper_render_rva);
        MH_DisableHook(gb_target);
        MH_DisableHook(tm_target);
        if (g_foveated.IsActive() && ctx) {
            g_foveated.EndScenePass(ctx);
        }
        g_vrs_hooks_enabled = false;
        Log::Line("[foveated] Disabled VRS pass hooks");
    }

    // 2. Separated HUD Quad (held off when kAllowUnsafeMidFrameD3D=false to avoid mid-frame
    // RenderLayerDX11::Flush and OMSetRenderTargets races on NVIDIA D3D11 driver threads).
    static bool s_logged_midframe_hud_off = false;
    if (!kAllowUnsafeMidFrameD3D && g_cfg.hud_mode != 2 && !s_logged_midframe_hud_off) {
        s_logged_midframe_hud_off = true;
        Log::Line("[hud] Mid-frame separated HUD hook held off for D3D11 driver thread safety (rendering game HUD normally)");
    }
    const bool want_hud = kAllowUnsafeMidFrameD3D && (g_cfg.hud_mode != 2);
    if (want_hud && (!g_hud_hook_enabled || !g_om_set_rt_hooked) && g_game_base != 0 && ctx) {
        void* hud_target = reinterpret_cast<void*>(g_game_base + g_offsets.hud_renderer_render_rva);
        if (!g_hud_hook_created) {
            if (MH_CreateHook(hud_target, reinterpret_cast<void*>(&HudRendererRenderDetour),
                              reinterpret_cast<void**>(&g_orig_hud_render)) == MH_OK) {
                g_hud_hook_created = true;
            } else {
                Log::Line("[hud] WARNING: failed to create HudRenderer::Render hook at %p", hud_target);
            }
        }
        if (g_hud_hook_created && !g_hud_hook_enabled) {
            if (MH_EnableHook(hud_target) == MH_OK) {
                g_hud_hook_enabled = true;
                Log::Line("[hud] Enabled HudRenderer::Render hook at %p", hud_target);
            }
        }
        if (!g_om_set_rt_created) {
            void** vtable = *reinterpret_cast<void***>(ctx);
            void* target = vtable[33];  // ID3D11DeviceContext::OMSetRenderTargets
            if (MH_CreateHook(target, reinterpret_cast<void*>(&OMSetRenderTargetsDetour),
                              reinterpret_cast<void**>(&g_orig_om_set_rt)) == MH_OK) {
                g_om_set_rt_target = target;
                g_om_set_rt_created = true;
            } else {
                Log::Line("[hud] WARNING: failed to create OMSetRenderTargets hook at %p", target);
            }
        }
        if (g_om_set_rt_created && !g_om_set_rt_hooked && g_om_set_rt_target) {
            if (MH_EnableHook(g_om_set_rt_target) == MH_OK) {
                g_om_set_rt_hooked = true;
                Log::Line("[hud] Enabled ID3D11DeviceContext::OMSetRenderTargets hook at %p", g_om_set_rt_target);
            }
        }
    } else if (!want_hud && (g_hud_hook_enabled || g_om_set_rt_hooked) && g_game_base != 0) {
        if (g_hud_hook_enabled) {
            void* hud_target = reinterpret_cast<void*>(g_game_base + g_offsets.hud_renderer_render_rva);
            MH_DisableHook(hud_target);
            g_hud_hook_enabled = false;
        }
        if (g_om_set_rt_hooked && g_om_set_rt_target) {
            MH_DisableHook(g_om_set_rt_target);
            g_om_set_rt_hooked = false;
        }
        t_redirect_hud_rtv = nullptr;
        Log::Line("[hud] Disabled HUD capture hooks (HudMode=game)");
    }
}

void __fastcall HudRendererRenderDetour(void* self, void* rt, void* list, void* loop,
                                        void* ctx, const void* cam_desc, int flags, bool b) {
    const int n = g_trace_hud_n.fetch_add(1);
    if (n < 3) {
        Log::Line("[trace] HudRenderer::Render#%d enter (flags=0x%X b=%d hud_mode=%d)",
                  n, flags, b ? 1 : 0, g_cfg.hud_mode);
    }
    const bool want_sep = g_vr_camera_enabled.load()
                       && !ResetBusy()
                       && g_cfg.hud_mode != 2
                       && ((flags & 0x20) != 0)
                       && !b
                       && g_om_set_rt_hooked
                       && g_xr.Context() != nullptr;

    if (!want_sep) {
        g_orig_hud_render(self, rt, list, loop, ctx, cam_desc, flags, b);
        return;
    }

    // In dual-eye stereo, skip 2D HUD on Eye 1 (already captured cleanly on Eye 0)
    if (t_in_drl_pass && t_current_eye == 1) {
        return;
    }

    const uint32_t bw = g_xr.BackbufferWidth() > 0 ? g_xr.BackbufferWidth() : g_xr.RecommendedWidth();
    const uint32_t bh = g_xr.BackbufferHeight() > 0 ? g_xr.BackbufferHeight() : g_xr.RecommendedHeight();
    if (!EnsureHudCaptureTarget(bw, bh)) {
        g_orig_hud_render(self, rt, list, loop, ctx, cam_desc, flags, b);
        return;
    }

    FlushPlayAllRenderLayer();
    if (!g_hud_cleared_this_frame) {
        const float clear_col[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        g_xr.Context()->ClearRenderTargetView(g_hud_rtv, clear_col);
        g_hud_cleared_this_frame = true;
    }

    t_redirect_hud_rtv = g_hud_rtv;
    g_orig_hud_render(self, rt, list, loop, ctx, cam_desc, flags, b);
    FlushPlayAllRenderLayer();
    t_redirect_hud_rtv = nullptr;
    g_hud_captured_this_frame = true;

    if (!g_logged_hud_active) {
        g_logged_hud_active = true;
        Log::Line("[hud] Separated 2D HUD capture ACTIVE (%ux%u, mode=%s)",
                  g_hud_w, g_hud_h, g_cfg.hud_mode == 0 ? "dash" : "floating");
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
                       && (g_consecutive_scene_frames.load() >= 60);
    const int eye = use_dual ? 0 : static_cast<int>(g_frame_counter & 1u);

    ApplyEyeToViewContext(view_addr, clean, orig_proj, views, eye, is_third_person);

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
        std::memcpy(g_dual_clean_cam, clean, sizeof(clean));
        std::memcpy(g_dual_orig_proj, orig_proj, sizeof(orig_proj));
        g_dual_views[0] = views[0];
        g_dual_views[1] = views[1];
        g_dual_is_third_person = is_third_person;
        g_dual_ready = true;
        g_dual_left_captured = false;
    } else {
        g_dual_ready = false;
        g_dual_left_captured = false;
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

void ComputeEffectiveVrs(int& out_mode, float& out_radius) {
    // Only the user's explicit Foveated setting controls VRS; AutoQuality never enables or boosts VRS.
    out_mode = std::clamp(g_cfg.foveated_mode, 0, 3);
    if (out_mode == 0) {
        out_radius = 0.0f;
        return;
    }
    static constexpr float kBaseRadii[4] = {0.0f, 0.48f, 0.38f, 0.30f};
    float base_r = (g_cfg.foveated_inner_radius > 0.01f) ? g_cfg.foveated_inner_radius : kBaseRadii[out_mode];
    if (g_cfg.motion_foveation && g_bike_speed_mps > 25.0f) {
        // Above ~90 km/h up to ~270 km/h, tighten outer VRS ring by up to -0.07 (center apex stays 1x1)
        const float t = std::clamp((g_bike_speed_mps - 25.0f) / 50.0f, 0.0f, 1.0f);
        base_r -= 0.07f * t;
    }
    // Quantize to 0.02 steps so VRS mask texture doesn't rebuild every frame
    out_radius = std::round(std::clamp(base_r, 0.24f, 0.70f) * 50.0f) / 50.0f;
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

void ApplyVrsUnderLock(int eye, const XrFovf& fov) {
    int eff_mode = 0;
    float eff_rad = 0.0f;
    ComputeEffectiveVrs(eff_mode, eff_rad);
    if (!g_foveated.IsAvailable() || eff_mode <= 0 || !g_xr.Context()) return;
    const uint32_t bw = g_xr.BackbufferWidth() > 0 ? g_xr.BackbufferWidth() : g_xr.RecommendedWidth();
    const uint32_t bh = g_xr.BackbufferHeight() > 0 ? g_xr.BackbufferHeight() : g_xr.RecommendedHeight();
    void* vdev = g_get_video_device ? g_get_video_device() : nullptr;
    const bool locked = (vdev != nullptr && g_dx11_lock_context != nullptr && g_dx11_unlock_context != nullptr);
    if (locked) g_dx11_lock_context(vdev);
    g_foveated.BeginScenePass(g_xr.Context(), eye, bw, bh, fov, eff_mode, eff_rad);
    if (locked) g_dx11_unlock_context(vdev);
}

void DisableVrsUnderLock() {
    if (!g_foveated.IsActive() || !g_xr.Context()) return;
    void* vdev = g_get_video_device ? g_get_video_device() : nullptr;
    const bool locked = (vdev != nullptr && g_dx11_lock_context != nullptr && g_dx11_unlock_context != nullptr);
    if (locked) g_dx11_lock_context(vdev);
    g_foveated.EndScenePass(g_xr.Context());
    if (locked) g_dx11_unlock_context(vdev);
}

void __fastcall DeferredRenderLoopRenderDetour(void* render_loop, void* render_desc) {
    const int trace_n = g_xr.IsSessionRunning() ? g_trace_drl_n.fetch_add(1) : 99;
    if (trace_n < 5) {
        Log::Line("[trace] DeferredRenderLoop::Render#%d enter (stereo=%d vr_cam=%d dual_ready=%d)",
                  trace_n, g_cfg.stereo_mode, g_vr_camera_enabled.load() ? 1 : 0, g_dual_ready ? 1 : 0);
    }
    g_hud_cleared_this_frame = false;
    g_hud_captured_this_frame = false;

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
                      && (g_consecutive_scene_frames.load() >= 60);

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

    // Pass 0: Render Left Eye (ViewContext[0] already set to Eye 0 in InitFromCameraDetour)
    ApplyVrsUnderLock(0, g_dual_views[0].fov);
    t_in_drl_pass = true;
    t_current_eye = 0;
    g_orig_drl_render(render_loop, render_desc);
    const std::uint16_t pool_before_flush = ReadRenderPassPoolCount();
    g_last_drl_pass_count.store(pool_before_flush);
    const bool had_gbuf_eye0 = g_gbuffer_seen_this_frame.exchange(false);
    if (!had_gbuf_eye0 || pool_before_flush < 30) {
        // Video / transition / non-scene frame: skip Pass 1 and stay single-pass (AFR) for this frame.
        g_consecutive_scene_frames.store(0);
        g_dual_left_captured = false;
        t_in_drl_pass = false;
        return;
    }

    // Flush Pass 0 ONCE at the clean post-DeferredRenderLoop boundary: joins worker threads,
    // executes Eye 0 onto the backbuffer, and resets the 512-slot RenderPass pool to 0.
    FlushPlayAllRenderLayer();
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
        int eff_mode = 0;
        float eff_rad = 0.0f;
        ComputeEffectiveVrs(eff_mode, eff_rad);
        if (captured && g_foveated.IsAvailable() && eff_mode > 0 && g_xr.Context()) {
            const uint32_t bw = g_xr.BackbufferWidth() > 0 ? g_xr.BackbufferWidth() : g_xr.RecommendedWidth();
            const uint32_t bh = g_xr.BackbufferHeight() > 0 ? g_xr.BackbufferHeight() : g_xr.RecommendedHeight();
            g_foveated.BeginScenePass(g_xr.Context(), 1, bw, bh, g_dual_views[1].fov, eff_mode, eff_rad);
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
        g_dual_left_captured = false;
    } else {
        g_dual_consecutive_failures = 0;
        // Reconfigure ViewContext[0] in-place for Right Eye (Eye 1) using the SAME frame's camera & OpenXR pose
        ApplyEyeToViewContext(g_dual_view_ptr, g_dual_clean_cam, g_dual_orig_proj, g_dual_views, 1, g_dual_is_third_person);

        QueryPerformanceCounter(&t2);
        // Pass 1: Render Right Eye into backbuffer (pool starts clean at 0/512; engine flushes normally at EndFrame)
        t_current_eye = 1;
        g_orig_drl_render(render_loop, render_desc);
        const std::uint16_t pool_after_eye1 = ReadRenderPassPoolCount();
        g_gbuffer_seen_this_frame.store(false);
        QueryPerformanceCounter(&t3);

        const double to_ms = 1000.0 / static_cast<double>(qpf.QuadPart);
        g_xr.RecordDualCpuTimings(static_cast<double>(t1.QuadPart - t0.QuadPart) * to_ms,
                                  static_cast<double>(t3.QuadPart - t2.QuadPart) * to_ms);
        g_dual_left_captured = true;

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
    std::uintptr_t arms_node = 0;
    uint16_t saved_arms_flags[2] = {0, 0};
    bool extra_hidden = false;
    std::uintptr_t extra_node = 0;
    uint16_t saved_extra_flags[2] = {0, 0};
};
RiderArmsHideState g_rider_arms_hide;

void UpdateRiderArmsVisibility(std::uintptr_t rider) {
    constexpr std::uintptr_t kRiderArmsOnlyOff = 0x1000u;
    constexpr std::uintptr_t kRiderArmsExtraOff = 0x0FF8u;
    constexpr std::uintptr_t kRiderSavedFlagsOff = 0x1018u;
    constexpr std::uintptr_t kRiderNotHelmetViewOff = 0x116Bu;
    constexpr std::uintptr_t kNodeFlags0Off = 0x74u;
    constexpr std::uintptr_t kNodeFlags1Off = 0x76u;
    constexpr uint16_t kHideMask = 0x0010u | 0x0200u;

    if (g_rider_arms_hide.disabled || rider < 0x10000u) return;

    {
        uint8_t nh_fast = 1;
        if (SafeRead(rider + kRiderNotHelmetViewOff, nh_fast)) {
            g_in_helmet_view.store(nh_fast == 0);
        }
    }

    // Fast path for Static mode when we haven't hidden anything: completely untouched.
    const bool free_mode = (g_cfg.arm_mode == 0);
    if (!free_mode && !g_rider_arms_hide.arms_hidden && !g_rider_arms_hide.extra_hidden) {
        return;
    }

    auto disable_feature = [](const char* reason) {
        g_rider_arms_hide.disabled = true;
        g_rider_arms_hide.arms_hidden = false;
        g_rider_arms_hide.extra_hidden = false;
        Log::Line("[arms] Rider arms_only hiding disabled (%s)", reason);
    };

    uint8_t not_in_helmet = 1;
    if (!SafeRead(rider + kRiderNotHelmetViewOff, not_in_helmet)) {
        disable_feature("SafeRead rider+0x116B failed");
        return;
    }
    const bool in_helmet_view = (not_in_helmet == 0);

    std::uintptr_t arms_node = 0;
    if (!SafeRead(rider + kRiderArmsOnlyOff, arms_node)) {
        disable_feature("SafeRead rider+0x1000 failed");
        return;
    }
    uint16_t rider_saved_flags = 0;
    SafeRead(rider + kRiderSavedFlagsOff, rider_saved_flags);

    const bool want_hide = free_mode && g_vr_camera_enabled.load() && in_helmet_view;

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
        }
    }
}

int __fastcall HelmetPlacementDetour(void* rider) {
    g_last_helmet_tick.store(GetTickCount64());
    const std::uintptr_t rider_addr = reinterpret_cast<std::uintptr_t>(rider);
    std::uintptr_t helmet = 0;
    SafeRead(rider_addr + g_offsets.rider_helmet_actor, helmet);
    t_placing_helmet = helmet;
    const int res = g_orig_helmet_placement(rider);
    t_placing_helmet = 0;
    UpdateRiderArmsVisibility(rider_addr);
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
    PumpRetiredHudTargets();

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
            g_hud_captured_this_frame = false;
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
                SyncFeatureHooks(dev, ctx);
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
                SyncFeatureHooks(g_xr.Device(), g_xr.Context());
            }
            const int trace_p = g_trace_present_n.fetch_add(1);
            const bool rendered_3d = g_main_view_rendered_this_frame.exchange(false);
            if (trace_p < 5) {
                Log::Line("[trace] Present#%d enter (vr_cam=%d rendered_3d=%d stereo=%d)",
                          trace_p, g_vr_camera_enabled.load() ? 1 : 0, rendered_3d ? 1 : 0, g_cfg.stereo_mode);
            }
            UpdateAutoSwitch();
            UpdateAutoQualityAndSpeed();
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
                    SaveVrConfig(g_exe_dir + L"\\TT3VR.ini", g_cfg);
                    Log::Line("[arms] Arms calibrated: saved ArmLengthScale=%.2f ShoulderWidth=%.2f to TT3VR.ini",
                              g_cfg.arm_length_scale, g_cfg.shoulder_width);
                    Log::Line("[config] saved ArmMode=%s HandsVisible=%d ArmsVisible=%d GrabBars=%d RenderScale=%.2f AutoQuality=%d GameAA=%s",
                              g_cfg.arm_mode == 1 ? "static" : "free", g_cfg.hands_visible ? 1 : 0,
                              g_cfg.arms_visible ? 1 : 0, g_cfg.grab_bars ? 1 : 0,
                              g_cfg.render_scale, g_cfg.auto_quality ? 1 : 0, GameAaName(g_cfg.game_anti_aliasing));
                }
                if (ma.arm_calib_haptic) g_arm_calib_pulse_until = GetTickCount64() + 220;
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
                              g_cfg.arm_mode == 1 ? "static" : "free", g_cfg.hands_visible ? 1 : 0,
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
            HudQuadLayerParams hud_params{};
            const HudQuadLayerParams* hud_ptr = nullptr;
            if (!use_cinema && g_cfg.hud_mode != 2 && g_hud_captured_this_frame && g_hud_srv && g_hud_w > 0 && g_hud_h > 0) {
                const Quat ref_yaw = QuatConj(g_ref_inv_yaw);
                const float dist = (g_cfg.hud_mode == 1) ? std::max(g_cfg.hud_distance, 1.00f) : g_cfg.hud_distance;
                const Vec3 off = QuatRotate(ref_yaw, {0.0f, g_cfg.hud_height, -dist});
                hud_params.srv = g_hud_srv;
                hud_params.width = g_hud_w;
                hud_params.height = g_hud_h;
                hud_params.pose.position = {g_ref_pos.x + off.x, g_ref_pos.y + off.y, g_ref_pos.z + off.z};
                if (g_cfg.hud_mode == 0) {
                    // Dash mode: tilt +18 deg upward toward rider eyes
                    const float tilt = 0.5f * (18.0f * 0.0174532925f);
                    const Quat q_tilt{std::sin(tilt), 0.0f, 0.0f, std::cos(tilt)};
                    const Quat q_hud = QuatNormalize(QuatMul(ref_yaw, q_tilt));
                    hud_params.pose.orientation = {q_hud.x, q_hud.y, q_hud.z, q_hud.w};
                } else {
                    hud_params.pose.orientation = {ref_yaw.x, ref_yaw.y, ref_yaw.z, ref_yaw.w};
                }
                hud_params.size_width_m = g_cfg.hud_size;
                hud_params.size_height_m = g_cfg.hud_size * (static_cast<float>(g_hud_h) / static_cast<float>(g_hud_w));
                hud_ptr = &hud_params;
            }

            // Feature 3: 3D Gloved Hands + detachable arms parameters
            HandsRenderParams hands_params{};
            VrInput::GrabState grab_state{};
            g_input.GetGrabState(grab_state);
            // ArmMode=static (1, default): keep game's own rider hands on bars; ArmMode=free (0): render 1:1 Touch VR hands + IK arms (first-person only)
            if (!use_cinema && !g_is_third_person_cam.load() && g_cfg.arm_mode == 0) {
                hands_params.visible = true;
                // ArmMode=snap keeps the legacy snap-to-bars behaviour; free lets hands follow the controllers
                hands_params.snap_to_bars = g_cfg.hands_snap_to_bars && g_cfg.arm_mode == 1;
                hands_params.handlebar_mode = g_cfg.handlebar_mode_enabled;
                hands_params.bar_roll_rad = g_input.LastBarRollRad();
                hands_params.throttle = g_input.LastThrottle();
                hands_params.left_valid = ctrl.left_pose_valid;
                hands_params.left_pose = ctrl.left_grip_pose;
                hands_params.right_valid = ctrl.right_pose_valid;
                hands_params.right_pose = ctrl.right_grip_pose;
                hands_params.finger_grip[0] = ctrl.left_grip;
                hands_params.finger_grip[1] = ctrl.right_grip;
                hands_params.finger_trigger[0] = ctrl.left_trigger;
                hands_params.finger_trigger[1] = ctrl.right_trigger;
                hands_params.thumb_touch[0] = ctrl.left_thumb_touch;
                hands_params.thumb_touch[1] = ctrl.right_thumb_touch;
                hands_params.index_touch[0] = ctrl.left_index_touch;
                hands_params.index_touch[1] = ctrl.right_index_touch;
                if (g_input.GetCalibratedBarPose(hands_params.bar_center, hands_params.bar_yaw_q)) {
                    hands_params.has_bar_center = true;
                } else if (g_has_reference) {
                    const Quat ref_yaw = QuatConj(g_ref_inv_yaw);
                    const Vec3 def_off = QuatRotate(ref_yaw, {0.0f, -0.32f, -0.38f});
                    hands_params.bar_center = {g_ref_pos.x + def_off.x, g_ref_pos.y + def_off.y, g_ref_pos.z + def_off.z};
                    hands_params.bar_yaw_q = {ref_yaw.x, ref_yaw.y, ref_yaw.z, ref_yaw.w};
                    hands_params.has_bar_center = true;
                }
                hands_params.arms_visible = true;
                hands_params.shoulder_width = g_cfg.shoulder_width;
                hands_params.shoulder_drop = g_cfg.shoulder_drop;
                hands_params.shoulder_back = g_cfg.shoulder_back;
                // Manual calibration wins; the hand-span auto estimate is only a fallback when never calibrated.
                hands_params.arm_length_scale = g_cfg.arm_length_scale * (g_cfg.arm_length_calibrated ? 1.0f : grab_state.arm_calib_scale);
                if (views_ok) {
                    hands_params.head_pose.position = {0.5f * (views[0].pose.position.x + views[1].pose.position.x),
                                                       0.5f * (views[0].pose.position.y + views[1].pose.position.y),
                                                       0.5f * (views[0].pose.position.z + views[1].pose.position.z)};
                    hands_params.head_pose.orientation = views[0].pose.orientation;
                    hands_params.head_pose_valid = views[0].valid && views[1].valid;
                } else if (grab_state.head_pose_valid) {
                    hands_params.head_pose = grab_state.head_pose;
                    hands_params.head_pose_valid = true;
                }
                if (grab_state.enabled && grab_state.grip_pose_valid) {
                    hands_params.held[0] = grab_state.held[0];
                    hands_params.held[1] = grab_state.held[1];
                    hands_params.held_pose[0] = grab_state.grip_pose[0];
                    hands_params.held_pose[1] = grab_state.grip_pose[1];
                    hands_params.held_pose_valid = true;
                }
            }

            const uint32_t* overlay_rgba = nullptr;
            uint32_t overlay_w = 0, overlay_h = 0;
            const XrPosef* overlay_pose = nullptr;
            if (g_menu.IsOpen()) {
                overlay_rgba = g_menu.Render(g_cfg, !use_cinema, g_last_state_reason);
                overlay_w = VrMenu::kWidth;
                overlay_h = VrMenu::kHeight;
                overlay_pose = &g_menu.OverlayPose();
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
                DisableVrsUnderLock();  // never blit/sharpen with VRS bound
                const bool submit_dual = (!use_cinema && g_cfg.stereo_mode == 1 && g_dual_left_captured && DualStereoSettled());
                if (trace_p < 5) {
                    Log::Line("[trace] Present#%d submitting (dual=%d cinema=%d hud=%d hands=%d)",
                              trace_p, submit_dual ? 1 : 0, use_cinema ? 1 : 0, hud_ptr ? 1 : 0,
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
                                                   vignette_now, hud_ptr, &hands_params);
                } else {
                    g_dual_left_captured = false;
                    g_xr.SubmitEyeAndEndFrame(bb, eye, pose, use_cinema,
                                              g_cfg.fxaa_enabled, g_cfg.sharpen_strength,
                                              overlay_rgba, overlay_w, overlay_h, overlay_pose,
                                              vignette_now, hud_ptr, &hands_params);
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
    Log::Line("=== TT3 VR — Native OpenXR + DX11 Mod (v0.4.0: Dual-Stereo, 72 Hz Sweet Spot, Free/Static Arms, Animated Hands, Telemetry Haptics) ===");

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
    Log::Line("[config] Foveated=%d(r=%.2f) HudMode=%d(d=%.2f,s=%.2f,h=%.2f) Hands=%d(snap=%d) Comfort=(hlock=%.2f,vig=%.2f,shake=%.2f) Haptics=(eng=%.2f,kerb=%.2f,slip=%.2f,land=%.2f)",
              g_cfg.foveated_mode, g_cfg.foveated_inner_radius,
              g_cfg.hud_mode, g_cfg.hud_distance, g_cfg.hud_size, g_cfg.hud_height,
              g_cfg.hands_visible ? 1 : 0, g_cfg.hands_snap_to_bars ? 1 : 0,
              g_cfg.horizon_lock, g_cfg.vignette_strength, g_cfg.camera_shake_scale,
              g_cfg.haptics_engine_strength, g_cfg.haptics_kerb_strength,
              g_cfg.haptics_slip_strength, g_cfg.haptics_landing_strength);
    Log::Line("[config] Arms=%d ArmMode=%s GrabBars=%d GripMode=%s Radius=%.2f SteerSens=%.2f SteerRange=%.1f Twist=%d RearBrake=%s ReadyHaptic=%d/%.2f Shoulders=(w%.2f,d%.2f,b%.2f) ArmLen=%.2f GameAA=%s",
              g_cfg.arms_visible ? 1 : 0, g_cfg.arm_mode == 1 ? "static" : "free", g_cfg.grab_bars ? 1 : 0,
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
        Log::Line("[build] ERROR: TT3.exe fingerprint mismatch (0x%08X / 0x%08X / 0x%08X); staying dormant",
                  fp.TimeDateStamp, fp.SizeOfImage, fp.CheckSum);
        return 0;
    }

    g_offsets = kSteamProfile_20241212.Offsets;
    const auto base = reinterpret_cast<std::uintptr_t>(game_mod);
    g_game_base = base;
    {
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
    g_node_transforms_static = base + g_offsets.node_transforms_ptr_rva;
    g_game_engine_static = base + g_offsets.game_engine_ptr_rva;
    g_gui_manager_static = base + g_offsets.gui_manager_ptr_rva;
    g_playall_engine_static = base + g_offsets.playall_game_engine_ptr_rva;
    g_lock_culling_query = reinterpret_cast<const bool*>(base + g_offsets.lock_culling_query_rva);
    g_set_view_projection = reinterpret_cast<SetViewProjectionFn>(base + g_offsets.set_view_projection_rva);
    g_rebuild_frustum = reinterpret_cast<RebuildFrustumFn>(base + g_offsets.rebuild_frustum_rva);
    g_get_video_device = reinterpret_cast<GetVideoDeviceFn>(base + g_offsets.get_video_device_rva);
    g_set_device_reset_needed = reinterpret_cast<Dx11SetDeviceResetNeededFn>(base + g_offsets.dx11_set_device_reset_needed_rva);
    g_render_layer_static = base + g_offsets.render_layer_ptr_rva;
    g_render_layer_flush = reinterpret_cast<RenderLayerFlushFn>(base + g_offsets.render_layer_flush_rva);
    g_render_pass_pool_count_addr = base + g_offsets.render_pass_pool_count_rva;
    g_dx11_lock_context = reinterpret_cast<VideoDeviceLockCtxFn>(base + g_offsets.dx11_lock_context_rva);
    g_dx11_unlock_context = reinterpret_cast<VideoDeviceLockCtxFn>(base + g_offsets.dx11_unlock_context_rva);
    g_game_context_static = base + g_offsets.game_context_ptr_rva;
    g_ux_manager_static = base + g_offsets.ux_manager_ptr_rva;
    g_ktu_get_player = reinterpret_cast<KtuGetPlayerFn>(base + g_offsets.ktu_get_player_rva);
    g_actor_get_world_matrix = reinterpret_cast<ActorGetWorldMatrixFn>(base + g_offsets.actor_get_world_matrix_rva);

    if (MH_Initialize() != MH_OK) {
        Log::Line("[hook] ERROR: MH_Initialize failed");
        return 0;
    }

    auto hook = [base](std::uint32_t rva, void* detour, void** orig, const char* name) -> bool {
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
    if (!hook(g_offsets.helmet_placement_rva, reinterpret_cast<void*>(&HelmetPlacementDetour),
              reinterpret_cast<void**>(&g_orig_helmet_placement), "HelmetPlacement")) return 0;
    if (!hook(g_offsets.actor_set_world_matrix_rva, reinterpret_cast<void*>(&ActorSetWorldMatrixDetour),
              reinterpret_cast<void**>(&g_orig_actor_set_world_matrix), "Actor::SetWorldMatrix")) return 0;
    if (!hook(g_offsets.deferred_render_gbuffer_rva, reinterpret_cast<void*>(&RenderGBufferDetour),
              reinterpret_cast<void**>(&g_orig_render_gbuffer), "DeferredRenderLoop::RenderGBuffer (scene detect)")) {
        Log::Line("[hook] WARNING: RenderGBuffer scene-detect hook failed");
    }
    if (!hook(g_offsets.deferred_render_loop_render_rva, reinterpret_cast<void*>(&DeferredRenderLoopRenderDetour),
              reinterpret_cast<void**>(&g_orig_drl_render), "DeferredRenderLoop::Render")) {
        Log::Line("[hook] WARNING: DeferredRenderLoop::Render hook failed; dual-eye stereo will fall back to AFR");
    }
    // Note: VRS (RenderGBuffer / ToneMapper::Render) and HUD (HudRenderer::Render / OMSetRenderTargets)
    // hooks are installed lazily by SyncFeatureHooks() only when enabled in TT3VR.ini or the VR menu.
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
