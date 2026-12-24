// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors

#include "vr/openxr_d3d11.h"

#include <cstdio>
#include <cstring>
#include "logging.h"

namespace tt3_vr {

namespace {

using D3DCompileFn = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const void*, void*,
                                      LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

constexpr const char* kBlitVsHlsl = R"(
struct VSOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};
VSOut main(uint id : SV_VertexID) {
    VSOut o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.uv = uv;
    o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    return o;
}
)";

constexpr const char* kBlitPsHlsl = R"(
Texture2D srcTex : register(t0);
SamplerState srcSamp : register(s0);

cbuffer BlitParams : register(b0) {
    float2 texelSize;
    float sharpen;
    float fxaaEnabled;
    float vignetteStrength;
    float hudAlphaMode;
    float2 uvScale;  // cinema crop: uv' = uv * uvScale + uvOffset (0 = identity)
    float2 uvOffset;
    float2 _pad1;
};

float3 ToPerceptual(float3 c) {
    return sqrt(max(c, 0.0));
}

float3 ToLinear(float3 c) {
    c = saturate(c);
    return c * c;
}

float Luma(float3 p) {
    return dot(p, float3(0.299, 0.587, 0.114));
}

float3 SamplePerceptual(float2 uv) {
    return ToPerceptual(srcTex.SampleLevel(srcSamp, uv, 0).rgb);
}

float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    if (uvScale.x > 0.0) uv = uv * uvScale + uvOffset;
    if (hudAlphaMode > 0.5) {
        float4 c = srcTex.Sample(srcSamp, uv);
        float lumAlpha = saturate(max(c.r, max(c.g, c.b)) * 4.0);
        return float4(c.rgb, max(c.a, lumAlpha));
    }

    float vig = 1.0;
    if (vignetteStrength > 0.001) {
        float2 dv = (uv - 0.5) * 2.0;
        float dist = length(dv);
        float innerR = 0.88 - 0.36 * saturate(vignetteStrength);
        vig = 1.0 - smoothstep(innerR, innerR + 0.52, dist) * saturate(vignetteStrength) * 0.92;
    }

    if (fxaaEnabled < 0.5 && sharpen <= 0.001) {
        float4 s = srcTex.Sample(srcSamp, uv);
        return float4(s.rgb * vig, s.a);
    }

    float3 pM = SamplePerceptual(uv);
    float3 pN = SamplePerceptual(uv + float2(0.0, -texelSize.y));
    float3 pS = SamplePerceptual(uv + float2(0.0,  texelSize.y));
    float3 pW = SamplePerceptual(uv + float2(-texelSize.x, 0.0));
    float3 pE = SamplePerceptual(uv + float2( texelSize.x, 0.0));

    float3 center = pM;

    if (fxaaEnabled > 0.5) {
        float lM = Luma(pM);
        float lN = Luma(pN);
        float lS = Luma(pS);
        float lW = Luma(pW);
        float lE = Luma(pE);

        float lMin = min(lM, min(min(lN, lS), min(lW, lE)));
        float lMax = max(lM, max(max(lN, lS), max(lW, lE)));
        float lRange = lMax - lMin;

        if (lRange >= max(0.0312, lMax * 0.125)) {
            float lNW = Luma(SamplePerceptual(uv + float2(-texelSize.x, -texelSize.y)));
            float lNE = Luma(SamplePerceptual(uv + float2( texelSize.x, -texelSize.y)));
            float lSW = Luma(SamplePerceptual(uv + float2(-texelSize.x,  texelSize.y)));
            float lSE = Luma(SamplePerceptual(uv + float2( texelSize.x,  texelSize.y)));

            float lNS = lN + lS;
            float lWE = lW + lE;
            float lNWSW = lNW + lSW;
            float lNESE = lNE + lSE;
            float lNWNE = lNW + lNE;
            float lSWSE = lSW + lSE;

            float edgeH = abs(-2.0 * lW + lNWSW) + abs(-2.0 * lM + lNS) * 2.0 + abs(-2.0 * lE + lNESE);
            float edgeV = abs(-2.0 * lN + lNWNE) + abs(-2.0 * lM + lWE) * 2.0 + abs(-2.0 * lS + lSWSE);
            bool isHoriz = (edgeH >= edgeV);

            float l1 = isHoriz ? lN : lW;
            float l2 = isHoriz ? lS : lE;
            float g1 = abs(l1 - lM);
            float g2 = abs(l2 - lM);
            bool is1Steepest = (g1 >= g2);
            float gScaled = 0.25 * max(g1, g2);

            float stepLen = isHoriz ? texelSize.y : texelSize.x;
            float lLocalAvg = 0.0;
            if (is1Steepest) {
                stepLen = -stepLen;
                lLocalAvg = 0.5 * (l1 + lM);
            } else {
                lLocalAvg = 0.5 * (l2 + lM);
            }

            float2 curUv = uv;
            if (isHoriz) curUv.y += stepLen * 0.5;
            else         curUv.x += stepLen * 0.5;

            float2 off = isHoriz ? float2(texelSize.x, 0.0) : float2(0.0, texelSize.y);
            float2 uv1 = curUv - off;
            float2 uv2 = curUv + off;

            float lEnd1 = Luma(SamplePerceptual(uv1)) - lLocalAvg;
            float lEnd2 = Luma(SamplePerceptual(uv2)) - lLocalAvg;
            bool reached1 = abs(lEnd1) >= gScaled;
            bool reached2 = abs(lEnd2) >= gScaled;

            const float steps[4] = { 1.5, 2.0, 2.0, 4.0 };
            [unroll]
            for (int i = 0; i < 4; ++i) {
                if (!reached1) {
                    uv1 -= off * steps[i];
                    lEnd1 = Luma(SamplePerceptual(uv1)) - lLocalAvg;
                    reached1 = abs(lEnd1) >= gScaled;
                }
                if (!reached2) {
                    uv2 += off * steps[i];
                    lEnd2 = Luma(SamplePerceptual(uv2)) - lLocalAvg;
                    reached2 = abs(lEnd2) >= gScaled;
                }
            }

            float d1 = isHoriz ? (uv.x - uv1.x) : (uv.y - uv1.y);
            float d2 = isHoriz ? (uv2.x - uv.x) : (uv2.y - uv.y);
            bool isDir1 = (d1 < d2);
            float dFinal = min(d1, d2);
            float edgeThickness = max(d1 + d2, 1e-5);
            float pixelOffset = -dFinal / edgeThickness + 0.5;

            bool isLumaCenterSmaller = (lM < lLocalAvg);
            bool correctVar = ((isDir1 ? lEnd1 : lEnd2) < 0.0) != isLumaCenterSmaller;
            float finalOffset = correctVar ? pixelOffset : 0.0;

            float lAvg = (1.0 / 12.0) * (2.0 * (lNS + lWE) + lNWSW + lNESE);
            float subpix1 = clamp(abs(lAvg - lM) / lRange, 0.0, 1.0);
            float subpix2 = (-2.0 * subpix1 + 3.0) * subpix1 * subpix1;
            float subpixOff = subpix2 * subpix2 * 0.65;
            finalOffset = max(finalOffset, subpixOff);

            float2 finalUv = uv;
            if (isHoriz) finalUv.y += finalOffset * stepLen;
            else         finalUv.x += finalOffset * stepLen;

            center = SamplePerceptual(finalUv);
        }
    }

    if (sharpen > 0.001) {
        // Noise-gated AMD FidelityFX CAS: sharpens medium-contrast edges while damping
        // 1px alpha-tested foliage shimmer and low-level compression/streaming grain.
        float3 mn = min(min(min(pN, pS), min(pE, pW)), center);
        float3 mx = max(max(max(pN, pS), max(pE, pW)), center);
        float contrast = max(max(mx.r - mn.r, mx.g - mn.g), mx.b - mn.b);
        float noiseGate = smoothstep(0.015, 0.055, contrast);
        float foliageDamp = 1.0 - smoothstep(0.28, 0.65, contrast) * 0.65;
        float3 amp = sqrt(saturate(min(mn, 1.0 - mx) / max(mx, 1e-5))) * noiseGate * foliageDamp;
        float peak = -1.0 / lerp(8.0, 5.0, saturate(sharpen));
        float3 w = amp * peak;
        float3 rcpW = 1.0 / (1.0 + 4.0 * w);
        center = saturate((center + (pN + pS + pE + pW) * w) * rcpW);
    }

    return float4(ToLinear(center) * vig, 1.0);
}
)";

bool IsSrgbFormat(DXGI_FORMAT fmt) {
    return fmt == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || fmt == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
}

DXGI_FORMAT ToTypelessCopyFormat(DXGI_FORMAT fmt) {
    switch (fmt) {
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
        return DXGI_FORMAT_R8G8B8A8_TYPELESS;
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
        return DXGI_FORMAT_B8G8R8A8_TYPELESS;
    default:
        return fmt;
    }
}

DXGI_FORMAT ToSrvFormat(DXGI_FORMAT src_fmt, bool dst_is_srgb) {
    switch (src_fmt) {
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
        return dst_is_srgb ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
        return dst_is_srgb ? DXGI_FORMAT_B8G8R8A8_UNORM_SRGB : DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS:
        return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS:
        return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default:
        return src_fmt;
    }
}

template <typename T>
void SafeRelease(T*& ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

}  // namespace

OpenXrD3D11::~OpenXrD3D11() {
    Shutdown();
}

bool OpenXrD3D11::LoadLoaderAndProcs(const std::wstring& exe_dir) {
    const std::wstring local_path = exe_dir + L"\\openxr_loader.dll";
    loader_mod_ = LoadLibraryW(local_path.c_str());
    if (!loader_mod_) {
        loader_mod_ = LoadLibraryW(L"openxr_loader.dll");
    }
    if (!loader_mod_) {
        Log::Line("[openxr] ERROR: could not load openxr_loader.dll (tried game folder and PATH)");
        return false;
    }
    pfn_get_proc_ = reinterpret_cast<PFN_xrGetInstanceProcAddr>(
        GetProcAddress(loader_mod_, "xrGetInstanceProcAddr"));
    if (!pfn_get_proc_) {
        Log::Line("[openxr] ERROR: xrGetInstanceProcAddr missing from openxr_loader.dll");
        return false;
    }
    XrResult r = pfn_get_proc_(XR_NULL_HANDLE, "xrCreateInstance",
                               reinterpret_cast<PFN_xrVoidFunction*>(&pfn_create_instance_));
    if (XR_FAILED(r) || !pfn_create_instance_) {
        Log::Line("[openxr] ERROR: could not resolve xrCreateInstance (res=%d)", static_cast<int>(r));
        return false;
    }
    return true;
}

bool OpenXrD3D11::CreateBlitPipeline() {
    HMODULE compiler = LoadLibraryW(L"d3dcompiler_47.dll");
    if (!compiler) {
        Log::Line("[dx11] ERROR: d3dcompiler_47.dll not found");
        return false;
    }
    auto compile_fn = reinterpret_cast<D3DCompileFn>(GetProcAddress(compiler, "D3DCompile"));
    if (!compile_fn) {
        Log::Line("[dx11] ERROR: D3DCompile not found in d3dcompiler_47.dll");
        return false;
    }

    ID3DBlob* vs_blob = nullptr;
    ID3DBlob* ps_blob = nullptr;
    ID3DBlob* err_blob = nullptr;

    HRESULT hr = compile_fn(kBlitVsHlsl, std::strlen(kBlitVsHlsl), "blit_vs", nullptr, nullptr,
                            "main", "vs_5_0", 0, 0, &vs_blob, &err_blob);
    if (FAILED(hr) || !vs_blob) {
        Log::Line("[dx11] ERROR: VS compile failed hr=0x%08X %s", static_cast<unsigned>(hr),
                  err_blob ? static_cast<const char*>(err_blob->GetBufferPointer()) : "");
        SafeRelease(err_blob);
        return false;
    }
    SafeRelease(err_blob);

    hr = compile_fn(kBlitPsHlsl, std::strlen(kBlitPsHlsl), "blit_ps", nullptr, nullptr,
                    "main", "ps_5_0", 0, 0, &ps_blob, &err_blob);
    if (FAILED(hr) || !ps_blob) {
        Log::Line("[dx11] ERROR: PS compile failed hr=0x%08X %s", static_cast<unsigned>(hr),
                  err_blob ? static_cast<const char*>(err_blob->GetBufferPointer()) : "");
        SafeRelease(vs_blob);
        SafeRelease(err_blob);
        return false;
    }
    SafeRelease(err_blob);

    hr = device_->CreateVertexShader(vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), nullptr, &blit_vs_);
    if (SUCCEEDED(hr)) {
        hr = device_->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &blit_ps_);
    }
    SafeRelease(vs_blob);
    SafeRelease(ps_blob);
    if (FAILED(hr)) {
        Log::Line("[dx11] ERROR: CreateVertexShader/CreatePixelShader failed hr=0x%08X", static_cast<unsigned>(hr));
        return false;
    }

    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    device_->CreateSamplerState(&sd, &blit_sampler_);

    D3D11_SAMPLER_DESC psd = sd;
    psd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    device_->CreateSamplerState(&psd, &blit_point_sampler_);

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    device_->CreateRasterizerState(&rd, &blit_rs_);

    D3D11_DEPTH_STENCIL_DESC dsd{};
    dsd.DepthEnable = FALSE;
    dsd.StencilEnable = FALSE;
    device_->CreateDepthStencilState(&dsd, &blit_dss_);

    D3D11_BLEND_DESC bd{};
    bd.RenderTarget[0].BlendEnable = FALSE;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    device_->CreateBlendState(&bd, &blit_bs_);

    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth = 48;
    cbd.Usage = D3D11_USAGE_DEFAULT;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    device_->CreateBuffer(&cbd, nullptr, &blit_cb_);

    return blit_vs_ && blit_ps_ && blit_sampler_ && blit_point_sampler_ && blit_rs_ && blit_dss_ && blit_bs_ && blit_cb_;
}


