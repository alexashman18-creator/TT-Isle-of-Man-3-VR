// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors

#include "vr/vr_foveated.h"

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "logging.h"

namespace tt3_vr {

namespace {

// Official NVAPI QueryInterface IDs (NVIDIA/nvapi nvapi_interface.h)
constexpr uint32_t kNvId_Initialize = 0x0150e828u;
constexpr uint32_t kNvId_Unload = 0xd22bdd7eu;
constexpr uint32_t kNvId_D3D11_CreateShadingRateResourceView = 0x99ca2dffu;
constexpr uint32_t kNvId_D3D11_RSSetShadingRateResourceView = 0x1b0c2f83u;
constexpr uint32_t kNvId_D3D11_RSSetViewportsPixelShadingRates = 0x34f7938fu;

constexpr int kNvApiOk = 0;
constexpr uint32_t kNvMaxPixelShadingRates = 16;
constexpr uint32_t kNvMaxNumViewports = 16;

// Official NV_PIXEL_SHADING_RATE enum values (nvapi.h)
enum NvPixelShadingRate : uint32_t {
    NV_PIXEL_X0_CULL_RASTER_PIXELS     = 0,
    NV_PIXEL_X16_PER_RASTER_PIXEL      = 1,
    NV_PIXEL_X8_PER_RASTER_PIXEL       = 2,
    NV_PIXEL_X4_PER_RASTER_PIXEL       = 3,
    NV_PIXEL_X2_PER_RASTER_PIXEL       = 4,
    NV_PIXEL_X1_PER_RASTER_PIXEL       = 5,
    NV_PIXEL_X1_PER_2X1_RASTER_PIXELS  = 6,
    NV_PIXEL_X1_PER_1X2_RASTER_PIXELS  = 7,
    NV_PIXEL_X1_PER_2X2_RASTER_PIXELS  = 8,
    NV_PIXEL_X1_PER_4X2_RASTER_PIXELS  = 9,
    NV_PIXEL_X1_PER_2X4_RASTER_PIXELS  = 10,
    NV_PIXEL_X1_PER_4X4_RASTER_PIXELS  = 11,
};

enum NvSrrvDimension : uint32_t {
    NV_SRRV_DIMENSION_TEXTURE2D = 4,
    NV_SRRV_DIMENSION_TEXTURE2DARRAY = 5,
};

struct NvTex2DSrrv {
    UINT MipSlice;
};

struct NvTex2DArraySrrv {
    UINT MipSlice;
    UINT FirstArraySlice;
    UINT ArraySize;
};

struct NvD3D11ShadingRateResourceViewDescV1 {
    uint32_t version;
    DXGI_FORMAT Format;
    NvSrrvDimension ViewDimension;
    union {
        NvTex2DSrrv Texture2D;
        NvTex2DArraySrrv Texture2DArray;
    };
};

struct NvD3D11ViewportShadingRateDescV1 {
    bool enableVariablePixelShadingRate;
    NvPixelShadingRate shadingRateTable[kNvMaxPixelShadingRates];
};

struct NvD3D11ViewportsShadingRateDescV1 {
    uint32_t version;
    uint32_t numViewports;
    NvD3D11ViewportShadingRateDescV1* pViewports;
};

template <typename T>
constexpr uint32_t MakeNvVersion(uint32_t ver) {
    return static_cast<uint32_t>(sizeof(T)) | (ver << 16);
}

using NvQueryInterfaceFn = void*(__cdecl*)(uint32_t id);
using NvInitFn = int(__cdecl*)();
using NvUnloadFn = int(__cdecl*)();
using NvCreateSrrvFn = int(__cdecl*)(ID3D11Device* pDevice,
                                     ID3D11Resource* pShadingRateResource,
                                     const NvD3D11ShadingRateResourceViewDescV1* pDesc,
                                     IUnknown** ppShadingRateResourceView);
using NvRSSetSrrvFn = int(__cdecl*)(ID3D11DeviceContext* pContext,
                                    IUnknown* pShadingRateResourceView);
using NvRSSetViewportRatesFn = int(__cdecl*)(ID3D11DeviceContext* pContext,
                                             const NvD3D11ViewportsShadingRateDescV1* pDesc);

NvInitFn g_nv_init = nullptr;
NvUnloadFn g_nv_unload = nullptr;
NvCreateSrrvFn g_nv_create_srrv = nullptr;
NvRSSetSrrvFn g_nv_rs_set_srrv = nullptr;
NvRSSetViewportRatesFn g_nv_rs_set_vp_rates = nullptr;

template <typename T>
void SafeRelease(T*& ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

void GetPresetRadii(int mode, float override_inner, float& out_inner, float& out_mid, bool& out_allow_4x4) {
    switch (mode) {
        case 1:  // Low (gentle)
            out_inner = 0.45f;
            out_mid = 0.80f;
            out_allow_4x4 = false;
            break;
        case 3:  // High (aggressive)
            out_inner = 0.30f;
            out_mid = 0.50f;
            out_allow_4x4 = true;
            break;
        case 2:  // Medium (balanced)
        default:
            out_inner = 0.38f;
            out_mid = 0.62f;
            out_allow_4x4 = true;
            break;
    }
    if (override_inner >= 0.15f) {
        out_inner = std::clamp(override_inner, 0.15f, 0.75f);
        out_mid = std::clamp(out_inner + 0.22f, out_inner + 0.10f, 0.92f);
    }
}

}  // namespace

VrFoveated::~VrFoveated() {
    Shutdown();
}

bool VrFoveated::Initialize(ID3D11Device* device) {
    if (available_) return true;
    if (!device) return false;
    device_ = device;

    nvapi_dll_ = LoadLibraryA("nvapi64.dll");
    if (!nvapi_dll_) {
        Log::Line("[foveated] nvapi64.dll not found — NVIDIA VRS disabled (safe fallback)");
        return false;
    }

    auto query = reinterpret_cast<NvQueryInterfaceFn>(GetProcAddress(nvapi_dll_, "nvapi_QueryInterface"));
    if (!query) {
        Log::Line("[foveated] nvapi_QueryInterface missing — VRS disabled");
        Shutdown();
        return false;
    }

    g_nv_init = reinterpret_cast<NvInitFn>(query(kNvId_Initialize));
    g_nv_unload = reinterpret_cast<NvUnloadFn>(query(kNvId_Unload));
    g_nv_create_srrv = reinterpret_cast<NvCreateSrrvFn>(query(kNvId_D3D11_CreateShadingRateResourceView));
    g_nv_rs_set_srrv = reinterpret_cast<NvRSSetSrrvFn>(query(kNvId_D3D11_RSSetShadingRateResourceView));
    g_nv_rs_set_vp_rates = reinterpret_cast<NvRSSetViewportRatesFn>(query(kNvId_D3D11_RSSetViewportsPixelShadingRates));

    if (!g_nv_init || !g_nv_create_srrv || !g_nv_rs_set_srrv || !g_nv_rs_set_vp_rates) {
        Log::Line("[foveated] NVAPI D3D11 VRS entrypoints unavailable — VRS disabled");
        Shutdown();
        return false;
    }

    const int status = g_nv_init();
    if (status != kNvApiOk) {
        Log::Line("[foveated] NvAPI_Initialize failed (status=%d) — VRS disabled", status);
        Shutdown();
        return false;
    }
    nvapi_inited_ = true;

    // Quick capability probe: try creating a tiny 4x4 R8_UINT shading rate resource view.
    D3D11_TEXTURE2D_DESC td{};
    td.Width = 4;
    td.Height = 4;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8_UINT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    ID3D11Texture2D* probe_tex = nullptr;
    if (FAILED(device_->CreateTexture2D(&td, nullptr, &probe_tex)) || !probe_tex) {
        Log::Line("[foveated] VRS probe texture creation failed — VRS disabled");
        Shutdown();
        return false;
    }

    NvD3D11ShadingRateResourceViewDescV1 desc{};
    desc.version = MakeNvVersion<NvD3D11ShadingRateResourceViewDescV1>(1);
    desc.Format = DXGI_FORMAT_R8_UINT;
    desc.ViewDimension = NV_SRRV_DIMENSION_TEXTURE2D;
    desc.Texture2D.MipSlice = 0;

    IUnknown* probe_srrv = nullptr;
    const int srrv_status = g_nv_create_srrv(device_, probe_tex, &desc, &probe_srrv);
    if (probe_srrv) probe_srrv->Release();
    probe_tex->Release();

    if (srrv_status != kNvApiOk) {
        Log::Line("[foveated] GPU/driver does not support NVAPI D3D11 VRS (status=%d) — VRS disabled", srrv_status);
        Shutdown();
        return false;
    }

    available_ = true;
    Log::Line("[foveated] SUCCESS: NVIDIA D3D11 Variable Rate Shading (NVAPI VRS) initialized");
    return true;
}

void VrFoveated::ReleasePatterns() {
    for (int e = 0; e < 2; ++e) {
        SafeRelease(eyes_[e].srrv);
        SafeRelease(eyes_[e].tex);
        eyes_[e].width = 0;
        eyes_[e].height = 0;
        eyes_[e].mode = -1;
        eyes_[e].inner_radius = -1.0f;
        eyes_[e].cx = -1.0f;
        eyes_[e].cy = -1.0f;
    }
}

void VrFoveated::Shutdown() {
    ReleasePatterns();
    available_ = false;
    active_ = false;
    if (nvapi_inited_ && g_nv_unload) {
        g_nv_unload();
    }
    nvapi_inited_ = false;
    if (nvapi_dll_) {
        FreeLibrary(nvapi_dll_);
        nvapi_dll_ = nullptr;
    }
    device_ = nullptr;
}

bool VrFoveated::RebuildEyePattern(int eye_index, uint32_t width, uint32_t height,
                                   const XrFovf& fov, int mode, float inner_radius) {
    if (!available_ || !device_ || eye_index < 0 || eye_index > 1 || width < 64 || height < 64) {
        return false;
    }

    // Compute optical projection center (in UV [0..1]) from asymmetric OpenXR eye FOV.
    float cx = (eye_index == 0) ? 0.54f : 0.46f;
    float cy = 0.50f;
    const float l = std::tan(fov.angleLeft);
    const float r = std::tan(fov.angleRight);
    const float u = std::tan(fov.angleUp);
    const float d = std::tan(fov.angleDown);
    if (std::fabs(r - l) > 1e-4f && std::fabs(u - d) > 1e-4f) {
        cx = std::clamp(-l / (r - l), 0.25f, 0.75f);
        cy = std::clamp(u / (u - d), 0.25f, 0.75f);
    }

    EyeVrs& ev = eyes_[eye_index];
    if (ev.srrv && ev.width == width && ev.height == height && ev.mode == mode
        && std::fabs(ev.inner_radius - inner_radius) < 0.002f
        && std::fabs(ev.cx - cx) < 0.01f && std::fabs(ev.cy - cy) < 0.01f) {
        return true;
    }

    SafeRelease(ev.srrv);
    SafeRelease(ev.tex);

    const uint32_t tile_w = (width + 15u) / 16u;
    const uint32_t tile_h = (height + 15u) / 16u;
    std::vector<uint8_t> data(static_cast<size_t>(tile_w) * tile_h, 0);

    float r_inner = 0.38f, r_mid = 0.62f;
    bool allow_4x4 = true;
    GetPresetRadii(mode, inner_radius, r_inner, r_mid, allow_4x4);

    // Normalize distance so 0.5 in UV = 1.0 radial unit (corner ~ 1.41).
    for (uint32_t ty = 0; ty < tile_h; ++ty) {
        const float v = (static_cast<float>(ty) + 0.5f) / static_cast<float>(tile_h);
        const float dy = (v - cy) * 2.0f;
        for (uint32_t tx = 0; tx < tile_w; ++tx) {
            const float u_coord = (static_cast<float>(tx) + 0.5f) / static_cast<float>(tile_w);
            const float dx = (u_coord - cx) * 2.0f;
            const float dist = std::sqrt(dx * dx + dy * dy);
            uint8_t rate_idx = 0;  // 1x1
            if (dist > r_mid && allow_4x4) {
                rate_idx = 2;      // 4x4
            } else if (dist > r_inner) {
                rate_idx = 1;      // 2x2
            }
            data[static_cast<size_t>(ty) * tile_w + tx] = rate_idx;
        }
    }

    D3D11_TEXTURE2D_DESC td{};
    td.Width = tile_w;
    td.Height = tile_h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8_UINT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = data.data();
    init.SysMemPitch = tile_w;

    if (FAILED(device_->CreateTexture2D(&td, &init, &ev.tex)) || !ev.tex) {
        Log::Line("[foveated] Failed to create VRS pattern texture (%ux%u tiles)", tile_w, tile_h);
        return false;
    }

    NvD3D11ShadingRateResourceViewDescV1 desc{};
    desc.version = MakeNvVersion<NvD3D11ShadingRateResourceViewDescV1>(1);
    desc.Format = DXGI_FORMAT_R8_UINT;
    desc.ViewDimension = NV_SRRV_DIMENSION_TEXTURE2D;
    desc.Texture2D.MipSlice = 0;

    const int status = g_nv_create_srrv(device_, ev.tex, &desc, &ev.srrv);
    if (status != kNvApiOk || !ev.srrv) {
        Log::Line("[foveated] CreateShadingRateResourceView failed (status=%d)", status);
        SafeRelease(ev.tex);
        return false;
    }

    ev.width = width;
    ev.height = height;
    ev.mode = mode;
    ev.inner_radius = inner_radius;
    ev.cx = cx;
    ev.cy = cy;
    Log::Line("[foveated] Built VRS mask eye=%d (%ux%u -> %ux%u tiles, center=%.2f,%.2f, r_in=%.2f r_mid=%.2f 4x4=%d)",
              eye_index, width, height, tile_w, tile_h, cx, cy, r_inner, r_mid, allow_4x4 ? 1 : 0);
    return true;
}

void VrFoveated::BeginScenePass(ID3D11DeviceContext* ctx,
                                int eye_index,
                                uint32_t width,
                                uint32_t height,
                                const XrFovf& fov,
                                int mode,
                                float inner_radius) {
    if (!available_ || !ctx || mode <= 0 || eye_index < 0 || eye_index > 1) return;
    if (!RebuildEyePattern(eye_index, width, height, fov, mode, inner_radius)) return;

    NvD3D11ViewportShadingRateDescV1 vps[kNvMaxNumViewports]{};
    for (uint32_t i = 0; i < kNvMaxNumViewports; ++i) {
        vps[i].enableVariablePixelShadingRate = true;
        for (uint32_t k = 0; k < kNvMaxPixelShadingRates; ++k) {
            vps[i].shadingRateTable[k] = NV_PIXEL_X1_PER_RASTER_PIXEL;
        }
        vps[i].shadingRateTable[0] = NV_PIXEL_X1_PER_RASTER_PIXEL;
        vps[i].shadingRateTable[1] = NV_PIXEL_X1_PER_2X2_RASTER_PIXELS;
        vps[i].shadingRateTable[2] = NV_PIXEL_X1_PER_4X4_RASTER_PIXELS;
    }

    NvD3D11ViewportsShadingRateDescV1 vp_desc{};
    vp_desc.version = MakeNvVersion<NvD3D11ViewportsShadingRateDescV1>(1);
    vp_desc.numViewports = kNvMaxNumViewports;
    vp_desc.pViewports = vps;

    const int s1 = g_nv_rs_set_vp_rates(ctx, &vp_desc);
    const int s2 = g_nv_rs_set_srrv(ctx, eyes_[eye_index].srrv);
    if (s1 == kNvApiOk && s2 == kNvApiOk) {
        active_ = true;
    }
}

void VrFoveated::EndScenePass(ID3D11DeviceContext* ctx) {
    if (!available_ || !active_ || !ctx) return;

    NvD3D11ViewportShadingRateDescV1 vps[kNvMaxNumViewports]{};
    for (uint32_t i = 0; i < kNvMaxNumViewports; ++i) {
        vps[i].enableVariablePixelShadingRate = false;
        for (uint32_t k = 0; k < kNvMaxPixelShadingRates; ++k) {
            vps[i].shadingRateTable[k] = NV_PIXEL_X1_PER_RASTER_PIXEL;
        }
    }
    NvD3D11ViewportsShadingRateDescV1 vp_desc{};
    vp_desc.version = MakeNvVersion<NvD3D11ViewportsShadingRateDescV1>(1);
    vp_desc.numViewports = kNvMaxNumViewports;
    vp_desc.pViewports = vps;

    g_nv_rs_set_srrv(ctx, nullptr);
    g_nv_rs_set_vp_rates(ctx, &vp_desc);
    active_ = false;
}

}  // namespace tt3_vr
