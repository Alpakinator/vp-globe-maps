// ground.cpp - see c5r/globe/ground.h
// SPDX-License-Identifier: GPL-3.0-or-later
#include "c5r/globe/ground.h"

#include <d3dcompiler.h>

#include <cstring>

#include "c5r/globe/globe.h"

namespace c5r {
namespace globe {
namespace {

const char kHlsl[] = R"(
cbuffer Ground : register(b0) {
    row_major float4x4 cUnproj;     // clip -> offset from the touching point, height, 1
    float4 cEye;                    // the camera there; w the globe's radius
    float4 cEast, cNorth, cUp;      // the globe's axes there
    row_major float4x4 cPicture;    // a point of the unit sphere -> the picture's clip space
    float4 cPEye;                   // the sphere point under the picture's camera; w the horizon's cosine
    float4 cScreen;                 // 2/w, 2/h, the sea's height; w 1 with the fog
    float4 cNet;                    // N
    float4 cFog, cFog2;             // the fog mask's u and v from the lattice place (q, r, 1)
};
#if MULTI
Texture2DMS<float> Depth : register(t0);       // the world is drawn with several samples to a pixel
#else
Texture2D<float> Depth : register(t0);
#endif
Texture2D Picture : register(t1);
Texture2D Fog : register(t2);
SamplerState Smooth : register(s0);

float4 vs(uint i : SV_VertexID) : SV_Position { return float4(i == 1 ? 3 : -1, i == 2 ? 3 : -1, 0, 1); }

static const float PI = 3.14159265358979;
static const float EDGE = 1.10714871779409;
float3 corner(float l, float up) { float a = 2 * PI * l / 5; return float3(0.894427191 * cos(a), 0.894427191 * sin(a), up * 0.447213595); }
// p as a sum of the three corners
float3 parts(float3 p, float3 a, float3 b, float3 c) {
    const float d = dot(a, cross(b, c));
    return float3(dot(p, cross(b, c)), dot(p, cross(c, a)), dot(p, cross(a, b))) / d;
}
float least(float3 g) { return min(g.x, min(g.y, g.z)); }
// CvGlobeNet.h's fromSphere()
float2 latticeOf(float3 p, float N) {
    const float turn = atan2(p.y, p.x) * 5 / (2 * PI);
    const float up = p.z < 0 ? -1 : 1, half_ = p.z < 0 ? 0.5 : 0;
    const float k = floor(turn - half_) + half_;
    int face = p.z < 0 ? 3 : 0;
    float at = p.z < 0 ? k - 0.5 : k - 1;
    float3 g = parts(p, corner(k, up), corner(k + 1, up), float3(0, 0, up));
    if (least(g) < 0) {
        // the belt: of the two triangles over this tenth of a turn the one that holds it
        const float h = floor(turn * 2) * 0.5, s = frac(h) < 0.25 ? 1 : -1;       // h: a corner above (s 1) or below
        const float3 g1 = parts(p, corner(h, s), corner(h + 1, s), corner(h + 0.5, -s));
        const float3 g2 = parts(p, corner(h - 0.5, -s), corner(h + 0.5, -s), corner(h, s));
        const bool first = least(g1) > least(g2);
        g = first ? g1 : g2;
        face = first == (s > 0) ? 2 : 1;                                          // 2: two corners above
        at = s > 0 ? h - 1 : first ? h - 0.5 : h - 1.5;
    }
    g = max(g, 0);
    float s = min(EDGE / (g.x + g.y + g.z), 0.894427191 / max(g.x, max(g.y, g.z)));
    [unroll] for (int i = 0; i < 5; i++) {
        const float3 x = min(g * s, 0.99);
        const float3 a = asin(x), da = g / sqrt(1 - x * x);
        s -= (a.x + a.y + a.z - EDGE) / (da.x + da.y + da.z);
    }
    const float3 w = asin(min(g * s, 1)) / EDGE;
    if (face == 0) return float2(at + w.y, 2 + w.z) * N;
    if (face == 1) return float2(at + w.y, 1 + w.z) * N;
    if (face == 2) return float2(at + 1 - w.x, 2 - w.z) * N;
    return float2(at + w.y + w.z, 1 - w.z) * N;
}
float4 ps(float4 pos : SV_Position) : SV_Target {
    const float depth = 
#if MULTI
        Depth.Load(int2(pos.xy), 0);
#else
        Depth.Load(int3(pos.xy, 0));
#endif
    const float2 ndc = float2(pos.x * cScreen.x - 1, 1 - pos.y * cScreen.y);
    const float4 h = mul(float4(ndc, min(depth, 0.99999), 1), cUnproj);
    const float R = cEye.w;
    const float3 eye = cEye.xyz + float3(0, 0, R);
    float3 at = h.xyz / h.w + float3(0, 0, R);
    const float sea = R + cScreen.z;
    bool sky = depth >= 1;                               // the deep sea has no floor either: the water lies there
    if (sky || dot(at, at) < sea * sea) {
        const float3 d = normalize(at - eye);
        const float b = dot(eye, d), q = b * b - dot(eye, eye) + sea * sea;
        if (q > 0) { at = eye + d * (-b - sqrt(q)); sky = false; }
    }
    const float3 l = normalize(at);
    const float3 p = l.x * cEast.xyz + l.y * cNorth.xyz + l.z * cUp.xyz;
    const float4 on = mul(float4(p, 1), cPicture);
    const float2 uv = on.xy / on.w * float2(0.5, -0.5) + 0.5;
    const float2 dx = ddx(uv), dy = ddy(uv);
    if (sky) discard;
    if (on.w <= 0 || any(uv < 0) || any(uv > 1) || dot(p, cPEye.xyz) < cPEye.w) discard;
    float4 c = Picture.SampleGrad(Smooth, uv, dx, dy);
    if (cScreen.w > 0) {
        const float2 cell = latticeOf(p, cNet.x);
        float2 at_ = float2(dot(float3(cell, 1), cFog.xyz), dot(float3(cell, 1), cFog2.xyz));
        const float turn = 5 * cNet.x * cFog.x;                                 // once around the globe
        at_.x -= floor(at_.x / turn) * turn;
        c *= saturate(1 - Fog.SampleLevel(Smooth, at_, 0).g);
    }
    if (c.a <= 0) discard;
    return c;
}
)";

struct Constants {
    float unproj[16], eye[4], east[4], north[4], up[4], picture[16], pEye[4], screen[4], net[4], fog[4], fog2[4];
};

template <class T> void rel(T*& p) {
    if (p) p->Release();
    p = nullptr;
}
void put(float* o, const GlobeNet::Vec& v, double l) {
    o[0] = static_cast<float>(v.x);
    o[1] = static_cast<float>(v.y);
    o[2] = static_cast<float>(v.z);
    o[3] = static_cast<float>(l);
}

}  // namespace

struct GroundOverlay::Impl {
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps[2] = {};               // [the depth has several samples]
    bool multi = false;
    ID3D11Buffer* cb = nullptr;
    ID3D11BlendState* over = nullptr;
    ID3D11DepthStencilState* flat = nullptr;
    ID3D11RasterizerState* raster = nullptr;
    ID3D11SamplerState* smooth = nullptr;
    ID3D11Texture2D* copy = nullptr;             // the scene's depth, to read
    ID3D11ShaderResourceView* depth = nullptr;
    bool tried = false, ready = false;
    Input last;                                  // of this frame, for the trees
    bool have = false;

