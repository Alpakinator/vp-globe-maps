// sunground.cpp - see c5r/globe/sunground.h
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../../shell/common/hlsl_ahead.h"
#include "c5r/globe/ahead.h"
#include "c5r/globe/sunground.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "../../../shell/common/globe_hlsl.h"
#include "c5r/globe/bend.h"

namespace c5r {
namespace globe {
namespace {

#include "inverse.inl"

const float kSun[3] = {0.433013f, -0.25f, 0.866025f};   // the direction of the game's painted shadows
const int kCoarse = 2;                                   // samples of the height field to a texel
const int kSky = 4; const char kSkyText[] = "4";                                // and to one of what the ground hides of the sky
const int kBlock = 8;                                    // and to a block of the picture of the highest ground around

const char kHead[] = R"(
cbuffer Sun : register(b0) {
    row_major float4x4 cUnproj;     // clip -> offset from the touching point, height, 1
    float4 cEye;                    // the camera there; w the globe's radius
    float4 cEast, cNorth, cUp;      // the globe's axes there; cEast.w the ball's radius, cUp.w an angle on the globe per one on it (globe_flat.h)
    float4 cScreen;                 // 2/w, 2/h; z 1 with the fog; w how much deeper than the game paints (0: as it paints)
    float4 cNet;                    // N, the margin's rows, world units of the height 1, the shadow's first step up
    float4 cSun;                    // to the sun in the middle of the view; w the rise per world unit
    float4 cField;                  // 1 / samples in x and y; plots in x and y
    float4 cFog, cFog2;             // the fog mask's u and v from the lattice place (q, r, 1)
};
#if MULTI
Texture2DMS<float> Depth : register(t0);
#else
Texture2D<float> Depth : register(t0);
#endif
Texture2D<float> Height : register(t1);
Texture2D Fog : register(t2);
Texture2D<uint> Style : register(t3);
TextureCube Lit[5] : register(t4);
TextureCube Shade[5] : register(t9);
Texture2D<float> Highest : register(t14); // in a block of 8 samples and the eight blocks around it
Texture2D<float2> Slope : register(t15);  // the painter's own normals, every other sample
Texture2D<float> Sky : register(t16);     // hidden(), made once for the map
SamplerState Wrap : register(s0);       // around in x
SamplerState Smooth : register(s1);

float4 vs(uint i : SV_VertexID) : SV_Position { return float4(i == 1 ? 3 : -1, i == 2 ? 3 : -1, 0, 1); }
)";

const char kRest[] = R"(
static const float SOFT = 0.3;               // world units of height
static const float ROW = 0.86602540378;     // between two rows of samples, in columns
float height(float2 p) { return Height.SampleLevel(Wrap, (float2(p.x, p.y / ROW) + 0.5) * cField.xy, 0); }

float3 light(TextureCube cube, float3 n) { return cube.SampleLevel(Smooth, n, 0).rgb; }

float2 sampleAt(float2 cell) { const float Y = cell.y + cNet.y; return float2(64 * (cell.x + Y * 0.5) + 32, (64 * Y + 128) * ROW); }

float highest(float2 p) {
    const float around = cField.z * 8, x = floor((p.x + 0.5) / 8);
    return Highest.Load(int3(x - floor(x / around) * around, clamp(floor((p.y / ROW + 0.5) / 8), 0, cField.w * 8 - 1), 0));
}

// 0 where the player has never been: what stands there casts no shadow on what they know
float seen(float2 p) {
    if (cScreen.z == 0) return 1;
    const float Y = (p.y / ROW - 128) / 64;
    const float3 cell = float3((p.x - 32) / 64 - Y * 0.5, Y - cNet.y, 1);
    float2 at = float2(dot(cell, cFog.xyz), dot(cell, cFog2.xyz));
    const float turn = 5 * cNet.x * cFog.x;
    at.x -= floor(at.x / turn) * turn;
    return saturate((Fog.SampleLevel(Smooth, at, 0).r - 0.6) / 0.35);
}

// how near (the cosine) the next of the twelve tiles with five sides is
float five(float3 on) {
    const float up = on.z < 0 ? -1 : 1, half_ = on.z < 0 ? 0.5 : 0;
    return max(abs(on.z), dot(on, corner(round(atan2(on.y, on.x) * 5 / (2 * PI) - half_) + half_, up)));
}

// The rule of the game's own pass (groundlight.cpp): 40 steps toward the sun over ground that rises by the sun's height;
// only high ground casts. The net goes on past its cuts far enough for that, but not around a tile with five sides:
// there no flat piece holds all of its surroundings, and the ray goes over the sphere itself.
float shaded(float2 p, float2 d, float3 on, float3 way) {
    const float reach = 1.1180;
    d *= reach / max(length(d), 1e-4);
    const float rise = reach * cSun.w;
    const float start = height(p) * cNet.z + cNet.w;
    float lit = 1;
    const bool round_ = five(on) > cos(100 / cEye.w);
    const float3 step_ = normalize(way) * (reach / cEye.w);
    // eight steps at a time, and only where something near them is high enough
    [loop] for (int e = 0; e < 5; e++) {
        const float mid = e * 8 + 4.5;
        const float3 there = normalize(on + step_ * mid);
        float2 at = p + d * mid;
        [branch] if (round_) at = sampleAt(latticeOf(there, cNet.x));
        const float top = highest(at);
        [branch] if ((top * 255 > 64 && top * cNet.z > start + rise * (e * 8 + 1)) || (round_ && five(there) > cos(16 / cEye.w))) {
            [loop] for (int k = e * 8 + 1; k <= e * 8 + 8; k++) {
                float2 q = p + d * k;
                [branch] if (round_) q = sampleAt(latticeOf(normalize(on + step_ * k), cNet.x));
                const float h = height(q);
                // the game's rule is yes or no; this is soft where a shadow ends, and where the walk does
                float under = saturate((h * cNet.z - start - rise * k) / SOFT) * saturate((41 - k) / 3.0) * saturate((h * 255 - 64) / 96);
                [branch] if (under > 0) under *= seen(q);
                lit = min(lit, 1 - under);
            }
        }
    }
    return 1 - lit;
}

// How much of the sky the ground around takes away: 0 on open or level ground, more in valleys and at a mountain's foot.
float hidden(float2 p, float3 on, float3 x, float3 y) {
    const bool round_ = five(on) > cos(100 / cEye.w);
    const float start = height(p) * cNet.z;
    float sum = 0;
    [loop] for (int i = 0; i < 6; i++) {
        const float a = (i + 0.25) * PI / 3;
        const float2 d = float2(cos(a), sin(a));
        float steep = 0;
        [loop] for (int k = 0; k < 4; k++) {
            const float far = 5 * exp2(k);
            float2 q = p + d * far;
            [branch] if (round_) q = sampleAt(latticeOf(normalize(on + (x * d.x + y * d.y) * (far / cEye.w)), cNet.x));
            steep = max(steep, (height(q) * cNet.z - start) / far);
        }
        sum += steep * steep / (1 + steep * steep);
    }
    return sum / 6;
}

float4 sky(float4 pos : SV_Position) : SV_Target {
    const float2 s = pos.xy * SKY - 0.5;
    const float Y = (s.y - 128) / 64;
    const float2 cell = float2((s.x - 32) / 64 - Y * 0.5, Y - cNet.y);
    const float3 on = toSphere(cell, cNet.x), ahead = toSphere(cell + float2(0.02, 0), cNet.x);
    const float3 x = normalize(ahead - on * dot(ahead, on));
    return hidden(float2(s.x, s.y * ROW), on, x, cross(on, x));
}

float4 ps(float4 pos : SV_Position
#if MULTI
    , out uint those : SV_Coverage
#endif
) : SV_Target {
#if MULTI
    // on a mountain's outline some of a pixel's samples are sky: those are left as they are
    float depth = 1;
    uint w, h_, count;
    Depth.GetDimensions(w, h_, count);
    those = 0;
    [loop] for (uint i = 0; i < count; i++) {
        const float z = Depth.Load(int2(pos.xy), i);
        if (z < 1) {
            if (!those) depth = z;
            those |= 1u << i;
        }
    }
#else
    const float depth = Depth.Load(int3(pos.xy, 0));
#endif
    if (depth >= 1) discard;
    const float N = cNet.x;
    const float4 h = mul(float4(pos.x * cScreen.x - 1, 1 - pos.y * cScreen.y, depth, 1), cUnproj);
    const float3 l = normalize(h.xyz / h.w + float3(0, 0, cEast.w));
    const float3 on = turned(l.x * cEast.xyz + l.y * cNorth.xyz + l.z * cUp.xyz, cUp.xyz, cUp.w);
    const float2 cell = latticeOf(on, N);

    const float2 p = sampleAt(cell);
    const uint style = Style.Load(int3(fmod(floor(p.x / 64) + cField.z, cField.z), floor(cell.y + cNet.y + 2), 0));
    if (style < 1 || style > 5) discard;
    float unseen = 0;               // what was never seen gives nothing away
    if (cScreen.z > 0) {
        float2 at = float2(dot(float3(cell, 1), cFog.xyz), dot(float3(cell, 1), cFog2.xyz));
        const float turn = 5 * N * cFog.x;
        at.x -= floor(at.x / turn) * turn;
        unseen = saturate(Fog.SampleLevel(Smooth, at, 0).g);
        if (unseen >= 1) discard;
    }

    // the flat map's axes here, on the sphere
    const float3 ahead = toSphere(cell + float2(0.02, 0), N);
    const float3 x = normalize(ahead - on * dot(ahead, on)), y = cross(on, x);
    // the slope of the ground, on the flat map: the painter's, which no other way over the heights comes near enough
    const float2 slope = Slope.SampleLevel(Wrap, (float2(p.x, p.y / ROW) + 1) * cField.xy, 0);
    const float3 n = normalize(float3(slope, sqrt(saturate(1 - dot(slope, slope)))));
    const float3 world = n.x * x + n.y * y + n.z * on;
    const float3 was = float3(0, 0, 1);     // it was painted as if it were level (GroundLight::level)
    // as it is lit now
    const float3 now = sunward(world, on), sx = sunward(x, on), sy = sunward(y, on);
    const float2 to = float2(dot(sx, cSun.xyz), dot(sy, cSun.xyz));
    const float dark = shaded(p, to, on, x * to.x + y * to.y);

    float3 a = 1, b = 1, c = 1;
    [forcecase] switch (style) {
    case 1: a = light(Lit[0], was); b = light(Lit[0], now); c = light(Shade[0], now); break;
    case 2: a = light(Lit[1], was); b = light(Lit[1], now); c = light(Shade[1], now); break;
    case 3: a = light(Lit[2], was); b = light(Lit[2], now); c = light(Shade[2], now); break;
    case 4: a = light(Lit[3], was); b = light(Lit[3], now); c = light(Shade[3], now); break;
    default: a = light(Lit[4], was); b = light(Lit[4], now); c = light(Shade[4], now); break;
    }
    float3 part = pow(max(lerp(b, c, dark), 1e-3) / max(a, 1e-3), 1 / 2.2);     // the picture is as shown on a screen
    [branch] if (cScreen.w > 0) {
        const float bright = dot(part, float3(0.30, 0.59, 0.11));
        // in the shade the ground keeps its own colour; the styles' shade is violet or blue
        part = lerp(part, bright, 0.6 * cScreen.w * saturate(1.15 - bright));
        part *= pow(max(bright, 0.05), 0.18 * cScreen.w);                       // lit and shaded sides further apart
        part *= 1 - cScreen.w * min(0.95 * Sky.SampleLevel(Wrap, (float2(p.x, p.y / ROW) + 0.5) * cField.xy, 0), 0.45);          // never so dark that a tile can't be read
    }
    part = lerp(part, 1, unseen);
    return float4(part * 0.5, 1);
}
)";

// GlobeLight's turn (globe_hlsl.h), with all of the globe's curve taken out: the sun stands as high everywhere
const char kSunward[] = R"(
float3 sunward(float3 v, float3 on) {
    const float3 a = cross(cUp.xyz, on);
    const float s = length(a), c = dot(cUp.xyz, on);
    float3 r = v;
    if (s > 1e-5) {
        const float t = -atan2(s, c);
        const float3 k = a / s;
        r = v * cos(t) + cross(k, v) * sin(t) + k * dot(k, v) * (1 - cos(t));
    }
    return float3(dot(r, cEast.xyz), dot(r, cNorth.xyz), dot(r, cUp.xyz));
}
)";

