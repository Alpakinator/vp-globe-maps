// cloud.cpp - c5r::fow::CloudRenderer: FOW CULL and the three cloud planes of the fog of war, drawn with the EXE's own
// FOWDrawMask pass 3 and FOWBaseLayer programs (task 3955, epic 0168). Own code, written from the behaviour described in
// research/05-graphics-composition/fog-of-war.md sections 2.3, 3.2, 3.5 and 7.2 (D83: no decompiler output here). The
// programs are read from the player's EXE and the cloud textures from the player's install at run time; nothing of
// either is in this file.
#include <c5r/fow/fow.h>
#include <c5r/globe/bend.h>
#include <c5r/globe/globe.h>
#include "../globe/inverse.inl"

#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include "../../../shell/common/hlsl_ahead.h"
#include "c5r/globe/ahead.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <string>

#include "c5r/gamefs/dds.h"
#include "c5r/gamefs/gamefiles.h"
#include "c5r/shaders/shadersection.h"
#include "c5r/terrainsets/terrainsets.h"
#include "c5r/water/water.h"

namespace c5r {
namespace fow {

namespace {

template <class T> void rel(T*& p)
{
    if (p) p->Release();
    p = nullptr;
}

Status hrOk(HRESULT h, const char* what)
{
    if (SUCCEEDED(h)) return Status::Ok();
    char b[32];
    std::snprintf(b, sizeof b, " (hr 0x%08lx)", static_cast<unsigned long>(h));
    return Status::fail(h == E_OUTOFMEMORY ? Err::OutOfMemory : Err::Device, std::string(what) + b);
}

bool finiteN(const float* m, int n)
{
    for (int i = 0; i < n; ++i)
        if (!std::isfinite(m[i])) return false;
    return true;
}

// out = a * b (row-major, row vectors), each element summed left to right in float (D3DXMatrixMultiply's scalar form).
void mul44(const float* a, const float* b, float* out)
{
    float r[16];
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            float s = a[i * 4 + 0] * b[0 * 4 + j];
            s += a[i * 4 + 1] * b[1 * 4 + j];
            s += a[i * 4 + 2] * b[2 * 4 + j];
            s += a[i * 4 + 3] * b[3 * 4 + j];
            r[i * 4 + j] = s;
        }
    std::memcpy(out, r, sizeof r);
}

// Scale(sx, sy, 1) * Translate(cx, cy, cz), row-major row vectors.
void quadWorld(float sx, float sy, float cx, float cy, float cz, float* out)
{
    const float m[16] = {sx, 0, 0, 0, 0, sy, 0, 0, 0, 0, 1, 0, cx, cy, cz, 1};
    std::memcpy(out, m, sizeof m);
}

bool worldOk(const CloudWorld& w)
{
    return finiteN(w.hexToWorld, 16) && std::isfinite(w.sx) && std::isfinite(w.sy) && std::isfinite(w.ox) &&
           std::isfinite(w.oy) && std::isfinite(w.minX) && std::isfinite(w.minY) && std::isfinite(w.maxX) &&
           std::isfinite(w.maxY) && w.sx != 0.0f && w.sy != 0.0f && w.maxX > w.minX && w.maxY > w.minY &&
           w.samplesX != 0 && w.samplesY != 0;
}

water::World toWaterWorld(const CloudWorld& c)
{
    water::World w;
    w.minX = c.minX;
    w.minY = c.minY;
    w.maxX = c.maxX;
    w.maxY = c.maxY;
    w.width = c.maxX - c.minX;
    w.height = c.maxY - c.minY;
    w.sx = c.sx;
    w.sy = c.sy;
    w.samplesX = c.samplesX;
    w.samplesY = c.samplesY;
    w.valid = true;
    return w;
}

// The water writer's rounding of a sample coordinate: half away from zero, in double, then truncated through a float
// (water-system.md 10.2 step 2; the same as water.cpp's roundSample).
int roundSample(float v)
{
    const double d = v >= 0.0f ? std::floor(static_cast<double>(v) + 0.5) : std::ceil(static_cast<double>(v) - 0.5);
    return static_cast<int>(static_cast<float>(d));
}

// Stock's constants (fog-of-war.md 7.2) [L: 3951's captures, read by 3955].
const float kPlaneHeight[3] = {11.2f, 38.25f, 51.0f};   // 0.2 x 56, 0.2 x 191.25, 0.2 x 255
// The top plane is as high as the highest peak can be (255 x 0.2). On a globe the middle of a square lies lower than its
// corners, under such a peak: there it goes up by that much.
float globePlane(int plane) { return kPlaneHeight[plane] + (plane == 2 ? static_cast<float>(1024 / globe::frame().radius) + 0.25f : 0.0f); }
const float kPlaneAnimScale[3] = {1.0f, 1.5f, 2.0f};    // FOWAnim.zw x s
const char* const kPlaneFile[3] = {"fogcloudtile_dif_02.dds", "fogcloudtile_dif_03.dds", "fogcloudtile_dif_01.dds"};
const float kCullHeight = 102.0f;                       // the FOW CULL quads' z (depth is forced to 0 by the VS)
const float kCullShiftY = 128.0f;                       // the quads' centre: HexToWorld + (32 sx, 32 sy - 128)
const float kHalf = 32.0f;                              // half a plot in samples
const uint32_t kSlots = 24;                             // quads per draw (the programs' constant-buffer arrays)
const uint32_t kCullCap = 2048;                         // FOW CULL quads per view; more are dropped
const uint32_t kPlaneCap = 2048;                        // plane quads per view and plane, bx outer; more are dropped [C]
const uint32_t kBaseCbBytes = 3328;                     // FOWBaseLayer's own buffer as the EXE creates it [L]
const uint32_t kCullCbBytes = 1536;                     // FOWDrawMask's own buffer [L]
// FOWBaseLayer's own buffer (fog-of-war.md 3.5) [C, L]: WVP[24] at 0x000, World[24] at 0x600, OverlayProj at 0xC00, the
// plane's FOWAnim at 0xC40. FOWDrawMask pass 3 reads WVP[24] at 0x000.
// The planes on a globe: the same quads, but the cloud pictures are laid on the sphere from its three axes, so that they
// run on across the net's edges and over the poles. cPlace: the lattice place of world (0, 0) and its scale. The squares
// come as instances, one draw a plane: a globe shows thousands of them at once.
const char kGlobeHlsl[] = R"(
cbuffer Cloud : register(b0) {
    float4 cHalf;    // half a square's sides; the depth of what is endlessly far; how high the top plane is
    row_major float4x4 cOverlay;
    float4 cAnim;
    float4 cPlace;   // x, y scale; x, y offset
    float4 cGlobe;   // N; the ball's radius; how steeply the ground's horizon is seen through this plane; the plane's height
    float4 cEye;     // the camera, from the globe's middle; w 1: only the depth of what stands past the ground's horizon
    float4 cUp;      // the globe's point in the middle of the view; w an angle on the ball per one on the globe (globe_flat.h)
    row_major float4x4 cViewProj;
};
struct V { float4 pos : SV_Position; float2 lat : TEXCOORD0; float2 uv : TEXCOORD1; };
V vs(float3 p : POSITION, float2 middle : SQUARE) {
    V v;
    float4 at = float4(p.xy * cHalf.xy + middle, cGlobe.w, 1);
    // neighbours get a corner they share from the same numbers: no pinholes between them
    at.xy = (round((at.xy * cPlace.xy + cPlace.zw) * 2) * 0.5 - cPlace.zw) / cPlace.xy;
    v.pos = mul(at, cViewProj);
    v.uv = mul(at, cOverlay).xy * float2(0.5, -0.5) + 0.5;
    const float2 s = at.xy * cPlace.xy + cPlace.zw;
    v.lat = float2(s.x - 0.5 * s.y, s.y);
    return v;
}
Texture2D tCloud : register(t0);
Texture2D tMask : register(t1);
SamplerState sCloud : register(s0);
SamplerState sMask : register(s1);
// how unknown the ground is where a look past it comes closest to it
float unknown(float3 at) {
    const float N = cGlobe.x;
    const float2 l = latticeOf(turned(normalize(at), cUp.xyz, 1 / cUp.w), N);
    float2 s = float2(l.x + 0.5 * l.y, l.y);
    s.x -= 5 * N * floor((s.x + 2) / (5 * N));       // the map's columns begin half a plot west of the first one's middle
    const float2 uv = mul(float4((s - cPlace.zw) / cPlace.xy, 0, 1), cOverlay).xy * float2(0.5, -0.5) + 0.5;
    return tMask.SampleLevel(sMask, uv, 0).y;
}
float4 ps(V v, out float depth : SV_Depth) : SV_Target {
    const float m = tMask.Sample(sMask, v.uv).y;
    const float3 globe = toSphere(v.lat, cGlobe.x), on = turned(globe, cUp.xyz, cUp.w), p = globe * (cGlobe.y * cUp.w);
    // the sphere's own slope across the pixel would jump where two of the net's triangles meet: only its size counts
    const float2 lx = ddx(v.lat), ly = ddy(v.lat);
    const float3 dx = length(float2(lx.x + 0.5 * lx.y, 0.866 * lx.y)) * 64 * cAnim.x, dy = length(float2(ly.x + 0.5 * ly.y, 0.866 * ly.y)) * 64 * cAnim.x;
    float3 w = pow(abs(globe), 5);
    w /= w.x + w.y + w.z;
    const float4 c = w.x * tCloud.SampleGrad(sCloud, (p.yz + cAnim.zw) * cAnim.xy, dx.yz, dy.yz) +
                     w.y * tCloud.SampleGrad(sCloud, (p.xz * float2(-1, 1) + cAnim.zw) * cAnim.xy, dx.xz, dy.xz) +
                     w.z * tCloud.SampleGrad(sCloud, (p.xy + cAnim.zw) * cAnim.xy, dx.xy, dy.xy);
    clip(m - 0.01);
    // Toward the horizon a look goes far through the clouds: nothing shines through them where the ground ends, and past
    // it the unknown world ends in clouds, softly.
    const float3 way = on * (cGlobe.y + cGlobe.w) - cEye.xyz;
    const float far = length(way), steep = -dot(way / far, on);
    float a = lerp(c.a, 1, smoothstep(2.4, 1.1, steep / cGlobe.z));
    const float3 d = way / far;
    const float along = -dot(cEye.xyz, d);
    const float top = cGlobe.y + cHalf.w, first = along - sqrt(max(0, top * top - dot(cEye.xyz, cEye.xyz) + along * along));
    // Past the horizon a look meets the planes far from each other, over other ground each: they would hang in the sky as
    // thin rings. The top one covers all of it there and stands alone, where the horizon below is unknown too.
    [branch] if (steep < cGlobe.z) {
        clip(cGlobe.w - cHalf.w + 0.5);
        const float s = steep / cGlobe.z;            // 1 at the horizon; its square falls evenly to 0 at the clouds' upper edge
        a *= smoothstep(0, 1, s * s) * lerp(1, unknown(cEye.xyz + d * along), smoothstep(1, 0.95, s));
    }
    // the air is laid over what has a depth (sky.cpp): the clouds past the ground get theirs, or the haze would end there
    if (cEye.w > 0) clip(min(cGlobe.z * 1.01 - steep, m * a - 0.02));
    // No peak of the unknown world cuts a hole into the planes below it: they are as near as the top one, on whose way the
    // look comes to them. A peak is a plot wide, so no more than that.
    // Past the ground they stand where the look comes closest to it: the air before them is then the horizon's, without a
    // step; the thinner their upper edge gets, the farther before that place, where the air is thin too. Not so their edge
    // toward seen ground: that ground shows through it, and would lose the air before it.
    depth = max(0, cHalf.z - (cHalf.z - v.pos.z) * far / (along - (1 - a) * min(900, along * 0.7)));
    if (cEye.w == 0) {
        const float nearer = clamp(far - first, 0, min(100, far * 0.5)) * m / far;
        depth = max(0, cHalf.z - (cHalf.z - v.pos.z) / (1 - nearer));
    }
    return float4(c.rgb, m * a);
}
)";
struct GlobeCb {
    float half[4], overlay[16], anim[4], place[4], globe[4], eye[4], up[4], viewProj[16];
};
static_assert(sizeof(GlobeCb) % 16 == 0, "constant buffer rows");

const uint32_t kOffWorld = 0x600, kOffOverlay = 0xC00, kOffAnim = 0xC40;

} // namespace

