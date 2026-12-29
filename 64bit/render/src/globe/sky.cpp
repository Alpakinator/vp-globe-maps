// sky.cpp - see c5r/globe/sky.h
// SPDX-License-Identifier: GPL-3.0-or-later
#include "c5r/globe/sky.h"

#include <d3dcompiler.h>

#include <cstring>

#include "c5r/globe/globe.h"

namespace c5r {
namespace globe {
namespace {

const float kAir = 46.0f;   // how high the air reaches

const char kHlsl[] = R"(
cbuffer Sky : register(b0) {
    row_major float4x4 cUnproj;     // clip -> offset from the touching point, height, 1
    float4 cEye;                    // the camera there; w the globe's radius
    float4 cEast, cNorth, cUp;      // the globe's axes there
    float4 cAir;                    // x how high the air reaches; y, z one pixel in clip space
};
struct V { float4 pos : SV_Position; float2 at : TEXCOORD0; };
V vs(uint i : SV_VertexID) {
    V v;
    v.at = float2(i == 1 ? 3 : -1, i == 2 ? 3 : -1);
    v.pos = float4(v.at, 0, 1);
    return v;
}
float3 ray(float2 at) {
    const float4 p = mul(float4(at, 1, 1), cUnproj);
    return normalize(p.xyz / p.w - cEye.xyz);
}
float3 noise(float3 p) {
    p = frac(p * float3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return frac((p.xxy + p.yxx) * p.zyx);
}
// one star at most in each cell of a grid around the sky
float3 stars(float3 d, float grid, float share, float pixel) {
    const float3 p = d * grid, cell = floor(p);
    const float3 n = noise(cell + 311.7);
    if (n.x > share) return 0;
    const float3 at = normalize(cell + 0.25 + 0.5 * noise(cell + 57.1)) ;
    const float off = length(cross(d, at)) / pixel;
    const float size = 0.7 + 0.9 * n.y * n.y * n.y;
    const float3 tint = lerp(float3(0.72, 0.82, 1), float3(1, 0.88, 0.72), n.z);
    return tint * (0.25 + 0.75 * n.y * n.y) * saturate(size + 0.5 - off);
}
float4 space(V v) : SV_Target {
    const float3 d = ray(v.at);
    const float pixel = length(ray(v.at + cAir.yz) - d) * 0.7071;
    const float3 on = d.x * cEast.xyz + d.y * cNorth.xyz + d.z * cUp.xyz;
    // a faint band across the sky
    const float band = dot(on, normalize(float3(0.44, 0.35, 0.83)));
    float3 c = float3(0.010, 0.012, 0.022) + float3(0.020, 0.021, 0.032) * exp(-band * band * 18);
    c += stars(on, 38, 0.10 + 0.10 * exp(-band * band * 18), pixel) + 0.6 * stars(on, 71, 0.07 + 0.12 * exp(-band * band * 18), pixel);
    return float4(c, 1);
}
float4 air(V v) : SV_Target {
    const float3 d = ray(v.at), o = cEye.xyz + float3(0, 0, cEye.w);
    const float R = cEye.w, T = R + cAir.x;
    const float along = -dot(o, d), h2 = dot(o, o) - along * along;     // nearest approach to the middle
    if (along <= 0 || h2 >= T * T) discard;
    const float top = sqrt(T * T - h2);
    float path;
    if (h2 < R * R) path = min(along, top) - sqrt(R * R - h2);
    else path = top;                                                     // past the edge: fades with the height
    const float limb = sqrt(T * T - R * R);
    float a = saturate((path - cAir.x * 1.3) / (limb - cAir.x * 1.3));
    a = a * a * (h2 < R * R ? 0.62 : 0.62);
    const float3 c = lerp(float3(0.42, 0.62, 0.95), float3(0.70, 0.84, 1.0), a);
    return float4(c * a, a);
}
)";

struct Constants {
    float unproj[16], eye[4], east[4], north[4], up[4], air[4];
};

template <class T> void rel(T*& p) {
    if (p) p->Release();
    p = nullptr;
}

ID3DBlob* compile(const char* entry, const char* target) {
    ID3DBlob *b = nullptr, *e = nullptr;
    if (FAILED(D3DCompile(kHlsl, sizeof(kHlsl) - 1, "globe_sky.hlsl", nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &b, &e))) rel(b);
    rel(e);
    return b;
}

}  // namespace

struct Sky::Impl {
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader *space = nullptr, *air = nullptr;
    ID3D11Buffer* cb = nullptr;
    ID3D11BlendState *solid = nullptr, *over = nullptr;
    ID3D11DepthStencilState* flat = nullptr;
    ID3D11RasterizerState* raster = nullptr;
    bool tried = false, ready = false;