namespace {

// Failures that will never succeed on retry (bad install / incompatible runtime).
bool IsPermanentXrFailure(XrResult r) {
    return r == XR_ERROR_API_VERSION_UNSUPPORTED || r == XR_ERROR_EXTENSION_NOT_PRESENT
        || r == XR_ERROR_API_LAYER_NOT_PRESENT || r == XR_ERROR_FUNCTION_UNSUPPORTED;
}


// Errors from frame calls that mean the session/instance is gone.
bool IsLostXrResult(XrResult r) {
    return r == XR_ERROR_SESSION_LOST || r == XR_ERROR_INSTANCE_LOST || r == XR_ERROR_HANDLE_INVALID;
}

constexpr ULONGLONG kXrRetryIntervalMs = 2000;
constexpr ULONGLONG kXrRetryLogIntervalMs = 30000;

}  // namespace

bool OpenXrD3D11::Initialize(const std::wstring& exe_dir, ID3D11Device* device, ID3D11DeviceContext* context) {
    if (shutdown_permanent_) return false;
    if (initialized_) return true;
    if (failed_permanently_) return false;

    const ULONGLONG now = GetTickCount64();
    if (next_retry_tick_ != 0 && now < next_retry_tick_) return false;
    next_retry_tick_ = now + kXrRetryIntervalMs;

    if (device) device_ = device;
    if (context) context_ = context;
    if (!device_ || !context_) return false;

    if (!loader_loaded_) {
        if (!LoadLoaderAndProcs(exe_dir)) {
            failed_permanently_ = true;
            return false;
        }
        loader_loaded_ = true;
    }

    if (instance_ == XR_NULL_HANDLE || !procs_loaded_) {
        if (!CreateInstanceAndLoadProcs()) return false;
    }

    return TryFinishSetup();
}

void OpenXrD3D11::NoteRetryableFailure(const char* what, XrResult r) {
    const ULONGLONG now = GetTickCount64();
    ++retry_count_;
    next_retry_tick_ = now + kXrRetryIntervalMs;
    if (!logged_wait_) {
        logged_wait_ = true;
        last_wait_log_tick_ = now;
        Log::Line("[openxr] %s failed (res=%d) - headset/runtime not ready yet; the game stays in normal desktop mode "
                  "and the mod will retry every %llu s (this is logged again every %llu s)",
                  what, static_cast<int>(r),
                  static_cast<unsigned long long>(kXrRetryIntervalMs / 1000),
                  static_cast<unsigned long long>(kXrRetryLogIntervalMs / 1000));
    } else if (now - last_wait_log_tick_ >= kXrRetryLogIntervalMs) {
        last_wait_log_tick_ = now;
        Log::Line("[openxr] Still waiting for the VR headset: %s failed (res=%d), %u attempts so far",
                  what, static_cast<int>(r), retry_count_);
    }
}

