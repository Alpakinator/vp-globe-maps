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
    float4 cPEast, cPNorth, cPUp;   // the picture's axes; cPEast.w N, cPNorth.w the sea's height, cPUp.w 1 with the grid
    float4 cWindow;                 // the picture's scale and offset
    float4 cScreen;                 // 2/w, 2/h; w 1 with the fog
    float4 cFog, cFog2;             // the fog mask's u and v from the lattice place (q, r, 1)
};
Texture2D<float> Depth : register(t0);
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
// how far a lattice point is from the nearest side of its cell, in steps between cells
float toSide(float2 at) {
    float3 c = float3(at, -at.x - at.y), n = round(c), d = abs(n - c);
    if (d.x > d.y && d.x > d.z) n.x = -n.y - n.z;
    else if (d.y > d.z) n.y = -n.x - n.z;
    const float2 o = at - n.xy;
    const float2 v = float2(o.x + 0.5 * o.y, 0.8660254 * o.y);
    return 0.5 - max(abs(v.x), max(abs(0.5 * v.x + 0.8660254 * v.y), abs(0.5 * v.x - 0.8660254 * v.y)));
}

float4 ps(float4 pos : SV_Position) : SV_Target {
    const float depth = Depth.Load(int3(pos.xy, 0));
    const float2 ndc = float2(pos.x * cScreen.x - 1, 1 - pos.y * cScreen.y);
    const float4 h = mul(float4(ndc, min(depth, 0.99999), 1), cUnproj);
    const float R = cEye.w;
    const float3 eye = cEye.xyz + float3(0, 0, R);
    float3 at = h.xyz / h.w + float3(0, 0, R);
    const float sea = R + cPNorth.w;
    bool sky = depth >= 1;                               // the deep sea has no floor either: the water lies there
    if (sky || dot(at, at) < sea * sea) {
        const float3 d = normalize(at - eye);
        const float b = dot(eye, d), q = b * b - dot(eye, eye) + sea * sea;
        if (q > 0) { at = eye + d * (-b - sqrt(q)); sky = false; }
    }
    const float3 l = normalize(at);
    const float3 p = l.x * cEast.xyz + l.y * cNorth.xyz + l.z * cUp.xyz;
    const float2 flat_ = float2(dot(p, cPEast.xyz), dot(p, cPNorth.xyz)) * R;
    const float2 uv = (flat_ * cWindow.xy + cWindow.zw) * float2(0.5, -0.5) + 0.5;
    const float2 dx = ddx(uv), dy = ddy(uv);
    const float step_ = 0.7071 * length(fwidth(p)) * R / 64;                      // a pixel, in steps between cells
    if (sky) discard;
    float4 c = 0;
    if (all(uv > 0) && all(uv < 1) && dot(p, cPUp.xyz) > 0) c = Picture.SampleGrad(Smooth, uv, dx, dy);
    const float2 cell = latticeOf(p, cPEast.w);
    if (cPUp.w > 0) {
        const float side = toSide(cell);
        const float wide = 0.05, soft = max(wide, step_);
        const float a = 0.30 * saturate(1 - side / soft) * (wide / soft) * saturate(1.6 - step_ * 6);
        c += float4(a, a, a, a) * (1 - c.a);
    }
    if (cScreen.w > 0) {
        float2 at_ = float2(dot(float3(cell, 1), cFog.xyz), dot(float3(cell, 1), cFog2.xyz));
        const float turn = 5 * cPEast.w * cFog.x;                                 // once around the globe
        at_.x -= floor(at_.x / turn) * turn;
        c *= saturate(1 - Fog.SampleLevel(Smooth, at_, 0).g);
    }
    if (c.a <= 0) discard;
    return c;
}
)";

struct Constants {
    float unproj[16], eye[4], east[4], north[4], up[4], pEast[4], pNorth[4], pUp[4], window[4], screen[4], fog[4], fog2[4];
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
    ID3D11PixelShader* ps = nullptr;
    ID3D11Buffer* cb = nullptr;
    ID3D11BlendState* over = nullptr;
    ID3D11DepthStencilState* flat = nullptr;
    ID3D11RasterizerState* raster = nullptr;
    ID3D11SamplerState* smooth = nullptr;
    ID3D11Texture2D* copy = nullptr;             // the scene's depth, to read
    ID3D11ShaderResourceView* depth = nullptr;
    bool tried = false, ready = false;

