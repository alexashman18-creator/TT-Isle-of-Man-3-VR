// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors

#include "vr/vr_hands.h"

#include <windows.h>
#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "logging.h"
#include "vr/vr_math.h"

namespace tt3_vr {

namespace {

using D3DCompileFn = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*,
                                      ID3DInclude*, LPCSTR, LPCSTR, UINT, UINT,
                                      ID3DBlob**, ID3DBlob**);

struct HandVertex {
    float pos[3];
    float norm[3];
    float col[3];
};

struct alignas(16) HandCB {
    float mvp[16];    // column-major (C++ Mat4Transpose -> HLSL default column_major, mul(mvp, v))
    float model[16];  // upper 3x3 used for normal transform
    float light_dir[4];
};

const char* kHandShaderSrc = R"(
cbuffer HandCB : register(b0) {
    float4x4 mvp;
    float4x4 model;
    float4 lightDir;
};

struct VSIn {
    float3 pos  : POSITION;
    float3 norm : NORMAL;
    float3 col  : COLOR;
};

struct PSIn {
    float4 pos  : SV_POSITION;
    float3 norm : NORMAL;
    float3 col  : COLOR;
};

PSIn VSMain(VSIn i) {
    PSIn o;
    o.pos = mul(mvp, float4(i.pos, 1.0));
    o.norm = normalize(mul(model, float4(i.norm, 0.0)).xyz);
    o.col = i.col;
    return o;
}

float4 PSMain(PSIn i) : SV_TARGET {
    float3 n = normalize(i.norm);
    float3 l = normalize(lightDir.xyz);
    float ndl = saturate(dot(n, l));
    float hemi = 0.5 + 0.5 * n.y;
    float3 ambient = lerp(float3(0.14, 0.14, 0.17), float3(0.32, 0.34, 0.38), hemi);
    float3 lit = i.col * (ambient + ndl * 0.85);
    // Subtle leather specular sheen
    float3 h = normalize(l + float3(0.0, 0.3, 0.95));
    float spec = pow(saturate(dot(n, h)), 24.0) * 0.18;
    return float4(lit + spec, 1.0);
}
)";

template <typename T>
void SafeRelease(T*& ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

void AppendBox(std::vector<HandVertex>& verts, std::vector<uint16_t>& indices,
               float cx, float cy, float cz,
               float sx, float sy, float sz,
               float rx_deg, float ry_deg, float rz_deg,
               float cr, float cg, float cb) {
    const float hx = sx * 0.5f, hy = sy * 0.5f, hz = sz * 0.5f;
    const float rx = rx_deg * 0.0174532925f;
    const float ry = ry_deg * 0.0174532925f;
    const float rz = rz_deg * 0.0174532925f;

    const float cxr = std::cos(rx), sxr = std::sin(rx);
    const float cyr = std::cos(ry), syr = std::sin(ry);
    const float czr = std::cos(rz), szr = std::sin(rz);

    auto rot = [&](float x, float y, float z, float out[3]) {
        // Rz * Ry * Rx
        float y1 = y * cxr - z * sxr;
        float z1 = y * sxr + z * cxr;
        float x1 = x;
        float x2 = x1 * cyr + z1 * syr;
        float z2 = -x1 * syr + z1 * cyr;
        float y2 = y1;
        out[0] = x2 * czr - y2 * szr;
        out[1] = x2 * szr + y2 * czr;
        out[2] = z2;
    };

    struct Face {
        float n[3];
        float v[4][3];
    };
    const Face faces[6] = {
        {{ 0,  0,  1}, {{-hx,-hy, hz}, { hx,-hy, hz}, { hx, hy, hz}, {-hx, hy, hz}}},
        {{ 0,  0, -1}, {{ hx,-hy,-hz}, {-hx,-hy,-hz}, {-hx, hy,-hz}, { hx, hy,-hz}}},
        {{ 1,  0,  0}, {{ hx,-hy, hz}, { hx,-hy,-hz}, { hx, hy,-hz}, { hx, hy, hz}}},
        {{-1,  0,  0}, {{-hx,-hy,-hz}, {-hx,-hy, hz}, {-hx, hy, hz}, {-hx, hy,-hz}}},
        {{ 0,  1,  0}, {{-hx, hy, hz}, { hx, hy, hz}, { hx, hy,-hz}, {-hx, hy,-hz}}},
        {{ 0, -1,  0}, {{-hx,-hy,-hz}, { hx,-hy,-hz}, { hx,-hy, hz}, {-hx,-hy, hz}}},
    };

    for (int f = 0; f < 6; ++f) {
        const uint16_t base = static_cast<uint16_t>(verts.size());
        float rn[3];
        rot(faces[f].n[0], faces[f].n[1], faces[f].n[2], rn);
        for (int k = 0; k < 4; ++k) {
            float rp[3];
            rot(faces[f].v[k][0], faces[f].v[k][1], faces[f].v[k][2], rp);
            HandVertex hv{};
            hv.pos[0] = rp[0] + cx;
            hv.pos[1] = rp[1] + cy;
            hv.pos[2] = rp[2] + cz;
            hv.norm[0] = rn[0];
            hv.norm[1] = rn[1];
            hv.norm[2] = rn[2];
            hv.col[0] = cr;
            hv.col[1] = cg;
            hv.col[2] = cb;
            verts.push_back(hv);
        }
        indices.push_back(base + 0);
        indices.push_back(base + 1);
        indices.push_back(base + 2);
        indices.push_back(base + 0);
        indices.push_back(base + 2);
        indices.push_back(base + 3);
    }
}

void Mat4Mul(const float a[16], const float b[16], float out[16]) {
    float r[16]{};
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 4; ++col) {
            float s = 0.0f;
            for (int k = 0; k < 4; ++k) s += a[row * 4 + k] * b[k * 4 + col];
            r[row * 4 + col] = s;
        }
    }
    std::memcpy(out, r, sizeof(r));
}