// ---- free functions ----

Status cullFlags(const MapInput& map, std::vector<uint8_t>& out)
{
    out.clear();
    if (!map.states || map.width == 0 || map.height == 0)
        return Status::fail(Err::BadLayout, "cullFlags: no plot states or an empty map");
    const int W = static_cast<int>(map.width), H = static_cast<int>(map.height);
    out.assign(static_cast<size_t>(W) * H, 0);
    for (int y = 0; y < H; ++y) {
        if (y < 2 || y > H - 2) continue;   // rows 0, 1 and H - 1 stay 0 [C]
        for (int x = 0; x < W; ++x) {
            bool clear = true;
            for (int dy = -2; dy <= 2 && clear; ++dy)
                for (int dx = -2; dx <= 2; ++dx) {
                    if ((dx == 2 || dx == -2) && (dy == 2 || dy == -2)) continue;
                    const int xx = ((x + dx) % W + W) % W, yy = ((y + dy) % H + H) % H;
                    if (map.states[static_cast<size_t>(yy) * W + xx] == PlotState::Unexplored) {
                        clear = false;
                        break;
                    }
                }
            out[static_cast<size_t>(y) * W + x] = clear ? 1 : 0;
        }
    }
    return Status::Ok();
}

void hexToWorldXY(const CloudWorld& w, int32_t gx, int32_t gy, float out[2])
{
    const float hx = static_cast<float>(gx - (gy >> 1)), hy = static_cast<float>(gy);
    const float* m = w.hexToWorld;
    const float x = hx * m[0] + hy * m[4] + m[12];
    const float y = hx * m[1] + hy * m[5] + m[13];
    out[0] = x * w.sx - w.ox;
    out[1] = y * w.sy - w.oy;
}

