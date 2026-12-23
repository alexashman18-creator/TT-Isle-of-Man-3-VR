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
#include "vr/vr_math.h"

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
const bool* g_lock_culling_query = nullptr;

VrConfig g_cfg{};
std::wstring g_exe_dir;
OpenXrD3D11 g_xr;
std::mutex g_pose_mutex;

std::atomic<bool> g_vr_camera_enabled{true};
std::atomic<bool> g_override_proj{true};
std::atomic<bool> g_recenter_requested{true};  // Auto-center on first valid HMD pose
std::atomic<bool> g_focus_requested{false};
std::atomic<bool> g_main_view_rendered_this_frame{false};
std::atomic<bool> g_vr_resize_triggered{false};
HWND g_game_hwnd = nullptr;

Quat g_ref_inv_yaw{0.0f, 0.0f, 0.0f, 1.0f};
Vec3 g_ref_pos{0.0f, 0.0f, 0.0f};
bool g_has_reference = false;

std::uint64_t g_frame_counter = 0;
std::uint64_t g_last_log_frame = 0;
int g_rendered_eye = 0;
EyePoseState g_rendered_pose{};
bool g_logged_proj_once = false;
bool g_logged_applied_proj_once = false;
bool g_was_cinema_mode = false;
ULONGLONG g_last_log_tick = 0;

