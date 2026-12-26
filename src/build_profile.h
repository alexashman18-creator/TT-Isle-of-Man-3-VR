// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors
// Engine offsets and PE fingerprint derived from itsloopyo/tt-isle-of-man-ride-on-the-edge-3-headtracking (MIT).

#pragma once

#include <windows.h>
#include <cstdint>
#include "safe_memory.h"

namespace tt3_vr {

struct PeFingerprint {
    std::uint32_t TimeDateStamp = 0;
    std::uint32_t SizeOfImage = 0;
    std::uint32_t CheckSum = 0;

    bool Matches(const PeFingerprint& o) const {
        return TimeDateStamp == o.TimeDateStamp
            && SizeOfImage == o.SizeOfImage
            && CheckSum == o.CheckSum;
    }
};

struct OffsetTable {
    std::uint32_t renderer_do_update_rva;
    std::uint32_t init_from_camera_rva;
    std::uint32_t set_view_projection_rva;
    std::uint32_t set_projection_rva;
    std::uint32_t rebuild_frustum_rva;

    std::uint32_t renderer_split_mode;
    std::uint32_t renderer_main_view;
    std::uint32_t renderer_main_camera;

    std::uint32_t view_eye;
    std::uint32_t view_culling_eye;
    std::uint32_t view_transform;
    std::uint32_t transform_projection;
    std::uint32_t lock_culling_query_rva;

    std::uint32_t camera_node_index;
    std::uint32_t camera_fov;
    std::uint32_t node_transforms_ptr_rva;
    std::uint32_t node_transform_stride;

    // Helmet shell & player camera lookup (for preventing helmet clipping in VR)
    std::uint32_t game_engine_ptr_rva;
    std::uint32_t engine_player_count;
    std::uint32_t engine_players;
    std::uint32_t player_camera;
    std::uint32_t ktu_camera_graphics_camera;
    std::uint32_t helmet_placement_rva;
    std::uint32_t actor_set_world_matrix_rva;
    std::uint32_t rider_helmet_actor;
    std::uint32_t ik_hand_update_target_rva;
    std::uint32_t ik_solve_2bones_rva;

    // PlayAll DX11 VideoDevice resolution & device reset (for native VR per-eye render resolution)
    std::uint32_t get_window_client_size_rva;
    std::uint32_t dx11_device_reset_window_rva;
    std::uint32_t get_video_device_rva;
    std::uint32_t dx11_set_device_reset_needed_rva;

    // Gameplay state detection (auto Cinema Quad <-> Stereo 3D VR switching)
    std::uint32_t gui_manager_ptr_rva;          // g_pGuiManager (KTUGuiManager*)
    std::uint32_t gui_is_paused;                // KTUGuiManager::IsGamePaused (+0xE8)
    std::uint32_t gui_current_menu;             // KTUGuiManager::GetCurrentMenu (+0xF0)
    std::uint32_t playall_game_engine_ptr_rva;  // PlayAll::GameEngine::s_pInstance
    std::uint32_t engine_loading_screen;        // GameEngine::GetLoadingScreen (+0x190)
    std::uint32_t loading_screen_active;        // LoadingScreen active flag (+0x28)
    std::uint32_t engine_app_paused;            // GameEngine::IsApplicationPaused (+0x1BE)

    // Same-frame dual-eye stereo rendering (DeferredRenderLoop::Render + RenderLayer::FlushRenderPass)
    std::uint32_t deferred_render_loop_render_rva;
    std::uint32_t render_layer_ptr_rva;
    std::uint32_t render_layer_flush_rva;
    std::uint32_t render_pass_pool_count_rva;
    std::uint32_t dx11_lock_context_rva;
    std::uint32_t dx11_unlock_context_rva;
    // Pause / modern UX menu detection & VR post-process cleanup
    std::uint32_t game_context_ptr_rva;         // g_pGameContext (KTUGameContext*)
    std::uint32_t game_context_time_factor;     // TimeFactor (+0x48, float; 0.0 when paused)
    std::uint32_t ux_manager_ptr_rva;           // g_pUXManager (PlayAll::Game::UxManager*)
    std::uint32_t ux_current_selection;         // UxManager::GetCurrentSelection (+0x58, UxButton*)
    std::uint32_t ux_current_screen;            // UxManager::GetCurrentScreen (+0x80, BaseScreen*)
    std::uint32_t render_motion_blur_rva;       // RenderLoop::RenderMotionBlur
    std::uint32_t render_taa_rva;               // RenderLoop::RenderTAA

