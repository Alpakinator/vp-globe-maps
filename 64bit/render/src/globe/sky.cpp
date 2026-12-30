// sky.cpp - see c5r/globe/sky.h
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../../shell/common/hlsl_ahead.h"
#include "c5r/globe/ahead.h"
#include "c5r/globe/sky.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "c5r/globe/globe.h"

namespace c5r {
namespace globe {
namespace {

const float kAir = 13.0f;                             // see cAir, cLook
const float kLook[3] = {0.034f, 0.35f, 1.0f};
const float kHigh[4] = {330.0f, 105.0f, 1.5f, 0.02f}; // see cSky: its scale near the ground and at the game's farthest zoom
const float kDeep = 1.3f;
const float kSun[3] = {0.3989f, 0.5669f, 0.7208f};    // the water's

const char kHlsl[] = R"(
cbuffer Sky : register(b0) {
    row_major float4x4 cUnproj;     // clip -> offset from the touching point, height, 1
    float4 cEye;                    // the camera there; w the globe's radius
    float4 cEast, cNorth, cUp;      // the globe's axes there
    float4 cAir;                    // x the height in which the air thins to a third; y, z one pixel in clip space
    float4 cSun;                    // where the sun stands
    float4 cLook;                   // the low air: how much of it one look straight down meets, how white it is; the light in all air
    row_major float4x4 cProj;       // and back
    float4 cSky;                    // the high air: its scale, how much of it; the blue behind it that hides the stars; its share before the ground
};
#if MULTI
Texture2DMS<float> tDepth : register(t0);      // the world is drawn with several samples to a pixel
#else
Texture2D<float> tDepth : register(t0);
#endif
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
// A line that goes into the sea (cAir.x: its height) is over the horizon from the middle of its way through the globe on.
float horizon(V v) : SV_Depth {
    const float3 d = ray(v.at), o = cEye.xyz + float3(0, 0, cEye.w);
    const float along = -dot(o, d), R = cEye.w + cAir.x;
    if (along <= 0 || dot(o, o) - along * along >= R * R) discard;
    const float4 p = mul(float4(cEye.xyz + d * along, 1), cProj);
    return p.w > 0 ? saturate(p.z / p.w) : 1;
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
// how much air stands along the ray between two distances, 1: one look straight down; its density falls to a third every
// `scale` upwards, from `lift` over the sea on
float column(float3 o, float3 d, float along, float h2, float from, float to, float scale, float lift) {
    const float R = cEye.w + lift, T = R + 6 * scale;
    if (h2 >= T * T) return 0;
    const float half_ = sqrt(T * T - h2);
    const float a = max(from, along - half_), b = min(to, along + half_);
    if (b <= a) return 0;
    float sum = 0;
    const int N = 28;
    [loop] for (int i = 0; i < N; i++)
        sum += exp(-max(length(o + d * (a + (b - a) * (i + 0.5) / N)) - R, 0) / scale);
    return sum * (b - a) / (N * scale);
}
struct Air { float4 light : SV_Target0; float4 kept : SV_Target1; };
// The air, one scattering, and what it lets through, each for red, green and blue. High air scatters blue first: a long way
// through it is pale, a shorter one is blue, little of it is dark blue. Low air is what gathers before the ground at the
// horizon. The game lights all ground alike, so the air has no night.
Air through(float3 o, float3 d, float along, float h2, float to, bool open, float lift) {
    const float low = column(o, d, along, h2, 0, to, cAir.x, lift);
    float high = column(o, d, along, h2, 0, to, cSky.x, lift) * cSky.y;
    if (!open) high *= cSky.w;                                          // the sky stands behind the world, not before it
    const float s = dot(d, cSun.xyz);
    const float3 blue = float3(0.085, 0.36, 1) * high;
    // squared: next to nothing over most of the ground, much of it in the last stretch
    const float3 mist = lerp(float3(0.22, 0.52, 1), 1, cLook.y) * cLook.x * low * low;
    const float3 deep = open ? float3(0.5, 0.75, 1) * cSky.z : 0;       // no stars by day
    const float3 depth = blue + mist + deep;
    const float3 colour = (blue * (0.92 + 0.12 * s) + mist * float3(0.80, 0.93, 1) + deep * float3(0.005, 0.06, 0.19)) / max(depth, 1e-6);
    Air a;
    a.kept = float4(exp(-depth), 1);
    a.light = float4(colour * (1 - a.kept.rgb) * cLook.z, 0);
    a.kept.rgb = 1 - a.kept.rgb;
    return a;
}
float4 space(V v) : SV_Target {
    const float3 d = ray(v.at);
    const float pixel = length(ray(v.at + cAir.yz) - d) * 0.7071;
    const float3 on = d.x * cEast.xyz + d.y * cNorth.xyz + d.z * cUp.xyz;
    // a faint band across the sky
    const float band = dot(on, normalize(float3(0.44, 0.35, 0.83)));
    float3 c = float3(0.010, 0.012, 0.022) + float3(0.020, 0.021, 0.032) * exp(-band * band * 18);
    c += stars(on, 38, 0.10 + 0.10 * exp(-band * band * 18), pixel) + 0.6 * stars(on, 71, 0.07 + 0.12 * exp(-band * band * 18), pixel);
    // the air over the empty sky stands behind all things: what is see-through or soft at its edge lies over it
    const float3 o = cEye.xyz + float3(0, 0, cEye.w);
    const float along = -dot(o, d), h2 = dot(o, o) - along * along;
    [branch] if (along <= 0 || h2 >= cEye.w * cEye.w) {
        const Air a = through(o, d, along, h2, 1e6, true, 0);
        c = a.light.rgb + c * (1 - a.kept.rgb);
    }
    return float4(c, 1);
}
// With several samples to a pixel: 1 all of a pixel at once, where its samples lie together, 2 the others, each by itself.
#if MULTI
bool together(int2 at) {
    uint w, h, n;
    tDepth.GetDimensions(w, h, n);
    float low = 1, high = 0;
    [loop] for (uint i = 0; i < n; i++) { const float z = tDepth.Load(at, i); low = min(low, z); high = max(high, z); }
    return high - low <= 0.03 * (1 - high) || low == high;       // the distance goes with 1 / (1 - depth)
}
#endif
#if MULTI == 2
Air air(V v, uint one : SV_SampleIndex) {
    if (together(int2(v.pos.xy))) discard;
#else
Air air(V v) {
    const uint one = 0;
#if MULTI
    if (!together(int2(v.pos.xy))) discard;
#endif
#endif
    const float3 d = ray(v.at), o = cEye.xyz + float3(0, 0, cEye.w);
    const float R = cEye.w, along = -dot(o, d), h2 = dot(o, o) - along * along;     // nearest approach to the middle
    const float z = 
#if MULTI
        tDepth.Load(int2(v.pos.xy), one);
#else
        tDepth.Load(int3(v.pos.xy, one));
#endif
    const bool thing = z > 0 && z < 1, ground = along > 0 && h2 < R * R;
    if (!ground && !thing) discard;                                     // the empty sky: space() has its air
    float to = ground ? along - sqrt(R * R - h2) : 1e6;
    if (thing) {
        const float4 at = mul(float4(v.at, z, 1), cUnproj);
        to = min(to, max(dot(at.xyz / at.w - cEye.xyz, d), 0));
    }
    // The air lies on the ground there is: what stands higher at the same distance has as much of it before it. Over the
    // round edge the look goes down to its lowest place first.
    float lift = 0;
    if (thing) lift = clamp(to < along ? length(o + d * to) - R : sqrt(h2) - R, 0, 60);
    Air a = through(o, d, along, h2, to, false, lift);
    // What stands above the horizon has the sky behind it: with ever more air before it, it takes the colour of that sky.
    [branch] if (!ground) a.light.rgb = through(o, d, along, h2, 1e6, true, 0).light.rgb * a.kept.rgb;
    return a;
}
)";

struct Constants {
    float unproj[16], eye[4], east[4], north[4], up[4], air[4], sun[4], look[4], proj[16], sky[4];
};

template <class T> void rel(T*& p) {
    if (p) p->Release();
    p = nullptr;
}

ID3DBlob* compile(const char* entry, const char* target, int multi = 0, bool ahead = false) {
    const D3D_SHADER_MACRO mac[] = {{"MULTI", multi == 2 ? "2" : multi ? "1" : "0"}, {nullptr, nullptr}};
    ID3DBlob *b = nullptr, *e = nullptr;
    if (ahead) {
        hlslahead::Ahead(&D3DCompile, kHlsl, sizeof(kHlsl) - 1, "globe_sky.hlsl", mac, entry, target);
        return nullptr;
    }
    if (FAILED(hlslahead::Compile(&D3DCompile, kHlsl, sizeof(kHlsl) - 1, "globe_sky.hlsl", mac, entry, target, &b, &e))) rel(b);
    rel(e);
    return b;
}

}  // namespace

void skyAhead() {   // what make() asks for
    compile("space", "ps_5_0", 0, true);
    for (int m = 0; m < 3; ++m) compile("air", "ps_5_0", m, true);
    compile("vs", "vs_5_0", 0, true);
}

struct Sky::Impl {
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader *horizon = nullptr, *space = nullptr, *air = nullptr, *airMulti[2] = {};
    ID3D11Buffer* cb = nullptr;
    ID3D11BlendState *solid = nullptr, *over = nullptr;
    ID3D11DepthStencilState *flat = nullptr, *write = nullptr;
    ID3D11RasterizerState* raster = nullptr;
    bool tried = false, ready = false;
    ID3D11Texture2D* copy = nullptr;
    ID3D11ShaderResourceView* depth = nullptr;
    D3D11_TEXTURE2D_DESC of = {};