struct Constants {
    float unproj[16], eye[4], east[4], north[4], up[4], screen[4], net[4], sun[4], field[4], fog[4], fog2[4];
};

template <class T> void rel(T*& p) {
    if (p) p->Release();
    p = nullptr;
}
void put(float* o, const GlobeNet::Vec& v) {
    o[0] = static_cast<float>(v.x);
    o[1] = static_cast<float>(v.y);
    o[2] = static_cast<float>(v.z);
}

std::atomic<bool> s_on{false};
std::atomic<float> s_deep{0.0f};

// what the paint told
std::mutex s_lock;
ID3D11ShaderResourceView* s_light[10] = {};
std::vector<uint8_t> s_style;       // plots of the height field, 0: not painted yet, else the style + 1
int s_plotsX = 0, s_plotsY = 0;
unsigned s_told = 0;                // counts what is new
struct Painted { int x, y; int16_t n[32 * 32 * 2]; };
std::vector<Painted> s_normals;     // of plots painted since the last frame

void forget() {
    for (ID3D11ShaderResourceView*& v : s_light) rel(v);
    s_style.clear();
    s_normals.clear();
    s_plotsX = s_plotsY = 0;
    ++s_told;
}

}  // namespace

void sunOnGround(bool on) { s_on = on; }
void sunDepth(float deeper) { s_deep = deeper; }
float sunDepth() { return sunOnGround() ? s_deep.load() : 0.0f; }
bool sunOnGround() { return s_on && announced() > 0; }