void Mat4Transpose(const float m[16], float out[16]) {
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            out[r * 4 + c] = m[c * 4 + r];
}

// Right-handed OpenXR projection matrix with D3D11 depth [0, 1] (row-major, column-vector).
void BuildXrProjectionD3D11(const XrFovf& fov, float z_near, float z_far, float out[16]) {
    const float l = std::tan(fov.angleLeft);
    const float r = std::tan(fov.angleRight);
    const float u = std::tan(fov.angleUp);
    const float d = std::tan(fov.angleDown);
    const float w = r - l;
    const float h = u - d;
    std::memset(out, 0, sizeof(float) * 16);
    if (std::fabs(w) < 1e-5f || std::fabs(h) < 1e-5f) {
        out[0] = out[5] = out[10] = out[15] = 1.0f;
        return;
    }
    out[0] = 2.0f / w;
    out[2] = (r + l) / w;
    out[5] = 2.0f / h;
    out[6] = (u + d) / h;
    out[10] = -z_far / (z_far - z_near);
    out[11] = -(z_far * z_near) / (z_far - z_near);
    out[14] = -1.0f;
}

void PoseToMat4(const XrPosef& pose, float mirror_x, float out[16]) {
    float r[9];
    QuatToMat3({pose.orientation.x, pose.orientation.y, pose.orientation.z, pose.orientation.w}, r);
    out[0]  = r[0] * mirror_x; out[1]  = r[1]; out[2]  = r[2]; out[3]  = pose.position.x;
    out[4]  = r[3] * mirror_x; out[5]  = r[4]; out[6]  = r[5]; out[7]  = pose.position.y;
    out[8]  = r[6] * mirror_x; out[9]  = r[7]; out[10] = r[8]; out[11] = pose.position.z;
    out[12] = 0.0f;            out[13] = 0.0f; out[14] = 0.0f; out[15] = 1.0f;
}

void PoseToViewMat4(const XrPosef& pose, float out[16]) {
    float r[9];
    QuatToMat3({pose.orientation.x, pose.orientation.y, pose.orientation.z, pose.orientation.w}, r);
    float world[12] = {
        r[0], r[1], r[2], pose.position.x,
        r[3], r[4], r[5], pose.position.y,
        r[6], r[7], r[8], pose.position.z,
    };
    RigidViewMatrix44(world, out);
}

}  // namespace

// Tapered tube along +Z from z0 to z1 with elliptical cross-section.
void AppendTube(std::vector<HandVertex>& verts, std::vector<uint16_t>& indices,
                float z0, float z1, float rx0, float ry0, float rx1, float ry1,
                float cr, float cg, float cb, int segments = 14) {
    const uint16_t base = static_cast<uint16_t>(verts.size());
    const float dz = z1 - z0;
    for (int i = 0; i <= segments; ++i) {
        const float t = 6.2831853f * static_cast<float>(i) / static_cast<float>(segments);
        const float c = std::cos(t), sn = std::sin(t);
        for (int e = 0; e < 2; ++e) {
            const float rx = e ? rx1 : rx0;
            const float ry = e ? ry1 : ry0;
            HandVertex v{};
            v.pos[0] = rx * c;
            v.pos[1] = ry * sn;
            v.pos[2] = e ? z1 : z0;
            float nx = c / std::max(rx, 1e-4f);
            float ny = sn / std::max(ry, 1e-4f);
            float nz = -((rx1 - rx0) * c * c + (ry1 - ry0) * sn * sn) / std::max(std::fabs(dz), 1e-4f) * 0.5f;
            const float n = std::sqrt(nx * nx + ny * ny + nz * nz);
            v.norm[0] = nx / n; v.norm[1] = ny / n; v.norm[2] = nz / n;
            v.col[0] = cr; v.col[1] = cg; v.col[2] = cb;
            verts.push_back(v);
        }
    }
    for (int i = 0; i < segments; ++i) {
        const uint16_t a0 = static_cast<uint16_t>(base + i * 2);
        const uint16_t a1 = static_cast<uint16_t>(a0 + 1);
        const uint16_t b0 = static_cast<uint16_t>(a0 + 2);
        const uint16_t b1 = static_cast<uint16_t>(a0 + 3);
        indices.push_back(a0); indices.push_back(b0); indices.push_back(a1);
        indices.push_back(a1); indices.push_back(b0); indices.push_back(b1);
    }
    for (int e = 0; e < 2; ++e) {
        const uint16_t cbase = static_cast<uint16_t>(verts.size());
        HandVertex cv{};
        cv.pos[2] = e ? z1 : z0;
        cv.norm[2] = e ? 1.0f : -1.0f;
        cv.col[0] = cr; cv.col[1] = cg; cv.col[2] = cb;
        verts.push_back(cv);
        for (int i = 0; i <= segments; ++i) {
            const float t = 6.2831853f * static_cast<float>(i) / static_cast<float>(segments);
            HandVertex v = cv;
            v.pos[0] = (e ? rx1 : rx0) * std::cos(t);
            v.pos[1] = (e ? ry1 : ry0) * std::sin(t);
            verts.push_back(v);
        }
        for (int i = 0; i < segments; ++i) {
            const uint16_t p0 = static_cast<uint16_t>(cbase + 1 + i);
            const uint16_t p1 = static_cast<uint16_t>(p0 + 1);
            if (e) { indices.push_back(cbase); indices.push_back(p0); indices.push_back(p1); }
            else { indices.push_back(cbase); indices.push_back(p1); indices.push_back(p0); }
        }
    }
}

