// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors

#include "vr/vr_input.h"

#include <xinput.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstring>
#include <mutex>

#include "MinHook.h"
#include "logging.h"

namespace tt3_vr {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kRadToDeg = 180.0f / kPi;

using XInputGetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
using XInputSetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_VIBRATION*);
using XInputGetCapabilitiesFn = DWORD(WINAPI*)(DWORD, DWORD, XINPUT_CAPABILITIES*);

struct XInputHookSlot {
    const wchar_t* dll_name = nullptr;
    XInputGetStateFn orig_get_state = nullptr;
    XInputSetStateFn orig_set_state = nullptr;
    XInputGetCapabilitiesFn orig_get_caps = nullptr;
};

XInputHookSlot g_slots[3] = {
    {L"XINPUT1_3.dll", nullptr, nullptr, nullptr},
    {L"xinput1_4.dll", nullptr, nullptr, nullptr},
    {L"xinput9_1_0.dll", nullptr, nullptr, nullptr},
};

struct MappedButtons {
    uint16_t a = XINPUT_GAMEPAD_A;
    uint16_t b = XINPUT_GAMEPAD_B;
    uint16_t x = XINPUT_GAMEPAD_X;
    uint16_t y = XINPUT_GAMEPAD_Y;
    uint16_t left_grip = XINPUT_GAMEPAD_LEFT_SHOULDER;
    uint16_t right_grip = XINPUT_GAMEPAD_RIGHT_SHOULDER;
    uint16_t menu = XINPUT_GAMEPAD_START;
    uint16_t l3 = XINPUT_GAMEPAD_RIGHT_SHOULDER;
    uint16_t r3 = XINPUT_GAMEPAD_RIGHT_THUMB;
};

std::mutex g_input_mutex;
VrConfig g_in_cfg{};
MappedButtons g_btn_map{};
XINPUT_GAMEPAD g_virtual_pad{};
bool g_ctrl_active = false;
bool g_suppress_game = false;
ULONGLONG g_menu_swallow_until = 0;
bool g_wait_sticks_released = false;
ULONGLONG g_l3_down_since = 0;
ULONGLONG g_l3_pulse_until = 0;
bool g_l3_long_fired = false;
DWORD g_packet_num = 1;

// Steering calibration
float g_lean_ref_roll_deg = 0.0f;
float g_bar_ref_roll_deg = 0.0f;
float g_bar_ref_twist_deg = 0.0f;
float g_bar_filtered = 0.0f;
float g_lean_filtered = 0.0f;
ULONGLONG g_steer_filter_tick = 0;
bool g_bar_calibrated = false;

// Rumble state from XInputSetState
std::atomic<float> g_rumble_left{0.0f};
std::atomic<float> g_rumble_right{0.0f};
std::atomic<ULONGLONG> g_rumble_tick{0};

std::atomic<float> g_last_steer_x{0.0f};
std::atomic<float> g_last_throttle{0.0f};
std::atomic<float> g_last_brake{0.0f};
std::atomic<float> g_last_bar_roll_rad{0.0f};
std::atomic<float> g_tracked_twist_throttle{0.0f};
bool g_has_bar_center = false;
XrVector3f g_bar_center{};
XrQuaternionf g_bar_yaw_q{0.0f, 0.0f, 0.0f, 1.0f};

// ---- Detachable arms / grabbable bars ----
VrInput::GrabState g_grab{};
bool g_grip_down[2] = {false, false};       // debounced squeeze state
ULONGLONG g_grip_edge_tick[2] = {0, 0};     // last squeeze edge time (debounce)
bool g_ready_armed[2] = {true, true};       // grab-ready pulse re-arms after leaving radius * hysteresis
float g_grab_neutral_deg = 0.0f;            // bar angle when the second hand grabbed
float g_grab_filtered = 0.0f;
int g_prev_held_count = 0;
ULONGLONG g_tick_until[2] = {0, 0};
ULONGLONG g_ready_until[2] = {0, 0};
float g_tick_amp[2] = {0.0f, 0.0f};
float g_ready_amp[2] = {0.0f, 0.0f};
XrPosef g_head_pose{};
bool g_head_pose_valid = false;
constexpr float kGripSpanHalf = 0.27f;     // 54 cm sportbike clip-on grip span (matches hands renderer)
constexpr ULONGLONG kGripDebounceMs = 150;
float g_arm_calib_scale = 1.0f;
float g_twist_brake_filtered = 0.0f;       // smoothed twist-forward front brake (0..1)
ULONGLONG g_twist_brake_tick = 0;

float ApplyDeadzone(float v, float dz) {
    const float av = std::fabs(v);
    if (av <= dz) return 0.0f;
    const float scaled = (av - dz) / (1.0f - dz);
    return (v < 0.0f) ? -std::min(scaled, 1.0f) : std::min(scaled, 1.0f);
}

SHORT FloatToThumb(float v) {
    const float c = std::clamp(v, -1.0f, 1.0f);
    return static_cast<SHORT>(std::lround(c * 32767.0f));
}

BYTE FloatToTrigger(float v) {
    const float c = std::clamp(v, 0.0f, 1.0f);
    return static_cast<BYTE>(std::lround(c * 255.0f));
}

SHORT MergeAxis(SHORT real_v, SHORT virt_v) {
    return (std::abs(static_cast<int>(virt_v)) >= std::abs(static_cast<int>(real_v))) ? virt_v : real_v;
}

float ComputeRightHandPitchDeg(const XrPosef& grip_pose, const Quat& ref_inv_yaw) {
    const Quat q_raw{grip_pose.orientation.x, grip_pose.orientation.y,
                     grip_pose.orientation.z, grip_pose.orientation.w};
    const Quat q_rel = QuatNormalize(QuatMul(ref_inv_yaw, q_raw));
    const Vec3 fwd = QuatRotate(q_rel, {0.0f, 0.0f, -1.0f});
    const float horiz = std::sqrt(fwd.x * fwd.x + fwd.z * fwd.z);
    return std::atan2(fwd.y, horiz) * kRadToDeg;
}