Status planeBlocks(const float viewProj[16], const CloudWorld& w, int32_t out[4])
{
    out[0] = out[1] = out[2] = out[3] = 0;
    if (!viewProj || !finiteN(viewProj, 16)) return Status::fail(Err::BadLayout, "planeBlocks: matrix not finite");
    if (!worldOk(w)) return Status::fail(Err::BadLayout, "planeBlocks: world not valid");
    // Stock's plane draw (fog-of-war.md 7.2, "the plane rectangle", ticket 0572 [C]) takes x from the view's footprint
    // CLAMPED to the world box (0xDA1B00 / 0xDA1B30) and y from the UNCLAMPED footprint (0xDA1B60 / 0xDA1B90), and clamps
    // no block index: at the south and north map edges the planes go on past the world box (a clamp there cut them at
    // the box, the three planes' ends showing as two seams and a cloud-to-black line, 0572).
    water::Footprint fp;
    C5R_TRY(water::viewFootprint(viewProj, toWaterWorld(w), fp));
    water::World open = toWaterWorld(w);   // the same footprint without the clamp in y
    open.minY = -std::numeric_limits<float>::max();
    open.maxY = std::numeric_limits<float>::max();
    water::Footprint fpY;
    C5R_TRY(water::viewFootprint(viewProj, open, fpY));
    if (!(std::isfinite(fp.minX) && std::isfinite(fp.maxX) && std::isfinite(fpY.minY) && std::isfinite(fpY.maxY)))
        return Status::fail(Err::BadLayout, "planeBlocks: footprint not finite");
    // A near-horizontal view puts the unclamped y far away; keep the sample coordinate inside int (stock's x87 store
    // would give 0x80000000 there; such a view draws its first 2,048 quads either way).
    const auto sample = [](float v) { return roundSample(std::max(-1.0e9f, std::min(1.0e9f, v))); };
    const int rx0 = sample((fp.minX - w.minX) / w.sx);
    const int ry0 = sample((fpY.minY - w.minY) / w.sy);
    const int rx1 = sample((fp.maxX - w.minX) / w.sx);
    const int ry1 = sample((fpY.maxY - w.minY) / w.sy);
    out[0] = rx0 / 64;   // C division: toward zero, as the EXE's
    out[1] = rx1 / 64 + 1;
    out[2] = ry0 / 64;
    // One block row more at the far (high y) end than the ocean's [L: 3951's t21 cameras; C: 0572's read].
    out[3] = ry1 / 64 + 2;
    return Status::Ok();
}

// ---- CloudRenderer ----

static std::string globeSource() { return std::string(globe::netShader()) + kInverse + kGlobeHlsl; }

void cloudAhead()
{
    const std::string src = globeSource();
    hlslahead::Ahead(&D3DCompile, src.data(), src.size(), "globe_cloud.hlsl", nullptr, "ps", "ps_5_0");
    hlslahead::Ahead(&D3DCompile, src.data(), src.size(), "globe_cloud.hlsl", nullptr, "vs", "vs_5_0");
}