// Model matrix whose local +Z maps to dir, origin at origin, local +Y near up_hint; columns scaled.
void BuildSegmentMatrix(const Vec3& origin, const Vec3& dir_in, const Vec3& up_hint,
                        float sx, float sy, float sz, float out[16]) {
    auto norm = [](Vec3 v) {
        const float n = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
        if (n < 1e-6f) return Vec3{0.0f, 0.0f, 1.0f};
        return Vec3{v.x / n, v.y / n, v.z / n};
    };
    auto cross = [](const Vec3& a, const Vec3& b) {
        return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    };
    auto dot = [](const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    const Vec3 z = norm(dir_in);
    Vec3 up = up_hint;
    if (std::fabs(dot(up, z)) > 0.95f) up = {0.0f, 0.0f, 1.0f};
    Vec3 x = norm(cross(up, z));
    Vec3 y = cross(z, x);
    out[0] = x.x * sx; out[1] = y.x * sy; out[2] = z.x * sz; out[3] = origin.x;
    out[4] = x.y * sx; out[5] = y.y * sy; out[6] = z.y * sz; out[7] = origin.y;
    out[8] = x.z * sx; out[9] = y.z * sy; out[10] = z.z * sz; out[11] = origin.z;
    out[12] = 0.0f; out[13] = 0.0f; out[14] = 0.0f; out[15] = 1.0f;
}

VrHandsRenderer::~VrHandsRenderer() {
    Shutdown();
}

bool VrHandsRenderer::BuildHandMesh() {
    // Procedural right-hand racing glove in grip-pose local coordinates (+X right, +Y up, -Z forward).
    std::vector<HandVertex> verts;
    std::vector<uint16_t> indices;

    // Dark matte racing leather, carbon knuckle armor, crimson cuff accent
    const float lr = 0.14f, lg = 0.15f, lb = 0.18f;
    const float cr = 0.28f, cg = 0.30f, cb = 0.34f;
    const float rr = 0.78f, rg = 0.14f, rb = 0.14f;

    // Forearm / gauntlet cuff
    AppendBox(verts, indices, 0.000f, -0.008f,  0.110f, 0.072f, 0.056f, 0.095f, -5.0f, 0.0f, 0.0f, lr, lg, lb);
    // Crimson racing cuff stripe
    AppendBox(verts, indices, 0.000f, -0.004f,  0.072f, 0.075f, 0.059f, 0.016f, -5.0f, 0.0f, 0.0f, rr, rg, rb);
    // Palm / back of hand
    AppendBox(verts, indices, 0.000f,  0.002f,  0.012f, 0.084f, 0.036f, 0.090f,  0.0f, 0.0f, 0.0f, lr, lg, lb);
    // Carbon knuckle protector bar
    AppendBox(verts, indices, 0.000f,  0.021f, -0.026f, 0.086f, 0.014f, 0.024f,  8.0f, 0.0f, 0.0f, cr, cg, cb);

    // Fingers and thumb are drawn per phalanx each frame by DrawFingers (procedural animation).

    D3D11_BUFFER_DESC vbd{};
    vbd.ByteWidth = static_cast<UINT>(verts.size() * sizeof(HandVertex));
    vbd.Usage = D3D11_USAGE_IMMUTABLE;
    vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vinit{verts.data(), 0, 0};
    if (FAILED(device_->CreateBuffer(&vbd, &vinit, &vb_))) return false;

    D3D11_BUFFER_DESC ibd{};
    ibd.ByteWidth = static_cast<UINT>(indices.size() * sizeof(uint16_t));
    ibd.Usage = D3D11_USAGE_IMMUTABLE;
    ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA iinit{indices.data(), 0, 0};
    if (FAILED(device_->CreateBuffer(&ibd, &iinit, &ib_))) return false;

    index_count_ = static_cast<uint32_t>(indices.size());
    return true;
}

bool VrHandsRenderer::BuildArmMeshes() {
    // Unit-length segments along +Z (scaled by the bone length at draw time).
    // Racing leathers: dark leather, crimson stripe band, lighter elbow/shoulder armour.
    const float lr = 0.13f, lg = 0.14f, lb = 0.17f;
    const float rr = 0.72f, rg = 0.13f, rb = 0.13f;
    const float ar = 0.24f, ag = 0.25f, ab = 0.29f;

    auto upload = [&](const std::vector<HandVertex>& v, const std::vector<uint16_t>& i, int idx) {
        D3D11_BUFFER_DESC d{};
        d.ByteWidth = static_cast<UINT>(v.size() * sizeof(HandVertex));
        d.Usage = D3D11_USAGE_IMMUTABLE;
        d.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA init{v.data(), 0, 0};
        if (FAILED(device_->CreateBuffer(&d, &init, &arm_vb_[idx]))) return false;
        d.ByteWidth = static_cast<UINT>(i.size() * sizeof(uint16_t));
        d.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA iinit{i.data(), 0, 0};
        if (FAILED(device_->CreateBuffer(&d, &iinit, &arm_ib_[idx]))) return false;
        arm_index_count_[idx] = static_cast<uint32_t>(i.size());
        return true;
    };

    {
        // Forearm: from the wrist (z=0, just behind the glove cuff) to the elbow (z=1)
        std::vector<HandVertex> v;
        std::vector<uint16_t> i;
        AppendTube(v, i, 0.00f, 0.42f, 0.034f, 0.030f, 0.041f, 0.036f, lr, lg, lb);
        AppendTube(v, i, 0.42f, 0.50f, 0.0415f, 0.0365f, 0.0425f, 0.0375f, rr, rg, rb);
        AppendTube(v, i, 0.50f, 0.86f, 0.0425f, 0.0375f, 0.048f, 0.043f, lr, lg, lb);
        AppendTube(v, i, 0.86f, 1.06f, 0.050f, 0.046f, 0.046f, 0.043f, ar, ag, ab);
        if (!upload(v, i, 0)) return false;
    }
    {
        // Upper arm: from the elbow (z=0) to the shoulder (z=1)
        std::vector<HandVertex> v;
        std::vector<uint16_t> i;
        AppendTube(v, i, -0.02f, 0.55f, 0.047f, 0.044f, 0.054f, 0.050f, lr, lg, lb);
        AppendTube(v, i, 0.55f, 0.62f, 0.0545f, 0.0505f, 0.0555f, 0.0515f, rr, rg, rb);
        AppendTube(v, i, 0.62f, 0.92f, 0.0555f, 0.0515f, 0.062f, 0.058f, lr, lg, lb);
        AppendTube(v, i, 0.86f, 1.08f, 0.066f, 0.062f, 0.052f, 0.050f, ar, ag, ab);
        if (!upload(v, i, 1)) return false;
    }
    return true;
}

void VrHandsRenderer::DrawMesh(ID3D11Buffer* vb, ID3D11Buffer* ib, uint32_t count, const float model[16], const float vp[16]) {
    float mvp[16]{};
    Mat4Mul(vp, model, mvp);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (SUCCEEDED(context_->Map(cb_, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        auto* cb = reinterpret_cast<HandCB*>(mapped.pData);
        Mat4Transpose(mvp, cb->mvp);
        Mat4Transpose(model, cb->model);
        cb->light_dir[0] = 0.25f;
        cb->light_dir[1] = 0.85f;
        cb->light_dir[2] = 0.45f;
        cb->light_dir[3] = 0.0f;
        context_->Unmap(cb_, 0);
    }
    const UINT stride = sizeof(HandVertex), offset = 0;
    context_->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
    context_->IASetIndexBuffer(ib, DXGI_FORMAT_R16_UINT, 0);
    context_->DrawIndexed(count, 0, 0);
}

bool VrHandsRenderer::Initialize(ID3D11Device* device, ID3D11DeviceContext* context) {
    if (ready_) return true;
    if (!device || !context) return false;
    device_ = device;
    context_ = context;

    HMODULE compiler = LoadLibraryA("d3dcompiler_47.dll");
    if (!compiler) compiler = LoadLibraryA("d3dcompiler_43.dll");
    if (!compiler) {
        Log::Line("[hands] d3dcompiler_47.dll not found — visible hands disabled");
        return false;
    }
    auto compile_fn = reinterpret_cast<D3DCompileFn>(GetProcAddress(compiler, "D3DCompile"));
    if (!compile_fn) {
        Log::Line("[hands] D3DCompile missing — visible hands disabled");
        return false;
    }

    ID3DBlob* vs_blob = nullptr;
    ID3DBlob* ps_blob = nullptr;
    ID3DBlob* err_blob = nullptr;
    HRESULT hr = compile_fn(kHandShaderSrc, std::strlen(kHandShaderSrc), "tt3_hands.hlsl",
                            nullptr, nullptr, "VSMain", "vs_5_0", 0, 0, &vs_blob, &err_blob);
    if (FAILED(hr) || !vs_blob) {
        Log::Line("[hands] VS compile failed (hr=0x%08lx): %s", static_cast<unsigned long>(hr),
                  err_blob ? static_cast<const char*>(err_blob->GetBufferPointer()) : "unknown");
        SafeRelease(err_blob);
        return false;
    }
    SafeRelease(err_blob);

    hr = compile_fn(kHandShaderSrc, std::strlen(kHandShaderSrc), "tt3_hands.hlsl",
                    nullptr, nullptr, "PSMain", "ps_5_0", 0, 0, &ps_blob, &err_blob);
    if (FAILED(hr) || !ps_blob) {
        Log::Line("[hands] PS compile failed (hr=0x%08lx)", static_cast<unsigned long>(hr));
        SafeRelease(vs_blob);
        SafeRelease(err_blob);
        return false;
    }
    SafeRelease(err_blob);

    if (FAILED(device_->CreateVertexShader(vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), nullptr, &vs_))
        || FAILED(device_->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &ps_))) {
        SafeRelease(vs_blob);
        SafeRelease(ps_blob);
        Shutdown();
        return false;
    }

    D3D11_INPUT_ELEMENT_DESC elems[3] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR",    0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    hr = device_->CreateInputLayout(elems, 3, vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), &layout_);
    SafeRelease(vs_blob);
    SafeRelease(ps_blob);
    if (FAILED(hr)) {
        Shutdown();
        return false;
    }

    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth = sizeof(HandCB);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device_->CreateBuffer(&cbd, nullptr, &cb_))) {
        Shutdown();
        return false;
    }

    D3D11_RASTERIZER_DESC rsd{};
    rsd.FillMode = D3D11_FILL_SOLID;
    rsd.CullMode = D3D11_CULL_BACK;
    rsd.FrontCounterClockwise = TRUE;
    rsd.DepthClipEnable = TRUE;
    device_->CreateRasterizerState(&rsd, &rs_right_);
    rsd.FrontCounterClockwise = FALSE;  // Mirrored X flips triangle winding for left hand
    device_->CreateRasterizerState(&rsd, &rs_left_);

    D3D11_DEPTH_STENCIL_DESC dsd{};
    dsd.DepthEnable = TRUE;
    dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dsd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    device_->CreateDepthStencilState(&dsd, &dss_);

    D3D11_BLEND_DESC bsd{};
    bsd.RenderTarget[0].BlendEnable = FALSE;
    bsd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    device_->CreateBlendState(&bsd, &bs_);

    if (!BuildHandMesh() || !BuildSegmentMesh()) {
        Shutdown();
        return false;
    }
    if (!BuildArmMeshes()) {
        Log::Line("[arms] Arm mesh creation failed - arms disabled");
        SafeRelease(arm_vb_[0]); SafeRelease(arm_vb_[1]);
        SafeRelease(arm_ib_[0]); SafeRelease(arm_ib_[1]);
    }

    ready_ = true;
    Log::Line("[hands] SUCCESS: 3D gloved hands renderer initialized (%u indices)", index_count_);
    return true;
}