float ComputeHandlebarRollDeg(const XrPosef& left_p, const XrPosef& right_p, const Quat& ref_inv_yaw) {
    const Vec3 diff_world{
        right_p.position.x - left_p.position.x,
        right_p.position.y - left_p.position.y,
        right_p.position.z - left_p.position.z,
    };
    const Vec3 d = QuatRotate(ref_inv_yaw, diff_world);
    const float span_x = std::max(0.05f, d.x);
    // Real motorcycle handlebar steering combines:
    // 1. Horizontal bar YAW (XZ plane): pushing left hand forward (-Z) and pulling right hand back (+Z)
    //    gives d.z > 0 -> steer right (+), 1:1 with turning real front-fork handlebars.
    // 2. Frontal bar ROLL (XY plane): tilting right lowers right hand (-Y), so -d.y > 0 -> steer right (+).
    const float yaw_deg  = std::atan2(d.z, span_x) * kRadToDeg;
    const float roll_deg = std::atan2(-d.y, span_x) * kRadToDeg;
    return yaw_deg + 0.55f * roll_deg;
}


// Resolves the virtual bar frame: calibrated centre if available, else estimated from the HMD pose.
bool ResolveBarFrame(XrVector3f& center, Quat& yaw_q) {
    if (g_has_bar_center) {
        center = g_bar_center;
        yaw_q = {g_bar_yaw_q.x, g_bar_yaw_q.y, g_bar_yaw_q.z, g_bar_yaw_q.w};
        return true;
    }
    if (!g_head_pose_valid) return false;
    const Quat hq{g_head_pose.orientation.x, g_head_pose.orientation.y, g_head_pose.orientation.z, g_head_pose.orientation.w};
    const Quat yaw = QuatYawOnly(hq);
    const Vec3 off = QuatRotate(yaw, {0.0f, -0.32f, -0.38f});
    center = {g_head_pose.position.x + off.x, g_head_pose.position.y + off.y, g_head_pose.position.z + off.z};
    yaw_q = yaw;
    return true;
}

float Dist3(const XrVector3f& a, const XrVector3f& b) {
    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// Turns the bar about its forward (-Z) axis. Positive angle = turned right (matches hands renderer roll).
Quat BarTurnQuat(const Quat& yaw_q, float angle_rad) {
    const float h = 0.5f * angle_rad;
    return QuatNormalize(QuatMul(yaw_q, {0.0f, 0.0f, -std::sin(h), std::cos(h)}));
}

void GripPoseFor(const XrVector3f& center, const Quat& bar_q, int hand, float right_twist_rad, XrPosef& out) {
    const float side = (hand == 0) ? -1.0f : 1.0f;
    const Vec3 off = QuatRotate(bar_q, {side * kGripSpanHalf, 0.0f, 0.0f});
    out.position = {center.x + off.x, center.y + off.y, center.z + off.z};
    const float ang = (hand == 0) ? -0.10f : 0.10f;  // slight inward grip angle (matches snap mode)
    Quat q = QuatNormalize(QuatMul(bar_q, {0.0f, std::sin(ang), 0.0f, std::cos(ang)}));
    if (hand == 1 && std::fabs(right_twist_rad) > 1e-4f) {
        const Quat tw{std::sin(0.5f * right_twist_rad), 0.0f, 0.0f, std::cos(0.5f * right_twist_rad)};
        q = QuatNormalize(QuatMul(q, tw));
    }
    out.orientation = {q.x, q.y, q.z, q.w};
}

// Bar turn angle from the two hand positions: mostly the roll of the hand-to-hand line in the
// frontal plane, blended with its yaw in the horizontal plane (bars that swing fore/aft).
float ComputeGrabBarAngleDeg(const XrPosef& l, const XrPosef& r, const Quat& inv_yaw) {
    const Vec3 d = QuatRotate(inv_yaw, {r.position.x - l.position.x, r.position.y - l.position.y, r.position.z - l.position.z});
    const float roll = std::atan2(-d.y, std::max(0.05f, d.x)) * kRadToDeg;
    // Right hand moving back (+Z) while turning right -> +
    const float yaw = std::atan2(d.z, std::max(0.05f, d.x)) * kRadToDeg;
    return 0.75f * roll + 0.25f * yaw;
}

void ReleaseAllGrabs() {
    g_grab.held[0] = g_grab.held[1] = false;
    g_twist_brake_filtered = 0.0f;
    g_grab.steer_active = false;
    g_grab.bar_angle_rad = 0.0f;
    g_grab_filtered = 0.0f;
    g_prev_held_count = 0;
}

DWORD HandleGetState(int slot_idx, DWORD dwUserIndex, XINPUT_STATE* pState) {
    if (!pState) return ERROR_BAD_ARGUMENTS;

    XInputGetStateFn orig = g_slots[slot_idx].orig_get_state;
    XINPUT_STATE real_state{};
    const DWORD real_res = orig ? orig(dwUserIndex, &real_state) : ERROR_DEVICE_NOT_CONNECTED;

    std::lock_guard<std::mutex> lk(g_input_mutex);
    if (!g_in_cfg.controller_enabled || static_cast<int>(dwUserIndex) != g_in_cfg.controller_slot) {
        if (real_res == ERROR_SUCCESS) *pState = real_state;
        return real_res;
    }

    if (g_suppress_game) {
        std::memset(pState, 0, sizeof(*pState));
        pState->dwPacketNumber = g_packet_num;
        return ERROR_SUCCESS;
    }

    const bool override_real = g_in_cfg.controller_override_real_pad && g_ctrl_active;
    if (real_res == ERROR_SUCCESS && !override_real) {
        *pState = real_state;
        if (g_ctrl_active) {
            pState->Gamepad.wButtons |= g_virtual_pad.wButtons;
            pState->Gamepad.bLeftTrigger = std::max(pState->Gamepad.bLeftTrigger, g_virtual_pad.bLeftTrigger);
            pState->Gamepad.bRightTrigger = std::max(pState->Gamepad.bRightTrigger, g_virtual_pad.bRightTrigger);
            pState->Gamepad.sThumbLX = MergeAxis(pState->Gamepad.sThumbLX, g_virtual_pad.sThumbLX);
            pState->Gamepad.sThumbLY = MergeAxis(pState->Gamepad.sThumbLY, g_virtual_pad.sThumbLY);
            pState->Gamepad.sThumbRX = MergeAxis(pState->Gamepad.sThumbRX, g_virtual_pad.sThumbRX);
            pState->Gamepad.sThumbRY = MergeAxis(pState->Gamepad.sThumbRY, g_virtual_pad.sThumbRY);
            pState->dwPacketNumber = real_state.dwPacketNumber ^ g_packet_num;
        }
        return ERROR_SUCCESS;
    }

    pState->dwPacketNumber = g_packet_num;
    pState->Gamepad = g_virtual_pad;
    return ERROR_SUCCESS;
}

DWORD HandleSetState(int slot_idx, DWORD dwUserIndex, XINPUT_VIBRATION* pVibration) {
    XInputSetStateFn orig = g_slots[slot_idx].orig_set_state;
    const DWORD real_res = orig ? orig(dwUserIndex, pVibration) : ERROR_DEVICE_NOT_CONNECTED;

    bool is_our_slot = false;
    {
        std::lock_guard<std::mutex> lk(g_input_mutex);
        is_our_slot = g_in_cfg.controller_enabled && static_cast<int>(dwUserIndex) == g_in_cfg.controller_slot;
    }

    if (is_our_slot && pVibration) {
        g_rumble_left.store(static_cast<float>(pVibration->wLeftMotorSpeed) / 65535.0f);
        g_rumble_right.store(static_cast<float>(pVibration->wRightMotorSpeed) / 65535.0f);
        g_rumble_tick.store(GetTickCount64());
        return ERROR_SUCCESS;
    }
    return real_res;
}

DWORD HandleGetCapabilities(int slot_idx, DWORD dwUserIndex, DWORD dwFlags, XINPUT_CAPABILITIES* pCaps) {
    if (!pCaps) return ERROR_BAD_ARGUMENTS;
    XInputGetCapabilitiesFn orig = g_slots[slot_idx].orig_get_caps;
    const DWORD real_res = orig ? orig(dwUserIndex, dwFlags, pCaps) : ERROR_DEVICE_NOT_CONNECTED;
    if (real_res == ERROR_SUCCESS) return ERROR_SUCCESS;

    bool is_our_slot = false;
    {
        std::lock_guard<std::mutex> lk(g_input_mutex);
        is_our_slot = g_in_cfg.controller_enabled && static_cast<int>(dwUserIndex) == g_in_cfg.controller_slot;
    }
    if (!is_our_slot) return real_res;

    std::memset(pCaps, 0, sizeof(*pCaps));
    pCaps->Type = XINPUT_DEVTYPE_GAMEPAD;
    pCaps->SubType = XINPUT_DEVSUBTYPE_GAMEPAD;
    pCaps->Flags = 0;
    pCaps->Gamepad.wButtons = 0xF3FF;
    pCaps->Gamepad.bLeftTrigger = 255;
    pCaps->Gamepad.bRightTrigger = 255;
    pCaps->Gamepad.sThumbLX = 32767;
    pCaps->Gamepad.sThumbLY = 32767;
    pCaps->Gamepad.sThumbRX = 32767;
    pCaps->Gamepad.sThumbRY = 32767;
    pCaps->Vibration.wLeftMotorSpeed = 65535;
    pCaps->Vibration.wRightMotorSpeed = 65535;
    return ERROR_SUCCESS;
}

#define DEFINE_XINPUT_DETOURS(IDX)     DWORD WINAPI GetStateDetour_##IDX(DWORD u, XINPUT_STATE* s) { return HandleGetState(IDX, u, s); }     DWORD WINAPI SetStateDetour_##IDX(DWORD u, XINPUT_VIBRATION* v) { return HandleSetState(IDX, u, v); }     DWORD WINAPI GetCapsDetour_##IDX(DWORD u, DWORD f, XINPUT_CAPABILITIES* c) { return HandleGetCapabilities(IDX, u, f, c); }

DEFINE_XINPUT_DETOURS(0)
DEFINE_XINPUT_DETOURS(1)
DEFINE_XINPUT_DETOURS(2)

}  // namespace