    // The scene's depth as it is now, to read; null: none (then the air is the ground's everywhere).
    ID3D11ShaderResourceView* depthNow(ID3D11DeviceContext* ctx, ID3D11DepthStencilView* dsv) {
        if (!dsv) return nullptr;
        ID3D11Resource* r = nullptr;
        ID3D11Texture2D* src = nullptr;
        dsv->GetResource(&r);
        if (r) r->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&src));
        if (src) {
            D3D11_TEXTURE2D_DESC d;
            src->GetDesc(&d);
            if (d.Width != of.Width || d.Height != of.Height || d.Format != of.Format || d.SampleDesc.Count != of.SampleDesc.Count) {
                rel(depth);
                rel(copy);
                of = d;
                const bool can = d.ArraySize == 1 && d.MipLevels == 1 && (d.Format == DXGI_FORMAT_D32_FLOAT || d.Format == DXGI_FORMAT_R32_TYPELESS);
                ID3D11Device* dev = nullptr;
                ctx->GetDevice(&dev);
                if (can && dev) {
                    d.Format = DXGI_FORMAT_R32_TYPELESS;
                    d.Usage = D3D11_USAGE_DEFAULT;
                    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                    d.CPUAccessFlags = d.MiscFlags = 0;
                    D3D11_SHADER_RESOURCE_VIEW_DESC s = {};
                    s.Format = DXGI_FORMAT_R32_FLOAT;
                    s.ViewDimension = d.SampleDesc.Count > 1 ? D3D11_SRV_DIMENSION_TEXTURE2DMS : D3D11_SRV_DIMENSION_TEXTURE2D;
                    if (d.SampleDesc.Count == 1) s.Texture2D.MipLevels = 1;
                    if (FAILED(dev->CreateTexture2D(&d, nullptr, &copy)) || FAILED(dev->CreateShaderResourceView(copy, &s, &depth))) rel(copy);
                }
                rel(dev);
            }
            if (depth) ctx->CopyResource(copy, src);
        }
        rel(src);
        rel(r);
        return depth;
    }

