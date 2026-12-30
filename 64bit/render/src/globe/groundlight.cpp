// groundlight.cpp - see c5r/globe/groundlight.h
// SPDX-License-Identifier: GPL-3.0-or-later
#include "c5r/globe/groundlight.h"

#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>

#include "c5r/globe/globe.h"
#include "../../../shell/common/hlsl_ahead.h"
#include "c5r/globe/ahead.h"
#include "c5r/globe/sunground.h"

using Microsoft::WRL::ComPtr;

namespace c5r {
namespace globe {
namespace {

const double kStep = 0.86602540378443864676;   // the height of a triangle of side 1
const int kNear = 512;                          // the side of the piece of ground around a corner, in samples

struct Vertex { float pos[2], sample[2], turn[2]; };
struct Constants { float page[4], ray[4], sun[4], net[4], south[4], north[4]; };

// The rule of the game's own pass: 40 steps toward the sun, each one sample along the longer axis, over ground that
// rises by the sun's height. The south caps' corners lie on one row, the cuts below them; the north caps' above theirs.
const char kHlsl[] = R"(
cbuffer C : register(b0) {
    float4 cPage;    // sample -> page: offset, scale
    float4 cRay;     // world units of a sample step in x, of a height of 1, the rise per world unit, the weight
    float4 cSun;     // the direction of a step, east and north, in samples
    float4 cNet;     // columns between two corners, 1 / that
    float4 cSouth;   // a corner's column, the row of the corners
    float4 cNorth;
};
Texture2D<float4> tHeight : register(t0);
SamplerState sWrap : register(s0);
struct V { float4 pos : SV_Position; float2 at : TEXCOORD0; float2 turn : TEXCOORD1; };

V vs(float2 pos : POSITION, float2 at : TEXCOORD0, float2 turn : TEXCOORD1) {
    V o;
    o.pos = float4(pos, 0.5, 1);
    o.at = at;
    o.turn = turn;
    return o;
}

float height(float2 p) { return tHeight.SampleLevel(sWrap, (float2(p.x, p.y / 0.86602540378) + cPage.xy) * cPage.zw, 0).a; }

float4 ps(V i) : SV_Target {
    // from here on rows are as far apart as columns
    float2 p = float2(i.at.x, i.at.y * 0.86602540378);
    float2 t = normalize(i.turn);
    float2 d = float2(cSun.x * t.x + cSun.y * t.y, cSun.y * t.x - cSun.x * t.y);
    const float rise = length(cSun.xy) * cRay.x * cRay.z;
    float ground = height(p) * cRay.y + cRay.w;
    float lit = 1;
    [loop] for (int k = 0; k < 40; k++) {
        float2 b = p + d;
        // over the middle of a gap: on from the other side of it, a sixth of a turn around its corner
        float4 c = cSouth;
        float way = 1;
        if (b.y > cNorth.y) { c = cNorth; way = -1; }
        if (b.y < cSouth.y || b.y > cNorth.y) {
            float mid = c.x + cNet.x * floor((p.x - c.x) * cNet.y + 0.5);
            float from = p.x - mid, to = b.x - mid;
            if (from * to < 0 && abs(to) < 8) {
                float s = (to > 0 ? 0.86602540378 : -0.86602540378) * way;
                float2 r = float2(to, b.y - c.y);
                b = float2(r.x * 0.5 - r.y * s, r.x * s + r.y * 0.5) + float2(mid, c.y);
                d = float2(d.x * 0.5 - d.y * s, d.x * s + d.y * 0.5);
            }
        }
        p = b;
        ground += rise;
        float h = height(p);
        if (ground < h * cRay.y) lit = min(lit, 1 - saturate((h * 255 - 64) / 96));
    }
    return (1 - lit) * abs(cRay.w);
}

// The game's own filter over the materials' heights; its normal maps count x to the west.
float4 relief(V i) : SV_Target {
    const float2 uv = float2(i.pos.xy) * cPage.xy;
    float3 a, b, c;    // the rows above, through and below
    a.x = tHeight.SampleLevel(sWrap, uv + cPage.xy * float2(-1, -1), 0).r;
    a.y = tHeight.SampleLevel(sWrap, uv + cPage.xy * float2(0, -1), 0).r;
    a.z = tHeight.SampleLevel(sWrap, uv + cPage.xy * float2(1, -1), 0).r;
    b.x = tHeight.SampleLevel(sWrap, uv + cPage.xy * float2(-1, 0), 0).r;
    b.z = tHeight.SampleLevel(sWrap, uv + cPage.xy * float2(1, 0), 0).r;
    c.x = tHeight.SampleLevel(sWrap, uv + cPage.xy * float2(-1, 1), 0).r;
    c.y = tHeight.SampleLevel(sWrap, uv + cPage.xy * float2(0, 1), 0).r;
    c.z = tHeight.SampleLevel(sWrap, uv + cPage.xy * float2(1, 1), 0).r;
    const float x = (a.x + 2 * b.x + c.x - a.z - 2 * b.z - c.z) * cPage.z * -1;
    const float y = (a.x + 2 * a.y + a.z - c.x - 2 * c.y - c.z) * cPage.z;
    // Not turned to north as the ground is: a material has a grain, and light across the grain is darker than light along
    // it (snow by a seventh), so turned, one snow field had two brightnesses with a straight line where the net is cut.
    const float3 n = normalize(float3(x, y, 4));
    return float4(n * 0.5 + 0.5, 0);
}

Texture2D tPaint : register(t0);
float4 whole(uint i : SV_VertexID) : SV_Position { return float4(i == 1 ? 3 : -1, i == 2 ? 3 : -1, 0, 1); }
float4 gild(float4 pos : SV_Position) : SV_Target {
    float4 c = tPaint.Load(int3(pos.xy, 0));
    const float warm = smoothstep(0.02, 0.25, (c.r - c.b) / max(max(c.r, c.g), 0.02));
    c.rgb *= lerp(1, float3(1.05, 1.01, 0.89), warm * cRay.x);
    return c;
}
)";

Status hr(HRESULT h, const char* what) { return SUCCEEDED(h) ? Status::Ok() : Status::fail(Err::Device, std::string("ground paint: ") + what + " failed"); }

const char* const kEntry[5] = {"vs", "ps", "relief", "whole", "gild"};

}  // namespace

void groundPaintAhead() {
    for (int k = 0; k < 5; ++k)
        hlslahead::Ahead(&D3DCompile, kHlsl, sizeof(kHlsl) - 1, "globe_groundlight.hlsl", nullptr, kEntry[k], k % 3 ? "ps_5_0" : "vs_5_0");
}

bool groundLight(const heightfield::HeightGrid& g, int originX, int originY, uint32_t gridW, uint32_t gridH, GroundLight& out) {
    float c, s;
    out = GroundLight();
    if (!groundTurn(g, originX, originY, c, s)) return false;
    out.n = announced();
    out.originX = originX;
    out.originY = originY;
    out.gridW = gridW;
    out.gridH = gridH;
    out.ground = &g;
    out.turn.resize(static_cast<size_t>(gridW) * gridH * 2);
    const bool sun = sunOnGround();
    out.level = sun;
    for (uint32_t j = 0; j < gridH; ++j)
        for (uint32_t i = 0; i < gridW; ++i) {
            float* t = &out.turn[(static_cast<size_t>(j) * gridW + i) * 2];
            groundTurn(g, originX - 1.0 + i, originY - 1.0 + j, t[0], t[1]);
        }
    return out.n > 0;
}

void GroundLight::turnNormals(std::vector<float>& normals) const {
    for (size_t i = 0; i * 2 < turn.size() && i * 3 + 2 < normals.size(); ++i) {
        float* v = &normals[i * 3];
        const float x = v[0], y = v[1], c = turn[i * 2], s = turn[i * 2 + 1];
        v[0] = x * c - y * s;
        v[1] = x * s + y * c;
        if (level) {
            v[0] = v[1] = 0;
            v[2] = 1;
        }
    }
}

struct GroundPaint::Impl {
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps, relief;
    ComPtr<ID3D11VertexShader> all;
    ComPtr<ID3D11PixelShader> gild;
    ComPtr<ID3D11Texture2D> before;      // the paint before it was gilded
    ComPtr<ID3D11ShaderResourceView> beforeView;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11Buffer> cb;
};

GroundPaint::~GroundPaint() { delete p_; }

// The programs, and the tile's grid with its turns.
Status GroundPaint::begin(ID3D11DeviceContext* ctx, const GroundLight& light, unsigned& indices) {
    ComPtr<ID3D11Device> dev;
    ctx->GetDevice(&dev);
    if (!p_) {
        std::unique_ptr<Impl> p(new Impl);
        ComPtr<ID3DBlob> v, q, f, a, c, e;
        ComPtr<ID3DBlob>* const code[5] = {&v, &q, &f, &a, &c};
        for (int k = 0; k < 5; ++k)
            if (FAILED(hlslahead::Compile(&D3DCompile, kHlsl, sizeof(kHlsl) - 1, "globe_groundlight.hlsl", nullptr, kEntry[k], k % 3 ? "ps_5_0" : "vs_5_0",
                                          code[k]->ReleaseAndGetAddressOf(), e.ReleaseAndGetAddressOf())))
                return Status::fail(Err::Device, std::string("ground paint: D3DCompile: ") + (e ? static_cast<const char*>(e->GetBufferPointer()) : ""));
        C5R_TRY(hr(dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &p->vs), "CreateVertexShader"));
        C5R_TRY(hr(dev->CreatePixelShader(q->GetBufferPointer(), q->GetBufferSize(), nullptr, &p->ps), "CreatePixelShader"));
        C5R_TRY(hr(dev->CreatePixelShader(f->GetBufferPointer(), f->GetBufferSize(), nullptr, &p->relief), "CreatePixelShader (relief)"));
        C5R_TRY(hr(dev->CreateVertexShader(a->GetBufferPointer(), a->GetBufferSize(), nullptr, &p->all), "CreateVertexShader (gild)"));
        C5R_TRY(hr(dev->CreatePixelShader(c->GetBufferPointer(), c->GetBufferSize(), nullptr, &p->gild), "CreatePixelShader (gild)"));
        const D3D11_INPUT_ELEMENT_DESC el[3] = {{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                                {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                                {"TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0}};
        C5R_TRY(hr(dev->CreateInputLayout(el, 3, v->GetBufferPointer(), v->GetBufferSize(), &p->layout), "CreateInputLayout"));
        D3D11_BUFFER_DESC d = {};
        d.ByteWidth = sizeof(Constants);
        d.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        C5R_TRY(hr(dev->CreateBuffer(&d, nullptr, &p->cb), "CreateBuffer"));
        p_ = p.release();
    }
    const uint32_t gw = light.gridW, gh = light.gridH;
    std::vector<Vertex> v(static_cast<size_t>(gw) * gh);
    for (uint32_t j = 0; j < gh; ++j)
        for (uint32_t i = 0; i < gw; ++i) {
            Vertex& o = v[static_cast<size_t>(j) * gw + i];
            o.pos[0] = static_cast<float>(2.0 * i / (gw - 1) - 1);
            o.pos[1] = static_cast<float>(1 - 2.0 * j / (gh - 1));
            o.sample[0] = static_cast<float>(light.originX - 1 + static_cast<int>(i));
            o.sample[1] = static_cast<float>(light.originY - 1 + static_cast<int>(j));
            std::memcpy(o.turn, &light.turn[(static_cast<size_t>(j) * gw + i) * 2], 8);
        }
    std::vector<uint16_t> ix;
    ix.reserve(static_cast<size_t>(gw - 1) * (gh - 1) * 6);
    for (uint32_t j = 0; j + 1 < gh; ++j)
        for (uint32_t i = 0; i + 1 < gw; ++i) {
            const uint16_t a = static_cast<uint16_t>(j * gw + i), b = static_cast<uint16_t>(a + gw);
            const uint16_t q[6] = {a, static_cast<uint16_t>(a + 1), b, b, static_cast<uint16_t>(a + 1), static_cast<uint16_t>(b + 1)};
            ix.insert(ix.end(), q, q + 6);
        }
    ComPtr<ID3D11Buffer> vb, ib;
    D3D11_BUFFER_DESC d = {};
    d.Usage = D3D11_USAGE_IMMUTABLE;
    d.ByteWidth = static_cast<UINT>(v.size() * sizeof(Vertex));
    d.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA init = {v.data(), 0, 0};
    C5R_TRY(hr(dev->CreateBuffer(&d, &init, &vb), "CreateBuffer (points)"));
    d.ByteWidth = static_cast<UINT>(ix.size() * 2);
    d.BindFlags = D3D11_BIND_INDEX_BUFFER;
    init.pSysMem = ix.data();
    C5R_TRY(hr(dev->CreateBuffer(&d, &init, &ib), "CreateBuffer (triangles)"));

    indices = static_cast<unsigned>(ix.size());
    const UINT stride = sizeof(Vertex), off = 0;
    ctx->VSSetConstantBuffers(0, 1, p_->cb.GetAddressOf());
    ctx->PSSetConstantBuffers(0, 1, p_->cb.GetAddressOf());
    ctx->IASetVertexBuffers(0, 1, vb.GetAddressOf(), &stride, &off);
    ctx->IASetIndexBuffer(ib.Get(), DXGI_FORMAT_R16_UINT, 0);
    ctx->IASetInputLayout(p_->layout.Get());
    ctx->VSSetShader(p_->vs.Get(), nullptr, 0);
    return Status::Ok();
}

Status GroundPaint::relief(ID3D11DeviceContext* ctx, const GroundLight& light, ID3D11ShaderResourceView* heights, const float step[2], float strength) {
    unsigned indices = 0;
    C5R_TRY(begin(ctx, light, indices));
    Constants k = {};
    k.page[0] = step[0];
    k.page[1] = step[1];
    k.page[2] = strength;   // half of it, times two
    ctx->UpdateSubresource(p_->cb.Get(), 0, nullptr, &k, 0, 0);
    ctx->PSSetShaderResources(0, 1, &heights);
    ctx->PSSetShader(p_->relief.Get(), nullptr, 0);
    ctx->DrawIndexed(indices, 0, 0);
    return Status::Ok();
}

Status GroundPaint::gild(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* paint, float much) {
    if (!p_ || !paint) return Status::Ok();
    D3D11_RENDER_TARGET_VIEW_DESC r = {};
    paint->GetDesc(&r);
    ComPtr<ID3D11Resource> to;
    ComPtr<ID3D11Texture2D> tex;
    paint->GetResource(&to);
    if (r.ViewDimension != D3D11_RTV_DIMENSION_TEXTURE2D || r.Texture2D.MipSlice || FAILED(to.As(&tex))) return Status::Ok();
    ComPtr<ID3D11Device> dev;
    ctx->GetDevice(&dev);
    D3D11_TEXTURE2D_DESC d = {}, was = {};
    tex->GetDesc(&d);
    if (p_->before) p_->before->GetDesc(&was);
    if (was.Width != d.Width || was.Height != d.Height || was.Format != d.Format) {     // a paint can't be read while it is painted
        d.MipLevels = d.ArraySize = 1;
        d.Usage = D3D11_USAGE_DEFAULT;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        d.CPUAccessFlags = d.MiscFlags = 0;
        D3D11_SHADER_RESOURCE_VIEW_DESC s = {};
        s.Format = r.Format;
        s.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        s.Texture2D.MipLevels = 1;
        C5R_TRY(hr(dev->CreateTexture2D(&d, nullptr, p_->before.ReleaseAndGetAddressOf()), "CreateTexture2D (gild)"));
        C5R_TRY(hr(dev->CreateShaderResourceView(p_->before.Get(), &s, p_->beforeView.ReleaseAndGetAddressOf()), "CreateShaderResourceView (gild)"));
    }
    ID3D11RenderTargetView* none = nullptr;
    ctx->OMSetRenderTargets(1, &none, nullptr);
    ctx->CopySubresourceRegion(p_->before.Get(), 0, 0, 0, 0, tex.Get(), 0, nullptr);
    Constants k = {};
    k.ray[0] = much;
    ctx->UpdateSubresource(p_->cb.Get(), 0, nullptr, &k, 0, 0);
    ctx->OMSetRenderTargets(1, &paint, nullptr);
    ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    ctx->PSSetShaderResources(0, 1, p_->beforeView.GetAddressOf());
    ctx->PSSetConstantBuffers(0, 1, p_->cb.GetAddressOf());
    ctx->IASetInputLayout(nullptr);
    ctx->VSSetShader(p_->all.Get(), nullptr, 0);
    ctx->PSSetShader(p_->gild.Get(), nullptr, 0);
    ctx->Draw(3, 0);
    ctx->OMSetRenderTargets(1, &none, nullptr);
    ID3D11ShaderResourceView* no = nullptr;
    ctx->PSSetShaderResources(0, 1, &no);
    return Status::Ok();
}

Status GroundPaint::shadow(ID3D11DeviceContext* ctx, const GroundLight& light, const ShadowInputs& in) {
    unsigned indices = 0;
    C5R_TRY(begin(ctx, light, indices));
    ComPtr<ID3D11Device> dev;
    ctx->GetDevice(&dev);
    const int n = light.n, m = GlobeNet::MARGIN;
    const uint32_t gw = light.gridW, gh = light.gridH;
    const double south = 64.0 * (n + m) + 128, north = 64.0 * (2 * n + m) + 128, between = 64.0 * n;
    const double southX = 32.0 * (n + m) + 32, northX = 32.0 * (2 * n + m) + 32;
    Constants k = {};
    // Beside a corner a ray may end far from where the page of heights still has ground: a piece of its own.
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11ShaderResourceView> own;
    const double midX = light.originX + gw * 0.5, midY = light.originY + gh * 0.5;
    for (int cap = 0; cap < 2; ++cap) {
        const double y = cap ? north : south, x0 = cap ? northX : southX;
        const double x = x0 + between * std::floor((midX - x0) / between + 0.5);
        if (std::fabs(midX - x) > 150 || std::fabs(midY - y) > 150) continue;
        const heightfield::HeightGrid& g = *light.ground;
        const int W = static_cast<int>(g.samplesX), H = static_cast<int>(g.samplesY);
        const int fromX = static_cast<int>(x) - kNear / 2, fromY = static_cast<int>(y) - kNear / 2;
        std::vector<uint8_t> h(static_cast<size_t>(kNear) * kNear);
        for (int j = 0; j < kNear; ++j) {
            const uint16_t* row = &g.h[static_cast<size_t>(std::min(std::max(fromY + j, 0), H - 1)) * W];
            for (int i = 0; i < kNear; ++i) h[static_cast<size_t>(j) * kNear + i] = static_cast<uint8_t>(row[((fromX + i) % W + W) % W] >> 8);
        }
        D3D11_TEXTURE2D_DESC d = {};
        d.Width = d.Height = kNear;
        d.MipLevels = d.ArraySize = 1;
        d.Format = DXGI_FORMAT_A8_UNORM;
        d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_IMMUTABLE;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA init = {h.data(), static_cast<UINT>(kNear), 0};
        C5R_TRY(hr(dev->CreateTexture2D(&d, &init, &tex), "CreateTexture2D"));
        C5R_TRY(hr(dev->CreateShaderResourceView(tex.Get(), nullptr, &own), "CreateShaderResourceView"));
        k.page[0] = static_cast<float>(-fromX);
        k.page[1] = static_cast<float>(-fromY);
        k.page[2] = k.page[3] = 1.0f / kNear;
        break;
    }
    if (!own) {
        k.page[0] = in.offset[0];
        k.page[1] = in.offset[1];
        k.page[2] = in.texel[0];
        k.page[3] = in.texel[1];
    }
    k.ray[0] = in.scale[0];
    k.ray[1] = 255 * in.scale[2];
    k.ray[2] = 0.314485461f;
    k.ray[3] = 1.0f / static_cast<float>(std::max(1u, in.draws));
    const float longer = std::max(std::fabs(in.sun[0]), std::fabs(in.sun[1]));
    k.sun[0] = in.sun[0] / longer;
    k.sun[1] = static_cast<float>(in.sun[1] / longer * kStep);
    k.net[0] = static_cast<float>(between);
    k.net[1] = static_cast<float>(1 / between);
    k.south[0] = static_cast<float>(southX);
    k.south[1] = static_cast<float>(south * kStep);
    k.north[0] = static_cast<float>(northX);
    k.north[1] = static_cast<float>(north * kStep);

    ctx->UpdateSubresource(p_->cb.Get(), 0, nullptr, &k, 0, 0);
    ID3D11ShaderResourceView* t = own ? own.Get() : in.heightPage;
    ctx->PSSetShaderResources(0, 1, &t);
    ctx->PSSetShader(p_->ps.Get(), nullptr, 0);
    for (uint32_t i = 0; i < in.draws; ++i) ctx->DrawIndexed(indices, 0, 0);
    ID3D11ShaderResourceView* none = nullptr;
    ctx->PSSetShaderResources(0, 1, &none);
    return Status::Ok();
}

}  // namespace globe
}  // namespace c5r