bool OpenXrD3D11::CreateInstanceAndLoadProcs() {
    if (instance_ != XR_NULL_HANDLE && pfn_destroy_instance_) {
        pfn_destroy_instance_(instance_);
    }
    instance_ = XR_NULL_HANDLE;
    procs_loaded_ = false;

    const char* exts[] = { XR_KHR_D3D11_ENABLE_EXTENSION_NAME };
    XrInstanceCreateInfo ici{XR_TYPE_INSTANCE_CREATE_INFO};
    std::strcpy(ici.applicationInfo.applicationName, "TT3VR");
    ici.applicationInfo.applicationVersion = 1;
    std::strcpy(ici.applicationInfo.engineName, "PlayAll");
    ici.applicationInfo.engineVersion = 1;
    ici.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
    ici.enabledExtensionCount = 1;
    ici.enabledExtensionNames = exts;

    XrResult r = pfn_create_instance_(&ici, &instance_);
    if (XR_FAILED(r) || instance_ == XR_NULL_HANDLE) {
        instance_ = XR_NULL_HANDLE;
        if (IsPermanentXrFailure(r)) {
            Log::Line("[openxr] xrCreateInstance failed permanently (res=%d)", static_cast<int>(r));
            failed_permanently_ = true;
        } else {
            NoteRetryableFailure("xrCreateInstance (is Virtual Desktop / SteamVR running?)", r);
        }
        return false;
    }

    bool missing = false;
#define LOAD_XR(name, member) \
    member = nullptr; \
    if (XR_FAILED(pfn_get_proc_(instance_, #name, reinterpret_cast<PFN_xrVoidFunction*>(&member))) || !member) { \
        Log::Line("[openxr] ERROR: failed to resolve %s", #name); \
        missing = true; \
    }

    LOAD_XR(xrDestroyInstance, pfn_destroy_instance_);
    LOAD_XR(xrGetInstanceProperties, pfn_get_instance_props_);
    LOAD_XR(xrGetSystem, pfn_get_system_);
    LOAD_XR(xrGetSystemProperties, pfn_get_system_props_);
    LOAD_XR(xrEnumerateViewConfigurationViews, pfn_enum_view_cfg_);
    LOAD_XR(xrGetD3D11GraphicsRequirementsKHR, pfn_get_d3d11_reqs_);
    LOAD_XR(xrCreateSession, pfn_create_session_);
    LOAD_XR(xrDestroySession, pfn_destroy_session_);
    LOAD_XR(xrBeginSession, pfn_begin_session_);
    LOAD_XR(xrEndSession, pfn_end_session_);
    LOAD_XR(xrCreateReferenceSpace, pfn_create_ref_space_);
    LOAD_XR(xrDestroySpace, pfn_destroy_space_);
    LOAD_XR(xrEnumerateSwapchainFormats, pfn_enum_sc_formats_);
    LOAD_XR(xrCreateSwapchain, pfn_create_swapchain_);
    LOAD_XR(xrDestroySwapchain, pfn_destroy_swapchain_);
    LOAD_XR(xrEnumerateSwapchainImages, pfn_enum_sc_images_);
    LOAD_XR(xrAcquireSwapchainImage, pfn_acquire_sc_image_);
    LOAD_XR(xrWaitSwapchainImage, pfn_wait_sc_image_);
    LOAD_XR(xrReleaseSwapchainImage, pfn_release_sc_image_);
    LOAD_XR(xrPollEvent, pfn_poll_event_);
    LOAD_XR(xrWaitFrame, pfn_wait_frame_);
    LOAD_XR(xrBeginFrame, pfn_begin_frame_);
    LOAD_XR(xrEndFrame, pfn_end_frame_);
    LOAD_XR(xrLocateViews, pfn_locate_views_);
#undef LOAD_XR

#define LOAD_XR_OPT(name, member) \
    member = nullptr; \
    pfn_get_proc_(instance_, #name, reinterpret_cast<PFN_xrVoidFunction*>(&member))
    LOAD_XR_OPT(xrStringToPath, pfn_string_to_path_);
    LOAD_XR_OPT(xrCreateActionSet, pfn_create_action_set_);
    LOAD_XR_OPT(xrDestroyActionSet, pfn_destroy_action_set_);
    LOAD_XR_OPT(xrCreateAction, pfn_create_action_);
    LOAD_XR_OPT(xrDestroyAction, pfn_destroy_action_);
    LOAD_XR_OPT(xrSuggestInteractionProfileBindings, pfn_suggest_bindings_);
    LOAD_XR_OPT(xrAttachSessionActionSets, pfn_attach_action_sets_);
    LOAD_XR_OPT(xrCreateActionSpace, pfn_create_action_space_);
    LOAD_XR_OPT(xrLocateSpace, pfn_locate_space_);
    LOAD_XR_OPT(xrSyncActions, pfn_sync_actions_);
    LOAD_XR_OPT(xrGetActionStateBoolean, pfn_get_action_bool_);
    LOAD_XR_OPT(xrGetActionStateFloat, pfn_get_action_float_);
    LOAD_XR_OPT(xrGetActionStateVector2f, pfn_get_action_vec2_);
    LOAD_XR_OPT(xrApplyHapticFeedback, pfn_apply_haptic_);
    LOAD_XR_OPT(xrStopHapticFeedback, pfn_stop_haptic_);
#undef LOAD_XR_OPT

    if (missing) {
        if (pfn_destroy_instance_) pfn_destroy_instance_(instance_);
        instance_ = XR_NULL_HANDLE;
        failed_permanently_ = true;
        return false;
    }
    procs_loaded_ = true;

    XrInstanceProperties ip{XR_TYPE_INSTANCE_PROPERTIES};
    if (XR_SUCCEEDED(pfn_get_instance_props_(instance_, &ip))) {
        Log::Line("[openxr] Runtime: %s (v%u.%u.%u)", ip.runtimeName,
                  XR_VERSION_MAJOR(ip.runtimeVersion),
                  XR_VERSION_MINOR(ip.runtimeVersion),
                  XR_VERSION_PATCH(ip.runtimeVersion));
    }
    return true;
}

bool OpenXrD3D11::TryFinishSetup() {
    XrSystemGetInfo sgi{XR_TYPE_SYSTEM_GET_INFO};
    sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    system_id_ = XR_NULL_SYSTEM_ID;
    XrResult r = pfn_get_system_(instance_, &sgi, &system_id_);
    if (XR_FAILED(r) || system_id_ == XR_NULL_SYSTEM_ID) {
        if (r == XR_ERROR_INSTANCE_LOST) {
            // Instance is dead; recreate it on the next retry.
            if (pfn_destroy_instance_) pfn_destroy_instance_(instance_);
            instance_ = XR_NULL_HANDLE;
            procs_loaded_ = false;
        }
        NoteRetryableFailure("xrGetSystem (headset not detected)", XR_FAILED(r) ? r : XR_ERROR_FORM_FACTOR_UNAVAILABLE);
        return false;
    }

    // From here on, any failure tears down the partial session and retries later.
    auto fail_setup = [&](const char* what, XrResult res) -> bool {
        const bool instance_lost = (res == XR_ERROR_INSTANCE_LOST);
        TearDownXr(instance_lost, false);
        NoteRetryableFailure(what, res);
        return false;
    };

    XrSystemProperties sp{XR_TYPE_SYSTEM_PROPERTIES};
    if (XR_SUCCEEDED(pfn_get_system_props_(instance_, system_id_, &sp))) {
        Log::Line("[openxr] HMD System: %s", sp.systemName);
    }

    uint32_t view_count = 0;
    r = pfn_enum_view_cfg_(instance_, system_id_, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &view_count, nullptr);
    if (XR_FAILED(r)) return fail_setup("xrEnumerateViewConfigurationViews", r);
    if (view_count < 2) {
        Log::Line("[openxr] ERROR: expected 2 stereo views, got %u", view_count);
        TearDownXr(false, false);
        failed_permanently_ = true;
        return false;
    }
    std::vector<XrViewConfigurationView> vcfg(view_count, {XR_TYPE_VIEW_CONFIGURATION_VIEW});
    r = pfn_enum_view_cfg_(instance_, system_id_, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, view_count, &view_count, vcfg.data());
    if (XR_FAILED(r)) return fail_setup("xrEnumerateViewConfigurationViews", r);
    rec_width_ = vcfg[0].recommendedImageRectWidth;
    rec_height_ = vcfg[0].recommendedImageRectHeight;
    Log::Line("[openxr] Recommended per-eye swapchain size: %ux%u", rec_width_, rec_height_);

    XrGraphicsRequirementsD3D11KHR reqs{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR};
    r = pfn_get_d3d11_reqs_(instance_, system_id_, &reqs);
    if (XR_FAILED(r)) return fail_setup("xrGetD3D11GraphicsRequirementsKHR", r);

    XrGraphicsBindingD3D11KHR binding{XR_TYPE_GRAPHICS_BINDING_D3D11_KHR};
    binding.device = device_;

    XrSessionCreateInfo sci{XR_TYPE_SESSION_CREATE_INFO};
    sci.next = &binding;
    sci.systemId = system_id_;
    session_ = XR_NULL_HANDLE;
    r = pfn_create_session_(instance_, &sci, &session_);
    if (XR_FAILED(r)) {
        session_ = XR_NULL_HANDLE;
        return fail_setup("xrCreateSession", r);
    }

    XrReferenceSpaceCreateInfo rsci{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    rsci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    rsci.poseInReferenceSpace.orientation = {0.0f, 0.0f, 0.0f, 1.0f};
    rsci.poseInReferenceSpace.position = {0.0f, 0.0f, 0.0f};
    local_space_ = XR_NULL_HANDLE;
    r = pfn_create_ref_space_(session_, &rsci, &local_space_);
    if (XR_FAILED(r)) {
        local_space_ = XR_NULL_HANDLE;
        return fail_setup("xrCreateReferenceSpace", r);
    }

    uint32_t fmt_count = 0;
    pfn_enum_sc_formats_(session_, 0, &fmt_count, nullptr);
    std::vector<int64_t> fmts(fmt_count);
    pfn_enum_sc_formats_(session_, fmt_count, &fmt_count, fmts.data());

    const DXGI_FORMAT preferred[] = {
        DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,
        DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,
        DXGI_FORMAT_R8G8B8A8_UNORM,
        DXGI_FORMAT_B8G8R8A8_UNORM,
    };
    swapchain_format_ = fmts.empty() ? static_cast<int64_t>(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) : fmts[0];
    for (DXGI_FORMAT pref : preferred) {
        for (int64_t avail : fmts) {
            if (avail == static_cast<int64_t>(pref)) {
                swapchain_format_ = avail;
                goto found_fmt;
            }
        }
    }
found_fmt:
    Log::Line("[openxr] Selected swapchain DXGI_FORMAT=%lld", static_cast<long long>(swapchain_format_));

    for (int eye = 0; eye < 2; ++eye) {
        XrSwapchainCreateInfo scci{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        scci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
        scci.format = swapchain_format_;
        scci.sampleCount = 1;
        scci.width = rec_width_;
        scci.height = rec_height_;
        scci.faceCount = 1;
        scci.arraySize = 1;
        scci.mipCount = 1;

        eyes_[eye].handle = XR_NULL_HANDLE;
        r = pfn_create_swapchain_(session_, &scci, &eyes_[eye].handle);
        if (XR_FAILED(r)) {
            eyes_[eye].handle = XR_NULL_HANDLE;
            char msg[64];
            std::snprintf(msg, sizeof(msg), "xrCreateSwapchain(eye %d)", eye);
            return fail_setup(msg, r);
        }

        uint32_t img_count = 0;
        pfn_enum_sc_images_(eyes_[eye].handle, 0, &img_count, nullptr);
        eyes_[eye].images.assign(img_count, {XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR});
        pfn_enum_sc_images_(eyes_[eye].handle, img_count, &img_count,
                            reinterpret_cast<XrSwapchainImageBaseHeader*>(eyes_[eye].images.data()));

        eyes_[eye].rtvs.assign(img_count, nullptr);
        D3D11_RENDER_TARGET_VIEW_DESC rtv_desc{};
        rtv_desc.Format = static_cast<DXGI_FORMAT>(swapchain_format_);
        rtv_desc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        for (uint32_t i = 0; i < img_count; ++i) {
            HRESULT hr = device_->CreateRenderTargetView(eyes_[eye].images[i].texture, &rtv_desc, &eyes_[eye].rtvs[i]);
            if (FAILED(hr)) {
                Log::Line("[dx11] ERROR: CreateRenderTargetView(eye %d img %u) failed hr=0x%08X",
                          eye, i, static_cast<unsigned>(hr));
                return fail_setup("CreateRenderTargetView", XR_ERROR_RUNTIME_FAILURE);
            }
        }
        eyes_[eye].has_submitted_once = false;
        eyes_[eye].submitted_pose = EyePoseState{};
    }

    if (!blit_vs_ && !CreateBlitPipeline()) {
        TearDownXr(false, false);
        failed_permanently_ = true;
        return false;
    }

    InitActions();
    session_state_ = XR_SESSION_STATE_UNKNOWN;
    session_running_ = false;
    focus_just_entered_ = false;
    latest_views_[0] = EyePoseState{};
    latest_views_[1] = EyePoseState{};
    {
        std::lock_guard<std::mutex> lk(ctrl_mutex_);
        ctrl_state_ = XrControllerState{};
    }
    initialized_ = true;
    if (retry_count_ > 0) {
        Log::Line("[openxr] SUCCESS: OpenXR D3D11 session ready (headset became available after %u retr%s)!",
                  retry_count_, retry_count_ == 1 ? "y" : "ies");
    } else {
        Log::Line("[openxr] SUCCESS: OpenXR D3D11 session ready!");
    }
    logged_wait_ = false;
    retry_count_ = 0;
    next_retry_tick_ = 0;
    return true;
}

bool OpenXrD3D11::ConsumeSessionLost() {
    const bool v = session_lost_flag_;
    session_lost_flag_ = false;
    return v;
}

void OpenXrD3D11::PollEvents() {
    if (!initialized_) return;
    bool lost = false;
    bool instance_lost = false;
    const char* lost_reason = "";
    XrEventDataBuffer ev{XR_TYPE_EVENT_DATA_BUFFER};
    while (pfn_poll_event_(instance_, &ev) == XR_SUCCESS) {
        if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
            const auto* sc = reinterpret_cast<const XrEventDataSessionStateChanged*>(&ev);
            session_state_ = sc->state;
            Log::Line("[openxr] Session state -> %d", static_cast<int>(session_state_));
            if (session_state_ == XR_SESSION_STATE_READY) {
                XrSessionBeginInfo sbi{XR_TYPE_SESSION_BEGIN_INFO};
                sbi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                if (XR_SUCCEEDED(pfn_begin_session_(session_, &sbi))) {
                    session_running_ = true;
                    Log::Line("[openxr] xrBeginSession succeeded (VR active)");
                }
            } else if (session_state_ == XR_SESSION_STATE_FOCUSED) {
                focus_just_entered_ = true;
            } else if (session_state_ == XR_SESSION_STATE_STOPPING) {
                session_running_ = false;
                pfn_end_session_(session_);
                Log::Line("[openxr] xrEndSession called");
            } else if (session_state_ == XR_SESSION_STATE_LOSS_PENDING) {
                session_running_ = false;
                lost = true;
                lost_reason = "session LOSS_PENDING";
            } else if (session_state_ == XR_SESSION_STATE_EXITING) {
                session_running_ = false;
                lost = true;
                lost_reason = "session EXITING";
            }
        } else if (ev.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) {
            session_running_ = false;
            lost = true;
            instance_lost = true;
            lost_reason = "INSTANCE_LOSS_PENDING";
        }
        ev = {XR_TYPE_EVENT_DATA_BUFFER};
    }
    if (lost) {
        Log::Line("[openxr] %s - tearing down the OpenXR session; back to normal desktop rendering, "
                  "will reconnect when the headset is available again", lost_reason);
        TearDownXr(instance_lost, true);
        next_retry_tick_ = GetTickCount64() + kXrRetryIntervalMs;
    }
}

bool OpenXrD3D11::ConsumeFocusJustEntered() {
    const bool v = focus_just_entered_;
    focus_just_entered_ = false;
    return v;
}

bool OpenXrD3D11::EnsureStagingCopy(ID3D11Texture2D* backbuffer) {
    D3D11_TEXTURE2D_DESC desc{};
    backbuffer->GetDesc(&desc);
    if (copy_tex_ && copy_w_ == desc.Width && copy_h_ == desc.Height && copy_fmt_ == desc.Format) {
        return true;
    }
    SafeRelease(copy_srv_);
    SafeRelease(copy_tex_);

    D3D11_TEXTURE2D_DESC cd{};
    cd.Width = desc.Width;
    cd.Height = desc.Height;
    cd.MipLevels = 1;
    cd.ArraySize = 1;
    const bool sc_srgb = IsSrgbFormat(static_cast<DXGI_FORMAT>(swapchain_format_));
    cd.Format = ToTypelessCopyFormat(desc.Format);
    cd.SampleDesc.Count = 1;
    cd.Usage = D3D11_USAGE_DEFAULT;
    cd.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    HRESULT hr = device_->CreateTexture2D(&cd, nullptr, &copy_tex_);
    if (FAILED(hr) || !copy_tex_) {
        Log::Line("[dx11] ERROR: CreateTexture2D copy_tex failed hr=0x%08X bb_fmt=%u copy_fmt=%u %ux%u",
                  static_cast<unsigned>(hr), static_cast<unsigned>(desc.Format),
                  static_cast<unsigned>(cd.Format), desc.Width, desc.Height);
        return false;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format = ToSrvFormat(desc.Format, sc_srgb);
    srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvd.Texture2D.MipLevels = 1;
    hr = device_->CreateShaderResourceView(copy_tex_, &srvd, &copy_srv_);
    if (FAILED(hr) || !copy_srv_) {
        Log::Line("[dx11] ERROR: CreateShaderResourceView failed hr=0x%08X srv_fmt=%u",
                  static_cast<unsigned>(hr), static_cast<unsigned>(srvd.Format));
        SafeRelease(copy_tex_);
        return false;
    }
    copy_w_ = desc.Width;
    copy_h_ = desc.Height;
    copy_fmt_ = desc.Format;
    Log::Line("[dx11] Backbuffer capture texture created: %ux%u bb_fmt=%u samples=%u copy_fmt=%u srv_fmt=%u sc_fmt=%lld",
              copy_w_, copy_h_, static_cast<unsigned>(copy_fmt_),
              static_cast<unsigned>(desc.SampleDesc.Count),
              static_cast<unsigned>(cd.Format), static_cast<unsigned>(srvd.Format),
              static_cast<long long>(swapchain_format_));
    return true;
}

bool OpenXrD3D11::EnsureLeftEyeCopy(ID3D11Texture2D* backbuffer) {
    if (!device_ || !backbuffer) return false;
    D3D11_TEXTURE2D_DESC desc{};
    backbuffer->GetDesc(&desc);
    const DXGI_FORMAT typeless = ToTypelessCopyFormat(desc.Format);
    const DXGI_FORMAT srv_fmt = ToSrvFormat(desc.Format, IsSrgbFormat(static_cast<DXGI_FORMAT>(swapchain_format_)));
    if (left_eye_tex_ && left_eye_srv_ && left_eye_w_ == desc.Width && left_eye_h_ == desc.Height
        && left_eye_fmt_ == typeless) {
        return true;
    }

    RetireResource(left_eye_srv_);
    RetireResource(left_eye_tex_);
    left_eye_srv_ = nullptr;
    left_eye_tex_ = nullptr;

    D3D11_TEXTURE2D_DESC cdesc{};
    cdesc.Width = desc.Width;
    cdesc.Height = desc.Height;
    cdesc.MipLevels = 1;
    cdesc.ArraySize = 1;
    cdesc.Format = typeless;
    cdesc.SampleDesc.Count = 1;
    cdesc.Usage = D3D11_USAGE_DEFAULT;
    cdesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    if (FAILED(device_->CreateTexture2D(&cdesc, nullptr, &left_eye_tex_))) {
        Log::Line("[openxr] ERROR: CreateTexture2D(left_eye_tex_) failed (%ux%u fmt=%u)",
                  desc.Width, desc.Height, static_cast<unsigned>(typeless));
        return false;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format = srv_fmt;
    srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvd.Texture2D.MipLevels = 1;
    if (FAILED(device_->CreateShaderResourceView(left_eye_tex_, &srvd, &left_eye_srv_))) {
        SafeRelease(left_eye_tex_);
        return false;
    }

    left_eye_w_ = desc.Width;
    left_eye_h_ = desc.Height;
    left_eye_fmt_ = typeless;
    Log::Line("[openxr] Left-eye capture texture ready: %ux%u fmt=%u (SRV=%u)",
              left_eye_w_, left_eye_h_, static_cast<unsigned>(typeless), static_cast<unsigned>(srv_fmt));
    return true;
}

bool OpenXrD3D11::CaptureLeftEye(ID3D11Texture2D* backbuffer) {
    if (!initialized_ || !session_running_ || !context_ || !backbuffer) return false;
    if (!EnsureLeftEyeCopy(backbuffer)) return false;
    context_->CopyResource(left_eye_tex_, backbuffer);
    return true;
}

bool OpenXrD3D11::EnsurePerfQueries() {
    if (perf_queries_ready_) return true;
    if (!device_) return false;
    D3D11_QUERY_DESC qd_disjoint{};
    qd_disjoint.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
    D3D11_QUERY_DESC qd_ts{};
    qd_ts.Query = D3D11_QUERY_TIMESTAMP;
    for (int i = 0; i < kPerfQueryCount; ++i) {
        if (FAILED(device_->CreateQuery(&qd_disjoint, &perf_q_[i].disjoint))
            || FAILED(device_->CreateQuery(&qd_ts, &perf_q_[i].ts_frame_start))
            || FAILED(device_->CreateQuery(&qd_ts, &perf_q_[i].ts_eye0_end))
            || FAILED(device_->CreateQuery(&qd_ts, &perf_q_[i].ts_blit_start))
            || FAILED(device_->CreateQuery(&qd_ts, &perf_q_[i].ts_blit_end))) {
            ReleasePerfQueries();
            return false;
        }
        perf_q_[i].active = false;
        perf_q_[i].completed = false;
    }
    perf_q_cur_ = 0;
    perf_queries_ready_ = true;
    return true;
}

void OpenXrD3D11::ReleasePerfQueries() {
    for (int i = 0; i < kPerfQueryCount; ++i) {
        SafeRelease(perf_q_[i].disjoint);
        SafeRelease(perf_q_[i].ts_frame_start);
        SafeRelease(perf_q_[i].ts_eye0_end);
        SafeRelease(perf_q_[i].ts_blit_start);
        SafeRelease(perf_q_[i].ts_blit_end);
        perf_q_[i].active = false;
        perf_q_[i].completed = false;
    }
    perf_queries_ready_ = false;
}

void OpenXrD3D11::MarkDualEye0GpuEnd() {
    if (!perf_queries_ready_ || !context_) return;
    if (perf_q_[perf_q_cur_].active && perf_q_[perf_q_cur_].ts_eye0_end) {
        context_->End(perf_q_[perf_q_cur_].ts_eye0_end);
        perf_q_[perf_q_cur_].has_eye0_end = true;
    }
}

void OpenXrD3D11::RecordDualCpuTimings(double eye0_ms, double eye1_ms) {
    last_eye0_cpu_ms_ = eye0_ms;
    last_eye1_cpu_ms_ = eye1_ms;
    has_dual_cpu_ms_ = true;
}

bool OpenXrD3D11::BlitTextureToRtv(ID3D11Texture2D* src_tex, ID3D11RenderTargetView* dst_rtv,
                                   uint32_t w, uint32_t h, bool fxaa_enabled, float sharpen_strength,
                                   float vignette_strength) {
    if (!EnsureStagingCopy(src_tex)) return false;
    context_->CopyResource(copy_tex_, src_tex);
    return BlitSrvToRtv(copy_srv_, copy_w_, copy_h_, dst_rtv, w, h, fxaa_enabled, sharpen_strength, vignette_strength, false);
}

bool OpenXrD3D11::BlitSrvToRtv(ID3D11ShaderResourceView* src_srv, uint32_t src_w, uint32_t src_h,
                               ID3D11RenderTargetView* dst_rtv, uint32_t w, uint32_t h,
                               bool fxaa_enabled, float sharpen_strength,
                               float vignette_strength, bool hud_alpha_mode) {
    if (!src_srv || !dst_rtv) return false;

    // Save D3D11 immediate context state so TT3 and ReShade remain untouched.
    ID3D11RenderTargetView* prev_rtv = nullptr;
    ID3D11DepthStencilView* prev_dsv = nullptr;
    context_->OMGetRenderTargets(1, &prev_rtv, &prev_dsv);

    UINT prev_vp_count = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    D3D11_VIEWPORT prev_vps[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
    context_->RSGetViewports(&prev_vp_count, prev_vps);

    ID3D11VertexShader* prev_vs = nullptr;
    ID3D11PixelShader* prev_ps = nullptr;
    ID3D11GeometryShader* prev_gs = nullptr;
    ID3D11HullShader* prev_hs = nullptr;
    ID3D11DomainShader* prev_ds = nullptr;
    context_->VSGetShader(&prev_vs, nullptr, nullptr);
    context_->PSGetShader(&prev_ps, nullptr, nullptr);
    context_->GSGetShader(&prev_gs, nullptr, nullptr);
    context_->HSGetShader(&prev_hs, nullptr, nullptr);
    context_->DSGetShader(&prev_ds, nullptr, nullptr);

    ID3D11ShaderResourceView* prev_srv = nullptr;
    ID3D11SamplerState* prev_samp = nullptr;
    ID3D11Buffer* prev_cb = nullptr;
    context_->PSGetShaderResources(0, 1, &prev_srv);
    context_->PSGetSamplers(0, 1, &prev_samp);
    context_->PSGetConstantBuffers(0, 1, &prev_cb);

    ID3D11RasterizerState* prev_rs = nullptr;
    ID3D11DepthStencilState* prev_dss = nullptr;
    UINT prev_stencil = 0;
    ID3D11BlendState* prev_bs = nullptr;
    float prev_bf[4]{};
    UINT prev_mask = 0;
    context_->RSGetState(&prev_rs);
    context_->OMGetDepthStencilState(&prev_dss, &prev_stencil);
    context_->OMGetBlendState(&prev_bs, prev_bf, &prev_mask);

    ID3D11InputLayout* prev_il = nullptr;
    D3D11_PRIMITIVE_TOPOLOGY prev_topo = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    context_->IAGetInputLayout(&prev_il);
    context_->IAGetPrimitiveTopology(&prev_topo);

    // Draw fullscreen triangle
    D3D11_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f};
    context_->OMSetRenderTargets(1, &dst_rtv, nullptr);
    context_->RSSetViewports(1, &vp);
    context_->RSSetState(blit_rs_);
    context_->OMSetDepthStencilState(blit_dss_, 0);
    const float bf[4] = {0, 0, 0, 0};
    context_->OMSetBlendState(blit_bs_, bf, 0xFFFFFFFFu);
    context_->IASetInputLayout(nullptr);
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->VSSetShader(blit_vs_, nullptr, 0);
    context_->GSSetShader(nullptr, nullptr, 0);
    context_->HSSetShader(nullptr, nullptr, 0);
    context_->DSSetShader(nullptr, nullptr, 0);
    struct BlitParams {
        float texel_x;
        float texel_y;
        float sharpen;
        float fxaa;
        float vignette;
        float hud_alpha;
        float pad0;
        float pad1;
        float sx, sy, ox, oy;
    } params{
        src_w > 0 ? (1.0f / static_cast<float>(src_w)) : (1.0f / 2560.0f),
        src_h > 0 ? (1.0f / static_cast<float>(src_h)) : (1.0f / 1440.0f),
        sharpen_strength,
        fxaa_enabled ? 1.0f : 0.0f,
        vignette_strength,
        hud_alpha_mode ? 1.0f : 0.0f,
        0.0f,
        0.0f,
        0.0f, 0.0f, 0.0f, 0.0f,
    };
    context_->UpdateSubresource(blit_cb_, 0, nullptr, &params, 0, 0);

    // Exact 1:1 point sampling when source matches swapchain size and FXAA is off (zero bilinear blur)
    const bool exact_1to1 = (src_w == w && src_h == h && !fxaa_enabled);
    ID3D11SamplerState* active_samp = (exact_1to1 && blit_point_sampler_) ? blit_point_sampler_ : blit_sampler_;

    context_->PSSetShader(blit_ps_, nullptr, 0);
    context_->PSSetConstantBuffers(0, 1, &blit_cb_);
    context_->PSSetShaderResources(0, 1, &src_srv);
    context_->PSSetSamplers(0, 1, &active_samp);
    context_->Draw(3, 0);

    // Unbind SRV before restoring
    ID3D11ShaderResourceView* null_srv = nullptr;
    context_->PSSetShaderResources(0, 1, &null_srv);

    // Restore state
    context_->OMSetRenderTargets(1, &prev_rtv, prev_dsv);
    context_->RSSetViewports(prev_vp_count, prev_vps);
    context_->RSSetState(prev_rs);
    context_->OMSetDepthStencilState(prev_dss, prev_stencil);
    context_->OMSetBlendState(prev_bs, prev_bf, prev_mask);
    context_->IASetInputLayout(prev_il);
    context_->IASetPrimitiveTopology(prev_topo);
    context_->VSSetShader(prev_vs, nullptr, 0);
    context_->GSSetShader(prev_gs, nullptr, 0);
    context_->HSSetShader(prev_hs, nullptr, 0);
    context_->DSSetShader(prev_ds, nullptr, 0);
    context_->PSSetShader(prev_ps, nullptr, 0);
    context_->PSSetConstantBuffers(0, 1, &prev_cb);
    context_->PSSetShaderResources(0, 1, &prev_srv);
    context_->PSSetSamplers(0, 1, &prev_samp);

    SafeRelease(prev_rtv);
    SafeRelease(prev_dsv);
    SafeRelease(prev_vs);
    SafeRelease(prev_ps);
    SafeRelease(prev_gs);
    SafeRelease(prev_hs);
    SafeRelease(prev_ds);
    SafeRelease(prev_cb);
    SafeRelease(prev_srv);
    SafeRelease(prev_samp);
    SafeRelease(prev_rs);
    SafeRelease(prev_dss);
    SafeRelease(prev_bs);
    SafeRelease(prev_il);
    return true;
}

bool OpenXrD3D11::InitActions() {
    if (!pfn_string_to_path_ || !pfn_create_action_set_ || !pfn_create_action_
        || !pfn_suggest_bindings_ || !pfn_attach_action_sets_ || !pfn_sync_actions_
        || !pfn_get_action_bool_ || !pfn_get_action_float_ || !pfn_get_action_vec2_) {
        Log::Line("[openxr] Action procs unavailable; Quest controller input disabled");
        return false;
    }

    XrActionSetCreateInfo asci{XR_TYPE_ACTION_SET_CREATE_INFO};
    std::strncpy(asci.actionSetName, "tt3vr_gameplay", sizeof(asci.actionSetName) - 1);
    std::strncpy(asci.localizedActionSetName, "TT3 VR Gameplay", sizeof(asci.localizedActionSetName) - 1);
    asci.priority = 0;
    if (XR_FAILED(pfn_create_action_set_(instance_, &asci, &action_set_))) {
        Log::Line("[openxr] xrCreateActionSet failed");
        return false;
    }

    auto make_act = [&](const char* name, const char* loc, XrActionType type, XrAction& out) -> bool {
        XrActionCreateInfo aci{XR_TYPE_ACTION_CREATE_INFO};
        aci.actionType = type;
        std::strncpy(aci.actionName, name, sizeof(aci.actionName) - 1);
        std::strncpy(aci.localizedActionName, loc, sizeof(aci.localizedActionName) - 1);
        return XR_SUCCEEDED(pfn_create_action_(action_set_, &aci, &out));
    };

    bool ok = true;
    ok &= make_act("left_stick", "Left Stick", XR_ACTION_TYPE_VECTOR2F_INPUT, act_left_stick_);
    ok &= make_act("right_stick", "Right Stick", XR_ACTION_TYPE_VECTOR2F_INPUT, act_right_stick_);
    ok &= make_act("left_trigger", "Left Trigger", XR_ACTION_TYPE_FLOAT_INPUT, act_left_trigger_);
    ok &= make_act("right_trigger", "Right Trigger", XR_ACTION_TYPE_FLOAT_INPUT, act_right_trigger_);
    ok &= make_act("left_grip", "Left Grip", XR_ACTION_TYPE_FLOAT_INPUT, act_left_grip_);
    ok &= make_act("right_grip", "Right Grip", XR_ACTION_TYPE_FLOAT_INPUT, act_right_grip_);
    ok &= make_act("btn_a", "Button A", XR_ACTION_TYPE_BOOLEAN_INPUT, act_btn_a_);
    ok &= make_act("btn_b", "Button B", XR_ACTION_TYPE_BOOLEAN_INPUT, act_btn_b_);
    ok &= make_act("btn_x", "Button X", XR_ACTION_TYPE_BOOLEAN_INPUT, act_btn_x_);
    ok &= make_act("btn_y", "Button Y", XR_ACTION_TYPE_BOOLEAN_INPUT, act_btn_y_);
    ok &= make_act("btn_menu", "Menu Button", XR_ACTION_TYPE_BOOLEAN_INPUT, act_btn_menu_);
    ok &= make_act("left_stick_click", "Left Stick Click", XR_ACTION_TYPE_BOOLEAN_INPUT, act_l3_);
    ok &= make_act("right_stick_click", "Right Stick Click", XR_ACTION_TYPE_BOOLEAN_INPUT, act_r3_);
    ok &= make_act("left_grip_pose", "Left Grip Pose", XR_ACTION_TYPE_POSE_INPUT, act_left_pose_);
    ok &= make_act("right_grip_pose", "Right Grip Pose", XR_ACTION_TYPE_POSE_INPUT, act_right_pose_);
    ok &= make_act("haptic_left", "Left Haptic", XR_ACTION_TYPE_VIBRATION_OUTPUT, act_haptic_left_);
    ok &= make_act("haptic_right", "Right Haptic", XR_ACTION_TYPE_VIBRATION_OUTPUT, act_haptic_right_);
    // Touch sensors are optional (visual only): failure here never disables controller input.
    make_act("left_thumb_touch", "Left Thumb Touch", XR_ACTION_TYPE_BOOLEAN_INPUT, act_left_thumb_touch_);
    make_act("right_thumb_touch", "Right Thumb Touch", XR_ACTION_TYPE_BOOLEAN_INPUT, act_right_thumb_touch_);
    make_act("left_trigger_touch", "Left Trigger Touch", XR_ACTION_TYPE_BOOLEAN_INPUT, act_left_trigger_touch_);
    make_act("right_trigger_touch", "Right Trigger Touch", XR_ACTION_TYPE_BOOLEAN_INPUT, act_right_trigger_touch_);
    if (!ok) {
        Log::Line("[openxr] Failed to create one or more Touch controller actions");
        return false;
    }

    auto to_path = [&](const char* str) -> XrPath {
        XrPath p = XR_NULL_PATH;
        pfn_string_to_path_(instance_, str, &p);
        return p;
    };

    const XrPath oculus_profile = to_path("/interaction_profiles/oculus/touch_controller");
    std::vector<XrActionSuggestedBinding> bindings = {
        {act_left_stick_, to_path("/user/hand/left/input/thumbstick")},
        {act_right_stick_, to_path("/user/hand/right/input/thumbstick")},
        {act_left_trigger_, to_path("/user/hand/left/input/trigger/value")},
        {act_right_trigger_, to_path("/user/hand/right/input/trigger/value")},
        {act_left_grip_, to_path("/user/hand/left/input/squeeze/value")},
        {act_right_grip_, to_path("/user/hand/right/input/squeeze/value")},
        {act_btn_a_, to_path("/user/hand/right/input/a/click")},
        {act_btn_b_, to_path("/user/hand/right/input/b/click")},
        {act_btn_x_, to_path("/user/hand/left/input/x/click")},
        {act_btn_y_, to_path("/user/hand/left/input/y/click")},
        {act_btn_menu_, to_path("/user/hand/left/input/menu/click")},
        {act_l3_, to_path("/user/hand/left/input/thumbstick/click")},
        {act_r3_, to_path("/user/hand/right/input/thumbstick/click")},
        {act_left_pose_, to_path("/user/hand/left/input/grip/pose")},
        {act_right_pose_, to_path("/user/hand/right/input/grip/pose")},
        {act_haptic_left_, to_path("/user/hand/left/output/haptic")},
        {act_haptic_right_, to_path("/user/hand/right/output/haptic")},
    };
    const size_t base_binding_count = bindings.size();
    auto add_touch = [&](XrAction a, const char* path) { if (a != XR_NULL_HANDLE) bindings.push_back({a, to_path(path)}); };
    add_touch(act_left_thumb_touch_, "/user/hand/left/input/x/touch");
    add_touch(act_left_thumb_touch_, "/user/hand/left/input/y/touch");
    add_touch(act_left_thumb_touch_, "/user/hand/left/input/thumbstick/touch");
    add_touch(act_left_thumb_touch_, "/user/hand/left/input/thumbrest/touch");
    add_touch(act_right_thumb_touch_, "/user/hand/right/input/a/touch");
    add_touch(act_right_thumb_touch_, "/user/hand/right/input/b/touch");
    add_touch(act_right_thumb_touch_, "/user/hand/right/input/thumbstick/touch");
    add_touch(act_right_thumb_touch_, "/user/hand/right/input/thumbrest/touch");
    add_touch(act_left_trigger_touch_, "/user/hand/left/input/trigger/touch");
    add_touch(act_right_trigger_touch_, "/user/hand/right/input/trigger/touch");

    XrInteractionProfileSuggestedBinding suggested{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    suggested.interactionProfile = oculus_profile;
    suggested.countSuggestedBindings = static_cast<uint32_t>(bindings.size());
    suggested.suggestedBindings = bindings.data();
    XrResult sr = pfn_suggest_bindings_(instance_, &suggested);
    if (XR_FAILED(sr) && bindings.size() > base_binding_count) {
        Log::Line("[openxr] Touch-sensor bindings rejected (res=%d); retrying without them", static_cast<int>(sr));
        suggested.countSuggestedBindings = static_cast<uint32_t>(base_binding_count);
        sr = pfn_suggest_bindings_(instance_, &suggested);
    } else if (XR_SUCCEEDED(sr)) {
        Log::Line("[openxr] Touch-sensor bindings added for finger animation (%u bindings)",
                  static_cast<unsigned>(bindings.size() - base_binding_count));
    }
    if (XR_FAILED(sr)) {
        Log::Line("[openxr] xrSuggestInteractionProfileBindings(oculus/touch_controller) failed res=%d", static_cast<int>(sr));
    }

    XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    attach.countActionSets = 1;
    attach.actionSets = &action_set_;
    const XrResult ar = pfn_attach_action_sets_(session_, &attach);
    if (XR_FAILED(ar)) {
        Log::Line("[openxr] xrAttachSessionActionSets failed res=%d", static_cast<int>(ar));
        return false;
    }

    if (pfn_create_action_space_) {
        XrActionSpaceCreateInfo asci_l{XR_TYPE_ACTION_SPACE_CREATE_INFO};
        asci_l.action = act_left_pose_;
        asci_l.poseInActionSpace.orientation = {0.0f, 0.0f, 0.0f, 1.0f};
        pfn_create_action_space_(session_, &asci_l, &left_hand_space_);

        XrActionSpaceCreateInfo asci_r{XR_TYPE_ACTION_SPACE_CREATE_INFO};
        asci_r.action = act_right_pose_;
        asci_r.poseInActionSpace.orientation = {0.0f, 0.0f, 0.0f, 1.0f};
        pfn_create_action_space_(session_, &asci_r, &right_hand_space_);
    }

    actions_ready_ = true;
    Log::Line("[openxr] Quest 3 Touch controller actions & haptics attached");
    return true;
}

void OpenXrD3D11::SyncActions(XrTime predicted_display_time) {
    if (!actions_ready_ || session_state_ != XR_SESSION_STATE_FOCUSED) return;

    XrActiveActionSet aas{};
    aas.actionSet = action_set_;
    aas.subactionPath = XR_NULL_PATH;
    XrActionsSyncInfo asi{XR_TYPE_ACTIONS_SYNC_INFO};
    asi.countActiveActionSets = 1;
    asi.activeActionSets = &aas;
    if (XR_FAILED(pfn_sync_actions_(session_, &asi))) return;

    XrControllerState st{};
    bool any_active = false;

    auto read_vec2 = [&](XrAction act, float& ox, float& oy) {
        XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};
        gi.action = act;
        XrActionStateVector2f v{XR_TYPE_ACTION_STATE_VECTOR2F};
        if (XR_SUCCEEDED(pfn_get_action_vec2_(session_, &gi, &v)) && v.isActive) {
            ox = v.currentState.x;
            oy = v.currentState.y;
            any_active = true;
        }
    };
    auto read_float = [&](XrAction act, float& ov) {
        XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};
        gi.action = act;
        XrActionStateFloat v{XR_TYPE_ACTION_STATE_FLOAT};
        if (XR_SUCCEEDED(pfn_get_action_float_(session_, &gi, &v)) && v.isActive) {
            ov = v.currentState;
            any_active = true;
        }
    };
    auto read_bool = [&](XrAction act, bool& ob) {
        XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};
        gi.action = act;
        XrActionStateBoolean v{XR_TYPE_ACTION_STATE_BOOLEAN};
        if (XR_SUCCEEDED(pfn_get_action_bool_(session_, &gi, &v)) && v.isActive) {
            ob = (v.currentState == XR_TRUE);
            any_active = true;
        }
    };

    read_vec2(act_left_stick_, st.left_stick_x, st.left_stick_y);
    read_vec2(act_right_stick_, st.right_stick_x, st.right_stick_y);
    read_float(act_left_trigger_, st.left_trigger);
    read_float(act_right_trigger_, st.right_trigger);
    read_float(act_left_grip_, st.left_grip);
    read_float(act_right_grip_, st.right_grip);
    read_bool(act_btn_a_, st.btn_a);
    read_bool(act_btn_b_, st.btn_b);
    read_bool(act_btn_x_, st.btn_x);
    read_bool(act_btn_y_, st.btn_y);
    read_bool(act_btn_menu_, st.btn_menu);
    read_bool(act_l3_, st.left_stick_click);
    read_bool(act_r3_, st.right_stick_click);
    if (act_left_thumb_touch_ != XR_NULL_HANDLE) read_bool(act_left_thumb_touch_, st.left_thumb_touch);
    if (act_right_thumb_touch_ != XR_NULL_HANDLE) read_bool(act_right_thumb_touch_, st.right_thumb_touch);
    if (act_left_trigger_touch_ != XR_NULL_HANDLE) read_bool(act_left_trigger_touch_, st.left_index_touch);
    if (act_right_trigger_touch_ != XR_NULL_HANDLE) read_bool(act_right_trigger_touch_, st.right_index_touch);

    if (pfn_locate_space_ && predicted_display_time > 0) {
        constexpr XrSpaceLocationFlags kValidPose =
            XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
        if (left_hand_space_ != XR_NULL_HANDLE) {
            XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
            if (XR_SUCCEEDED(pfn_locate_space_(left_hand_space_, local_space_, predicted_display_time, &loc))
                && (loc.locationFlags & kValidPose) == kValidPose) {
                st.left_pose_valid = true;
                st.left_grip_pose = loc.pose;
            }
        }
        if (right_hand_space_ != XR_NULL_HANDLE) {
            XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
            if (XR_SUCCEEDED(pfn_locate_space_(right_hand_space_, local_space_, predicted_display_time, &loc))
                && (loc.locationFlags & kValidPose) == kValidPose) {
                st.right_pose_valid = true;
                st.right_grip_pose = loc.pose;
            }
        }
    }

    st.active = any_active;
    {
        std::lock_guard<std::mutex> lk(ctrl_mutex_);
        ctrl_state_ = st;
    }

    ApplyPendingHaptics();
}

void OpenXrD3D11::ApplyPendingHaptics() {
    if (!actions_ready_ || !pfn_apply_haptic_) return;

    auto send_hand = [&](XrAction act, float amp, bool& was_on) {
        XrHapticActionInfo hai{XR_TYPE_HAPTIC_ACTION_INFO};
        hai.action = act;
        if (amp > 0.01f) {
            XrHapticVibration vib{XR_TYPE_HAPTIC_VIBRATION};
            vib.duration = 40000000LL;  // 40 ms pulse refreshed every frame
            vib.frequency = XR_FREQUENCY_UNSPECIFIED;
            vib.amplitude = (amp > 1.0f) ? 1.0f : amp;
            pfn_apply_haptic_(session_, &hai, reinterpret_cast<const XrHapticBaseHeader*>(&vib));
            was_on = true;
        } else if (was_on && pfn_stop_haptic_) {
            pfn_stop_haptic_(session_, &hai);
            was_on = false;
        }
    };

    send_hand(act_haptic_left_, haptic_left_amp_.load(), prev_haptic_left_on_);
    send_hand(act_haptic_right_, haptic_right_amp_.load(), prev_haptic_right_on_);
}

void OpenXrD3D11::SetHapticRumble(float left_amp, float right_amp) {
    haptic_left_amp_.store(left_amp);
    haptic_right_amp_.store(right_amp);
}

XrControllerState OpenXrD3D11::GetControllerState() const {
    std::lock_guard<std::mutex> lk(ctrl_mutex_);
    return ctrl_state_;
}

bool OpenXrD3D11::EnsureOverlaySwapchain(uint32_t w, uint32_t h) {
    if (overlay_sc_ != XR_NULL_HANDLE && overlay_w_ == w && overlay_h_ == h) return true;
    if (overlay_sc_ != XR_NULL_HANDLE && pfn_destroy_swapchain_) {
        pfn_destroy_swapchain_(overlay_sc_);
        overlay_sc_ = XR_NULL_HANDLE;
        overlay_images_.clear();
    }

    XrSwapchainCreateInfo scci{XR_TYPE_SWAPCHAIN_CREATE_INFO};
    scci.usageFlags = XR_SWAPCHAIN_USAGE_SAMPLED_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
    scci.format = swapchain_format_;
    scci.sampleCount = 1;
    scci.width = w;
    scci.height = h;
    scci.faceCount = 1;
    scci.arraySize = 1;
    scci.mipCount = 1;

    XrResult r = pfn_create_swapchain_(session_, &scci, &overlay_sc_);
    if (XR_FAILED(r)) {
        // Fallback without TRANSFER_DST_BIT
        scci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
        r = pfn_create_swapchain_(session_, &scci, &overlay_sc_);
        if (XR_FAILED(r)) {
            Log::Line("[openxr] Failed to create overlay swapchain %ux%u (res=%d)", w, h, static_cast<int>(r));
            return false;
        }
    }

    uint32_t img_count = 0;
    pfn_enum_sc_images_(overlay_sc_, 0, &img_count, nullptr);
    overlay_images_.resize(img_count, {XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR});
    pfn_enum_sc_images_(overlay_sc_, img_count, &img_count,
                        reinterpret_cast<XrSwapchainImageBaseHeader*>(overlay_images_.data()));
    overlay_w_ = w;
    overlay_h_ = h;
    overlay_is_bgra_ = (swapchain_format_ == static_cast<int64_t>(DXGI_FORMAT_B8G8R8A8_UNORM)
                     || swapchain_format_ == static_cast<int64_t>(DXGI_FORMAT_B8G8R8A8_UNORM_SRGB));
    overlay_scratch_.resize(static_cast<size_t>(w) * h);
    Log::Line("[openxr] Created VR menu overlay swapchain %ux%u (bgra=%d)", w, h, overlay_is_bgra_ ? 1 : 0);
    return true;
}

bool OpenXrD3D11::EnsureHandsRenderer() {
    if (hands_renderer_.IsReady()) return true;
    if (hands_init_attempted_ || !device_ || !context_) return false;
    hands_init_attempted_ = true;
    return hands_renderer_.Initialize(device_, context_);
}

bool OpenXrD3D11::EnsureHudSwapchain(uint32_t w, uint32_t h) {
    if (hud_sc_ != XR_NULL_HANDLE && hud_w_ == w && hud_h_ == h) return true;
    for (auto* rtv : hud_rtvs_) RetireResource(rtv);
    hud_rtvs_.clear();
    if (hud_sc_ != XR_NULL_HANDLE && pfn_destroy_swapchain_) {
        pfn_destroy_swapchain_(hud_sc_);
        hud_sc_ = XR_NULL_HANDLE;
    }
    hud_images_.clear();
    hud_w_ = hud_h_ = 0;

    if (!session_ || !pfn_create_swapchain_ || !pfn_enum_sc_images_ || w == 0 || h == 0) return false;

    XrSwapchainCreateInfo scci{XR_TYPE_SWAPCHAIN_CREATE_INFO};
    scci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    scci.format = swapchain_format_;
    scci.sampleCount = 1;
    scci.width = w;
    scci.height = h;
    scci.faceCount = 1;
    scci.arraySize = 1;
    scci.mipCount = 1;

    XrResult r = pfn_create_swapchain_(session_, &scci, &hud_sc_);
    if (XR_FAILED(r)) {
        Log::Line("[hud] Failed to create HUD quad swapchain %ux%u (res=%d)", w, h, static_cast<int>(r));
        hud_sc_ = XR_NULL_HANDLE;
        return false;
    }

    uint32_t img_count = 0;
    pfn_enum_sc_images_(hud_sc_, 0, &img_count, nullptr);
    hud_images_.resize(img_count, {XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR});
    pfn_enum_sc_images_(hud_sc_, img_count, &img_count,
                        reinterpret_cast<XrSwapchainImageBaseHeader*>(hud_images_.data()));
    hud_rtvs_.resize(img_count, nullptr);
    for (uint32_t i = 0; i < img_count; ++i) {
        D3D11_RENDER_TARGET_VIEW_DESC rtvd{};
        rtvd.Format = static_cast<DXGI_FORMAT>(swapchain_format_);
        rtvd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        device_->CreateRenderTargetView(hud_images_[i].texture, &rtvd, &hud_rtvs_[i]);
    }
    hud_w_ = w;
    hud_h_ = h;
    Log::Line("[hud] Created OpenXR HUD quad swapchain: %ux%u (%u images)", w, h, img_count);
    return true;
}


void OpenXrD3D11::StopForShutdown(const char* why, bool /*on_render_thread*/) {
    shutdown_permanent_ = true;
    Log::Line("[openxr] Frame submission stopped (%s); keeping XR session inert for clean OS exit",
              why ? why : "exit");
    session_running_ = false;
    initialized_ = false;
    device_ = nullptr;
    context_ = nullptr;
}

void OpenXrD3D11::RetireResource(IUnknown* r) {
    if (!r) return;
    retired_.push_back({r, frame_serial_, GetTickCount64()});
}

// Deferred destruction: resources replaced mid-run (HUD swapchain RTVs, dual-stereo capture)
// are released only after several frames and >= 500 ms, so the GPU / compositor can never
// still be using them.
void OpenXrD3D11::PumpRetiredResources(bool force) {
    const ULONGLONG now = GetTickCount64();
    for (auto it = retired_.begin(); it != retired_.end();) {
        if (force || (frame_serial_ >= it->frame + 8 && now - it->tick >= 500)) {
            if (it->ptr) it->ptr->Release();
            it = retired_.erase(it);
        } else {
            ++it;
        }
    }
}

bool OpenXrD3D11::EnsureCinemaSwapchain() {
    if (cinema_sc_ != XR_NULL_HANDLE) return true;
    if (cinema_failed_ || !session_ || !device_ || !pfn_create_swapchain_ || !pfn_enum_sc_images_) return false;

    XrSwapchainCreateInfo scci{XR_TYPE_SWAPCHAIN_CREATE_INFO};
    scci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    scci.format = swapchain_format_;
    scci.sampleCount = 1;
    scci.width = kCinemaWidth;
    scci.height = kCinemaHeight;
    scci.faceCount = 1;
    scci.arraySize = 1;
    scci.mipCount = 1;
    const XrResult r = pfn_create_swapchain_(session_, &scci, &cinema_sc_);
    if (XR_FAILED(r) || cinema_sc_ == XR_NULL_HANDLE) {
        Log::Line("[cinema] Failed to create 16:9 cinema swapchain (res=%d); falling back to eye swapchain", static_cast<int>(r));
        cinema_sc_ = XR_NULL_HANDLE;
        cinema_failed_ = true;
        return false;
    }
    uint32_t img_count = 0;
    pfn_enum_sc_images_(cinema_sc_, 0, &img_count, nullptr);
    cinema_images_.assign(img_count, {XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR});
    pfn_enum_sc_images_(cinema_sc_, img_count, &img_count,
                        reinterpret_cast<XrSwapchainImageBaseHeader*>(cinema_images_.data()));
    cinema_rtvs_.assign(img_count, nullptr);
    D3D11_RENDER_TARGET_VIEW_DESC rtvd{};
    rtvd.Format = static_cast<DXGI_FORMAT>(swapchain_format_);
    rtvd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    for (uint32_t i = 0; i < img_count && i < cinema_images_.size(); ++i) {
        device_->CreateRenderTargetView(cinema_images_[i].texture, &rtvd, &cinema_rtvs_[i]);
    }
    Log::Line("[cinema] Created 16:9 cinema swapchain %ux%u (%u images)", kCinemaWidth, kCinemaHeight, img_count);
    return true;
}

// Draws the mono backbuffer fitted (aspect preserved, never stretched) into the 16:9 cinema
// image, centred, with black bars.
bool OpenXrD3D11::BlitCinemaLetterbox(ID3D11Texture2D* backbuffer, ID3D11RenderTargetView* dst_rtv) {
    if (!dst_rtv || !backbuffer || !context_ || !blit_vs_ || !blit_ps_) return false;
    if (!EnsureStagingCopy(backbuffer)) return false;
    context_->CopyResource(copy_tex_, backbuffer);

    const float dw = static_cast<float>(kCinemaWidth);
    const float dh = static_cast<float>(kCinemaHeight);
    const float src_aspect = (copy_w_ > 0 && copy_h_ > 0)
        ? static_cast<float>(copy_w_) / static_cast<float>(copy_h_) : (16.0f / 9.0f);
    // Tall VR-sized backbuffer (e.g. 2688x2880): the game renders it aspect-correct with a wider
    // vertical FOV, so the centre 16:9 band is the normal 16:9 picture.
    const bool crop = cinema_crop_16x9_ && src_aspect < (16.0f / 9.0f) - 0.01f;
    const float crop_frac = crop ? src_aspect / (16.0f / 9.0f) : 1.0f;
    if (crop) {
        // cropped source is 16:9 -> fills the cinema image (vw/vh set below)
    }
    float vw = dw, vh = dh;
    if (crop) {
        vw = dw; vh = dh;              // centre 16:9 band fills the cinema image
    } else if (src_aspect > dw / dh) {
        vh = dw / src_aspect;          // wider than 16:9 -> bars top/bottom
    } else {
        vw = dh * src_aspect;          // taller than 16:9 -> bars left/right
    }
    const float vx = crop ? 0.0f : 0.5f * (dw - vw);
    const float vy = crop ? 0.0f : 0.5f * (dh - vh);

    // Save state
    ID3D11RenderTargetView* p_rtv = nullptr;
    ID3D11DepthStencilView* p_dsv = nullptr;
    context_->OMGetRenderTargets(1, &p_rtv, &p_dsv);
    UINT pvc = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    D3D11_VIEWPORT pvp[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
    context_->RSGetViewports(&pvc, pvp);
    ID3D11VertexShader* p_vs = nullptr;
    ID3D11PixelShader* p_ps = nullptr;
    ID3D11GeometryShader* p_gs = nullptr;
    context_->VSGetShader(&p_vs, nullptr, nullptr);
    context_->PSGetShader(&p_ps, nullptr, nullptr);
    context_->GSGetShader(&p_gs, nullptr, nullptr);
    ID3D11ShaderResourceView* p_srv = nullptr;
    ID3D11SamplerState* p_samp = nullptr;
    ID3D11Buffer* p_cb = nullptr;
    context_->PSGetShaderResources(0, 1, &p_srv);
    context_->PSGetSamplers(0, 1, &p_samp);
    context_->PSGetConstantBuffers(0, 1, &p_cb);
    ID3D11RasterizerState* p_rs = nullptr;
    ID3D11DepthStencilState* p_dss = nullptr;
    UINT p_sten = 0;
    context_->RSGetState(&p_rs);
    context_->OMGetDepthStencilState(&p_dss, &p_sten);
    ID3D11BlendState* p_bs = nullptr;
    float p_bf[4]{};
    UINT p_mask = 0;
    context_->OMGetBlendState(&p_bs, p_bf, &p_mask);
    ID3D11InputLayout* p_il = nullptr;
    context_->IAGetInputLayout(&p_il);
    D3D11_PRIMITIVE_TOPOLOGY p_topo = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    context_->IAGetPrimitiveTopology(&p_topo);

    const float black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    context_->ClearRenderTargetView(dst_rtv, black);
    context_->OMSetRenderTargets(1, &dst_rtv, nullptr);
    D3D11_VIEWPORT vp{vx, vy, vw, vh, 0.0f, 1.0f};
    context_->RSSetViewports(1, &vp);
    context_->RSSetState(blit_rs_);
    context_->OMSetDepthStencilState(blit_dss_, 0);
    const float bf[4] = {0, 0, 0, 0};
    context_->OMSetBlendState(blit_bs_, bf, 0xFFFFFFFFu);
    context_->IASetInputLayout(nullptr);
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->VSSetShader(blit_vs_, nullptr, 0);
    context_->GSSetShader(nullptr, nullptr, 0);
    context_->HSSetShader(nullptr, nullptr, 0);
    context_->DSSetShader(nullptr, nullptr, 0);
    struct P { float tx, ty, sh, fx, vg, ha, sx, sy, ox, oy, q0, q1; } params{
        1.0f / static_cast<float>(copy_w_ ? copy_w_ : 1), 1.0f / static_cast<float>(copy_h_ ? copy_h_ : 1),
        0.0f, 0.0f, 0.0f, 0.0f,
        crop ? 1.0f : 0.0f, crop ? crop_frac : 0.0f, 0.0f, crop ? 0.5f * (1.0f - crop_frac) : 0.0f, 0.0f, 0.0f};
    context_->UpdateSubresource(blit_cb_, 0, nullptr, &params, 0, 0);
    context_->PSSetShader(blit_ps_, nullptr, 0);
    context_->PSSetConstantBuffers(0, 1, &blit_cb_);
    context_->PSSetShaderResources(0, 1, &copy_srv_);
    context_->PSSetSamplers(0, 1, &blit_sampler_);
    context_->Draw(3, 0);
    ID3D11ShaderResourceView* ns = nullptr;
    context_->PSSetShaderResources(0, 1, &ns);

    // Restore state
    context_->OMSetRenderTargets(1, &p_rtv, p_dsv);
    context_->RSSetViewports(pvc, pvp);
    context_->RSSetState(p_rs);
    context_->OMSetDepthStencilState(p_dss, p_sten);
    context_->OMSetBlendState(p_bs, p_bf, p_mask);
    context_->IASetInputLayout(p_il);
    context_->IASetPrimitiveTopology(p_topo);
    context_->VSSetShader(p_vs, nullptr, 0);
    context_->PSSetShader(p_ps, nullptr, 0);
    context_->GSSetShader(p_gs, nullptr, 0);
    context_->PSSetConstantBuffers(0, 1, &p_cb);
    context_->PSSetShaderResources(0, 1, &p_srv);
    context_->PSSetSamplers(0, 1, &p_samp);
    SafeRelease(p_rtv); SafeRelease(p_dsv); SafeRelease(p_vs); SafeRelease(p_ps); SafeRelease(p_gs);
    SafeRelease(p_srv); SafeRelease(p_samp); SafeRelease(p_cb); SafeRelease(p_rs);
    SafeRelease(p_dss); SafeRelease(p_bs); SafeRelease(p_il);
    return true;
}

bool OpenXrD3D11::SubmitEyeAndEndFrame(ID3D11Texture2D* backbuffer,
                                       int eye_index,
                                       const EyePoseState& rendered_eye,
                                       bool use_cinema_quad,
                                       bool fxaa_enabled,
                                       float sharpen_strength,
                                       const uint32_t* overlay_rgba,
                                       uint32_t overlay_w,
                                       uint32_t overlay_h,
                                       const XrPosef* overlay_pose,
                                       float vignette_strength,
                                       const HudQuadLayerParams* hud_layer,
                                       const HandsRenderParams* hands_params) {
    EyePoseState dummy{};
    return SubmitFrameInternal(backbuffer, false, eye_index, rendered_eye, dummy,
                               use_cinema_quad, fxaa_enabled, sharpen_strength,
                               overlay_rgba, overlay_w, overlay_h, overlay_pose,
                               vignette_strength, hud_layer, hands_params);
}

bool OpenXrD3D11::SubmitDualEyesAndEndFrame(ID3D11Texture2D* right_backbuffer,
                                            const EyePoseState& left_pose,
                                            const EyePoseState& right_pose,
                                            bool fxaa_enabled,
                                            float sharpen_strength,
                                            const uint32_t* overlay_rgba,
                                            uint32_t overlay_w,
                                            uint32_t overlay_h,
                                            const XrPosef* overlay_pose,
                                            float vignette_strength,
                                            const HudQuadLayerParams* hud_layer,
                                            const HandsRenderParams* hands_params) {
    if (!left_eye_srv_) {
        // Fallback to AFR if left-eye capture texture isn't ready
        return SubmitFrameInternal(right_backbuffer, false, 1, right_pose, right_pose,
                                   false, fxaa_enabled, sharpen_strength,
                                   overlay_rgba, overlay_w, overlay_h, overlay_pose,
                                   vignette_strength, hud_layer, hands_params);
    }
    return SubmitFrameInternal(right_backbuffer, true, 1, left_pose, right_pose,
                               false, fxaa_enabled, sharpen_strength,
                               overlay_rgba, overlay_w, overlay_h, overlay_pose,
                               vignette_strength, hud_layer, hands_params);
}

bool OpenXrD3D11::SubmitFrameInternal(ID3D11Texture2D* backbuffer,
                                      bool dual_eye,
                                      int eye_index,
                                      const EyePoseState& left_or_single_pose,
                                      const EyePoseState& right_pose,
                                      bool use_cinema_quad,
                                      bool fxaa_enabled,
                                      float sharpen_strength,
                                      const uint32_t* overlay_rgba,
                                      uint32_t overlay_w,
                                      uint32_t overlay_h,
                                      const XrPosef* overlay_pose,
                                      float vignette_strength,
                                      const HudQuadLayerParams* hud_layer,
                                      const HandsRenderParams* hands_params) {
    if (stopped_ || !initialized_ || !session_running_ || !backbuffer) return false;
    if (device_ && FAILED(device_->GetDeviceRemovedReason())) {
        StopForShutdown("D3D11 device removed");
        return false;
    }
    ++frame_serial_;
    PumpRetiredResources();
    eye_index = (eye_index == 1) ? 1 : 0;

    EnsurePerfQueries();
    const bool cur_q_active = perf_queries_ready_ && perf_q_[perf_q_cur_].active;

    XrFrameWaitInfo fwi{XR_TYPE_FRAME_WAIT_INFO};
    XrFrameState fs{XR_TYPE_FRAME_STATE};
    LARGE_INTEGER qpf{}, qt0{}, qt1{}, qt2{};
    QueryPerformanceFrequency(&qpf);
    QueryPerformanceCounter(&qt0);
    const XrResult wait_res = pfn_wait_frame_(session_, &fwi, &fs);
    QueryPerformanceCounter(&qt1);
    if (XR_FAILED(wait_res)) {
        if (IsLostXrResult(wait_res)) {
            Log::Line("[openxr] xrWaitFrame failed (res=%d) - session lost; tearing down and retrying later",
                      static_cast<int>(wait_res));
            TearDownXr(wait_res == XR_ERROR_INSTANCE_LOST, true);
            next_retry_tick_ = GetTickCount64() + kXrRetryIntervalMs;
        }
        return false;
    }

    XrFrameBeginInfo fbi{XR_TYPE_FRAME_BEGIN_INFO};
    const XrResult begin_res = pfn_begin_frame_(session_, &fbi);
    if (XR_FAILED(begin_res)) {
        if (IsLostXrResult(begin_res)) {
            Log::Line("[openxr] xrBeginFrame failed (res=%d) - session lost; tearing down and retrying later",
                      static_cast<int>(begin_res));
            TearDownXr(begin_res == XR_ERROR_INSTANCE_LOST, true);
            next_retry_tick_ = GetTickCount64() + kXrRetryIntervalMs;
        }
        return false;
    }

    // Sync Quest 3 Touch controller actions & haptics
    SyncActions(fs.predictedDisplayTime);

    // Locate fresh views for the NEXT frame (and fallback if rendered pose isn't valid yet).
    XrViewLocateInfo vli{XR_TYPE_VIEW_LOCATE_INFO};
    vli.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    vli.displayTime = fs.predictedDisplayTime;
    vli.space = local_space_;
    XrViewState vs{XR_TYPE_VIEW_STATE};
    XrView xr_views[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
    uint32_t out_count = 0;
    if (XR_SUCCEEDED(pfn_locate_views_(session_, &vli, &vs, 2, &out_count, xr_views)) && out_count >= 2) {
        const bool pose_ok = (vs.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT) != 0;
        for (int i = 0; i < 2; ++i) {
            latest_views_[i].pose = xr_views[i].pose;
            latest_views_[i].fov = xr_views[i].fov;
            latest_views_[i].valid = pose_ok;
        }
    }

    const XrCompositionLayerBaseHeader* layers[3]{};
    XrCompositionLayerQuad hud_quad_layer{XR_TYPE_COMPOSITION_LAYER_QUAD};
    uint32_t layer_count = 0;

    XrCompositionLayerProjection proj_layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    XrCompositionLayerProjectionView proj_views[2] = {
        {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW},
        {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW},
    };
    XrCompositionLayerQuad quad_layer{XR_TYPE_COMPOSITION_LAYER_QUAD};
    XrCompositionLayerQuad menu_layer{XR_TYPE_COMPOSITION_LAYER_QUAD};

    if (cur_q_active) {
        context_->End(perf_q_[perf_q_cur_].ts_blit_start);
    }

    if (fs.shouldRender) {
        if (use_cinema_quad) {
            // Cinema: dedicated 16:9 swapchain, mono backbuffer fitted (never stretched).
            const bool have_cinema = EnsureCinemaSwapchain();
            XrSwapchain target_sc = have_cinema ? cinema_sc_ : eyes_[0].handle;
            uint32_t img_idx = 0;
            XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
            const bool acquired = XR_SUCCEEDED(pfn_acquire_sc_image_(target_sc, &ai, &img_idx));
            bool waited = false, drew = false, released = false;
            if (acquired) {
                XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
                wi.timeout = XR_INFINITE_DURATION;
                waited = XR_SUCCEEDED(pfn_wait_sc_image_(target_sc, &wi));
                if (waited) {
                    if (have_cinema) {
                        if (img_idx < cinema_rtvs_.size() && cinema_rtvs_[img_idx]) {
                            drew = BlitCinemaLetterbox(backbuffer, cinema_rtvs_[img_idx]);
                        }
                    } else if (img_idx < eyes_[0].rtvs.size() && eyes_[0].rtvs[img_idx]) {
                        const float menu_sharpen = (sharpen_strength > 0.25f) ? 0.25f : sharpen_strength;
                        drew = BlitTextureToRtv(backbuffer, eyes_[0].rtvs[img_idx], rec_width_, rec_height_, false, menu_sharpen);
                    }
                }
                XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
                released = XR_SUCCEEDED(pfn_release_sc_image_(target_sc, &ri));
            }
            if (acquired && waited && drew && released) {
                const uint32_t img_w = have_cinema ? kCinemaWidth : rec_width_;
                const uint32_t img_h = have_cinema ? kCinemaHeight : rec_height_;
                const float aspect = have_cinema
                    ? (16.0f / 9.0f)
                    : ((copy_h_ > 0) ? (static_cast<float>(copy_w_) / static_cast<float>(copy_h_)) : (16.0f / 9.0f));
                quad_layer.space = local_space_;
                quad_layer.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
                quad_layer.subImage.swapchain = target_sc;
                quad_layer.subImage.imageRect.offset = {0, 0};
                quad_layer.subImage.imageRect.extent = {
                    static_cast<int32_t>(img_w),
                    static_cast<int32_t>(img_h),
                };
                quad_layer.subImage.imageArrayIndex = 0;
                quad_layer.pose.orientation = {0.0f, 0.0f, 0.0f, 1.0f};
                quad_layer.pose.position = {0.0f, 0.0f, -2.0f};
                float qw = 2.4f;
                float qh = qw / aspect;
                if (qh > 1.80f) {
                    qh = 1.80f;
                    qw = qh * aspect;
                }
                quad_layer.size.width = qw;
                quad_layer.size.height = qh;
                layers[layer_count++] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&quad_layer);
            }
        } else if (dual_eye && left_eye_srv_) {
            // Same-frame dual-eye stereo: blit Left from persistent capture texture, Right from backbuffer
            bool eye_ok[2] = {false, false};
            for (int e = 0; e < 2; ++e) {
                uint32_t img_idx = 0;
                XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
                const bool acquired = XR_SUCCEEDED(pfn_acquire_sc_image_(eyes_[e].handle, &ai, &img_idx));
                bool waited = false, released = false;
                if (acquired) {
                    XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
                    wi.timeout = XR_INFINITE_DURATION;
                    waited = XR_SUCCEEDED(pfn_wait_sc_image_(eyes_[e].handle, &wi));
                    if (waited && img_idx < eyes_[e].rtvs.size() && eyes_[e].rtvs[img_idx]) {
                        const EyePoseState& ep_now = ((e == 0) ? left_or_single_pose : right_pose).valid
                                                   ? ((e == 0) ? left_or_single_pose : right_pose)
                                                   : latest_views_[e];
                        if (e == 0) {
                            BlitSrvToRtv(left_eye_srv_, left_eye_w_, left_eye_h_,
                                         eyes_[0].rtvs[img_idx], rec_width_, rec_height_,
                                         fxaa_enabled, sharpen_strength, vignette_strength, false);
                        } else {
                            BlitTextureToRtv(backbuffer, eyes_[1].rtvs[img_idx], rec_width_, rec_height_,
                                             fxaa_enabled, sharpen_strength, vignette_strength);
                        }
                        if (hands_params && (hands_params->visible || hands_params->arms_visible) && EnsureHandsRenderer()) {
                            hands_renderer_.RenderToEye(eyes_[e].rtvs[img_idx], rec_width_, rec_height_,
                                                        ep_now.pose, ep_now.fov, *hands_params);
                        }
                    }
                    XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
                    released = XR_SUCCEEDED(pfn_release_sc_image_(eyes_[e].handle, &ri));
                }
                eye_ok[e] = acquired && waited && released;
                if (eye_ok[e]) {
                    eyes_[e].has_submitted_once = true;
                    const EyePoseState& ep = (e == 0) ? left_or_single_pose : right_pose;
                    eyes_[e].submitted_pose = ep.valid ? ep : latest_views_[e];
                }
            }

            if (eye_ok[0] && eye_ok[1] && eyes_[0].has_submitted_once && eyes_[1].has_submitted_once && latest_views_[0].valid) {
                for (int e = 0; e < 2; ++e) {
                    const EyePoseState& ep = eyes_[e].submitted_pose.valid ? eyes_[e].submitted_pose : latest_views_[e];
                    proj_views[e].pose = ep.pose;
                    proj_views[e].fov = ep.fov;
                    proj_views[e].subImage.swapchain = eyes_[e].handle;
                    proj_views[e].subImage.imageRect.offset = {0, 0};
                    proj_views[e].subImage.imageRect.extent = {
                        static_cast<int32_t>(rec_width_),
                        static_cast<int32_t>(rec_height_),
                    };
                    proj_views[e].subImage.imageArrayIndex = 0;
                }
                proj_layer.space = local_space_;
                proj_layer.viewCount = 2;
                proj_layer.views = proj_views;
                layers[layer_count++] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&proj_layer);
            }
        } else {
            // AFR fallback: one eye updated per game frame
            static int s_afr_diag_count = 0;
            if (s_afr_diag_count < 3 && backbuffer && device_ && context_) {
                D3D11_TEXTURE2D_DESC bbd{};
                backbuffer->GetDesc(&bbd);
                uint8_t px[4] = {0, 0, 0, 0};
                bool read_ok = false;
                if (bbd.Width >= 2 && bbd.Height >= 2 && bbd.SampleDesc.Count == 1) {
                    D3D11_TEXTURE2D_DESC sd{};
                    sd.Width = 1;
                    sd.Height = 1;
                    sd.MipLevels = 1;
                    sd.ArraySize = 1;
                    sd.Format = bbd.Format;
                    sd.SampleDesc.Count = 1;
                    sd.Usage = D3D11_USAGE_STAGING;
                    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                    ID3D11Texture2D* stg = nullptr;
                    if (SUCCEEDED(device_->CreateTexture2D(&sd, nullptr, &stg)) && stg) {
                        D3D11_BOX box{bbd.Width / 2, bbd.Height / 2, 0, bbd.Width / 2 + 1, bbd.Height / 2 + 1, 1};
                        context_->CopySubresourceRegion(stg, 0, 0, 0, 0, backbuffer, 0, &box);
                        D3D11_MAPPED_SUBRESOURCE mapped{};
                        if (SUCCEEDED(context_->Map(stg, 0, D3D11_MAP_READ, 0, &mapped)) && mapped.pData) {
                            std::memcpy(px, mapped.pData, 4);
                            context_->Unmap(stg, 0);
                            read_ok = true;
                        }
                        stg->Release();
                    }
                }
                Log::Line("[afr-diag] frame#%d eye=%d bb=%ux%u fmt=%d samples=%u centerRGBA=(%u,%u,%u,%u) read=%d",
                          s_afr_diag_count, eye_index, bbd.Width, bbd.Height,
                          static_cast<int>(bbd.Format), bbd.SampleDesc.Count,
                          px[0], px[1], px[2], px[3], read_ok ? 1 : 0);
                ++s_afr_diag_count;
            }
            const int eyes_to_update[2] = {eye_index, 1 - eye_index};
            const int update_count = eyes_[1 - eye_index].has_submitted_once ? 1 : 2;
            bool afr_ok = true;

            for (int u = 0; u < update_count; ++u) {
                const int e = eyes_to_update[u];
                uint32_t img_idx = 0;
                XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
                const bool acquired = XR_SUCCEEDED(pfn_acquire_sc_image_(eyes_[e].handle, &ai, &img_idx));
                bool waited = false, released = false;
                if (acquired) {
                    XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
                    wi.timeout = XR_INFINITE_DURATION;
                    waited = XR_SUCCEEDED(pfn_wait_sc_image_(eyes_[e].handle, &wi));
                    if (waited && img_idx < eyes_[e].rtvs.size() && eyes_[e].rtvs[img_idx]) {
                        const EyePoseState& ep_now = (e == eye_index && left_or_single_pose.valid)
                                                   ? left_or_single_pose : latest_views_[e];
                        BlitTextureToRtv(backbuffer, eyes_[e].rtvs[img_idx], rec_width_, rec_height_,
                                         fxaa_enabled, sharpen_strength, vignette_strength);
                        if (hands_params && (hands_params->visible || hands_params->arms_visible) && EnsureHandsRenderer()) {
                            hands_renderer_.RenderToEye(eyes_[e].rtvs[img_idx], rec_width_, rec_height_,
                                                        ep_now.pose, ep_now.fov, *hands_params);
                        }
                    }
                    XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
                    released = XR_SUCCEEDED(pfn_release_sc_image_(eyes_[e].handle, &ri));
                }
                if (acquired && waited && released) {
                    eyes_[e].has_submitted_once = true;
                    eyes_[e].submitted_pose = (e == eye_index && left_or_single_pose.valid)
                                            ? left_or_single_pose
                                            : latest_views_[e];
                } else {
                    afr_ok = false;
                }
            }

            if (afr_ok && eyes_[0].has_submitted_once && eyes_[1].has_submitted_once && latest_views_[0].valid) {
                for (int e = 0; e < 2; ++e) {
                    const EyePoseState& ep = eyes_[e].submitted_pose.valid ? eyes_[e].submitted_pose : latest_views_[e];
                    proj_views[e].pose = ep.pose;
                    proj_views[e].fov = ep.fov;
                    proj_views[e].subImage.swapchain = eyes_[e].handle;
                    proj_views[e].subImage.imageRect.offset = {0, 0};
                    proj_views[e].subImage.imageRect.extent = {
                        static_cast<int32_t>(rec_width_),
                        static_cast<int32_t>(rec_height_),
                    };
                    proj_views[e].subImage.imageArrayIndex = 0;
                }
                proj_layer.space = local_space_;
                proj_layer.viewCount = 2;
                proj_layer.views = proj_views;
                layers[layer_count++] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&proj_layer);
            }
        }

        // Optional Separated HUD Quad Layer (Dash / Floating)
        if (!use_cinema_quad && hud_layer && hud_layer->srv && hud_layer->width > 0 && hud_layer->height > 0
            && EnsureHudSwapchain(hud_layer->width, hud_layer->height)) {
            uint32_t img_idx = 0;
            XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
            const bool h_acq = XR_SUCCEEDED(pfn_acquire_sc_image_(hud_sc_, &ai, &img_idx));
            bool h_wait = false, h_drew = false, h_rel = false;
            if (h_acq) {
                XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
                wi.timeout = XR_INFINITE_DURATION;
                h_wait = XR_SUCCEEDED(pfn_wait_sc_image_(hud_sc_, &wi));
                if (h_wait && img_idx < hud_rtvs_.size() && hud_rtvs_[img_idx]) {
                    h_drew = BlitSrvToRtv(hud_layer->srv, hud_layer->width, hud_layer->height,
                                          hud_rtvs_[img_idx], hud_w_, hud_h_, false, 0.0f, 0.0f, true);
                }
                XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
                h_rel = XR_SUCCEEDED(pfn_release_sc_image_(hud_sc_, &ri));
            }
            if (h_acq && h_wait && h_drew && h_rel) {

                hud_quad_layer.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
                hud_quad_layer.space = local_space_;
                hud_quad_layer.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
                hud_quad_layer.subImage.swapchain = hud_sc_;
                hud_quad_layer.subImage.imageRect.offset = {0, 0};
                hud_quad_layer.subImage.imageRect.extent = {
                    static_cast<int32_t>(hud_w_),
                    static_cast<int32_t>(hud_h_),
                };
                hud_quad_layer.subImage.imageArrayIndex = 0;
                hud_quad_layer.pose = hud_layer->pose;
                hud_quad_layer.size.width = hud_layer->size_width_m;
                hud_quad_layer.size.height = hud_layer->size_height_m;
                layers[layer_count++] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&hud_quad_layer);
            }
        }

        // Optional In-Game VR Menu Overlay Quad Layer
        if (overlay_rgba && overlay_w > 0 && overlay_h > 0 && EnsureOverlaySwapchain(overlay_w, overlay_h)) {
            uint32_t img_idx = 0;
            XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
            const bool o_acq = XR_SUCCEEDED(pfn_acquire_sc_image_(overlay_sc_, &ai, &img_idx));
            bool o_wait = false, o_rel = false;
            if (o_acq) {
                XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
                wi.timeout = XR_INFINITE_DURATION;
                o_wait = XR_SUCCEEDED(pfn_wait_sc_image_(overlay_sc_, &wi));
                if (o_wait && img_idx < overlay_images_.size() && overlay_images_[img_idx].texture) {
                    const uint32_t* upload_ptr = overlay_rgba;
                    if (overlay_is_bgra_) {
                        const size_t n = static_cast<size_t>(overlay_w) * overlay_h;
                        for (size_t i = 0; i < n; ++i) {
                            const uint32_t px = overlay_rgba[i];
                            overlay_scratch_[i] = (px & 0xFF00FF00u)
                                                | ((px & 0x00FF0000u) >> 16)
                                                | ((px & 0x000000FFu) << 16);
                        }
                        upload_ptr = overlay_scratch_.data();
                    }
                    context_->UpdateSubresource(overlay_images_[img_idx].texture, 0, nullptr,
                                                upload_ptr, overlay_w * 4, 0);
                }
                XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
                o_rel = XR_SUCCEEDED(pfn_release_sc_image_(overlay_sc_, &ri));
            }
            if (o_acq && o_wait && o_rel) {

                menu_layer.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
                menu_layer.space = local_space_;
                menu_layer.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
                menu_layer.subImage.swapchain = overlay_sc_;
                menu_layer.subImage.imageRect.offset = {0, 0};
                menu_layer.subImage.imageRect.extent = {
                    static_cast<int32_t>(overlay_w),
                    static_cast<int32_t>(overlay_h),
                };
                menu_layer.subImage.imageArrayIndex = 0;
                if (overlay_pose) {
                    menu_layer.pose = *overlay_pose;
                } else {
                    menu_layer.pose.orientation = {0.0f, 0.0f, 0.0f, 1.0f};
                    menu_layer.pose.position = {0.0f, 0.0f, -1.45f};
                }
                menu_layer.size.width = 1.25f;
                menu_layer.size.height = 1.25f * (static_cast<float>(overlay_h) / static_cast<float>(overlay_w));
                layers[layer_count++] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&menu_layer);
            }
        }
    }

    if (cur_q_active) {
        context_->End(perf_q_[perf_q_cur_].ts_blit_end);
        context_->End(perf_q_[perf_q_cur_].disjoint);
        perf_q_[perf_q_cur_].active = false;
        perf_q_[perf_q_cur_].completed = true;
    }

    XrFrameEndInfo fei{XR_TYPE_FRAME_END_INFO};
    fei.displayTime = fs.predictedDisplayTime;
    fei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    fei.layerCount = layer_count;
    fei.layers = (layer_count > 0) ? layers : nullptr;
    const XrResult end_res = pfn_end_frame_(session_, &fei);
    if (XR_FAILED(end_res)) {
        static int end_fail_logs = 0;
        if (end_fail_logs < 10) {
            ++end_fail_logs;
            Log::Line("[openxr] xrEndFrame failed (res=%d, layers=%u)", static_cast<int>(end_res), layer_count);
        }
        if (IsLostXrResult(end_res)) {
            TearDownXr(end_res == XR_ERROR_INSTANCE_LOST, true);
            next_retry_tick_ = GetTickCount64() + kXrRetryIntervalMs;
        }
    }
    QueryPerformanceCounter(&qt2);

    // Poll oldest completed GPU timestamp query (non-blocking) and start next frame's GPU query
    double sampled_gpu_game_ms = -1.0;
    double sampled_gpu_blit_ms = -1.0;
    double sampled_gpu_eye0_ms = -1.0;
    double sampled_gpu_eye1_ms = -1.0;
    if (perf_queries_ready_) {
        const int read_idx = (perf_q_cur_ + 1) % kPerfQueryCount;
        if (perf_q_[read_idx].completed) {
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
            UINT64 t0 = 0, te0 = 0, t1 = 0, t2 = 0;
            const bool want_e0 = perf_q_[read_idx].has_eye0_end;
            if (context_->GetData(perf_q_[read_idx].disjoint, &dj, sizeof(dj), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK
                && context_->GetData(perf_q_[read_idx].ts_frame_start, &t0, sizeof(t0), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK
                && (!want_e0 || context_->GetData(perf_q_[read_idx].ts_eye0_end, &te0, sizeof(te0), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK)
                && context_->GetData(perf_q_[read_idx].ts_blit_start, &t1, sizeof(t1), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK
                && context_->GetData(perf_q_[read_idx].ts_blit_end, &t2, sizeof(t2), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK) {
                perf_q_[read_idx].completed = false;
                perf_q_[read_idx].has_eye0_end = false;
                if (!dj.Disjoint && dj.Frequency > 0 && t1 >= t0 && t2 >= t1) {
                    const double inv_freq_ms = 1000.0 / static_cast<double>(dj.Frequency);
                    sampled_gpu_game_ms = static_cast<double>(t1 - t0) * inv_freq_ms;
                    sampled_gpu_blit_ms = static_cast<double>(t2 - t1) * inv_freq_ms;
                    if (want_e0 && te0 >= t0 && t1 >= te0) {
                        sampled_gpu_eye0_ms = static_cast<double>(te0 - t0) * inv_freq_ms;
                        sampled_gpu_eye1_ms = static_cast<double>(t1 - te0) * inv_freq_ms;
                    }
                }
            }
        }
        perf_q_cur_ = (perf_q_cur_ + 1) % kPerfQueryCount;
        if (!perf_q_[perf_q_cur_].active) {
            perf_q_[perf_q_cur_].completed = false;
            perf_q_[perf_q_cur_].has_eye0_end = false;
            context_->Begin(perf_q_[perf_q_cur_].disjoint);
            context_->End(perf_q_[perf_q_cur_].ts_frame_start);
            perf_q_[perf_q_cur_].active = true;
        }
    }

    {
        static double acc_wait = 0.0, acc_submit = 0.0, acc_period = 0.0, acc_cpu = 0.0;
        static double acc_gpu_game = 0.0, acc_gpu_blit = 0.0;
        static double acc_gpu_eye0 = 0.0, acc_gpu_eye1 = 0.0;
        static double acc_eye0 = 0.0, acc_eye1 = 0.0;
        static int acc_n = 0, acc_gpu_n = 0, acc_gpu_dual_n = 0, acc_dual_n = 0;
        static ULONGLONG last_perf_log = 0;
        static LARGE_INTEGER prev_present_end{};

        const double to_ms = 1000.0 / static_cast<double>(qpf.QuadPart);
        const double wait_ms = static_cast<double>(qt1.QuadPart - qt0.QuadPart) * to_ms;
        const double submit_ms = static_cast<double>(qt2.QuadPart - qt1.QuadPart) * to_ms;
        acc_wait += wait_ms;
        acc_submit += submit_ms;
        const double period_ms = static_cast<double>(fs.predictedDisplayPeriod) / 1.0e6;
        if (period_ms > 1.0 && period_ms < 50.0) {
            runtime_refresh_hz_ = 1000.0 / period_ms;
            if (!logged_runtime_hz_) {
                logged_runtime_hz_ = true;
                Log::Line("[openxr] Runtime refresh rate: %.1f Hz (frame budget: %.2f ms)",
                          runtime_refresh_hz_, period_ms);
            }
        }
        acc_period += period_ms;
        if (prev_present_end.QuadPart > 0) {
            const double frame_ms = static_cast<double>(qt0.QuadPart - prev_present_end.QuadPart) * to_ms;
            acc_cpu += frame_ms;
        }
        prev_present_end = qt2;

        if (sampled_gpu_game_ms >= 0.0) {
            last_gpu_game_ms_ = (last_gpu_game_ms_ > 0.1)
                ? (last_gpu_game_ms_ * 0.85 + sampled_gpu_game_ms * 0.15)
                : sampled_gpu_game_ms;
            acc_gpu_game += sampled_gpu_game_ms;
            acc_gpu_blit += sampled_gpu_blit_ms;
            ++acc_gpu_n;
        }
        if (sampled_gpu_eye0_ms >= 0.0 && sampled_gpu_eye1_ms >= 0.0) {
            acc_gpu_eye0 += sampled_gpu_eye0_ms;
            acc_gpu_eye1 += sampled_gpu_eye1_ms;
            ++acc_gpu_dual_n;
        }
        if (has_dual_cpu_ms_) {
            acc_eye0 += last_eye0_cpu_ms_;
            acc_eye1 += last_eye1_cpu_ms_;
            ++acc_dual_n;
            has_dual_cpu_ms_ = false;
        }
        ++acc_n;

        const ULONGLONG now_tick = GetTickCount64();
        if (last_perf_log == 0) last_perf_log = now_tick;
        if (now_tick - last_perf_log >= 2000 && acc_n > 0) {
            const char* mode_str = use_cinema_quad ? "cinema" : (dual_eye ? "dual" : "afr");
            const double fps = acc_n * 1000.0 / static_cast<double>(now_tick - last_perf_log);
            const double avg_gpu_game = (acc_gpu_n > 0) ? (acc_gpu_game / acc_gpu_n) : -1.0;
            const double avg_gpu_blit = (acc_gpu_n > 0) ? (acc_gpu_blit / acc_gpu_n) : -1.0;
            if (acc_dual_n > 0) {
                const double avg_ge0 = (acc_gpu_dual_n > 0) ? (acc_gpu_eye0 / acc_gpu_dual_n) : -1.0;
                const double avg_ge1 = (acc_gpu_dual_n > 0) ? (acc_gpu_eye1 / acc_gpu_dual_n) : -1.0;
                Log::Line("[perf] mode=%s submits=%d (%.1f/s) cpuFrame=%.2f ms (eye0=%.2f eye1=%.2f) gpuGame=%.2f ms (gpuEye0=%.2f gpuEye1=%.2f) gpuBlit=%.2f ms xrWait=%.2f ms submit=%.2f ms display=%.2f ms (%.1f Hz)",
                          mode_str, acc_n, fps, acc_cpu / acc_n,
                          acc_eye0 / acc_dual_n, acc_eye1 / acc_dual_n,
                          avg_gpu_game, avg_ge0, avg_ge1, avg_gpu_blit,
                          acc_wait / acc_n, acc_submit / acc_n,
                          acc_period / acc_n,
                          (acc_period > 0.0) ? 1000.0 * acc_n / acc_period : 0.0);
            } else {
                Log::Line("[perf] mode=%s submits=%d (%.1f/s) cpuFrame=%.2f ms gpuGame=%.2f ms gpuBlit=%.2f ms xrWait=%.2f ms submit=%.2f ms display=%.2f ms (%.1f Hz)",
                          mode_str, acc_n, fps, acc_cpu / acc_n,
                          avg_gpu_game, avg_gpu_blit,
                          acc_wait / acc_n, acc_submit / acc_n,
                          acc_period / acc_n,
                          (acc_period > 0.0) ? 1000.0 * acc_n / acc_period : 0.0);
            }
            acc_wait = acc_submit = acc_period = acc_cpu = 0.0;
            acc_gpu_game = acc_gpu_blit = acc_gpu_eye0 = acc_gpu_eye1 = acc_eye0 = acc_eye1 = 0.0;
            acc_n = acc_gpu_n = acc_gpu_dual_n = acc_dual_n = 0;
            last_perf_log = now_tick;
        }
    }
    return true;
}

bool OpenXrD3D11::GetLatestViews(EyePoseState out_views[2]) const {
    if (!initialized_ || !latest_views_[0].valid || !latest_views_[1].valid) return false;
    out_views[0] = latest_views_[0];
    out_views[1] = latest_views_[1];
    return true;
}


// Releases everything owned by the OpenXR session (and optionally the instance).
// D3D11 blit pipeline and the backbuffer capture texture are kept for reuse.
void OpenXrD3D11::TearDownXr(bool destroy_instance, bool lost) {
    if (overlay_sc_ != XR_NULL_HANDLE && pfn_destroy_swapchain_) {
        pfn_destroy_swapchain_(overlay_sc_);
    }
    overlay_sc_ = XR_NULL_HANDLE;
    overlay_images_.clear();
    overlay_w_ = 0;
    for (auto* rtv : hud_rtvs_) SafeRelease(rtv);
    hud_rtvs_.clear();
    if (hud_sc_ != XR_NULL_HANDLE && pfn_destroy_swapchain_) {
        pfn_destroy_swapchain_(hud_sc_);
    }
    hud_sc_ = XR_NULL_HANDLE;
    hud_images_.clear();
    hud_w_ = hud_h_ = 0;
    overlay_h_ = 0;

    for (auto* rtv : cinema_rtvs_) SafeRelease(rtv);
    cinema_rtvs_.clear();
    cinema_images_.clear();
    if (cinema_sc_ != XR_NULL_HANDLE && pfn_destroy_swapchain_) {
        pfn_destroy_swapchain_(cinema_sc_);
    }
    cinema_sc_ = XR_NULL_HANDLE;
    cinema_failed_ = false;

    for (int e = 0; e < 2; ++e) {
        for (auto*& rtv : eyes_[e].rtvs) SafeRelease(rtv);
        eyes_[e].rtvs.clear();
        eyes_[e].images.clear();
        if (eyes_[e].handle != XR_NULL_HANDLE && pfn_destroy_swapchain_) {
            pfn_destroy_swapchain_(eyes_[e].handle);
        }
        eyes_[e].handle = XR_NULL_HANDLE;
        eyes_[e].has_submitted_once = false;
        eyes_[e].submitted_pose = EyePoseState{};
    }
    // Spaces and actions are children of the session / action set.
    if (left_hand_space_ != XR_NULL_HANDLE && pfn_destroy_space_) pfn_destroy_space_(left_hand_space_);
    left_hand_space_ = XR_NULL_HANDLE;
    if (right_hand_space_ != XR_NULL_HANDLE && pfn_destroy_space_) pfn_destroy_space_(right_hand_space_);
    right_hand_space_ = XR_NULL_HANDLE;
    if (action_set_ != XR_NULL_HANDLE && pfn_destroy_action_set_) pfn_destroy_action_set_(action_set_);
    action_set_ = XR_NULL_HANDLE;
    if (local_space_ != XR_NULL_HANDLE && pfn_destroy_space_) pfn_destroy_space_(local_space_);
    local_space_ = XR_NULL_HANDLE;
    if (session_ != XR_NULL_HANDLE && pfn_destroy_session_) pfn_destroy_session_(session_);
    session_ = XR_NULL_HANDLE;

    if (destroy_instance && instance_ != XR_NULL_HANDLE && pfn_destroy_instance_) {
        pfn_destroy_instance_(instance_);
        instance_ = XR_NULL_HANDLE;
        procs_loaded_ = false;
    }
    system_id_ = XR_NULL_SYSTEM_ID;

    initialized_ = false;
    session_running_ = false;
    actions_ready_ = false;
    session_state_ = XR_SESSION_STATE_UNKNOWN;
    focus_just_entered_ = false;
    latest_views_[0] = EyePoseState{};
    latest_views_[1] = EyePoseState{};
    {
        std::lock_guard<std::mutex> lk(ctrl_mutex_);
        ctrl_state_ = XrControllerState{};
    }
    haptic_left_amp_.store(0.0f);
    haptic_right_amp_.store(0.0f);
    prev_haptic_left_on_ = false;
    prev_haptic_right_on_ = false;
    if (lost) session_lost_flag_ = true;
}

void OpenXrD3D11::Shutdown() {
    PumpRetiredResources(true);
    ReleasePerfQueries();
    SafeRelease(left_eye_srv_);
    SafeRelease(left_eye_tex_);
    left_eye_w_ = 0;
    left_eye_h_ = 0;
    left_eye_fmt_ = DXGI_FORMAT_UNKNOWN;
    SafeRelease(copy_srv_);
    SafeRelease(copy_tex_);
    copy_w_ = 0;
    copy_h_ = 0;
    copy_fmt_ = DXGI_FORMAT_UNKNOWN;
    SafeRelease(blit_vs_);
    SafeRelease(blit_ps_);
    SafeRelease(blit_sampler_);
    SafeRelease(blit_point_sampler_);
    SafeRelease(blit_rs_);
    SafeRelease(blit_dss_);
    SafeRelease(blit_bs_);
    SafeRelease(blit_cb_);
    hands_renderer_.Shutdown();
    hands_init_attempted_ = false;

    TearDownXr(true, false);
    next_retry_tick_ = 0;
}
}  // namespace tt3_vr
