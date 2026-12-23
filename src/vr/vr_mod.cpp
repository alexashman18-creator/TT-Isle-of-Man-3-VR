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
#include <mutex>
#include <string>

#include "MinHook.h"
#include "build_profile.h"
#include "logging.h"
#include "safe_memory.h"
#include "vr/openxr_d3d11.h"
#include "vr/vr_config.h"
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

bool ComputeTargetVrRenderSize(int& out_w, int& out_h) {
    if (!g_cfg.force_vr_resolution) return false;
    int w = 0;
    int h = 0;
    if (g_cfg.render_width > 0 && g_cfg.render_height > 0) {
        w = g_cfg.render_width;
        h = g_cfg.render_height;
    } else if (g_xr.IsInitialized() && g_xr.RecommendedWidth() > 0 && g_xr.RecommendedHeight() > 0) {
        w = static_cast<int>(std::lround(static_cast<double>(g_xr.RecommendedWidth()) * g_cfg.render_scale));
        h = static_cast<int>(std::lround(static_cast<double>(g_xr.RecommendedHeight()) * g_cfg.render_scale));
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
    return res;
}

void __fastcall GetWindowClientSizeDetour(HWND hwnd, int* out_w, int* out_h) {
    g_orig_get_window_client_size(hwnd, out_w, out_h);
    if (!t_in_device_reset || !g_cfg.force_vr_resolution || !out_w || !out_h) return;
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
        const bool next = !g_vr_camera_enabled.load();
        g_manual_override_active.store(true);
        g_vr_camera_enabled.store(next);
        Log::Line("[hotkey] Manual tracking toggle (VK 0x%X) -> VR camera tracking: %s (manual override)",
                  trk_vk, next ? "ON" : "OFF");
    }
    if (prj && !g_prev_projection_toggle) {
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
    std::uintptr_t player0 = 0;
    if (!SafeRead(players, player0) || player0 == 0) return 0;
    std::uintptr_t ktu_cam = 0;
    if (!SafeRead(player0 + g_offsets.player_camera, ktu_cam) || ktu_cam == 0) return 0;
    std::uintptr_t gfx_cam = 0;
    if (!SafeRead(ktu_cam + g_offsets.ktu_camera_graphics_camera, gfx_cam)) return 0;
    return gfx_cam;
}

// Determines whether the player is actively riding in gameplay (vs main menu, pause menu, loading, replay).
bool DetectGameplayState(std::uintptr_t cam_addr, const char*& out_reason) {
    // 1. Check KTUGuiManager (menu open / paused)
    std::uintptr_t gui_mgr = 0;
    if (!SafeRead(g_gui_manager_static, gui_mgr) || gui_mgr == 0) {
        out_reason = "no_gui_mgr";
        return false;
    }
    std::uintptr_t cur_menu = 0;
    if (SafeRead(gui_mgr + g_offsets.gui_current_menu, cur_menu) && cur_menu != 0) {
        out_reason = "menu_open";
        return false;
    }
    std::uint8_t gui_paused = 0;
    if (SafeRead(gui_mgr + g_offsets.gui_is_paused, gui_paused) && gui_paused != 0) {
        out_reason = "game_paused";
        return false;
    }

    // 2. Check PlayAll::GameEngine (app paused / loading screen active)
    std::uintptr_t pa_engine = 0;
    if (SafeRead(g_playall_engine_static, pa_engine) && pa_engine != 0) {
        std::uint8_t app_paused = 0;
        if (SafeRead(pa_engine + g_offsets.engine_app_paused, app_paused) && app_paused != 0) {
            out_reason = "app_paused";
            return false;
        }
        std::uintptr_t loading = 0;
        if (SafeRead(pa_engine + g_offsets.engine_loading_screen, loading) && loading != 0) {
            std::uint8_t loading_active = 0;
            if (SafeRead(loading + g_offsets.loading_screen_active, loading_active) && loading_active != 0) {
                out_reason = "loading_screen";
                return false;
            }
        }
    }

    // 3. Check player graphics camera (must exist and match active main camera)
    const std::uintptr_t player_cam = PlayerGraphicsCamera();
    if (player_cam == 0) {
        out_reason = "no_player_cam";
        return false;
    }
    if (cam_addr != 0 && cam_addr != player_cam) {
        out_reason = "non_player_cam";
        return false;
    }

    out_reason = "riding_gameplay";
    return true;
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

void ComputeRelativePose(const EyePoseState views[2], int eye_or_center, Quat& out_q, Vec3& out_p) {
    const Vec3 mid_pos{
        0.5f * (views[0].pose.position.x + views[1].pose.position.x),
        0.5f * (views[0].pose.position.y + views[1].pose.position.y),
        0.5f * (views[0].pose.position.z + views[1].pose.position.z),
    };

    const XrPosef& src = (eye_or_center == 1) ? views[1].pose : views[0].pose;
    const Quat q_raw{src.orientation.x, src.orientation.y, src.orientation.z, src.orientation.w};
    out_q = QuatNormalize(QuatMul(g_ref_inv_yaw, q_raw));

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

    const Vec3 head_delta{mid_pos.x - g_ref_pos.x, mid_pos.y - g_ref_pos.y, mid_pos.z - g_ref_pos.z};
    const Vec3 rot_head = QuatRotate(g_ref_inv_yaw, head_delta);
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

void __fastcall InitFromCameraDetour(void* view, const void* camera, const void* viewport, const void* offset) {
    g_orig_init_from_camera(view, camera, viewport, offset);

    if (!g_xr.IsSessionRunning()) return;

    const auto view_addr = reinterpret_cast<std::uintptr_t>(view);
    const auto cam_addr = reinterpret_cast<std::uintptr_t>(camera);
    if (!IsMainView(view_addr, cam_addr)) return;

    // Auto-switch between 2D Cinema Quad (menus/pause/loading/replays) and Stereo 3D VR (riding)
    const char* reason = "manual";
    const bool gameplay = DetectGameplayState(cam_addr, reason);
    g_last_state_reason = reason;
    if (g_cfg.auto_switch_vr && !g_manual_override_active.load()) {
        if (gameplay != g_last_auto_gameplay) {
            g_last_auto_gameplay = gameplay;
            g_vr_camera_enabled.store(gameplay);
            Log::Line("[auto] State -> %s (reason=%s)",
                      gameplay ? "STEREO 3D VR" : "CINEMA QUAD 2D", reason);
            if (gameplay) {
                if (!g_recentered_in_gameplay) {
                    g_recenter_requested.store(true);
                    g_recentered_in_gameplay = true;
                }
                g_focus_requested.store(true);
            }
        }
    }

    if (!g_vr_camera_enabled.load()) return;

    EyePoseState views[2]{};
    {
        std::lock_guard<std::mutex> lk(g_pose_mutex);
        if (!g_xr.GetLatestViews(views)) return;
        UpdateRecenterIfNeeded(views);
    }

    float clean[12]{};
    if (!ReadCameraWorldTransform(cam_addr, clean)) return;

    const int eye = static_cast<int>(g_frame_counter & 1u);
    Quat q_rel{};
    Vec3 p_rel{};
    ComputeRelativePose(views, eye, q_rel, p_rel);

    float tracked[12]{};
    ComposeCameraPose(clean, q_rel, p_rel, tracked);

    const std::uintptr_t transform = view_addr + g_offsets.view_transform;
    float proj[16]{};
    std::memcpy(proj, reinterpret_cast<const void*>(transform + g_offsets.transform_projection), sizeof(proj));

    if (!g_logged_proj_once) {
        g_logged_proj_once = true;
        Log::Line("[vr] Engine original projection matrix:");
        for (int r = 0; r < 4; ++r) {
            Log::Line("  P[%d] = %.5f  %.5f  %.5f  %.5f", r,
                      proj[r*4+0], proj[r*4+1], proj[r*4+2], proj[r*4+3]);
        }
    }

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

    g_main_view_rendered_this_frame.store(true);
    {
        std::lock_guard<std::mutex> lk(g_pose_mutex);
        g_rendered_eye = eye;
        g_rendered_pose = views[eye];
    }

    const ULONGLONG now = GetTickCount64();
    if (now - g_last_log_tick >= g_cfg.log_interval_ms) {
        const double dt_s = (g_last_log_tick > 0 && now > g_last_log_tick)
            ? static_cast<double>(now - g_last_log_tick) * 0.001
            : 0.0;
        const double fps = (dt_s > 0.0) ? static_cast<double>(g_frame_counter - g_last_log_frame) / dt_s : 0.0;
        g_last_log_tick = now;
        g_last_log_frame = g_frame_counter;
        Log::Line("[vr] frame=%llu fps=%.1f bb=%ux%u eye=%s ipd_sc=%.2f fov_mul=%.2f seat=(%.2f,%.2f) steer=%.2f thr=%.2f",
                  static_cast<unsigned long long>(g_frame_counter),
                  fps,
                  g_xr.BackbufferWidth(), g_xr.BackbufferHeight(),
                  eye == 0 ? "L" : "R",
                  g_cfg.ipd_scale, g_cfg.fov_multiplier,
                  g_cfg.seat_offset_forward, g_cfg.seat_offset_up,
                  g_input.LastSteerX(), g_input.LastThrottle());
    }
}

int __fastcall HelmetPlacementDetour(void* rider) {
    std::uintptr_t helmet = 0;
    SafeRead(reinterpret_cast<std::uintptr_t>(rider) + g_offsets.rider_helmet_actor, helmet);
    t_placing_helmet = helmet;
    const int res = g_orig_helmet_placement(rider);
    t_placing_helmet = 0;
    return res;
}

void __fastcall ActorSetWorldMatrixDetour(void* actor, const float* matrix) {
    if (!g_cfg.carry_helmet || !g_vr_camera_enabled.load() || !g_xr.IsSessionRunning()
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
    ComputeRelativePose(views, -1, q_center, p_center);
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

HRESULT STDMETHODCALLTYPE PresentDetour(IDXGISwapChain* pSwapChain, UINT SyncInterval, UINT Flags) {
    if (t_in_present || !g_cfg.enabled) {
        return g_orig_present(pSwapChain, SyncInterval, Flags);
    }
    t_in_present = true;

    if (!g_game_hwnd) {
        DXGI_SWAP_CHAIN_DESC scd{};
        if (SUCCEEDED(pSwapChain->GetDesc(&scd)) && scd.OutputWindow) {
            g_game_hwnd = scd.OutputWindow;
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
    if (g_xr.IsInitialized() && g_xr.IsSessionRunning()) {
            // Update auto-state even when InitFromCamera didn't fire (e.g. 2D loading screens)
            const bool rendered_3d = g_main_view_rendered_this_frame.exchange(false);
            if (!rendered_3d && g_cfg.auto_switch_vr && !g_manual_override_active.load()) {
                const char* reason = "no_3d_view";
                DetectGameplayState(0, reason);
                g_last_state_reason = reason;
                if (g_last_auto_gameplay) {
                    g_last_auto_gameplay = false;
                    g_vr_camera_enabled.store(false);
                    Log::Line("[auto] State -> CINEMA QUAD 2D (reason=%s)", reason);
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
                Log::Line("[menu] VR Settings Menu -> %s (L3+R3)", g_menu.IsOpen() ? "OPEN" : "CLOSED");
            }
            g_prev_stick_combo = stick_combo;

            if (g_menu.IsOpen()) {
                const VrMenuActions ma = g_menu.Update(ctrl, g_cfg);
                if (ma.recenter_requested) {
                    g_recenter_requested.store(true);
                    g_focus_requested.store(true);
                }
                if (ma.config_changed) {
                    g_input.UpdateConfig(g_cfg);
                    if (g_cfg.auto_switch_vr) {
                        g_manual_override_active.store(false);
                    }
                }
                if (ma.save_requested) {
                    SaveVrConfig(g_exe_dir + L"\\TT3VR.ini", g_cfg);
                    Log::Line("[config] Saved settings from VR Menu to TT3VR.ini");
                }
            }

            Quat hmd_q{};
            Vec3 hmd_p{};
            if (views_ok && g_has_reference) {
                ComputeRelativePose(views, -1, hmd_q, hmd_p);
            }
            g_input.UpdateFrame(ctrl, hmd_q, hmd_p, g_ref_inv_yaw, g_menu.IsOpen());

            float h_left = 0.0f, h_right = 0.0f;
            g_input.GetHapticAmplitudes(h_left, h_right);
            g_xr.SetHapticRumble(h_left, h_right);

            const bool use_cinema = !g_vr_camera_enabled.load() || !rendered_3d;
            if (use_cinema != g_was_cinema_mode) {
                g_was_cinema_mode = use_cinema;
                Log::Line("[vr] Display layer -> %s",
                          use_cinema ? "Cinema Quad (16:9 menu/2D)" : "Stereo 3D Projection");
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
                if (g_cfg.force_vr_resolution && !g_vr_resize_triggered.load()) {
                    D3D11_TEXTURE2D_DESC bbd{};
                    bb->GetDesc(&bbd);
                    int target_w = 0, target_h = 0;
                    if (ComputeTargetVrRenderSize(target_w, target_h) && bbd.Width > 640) {
                        if (static_cast<int>(bbd.Width) == target_w && static_cast<int>(bbd.Height) == target_h) {
                            g_vr_resize_triggered.store(true);
                        } else if (g_get_video_device && g_set_device_reset_needed) {
                            void* vdev = g_get_video_device();
                            if (vdev) {
                                g_vr_resize_triggered.store(true);
                                Log::Line("[vr] Triggering PlayAll DeviceReset to switch %ux%u -> %dx%d",
                                          bbd.Width, bbd.Height, target_w, target_h);
                                g_set_device_reset_needed(vdev, nullptr);
                            }
                        }
                    }
                }
                g_xr.SubmitEyeAndEndFrame(bb, eye, pose, use_cinema,
                                          g_cfg.fxaa_enabled, g_cfg.sharpen_strength,
                                          overlay_rgba, overlay_w, overlay_h, overlay_pose);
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
    Log::Line("=== TT3 VR — Native OpenXR + DX11 Mod (v0.3: Auto-VR, Touch Controllers, Haptics, VR Menu) ===");

    g_cfg = LoadOrCreateVrConfig(g_exe_dir + L"\\TT3VR.ini");
    // When AutoSwitchVrMode=1, start in 2D Cinema Quad (VR camera OFF) until riding gameplay loads!
    g_vr_camera_enabled.store(!g_cfg.auto_switch_vr && g_cfg.enabled);
    g_override_proj.store(g_cfg.override_projection);
    g_input.UpdateConfig(g_cfg);

    Log::Line("[config] Enabled=%d AutoSwitch=%d WorldScale=%.2f IPDScale=%.2f FovMul=%.2f Seat=(%.2f,%.2f,%.2f) ForceVrRes=%d RenderScale=%.2f FXAA=%d Sharpen=%.2f",
              g_cfg.enabled ? 1 : 0, g_cfg.auto_switch_vr ? 1 : 0,
              g_cfg.world_scale, g_cfg.ipd_scale, g_cfg.fov_multiplier,
              g_cfg.seat_offset_forward, g_cfg.seat_offset_up, g_cfg.seat_offset_right,
              g_cfg.force_vr_resolution ? 1 : 0, g_cfg.render_scale,
              g_cfg.fxaa_enabled ? 1 : 0, g_cfg.sharpen_strength);
    Log::Line("[config] Controller=%d Slot=%d OverrideReal=%d Haptics=%.2f LeanTurn=%d Handlebar=%d TwistThr=%d",
              g_cfg.controller_enabled ? 1 : 0, g_cfg.controller_slot,
              g_cfg.controller_override_real_pad ? 1 : 0, g_cfg.haptics_intensity,
              g_cfg.lean_to_turn_enabled ? 1 : 0, g_cfg.handlebar_mode_enabled ? 1 : 0,
              g_cfg.handlebar_twist_throttle ? 1 : 0);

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
    g_node_transforms_static = base + g_offsets.node_transforms_ptr_rva;
    g_game_engine_static = base + g_offsets.game_engine_ptr_rva;
    g_gui_manager_static = base + g_offsets.gui_manager_ptr_rva;
    g_playall_engine_static = base + g_offsets.playall_game_engine_ptr_rva;
    g_lock_culling_query = reinterpret_cast<const bool*>(base + g_offsets.lock_culling_query_rva);
    g_set_view_projection = reinterpret_cast<SetViewProjectionFn>(base + g_offsets.set_view_projection_rva);
    g_rebuild_frustum = reinterpret_cast<RebuildFrustumFn>(base + g_offsets.rebuild_frustum_rva);
    g_get_video_device = reinterpret_cast<GetVideoDeviceFn>(base + g_offsets.get_video_device_rva);
    g_set_device_reset_needed = reinterpret_cast<Dx11SetDeviceResetNeededFn>(base + g_offsets.dx11_set_device_reset_needed_rva);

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

}  // namespace tt3_vr