void groundPainted(int sampleX, int sampleY, unsigned style, ID3D11ShaderResourceView* sun, ID3D11ShaderResourceView* shade) {
    const int n = announced();
    if (!sunOnGround() || style >= 5 || !sun || !shade || sampleX < 0 || sampleY < 0) return;
    std::lock_guard<std::mutex> g(s_lock);
    const int w = GlobeNet::width(n), h = GlobeNet::height(n) + 4;
    if (s_plotsX != w || s_plotsY != h) {
        s_style.assign(static_cast<size_t>(w) * h, 0);
        s_normals.clear();
        s_plotsX = w;
        s_plotsY = h;
    }
    ID3D11ShaderResourceView* const now[2] = {sun, shade};
    for (int i = 0; i < 2; ++i) {
        ID3D11ShaderResourceView*& v = s_light[style + 5 * i];
        if (v == now[i]) continue;
        now[i]->AddRef();
        rel(v);
        v = now[i];
    }
    const int x = sampleX / 64, y = sampleY / 64;
    if (x >= w || y >= h) return;
    uint8_t& s = s_style[static_cast<size_t>(y) * w + x];
    if (s == style + 1) return;
    s = static_cast<uint8_t>(style + 1);
    ++s_told;
}

void groundNormals(int sampleX, int sampleY, const float* normals, uint32_t gridW, uint32_t gridH) {
    if (!sunOnGround() || !normals || sampleX < 0 || sampleY < 0 || gridW < 2 || gridH < 2) return;
    std::lock_guard<std::mutex> g(s_lock);
    const int x = sampleX / 64, y = sampleY / 64;
    if (x >= s_plotsX || y >= s_plotsY) return;
    s_normals.emplace_back();
    Painted& t = s_normals.back();
    t.x = x;
    t.y = y;
    for (uint32_t j = 0; j < 32; ++j)
        for (uint32_t i = 0; i < 32; ++i) {
            const float* v = normals + (static_cast<size_t>(std::min(2 * j + 1, gridH - 1)) * gridW + std::min(2 * i + 1, gridW - 1)) * 3;
            for (int k = 0; k < 2; ++k)
                t.n[(j * 32 + i) * 2 + k] = static_cast<int16_t>(std::lround(std::min(std::max(v[k], -1.0f), 1.0f) * 32767.0f));
        }
}