    bool make(ID3D11DeviceContext* ctx) {
        if (tried) return ready;
        tried = true;
        ID3D11Device* dev = nullptr;
        ctx->GetDevice(&dev);
        if (!dev) return false;
        ID3DBlob *v = compile("vs", "vs_5_0"), *s = compile("space", "ps_5_0"), *a = compile("air", "ps_5_0");
        if (v && s && a) {
            dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &vs);
            dev->CreatePixelShader(s->GetBufferPointer(), s->GetBufferSize(), nullptr, &space);
            dev->CreatePixelShader(a->GetBufferPointer(), a->GetBufferSize(), nullptr, &air);
        }
        rel(v);
        rel(s);
        rel(a);
        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth = sizeof(Constants);
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        dev->CreateBuffer(&bd, nullptr, &cb);
        D3D11_BLEND_DESC b = {};
        b.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        b.RenderTarget[0].SrcBlend = b.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        b.RenderTarget[0].DestBlend = b.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
        b.RenderTarget[0].BlendOp = b.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        dev->CreateBlendState(&b, &solid);
        b.RenderTarget[0].BlendEnable = TRUE;
        b.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        b.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
        dev->CreateBlendState(&b, &over);
        D3D11_DEPTH_STENCIL_DESC d = {};
        d.DepthFunc = D3D11_COMPARISON_ALWAYS;
        d.FrontFace = d.BackFace = {D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_COMPARISON_ALWAYS};
        dev->CreateDepthStencilState(&d, &flat);
        D3D11_RASTERIZER_DESC r = {};
        r.FillMode = D3D11_FILL_SOLID;
        r.CullMode = D3D11_CULL_NONE;
        r.DepthClipEnable = TRUE;
        dev->CreateRasterizerState(&r, &raster);
        dev->Release();
        return ready = vs && space && air && cb && solid && over && flat && raster;
    }

    void draw(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, unsigned w, unsigned h, bool back) {
        if (!on() || !ctx || !rtv || !w || !h || !make(ctx)) return;
        const Frame& f = frame();
        Constants c = {};
        for (int i = 0; i < 16; ++i) c.unproj[i] = static_cast<float>(f.unproj[i]);
        for (int i = 0; i < 3; ++i) c.eye[i] = static_cast<float>(f.eye[i]);
        c.eye[3] = static_cast<float>(f.radius);
        const GlobeNet::Vec* axes[3] = {&f.east, &f.north, &f.up};
        float* to[3] = {c.east, c.north, c.up};
        for (int i = 0; i < 3; ++i) {
            to[i][0] = static_cast<float>(axes[i]->x);
            to[i][1] = static_cast<float>(axes[i]->y);
            to[i][2] = static_cast<float>(axes[i]->z);
        }
        c.air[0] = kAir;
        c.air[1] = 2.0f / static_cast<float>(w);
        c.air[2] = 2.0f / static_cast<float>(h);
        LayerScope layer(Layer::Off);
        ctx->UpdateSubresource(cb, 0, nullptr, &c, 0, 0);
        ctx->OMSetRenderTargets(1, &rtv, nullptr);
        const float factor[4] = {1, 1, 1, 1};
        ctx->OMSetBlendState(back ? solid : over, factor, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(flat, 0);
        const D3D11_VIEWPORT vp = {0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1};
        ctx->RSSetViewports(1, &vp);
        ctx->RSSetState(raster);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->HSSetShader(nullptr, nullptr, 0);
        ctx->DSSetShader(nullptr, nullptr, 0);
        ctx->GSSetShader(nullptr, nullptr, 0);
        ctx->VSSetShader(vs, nullptr, 0);
        ctx->PSSetShader(back ? space : air, nullptr, 0);
        ctx->VSSetConstantBuffers(0, 1, &cb);
        ctx->PSSetConstantBuffers(0, 1, &cb);
        ctx->Draw(3, 0);
    }

    ~Impl() {
        rel(vs); rel(space); rel(air); rel(cb); rel(solid); rel(over); rel(flat); rel(raster);
    }
};

Sky::Sky() : p_(new Impl) {}
Sky::~Sky() {}
void Sky::reset() { p_.reset(new Impl); }
void Sky::space(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, unsigned w, unsigned h) { p_->draw(ctx, rtv, w, h, true); }
void Sky::air(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, unsigned w, unsigned h) { p_->draw(ctx, rtv, w, h, false); }

}  // namespace globe
}  // namespace c5r
