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
    uint16_t l3 = XINPUT_GAMEPAD_BACK;
    uint16_t r3 = XINPUT_GAMEPAD_RIGHT_THUMB;
};

std::mutex g_input_mutex;
VrConfig g_in_cfg{};
MappedButtons g_btn_map{};
XINPUT_GAMEPAD g_virtual_pad{};
bool g_ctrl_active = false;
bool g_suppress_game = false;
DWORD g_packet_num = 1;

// Steering calibration
float g_lean_ref_roll_deg = 0.0f;
float g_bar_ref_roll_deg = 0.0f;
float g_bar_ref_twist_deg = 0.0f;
float g_bar_filtered = 0.0f;
bool g_bar_calibrated = false;

// Rumble state from XInputSetState
std::atomic<float> g_rumble_left{0.0f};
std::atomic<float> g_rumble_right{0.0f};
std::atomic<ULONGLONG> g_rumble_tick{0};

std::atomic<float> g_last_steer_x{0.0f};
std::atomic<float> g_last_throttle{0.0f};
std::atomic<float> g_last_brake{0.0f};
std::atomic<float> g_last_bar_roll_rad{0.0f};
bool g_has_bar_center = false;
XrVector3f g_bar_center{};
XrQuaternionf g_bar_yaw_q{0.0f, 0.0f, 0.0f, 1.0f};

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
    // Project hand-to-hand vector into bike's frontal plane (XY, roll):
    // Neutral bar points along +X; rolling right lowers right hand (-Y), so -d.y > 0 -> steer right (+).
    return std::atan2(-d.y, std::max(0.05f, d.x)) * kRadToDeg;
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

void VrInput::ReleaseVirtualPad() {
    std::lock_guard<std::mutex> lk(g_input_mutex);
    g_ctrl_active = false;
    g_suppress_game = false;
    g_virtual_pad = XINPUT_GAMEPAD{};
}

void VrInput::UpdateFrame(const XrControllerState& ctrl,
                          const Quat& hmd_rel_q,
                          const Vec3& hmd_rel_p,
                          const Quat& ref_inv_yaw,
                          bool suppress_game_input) {
    std::lock_guard<std::mutex> lk(g_input_mutex);
    g_suppress_game = suppress_game_input;
    g_ctrl_active = ctrl.active;

    XINPUT_GAMEPAD pad{};
    float lx = ApplyDeadzone(ctrl.left_stick_x, g_in_cfg.stick_deadzone);
    const float ly = ApplyDeadzone(ctrl.left_stick_y, g_in_cfg.stick_deadzone);
    const float rx = ApplyDeadzone(ctrl.right_stick_x, g_in_cfg.stick_deadzone);
    const float ry = ApplyDeadzone(ctrl.right_stick_y, g_in_cfg.stick_deadzone);
    float lt = ApplyDeadzone(ctrl.left_trigger, g_in_cfg.trigger_deadzone);
    float rt = ApplyDeadzone(ctrl.right_trigger, g_in_cfg.trigger_deadzone);

    // Optional immersive steering: Lean-to-Turn
    float immersive_steer = 0.0f;
    bool immersive_active = false;
    if (g_in_cfg.lean_to_turn_enabled) {
        const float roll_deg = QuatRollRad(hmd_rel_q) * kRadToDeg - g_lean_ref_roll_deg;
        float roll_in = 0.0f;
        const float dz = g_in_cfg.lean_deadzone_deg;
        if (std::fabs(roll_deg) > dz) {
            const float sign = (roll_deg < 0.0f) ? -1.0f : 1.0f;
            roll_in = sign * ((std::fabs(roll_deg) - dz) / 25.0f) * g_in_cfg.lean_sensitivity;
        }
        float lat_in = 0.0f;
        constexpr float kLatDz = 0.03f;
        if (std::fabs(hmd_rel_p.x) > kLatDz && g_in_cfg.lean_lateral_weight > 0.0f) {
            const float sign = (hmd_rel_p.x < 0.0f) ? -1.0f : 1.0f;
            lat_in = sign * ((std::fabs(hmd_rel_p.x) - kLatDz) / 0.25f)
                   * g_in_cfg.lean_lateral_weight * g_in_cfg.lean_sensitivity;
        }
        const float lean_val = std::clamp(roll_in + lat_in, -1.0f, 1.0f);
        if (std::fabs(lean_val) > 0.001f) {
            immersive_steer += lean_val;
            immersive_active = true;
        }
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
        const float dz = g_in_cfg.handlebar_deadzone_deg;
        float raw_bar = 0.0f;
        if (std::fabs(roll_deg) > dz) {
            const float sign = (roll_deg < 0.0f) ? -1.0f : 1.0f;
            const float denom = std::max(5.0f, g_in_cfg.handlebar_range_deg - dz);
            const float norm = std::clamp((std::fabs(roll_deg) - dz) / denom, 0.0f, 1.0f);
            const float curve = std::clamp(g_in_cfg.handlebar_curve, 1.0f, 2.5f);
            const float shaped = (curve > 1.001f) ? std::pow(norm, curve) : norm;
            raw_bar = sign * shaped;
        }
        const float sm = std::clamp(g_in_cfg.handlebar_smoothing, 0.0f, 0.5f);
        g_bar_filtered = (sm > 0.001f) ? (g_bar_filtered * sm + raw_bar * (1.0f - sm)) : raw_bar;
        if (std::fabs(g_bar_filtered) > 0.0005f) {
            immersive_steer += g_bar_filtered;
            immersive_active = true;
        }
        if (g_in_cfg.handlebar_twist_throttle) {
            const float twist_deg = ComputeRightHandPitchDeg(ctrl.right_grip_pose, ref_inv_yaw)
                                  - (g_bar_calibrated ? g_bar_ref_twist_deg : 0.0f);
            constexpr float kTwistDz = 5.0f;
            if (twist_deg > kTwistDz) {
                const float denom = std::max(10.0f, g_in_cfg.handlebar_twist_range_deg - kTwistDz);
                const float twist_val = std::clamp((twist_deg - kTwistDz) / denom, 0.0f, 1.0f);
                rt = std::max(rt, twist_val);
            }
        }
    }

    if (immersive_active) {
        if (g_in_cfg.steering_override_stick) {
            lx = std::clamp(immersive_steer, -1.0f, 1.0f);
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

    uint16_t btns = 0;
    if (ctrl.btn_a) btns |= g_btn_map.a;
    if (ctrl.btn_b) btns |= g_btn_map.b;
    if (ctrl.btn_x) btns |= g_btn_map.x;
    if (ctrl.btn_y) btns |= g_btn_map.y;
    if (ctrl.left_grip >= g_in_cfg.grip_threshold) btns |= g_btn_map.left_grip;
    if (ctrl.right_grip >= g_in_cfg.grip_threshold) btns |= g_btn_map.right_grip;
    if (ctrl.btn_menu) btns |= g_btn_map.menu;
    if (ctrl.left_stick_click) btns |= g_btn_map.l3;
    if (ctrl.right_stick_click) btns |= g_btn_map.r3;
    pad.wButtons = btns;

    if (std::memcmp(&pad, &g_virtual_pad, sizeof(pad)) != 0) {
        g_virtual_pad = pad;
        ++g_packet_num;
    }

    g_last_steer_x.store(lx);
    g_last_throttle.store(rt);
    g_last_brake.store(lt);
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
    out_left = std::clamp(g_rumble_left.load() * intensity, 0.0f, 1.0f);
    out_right = std::clamp(g_rumble_right.load() * intensity, 0.0f, 1.0f);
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