uint16_t VrInput::ParseButtonMask(const std::string& name) {
    std::string u;
    for (char ch : name) {
        if (!std::isspace(static_cast<unsigned char>(ch))) {
            u.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
        }
    }
    if (u == "A") return XINPUT_GAMEPAD_A;
    if (u == "B") return XINPUT_GAMEPAD_B;
    if (u == "X") return XINPUT_GAMEPAD_X;
    if (u == "Y") return XINPUT_GAMEPAD_Y;
    if (u == "LB" || u == "L1" || u == "LEFT_SHOULDER") return XINPUT_GAMEPAD_LEFT_SHOULDER;
    if (u == "RB" || u == "R1" || u == "RIGHT_SHOULDER") return XINPUT_GAMEPAD_RIGHT_SHOULDER;
    if (u == "START" || u == "MENU") return XINPUT_GAMEPAD_START;
    if (u == "BACK" || u == "VIEW" || u == "SELECT") return XINPUT_GAMEPAD_BACK;
    if (u == "L3" || u == "LEFT_THUMB") return XINPUT_GAMEPAD_LEFT_THUMB;
    if (u == "R3" || u == "RIGHT_THUMB") return XINPUT_GAMEPAD_RIGHT_THUMB;
    if (u == "DPAD_UP") return XINPUT_GAMEPAD_DPAD_UP;
    if (u == "DPAD_DOWN") return XINPUT_GAMEPAD_DPAD_DOWN;
    if (u == "DPAD_LEFT") return XINPUT_GAMEPAD_DPAD_LEFT;
    if (u == "DPAD_RIGHT") return XINPUT_GAMEPAD_DPAD_RIGHT;
    return 0;
}