struct CloudRenderer::Impl {
    ID3D11Device* dev = nullptr;
    ID3D11VertexShader* vsBase = nullptr;
    ID3D11PixelShader* psBase = nullptr;
    ID3D11VertexShader* vsGlobe = nullptr;
    ID3D11PixelShader* psGlobe = nullptr;
    ID3D11InputLayout* layoutGlobe = nullptr;
    ID3D11Buffer* cbGlobe = nullptr;
    ID3D11Buffer* vbSquares = nullptr;
    uint32_t squaresRoom = 0;
    std::vector<float> squares;                // the middles of the squares to draw, x and y each
    bool globeTried = false;
    void buildGlobe()
    {
        if (globeTried) return;
        globeTried = true;
        const std::string src = globeSource();
        ID3DBlob *v = nullptr, *q = nullptr;
        if (SUCCEEDED(hlslahead::Compile(&D3DCompile, src.data(), src.size(), "globe_cloud.hlsl", nullptr, "vs", "vs_5_0", &v, nullptr)) &&
            SUCCEEDED(hlslahead::Compile(&D3DCompile, src.data(), src.size(), "globe_cloud.hlsl", nullptr, "ps", "ps_5_0", &q, nullptr))) {
            dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &vsGlobe);
            dev->CreatePixelShader(q->GetBufferPointer(), q->GetBufferSize(), nullptr, &psGlobe);
            const D3D11_INPUT_ELEMENT_DESC el[2] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                                    {"SQUARE", 0, DXGI_FORMAT_R32G32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1}};
            dev->CreateInputLayout(el, 2, v->GetBufferPointer(), v->GetBufferSize(), &layoutGlobe);
            makeDynamicCb(sizeof(GlobeCb), &cbGlobe);
        }
        rel(v);
        rel(q);
    }
    ID3D11VertexShader* vsCull = nullptr;
    ID3D11PixelShader* psCull = nullptr;
    ID3D11InputLayout* layoutBase = nullptr;
    ID3D11InputLayout* layoutCull = nullptr;
    ID3D11Buffer* vb = nullptr;
    ID3D11Buffer* ib = nullptr;
    ID3D11Buffer* cbBase = nullptr;
    ID3D11Buffer* cbCull = nullptr;
    ID3D11BlendState* blendCull = nullptr;
    ID3D11BlendState* blendPlane = nullptr;
    ID3D11DepthStencilState* depthCull = nullptr;
    ID3D11DepthStencilState* depthPlane = nullptr;
    ID3D11RasterizerState* raster = nullptr;
    ID3D11SamplerState* sampler = nullptr;
    ID3D11ShaderResourceView* cloud[3] = {};   // plane order: _02, _03, _01
    std::vector<uint8_t> flags;                // cull flags of the last draw
    std::vector<PlotState> flagsOf;            // the states and the map's width they were made from
    uint32_t flagsW = 0;
    std::vector<float> cullWorld;              // per view: the culled quads' world matrices (16 floats each)

    ~Impl()
    {
        rel(vsBase); rel(psBase); rel(vsGlobe); rel(psGlobe); rel(vsCull); rel(psCull); rel(layoutBase); rel(layoutCull);
        rel(vb); rel(ib); rel(cbBase); rel(cbCull); rel(blendCull); rel(blendPlane); rel(depthCull); rel(depthPlane);
        rel(raster); rel(sampler); rel(layoutGlobe); rel(cbGlobe); rel(vbSquares);
        for (auto*& c : cloud) rel(c);
        rel(dev);
    }

    Status makeDynamicCb(uint32_t bytes, ID3D11Buffer** out)
    {
        D3D11_BUFFER_DESC d = {};
        d.ByteWidth = bytes;
        d.Usage = D3D11_USAGE_DYNAMIC;
        d.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        return hrOk(dev->CreateBuffer(&d, nullptr, out), "CreateBuffer (constant)");
    }

    Status drawGlobe(ID3D11DeviceContext* ctx, const CloudInput& in, int W, int H, uint32_t& draws, CloudStats* stats);

    Status upload(ID3D11DeviceContext* ctx, ID3D11Buffer* b, const uint8_t* bytes, uint32_t n)
    {
        D3D11_MAPPED_SUBRESOURCE m = {};
        C5R_TRY(hrOk(ctx->Map(b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m), "Map (constant buffer)"));
        std::memcpy(m.pData, bytes, n);
        ctx->Unmap(b, 0);
        return Status::Ok();
    }
};

