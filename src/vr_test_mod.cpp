// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors
// Camera hook architecture derived from itsloopyo/tt-isle-of-man-ride-on-the-edge-3-headtracking (MIT).

#include "vr_test_mod.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>

#include "MinHook.h"
#include "build_profile.h"
#include "camera_math.h"
#include "config.h"
#include "logging.h"
#include "safe_memory.h"

namespace tt3_vr {

namespace {

using DoUpdateFn = int(__fastcall*)(void*, void*, unsigned);
using InitFromCameraFn = void(__fastcall*)(void*, const void*, const void*, const void*);
using SetViewProjectionFn = void(__fastcall*)(void*, const float*, const float*);
using RebuildFrustumFn = void(__fastcall*)(void*);

DoUpdateFn g_orig_do_update = nullptr;
InitFromCameraFn g_orig_init_from_camera = nullptr;
SetViewProjectionFn g_set_view_projection = nullptr;
RebuildFrustumFn g_rebuild_frustum = nullptr;

OffsetTable g_offsets{};
std::uintptr_t g_node_transforms_static = 0;
const bool* g_lock_culling_query = nullptr;
TestConfig g_cfg{};

enum class OffsetMode : int {
    Off = 0,
    Left = 1,
    Right = 2,
};

std::atomic<int> g_static_mode{0};  // OffsetMode
std::atomic<bool> g_afr_enabled{false};
std::atomic<bool> g_boost_scale{false};
std::atomic<bool> g_force_log_next{true};

thread_local std::uintptr_t t_renderer = 0;
std::uint64_t g_frame_counter = 0;
LARGE_INTEGER g_qpc_freq{};
LARGE_INTEGER g_last_qpc{};
double g_ema_dt_ms = 16.667;
ULONGLONG g_last_log_tick = 0;
bool g_prev_f7 = false;
bool g_prev_f8 = false;
bool g_prev_f9 = false;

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
    const bool f7 = (GetAsyncKeyState(VK_F7) & 0x8000) != 0;
    const bool f8 = (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
    const bool f9 = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;

    if (f7 && !g_prev_f7) {
        g_afr_enabled.store(false);
        const int next = (g_static_mode.load() + 1) % 3;
        g_static_mode.store(next);
        const char* names[] = {"OFF", "LEFT (-IPD/2)", "RIGHT (+IPD/2)"};
        Log::Line("[hotkey] F7 -> static eye offset: %s (AFR disabled)", names[next]);
        g_force_log_next.store(true);
    }
    if (f8 && !g_prev_f8) {
        const bool next = !g_afr_enabled.load();
        g_afr_enabled.store(next);
        Log::Line("[hotkey] F8 -> Alternate-Frame Rendering (AFR): %s", next ? "ON" : "OFF");
        g_force_log_next.store(true);
    }
    if (f9 && !g_prev_f9) {
        const bool next = !g_boost_scale.load();
        g_boost_scale.store(next);
        const float eff_scale = next ? (g_cfg.eye_offset_scale * 5.0f) : g_cfg.eye_offset_scale;
        Log::Line("[hotkey] F9 -> IPD scale: %.2fx (effective full IPD = %.4f units)",
                  eff_scale, g_cfg.ipd_meters * eff_scale);
        g_force_log_next.store(true);
    }

    g_prev_f7 = f7;
    g_prev_f8 = f8;
    g_prev_f9 = f9;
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

struct Matrix34Raw {
    float m[kMatrix34Floats];
};

bool ReadCameraWorldTransform(std::uintptr_t camera_addr, float out[kMatrix34Floats]) {
    std::int32_t node = -1;
    std::uintptr_t transforms = 0;
    if (!SafeRead(camera_addr + g_offsets.camera_node_index, node) || node < 0) return false;
    if (!SafeRead(g_node_transforms_static, transforms) || transforms == 0) return false;
    const std::uintptr_t addr = transforms + static_cast<std::uintptr_t>(node) * g_offsets.node_transform_stride;
    Matrix34Raw mat{};
    if (!SafeRead(addr, mat)) return false;
    std::memcpy(out, mat.m, sizeof(mat.m));
    return true;
}

void RebuildViewFromWorld(std::uintptr_t view, const float world[kMatrix34Floats], float out_proj[kMatrix44Floats]) {
    const std::uintptr_t transform = view + g_offsets.view_transform;
    std::memcpy(out_proj,
                reinterpret_cast<const void*>(transform + g_offsets.transform_projection),
                sizeof(float) * kMatrix44Floats);
    float view_mat[kMatrix44Floats];
    RigidViewMatrix(world, view_mat);
    g_set_view_projection(reinterpret_cast<void*>(transform), view_mat, out_proj);

    const float eye[3] = { world[3], world[7], world[11] };
    std::memcpy(reinterpret_cast<void*>(view + g_offsets.view_eye), eye, sizeof(eye));
    if (g_lock_culling_query && !*g_lock_culling_query) {
        std::memcpy(reinterpret_cast<void*>(view + g_offsets.view_culling_eye), eye, sizeof(eye));
    }
    g_rebuild_frustum(reinterpret_cast<void*>(view));
}

int __fastcall DoUpdateDetour(void* renderer, void* context, unsigned flags) {
    ++g_frame_counter;
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    if (g_last_qpc.QuadPart != 0 && g_qpc_freq.QuadPart > 0) {
        const double dt_ms = static_cast<double>(now.QuadPart - g_last_qpc.QuadPart) * 1000.0
                           / static_cast<double>(g_qpc_freq.QuadPart);
        if (dt_ms > 0.1 && dt_ms < 500.0) {
            g_ema_dt_ms = g_ema_dt_ms * 0.9 + dt_ms * 0.1;
        }
    }
    g_last_qpc = now;

    PollHotkeys();

    t_renderer = reinterpret_cast<std::uintptr_t>(renderer);
    const int res = g_orig_do_update(renderer, context, flags);
    t_renderer = 0;
    return res;
}

void __fastcall InitFromCameraDetour(void* view, const void* camera, const void* viewport, const void* offset) {
    g_orig_init_from_camera(view, camera, viewport, offset);

    const auto view_addr = reinterpret_cast<std::uintptr_t>(view);
    const auto cam_addr = reinterpret_cast<std::uintptr_t>(camera);
    if (!IsMainView(view_addr, cam_addr)) return;

    float clean[kMatrix34Floats]{};
    if (!ReadCameraWorldTransform(cam_addr, clean)) return;

    const float scale = g_boost_scale.load() ? (g_cfg.eye_offset_scale * 5.0f) : g_cfg.eye_offset_scale;
    const float half_ipd = 0.5f * g_cfg.ipd_meters * scale;

    float dx = 0.0f;
    const char* state_label = "OFF";
    if (g_afr_enabled.load()) {
        const bool is_right = (g_frame_counter & 1u) != 0;
        dx = is_right ? +half_ipd : -half_ipd;
        state_label = is_right ? "AFR-RIGHT" : "AFR-LEFT";
    } else {
        const auto mode = static_cast<OffsetMode>(g_static_mode.load());
        if (mode == OffsetMode::Left) {
            dx = -half_ipd;
            state_label = "LEFT";
        } else if (mode == OffsetMode::Right) {
            dx = +half_ipd;
            state_label = "RIGHT";
        }
    }

    float shifted[kMatrix34Floats]{};
    ApplyCameraLocalOffset(clean, dx, 0.0f, 0.0f, shifted);

    float proj[kMatrix44Floats]{};
    if (dx != 0.0f) {
        RebuildViewFromWorld(view_addr, shifted, proj);
    } else {
        std::memcpy(proj,
                    reinterpret_cast<const void*>(view_addr + g_offsets.view_transform + g_offsets.transform_projection),
                    sizeof(proj));
    }

    const ULONGLONG tick = GetTickCount64();
    const bool forced = g_force_log_next.exchange(false);
    if (forced || (tick - g_last_log_tick >= g_cfg.log_interval_ms)) {
        g_last_log_tick = tick;
        float fov_rad = 0.0f;
        SafeRead(cam_addr + g_offsets.camera_fov, fov_rad);
        const double fps = g_ema_dt_ms > 0.01 ? (1000.0 / g_ema_dt_ms) : 0.0;

        Log::Line("[frame %llu] dt=%.2fms (%.1f FPS) | mode=%s dx=%+.4f | fov=%.4f rad | proj[0]=%.4f proj[5]=%.4f",
                  static_cast<unsigned long long>(g_frame_counter), g_ema_dt_ms, fps,
                  state_label, dx, fov_rad, proj[0], proj[5]);
        Log::Line("  clean_eye=(%.4f, %.4f, %.4f) -> shifted_eye=(%.4f, %.4f, %.4f) | right=(%.3f,%.3f,%.3f) up=(%.3f,%.3f,%.3f) fwd=(%.3f,%.3f,%.3f)",
                  clean[3], clean[7], clean[11],
                  shifted[3], shifted[7], shifted[11],
                  clean[0], clean[4], clean[8],
                  clean[1], clean[5], clean[9],
                  -clean[2], -clean[6], -clean[10]);
    }
}

DWORD WINAPI InitThread(LPVOID) {
    QueryPerformanceFrequency(&g_qpc_freq);

    const std::wstring dir = GetExeDir();
    Log::Open(dir + L"\\TT3VRTest.log");
    Log::Line("=== TT3 VR Phase 1 Feasibility Test (TT3VRTest.asi) ===");
    Log::Line("Hotkeys: F7=cycle OFF/LEFT/RIGHT | F8=toggle AFR | F9=cycle 1x/5x IPD scale");

    g_cfg = LoadOrCreateConfig(dir + L"\\TT3VRTest.ini");
    Log::Line("[config] IPD_Meters=%.4f EyeOffsetScale=%.2f LogIntervalMs=%u",
              g_cfg.ipd_meters, g_cfg.eye_offset_scale, g_cfg.log_interval_ms);

    HMODULE game_mod = GetModuleHandleW(nullptr);
    PeFingerprint fp{};
    if (!ReadPeFingerprint(game_mod, fp)) {
        Log::Line("[build] ERROR: could not read TT3.exe PE headers; staying dormant");
        return 0;
    }
    Log::Line("[build] TT3.exe fingerprint: TimeDateStamp=0x%08X SizeOfImage=0x%08X CheckSum=0x%08X",
              fp.TimeDateStamp, fp.SizeOfImage, fp.CheckSum);

    if (!fp.Matches(kSteamProfile_20241212.Fingerprint)) {
        Log::Line("[build] ERROR: fingerprint does not match %s; staying dormant",
                  kSteamProfile_20241212.Name);
        return 0;
    }

    g_offsets = kSteamProfile_20241212.Offsets;
    const auto base = reinterpret_cast<std::uintptr_t>(game_mod);
    g_node_transforms_static = base + g_offsets.node_transforms_ptr_rva;
    g_lock_culling_query = reinterpret_cast<const bool*>(base + g_offsets.lock_culling_query_rva);
    g_set_view_projection = reinterpret_cast<SetViewProjectionFn>(base + g_offsets.set_view_projection_rva);
    g_rebuild_frustum = reinterpret_cast<RebuildFrustumFn>(base + g_offsets.rebuild_frustum_rva);

    if (MH_Initialize() != MH_OK) {
        Log::Line("[hook] ERROR: MH_Initialize failed");
        return 0;
    }

    void* do_update_target = reinterpret_cast<void*>(base + g_offsets.renderer_do_update_rva);
    void* init_cam_target = reinterpret_cast<void*>(base + g_offsets.init_from_camera_rva);

    if (MH_CreateHook(do_update_target, reinterpret_cast<void*>(&DoUpdateDetour),
                      reinterpret_cast<void**>(&g_orig_do_update)) != MH_OK
        || MH_EnableHook(do_update_target) != MH_OK) {
        Log::Line("[hook] ERROR: failed to hook Renderer::DoUpdate at %p", do_update_target);
        return 0;
    }

    if (MH_CreateHook(init_cam_target, reinterpret_cast<void*>(&InitFromCameraDetour),
                      reinterpret_cast<void**>(&g_orig_init_from_camera)) != MH_OK
        || MH_EnableHook(init_cam_target) != MH_OK) {
        Log::Line("[hook] ERROR: failed to hook ViewContext::InitFromCamera at %p", init_cam_target);
        MH_DisableHook(do_update_target);
        return 0;
    }

    Log::Line("[hook] SUCCESS: hooked Renderer::DoUpdate (%p) and ViewContext::InitFromCamera (%p) [profile %s]",
              do_update_target, init_cam_target, kSteamProfile_20241212.Name);
    return 0;
}

}  // namespace

void Initialize() {
    if (!IsTargetGameProcess()) return;

    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                       reinterpret_cast<LPCWSTR>(&Initialize), &self);

    HANDLE thread = CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    if (thread) CloseHandle(thread);
}

}  // namespace tt3_vr