bool VrInput::InstallXInputHooks() {
    XInputGetStateFn gs_detours[3] = {&GetStateDetour_0, &GetStateDetour_1, &GetStateDetour_2};
    XInputSetStateFn ss_detours[3] = {&SetStateDetour_0, &SetStateDetour_1, &SetStateDetour_2};
    XInputGetCapabilitiesFn gc_detours[3] = {&GetCapsDetour_0, &GetCapsDetour_1, &GetCapsDetour_2};

    int hooked_dlls = 0;
    for (int i = 0; i < 3; ++i) {
        HMODULE mod = GetModuleHandleW(g_slots[i].dll_name);
        if (!mod && i == 0) {
            mod = LoadLibraryW(g_slots[i].dll_name);
        }
        if (!mod) continue;

        auto resolve = [&](const char* name, WORD ord) -> void* {
            void* p = reinterpret_cast<void*>(GetProcAddress(mod, name));
            if (!p) p = reinterpret_cast<void*>(GetProcAddress(mod, MAKEINTRESOURCEA(ord)));
            return p;
        };

        void* p_gs = resolve("XInputGetState", 2);
        void* p_ss = resolve("XInputSetState", 3);
        void* p_gc = resolve("XInputGetCapabilities", 4);

        bool any = false;
        if (p_gs && MH_CreateHook(p_gs, reinterpret_cast<void*>(gs_detours[i]),
                                  reinterpret_cast<void**>(&g_slots[i].orig_get_state)) == MH_OK
            && MH_EnableHook(p_gs) == MH_OK) {
            any = true;
        }
        if (p_ss && MH_CreateHook(p_ss, reinterpret_cast<void*>(ss_detours[i]),
                                  reinterpret_cast<void**>(&g_slots[i].orig_set_state)) == MH_OK
            && MH_EnableHook(p_ss) == MH_OK) {
            any = true;
        }
        if (p_gc && MH_CreateHook(p_gc, reinterpret_cast<void*>(gc_detours[i]),
                                  reinterpret_cast<void**>(&g_slots[i].orig_get_caps)) == MH_OK
            && MH_EnableHook(p_gc) == MH_OK) {
            any = true;
        }
        if (any) {
            ++hooked_dlls;
            Log::Line("[input] Hooked XInput (%ls): GetState=%p SetState=%p GetCaps=%p",
                      g_slots[i].dll_name, p_gs, p_ss, p_gc);
        }
    }
    return hooked_dlls > 0;
}

void VrInput::UpdateConfig(const VrConfig& cfg) {
    std::lock_guard<std::mutex> lk(g_input_mutex);
    g_in_cfg = cfg;
    g_btn_map.a = ParseButtonMask(cfg.map_a);
    g_btn_map.b = ParseButtonMask(cfg.map_b);
    g_btn_map.x = ParseButtonMask(cfg.map_x);
    g_btn_map.y = ParseButtonMask(cfg.map_y);
    g_btn_map.left_grip = ParseButtonMask(cfg.map_left_grip);
    g_btn_map.right_grip = ParseButtonMask(cfg.map_right_grip);
    g_btn_map.menu = ParseButtonMask(cfg.map_menu);
    g_btn_map.l3 = ParseButtonMask(cfg.map_left_stick_click);
    g_btn_map.r3 = ParseButtonMask(cfg.map_right_stick_click);
}

void VrInput::CalibrateNeutral(const Quat& hmd_rel_q,
                               const XrControllerState& ctrl,
                               const Quat& ref_inv_yaw) {
    std::lock_guard<std::mutex> lk(g_input_mutex);
    g_lean_ref_roll_deg = QuatRollRad(hmd_rel_q) * kRadToDeg;
    g_bar_filtered = 0.0f;
    if (ctrl.left_pose_valid && ctrl.right_pose_valid) {
        g_bar_ref_roll_deg = ComputeHandlebarRollDeg(ctrl.left_grip_pose, ctrl.right_grip_pose, ref_inv_yaw);
        g_bar_ref_twist_deg = ComputeRightHandPitchDeg(ctrl.right_grip_pose, ref_inv_yaw);
        g_bar_calibrated = true;
        // Arm-length calibration: rider arm span ~ distance between the hands at the neutral bar pose.
        {
            const float dx = ctrl.right_grip_pose.position.x - ctrl.left_grip_pose.position.x;
            const float dy = ctrl.right_grip_pose.position.y - ctrl.left_grip_pose.position.y;
            const float dz = ctrl.right_grip_pose.position.z - ctrl.left_grip_pose.position.z;
            const float span = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (span > 0.25f && span < 1.10f) {
                g_arm_calib_scale = std::clamp(span / 0.54f, 0.80f, 1.25f);
                Log::Line("[arms] Calibrated arm length scale %.2f from hand span %.2f m", g_arm_calib_scale, span);
            }
        }
        g_bar_center = {
            0.5f * (ctrl.left_grip_pose.position.x + ctrl.right_grip_pose.position.x),
            0.5f * (ctrl.left_grip_pose.position.y + ctrl.right_grip_pose.position.y),
            0.5f * (ctrl.left_grip_pose.position.z + ctrl.right_grip_pose.position.z),
        };
        const Quat yaw_q = QuatConj(ref_inv_yaw);
        g_bar_yaw_q = {yaw_q.x, yaw_q.y, yaw_q.z, yaw_q.w};
        g_has_bar_center = true;
    } else {
        g_bar_ref_roll_deg = 0.0f;
        g_bar_ref_twist_deg = 0.0f;
        g_bar_calibrated = false;
    }
    Log::Line("[input] Calibrated steering neutral: lean_roll=%.1f deg bar_roll=%.1f deg twist=%.1f deg",
              g_lean_ref_roll_deg, g_bar_ref_roll_deg, g_bar_ref_twist_deg);
}

void VrInput::NotifyMenuToggled() {
    std::lock_guard<std::mutex> lk(g_input_mutex);
    g_menu_swallow_until = GetTickCount64() + 500;
    g_wait_sticks_released = true;
    g_l3_down_since = 0;
    g_suppress_game = true;
    g_virtual_pad.wButtons = 0;
    ++g_packet_num;
}

void VrInput::ReleaseVirtualPad() {
    std::lock_guard<std::mutex> lk(g_input_mutex);
    g_ctrl_active = false;
    g_suppress_game = false;
    g_virtual_pad = XINPUT_GAMEPAD{};
    ReleaseAllGrabs();
    g_grab.enabled = false;
}