// The three planes on a globe. No square is drawn where nothing near is unexplored: the mask is empty there, as it is for
// stock, which cuts its planes by the same flags.
Status CloudRenderer::Impl::drawGlobe(ID3D11DeviceContext* ctx, const CloudInput& in, int W, int H, uint32_t& draws, CloudStats* stats)
{
    const CloudWorld& w = in.world;
    const float hx = w.sx * kHalf, hy = w.sy * kHalf;
    const auto middleX = [&](int bx) { return (static_cast<float>(bx * 64) * w.sx + hx) + w.minX; };
    const auto middleY = [&](int by) { return (static_cast<float>(by * 64) * w.sy + hy) + w.minY; };
    // The ground's rows begin two plots below the map's, and an odd row stands half a plot to the east: a square lies on
    // plots of two rows and two columns.
    const auto clear = [&](int bx, int by) {
        if (by < 2 || by - 1 >= H) return false;
        const uint8_t* a = &flags[static_cast<size_t>(by - 2) * W];
        const int before = bx > 0 ? bx - 1 : W - 1;
        return a[before] && a[bx] && a[W + before] && a[W + bx];
    };
    squares.clear();
    const int kGroup = 8;
    for (int gx = 0; gx < W; gx += kGroup)
        for (int gy = -1; gy < H + 1; gy += kGroup) {
            const int ex = std::min(W, gx + kGroup), ey = std::min(H + 1, gy + kGroup);
            if (globe::boxHidden(middleX(gx) - 32, middleX(ex - 1) + 32, middleY(gy) - 32, middleY(ey - 1) + 32, 0, globePlane(2))) continue;
            for (int bx = gx; bx < ex; ++bx)
                for (int by = gy; by < ey; ++by) {
                    if (clear(bx, by)) continue;
                    const float cx = middleX(bx), cy = middleY(by);
                    if (globe::boxHidden(cx - 32, cx + 32, cy - 32, cy + 32, 0, globePlane(2))) continue;
                    squares.push_back(cx);
                    squares.push_back(cy);
                }
        }
    const uint32_t n = static_cast<uint32_t>(squares.size() / 2);
    if (!n) return Status::Ok();
    if (n > squaresRoom) {
        rel(vbSquares);
        squaresRoom = 0;
        D3D11_BUFFER_DESC d = {};
        d.ByteWidth = (n + n / 4 + 256) * 8;
        d.Usage = D3D11_USAGE_DYNAMIC;
        d.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        C5R_TRY(hrOk(dev->CreateBuffer(&d, nullptr, &vbSquares), "CreateBuffer (the globe's clouds)"));
        squaresRoom = d.ByteWidth / 8;
    }
    C5R_TRY(upload(ctx, vbSquares, reinterpret_cast<const uint8_t*>(squares.data()), n * 8));

    const globe::Frame& f = globe::frame();
    const globe::Place& at = f.place;
    const auto eye = [&f](double e, double o, double u) { return static_cast<float>(e * f.eye[0] + o * f.eye[1] + u * (f.eye[2] + f.radius)); };
    ID3D11Buffer* vbs[2] = {vb, vbSquares};
    const UINT strides[2] = {32, 8}, offsets[2] = {0, 0};
    ctx->IASetInputLayout(layoutGlobe);
    ctx->IASetVertexBuffers(0, 2, vbs, strides, offsets);
    ctx->VSSetShader(vsGlobe, nullptr, 0);
    ctx->PSSetShader(psGlobe, nullptr, 0);
    ctx->VSSetConstantBuffers(0, 1, &cbGlobe);
    ctx->PSSetConstantBuffers(0, 1, &cbGlobe);
    const float blendFactor[4] = {0, 0, 0, 0};
    for (int plane = 0; plane < 3; ++plane) {
        ID3D11ShaderResourceView* srv[2] = {cloud[plane], in.mask};
        ctx->PSSetShaderResources(0, 2, srv);
        const float s = kPlaneAnimScale[plane];
        for (uint32_t v = 0; v < in.geometry.numViews; ++v) {
            const float* vp = in.geometry.views[v].viewProj;
            int k = 0;                       // the depth is this less a share of 1 / w: read where the axes' w is largest
            for (int i = 1; i < 3; ++i) if (std::fabs(vp[i * 4 + 3]) > std::fabs(vp[k * 4 + 3])) k = i;
            GlobeCb cb = {{hx, hy, vp[k * 4 + 2] / vp[k * 4 + 3], globePlane(2)},
                          {0},
                          {in.fowAnim[0], in.fowAnim[1], in.fowAnim[2] * s, in.fowAnim[3] * s},
                          {static_cast<float>(1 / (64 * at.sx)), static_cast<float>(1 / (64 * at.sy)),
                           static_cast<float>((at.ox / at.sx - 32) / 64 - GlobeNet::MARGIN * 0.5),
                           static_cast<float>((at.oy / at.sy - 128) / 64) - GlobeNet::MARGIN},
                          {static_cast<float>(f.n), static_cast<float>(f.radius),
                           static_cast<float>(std::sqrt(2 * globePlane(plane) / f.radius)), globePlane(plane)},
                          {eye(f.east.x, f.north.x, f.up.x), eye(f.east.y, f.north.y, f.up.y), eye(f.east.z, f.north.z, f.up.z), 0},
                          {static_cast<float>(f.up.x), static_cast<float>(f.up.y), static_cast<float>(f.up.z), static_cast<float>(f.flat)},
                          {0}};
            std::memcpy(cb.overlay, in.geometry.views[v].overlayProj, 64);
            std::memcpy(cb.viewProj, in.geometry.views[v].viewProj, 64);
            C5R_TRY(upload(ctx, cbGlobe, reinterpret_cast<const uint8_t*>(&cb), sizeof cb));
            ctx->DrawIndexedInstanced(6, n, 0, 0, 0);
            ++draws;
            if (stats) stats->planeQuads[plane] += n;
            if (plane < 2) continue;         // the top one reaches over the others
            cb.eye[3] = 1;
            C5R_TRY(upload(ctx, cbGlobe, reinterpret_cast<const uint8_t*>(&cb), sizeof cb));
            ctx->OMSetBlendState(blendCull, blendFactor, 0xFFFFFFFFu);
            ctx->OMSetDepthStencilState(depthCull, 0);
            ctx->DrawIndexedInstanced(6, n, 0, 0, 0);
            ++draws;
            ctx->OMSetBlendState(blendPlane, blendFactor, 0xFFFFFFFFu);
            ctx->OMSetDepthStencilState(depthPlane, 0);
        }
    }
    ID3D11Buffer* none[2] = {nullptr, nullptr};
    ctx->IASetVertexBuffers(0, 2, none, strides, offsets);
    return Status::Ok();
}

CloudRenderer::~CloudRenderer() { delete m_impl; }