    // Scene pass & HUD separation hooks (VRS foveated rendering + offscreen HUD quad layer + telemetry)
    std::uint32_t deferred_render_gbuffer_rva;
    std::uint32_t tonemapper_render_rva;
    std::uint32_t hud_renderer_render_rva;
    std::uint32_t ktu_get_player_rva;
    std::uint32_t actor_get_world_matrix_rva;
    std::uint32_t aa_cvar_value_rva;            // s_eAntiAliasingMode (+0x88): 0=Off, 1=FXAA, 2=TAA, 3=FXAA_TAA
    std::uint32_t aa_cvar_update_value_rva;     // CVar<AntiAliasingMode>::UpdateValue (vtable+0x60)
    std::uint32_t profile_engine_ptr_rva;       // Profile holder global ([+0x78]->[+0x800]+0xE8 = GraphicOptions*)
    std::uint32_t graphic_options_apply_rva;    // GraphicOptions::Apply (re-applies AA/MotionBlur/Sharpen/Dof/PostProcess)
};

struct BuildProfile {
    const char* Name;
    PeFingerprint Fingerprint;
    OffsetTable Offsets;
};

// TT Isle of Man: Ride on the Edge 3, Steam app 1924170 (built 2024-12-12 21:10:45 UTC).
inline constexpr BuildProfile kSteamProfile_20241212 = {
    "steam-win64-20241212",
    { 0x675B5155u, 0x01E78000u, 0x00000000u },
    {
        /* renderer_do_update_rva           */ 0x0086F6C0u,
        /* init_from_camera_rva             */ 0x00C6BE40u,
        /* set_view_projection_rva          */ 0x00C65800u,
        /* set_projection_rva               */ 0x00C65670u,
        /* rebuild_frustum_rva              */ 0x00C6C440u,
        /* renderer_split_mode              */ 0xC90u,
        /* renderer_main_view               */ 0x30u,
        /* renderer_main_camera             */ 0xE50u,
        /* view_eye                         */ 0x00u,
        /* view_culling_eye                 */ 0x0Cu,
        /* view_transform                   */ 0x18u,
        /* transform_projection             */ 0xC0u,
        /* lock_culling_query_rva           */ 0x01C4F308u,
        /* camera_node_index                */ 0x50u,
        /* camera_fov                       */ 0x98u,
        /* node_transforms_ptr_rva          */ 0x01C07528u,
        /* node_transform_stride            */ 0x30u,
        /* game_engine_ptr_rva              */ 0x01C5A260u,
        /* engine_player_count              */ 0x3ECu,
        /* engine_players                   */ 0x3F0u,
        /* player_camera                    */ 0x18u,
        /* ktu_camera_graphics_camera       */ 0x10u,
        /* helmet_placement_rva             */ 0x005A3B30u,
        /* actor_set_world_matrix_rva       */ 0x006587C0u,
        /* rider_helmet_actor               */ 0x1010u,
        /* ik_hand_update_target_rva        */ 0x002BB1F0u,
        /* ik_solve_2bones_rva              */ 0x00A1A380u,
        /* get_window_client_size_rva       */ 0x00CB6CB0u,
        /* dx11_device_reset_window_rva     */ 0x00CCBA20u,
        /* get_video_device_rva             */ 0x00C6AD30u,
        /* dx11_set_device_reset_needed_rva */ 0x00CCE420u,
        /* gui_manager_ptr_rva              */ 0x01C5A5F8u,
        /* gui_is_paused                    */ 0xE8u,
        /* gui_current_menu                 */ 0xF0u,
        /* playall_game_engine_ptr_rva      */ 0x01BBBAD0u,
        /* engine_loading_screen            */ 0x190u,
        /* loading_screen_active            */ 0x28u,
        /* engine_app_paused                */ 0x1BEu,
        /* deferred_render_loop_render_rva  */ 0x00B8EF00u,
        /* render_layer_ptr_rva             */ 0x01C4A108u,
        /* render_layer_flush_rva           */ 0x00CBEE10u,
        /* render_pass_pool_count_rva       */ 0x01C4B2A8u,
        /* dx11_lock_context_rva            */ 0x00CCA650u,
        /* dx11_unlock_context_rva          */ 0x00CCA6C0u,
        /* game_context_ptr_rva             */ 0x01C5A258u,
        /* game_context_time_factor         */ 0x48u,
        /* ux_manager_ptr_rva               */ 0x01BCFEF0u,
        /* ux_current_selection             */ 0x58u,
        /* ux_current_screen                */ 0x80u,
        /* render_motion_blur_rva           */ 0x00C2B560u,
        /* render_taa_rva                   */ 0x00C2BEF0u,
        /* deferred_render_gbuffer_rva      */ 0x00B8A300u,
        /* tonemapper_render_rva            */ 0x00C64D60u,
        /* hud_renderer_render_rva          */ 0x00BD4F70u,
        /* ktu_get_player_rva               */ 0x007453C0u,
        /* actor_get_world_matrix_rva       */ 0x00666480u,
        /* aa_cvar_value_rva                */ 0x01C4ACE8u,
        /* aa_cvar_update_value_rva         */ 0x0070FF80u,
        /* profile_engine_ptr_rva           */ 0x01B18DA0u,
        /* graphic_options_apply_rva        */ 0x0046B370u,
    },
};

inline bool ReadPeFingerprint(HMODULE mod, PeFingerprint& out) {
    const auto base = reinterpret_cast<std::uintptr_t>(mod);
    IMAGE_DOS_HEADER dos{};
    if (!SafeRead(base, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE) return false;
    IMAGE_NT_HEADERS64 nt{};
    if (!SafeRead(base + static_cast<std::uintptr_t>(dos.e_lfanew), nt)
        || nt.Signature != IMAGE_NT_SIGNATURE) {
        return false;
    }
    out.TimeDateStamp = nt.FileHeader.TimeDateStamp;
    out.SizeOfImage = nt.OptionalHeader.SizeOfImage;
    out.CheckSum = nt.OptionalHeader.CheckSum;
    return true;
}

}  // namespace tt3_vr