void VrInput::UpdateFrame(const XrControllerState& ctrl,
                          const Quat& hmd_rel_q,
                          const Vec3& hmd_rel_p,
                          const Quat& ref_inv_yaw,
                          bool suppress_game_input,
                          bool riding) {
    std::lock_guard<std::mutex> lk(g_input_mutex);
    const ULONGLONG now_in = GetTickCount64();
    if (!ctrl.left_stick_click && !ctrl.right_stick_click) {
        g_wait_sticks_released = false;
    }
    if (ctrl.left_stick_click && !ctrl.right_stick_click && !g_wait_sticks_released && now_in >= g_menu_swallow_until && !suppress_game_input) {
        if (g_l3_down_since == 0) {
            g_l3_down_since = now_in;
            g_l3_long_fired = false;
        }
    } else {
        if (g_l3_down_since != 0 && !ctrl.left_stick_click && !ctrl.right_stick_click && !g_wait_sticks_released && !g_l3_long_fired) {
            const ULONGLONG held_ms = now_in - g_l3_down_since;
            if (held_ms >= 30 && held_ms < 580) {
                // Short click L3 -> pulse Change Camera (g_btn_map.l3 = RB) for 90 ms
                g_l3_pulse_until = now_in + 90;
            }
        }
        g_l3_down_since = 0;
        g_l3_long_fired = false;
    }
    const bool swallow_active = suppress_game_input || (now_in < g_menu_swallow_until);
    g_suppress_game = swallow_active;
    g_ctrl_active = ctrl.active;

    XINPUT_GAMEPAD pad{};
    float lx = ApplyDeadzone(ctrl.left_stick_x, g_in_cfg.stick_deadzone);
    const float ly = ApplyDeadzone(ctrl.left_stick_y, g_in_cfg.stick_deadzone);
    const float rx = ApplyDeadzone(ctrl.right_stick_x, g_in_cfg.stick_deadzone);
    const float ry = ApplyDeadzone(ctrl.right_stick_y, g_in_cfg.stick_deadzone);
    float lt = ApplyDeadzone(ctrl.left_trigger, g_in_cfg.trigger_deadzone);
    float rt = ApplyDeadzone(ctrl.right_trigger, g_in_cfg.trigger_deadzone);

    // ---- Detachable arms: grabbable handlebars ----
    const bool grab_enabled = (g_in_cfg.arm_mode == 0) && g_in_cfg.grab_bars && riding && !suppress_game_input && ctrl.active;
    g_grab.enabled = grab_enabled;
    float grab_twist_thr = 0.0f;
    float twist_brake_target = 0.0f;
    bool twist_brake_active = false;
    if (!grab_enabled) {
        ReleaseAllGrabs();
        g_ready_armed[0] = g_ready_armed[1] = true;
        g_grip_down[0] = g_grip_down[1] = false;
    } else {
        XrVector3f bar_c{};
        Quat bar_yaw{0.0f, 0.0f, 0.0f, 1.0f};
        const bool have_bar = ResolveBarFrame(bar_c, bar_yaw);
        const ULONGLONG now = GetTickCount64();
        const float grip_val[2] = {ctrl.left_grip, ctrl.right_grip};
        const bool pose_ok[2] = {ctrl.left_pose_valid, ctrl.right_pose_valid};
        const XrPosef hand_pose[2] = {ctrl.left_grip_pose, ctrl.right_grip_pose};
        const float thr_on = g_in_cfg.grip_threshold;
        const float thr_off = std::max(0.05f, thr_on * 0.65f);
        const float radius = g_in_cfg.grab_radius;

        // Neutral (unturned) grip positions for range checks
        const Quat neutral_bar = BarTurnQuat(bar_yaw, g_grab.steer_active ? g_grab.bar_angle_rad : 0.0f);
        XrPosef neutral_grip[2]{};
        for (int h = 0; h < 2; ++h) GripPoseFor(bar_c, neutral_bar, h, 0.0f, neutral_grip[h]);

        for (int h = 0; h < 2 && have_bar; ++h) {
            // Debounced squeeze state with hysteresis
            bool pressed_edge = false;
            bool released_edge = false;
            if (!g_grip_down[h] && grip_val[h] >= thr_on) {
                if (now - g_grip_edge_tick[h] >= kGripDebounceMs || g_grip_edge_tick[h] == 0) {
                    g_grip_down[h] = true;
                    g_grip_edge_tick[h] = now;
                    pressed_edge = true;
                }
            } else if (g_grip_down[h] && grip_val[h] < thr_off) {
                g_grip_down[h] = false;
                g_grip_edge_tick[h] = now;
                released_edge = true;
            }

            const float dist = pose_ok[h] ? Dist3(hand_pose[h].position, neutral_grip[h].position) : 1e9f;
            const bool in_range = dist <= radius;
            g_grab.in_range[h] = in_range;

            bool want_grab_tick = false;
            bool want_release_tick = false;
            if (g_grab.held[h]) {
                if (!pose_ok[h]) {
                    g_grab.held[h] = false;
                    want_release_tick = true;
                } else if (g_in_cfg.grab_grip_mode == 0) {
                    if (!g_grip_down[h]) {  // hold mode: letting go of the grip releases
                        g_grab.held[h] = false;
                        want_release_tick = true;
                    }
                } else if (pressed_edge) {  // toggle mode: next squeeze releases
                    g_grab.held[h] = false;
                    want_release_tick = true;
                }
            } else if ((pressed_edge || (g_in_cfg.grab_grip_mode == 0 && g_grip_down[h])) && in_range) {
                g_grab.held[h] = true;
                want_grab_tick = true;
            }
            (void)released_edge;

            if (want_grab_tick || want_release_tick) {
                g_tick_until[h] = now + (want_grab_tick ? 70 : 45);
                g_tick_amp[h] = want_grab_tick ? 0.65f : 0.40f;
                g_ready_armed[h] = false;  // don't fire a ready pulse right after releasing inside the radius
                Log::Line("[arms] %s hand %s the bar (%s mode)", h == 0 ? "Left" : "Right",
                          want_grab_tick ? "grabbed" : "released", g_in_cfg.grab_grip_mode == 0 ? "hold" : "toggle");
            }

            // Grab-ready pulse: once per entry, re-armed only after leaving radius * 1.35
            if (!g_grab.held[h] && pose_ok[h]) {
                if (g_ready_armed[h] && dist <= radius) {
                    g_ready_armed[h] = false;
                    if (g_in_cfg.grab_ready_haptic && g_in_cfg.grab_ready_strength > 0.001f) {
                        g_ready_until[h] = now + 40;
                        g_ready_amp[h] = g_in_cfg.grab_ready_strength;
                    }
                } else if (!g_ready_armed[h] && dist > radius * 1.35f) {
                    g_ready_armed[h] = true;
                }
            }
        }
        if (!have_bar) ReleaseAllGrabs();

        // Steering from the hands while both hold the bar
        const int held_count = (g_grab.held[0] ? 1 : 0) + (g_grab.held[1] ? 1 : 0);
        if (held_count == 2 && pose_ok[0] && pose_ok[1]) {
            const Quat inv_yaw = QuatConj(bar_yaw);
            const float ang = ComputeGrabBarAngleDeg(ctrl.left_grip_pose, ctrl.right_grip_pose, inv_yaw);
            if (g_prev_held_count < 2) {
                g_grab_neutral_deg = ang;
                g_grab_filtered = 0.0f;
            }
            const float turn_deg = ang - g_grab_neutral_deg;
            const float dz = g_in_cfg.handlebar_deadzone_deg;
            float raw = 0.0f;
            if (std::fabs(turn_deg) > dz) {
                const float sign = (turn_deg < 0.0f) ? -1.0f : 1.0f;
                const float denom = std::max(5.0f, g_in_cfg.grab_steer_range_deg - dz);
                const float norm = std::clamp((std::fabs(turn_deg) - dz) / denom, 0.0f, 1.0f);
                const float curve = std::clamp(g_in_cfg.handlebar_curve, 1.0f, 2.5f);
                raw = sign * ((curve > 1.001f) ? std::pow(norm, curve) : norm);
            }
            const float sm = std::clamp(g_in_cfg.handlebar_smoothing, 0.0f, 0.5f);
            g_grab_filtered = (sm > 0.001f) ? (g_grab_filtered * sm + raw * (1.0f - sm)) : raw;
            g_grab.steer = std::clamp(g_grab_filtered * g_in_cfg.grab_steer_sensitivity, -1.0f, 1.0f);
            g_grab.bar_angle_rad = turn_deg * 0.0174532925f;
            g_grab.steer_active = true;

            if (g_in_cfg.grab_twist_throttle) {
                // Same neutral as twist throttle: the right-wrist pitch captured at Recenter & Calibrate
                // (0 if never calibrated). Positive twist = rolling back (throttle), negative = rolling forward.
                const float twist_deg = ComputeRightHandPitchDeg(ctrl.right_grip_pose, inv_yaw)
                                      - (g_bar_calibrated ? g_bar_ref_twist_deg : 0.0f);
                constexpr float kTwistDz = 5.0f;
                if (twist_deg > kTwistDz) {
                    const float denom = std::max(10.0f, g_in_cfg.handlebar_twist_range_deg - kTwistDz);
                    grab_twist_thr = std::clamp((twist_deg - kTwistDz) / denom, 0.0f, 1.0f);
                }
                // Twist-forward braking: forward past neutral by more than the dead zone applies front brake.
                // Only while twist throttle is on and both hands hold the bar (same gate as twist throttle).
                if (g_in_cfg.twist_brake) {
                    twist_brake_active = true;
                    const float fwd_deg = -twist_deg;
                    const float bdz = std::max(0.0f, g_in_cfg.twist_brake_deadzone_deg);
                    if (fwd_deg > bdz) {
                        const float norm = std::clamp((fwd_deg - bdz) / std::max(5.0f, g_in_cfg.twist_brake_range_deg), 0.0f, 1.0f);
                        const float curve = std::clamp(g_in_cfg.twist_brake_curve, 0.5f, 3.0f);
                        twist_brake_target = std::pow(norm, curve) * std::clamp(g_in_cfg.twist_brake_strength, 0.0f, 1.0f);
                    }
                }
            }
        } else {
            g_grab.steer_active = false;
            g_grab.steer = 0.0f;
            g_grab.bar_angle_rad = 0.0f;
            g_grab_filtered = 0.0f;
        }
        g_prev_held_count = held_count;

        // Current virtual grip poses (bar turned by the hands) for rendering held hands
        if (have_bar) {
            const Quat turned = BarTurnQuat(bar_yaw, g_grab.bar_angle_rad);
            for (int h = 0; h < 2; ++h) {
                GripPoseFor(bar_c, turned, h, (h == 1) ? -grab_twist_thr * 0.45f : 0.0f, g_grab.grip_pose[h]);
            }
            g_grab.grip_pose_valid = true;
        } else {
            g_grab.grip_pose_valid = false;
        }
    }
    if (grab_twist_thr > 0.0f) rt = std::max(rt, grab_twist_thr);

    // Light smoothing of the twist brake; resets to zero as soon as twist throttle / grab stops being active.
    {
        const ULONGLONG now_tb = GetTickCount64();
        float dt = (g_twist_brake_tick == 0 || now_tb < g_twist_brake_tick) ? 0.011f
                   : static_cast<float>(now_tb - g_twist_brake_tick) * 0.001f;
        g_twist_brake_tick = now_tb;
        dt = std::clamp(dt, 0.001f, 0.1f);
        if (!twist_brake_active || grab_twist_thr > 0.0f) {
            g_twist_brake_filtered = 0.0f;  // never brake from the twist while the twist is giving throttle
        } else {
            constexpr float kTau = 0.05f;  // seconds
            const float a = 1.0f - std::exp(-dt / kTau);
            g_twist_brake_filtered += (twist_brake_target - g_twist_brake_filtered) * a;
            if (g_twist_brake_filtered < 0.002f) g_twist_brake_filtered = 0.0f;
        }
    }
    if (g_twist_brake_filtered > 0.0f && grab_twist_thr <= 0.0f) {
        // Front brake = left trigger. max() with the player's left trigger, never added.
        lt = std::max(lt, std::clamp(g_twist_brake_filtered, 0.0f, 1.0f));
    }

    // Frame delta for the time-constant steering filters (frame-rate independent).
    float steer_dt = 0.0111f;
    {
        const ULONGLONG now_sf = GetTickCount64();
        if (g_steer_filter_tick != 0 && now_sf > g_steer_filter_tick) {
            steer_dt = std::clamp(static_cast<float>(now_sf - g_steer_filter_tick) * 0.001f, 0.001f, 0.1f);
        }
        g_steer_filter_tick = now_sf;
    }
    auto shape_steer = [](float value_deg, float dz, float range_deg, float curve) -> float {
        const float a = std::fabs(value_deg);
        if (a <= dz) return 0.0f;
        const float denom = std::max(4.0f, range_deg - dz);
        const float norm = std::clamp((a - dz) / denom, 0.0f, 1.0f);
        const float shaped = (curve > 1.001f) ? std::pow(norm, curve) : norm;
        return (value_deg < 0.0f) ? -shaped : shaped;
    };
    auto time_filter = [](float prev, float target, float tau, float dt) -> float {
        if (tau <= 0.0005f) return target;
        const float a = 1.0f - std::exp(-dt / tau);
        return prev + (target - prev) * a;
    };

    // Optional immersive steering: Lean-to-Turn (head roll relative to the calibrated neutral)
    float immersive_steer = 0.0f;
    bool immersive_active = false;
    float lean_out = 0.0f;
    float bar_out = 0.0f;
    if (g_in_cfg.lean_to_turn_enabled) {
        const float roll_deg = QuatRollRad(hmd_rel_q) * kRadToDeg - g_lean_ref_roll_deg;
        const float roll_in = shape_steer(roll_deg, g_in_cfg.lean_deadzone_deg,
                                          g_in_cfg.lean_range_deg,
                                          std::clamp(g_in_cfg.lean_curve, 1.0f, 2.5f))
                            * g_in_cfg.lean_sensitivity;
        float lat_in = 0.0f;
        constexpr float kLatDz = 0.03f;
        if (std::fabs(hmd_rel_p.x) > kLatDz && g_in_cfg.lean_lateral_weight > 0.0f) {
            const float sign = (hmd_rel_p.x < 0.0f) ? -1.0f : 1.0f;
            lat_in = sign * ((std::fabs(hmd_rel_p.x) - kLatDz) / 0.25f)
                   * g_in_cfg.lean_lateral_weight * g_in_cfg.lean_sensitivity;
        }
        const float lean_val = std::clamp(roll_in + lat_in, -1.0f, 1.0f);
        g_lean_filtered = time_filter(g_lean_filtered, lean_val, g_in_cfg.lean_smoothing, steer_dt);
        lean_out = g_lean_filtered;
        if (std::fabs(lean_out) > 0.001f) immersive_active = true;
    } else {
        g_lean_filtered = 0.0f;
    }

    // Optional immersive steering: Virtual Handlebars (bike-plane roll) + Twist Throttle
    if (g_in_cfg.handlebar_mode_enabled && ctrl.left_pose_valid && ctrl.right_pose_valid) {
        const float cur_roll = ComputeHandlebarRollDeg(ctrl.left_grip_pose, ctrl.right_grip_pose, ref_inv_yaw);
        if (!g_bar_calibrated) {
            g_bar_ref_roll_deg = cur_roll;
            g_bar_ref_twist_deg = ComputeRightHandPitchDeg(ctrl.right_grip_pose, ref_inv_yaw);
            g_bar_calibrated = true;
        }
        const float roll_deg = cur_roll - g_bar_ref_roll_deg;
        g_last_bar_roll_rad.store(roll_deg * 0.0174532925f);
        const float raw_bar = shape_steer(roll_deg, g_in_cfg.handlebar_deadzone_deg,
                                          g_in_cfg.handlebar_range_deg,
                                          std::clamp(g_in_cfg.handlebar_curve, 1.0f, 2.5f));
        g_bar_filtered = time_filter(g_bar_filtered, raw_bar, g_in_cfg.handlebar_smoothing, steer_dt);
        bar_out = g_bar_filtered;
        if (std::fabs(bar_out) > 0.0005f) immersive_active = true;
    }

    // Optional Twist Throttle: ONLY active when ArmMode=ingame_tracked (2) and HandlebarTwistThrottle=1.
    // Driven relative to the right wrist roll captured when gripping the bar; merges with right trigger.
    if (g_in_cfg.arm_mode == 2 && g_in_cfg.handlebar_twist_throttle) {
        const float twist_val = g_tracked_twist_throttle.load();
        if (twist_val > 0.001f) {
            rt = std::max(rt, std::clamp(twist_val, 0.0f, 1.0f));
        }
    }

    if (g_grab.steer_active) {
        // Both hands hold the bars: hand steering replaces the stick (and other immersive modes)
        lx = g_grab.steer;
    } else if (immersive_active) {
        // Combine lean + handlebars: same direction adds (clamped), opposite directions partly cancel,
        // so the two never fight for control. Then add the stick unless OverrideStick is on.
        immersive_steer = std::clamp(lean_out + bar_out, -1.0f, 1.0f);
        if (g_in_cfg.steering_override_stick) {
            lx = immersive_steer;
        } else {
            lx = std::clamp(lx + immersive_steer, -1.0f, 1.0f);
        }
    }

    pad.sThumbLX = FloatToThumb(lx);
    pad.sThumbLY = FloatToThumb(ly);
    pad.sThumbRX = FloatToThumb(rx);
    pad.sThumbRY = FloatToThumb(ry);
    pad.bLeftTrigger = FloatToTrigger(lt);
    pad.bRightTrigger = FloatToTrigger(rt);

    // In ArmMode=ingame_tracked with GrabBars=1 while riding, grips exclusively grab the handlebars:
    // NEVER send MapRightGrip (RB = Change Camera) or MapLeftGrip (LB = Rear Brake) while gripping!
    const bool grips_for_bars = grab_enabled
        || ((g_in_cfg.arm_mode == 2) && g_in_cfg.grab_bars && riding && !suppress_game_input && ctrl.active);

    uint16_t btns = 0;
    if (ctrl.btn_a && !(grips_for_bars && g_in_cfg.grab_rear_brake == "A")) btns |= g_btn_map.a;
    if (ctrl.btn_b && !(grips_for_bars && g_in_cfg.grab_rear_brake == "B")) btns |= g_btn_map.b;
    if (ctrl.btn_x && !(grips_for_bars && g_in_cfg.grab_rear_brake == "X")) btns |= g_btn_map.x;
    if (ctrl.btn_y && !(grips_for_bars && g_in_cfg.grab_rear_brake == "Y")) btns |= g_btn_map.y;
    if (grips_for_bars) {
        // Grips are used for grabbing; rear brake moves to GrabRearBrake (default X)
        const std::string& rb = g_in_cfg.grab_rear_brake;
        bool rb_down = false;
        if (rb == "X") rb_down = ctrl.btn_x;
        else if (rb == "Y") rb_down = ctrl.btn_y;
        else if (rb == "A") rb_down = ctrl.btn_a;
        else if (rb == "B") rb_down = ctrl.btn_b;
        else if (rb == "L3") rb_down = ctrl.left_stick_click;
        else if (rb == "R3") rb_down = ctrl.right_stick_click;
        if (rb_down) btns |= XINPUT_GAMEPAD_LEFT_SHOULDER;  // LB = rear brake
    } else {
        if (ctrl.left_grip >= g_in_cfg.grip_threshold) btns |= g_btn_map.left_grip;
        if (ctrl.right_grip >= g_in_cfg.grip_threshold) btns |= g_btn_map.right_grip;
    }
    if (ctrl.btn_menu) btns |= g_btn_map.menu;
    const bool stick_chord = ctrl.left_stick_click && ctrl.right_stick_click;
    const bool allow_sticks = !swallow_active && !g_wait_sticks_released && !stick_chord;
    if (allow_sticks && !(grips_for_bars && g_in_cfg.grab_rear_brake == "L3")) {
        if (now_in < g_l3_pulse_until) {
            btns |= g_btn_map.l3;  // Short-click L3 -> Cycle Camera (RB)
        } else if (ctrl.left_stick_click && g_l3_down_since != 0 && (now_in - g_l3_down_since) >= 600) {
            g_l3_long_fired = true;
            btns |= XINPUT_GAMEPAD_BACK;  // Long-press L3 -> In-Game Map (BACK)
        }
    }
    if (allow_sticks && ctrl.right_stick_click && !(grips_for_bars && g_in_cfg.grab_rear_brake == "R3")) btns |= g_btn_map.r3;
    if (swallow_active) btns = 0;
    pad.wButtons = btns;

    if (std::memcmp(&pad, &g_virtual_pad, sizeof(pad)) != 0) {
        g_virtual_pad = pad;
        ++g_packet_num;
    }

    g_last_steer_x.store(lx);
    g_last_throttle.store(rt);
    g_last_brake.store(lt);
}