Status CloudRenderer::init(ID3D11Device* dev, const std::wstring& exePath, const std::wstring& gameDir)
{
    delete m_impl;
    m_impl = nullptr;
    if (!dev) return Status::fail(Err::BadLayout, "CloudRenderer::init: no device");
    const terrainsets::ShaderSetDesc* base = terrainsets::findSet("FOWBaseLayer");
    const terrainsets::ShaderSetDesc* maskSet = terrainsets::findSet("FOWDrawMask");
    if (!base || !maskSet) return Status::fail(Err::NotFound, "terrainsets has no FOWBaseLayer or FOWDrawMask set");
    const terrainsets::PassDesc* pBase = nullptr;
    const terrainsets::PassDesc* pCull = nullptr;
    for (const auto& pd : base->passes)
        if (pd.index == 0) pBase = &pd;
    for (const auto& pd : maskSet->passes)
        if (pd.index == 3) pCull = &pd;
    if (!pBase || !pCull) return Status::fail(Err::NotFound, "FOWBaseLayer pass 0 or FOWDrawMask pass 3 not described");

    shaders::ShaderSection sec;
    C5R_TRY(sec.open(exePath));
    std::unique_ptr<Impl> p(new Impl());
    p->dev = dev;
    dev->AddRef();
    auto blob = [&](uint32_t va, shaders::Stage st, const char* what, const shaders::ShaderBlob** out) -> Status {
        char v[16];
        std::snprintf(v, sizeof v, "0x%08x", va);
        const shaders::ShaderBlob* b = va ? sec.findByVa(va) : nullptr;
        if (!b) return Status::fail(Err::NotFound, std::string(what) + " blob " + v + " not in the .shader section");
        if (b->stage != st) return Status::fail(Err::BadLayout, std::string(what) + " blob " + v + " has another stage");
        *out = b;
        return Status::Ok();
    };
    const shaders::ShaderBlob *bvB = nullptr, *bpB = nullptr, *bvC = nullptr, *bpC = nullptr;
    C5R_TRY(blob(pBase->sm50[0], shaders::Stage::Vertex, "FOWBaseLayer VS", &bvB));
    C5R_TRY(blob(pBase->sm50[1], shaders::Stage::Pixel, "FOWBaseLayer PS", &bpB));
    C5R_TRY(blob(pCull->sm50[0], shaders::Stage::Vertex, "FOWDrawMask pass 3 VS", &bvC));
    C5R_TRY(blob(pCull->sm50[1], shaders::Stage::Pixel, "FOWDrawMask pass 3 PS", &bpC));
    C5R_TRY(hrOk(dev->CreateVertexShader(bvB->bytes, bvB->size, nullptr, &p->vsBase), "CreateVertexShader (FOWBaseLayer)"));
    C5R_TRY(hrOk(dev->CreatePixelShader(bpB->bytes, bpB->size, nullptr, &p->psBase), "CreatePixelShader (FOWBaseLayer)"));
    C5R_TRY(hrOk(dev->CreateVertexShader(bvC->bytes, bvC->size, nullptr, &p->vsCull), "CreateVertexShader (FOW CULL)"));
    C5R_TRY(hrOk(dev->CreatePixelShader(bpC->bytes, bpC->size, nullptr, &p->psCull), "CreatePixelShader (FOW CULL)"));

    // The quad vertex of both programs [L, the EXE's buffer]: POSITION float3 (corner x, y in {-1, 1}, 0), NORMAL float3
    // (x, y, slot 0..23), TEXCOORD float2; stride 32.
    const D3D11_INPUT_ELEMENT_DESC el[3] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    C5R_TRY(hrOk(dev->CreateInputLayout(el, 3, bvB->bytes, bvB->size, &p->layoutBase), "CreateInputLayout (FOWBaseLayer)"));
    C5R_TRY(hrOk(dev->CreateInputLayout(el, 3, bvC->bytes, bvC->size, &p->layoutCull), "CreateInputLayout (FOW CULL)"));
    {
        // 24 quads; corners in the order (1, 1), (-1, 1), (1, -1), (-1, -1); triangles (2, 1, 0), (3, 1, 2) [L]
        std::vector<float> v;
        std::vector<uint32_t> ix;
        const float cx[4] = {1, -1, 1, -1}, cy[4] = {1, 1, -1, -1};
        for (uint32_t q = 0; q < kSlots; ++q) {
            for (int k = 0; k < 4; ++k) {
                const float c[8] = {cx[k], cy[k], 0.0f, cx[k], cy[k], static_cast<float>(q), (cx[k] + 1.0f) * 0.5f,
                                    (1.0f - cy[k]) * 0.5f};
                v.insert(v.end(), c, c + 8);
            }
            const uint32_t t[6] = {2, 1, 0, 3, 1, 2};
            for (uint32_t k : t) ix.push_back(4 * q + k);
        }
        D3D11_BUFFER_DESC d = {};
        d.ByteWidth = static_cast<UINT>(v.size() * sizeof(float));
        d.Usage = D3D11_USAGE_IMMUTABLE;
        d.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA s = {v.data(), 0, 0};
        C5R_TRY(hrOk(dev->CreateBuffer(&d, &s, &p->vb), "CreateBuffer (quad vertices)"));
        d.ByteWidth = static_cast<UINT>(ix.size() * sizeof(uint32_t));
        d.BindFlags = D3D11_BIND_INDEX_BUFFER;
        s.pSysMem = ix.data();
        C5R_TRY(hrOk(dev->CreateBuffer(&d, &s, &p->ib), "CreateBuffer (quad indices)"));
    }
    C5R_TRY(p->makeDynamicCb(kBaseCbBytes, &p->cbBase));
    C5R_TRY(p->makeDynamicCb(kCullCbBytes, &p->cbCull));
    {
        D3D11_BLEND_DESC b = {};
        b.RenderTarget[0].BlendEnable = FALSE;
        b.RenderTarget[0].SrcBlend = D3D11_BLEND_ZERO;
        b.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
        b.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        b.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
        b.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
        b.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        b.RenderTarget[0].RenderTargetWriteMask = 0;
        C5R_TRY(hrOk(dev->CreateBlendState(&b, &p->blendCull), "CreateBlendState (FOW CULL)"));
        b.RenderTarget[0].BlendEnable = TRUE;
        b.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
        b.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        b.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        b.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
        b.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        C5R_TRY(hrOk(dev->CreateBlendState(&b, &p->blendPlane), "CreateBlendState (planes)"));
    }
    {
        D3D11_DEPTH_STENCIL_DESC d = {};
        d.DepthEnable = TRUE;
        d.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        d.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        d.StencilEnable = FALSE;
        d.FrontFace.StencilFailOp = d.FrontFace.StencilDepthFailOp = d.FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
        d.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
        d.BackFace = d.FrontFace;
        C5R_TRY(hrOk(dev->CreateDepthStencilState(&d, &p->depthCull), "CreateDepthStencilState (FOW CULL)"));
        d.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        C5R_TRY(hrOk(dev->CreateDepthStencilState(&d, &p->depthPlane), "CreateDepthStencilState (planes)"));
    }
    {
        D3D11_RASTERIZER_DESC r = {};
        r.FillMode = D3D11_FILL_SOLID;
        r.CullMode = D3D11_CULL_FRONT;
        r.FrontCounterClockwise = TRUE;
        r.DepthClipEnable = TRUE;
        C5R_TRY(hrOk(dev->CreateRasterizerState(&r, &p->raster), "CreateRasterizerState"));
    }
    {
        D3D11_SAMPLER_DESC s = {};
        s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        s.MaxAnisotropy = 1;   // the EXE's 0 (unused by a linear filter; D3D11 refuses 0)
        s.ComparisonFunc = D3D11_COMPARISON_NEVER;
        s.MinLOD = 0.0f;
        s.MaxLOD = D3D11_FLOAT32_MAX;
        C5R_TRY(hrOk(dev->CreateSamplerState(&s, &p->sampler), "CreateSamplerState"));
    }
    {
        gamefs::GameFiles fs;
        C5R_TRY(fs.open(gameDir));
        for (int i = 0; i < 3; ++i) {
            std::vector<uint8_t> bytes;
            Status r = fs.read(kPlaneFile[i], bytes);
            if (!r.ok()) return Status::fail(Err::NotFound, std::string(kPlaneFile[i]) + " not readable from the install: " + r.str());
            gamefs::DdsImage img;
            Status pr = gamefs::parseDds(bytes.data(), bytes.size(), img);
            if (!pr.ok()) return Status::fail(pr.code, std::string(kPlaneFile[i]) + ": " + pr.msg);
            ID3D11Resource* tex = nullptr;
            Status cr = gamefs::createTexture(dev, img, &tex, &p->cloud[i]);
            rel(tex);
            if (!cr.ok()) return Status::fail(cr.code, std::string(kPlaneFile[i]) + ": " + cr.msg);
        }
    }
    m_impl = p.release();
    return Status::Ok();
}