static std::string sunSource() { return std::string(kHead) + globehlsl::kNet + kInverse + kSunward + kRest; }

void sunGroundAhead() {   // what make() asks for
    const std::string src = sunSource();
    const char* const list[4][3] = {{"ps", "ps_5_0", "0"}, {"ps", "ps_5_0", "1"}, {"sky", "ps_5_0", "0"}, {"vs", "vs_5_0", "0"}};
    for (const auto& x : list) {
        const D3D_SHADER_MACRO mac[] = {{"MULTI", x[2]}, {"SKY", kSkyText}, {nullptr, nullptr}};
        hlslahead::Ahead(&D3DCompile, src.data(), src.size(), "globe_sunground.hlsl", mac, x[0], x[1]);
    }
}

struct GroundSun::Impl {
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader *ps[2] = {}, *skyPs = nullptr;
    ID3D11Buffer* cb = nullptr;
    ID3D11BlendState* times = nullptr;
    ID3D11DepthStencilState* flat = nullptr;
    ID3D11RasterizerState* raster = nullptr;
    ID3D11SamplerState *wrap = nullptr, *smooth = nullptr;
    ID3D11Texture2D* copy = nullptr;
    ID3D11ShaderResourceView *depth = nullptr, *height = nullptr, *style = nullptr, *highest = nullptr, *slope = nullptr;
    ID3D11Texture2D* slopes = nullptr;
    ID3D11ShaderResourceView* sky = nullptr;
    ID3D11RenderTargetView* skyRt = nullptr;    // while it is to be drawn
    unsigned skyW = 0, skyH = 0;
    int slopeW = 0, slopeH = 0;
    bool tried = false, ready = false, multi = false, stale = true;
    unsigned told = 0;
    std::string why;