bool VrHandsRenderer::EnsureDepthBuffer(uint32_t width, uint32_t height) {
    if (depth_dsv_ && depth_w_ == width && depth_h_ == height) return true;
    SafeRelease(depth_dsv_);
    SafeRelease(depth_tex_);
    depth_w_ = depth_h_ = 0;

    D3D11_TEXTURE2D_DESC td{};
    td.Width = width;
    td.Height = height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    if (FAILED(device_->CreateTexture2D(&td, nullptr, &depth_tex_)) || !depth_tex_) return false;
    if (FAILED(device_->CreateDepthStencilView(depth_tex_, nullptr, &depth_dsv_)) || !depth_dsv_) {
        SafeRelease(depth_tex_);
        return false;
    }
    depth_w_ = width;
    depth_h_ = height;
    return true;
}

bool VrHandsRenderer::BuildSegmentMesh() {
    std::vector<HandVertex> v;
    std::vector<uint16_t> idx;
    // Unit phalanx: centred in x/y, running from the joint (z=0) along +Z to z=1. Slight overlap at
    // the joint hides gaps when bent. Leather colour; the fingertip segment uses the same mesh.
    AppendBox(v, idx, 0.0f, 0.0f, 0.5f, 1.0f, 1.0f, 1.08f, 0.0f, 0.0f, 0.0f, 0.15f, 0.16f, 0.19f);
    D3D11_BUFFER_DESC d{};
    d.ByteWidth = static_cast<UINT>(v.size() * sizeof(HandVertex));
    d.Usage = D3D11_USAGE_IMMUTABLE;
    d.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vi{v.data(), 0, 0};
    if (FAILED(device_->CreateBuffer(&d, &vi, &seg_vb_))) return false;
    d.ByteWidth = static_cast<UINT>(idx.size() * sizeof(uint16_t));
    d.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA ii{idx.data(), 0, 0};
    if (FAILED(device_->CreateBuffer(&d, &ii, &seg_ib_))) return false;
    seg_index_count_ = static_cast<uint32_t>(idx.size());
    return true;
}