void VrInput::TriggerArmHaptic(int hand, float amplitude, uint32_t duration_ms, bool is_ready) {
    if (hand < 0 || hand > 1 || amplitude <= 0.001f || duration_ms == 0) return;
    std::lock_guard<std::mutex> lk(g_input_mutex);
    const ULONGLONG until = GetTickCount64() + duration_ms;
    if (is_ready) {
        g_ready_until[hand] = until;
        g_ready_amp[hand] = std::clamp(amplitude, 0.0f, 1.0f);
    } else {
        g_tick_until[hand] = until;
        g_tick_amp[hand] = std::clamp(amplitude, 0.0f, 1.0f);
    }
}

void VrInput::GetHapticAmplitudes(float& out_left, float& out_right) const {
    float intensity = 0.0f;
    {
        std::lock_guard<std::mutex> lk(g_input_mutex);
        intensity = g_in_cfg.controller_enabled ? g_in_cfg.haptics_intensity : 0.0f;
    }
    if (intensity <= 0.001f) {
        out_left = 0.0f;
        out_right = 0.0f;
        return;
    }
    const ULONGLONG now = GetTickCount64();
    const ULONGLONG last = g_rumble_tick.load();
    if (last == 0 || (now > last && (now - last) > 500)) {
        out_left = 0.0f;
        out_right = 0.0f;
        return;
    }
    float extra[2] = {0.0f, 0.0f};
    {
        std::lock_guard<std::mutex> lk(g_input_mutex);
        const ULONGLONG t = GetTickCount64();
        for (int h = 0; h < 2; ++h) {
            if (t < g_tick_until[h]) extra[h] = std::max(extra[h], g_tick_amp[h]);
            if (t < g_ready_until[h]) extra[h] = std::max(extra[h], g_ready_amp[h]);
        }
    }
    out_left = std::clamp(std::max(g_rumble_left.load() * intensity, extra[0] * intensity), 0.0f, 1.0f);
    out_right = std::clamp(std::max(g_rumble_right.load() * intensity, extra[1] * intensity), 0.0f, 1.0f);
}