    ~Impl() {
        rel(vs); rel(ps[0]); rel(ps[1]); rel(cb); rel(times); rel(flat); rel(raster); rel(wrap); rel(smooth);
        rel(depth); rel(copy); rel(height); rel(style); rel(highest); rel(slope); rel(slopes);
        rel(skyPs); rel(sky); rel(skyRt);
    }

    bool make(ID3D11Device* dev) {
        if (tried) return ready;
        tried = true;
        const std::string src = sunSource();
        ID3DBlob *b = nullptr, *e = nullptr;
        auto compile = [&](const char* entry, const char* profile, const char* multi_) {
            const D3D_SHADER_MACRO mac[] = {{"MULTI", multi_}, {"SKY", kSkyText}, {nullptr, nullptr}};
            rel(b);
            hlslahead::Compile(&D3DCompile, src.data(), src.size(), "globe_sunground.hlsl", mac, entry, profile, &b, &e);
            if (e && !b) why = static_cast<const char*>(e->GetBufferPointer());
            rel(e);
            return b != nullptr;
        };
        if (compile("vs", "vs_5_0", "0")) dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &vs);
        for (int i = 0; i < 2; ++i)
            if (compile("ps", "ps_5_0", i ? "1" : "0")) dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &ps[i]);
        if (compile("sky", "ps_5_0", "0")) dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &skyPs);
        rel(b);
        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth = sizeof(Constants);
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        dev->CreateBuffer(&bd, nullptr, &cb);
        D3D11_BLEND_DESC m = {};   // twice what stands there times what comes
        m.RenderTarget[0].BlendEnable = TRUE;
        m.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
        m.RenderTarget[0].SrcBlend = D3D11_BLEND_DEST_COLOR;
        m.RenderTarget[0].DestBlend = D3D11_BLEND_SRC_COLOR;
        m.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
        m.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
        m.RenderTarget[0].BlendOp = m.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        dev->CreateBlendState(&m, &times);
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
        s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        s.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
        s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        s.MaxAnisotropy = 1;
        s.ComparisonFunc = D3D11_COMPARISON_NEVER;
        s.MaxLOD = D3D11_FLOAT32_MAX;
        dev->CreateSamplerState(&s, &wrap);
        s.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        dev->CreateSamplerState(&s, &smooth);
        ready = vs && ps[0] && ps[1] && skyPs && cb && times && flat && raster && wrap && smooth;
        if (!ready && why.empty()) why = "a shader or state was refused";
        return ready;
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
        if (!depth) why = "the scene's depth can't be read";
        return depth != nullptr;
    }

    bool texture(ID3D11Device* dev, unsigned w, unsigned h, DXGI_FORMAT f, const void* data, unsigned pitch, ID3D11ShaderResourceView** out) {
        rel(*out);
        D3D11_TEXTURE2D_DESC d = {};
        d.Width = w;
        d.Height = h;
        d.MipLevels = d.ArraySize = 1;
        d.Format = f;
        d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_IMMUTABLE;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA init = {data, pitch, 0};
        ID3D11Texture2D* t = nullptr;
        if (SUCCEEDED(dev->CreateTexture2D(&d, &init, &t))) dev->CreateShaderResourceView(t, nullptr, out);
        rel(t);
        if (!*out) why = "a texture was refused";
        return *out != nullptr;
    }

    bool skyPicture(ID3D11Device* dev, unsigned w, unsigned h) {
        rel(sky);
        rel(skyRt);
        D3D11_TEXTURE2D_DESC d = {};
        d.Width = skyW = w;
        d.Height = skyH = h;
        d.MipLevels = d.ArraySize = 1;
        d.Format = DXGI_FORMAT_R8_UNORM;
        d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_DEFAULT;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        ID3D11Texture2D* t = nullptr;
        if (SUCCEEDED(dev->CreateTexture2D(&d, nullptr, &t)) && SUCCEEDED(dev->CreateShaderResourceView(t, nullptr, &sky)))
            dev->CreateRenderTargetView(t, nullptr, &skyRt);
        rel(t);
        if (!skyRt) why = "the picture of the sky was refused";
        return skyRt != nullptr;
    }

    bool field(ID3D11Device* dev, ID3D11DeviceContext* ctx, const heightfield::HeightGrid& g) {
        if (stale || !height || !highest) {
            const unsigned w = g.samplesX / kCoarse, h = g.samplesY / kCoarse;
            std::vector<uint16_t> v(static_cast<size_t>(w) * h);
            for (unsigned y = 0; y < h; ++y)
                for (unsigned x = 0; x < w; ++x) {
                    unsigned sum = 0;
                    for (int j = 0; j < kCoarse; ++j)
                        for (int i = 0; i < kCoarse; ++i) sum += g.h[(static_cast<size_t>(y) * kCoarse + j) * g.samplesX + x * kCoarse + i];
                    v[static_cast<size_t>(y) * w + x] = static_cast<uint16_t>(sum / (kCoarse * kCoarse));
                }
            if (!texture(dev, w, h, DXGI_FORMAT_R16_UNORM, v.data(), w * 2, &height)) return false;
            const int bw = g.samplesX / kBlock, bh = g.samplesY / kBlock;
            std::vector<uint8_t> own(static_cast<size_t>(bw) * bh), top(own.size());
            for (int y = 0; y < bh * kBlock; ++y)
                for (int x = 0; x < bw * kBlock; ++x) {
                    uint8_t& o = own[static_cast<size_t>(y / kBlock) * bw + x / kBlock];
                    o = std::max(o, static_cast<uint8_t>((g.h[static_cast<size_t>(y) * g.samplesX + x] + 256u) / 257u));  // up
                }
            for (int y = 0; y < bh; ++y)
                for (int x = 0; x < bw; ++x) {
                    uint8_t o = 0;
                    for (int j = std::max(y - 1, 0); j <= std::min(y + 1, bh - 1); ++j)
                        for (int i = -1; i <= 1; ++i) o = std::max(o, own[static_cast<size_t>(j) * bw + (x + i + bw) % bw]);
                    top[static_cast<size_t>(y) * bw + x] = o;
                }
            if (!texture(dev, bw, bh, DXGI_FORMAT_R8_UNORM, top.data(), bw, &highest)) return false;
            if (!skyPicture(dev, g.samplesX / kSky, g.samplesY / kSky)) return false;
            stale = false;
        }
        std::lock_guard<std::mutex> l(s_lock);
        if (s_style.empty()) return false;      // nothing painted yet
        if (told != s_told || !style) {
            if (!texture(dev, static_cast<unsigned>(s_plotsX), static_cast<unsigned>(s_plotsY), DXGI_FORMAT_R8_UINT, s_style.data(), static_cast<unsigned>(s_plotsX), &style))
                return false;
            told = s_told;
        }
        if (!slope || slopeW != s_plotsX || slopeH != s_plotsY) {
            rel(slope);
            rel(slopes);
            D3D11_TEXTURE2D_DESC d = {};
            d.Width = static_cast<unsigned>(s_plotsX) * 32;
            d.Height = static_cast<unsigned>(s_plotsY) * 32;
            d.MipLevels = d.ArraySize = 1;
            d.Format = DXGI_FORMAT_R16G16_SNORM;
            d.SampleDesc.Count = 1;
            d.Usage = D3D11_USAGE_DEFAULT;
            d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(dev->CreateTexture2D(&d, nullptr, &slopes)) || FAILED(dev->CreateShaderResourceView(slopes, nullptr, &slope))) {
                why = "the picture of the slopes was refused";
                return false;
            }
            slopeW = s_plotsX;
            slopeH = s_plotsY;
        }
        for (const Painted& t : s_normals) {
            const unsigned x = static_cast<unsigned>(t.x) * 32, y = static_cast<unsigned>(t.y) * 32;
            const D3D11_BOX box = {x, y, 0, x + 32, y + 32, 1};
            ctx->UpdateSubresource(slopes, 0, &box, t.n, 32 * 4, 0);
        }
        s_normals.clear();
        return true;
    }

    void draw(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv, unsigned w, unsigned h,
              const heightfield::HeightGrid& g, ID3D11ShaderResourceView* fog, const float* fogProj) {
        ID3D11Device* dev = nullptr;
        ctx->GetDevice(&dev);
        if (!dev) return;
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        const bool ok = make(dev) && field(dev, ctx, g) && copyDepth(dev, ctx, dsv);
        dev->Release();
        if (ok) {
            const Frame& f = frame();
            Constants c = {};
            for (int i = 0; i < 16; ++i) c.unproj[i] = static_cast<float>(f.unproj[i]);
            for (int i = 0; i < 3; ++i) c.eye[i] = static_cast<float>(f.eye[i]);
            c.eye[3] = static_cast<float>(f.radius * f.flat);
            put(c.east, f.east);
            put(c.north, f.north);
            put(c.up, f.up);
            c.east[3] = static_cast<float>(f.radius);
            c.up[3] = static_cast<float>(1 / f.flat);
            c.screen[0] = 2.0f / static_cast<float>(w);
            c.screen[1] = 2.0f / static_cast<float>(h);
            c.screen[3] = s_deep;
            const int n = f.n, m = GlobeNet::MARGIN;
            c.net[0] = static_cast<float>(n);
            c.net[1] = static_cast<float>(m);
            c.net[2] = 65535.0f / 255.0f * g.sz;
            c.net[3] = 1.0f / 3.0f;
            for (int i = 0; i < 3; ++i) c.sun[i] = kSun[i];
            c.sun[3] = 0.314485461f;
            c.field[0] = 1.0f / static_cast<float>(g.samplesX);
            c.field[1] = 1.0f / static_cast<float>(g.samplesY);
            c.field[2] = static_cast<float>(g.mapW);
            c.field[3] = static_cast<float>(g.samplesY / 64);
            if (fog && fogProj) {
                double x[3], y[3], u[3], v[3];
                f.place.toWorld(0, 0, x[0], y[0]);
                f.place.toWorld(1, 0, x[1], y[1]);
                f.place.toWorld(0, 1, x[2], y[2]);
                for (int i = 0; i < 3; ++i) {
                    u[i] = (x[i] * fogProj[0] + fogProj[12]) * 0.5 + 0.5;
                    v[i] = 0.5 - (y[i] * fogProj[5] + fogProj[13]) * 0.5;
                }
                for (int i = 0; i < 2; ++i) {
                    c.fog[i] = static_cast<float>(u[i + 1] - u[0]);
                    c.fog2[i] = static_cast<float>(v[i + 1] - v[0]);
                }
                c.fog[2] = static_cast<float>(u[0]);
                c.fog2[2] = static_cast<float>(v[0]);
                c.screen[2] = 1;
            }
            ctx->UpdateSubresource(cb, 0, nullptr, &c, 0, 0);
            LayerScope layer(Layer::Off);
            const float factor[4] = {1, 1, 1, 1};
            ctx->OMSetDepthStencilState(flat, 0);
            ctx->RSSetState(raster);
            ctx->IASetInputLayout(nullptr);
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ctx->HSSetShader(nullptr, nullptr, 0);
            ctx->DSSetShader(nullptr, nullptr, 0);
            ctx->GSSetShader(nullptr, nullptr, 0);
            ctx->VSSetShader(vs, nullptr, 0);
            ctx->PSSetConstantBuffers(0, 1, &cb);
            ID3D11SamplerState* const samplers[2] = {wrap, smooth};
            ctx->PSSetSamplers(0, 2, samplers);
            if (skyRt) {
                const D3D11_VIEWPORT all = {0, 0, static_cast<float>(skyW), static_cast<float>(skyH), 0, 1};
                ctx->OMSetRenderTargets(1, &skyRt, nullptr);
                ctx->OMSetBlendState(nullptr, factor, 0xFFFFFFFFu);
                ctx->RSSetViewports(1, &all);
                ctx->PSSetShaderResources(1, 1, &height);
                ctx->PSSetShader(skyPs, nullptr, 0);
                ctx->Draw(3, 0);
                rel(skyRt);
            }
            ctx->OMSetRenderTargets(1, &rtv, nullptr);
            ctx->OMSetBlendState(times, factor, 0xFFFFFFFFu);
            const D3D11_VIEWPORT vp = {0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1};
            ctx->RSSetViewports(1, &vp);
            ctx->PSSetShader(ps[multi], nullptr, 0);
            ID3D11ShaderResourceView* v[17] = {depth, height, fog, style};
            {
                std::lock_guard<std::mutex> l(s_lock);
                std::copy(s_light, s_light + 10, v + 4);
                v[14] = highest;
                v[15] = slope;
                v[16] = sky;
                ctx->PSSetShaderResources(0, 17, v);
            }
            ctx->Draw(3, 0);
            std::fill(v, v + 17, nullptr);
            ctx->PSSetShaderResources(0, 17, v);
            ID3D11RenderTargetView* none = nullptr;
            ctx->OMSetRenderTargets(1, &none, nullptr);
            ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
        }
        ctx->OMSetRenderTargets(1, &rtv, dsv);
    }
};

GroundSun::GroundSun() : p_(new Impl) {}
GroundSun::~GroundSun() = default;
void GroundSun::reset() {
    p_.reset(new Impl);
    std::lock_guard<std::mutex> l(s_lock);
    forget();
}
void GroundSun::changed() { p_->stale = true; }
const char* GroundSun::failure() const { return p_->why.empty() ? nullptr : p_->why.c_str(); }
void GroundSun::draw(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv, unsigned w, unsigned h,
                     const heightfield::HeightGrid& g, ID3D11ShaderResourceView* fog, const float* fogProj) {
    if (!sunOnGround() || !on() || !ctx || !rtv || !dsv || !w || !h || g.h.empty() || g.samplesX != 64u * GlobeNet::width(frame().n)) return;
    p_->draw(ctx, rtv, dsv, w, h, g, fog, fogProj);
}

}  // namespace globe
}  // namespace c5r