    bool make(ID3D11Device* dev) {
        if (tried) return ready;
        tried = true;
        ID3DBlob *v = nullptr, *p = nullptr, *e = nullptr;
        D3DCompile(kHlsl, sizeof(kHlsl) - 1, "globe_ground.hlsl", nullptr, nullptr, "vs", "vs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &v, &e);
        rel(e);
        for (int i = 0; i < 2; ++i) {
            const D3D_SHADER_MACRO mac[] = {{"MULTI", i ? "1" : "0"}, {nullptr, nullptr}};
            D3DCompile(kHlsl, sizeof(kHlsl) - 1, "globe_ground.hlsl", mac, nullptr, "ps", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &p, &e);
            if (e) OutputDebugStringA(static_cast<const char*>(e->GetBufferPointer()));
            rel(e);
            if (p) dev->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &ps[i]);
            rel(p);
        }
        if (v) dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &vs);
        rel(v);
        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth = sizeof(Constants);
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        dev->CreateBuffer(&bd, nullptr, &cb);
        D3D11_BLEND_DESC b = {};
        b.RenderTarget[0].BlendEnable = TRUE;
        b.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
        b.RenderTarget[0].SrcBlend = b.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        b.RenderTarget[0].DestBlend = b.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        b.RenderTarget[0].BlendOp = b.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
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
        D3D11_SAMPLER_DESC s = {};
        s.Filter = D3D11_FILTER_ANISOTROPIC;
        s.MaxAnisotropy = 8;
        s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        s.ComparisonFunc = D3D11_COMPARISON_NEVER;
        s.MaxLOD = D3D11_FLOAT32_MAX;
        dev->CreateSamplerState(&s, &smooth);
        return ready = vs && ps[0] && ps[1] && cb && over && flat && raster && smooth;
    }