float VrInput::LastSteerX() const { return g_last_steer_x.load(); }
float VrInput::LastThrottle() const { return g_last_throttle.load(); }
float VrInput::LastBrake() const { return g_last_brake.load(); }
float VrInput::LastBarRollRad() const { return g_last_bar_roll_rad.load(); }
bool VrInput::GetCalibratedBarPose(XrVector3f& out_center, XrQuaternionf& out_yaw_q) const {
    std::lock_guard<std::mutex> lk(g_input_mutex);
    if (!g_has_bar_center) return false;
    out_center = g_bar_center;
    out_yaw_q = g_bar_yaw_q;
    return true;
}

}  // namespace tt3_vr

namespace tt3_vr {

void VrInput::SetHeadPose(const XrPosef& head, bool valid) {
    std::lock_guard<std::mutex> lk(g_input_mutex);
    g_head_pose = head;
    g_head_pose_valid = valid;
}

void VrInput::SetTrackedTwistThrottle(float throttle_01) {
    g_tracked_twist_throttle.store(std::clamp(throttle_01, 0.0f, 1.0f));
}

bool VrInput::GetGrabState(GrabState& out) const {
    std::lock_guard<std::mutex> lk(g_input_mutex);
    out = g_grab;
    out.head_pose = g_head_pose;
    out.head_pose_valid = g_head_pose_valid;
    out.arm_calib_scale = g_arm_calib_scale;
    return out.enabled;
}

}  // namespace tt3_vr