    bool make(ID3D11Device* dev) {
        if (tried) return ready;
        tried = true;
        ID3DBlob *v = nullptr, *p = nullptr, *e = nullptr;
        D3DCompile(kHlsl, sizeof(kHlsl) - 1, "globe_ground.hlsl", nullptr, nullptr, "vs", "vs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &v, &e);
        rel(e);
        D3DCompile(kHlsl, sizeof(kHlsl) - 1, "globe_ground.hlsl", nullptr, nullptr, "ps", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &p, &e);
        if (e) OutputDebugStringA(static_cast<const char*>(e->GetBufferPointer()));
        rel(e);
        if (v) dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &vs);
        if (p) dev->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &ps);
        rel(v);
        rel(p);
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
        return ready = vs && ps && cb && over && flat && raster && smooth;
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
        if (!copy || c.Width != d.Width || c.Height != d.Height || c.Format != d.Format) {
            rel(depth);
            rel(copy);
            d.Usage = D3D11_USAGE_DEFAULT;
            d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            d.MiscFlags = 0;
            D3D11_SHADER_RESOURCE_VIEW_DESC v = {};
            v.Format = DXGI_FORMAT_R32_FLOAT;
            v.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            v.Texture2D.MipLevels = 1;
            if (d.Format == DXGI_FORMAT_R32_TYPELESS && SUCCEEDED(dev->CreateTexture2D(&d, nullptr, &copy)))
                dev->CreateShaderResourceView(copy, &v, &depth);
        }
        if (depth) ctx->CopyResource(copy, t);
        t->Release();
        return depth != nullptr;
    }

    void draw(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv, unsigned w, unsigned h, const Input& in) {
        if (!on() || !ctx || !rtv || !dsv || !w || !h || !(in.grid || in.picture)) return;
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
            const GlobeNet::Vec up = GlobeNet::toSphere(f.n, in.q, in.r);
            GlobeNet::Vec e = GlobeNet::vec(-up.y, up.x, 0);
            if (GlobeNet::dot(e, e) < 1e-16) e = GlobeNet::vec(0, 1, 0);
            e = GlobeNet::unit(e);
            put(c.pEast, e, f.n);
            put(c.pNorth, GlobeNet::cross(up, e), in.waterZ);
            put(c.pUp, up, in.grid ? 1 : 0);
            c.window[0] = in.sx;
            c.window[1] = in.sy;
            c.window[2] = in.tx;
            c.window[3] = in.ty;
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
            LayerScope layer(Layer::Off);
            ctx->UpdateSubresource(cb, 0, nullptr, &c, 0, 0);
            ctx->OMSetRenderTargets(1, &rtv, nullptr);
            const float factor[4] = {1, 1, 1, 1};
            ctx->OMSetBlendState(over, factor, 0xFFFFFFFFu);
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
            ctx->PSSetShader(ps, nullptr, 0);
            ctx->PSSetConstantBuffers(0, 1, &cb);
            ID3D11ShaderResourceView* v[3] = {depth, in.picture, in.fog};
            ctx->PSSetShaderResources(0, 3, v);
            ctx->PSSetSamplers(0, 1, &smooth);
            ctx->Draw(3, 0);
            v[0] = v[1] = v[2] = nullptr;
            ctx->PSSetShaderResources(0, 3, v);
        }
        ctx->OMSetRenderTargets(1, &rtv, dsv);
    }

    ~Impl() {
        rel(vs); rel(ps); rel(cb); rel(over); rel(flat); rel(raster); rel(smooth); rel(depth); rel(copy);
    }
};

GroundOverlay::GroundOverlay() : p_(new Impl) {}
GroundOverlay::~GroundOverlay() {}
void GroundOverlay::reset() { p_.reset(new Impl); }
void GroundOverlay::draw(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv, unsigned w, unsigned h, const Input& in) {
    p_->draw(ctx, rtv, dsv, w, h, in);
}

}  // namespace globe
}  // namespace c5r
