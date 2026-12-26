// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors

#pragma once

#include <windows.h>
#include <cstdint>
#include <cstring>
#include <vector>
#include "build_profile.h"
#include "logging.h"
#include "safe_memory.h"

namespace tt3_vr {

struct ResolvedFeatures {
    bool camera_ok = false;
    bool dual_stereo_ok = false;
    bool helmet_ok = false;
    bool resolution_ok = false;
    bool aa_cvar_ok = false;
    bool detect_ok = false;
    bool post_cleanup_ok = false;
    bool telemetry_ok = false;
    bool ik_arms_ok = false;
    int verified_count = 0;
    int relocated_count = 0;
    int failed_count = 0;
};

namespace aob_detail {

struct PatternByte {
    uint8_t val;
    bool wild;
};

inline std::vector<PatternByte> ParsePattern(const char* sig) {
    std::vector<PatternByte> out;
    const char* p = sig;
    while (*p) {
        while (*p == ' ' || *p == '\t') ++p;
        if (!*p) break;
        if (*p == '?') {
            out.push_back({0, true});
            while (*p == '?') ++p;
        } else {
            auto hex = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            int hi = hex(p[0]);
            int lo = p[1] ? hex(p[1]) : -1;
            if (hi >= 0 && lo >= 0) {
                out.push_back({static_cast<uint8_t>((hi << 4) | lo), false});
                p += 2;
            } else {
                ++p;
            }
        }
    }
    return out;
}

inline bool MatchAt(const uint8_t* ptr, const std::vector<PatternByte>& pat) {
    for (size_t i = 0; i < pat.size(); ++i) {
        if (!pat[i].wild && ptr[i] != pat[i].val) return false;
    }
    return true;
}

inline bool GetTextSection(HMODULE mod, const uint8_t*& out_base, uint32_t& out_rva, uint32_t& out_size) {
    const auto base = reinterpret_cast<std::uintptr_t>(mod);
    IMAGE_DOS_HEADER dos{};
    if (!SafeRead(base, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE) return false;
    IMAGE_NT_HEADERS64 nt{};
    const auto nt_addr = base + static_cast<std::uintptr_t>(dos.e_lfanew);
    if (!SafeRead(nt_addr, nt) || nt.Signature != IMAGE_NT_SIGNATURE) return false;
    const auto sec_addr = nt_addr + offsetof(IMAGE_NT_HEADERS64, OptionalHeader) + nt.FileHeader.SizeOfOptionalHeader;
    for (WORD i = 0; i < nt.FileHeader.NumberOfSections; ++i) {
        IMAGE_SECTION_HEADER sec{};
        if (!SafeRead(sec_addr + i * sizeof(IMAGE_SECTION_HEADER), sec)) continue;
        if (std::memcmp(sec.Name, ".text", 5) == 0) {
            out_rva = sec.VirtualAddress;
            out_size = sec.Misc.VirtualSize ? sec.Misc.VirtualSize : sec.SizeOfRawData;
            out_base = reinterpret_cast<const uint8_t*>(base + out_rva);
            return out_size > 64;
        }
    }
    return false;
}

inline uint32_t ScanText(const uint8_t* text_base, uint32_t text_rva, uint32_t text_size,
                         const std::vector<PatternByte>& pat, int& out_matches) {
    out_matches = 0;
    if (pat.empty() || text_size <= pat.size()) return 0;
    const uint32_t limit = text_size - static_cast<uint32_t>(pat.size());
    uint32_t first_rva = 0;
    for (uint32_t i = 0; i <= limit; ++i) {
        if (MatchAt(text_base + i, pat)) {
            if (out_matches == 0) first_rva = text_rva + i;
            ++out_matches;
            if (out_matches > 1) break;
        }
    }
    return (out_matches == 1) ? first_rva : 0;
}

inline void VerifyCodeRva(const char* name, std::uintptr_t mod_base,
                          const uint8_t* text_base, uint32_t text_rva, uint32_t text_size,
                          uint32_t& rva, const char* sig, ResolvedFeatures& feat) {
    if (rva == 0) { ++feat.failed_count; return; }
    const auto pat = ParsePattern(sig);
    // Fast path: check bytes right at the fixed RVA
    if (rva >= text_rva && (rva - text_rva) + pat.size() <= text_size) {
        if (MatchAt(reinterpret_cast<const uint8_t*>(mod_base + rva), pat)) {
            ++feat.verified_count;
            return;
        }
    }
    // Fallback: AOB scan .text
    int matches = 0;
    const uint32_t found = ScanText(text_base, text_rva, text_size, pat, matches);
    if (found != 0) {
        Log::Line("[aob] RELOCATED code %s: 0x%08X -> 0x%08X", name, rva, found);
        rva = found;
        ++feat.relocated_count;
        return;
    }
    Log::Line("[aob] WARNING: code %s (0x%08X) failed byte check & AOB scan (matches=%d) — feature disabled",
              name, rva, matches);
    rva = 0;
    ++feat.failed_count;
}

// Data global resolved via a RIP-relative instruction inside .text:
// disp_off = byte offset of the 4-byte signed displacement from pattern start;
// insn_len = byte offset of the next instruction from pattern start.
inline void VerifyDataRva(const char* name, std::uintptr_t mod_base,
                          const uint8_t* text_base, uint32_t text_rva, uint32_t text_size,
                          uint32_t& data_rva, uint32_t known_ref_rva,
                          int disp_off, int insn_len, const char* sig, ResolvedFeatures& feat) {
    if (data_rva == 0) { ++feat.failed_count; return; }
    const auto pat = ParsePattern(sig);
    auto resolve_from = [&](uint32_t match_rva) -> uint32_t {
        int32_t disp = 0;
        std::memcpy(&disp, reinterpret_cast<const void*>(mod_base + match_rva + disp_off), sizeof(disp));
        return static_cast<uint32_t>(static_cast<int64_t>(match_rva + insn_len) + static_cast<int64_t>(disp));
    };
    // Fast path: check known reference instruction
    if (known_ref_rva >= text_rva && (known_ref_rva - text_rva) + pat.size() <= text_size) {
        if (MatchAt(reinterpret_cast<const uint8_t*>(mod_base + known_ref_rva), pat)) {
            const uint32_t target = resolve_from(known_ref_rva);
            if (target == data_rva) {
                ++feat.verified_count;
                return;
            }
        }
    }
    // Fallback: AOB scan .text for the reference instruction and compute RIP-relative target
    int matches = 0;
    const uint32_t ref_found = ScanText(text_base, text_rva, text_size, pat, matches);
    if (ref_found != 0) {
        const uint32_t new_data = resolve_from(ref_found);
        Log::Line("[aob] RELOCATED data %s: 0x%08X -> 0x%08X (via ref 0x%08X)", name, data_rva, new_data, ref_found);
        data_rva = new_data;
        ++feat.relocated_count;
        return;
    }
    Log::Line("[aob] WARNING: data %s (0x%08X) failed ref check & AOB scan (matches=%d) — feature disabled",
              name, data_rva, matches);
    data_rva = 0;
    ++feat.failed_count;
}

}  // namespace aob_detail

// Verifies every important RVA in `offsets` against its byte pattern in TT3.exe,
// falling back to AOB pattern scanning if an RVA shifted (e.g. after a game patch).
// Any offset that fails both checks is zeroed and its feature flag disabled cleanly.
inline ResolvedFeatures VerifyOrResolveOffsets(HMODULE exe_mod, OffsetTable& offsets) {
    ResolvedFeatures feat{};
    const auto base = reinterpret_cast<std::uintptr_t>(exe_mod);
    const uint8_t* text_base = nullptr;
    uint32_t text_rva = 0, text_size = 0;
    if (!aob_detail::GetTextSection(exe_mod, text_base, text_rva, text_size)) {
        Log::Line("[aob] WARNING: could not locate .text section in TT3.exe; keeping profile RVAs unverified");
        feat.camera_ok = feat.dual_stereo_ok = feat.helmet_ok = feat.resolution_ok =
            feat.aa_cvar_ok = feat.detect_ok = feat.post_cleanup_ok = feat.telemetry_ok = feat.ik_arms_ok = true;
        return feat;
    }

    auto vc = [&](const char* name, uint32_t& rva, const char* sig) {
        aob_detail::VerifyCodeRva(name, base, text_base, text_rva, text_size, rva, sig, feat);
    };
    auto vd = [&](const char* name, uint32_t& data_rva, uint32_t ref_rva, int disp_off, int insn_len, const char* sig) {
        aob_detail::VerifyDataRva(name, base, text_base, text_rva, text_size, data_rva, ref_rva, disp_off, insn_len, sig, feat);
    };

    // Camera & core VR hooks
    vc("renderer_do_update",       offsets.renderer_do_update_rva,           "48 89 5C 24 18 48 89 54 24 10 55 56 57 41 54 41 55 41 56 41 57 48 8B EC");
    vc("init_from_camera",         offsets.init_from_camera_rva,             "48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 55 48 8D 6C 24 A9 48 81 EC");
    vc("set_view_projection",      offsets.set_view_projection_rva,          "48 89 5C 24 08 57 48 83 EC 20 49 8B F8 48 8B D9 E8 ?? ?? ?? ?? 48 8B D7");
    vc("set_projection",           offsets.set_projection_rva,               "48 89 5C 24 08 57 48 83 EC 70 0F 10 02 48 8B F9 4C 8B C1 0F 11 81 C0 00 00 00");
    vc("rebuild_frustum",          offsets.rebuild_frustum_rva,              "40 53 48 83 EC 40 F3 0F 10 81 40 04 00 00 48 8B D9 F3 0F 10 89 44 04 00");

    // Helmet carry & native rider arm IK
    vc("helmet_placement",         offsets.helmet_placement_rva,             "40 53 48 83 EC 20 48 8B D9 FF 15 ?? ?? ?? ?? 85 C0 0F 85 82 00 00 00 48");
    vc("actor_set_world_matrix",   offsets.actor_set_world_matrix_rva,       "48 8B 49 70 E9 ?? ?? ?? ?? CC CC CC CC CC CC CC 48 8B C4 48 89 58 08 48");
    vc("ik_hand_update_target",    offsets.ik_hand_update_target_rva,        "48 89 5C 24 08 57 48 81 EC 90 00 00 00 48 8B 01 48 8B FA 48 8B D9 FF 50 20");
    vc("ik_solve_2bones",          offsets.ik_solve_2bones_rva,              "48 8B C4 48 89 58 10 48 89 70 18 48 89 78 20 55 48 8D A8 18 FF FF FF 48");

    // Resolution & DeviceReset
    vc("get_window_client_size",   offsets.get_window_client_size_rva,       "40 56 57 41 56 48 81 EC 80 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89");
    vc("dx11_device_reset_window", offsets.dx11_device_reset_window_rva,     "4C 8B DC 53 56 48 81 EC 88 02 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89");
    vc("get_video_device",         offsets.get_video_device_rva,             "48 8B 05 ?? ?? ?? ?? C3 CC CC CC CC CC CC CC CC 48 8B 05 ?? ?? ?? ?? 48");
    vc("dx11_set_device_reset",    offsets.dx11_set_device_reset_needed_rva, "48 89 54 24 10 48 83 EC 28 4C 8B CA 4C 8B D1 48 85 D2 75 0C C6 81 00 05");

    // Dual-eye stereo & context locking
    vc("deferred_render_loop",     offsets.deferred_render_loop_render_rva,  "4C 8B DC 55 41 57 49 8D AB E8 F7 FF FF 48 81 EC 08 09 00 00 48 8B 05");
    vc("render_layer_flush",       offsets.render_layer_flush_rva,           "88 54 24 10 55 41 55 48 8D 6C 24 B1 48 81 EC E8 00 00 00 4C 8B E9 E8");
    vc("dx11_lock_context",        offsets.dx11_lock_context_rva,            "48 89 5C 24 08 57 48 83 EC 20 65 48 8B 04 25 58 00 00 00 48 8B F9 8B 15");
    vc("dx11_unlock_context",      offsets.dx11_unlock_context_rva,          "8B 15 ?? ?? ?? ?? 65 48 8B 04 25 58 00 00 00 41 B8 BC D2 00 00 48 8B 04");

    // Post-processing cleanup & telemetry
    vc("render_motion_blur",       offsets.render_motion_blur_rva,           "40 55 53 56 41 56 48 8D AC 24 B8 F9 FF FF 48 81 EC 48 07 00 00 48 8B 05");
    vc("render_taa",               offsets.render_taa_rva,                   "40 55 53 56 57 41 56 48 8D AC 24 D0 F8 FF FF 48 81 EC 30 08 00 00 48 8B");
    vc("deferred_render_gbuffer",  offsets.deferred_render_gbuffer_rva,      "48 8B C4 55 53 56 57 41 54 41 55 41 56 41 57 48 8D A8 88 F9 FF FF 48 81");
    vc("ktu_get_player",           offsets.ktu_get_player_rva,               "48 83 EC 28 3B 91 EC 03 00 00 7C 07 33 C0 48 83 C4 28 C3 E8");
    vc("actor_get_world_matrix",   offsets.actor_get_world_matrix_rva,       "48 8B 41 70 48 63 48 50 48 8D 04 49 48 C1 E0 04 48 03 05 ?? ?? ?? ?? C3");
    vc("aa_cvar_update_value",     offsets.aa_cvar_update_value_rva,         "48 89 5C 24 18 48 89 7C 24 20 41 54 41 56 41 57 48 83 EC 30 48 89 6C 24 50 45 0F B6 E0 48 89 74");

    // Key data globals (via RIP-relative instructions in .text)
    vd("aa_cvar_value",            offsets.aa_cvar_value_rva,                0x0018548Eu, 6, 10, "?? ?? ?? 44 89 25 ?? ?? ?? ?? 33 C9 48 89 05 ?? ?? ?? ?? 48 89 1D");
    vd("profile_engine_ptr",       offsets.profile_engine_ptr_rva,           0x0061CE5Au, 3, 7,  "48 8B 0D ?? ?? ?? ?? FF 15 ?? ?? ?? ?? 48 8B 88 00 08 00 00 48 81 C1 E8 00 00 00 E8 ?? ?? ?? ?? 48 8D 15");
    vd("graphic_options_apply",    offsets.graphic_options_apply_rva,        0x0061CE5Au, 28, 32, "48 8B 0D ?? ?? ?? ?? FF 15 ?? ?? ?? ?? 48 8B 88 00 08 00 00 48 81 C1 E8 00 00 00 E8 ?? ?? ?? ?? 48 8D 15");
    vd("game_context_ptr",         offsets.game_context_ptr_rva,             0x00D4AB0Fu, 7, 11, "?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 0F 28 F0 E8 ?? ?? ?? ?? F3 0F 5C F8 0F");
    vd("ux_manager_ptr",           offsets.ux_manager_ptr_rva,               0x0097DD54u, 7, 11, "BD 00 00 00 48 8B 05 ?? ?? ?? ?? 48 8B 80 D8 01 00 00 4C 39 78 28 75 43");
    vd("game_engine_ptr",          offsets.game_engine_ptr_rva,              0x00938987u, 7, 11, "C0 01 00 00 48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B C8 48 8B D8 4C 8B");
    vd("gui_manager_ptr",          offsets.gui_manager_ptr_rva,              0x0076417Cu, 7, 11, "00 0F 1F 00 48 8B 05 ?? ?? ?? ?? 44 0F B6 C7 49 8B 0C 06 48 8B 83 A8 01");
    vd("playall_game_engine_ptr",  offsets.playall_game_engine_ptr_rva,      0x006531A3u, 7, 11, "15 04 00 00 48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 41 8B D5 4C 8B 40 40 49");
    vd("render_layer_ptr",         offsets.render_layer_ptr_rva,             0x0073E6E7u, 7, 11, "CF 02 00 00 48 8B 0D ?? ?? ?? ?? 48 85 C9 74 09 48 8B 01 FF 90 80 00 00");
    vd("render_pass_pool_count",   offsets.render_pass_pool_count_rva,       0x00C2DF3Bu, 6, 10, "00 00 00 66 89 2D ?? ?? ?? ?? BA C0 52 00 00 66 89 2D ?? ?? ?? ?? 4C 8D");
    vd("node_transforms_ptr",      offsets.node_transforms_ptr_rva,          0x00655674u, 7, 11, "48 63 48 50 48 8B 05 ?? ?? ?? ?? 4C 8D 04 49 4D 03 C0 42 0F 10 3C C0 0F");
    vd("lock_culling_query",       offsets.lock_culling_query_rva,           0x0071A6FCu, 7, 11, "20 45 33 C0 48 8D 15 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 40");

    feat.camera_ok       = (offsets.renderer_do_update_rva && offsets.init_from_camera_rva
                            && offsets.set_view_projection_rva && offsets.rebuild_frustum_rva
                            && offsets.node_transforms_ptr_rva);
    feat.dual_stereo_ok  = (offsets.deferred_render_loop_render_rva && offsets.render_layer_ptr_rva
                            && offsets.render_layer_flush_rva && offsets.render_pass_pool_count_rva
                            && offsets.dx11_lock_context_rva && offsets.dx11_unlock_context_rva);
    feat.helmet_ok       = (offsets.helmet_placement_rva && offsets.actor_set_world_matrix_rva);
    feat.resolution_ok   = (offsets.get_window_client_size_rva && offsets.dx11_device_reset_window_rva
                            && offsets.get_video_device_rva && offsets.dx11_set_device_reset_needed_rva);
    feat.aa_cvar_ok      = (offsets.aa_cvar_value_rva != 0);
    feat.detect_ok       = (offsets.game_engine_ptr_rva && offsets.gui_manager_ptr_rva
                            && offsets.playall_game_engine_ptr_rva);
    feat.post_cleanup_ok = (offsets.render_motion_blur_rva || offsets.render_taa_rva);
    feat.telemetry_ok    = (offsets.ktu_get_player_rva && offsets.actor_get_world_matrix_rva);
    feat.ik_arms_ok      = (offsets.ik_hand_update_target_rva != 0);

    Log::Line("[aob] Offset verification complete: verified=%d relocated=%d failed=%d "
              "(cam=%d dual=%d helmet=%d res=%d aa=%d detect=%d post=%d telem=%d ik=%d)",
              feat.verified_count, feat.relocated_count, feat.failed_count,
              feat.camera_ok ? 1 : 0, feat.dual_stereo_ok ? 1 : 0, feat.helmet_ok ? 1 : 0,
              feat.resolution_ok ? 1 : 0, feat.aa_cvar_ok ? 1 : 0, feat.detect_ok ? 1 : 0,
              feat.post_cleanup_ok ? 1 : 0, feat.telemetry_ok ? 1 : 0, feat.ik_arms_ok ? 1 : 0);
    return feat;
}

}  // namespace tt3_vr