bool g_prev_recenter = false;
bool g_prev_tracking_toggle = false;
bool g_prev_projection_toggle = false;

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
    if (*out_w < 640 || *out_h < 480) return;  // Ignore minimized/dummy windows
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
    const bool trk = trk_vk > 0 && (GetAsyncKeyState(trk_vk) & 0x8000) != 0;
    const bool prj = prj_vk > 0 && (GetAsyncKeyState(prj_vk) & 0x8000) != 0;

    if (rec && !g_prev_recenter) {
        g_recenter_requested.store(true);
        g_focus_requested.store(true);
        Log::Line("[hotkey] Recenter requested");
    }
    if (trk && !g_prev_tracking_toggle) {
        const bool next = !g_vr_camera_enabled.load();
        g_vr_camera_enabled.store(next);
        Log::Line("[hotkey] Tracking toggle (VK 0x%X) -> VR camera tracking: %s", trk_vk, next ? "ON" : "OFF");
    }
    if (prj && !g_prev_projection_toggle) {
        const bool next = !g_override_proj.load();
        g_override_proj.store(next);
        Log::Line("[hotkey] Projection toggle (VK 0x%X) -> OpenXR projection override: %s", prj_vk, next ? "ON" : "OFF");
    }
    g_prev_recenter = rec;
    g_prev_tracking_toggle = trk;
    g_prev_projection_toggle = prj;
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

    Vec3 raw_pos{};
    if (eye_or_center < 0) {
        raw_pos = mid_pos;
    } else if (g_cfg.ipd_override > 0.0f) {
        const float half = (eye_or_center == 1 ? +0.5f : -0.5f) * g_cfg.ipd_override;
        const Vec3 right = QuatRotate(q_raw, {1.0f, 0.0f, 0.0f});
        raw_pos = {mid_pos.x + right.x * half, mid_pos.y + right.y * half, mid_pos.z + right.z * half};
    } else {
        raw_pos = {src.position.x, src.position.y, src.position.z};
    }

    const Vec3 delta{raw_pos.x - g_ref_pos.x, raw_pos.y - g_ref_pos.y, raw_pos.z - g_ref_pos.z};
    const Vec3 rot_p = QuatRotate(g_ref_inv_yaw, delta);
    out_p = {rot_p.x * g_cfg.world_scale, rot_p.y * g_cfg.world_scale, rot_p.z * g_cfg.world_scale};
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

    if (!g_vr_camera_enabled.load() || !g_xr.IsSessionRunning()) return;

    const auto view_addr = reinterpret_cast<std::uintptr_t>(view);
    const auto cam_addr = reinterpret_cast<std::uintptr_t>(camera);
    if (!IsMainView(view_addr, cam_addr)) return;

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
                                   views[eye].fov.angleUp, views[eye].fov.angleDown);
        if (!g_logged_applied_proj_once) {
            g_logged_applied_proj_once = true;
            Log::Line("[vr] Applied OpenXR projection matrix (eye=%s):", eye == 0 ? "L" : "R");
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
        Log::Line("[vr] frame=%llu fps=%.1f bb=%ux%u eye=%s p_rel=(%.3f,%.3f,%.3f) fov=(L%.2f R%.2f U%.2f D%.2f)",
                  static_cast<unsigned long long>(g_frame_counter),
                  fps,
                  g_xr.BackbufferWidth(), g_xr.BackbufferHeight(),
                  eye == 0 ? "L" : "R",
                  p_rel.x, p_rel.y, p_rel.z,
                  views[eye].fov.angleLeft, views[eye].fov.angleRight,
                  views[eye].fov.angleUp, views[eye].fov.angleDown);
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
            EnsureGameWindowFocus("recenter");
        }
        if (g_xr.IsSessionRunning()) {
            const bool rendered_3d = g_main_view_rendered_this_frame.exchange(false);
            const bool use_cinema = !g_vr_camera_enabled.load() || !rendered_3d;
            if (use_cinema != g_was_cinema_mode) {
                g_was_cinema_mode = use_cinema;
                Log::Line("[vr] Display layer -> %s",
                          use_cinema ? "Cinema Quad (16:9 menu/2D)" : "Stereo 3D Projection");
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
                                          g_cfg.fxaa_enabled, g_cfg.sharpen_strength);
                bb->Release();
            }
            if (g_cfg.disable_game_vsync) {
                effective_sync = 0;
            }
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
    Log::Line("=== TT3 VR — Native OpenXR + DX11 Mod (Phase 2 AFR) ===");

    g_cfg = LoadOrCreateVrConfig(g_exe_dir + L"\\TT3VR.ini");
    g_vr_camera_enabled.store(g_cfg.enabled);
    g_override_proj.store(g_cfg.override_projection);
    Log::Line("[config] Enabled=%d RenderMode=%d WorldScale=%.2f IPD_Override=%.4f OverrideProj=%d CarryHelmet=%d ForceVrRes=%d RenderScale=%.2f (%dx%d) FXAA=%d Sharpen=%.2f RecenterVK=0x%X",
              g_cfg.enabled ? 1 : 0, g_cfg.render_mode, g_cfg.world_scale, g_cfg.ipd_override,
              g_cfg.override_projection ? 1 : 0, g_cfg.carry_helmet ? 1 : 0,
              g_cfg.force_vr_resolution ? 1 : 0, g_cfg.render_scale,
              g_cfg.render_width, g_cfg.render_height,
              g_cfg.fxaa_enabled ? 1 : 0, g_cfg.sharpen_strength, g_cfg.recenter_key_vk);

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
    g_lock_culling_query = reinterpret_cast<const bool*>(base + g_offsets.lock_culling_query_rva);
    g_set_view_projection = reinterpret_cast<SetViewProjectionFn>(base + g_offsets.set_view_projection_rva);
    g_rebuild_frustum = reinterpret_cast<RebuildFrustumFn>(base + g_offsets.rebuild_frustum_rva);
    g_get_video_device = reinterpret_cast<GetVideoDeviceFn>(base + g_offsets.get_video_device_rva);
    g_set_device_reset_needed = reinterpret_cast<Dx11SetDeviceResetNeededFn>(base + g_offsets.dx11_set_device_reset_needed_rva);

    if (MH_Initialize() != MH_OK) {
        Log::Line("[hook] ERROR: MH_Initialize failed");
        return 0;
    }

    auto hook = [&](std::uint32_t rva, void* detour, void** orig, const char* name) -> bool {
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