    bool make(ID3D11DeviceContext* ctx) {
        if (tried) return ready;
        tried = true;
        ID3D11Device* dev = nullptr;
        ctx->GetDevice(&dev);
        if (!dev) return false;
        ID3DBlob *v = compile("vs", "vs_5_0"), *s = compile("space", "ps_5_0"), *a = compile("air", "ps_5_0"), *m = compile("air", "ps_5_0", 1), *m2 = compile("air", "ps_5_0", 2), *z = compile("horizon", "ps_5_0");
        if (v && s && a && m && m2 && z) {
            dev->CreatePixelShader(z->GetBufferPointer(), z->GetBufferSize(), nullptr, &horizon);
            dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &vs);
            dev->CreatePixelShader(s->GetBufferPointer(), s->GetBufferSize(), nullptr, &space);
            dev->CreatePixelShader(a->GetBufferPointer(), a->GetBufferSize(), nullptr, &air);
            dev->CreatePixelShader(m->GetBufferPointer(), m->GetBufferSize(), nullptr, &airMulti[0]);
            dev->CreatePixelShader(m2->GetBufferPointer(), m2->GetBufferSize(), nullptr, &airMulti[1]);
        }
        rel(v);
        rel(s);
        rel(a);
        rel(m);
        rel(m2);
        rel(z);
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
        b.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC1_COLOR;
        b.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
        dev->CreateBlendState(&b, &over);
        D3D11_DEPTH_STENCIL_DESC d = {};
        d.DepthFunc = D3D11_COMPARISON_ALWAYS;
        d.FrontFace = d.BackFace = {D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_COMPARISON_ALWAYS};
        dev->CreateDepthStencilState(&d, &flat);
        d.DepthEnable = TRUE;
        d.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        dev->CreateDepthStencilState(&d, &write);
        D3D11_RASTERIZER_DESC r = {};
        r.FillMode = D3D11_FILL_SOLID;
        r.CullMode = D3D11_CULL_NONE;
        r.DepthClipEnable = TRUE;
        dev->CreateRasterizerState(&r, &raster);
        dev->Release();
        return ready = vs && horizon && write && space && air && airMulti[0] && airMulti[1] && cb && solid && over && flat && raster;
    }