    bool copyDepth(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11DepthStencilView* dsv) {
        ID3D11Resource* res = nullptr;
        dsv->GetResource(&res);
        ID3D11Texture2D* t = nullptr;
        if (res) res->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&t));
        rel(res);
        if (!t) return false;
        D3D11_TEXTURE2D_DESC d = {}, c = {};
        t->GetDesc(&d);
        if (copy) copy->GetDesc(&c);
        if (!copy || c.Width != d.Width || c.Height != d.Height || c.Format != d.Format || c.SampleDesc.Count != d.SampleDesc.Count) {
            rel(depth);
            rel(copy);
            d.Usage = D3D11_USAGE_DEFAULT;
            d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            d.MiscFlags = 0;
            D3D11_SHADER_RESOURCE_VIEW_DESC v = {};
            v.Format = DXGI_FORMAT_R32_FLOAT;
            multi = d.SampleDesc.Count > 1;
            v.ViewDimension = multi ? D3D11_SRV_DIMENSION_TEXTURE2DMS : D3D11_SRV_DIMENSION_TEXTURE2D;
            if (!multi) v.Texture2D.MipLevels = 1;
            if (d.Format == DXGI_FORMAT_R32_TYPELESS && SUCCEEDED(dev->CreateTexture2D(&d, nullptr, &copy)))
                dev->CreateShaderResourceView(copy, &v, &depth);
        }
        if (depth) ctx->CopyResource(copy, t);
        t->Release();
        return depth != nullptr;
    }

    void draw(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv, unsigned w, unsigned h, const Input& in) {
        if (!on() || !ctx || !rtv || !dsv || !w || !h || !in.picture) return;
        ID3D11Device* dev = nullptr;
        ctx->GetDevice(&dev);
        if (!dev) return;
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        const bool ok = make(dev) && copyDepth(dev, ctx, dsv);
        dev->Release();
        const Frame& f = frame();
        if (ok) {
            Constants c = {};
            for (int i = 0; i < 16; ++i) c.unproj[i] = static_cast<float>(f.unproj[i]);
            for (int i = 0; i < 3; ++i) c.eye[i] = static_cast<float>(f.eye[i]);
            c.eye[3] = static_cast<float>(f.radius);
            put(c.east, f.east, 0);
            put(c.north, f.north, 0);
            put(c.up, f.up, 0);
            std::memcpy(c.picture, in.sphere, sizeof c.picture);
            std::memcpy(c.pEye, in.eye, sizeof c.pEye);
            c.net[0] = static_cast<float>(f.n);
            c.screen[2] = in.waterZ;
            c.screen[0] = 2.0f / static_cast<float>(w);
            c.screen[1] = 2.0f / static_cast<float>(h);
            if (in.fog && in.fogProj) {
                double x[3], y[3];   // the world places of lattice (0,0), (1,0), (0,1)
                f.place.toWorld(0, 0, x[0], y[0]);
                f.place.toWorld(1, 0, x[1], y[1]);
                f.place.toWorld(0, 1, x[2], y[2]);
                double u[3], v[3];
                for (int i = 0; i < 3; ++i) {
                    u[i] = (x[i] * in.fogProj[0] + in.fogProj[12]) * 0.5 + 0.5;
                    v[i] = 0.5 - (y[i] * in.fogProj[5] + in.fogProj[13]) * 0.5;
                }
                c.fog[0] = static_cast<float>(u[1] - u[0]);
                c.fog[1] = static_cast<float>(u[2] - u[0]);
                c.fog[2] = static_cast<float>(u[0]);
                c.fog2[0] = static_cast<float>(v[1] - v[0]);
                c.fog2[1] = static_cast<float>(v[2] - v[0]);
                c.fog2[2] = static_cast<float>(v[0]);
                c.screen[3] = 1;
            }
            ctx->UpdateSubresource(cb, 0, nullptr, &c, 0, 0);
            pass(ctx, rtv, over, w, h, in);
            have = true;
            last = in;
            last.fog = nullptr;
            // for the trees: the same without the fog, which they put over it themselves
            c.screen[3] = 0;
            ctx->UpdateSubresource(cb, 0, nullptr, &c, 0, 0);
        }
        ctx->OMSetRenderTargets(1, &rtv, dsv);
    }

    void pass(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, ID3D11BlendState* blend, unsigned w, unsigned h, const Input& in) {
            LayerScope layer(Layer::Off);
            ctx->OMSetRenderTargets(1, &rtv, nullptr);
            const float factor[4] = {1, 1, 1, 1};
            ctx->OMSetBlendState(blend, factor, 0xFFFFFFFFu);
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
            ctx->PSSetShader(ps[multi], nullptr, 0);
            ctx->PSSetConstantBuffers(0, 1, &cb);
            ID3D11ShaderResourceView* v[3] = {depth, in.picture, in.fog};
            ctx->PSSetShaderResources(0, 3, v);
            ctx->PSSetSamplers(0, 1, &smooth);
            ctx->Draw(3, 0);
            v[0] = v[1] = v[2] = nullptr;
            ctx->PSSetShaderResources(0, 3, v);
            ID3D11RenderTargetView* none = nullptr;
            ctx->OMSetRenderTargets(1, &none, nullptr);
    }

    ~Impl() {
        rel(vs); rel(ps[0]); rel(ps[1]); rel(cb); rel(over); rel(flat); rel(raster); rel(smooth); rel(depth); rel(copy);
    }
};

namespace { GroundOverlay::Impl* s_now = nullptr; }
GroundOverlay::GroundOverlay() : p_(new Impl) {}
GroundOverlay::~GroundOverlay() { s_now = nullptr; }
void GroundOverlay::reset() { s_now = nullptr; p_.reset(new Impl); }
void GroundOverlay::forTrees(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, unsigned w, unsigned h) {
    if (s_now && s_now->have) s_now->pass(ctx, rtv, nullptr, w, h, s_now->last);
}
void GroundOverlay::draw(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv, unsigned w, unsigned h, const Input& in) {
    p_->have = false;
    s_now = p_.get();
    p_->draw(ctx, rtv, dsv, w, h, in);
}

}  // namespace globe
}  // namespace c5r