Status CloudRenderer::draw(ID3D11DeviceContext* ctx, const CloudInput& in, CloudStats* stats)
{
    if (stats) *stats = CloudStats();
    Impl* p = m_impl;
    if (!p) return Status::fail(Err::NotFound, "CloudRenderer::draw: not initialised");
    if (!ctx || !in.colour || !in.depth || !in.mask)
        return Status::fail(Err::BadLayout, "CloudRenderer::draw: no context, colour target, depth or mask");
    if (in.width == 0 || in.height == 0) return Status::fail(Err::BadLayout, "CloudRenderer::draw: viewport 0");
    const MaskInput& g = in.geometry;
    if (!g.views || g.numViews == 0 || g.numViews > kMaxViews)
        return Status::fail(Err::BadLayout, "CloudRenderer::draw: views 0, above " + std::to_string(kMaxViews) + " or null");
    if (!g.map.states || g.map.width == 0 || g.map.height == 0)
        return Status::fail(Err::BadLayout, "CloudRenderer::draw: no plot states or an empty map");
    if (!finiteN(in.fowAnim, 4)) return Status::fail(Err::BadLayout, "CloudRenderer::draw: FOWAnim not finite");
    if (!worldOk(in.world)) return Status::fail(Err::BadLayout, "CloudRenderer::draw: world not valid");
    for (uint32_t v = 0; v < g.numViews; ++v)
        if (!finiteN(g.views[v].viewProj, 16) || !finiteN(g.views[v].overlayProj, 16))
            return Status::fail(Err::BadLayout, "CloudRenderer::draw: a matrix of view " + std::to_string(v) + " not finite");

    {   // the flags only change with the states
        const size_t plots = static_cast<size_t>(g.map.width) * g.map.height;
        if (p->flagsW != g.map.width || p->flagsOf.size() != plots || std::memcmp(p->flagsOf.data(), g.map.states, plots * sizeof(PlotState)) != 0) {
            p->flagsW = 0;
            C5R_TRY(cullFlags(g.map, p->flags));
            p->flagsOf.assign(g.map.states, g.map.states + plots);
            p->flagsW = g.map.width;
        }
    }
    const CloudWorld& w = in.world;
    const int W = static_cast<int>(g.map.width), H = static_cast<int>(g.map.height);

    // per view: the planes' blocks and the culled quads
    struct ViewWork { int32_t blocks[4]; uint32_t cullFirst, cullCount; };
    std::vector<ViewWork> work(g.numViews);
    p->cullWorld.clear();
    uint32_t cullDropped = 0;
    for (uint32_t v = 0; v < g.numViews; ++v) {
        const View& vw = g.views[v];
        if (globe::on()) {   // blocks from all over the map; the hidden ones are left out below
            work[v].blocks[0] = 0;
            work[v].blocks[1] = W;
            work[v].blocks[2] = -1;
            work[v].blocks[3] = H + 1;
        } else {
            C5R_TRY(planeBlocks(vw.viewProj, w, work[v].blocks));
        }
        work[v].cullFirst = static_cast<uint32_t>(p->cullWorld.size() / 16);
        int x0, x1, y0, y1;   // inclusive-exclusive loop bounds
        bool fromFootprint = vw.x1 <= vw.x0;
        water::Footprint fp;
        if (fromFootprint) {
            C5R_TRY(water::viewFootprint(vw.viewProj, toWaterWorld(w), fp));
            x0 = 0; x1 = W; y0 = 0; y1 = H;
        } else {
            x0 = vw.x0; x1 = vw.x1 + 1; y0 = vw.y0; y1 = vw.y1 + 2;   // stock's loop over the same globals
        }
        uint32_t n = 0;
        if (globe::on()) x1 = x0;   // on a globe their depth would not bend
        for (int gx = x0; gx < x1; ++gx)
            for (int gy = y0; gy < y1; ++gy) {
                if (gx < 0 || gx >= W || gy < 0 || gy >= H) continue;
                if (!p->flags[static_cast<size_t>(gy) * W + gx]) continue;
                float hw[2];
                hexToWorldXY(w, gx, gy, hw);
                const float cx = w.sx * kHalf + hw[0];
                const float cy = (w.sy * kHalf + hw[1]) - kCullShiftY;
                if (fromFootprint && (cx < fp.minX - 64.0f || cx > fp.maxX + 64.0f || cy < fp.minY - 128.0f || cy > fp.maxY + 128.0f))
                    continue;
                if (n >= kCullCap) {
                    ++cullDropped;
                    continue;
                }
                float m[16];
                quadWorld(w.sx * kHalf, w.sy * kHalf, cx, cy, kCullHeight, m);
                p->cullWorld.insert(p->cullWorld.end(), m, m + 16);
                ++n;
            }
        work[v].cullCount = n;
    }

    // pipeline
    const D3D11_VIEWPORT vp = {0.0f, 0.0f, static_cast<float>(in.width), static_cast<float>(in.height), 0.0f, 1.0f};
    ctx->RSSetViewports(1, &vp);
    ctx->RSSetState(p->raster);
    ctx->OMSetRenderTargets(1, &in.colour, in.depth);
    const UINT stride = 32, offset = 0;
    ctx->IASetVertexBuffers(0, 1, &p->vb, &stride, &offset);
    ctx->IASetIndexBuffer(p->ib, DXGI_FORMAT_R32_UINT, 0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->HSSetShader(nullptr, nullptr, 0);
    ctx->DSSetShader(nullptr, nullptr, 0);
    ctx->GSSetShader(nullptr, nullptr, 0);
    uint32_t draws = 0;

    // 1. FOW CULL
    {
        ctx->IASetInputLayout(p->layoutCull);
        ctx->VSSetShader(p->vsCull, nullptr, 0);
        ctx->PSSetShader(p->psCull, nullptr, 0);
        ctx->VSSetConstantBuffers(0, 1, &p->cbCull);
        ctx->PSSetConstantBuffers(0, 1, &p->cbCull);
        const float blendFactor[4] = {0, 0, 0, 0};
        ctx->OMSetBlendState(p->blendCull, blendFactor, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(p->depthCull, 0);
        uint8_t cb[kCullCbBytes];
        for (uint32_t v = 0; v < g.numViews; ++v) {
            const ViewWork& vw = work[v];
            for (uint32_t first = 0; first < vw.cullCount; first += kSlots) {
                const uint32_t n = std::min(kSlots, vw.cullCount - first);
                std::memset(cb, 0, sizeof cb);
                for (uint32_t s = 0; s < n; ++s) {
                    float wvp[16];
                    mul44(&p->cullWorld[static_cast<size_t>(vw.cullFirst + first + s) * 16], g.views[v].viewProj, wvp);
                    std::memcpy(cb + 64 * s, wvp, 64);
                }
                C5R_TRY(p->upload(ctx, p->cbCull, cb, sizeof cb));
                ctx->DrawIndexed(6 * n, 0, 0);
                ++draws;
            }
        }
        if (stats) {
            for (const ViewWork& vw : work) stats->cullQuads += vw.cullCount;
            stats->cullDropped = cullDropped;
        }
    }

    // 2. the three planes
    {
        ctx->IASetInputLayout(p->layoutBase);
        const bool round = globe::on();
        if (round) p->buildGlobe();
        const bool own = round && p->vsGlobe && p->psGlobe && p->layoutGlobe && p->cbGlobe;
        globe::LayerScope layer(own ? globe::Layer::Veil : globe::Layer::Ground);
        if (!own) {
            ctx->VSSetShader(p->vsBase, nullptr, 0);
            ctx->PSSetShader(p->psBase, nullptr, 0);
        }
        ctx->VSSetConstantBuffers(0, 1, &p->cbBase);
        ctx->PSSetConstantBuffers(0, 1, &p->cbBase);
        const float blendFactor[4] = {0, 0, 0, 0};
        ctx->OMSetBlendState(p->blendPlane, blendFactor, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(p->depthPlane, 0);
        ID3D11SamplerState* samp[2] = {p->sampler, p->sampler};
        ctx->PSSetSamplers(0, 2, samp);
        if (own) C5R_TRY(p->drawGlobe(ctx, in, W, H, draws, stats));
        std::vector<uint8_t> cb(kBaseCbBytes, 0);
        for (int plane = 0; plane < 3 && !own; ++plane) {
            ID3D11ShaderResourceView* srv[2] = {p->cloud[plane], in.mask};
            ctx->PSSetShaderResources(0, 2, srv);
            const float s = kPlaneAnimScale[plane];
            const float anim[4] = {in.fowAnim[0], in.fowAnim[1], in.fowAnim[2] * s, in.fowAnim[3] * s};
            for (uint32_t v = 0; v < g.numViews; ++v) {
                const ViewWork& vw = work[v];
                const float* vpm = g.views[v].viewProj;
                std::vector<float> quads;   // world matrices in block order (bx outer, by inner), at most kPlaneCap
                const size_t cap = globe::on() ? static_cast<size_t>(W) * (H + 2) * 16 : kPlaneCap * 16;
                for (int bx = vw.blocks[0]; bx < vw.blocks[1] && quads.size() < cap; ++bx)
                    for (int by = vw.blocks[2]; by < vw.blocks[3] && quads.size() < cap; ++by) {
                        const float hx = w.sx * kHalf, hy = w.sy * kHalf;
                        const float cx = (static_cast<float>(bx * 64) * w.sx + hx) + w.minX;
                        const float cy = (static_cast<float>(by * 64) * w.sy + hy) + w.minY;
                        if (globe::on() && globe::boxHidden(cx - 32, cx + 32, cy - 32, cy + 32, 0, kPlaneHeight[plane])) continue;
                        float m[16];
                        quadWorld(hx, hy, cx, cy, kPlaneHeight[plane], m);
                        quads.insert(quads.end(), m, m + 16);
                    }
                const uint32_t total = static_cast<uint32_t>(quads.size() / 16);
                if (stats) stats->planeQuads[plane] += total;
                for (uint32_t first = 0; first < total; first += kSlots) {
                    const uint32_t n = std::min(kSlots, total - first);
                    std::fill(cb.begin(), cb.end(), static_cast<uint8_t>(0));
                    for (uint32_t q = 0; q < n; ++q) {
                        const float* world = &quads[static_cast<size_t>(first + q) * 16];
                        float wvp[16];
                        mul44(world, vpm, wvp);
                        std::memcpy(cb.data() + 64 * q, wvp, 64);
                        std::memcpy(cb.data() + kOffWorld + 64 * q, world, 64);
                    }
                    std::memcpy(cb.data() + kOffOverlay, g.views[v].overlayProj, 64);
                    std::memcpy(cb.data() + kOffAnim, anim, 16);
                    C5R_TRY(p->upload(ctx, p->cbBase, cb.data(), kBaseCbBytes));
                    ctx->DrawIndexed(6 * n, 0, 0);
                    ++draws;
                }
            }
        }
        ID3D11ShaderResourceView* none[2] = {nullptr, nullptr};
        ctx->PSSetShaderResources(0, 2, none);
    }
    if (stats) stats->draws = draws;
    return Status::Ok();
}

ID3D11ShaderResourceView* CloudRenderer::cloudBase() const { return m_impl ? m_impl->cloud[0] : nullptr; }

ID3D11ShaderResourceView* CloudRenderer::planeTexture(uint32_t i) const
{
    return m_impl && i < 3 ? m_impl->cloud[i] : nullptr;
}

} // namespace fow
} // namespace c5r