    void beyond(ID3D11DeviceContext* ctx, ID3D11DepthStencilView* dsv, unsigned w, unsigned h, float sea) {
        if (!on() || !ctx || !dsv) return;
        ctx->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
        if (!w || !h || !make(ctx)) return;
        const Frame& f = frame();
        Constants c = {};
        for (int i = 0; i < 16; ++i) {
            c.unproj[i] = static_cast<float>(f.unproj[i]);
            c.proj[i] = static_cast<float>(f.proj[i]);
        }
        for (int i = 0; i < 3; ++i) c.eye[i] = static_cast<float>(f.eye[i]);
        c.eye[3] = static_cast<float>(f.radius);
        c.air[0] = sea;
        LayerScope layer(Layer::Off);
        ctx->UpdateSubresource(cb, 0, nullptr, &c, 0, 0);
        const float factor[4] = {1, 1, 1, 1};
        ctx->OMSetRenderTargets(0, nullptr, dsv);
        ctx->OMSetBlendState(solid, factor, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(write, 0);
        const D3D11_VIEWPORT vp = {0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1};
        ctx->RSSetViewports(1, &vp);
        ctx->RSSetState(raster);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->HSSetShader(nullptr, nullptr, 0);
        ctx->DSSetShader(nullptr, nullptr, 0);
        ctx->GSSetShader(nullptr, nullptr, 0);
        ctx->VSSetShader(vs, nullptr, 0);
        ctx->PSSetShader(horizon, nullptr, 0);
        ctx->PSSetConstantBuffers(0, 1, &cb);
        ctx->Draw(3, 0);
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
    }

    void draw(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv, unsigned w, unsigned h, bool back) {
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
        for (int i = 0; i < 3; ++i) { c.sun[i] = kSun[i]; c.look[i] = kLook[i]; }
        c.sky[1] = kHigh[2];
        c.sky[3] = kHigh[3];
        // the air's height by the camera's: near the ground sized to the giant models, a bright sky; farther out lower and
        // darker above; from far away a thin shell around the globe, and space
        const double away = std::sqrt(f.eye[0] * f.eye[0] + f.eye[1] * f.eye[1] + f.eye[2] * f.eye[2]) - f.radius;
        auto step = [](double x, double a, double b) { const double k = std::min(std::max((x - a) / (b - a), 0.0), 1.0); return k * k * (3 - 2 * k); };
        const double level = std::log(std::max(away, 1.0) / 50.0) / 0.15, out = step(level, 12.0, 20.5), thin = step(level, 20.5, 24.0);
        const double tall = kHigh[0] + (kHigh[1] - kHigh[0]) * out;
        c.sky[0] = static_cast<float>(tall + (0.022 * f.radius - tall) * thin);
        c.sky[2] = static_cast<float>(kDeep * (1 - thin));
        c.air[1] = 2.0f / static_cast<float>(w);
        c.air[2] = 2.0f / static_cast<float>(h);
        LayerScope layer(Layer::Off);
        ctx->UpdateSubresource(cb, 0, nullptr, &c, 0, 0);
        if (!back) ctx->OMSetRenderTargets(0, nullptr, nullptr);      // the depth is copied, so it may not be in use
        ID3D11ShaderResourceView* z = back ? nullptr : depthNow(ctx, dsv);
        ctx->OMSetRenderTargets(1, &rtv, nullptr);
        ctx->PSSetShaderResources(0, 1, &z);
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
        const bool multi = !back && z && of.SampleDesc.Count > 1;
        ctx->PSSetShader(back ? space : multi ? airMulti[0] : air, nullptr, 0);
        ctx->VSSetConstantBuffers(0, 1, &cb);
        ctx->PSSetConstantBuffers(0, 1, &cb);
        ctx->Draw(3, 0);
        if (multi) {
            ctx->PSSetShader(airMulti[1], nullptr, 0);
            ctx->Draw(3, 0);
        }
        z = nullptr;
        ctx->PSSetShaderResources(0, 1, &z);
    }

    ~Impl() {
        rel(depth); rel(copy); rel(vs); rel(horizon); rel(write); rel(space); rel(air); rel(airMulti[0]); rel(airMulti[1]); rel(cb); rel(solid); rel(over); rel(flat); rel(raster);
    }
};

Sky::Sky() : p_(new Impl) {}
Sky::~Sky() {}
void Sky::reset() { p_.reset(new Impl); }
void Sky::space(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, unsigned w, unsigned h) { p_->draw(ctx, rtv, nullptr, w, h, true); }
void Sky::horizon(ID3D11DeviceContext* ctx, ID3D11DepthStencilView* dsv, unsigned w, unsigned h, float sea) { p_->beyond(ctx, dsv, w, h, sea); }
void Sky::air(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv, unsigned w, unsigned h) { p_->draw(ctx, rtv, dsv, w, h, false); }

}  // namespace globe
}  // namespace c5r