namespace {
// Column-vector 4x4 multiply, row-major storage (same convention as Mat4Mul / PoseToMat4).
void MulLocal(const float a[16], const float b[16], float out[16]) {
    float r[16];
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            float s = 0.0f;
            for (int k = 0; k < 4; ++k) s += a[i * 4 + k] * b[k * 4 + j];
            r[i * 4 + j] = s;
        }
    std::memcpy(out, r, sizeof(r));
}
void LocalTranslate(float x, float y, float z, float m[16]) {
    std::memset(m, 0, sizeof(float) * 16);
    m[0] = m[5] = m[10] = m[15] = 1.0f;
    m[3] = x; m[7] = y; m[11] = z;
}
// Rotation about +X by deg (positive turns -Z toward -Y: fingers curl down into the palm).
void LocalRotX(float deg, float m[16]) {
    const float a = deg * 0.0174532925f, c = std::cos(a), s = std::sin(a);
    std::memset(m, 0, sizeof(float) * 16);
    m[0] = 1.0f; m[15] = 1.0f;
    m[5] = c; m[6] = -s;
    m[9] = s; m[10] = c;
}
// Rotation about +Y by deg.
void LocalRotY(float deg, float m[16]) {
    const float a = deg * 0.0174532925f, c = std::cos(a), s = std::sin(a);
    std::memset(m, 0, sizeof(float) * 16);
    m[5] = 1.0f; m[15] = 1.0f;
    m[0] = c; m[2] = s;
    m[8] = -s; m[10] = c;
}
void LocalScale(float x, float y, float z, float m[16]) {
    std::memset(m, 0, sizeof(float) * 16);
    m[0] = x; m[5] = y; m[10] = z; m[15] = 1.0f;
}
}  // namespace

// Draws thumb + 4 fingers, each 3 phalanges, for one hand in that hand's local grip space.
// The left hand model already mirrors X, so the same right-hand layout is used for both.
void VrHandsRenderer::DrawFingers(int hand, const float hand_model[16], const float vp[16]) {
    if (!seg_vb_ || !seg_ib_) return;
    const FingerPose& fp = finger_pose_[hand];

    struct FingerDef { float x, y, z; float len[3]; float w, h; };
    // Knuckle positions on the front edge of the palm (index -> pinky), right-hand layout.
    static const FingerDef kFingers[4] = {
        {-0.030f, 0.000f, -0.032f, {0.040f, 0.024f, 0.020f}, 0.016f, 0.016f},
        {-0.010f, 0.002f, -0.034f, {0.044f, 0.027f, 0.021f}, 0.016f, 0.016f},
        { 0.010f, 0.001f, -0.033f, {0.041f, 0.025f, 0.020f}, 0.015f, 0.015f},
        { 0.029f, -0.001f, -0.030f, {0.033f, 0.020f, 0.018f}, 0.014f, 0.014f},
    };

    auto draw_chain = [&](const float base[16], int finger, const float len[3], float w, float h) {
        float joint[16];
        std::memcpy(joint, base, sizeof(joint));
        float ang[3];
        FingerJointAngles(finger, fp.curl[finger], ang);
        for (int s = 0; s < 3; ++s) {
            float rx[16], tmp[16], sc[16], seg[16], model[16];
            LocalRotX(ang[s], rx);
            MulLocal(joint, rx, tmp);
            std::memcpy(joint, tmp, sizeof(joint));
            const float taper = (s == 2) ? 0.88f : 1.0f;
            LocalScale(w * taper, h * taper, len[s], sc);
            MulLocal(joint, sc, seg);
            MulLocal(hand_model, seg, model);
            DrawMesh(seg_vb_, seg_ib_, seg_index_count_, model, vp);
            // Advance to the next joint.
            float adv[16];
            LocalTranslate(0.0f, 0.0f, len[s], adv);
            MulLocal(joint, adv, tmp);
            std::memcpy(joint, tmp, sizeof(joint));
        }
    };

    for (int f = 0; f < 4; ++f) {
        float base[16];
        LocalTranslate(kFingers[f].x, kFingers[f].y, kFingers[f].z, base);
        // Segment mesh runs along +Z; fingers point forward (-Z): rotate 180 deg about Y.
        float ry[16], b2[16];
        LocalRotY(180.0f, ry);
        MulLocal(base, ry, b2);
        draw_chain(b2, f + 1, kFingers[f].len, kFingers[f].w, kFingers[f].h);
    }

    // Thumb: base on the inner (-X) side of the palm for the right hand.
    {
        const float c = std::clamp(fp.curl[0], 0.0f, 1.0f);
        float t0[16], ry[16], rx[16], tmp[16], base[16];
        LocalTranslate(-0.040f, -0.004f, -0.004f, t0);
        // Lifted: thumb points forward-outward and slightly up. Down: swings inward across the palm.
        LocalRotY(180.0f + 45.0f - 35.0f * c, ry);   // lifted: outward (-X); down: swings toward the palm
        LocalRotX(-25.0f + 55.0f * c, rx);           // lifted up / resting down
        MulLocal(t0, ry, tmp);
        MulLocal(tmp, rx, base);
        const float tl[3] = {0.034f, 0.030f, 0.024f};
        draw_chain(base, 0, tl, 0.019f, 0.019f);
    }
}

void VrHandsRenderer::Shutdown() {
    SafeRelease(depth_dsv_);
    SafeRelease(depth_tex_);
    SafeRelease(bs_);
    SafeRelease(dss_);
    SafeRelease(rs_left_);
    SafeRelease(rs_right_);
    SafeRelease(cb_);
    SafeRelease(ib_);
    SafeRelease(vb_);
    SafeRelease(seg_ib_);
    SafeRelease(seg_vb_);
    for (int i = 0; i < 2; ++i) {
        SafeRelease(arm_ib_[i]);
        SafeRelease(arm_vb_[i]);
    }
    SafeRelease(layout_);
    SafeRelease(ps_);
    SafeRelease(vs_);
    ready_ = false;
    depth_w_ = depth_h_ = 0;
}

void VrHandsRenderer::RenderToEye(ID3D11RenderTargetView* eye_rtv,
                                  uint32_t width,
                                  uint32_t height,
                                  const XrPosef& eye_pose,
                                  const XrFovf& eye_fov,
                                  const HandsRenderParams& params) {
    if (!ready_ || (!params.visible && !params.arms_visible) || !eye_rtv || width == 0 || height == 0) return;

    XrPosef poses[2]{params.left_pose, params.right_pose};
    bool valid[2]{params.left_valid, params.right_valid};

    // Optional snap-to-handlebars mode: place gloved hands cleanly onto virtual motorcycle grips.
    if (params.handlebar_mode && params.snap_to_bars && params.has_bar_center) {
        const Quat bar_q = QuatNormalize({params.bar_yaw_q.x, params.bar_yaw_q.y,
                                          params.bar_yaw_q.z, params.bar_yaw_q.w});
        // Rotate handlebar around forward (-Z) by bar_roll_rad
        const float half_r = 0.5f * params.bar_roll_rad;
        const Quat q_roll{0.0f, 0.0f, -std::sin(half_r), std::cos(half_r)};
        const Quat q_bar = QuatNormalize(QuatMul(bar_q, q_roll));

        const float half_span = 0.27f;  // 54 cm sportbike clip-on grip span
        const Vec3 l_off = QuatRotate(q_bar, {-half_span, 0.0f, 0.0f});
        const Vec3 r_off = QuatRotate(q_bar, {+half_span, 0.0f, 0.0f});

        // Slight inward grip angle + right-wrist throttle twist
        const float twist_rad = -params.throttle * 0.45f;
        const Quat q_l_grip = QuatNormalize(QuatMul(q_bar, {0.0f, -0.10f, 0.0f, 0.995f}));
        const Quat q_r_twist{std::sin(0.5f * twist_rad), 0.0f, 0.0f, std::cos(0.5f * twist_rad)};
        const Quat q_r_grip = QuatNormalize(QuatMul(QuatMul(q_bar, {0.0f, 0.10f, 0.0f, 0.995f}), q_r_twist));

        poses[0].position = {params.bar_center.x + l_off.x, params.bar_center.y + l_off.y, params.bar_center.z + l_off.z};
        poses[0].orientation = {q_l_grip.x, q_l_grip.y, q_l_grip.z, q_l_grip.w};
        valid[0] = true;

        poses[1].position = {params.bar_center.x + r_off.x, params.bar_center.y + r_off.y, params.bar_center.z + r_off.z};
        poses[1].orientation = {q_r_grip.x, q_r_grip.y, q_r_grip.z, q_r_grip.w};
        valid[1] = true;
    }

    // Grabbable bars: a held hand is drawn on its virtual grip (which turns with the bar)
    if (params.held_pose_valid) {
        for (int h = 0; h < 2; ++h) {
            if (params.held[h]) {
                poses[h] = params.held_pose[h];
                valid[h] = true;
            }
        }
    }

    if (!valid[0] && !valid[1]) return;
    if (!EnsureDepthBuffer(width, height)) return;

    // Save D3D11 state
    ID3D11RenderTargetView* prev_rtv = nullptr;
    ID3D11DepthStencilView* prev_dsv = nullptr;
    context_->OMGetRenderTargets(1, &prev_rtv, &prev_dsv);

    UINT prev_vp_count = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    D3D11_VIEWPORT prev_vps[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
    context_->RSGetViewports(&prev_vp_count, prev_vps);

    ID3D11VertexShader* prev_vs = nullptr;
    ID3D11PixelShader* prev_ps = nullptr;
    ID3D11InputLayout* prev_il = nullptr;
    ID3D11Buffer* prev_vb = nullptr;
    UINT prev_stride = 0, prev_offset = 0;
    ID3D11Buffer* prev_ib = nullptr;
    DXGI_FORMAT prev_ib_fmt = DXGI_FORMAT_R16_UINT;
    UINT prev_ib_off = 0;
    D3D11_PRIMITIVE_TOPOLOGY prev_topo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    ID3D11Buffer* prev_vs_cb = nullptr;
    ID3D11RasterizerState* prev_rs = nullptr;
    ID3D11DepthStencilState* prev_dss = nullptr;
    UINT prev_stencil_ref = 0;
    ID3D11BlendState* prev_bs = nullptr;
    float prev_bf[4]{};
    UINT prev_sm = 0xFFFFFFFFu;

    context_->VSGetShader(&prev_vs, nullptr, nullptr);
    context_->PSGetShader(&prev_ps, nullptr, nullptr);
    context_->IAGetInputLayout(&prev_il);
    context_->IAGetVertexBuffers(0, 1, &prev_vb, &prev_stride, &prev_offset);
    context_->IAGetIndexBuffer(&prev_ib, &prev_ib_fmt, &prev_ib_off);
    context_->IAGetPrimitiveTopology(&prev_topo);
    context_->VSGetConstantBuffers(0, 1, &prev_vs_cb);
    context_->RSGetState(&prev_rs);
    context_->OMGetDepthStencilState(&prev_dss, &prev_stencil_ref);
    context_->OMGetBlendState(&prev_bs, prev_bf, &prev_sm);

    // Setup pipeline
    context_->ClearDepthStencilView(depth_dsv_, D3D11_CLEAR_DEPTH, 1.0f, 0);
    context_->OMSetRenderTargets(1, &eye_rtv, depth_dsv_);
    D3D11_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
    context_->RSSetViewports(1, &vp);

    const float blend_zero[4] = {0, 0, 0, 0};
    context_->OMSetBlendState(bs_, blend_zero, 0xFFFFFFFFu);
    context_->OMSetDepthStencilState(dss_, 0);
    context_->IASetInputLayout(layout_);
    const UINT stride = sizeof(HandVertex);
    const UINT offset = 0;
    context_->IASetVertexBuffers(0, 1, &vb_, &stride, &offset);
    context_->IASetIndexBuffer(ib_, DXGI_FORMAT_R16_UINT, 0);
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->VSSetShader(vs_, nullptr, 0);
    context_->GSSetShader(nullptr, nullptr, 0);
    context_->HSSetShader(nullptr, nullptr, 0);
    context_->DSSetShader(nullptr, nullptr, 0);
    context_->PSSetShader(ps_, nullptr, 0);
    static bool s_logged_draw = false;
    if (!s_logged_draw) {
        s_logged_draw = true;
        Log::Line("[hands] First 3D free-arms draw (L=%d R=%d arms=%d headPose=%d armMeshes=%d)", valid[0] ? 1 : 0, valid[1] ? 1 : 0,
                  params.arms_visible ? 1 : 0, params.head_pose_valid ? 1 : 0, (arm_vb_[0] && arm_vb_[1]) ? 1 : 0);
    }
    context_->VSSetConstantBuffers(0, 1, &cb_);
    context_->PSSetConstantBuffers(0, 1, &cb_);

    float view[16]{}, proj[16]{}, vp_mat[16]{};
    PoseToViewMat4(eye_pose, view);
    BuildXrProjectionD3D11(eye_fov, 0.02f, 10.0f, proj);
    Mat4Mul(proj, view, vp_mat);

    // Finger animation: update the smoothed pose once per frame (the second eye sees dt = 0).
    {
        static LARGE_INTEGER s_qpf{};
        if (s_qpf.QuadPart == 0) QueryPerformanceFrequency(&s_qpf);
        LARGE_INTEGER qpc{};
        QueryPerformanceCounter(&qpc);
        const double now_s = static_cast<double>(qpc.QuadPart) / static_cast<double>(s_qpf.QuadPart);
        for (int h = 0; h < 2; ++h) {
            FingerInputs in;
            in.grip = params.finger_grip[h];
            in.trigger = params.finger_trigger[h];
            in.thumb_touch = params.thumb_touch[h];
            in.index_touch = params.index_touch[h];
            in.grabbed = params.held_pose_valid && params.held[h];
            SmoothFingerPose(finger_pose_[h], in, now_s);
        }
    }

    for (int h = 0; h < 2; ++h) {
        if (!valid[h]) continue;
        float model[16]{}, mvp[16]{};
        PoseToMat4(poses[h], (h == 0) ? -1.0f : 1.0f, model);
        Mat4Mul(vp_mat, model, mvp);

        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context_->Map(cb_, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            auto* cb = reinterpret_cast<HandCB*>(mapped.pData);
            Mat4Transpose(mvp, cb->mvp);
            Mat4Transpose(model, cb->model);
            cb->light_dir[0] = 0.25f;
            cb->light_dir[1] = 0.85f;
            cb->light_dir[2] = 0.45f;
            cb->light_dir[3] = 0.0f;
            context_->Unmap(cb_, 0);
        }

        if (params.visible) {
            context_->RSSetState(h == 0 ? rs_left_ : rs_right_);
            context_->DrawIndexed(index_count_, 0, 0);
            DrawFingers(h, model, vp_mat);
            static bool s_logged_fingers = false;
            if (!s_logged_fingers) {
                s_logged_fingers = true;
                Log::Line("[hands] Procedural finger animation active (grip/trigger/touch driven, 40 ms smoothing)");
            }
            // Restore the palm mesh for the next hand.
            const UINT stride_p = sizeof(HandVertex), offset_p = 0;
            context_->IASetVertexBuffers(0, 1, &vb_, &stride_p, &offset_p);
            context_->IASetIndexBuffer(ib_, DXGI_FORMAT_R16_UINT, 0);
        }

        // ---- Detachable arms: two-bone IK from an estimated shoulder to the wrist ----
        if (params.arms_visible && params.head_pose_valid && arm_vb_[0] && arm_vb_[1]) {
            const Quat hq{params.head_pose.orientation.x, params.head_pose.orientation.y,
                          params.head_pose.orientation.z, params.head_pose.orientation.w};
            const Quat body_yaw = QuatYawOnly(hq);  // shoulders follow head yaw, not look-down pitch
            const float side = (h == 0) ? -1.0f : 1.0f;
            const Vec3 sh_off = QuatRotate(body_yaw, {side * 0.5f * params.shoulder_width,
                                                      -params.shoulder_drop, params.shoulder_back});
            const Vec3 shoulder{params.head_pose.position.x + sh_off.x,
                                params.head_pose.position.y + sh_off.y,
                                params.head_pose.position.z + sh_off.z};

            const Quat hand_q{poses[h].orientation.x, poses[h].orientation.y, poses[h].orientation.z, poses[h].orientation.w};
            // Wrist sits just behind the glove cuff (+Z in grip space)
            const Vec3 w_off = QuatRotate(hand_q, {0.0f, -0.005f, 0.105f});
            const Vec3 wrist{poses[h].position.x + w_off.x, poses[h].position.y + w_off.y, poses[h].position.z + w_off.z};

            const float scale = std::clamp(params.arm_length_scale, 0.5f, 1.6f);
            const float l_upper = 0.28f * scale;
            const float l_fore = 0.26f * scale;

            Vec3 d{wrist.x - shoulder.x, wrist.y - shoulder.y, wrist.z - shoulder.z};
            float dist = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
            if (dist < 1e-4f) { d = {0.0f, 0.0f, -1.0f}; dist = 1e-4f; }
            const Vec3 dn{d.x / dist, d.y / dist, d.z / dist};
            const float dc = std::clamp(dist, std::fabs(l_upper - l_fore) + 0.01f, (l_upper + l_fore) * 0.995f);

            // Elbow pole: out to the side and down (rider tuck), slightly back
            Vec3 pole = QuatRotate(body_yaw, {side * 0.75f, -0.85f, 0.30f});
            const float pd = pole.x * dn.x + pole.y * dn.y + pole.z * dn.z;
            Vec3 pp{pole.x - dn.x * pd, pole.y - dn.y * pd, pole.z - dn.z * pd};
            float pn = std::sqrt(pp.x * pp.x + pp.y * pp.y + pp.z * pp.z);
            if (pn < 1e-4f) { pp = QuatRotate(body_yaw, {side, 0.0f, 0.0f}); pn = 1.0f; }
            pp = {pp.x / pn, pp.y / pn, pp.z / pn};

            const float a = (l_upper * l_upper - l_fore * l_fore + dc * dc) / (2.0f * dc);
            const float b = std::sqrt(std::max(0.0f, l_upper * l_upper - a * a));
            const Vec3 elbow{shoulder.x + dn.x * a + pp.x * b,
                             shoulder.y + dn.y * a + pp.y * b,
                             shoulder.z + dn.z * a + pp.z * b};

            const Vec3 up_world = QuatRotate(body_yaw, {0.0f, 1.0f, 0.0f});
            float m[16]{};
            context_->RSSetState(rs_right_);
            // Forearm: wrist -> elbow
            const Vec3 fore_dir{elbow.x - wrist.x, elbow.y - wrist.y, elbow.z - wrist.z};
            const float fore_len = std::sqrt(fore_dir.x * fore_dir.x + fore_dir.y * fore_dir.y + fore_dir.z * fore_dir.z);
            BuildSegmentMatrix(wrist, fore_dir, up_world, scale, scale, std::max(fore_len, 0.01f), m);
            DrawMesh(arm_vb_[0], arm_ib_[0], arm_index_count_[0], m, vp_mat);
            // Upper arm: elbow -> shoulder
            const Vec3 up_dir{shoulder.x - elbow.x, shoulder.y - elbow.y, shoulder.z - elbow.z};
            const float up_len = std::sqrt(up_dir.x * up_dir.x + up_dir.y * up_dir.y + up_dir.z * up_dir.z);
            BuildSegmentMatrix(elbow, up_dir, up_world, scale, scale, std::max(up_len, 0.01f), m);
            DrawMesh(arm_vb_[1], arm_ib_[1], arm_index_count_[1], m, vp_mat);

            // Re-bind the hand mesh for the next hand
            const UINT stride_h = sizeof(HandVertex), offset_h = 0;
            context_->IASetVertexBuffers(0, 1, &vb_, &stride_h, &offset_h);
            context_->IASetIndexBuffer(ib_, DXGI_FORMAT_R16_UINT, 0);
        }
    }

    // Restore D3D11 state
    context_->OMSetRenderTargets(1, &prev_rtv, prev_dsv);
    context_->RSSetViewports(prev_vp_count, prev_vps);
    context_->VSSetShader(prev_vs, nullptr, 0);
    context_->PSSetShader(prev_ps, nullptr, 0);
    context_->IASetInputLayout(prev_il);
    context_->IASetVertexBuffers(0, 1, &prev_vb, &prev_stride, &prev_offset);
    context_->IASetIndexBuffer(prev_ib, prev_ib_fmt, prev_ib_off);
    context_->IASetPrimitiveTopology(prev_topo);
    context_->VSSetConstantBuffers(0, 1, &prev_vs_cb);
    context_->PSSetConstantBuffers(0, 1, &prev_vs_cb);
    context_->RSSetState(prev_rs);
    context_->OMSetDepthStencilState(prev_dss, prev_stencil_ref);
    context_->OMSetBlendState(prev_bs, prev_bf, prev_sm);

    SafeRelease(prev_rtv);
    SafeRelease(prev_dsv);
    SafeRelease(prev_vs);
    SafeRelease(prev_ps);
    SafeRelease(prev_il);
    SafeRelease(prev_vb);
    SafeRelease(prev_ib);
    SafeRelease(prev_vs_cb);
    SafeRelease(prev_rs);
    SafeRelease(prev_dss);
    SafeRelease(prev_bs);
}

}  // namespace tt3_vr
