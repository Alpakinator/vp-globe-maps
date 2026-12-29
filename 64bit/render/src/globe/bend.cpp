// bend.cpp - see c5r/globe/bend.h
// SPDX-License-Identifier: GPL-3.0-or-later
#include "c5r/globe/bend.h"

#include <d3d11shader.h>
#include <d3dcompiler.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "c5r/globe/globe.h"

namespace c5r {
namespace globe {
namespace {

#include "forward.inl"

const char kConstants[] = R"(
cbuffer Globe : register(b0) {
    row_major float4x4 cUnproj;    // clip -> offset from the touching point (x, y), height, 1
    row_major float4x4 cProj;      // the same space, bent -> clip
    float4 cLatInt;                // whole part of the touching point's lattice place (q, r); N; radius
    float4 cLat;                   // its fraction; lattice units per world unit in x and y
    float4 cEast, cNorth, cUp;     // the sphere's axes at the touching point
    float4 cEyeDir;                // the sphere point under the camera; w the horizon's cosine
};
)";

// resolve() and toSphere() are CvGlobeNet.h's, in shader form; keep the two alike.
const char kNet[] = R"(
static const float PI = 3.14159265358979;
static const float EDGE = 1.10714871779409;

void turnCW(inout float2 v)  { v = float2(v.x + v.y, -v.x); }
void turnCCW(inout float2 v) { v = float2(-v.y, v.x + v.y); }

float3 corner(float l, float up) { float a = 2 * PI * l / 5; return float3(0.894427191 * cos(a), 0.894427191 * sin(a), up * 0.447213595); }

// strip: the pole triangle the point belongs to when that is known (given), else the nearest one
float3 toSphereOf(float2 at, float N, float strip, bool given) {
    float3 w, v0, v1, v2;
    if (at.y >= N && at.y <= 2 * N) {
        float a = at.x / N;
        float k = floor(a);
        a -= k;
        float b = (at.y - N) / N;
        if (a + b <= 1) {
            w = float3(1 - a - b, a, b);
            v0 = corner(k + 0.5, -1); v1 = corner(k + 1.5, -1); v2 = corner(k + 1, 1);
        } else {
            w = float3(1 - a, a + b - 1, 1 - b);
            v0 = corner(k + 1, 1); v1 = corner(k + 2, 1); v2 = corner(k + 1.5, -1);
        }
    } else {
        const bool north = at.y > 2 * N;
        float2 s = north ? at : float2(-at.x, 3 * N - at.y);
        float x2 = 2 * s.x + s.y - 3 * N;
        float k = given ? strip : floor((x2 + N) / (2 * N));
        x2 -= 2 * N * k;
        float2 v = float2(s.x - k * N, s.y - 3 * N);
        float n = 0;
        if (x2 < 0) { [loop] for (int i = 0; i < 4 && !(v.y < 0 && v.x >= -1e-4); i++) { turnCCW(v); n--; } }
        else        { [loop] for (int j = 0; j < 4 && !(v.y < 0 && v.x + v.y < 1e-4); j++) { turnCW(v); n++; } }
        k += n;
        // corners of the triangle under apex k: weights from the apex offset
        const float a = v.x / N, b = 1 + v.y / N;
        w = float3(1 - a - b, a, b);
        if (north) { v0 = corner(k + 1, 1); v1 = corner(k + 2, 1); v2 = float3(0, 0, 1); }
        else       { v0 = corner(-k + 0.5, -1); v1 = corner(-k - 0.5, -1); v2 = float3(0, 0, -1); }
    }
    w = sin(w * EDGE);
    return normalize(w.x * v0 + w.y * v1 + w.z * v2);
}
float3 toSphere(float2 at, float N) { return toSphereOf(at, N, 0, false); }
)";

const char kMain[] = R"(
struct O { V v; float4 cut : SV_ClipDistance0; };

struct P { float2 lat; float3 on; float4 pos; };

float2 lattice(float3 p) {
    float2 s = p.xy * cLat.zw;
    return cLatInt.xy + (cLat.xy + float2(s.x - 0.5 * s.y, s.y));
}

P place(float4 clip, float strip, bool given) {
    P p;
    float4 w = mul(clip, cUnproj);
    float3 at = w.xyz / w.w;
    p.lat = lattice(at);
    p.on = toSphereOf(p.lat, cLatInt.z, strip, given);
    float k = cLatInt.w + at.z;
    float3 b = float3(dot(p.on, cEast.xyz) * k, dot(p.on, cNorth.xyz) * k, dot(p.on, cUp.xyz) * k - cLatInt.w);
    p.pos = mul(float4(b, 1), cProj);
    return p;
}

void put(inout TriangleStream<O> s, V v, float4 pos, float4 cut) {
    O o;
    o.v = v;
    o.v.POS = pos;
    o.cut = cut;
    s.Append(o);
}

// The three corners are three variables: Wine's shader compiler gives an array of structs one place for all of them.
[maxvertexcount(MAXV)]
void main(triangle V i[3], inout TriangleStream<O> s) {
    P a = place(i[0].POS, 0, false);
    P b = place(i[1].POS, 0, false);
    P c = place(i[2].POS, 0, false);
    // wholly behind the globe
    if (max(max(dot(a.on, cEyeDir.xyz), dot(b.on, cEyeDir.xyz)), dot(c.on, cEyeDir.xyz)) < cEyeDir.w) return;
#if GROUND
    const float N = cLatInt.z;
    const float top = max(max(a.lat.y, b.lat.y), c.lat.y), low = min(min(a.lat.y, b.lat.y), c.lat.y);
    if (top > 2 * N || low < N) {
        const bool north = top > 2 * N;
        const float2 la = north ? a.lat : float2(-a.lat.x, 3 * N - a.lat.y);
        const float2 lb = north ? b.lat : float2(-b.lat.x, 3 * N - b.lat.y);
        const float2 lc = north ? c.lat : float2(-c.lat.x, 3 * N - c.lat.y);
        const float3 q = float3(la.x, lb.x, lc.x), qr = q + float3(la.y, lb.y, lc.y), x2 = q + qr;
        const float j = round(((x2.x + x2.y + x2.z) / 3 - 2 * N) / (2 * N));   // the gap nearest the triangle
        const float axis = 2 * j * N + 2 * N;
        const float room = 0.002;
        const bool both = max(max(x2.x, x2.y), x2.z) > axis && min(min(x2.x, x2.y), x2.z) < axis;
        if (max(max(x2.x, x2.y), x2.z) > axis) {
            if (both) { a = place(i[0].POS, j, true); b = place(i[1].POS, j, true); c = place(i[2].POS, j, true); }
            const float3 e = q - j * N + room, f = (j + 3) * N - qr + room, h = x2 - axis;
            put(s, i[0], a.pos, float4(e.x, f.x, h.x, 1));
            put(s, i[1], b.pos, float4(e.y, f.y, h.y, 1));
            put(s, i[2], c.pos, float4(e.z, f.z, h.z, 1));
            s.RestartStrip();
        }
        if (min(min(x2.x, x2.y), x2.z) < axis) {
            if (both) { a = place(i[0].POS, j - 1, true); b = place(i[1].POS, j - 1, true); c = place(i[2].POS, j - 1, true); }
            const float3 e = (j + 2) * N - qr + room, f = q - (j - 1) * N + room, h = axis - x2;
            put(s, i[0], a.pos, float4(e.x, f.x, h.x, 1));
            put(s, i[1], b.pos, float4(e.y, f.y, h.y, 1));
            put(s, i[2], c.pos, float4(e.z, f.z, h.z, 1));
            s.RestartStrip();
        }
        return;
    }
#endif
    put(s, i[0], a.pos, 1);
    put(s, i[1], b.pos, 1);
    put(s, i[2], c.pos, 1);
    s.RestartStrip();
}
)";

struct Element {
    std::string name;
    UINT index, reg, mask, type;
    bool position;
};
struct Stage {   // one output signature with its two geometry shaders
    std::vector<Element> out;
    std::string key, why;
    ID3D11GeometryShader* gs[2] = {nullptr, nullptr};
    bool tried[2] = {false, false};
};

struct Constants {
    float unproj[16], proj[16], latInt[4], lat[4], east[4], north[4], up[4], eyeDir[4];
};

Layer s_layer = Layer::Ground;

}  // namespace

struct Bend::Impl {
    struct Device : ForwardDevice {
        Impl* o = nullptr;
        HRESULT STDMETHODCALLTYPE CreateVertexShader(const void* b, SIZE_T n, ID3D11ClassLinkage* l, ID3D11VertexShader** out) override {
            const HRESULT h = r->CreateVertexShader(b, n, l, out);
            if (SUCCEEDED(h) && out && *out) o->note(*out, b, n);
            return h;
        }
        HRESULT STDMETHODCALLTYPE CreateDomainShader(const void* b, SIZE_T n, ID3D11ClassLinkage* l, ID3D11DomainShader** out) override {
            const HRESULT h = r->CreateDomainShader(b, n, l, out);
            if (SUCCEEDED(h) && out && *out) o->note(*out, b, n);
            return h;
        }
        void STDMETHODCALLTYPE GetImmediateContext(ID3D11DeviceContext** out) override {
            *out = &o->ctx;
            o->ctx.AddRef();
        }
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
            if (id != __uuidof(ID3D11Device)) return r->QueryInterface(id, out);
            *out = this;
            AddRef();
            return S_OK;
        }
        ULONG STDMETHODCALLTYPE AddRef() override { return r->AddRef(); }    // the wrapper lives as long as its Bend
        ULONG STDMETHODCALLTYPE Release() override { return r->Release(); }
    } dev;

    struct Context : ForwardContext {
        Impl* o = nullptr;
        ULONG STDMETHODCALLTYPE AddRef() override { return r->AddRef(); }
        ULONG STDMETHODCALLTYPE Release() override { return r->Release(); }
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
            if (id != __uuidof(ID3D11DeviceContext)) return r->QueryInterface(id, out);
            *out = this;
            AddRef();
            return S_OK;
        }
        void STDMETHODCALLTYPE GetDevice(ID3D11Device** out) override {
            *out = &o->dev;
            o->dev.AddRef();
        }
        void STDMETHODCALLTYPE VSSetShader(ID3D11VertexShader* s, ID3D11ClassInstance* const* c, UINT n) override {
            o->vs = s;
            r->VSSetShader(s, c, n);
        }
        void STDMETHODCALLTYPE DSSetShader(ID3D11DomainShader* s, ID3D11ClassInstance* const* c, UINT n) override {
            o->ds = s;
            r->DSSetShader(s, c, n);
        }
        void STDMETHODCALLTYPE GSSetShader(ID3D11GeometryShader* s, ID3D11ClassInstance* const* c, UINT n) override {
            o->bound = s;
            r->GSSetShader(s, c, n);
        }
        void STDMETHODCALLTYPE OMSetRenderTargets(UINT n, ID3D11RenderTargetView* const* v, ID3D11DepthStencilView* d) override {
            o->target(n && v ? v[0] : nullptr, d);
            r->OMSetRenderTargets(n, v, d);
        }
        void STDMETHODCALLTYPE ClearState() override {
            o->vs = nullptr;
            o->ds = nullptr;
            o->bound = nullptr;
            o->inScene = false;
            r->ClearState();
        }
        void STDMETHODCALLTYPE DrawIndexed(UINT a, UINT b, INT c) override { o->stage(); r->DrawIndexed(a, b, c); }
        void STDMETHODCALLTYPE Draw(UINT a, UINT b) override { o->stage(); r->Draw(a, b); }
        void STDMETHODCALLTYPE DrawIndexedInstanced(UINT a, UINT b, UINT c, INT d, UINT e) override { o->stage(); r->DrawIndexedInstanced(a, b, c, d, e); }
        void STDMETHODCALLTYPE DrawInstanced(UINT a, UINT b, UINT c, UINT d) override { o->stage(); r->DrawInstanced(a, b, c, d); }
        void STDMETHODCALLTYPE DrawAuto() override { o->stage(); r->DrawAuto(); }
        void STDMETHODCALLTYPE DrawIndexedInstancedIndirect(ID3D11Buffer* a, UINT b) override { o->stage(); r->DrawIndexedInstancedIndirect(a, b); }
        void STDMETHODCALLTYPE DrawInstancedIndirect(ID3D11Buffer* a, UINT b) override { o->stage(); r->DrawInstancedIndirect(a, b); }
    } ctx;

    LogFn log = nullptr;
    std::mutex lock;   // shaders may be made on another thread
    std::unordered_map<ID3D11DeviceChild*, Stage*> stages;
    std::map<std::string, std::unique_ptr<Stage>> bySignature;
    ID3D11Buffer* cb = nullptr;
    ID3D11VertexShader* vs = nullptr;
    ID3D11DomainShader* ds = nullptr;
    ID3D11GeometryShader* bound = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;   // the scene's targets, not referenced
    ID3D11DepthStencilView* dsv = nullptr;
    bool active = false, inScene = false;
    long long draws = 0, failures = 0;

    void say(const char* f, const char* a, const char* b = "") {
        if (!log) return;
        char line[900];
        std::snprintf(line, sizeof line, f, a, b);
        log(line);
    }

    void note(ID3D11DeviceChild* shader, const void* code, size_t size) {
        ID3D11ShaderReflection* rf = nullptr;
        std::vector<Element> e;
        std::string key;
        if (SUCCEEDED(D3DReflect(code, size, __uuidof(ID3D11ShaderReflection), reinterpret_cast<void**>(&rf))) && rf) {
            D3D11_SHADER_DESC d = {};
            rf->GetDesc(&d);
            for (UINT i = 0; i < d.OutputParameters; ++i) {
                D3D11_SIGNATURE_PARAMETER_DESC s = {};
                if (FAILED(rf->GetOutputParameterDesc(i, &s))) continue;
                Element x;
                x.name = s.SemanticName ? s.SemanticName : "";
                x.index = s.SemanticIndex;
                x.reg = s.Register;
                x.mask = s.Mask;
                x.type = static_cast<UINT>(s.ComponentType);
                x.position = s.SystemValueType == D3D_NAME_POSITION;
                e.push_back(x);
                char t[160];
                std::snprintf(t, sizeof t, "%s%u:%u:%x:%u ", x.name.c_str(), x.index, x.reg, x.mask, x.type);
                key += t;
            }
            rf->Release();
        }
        std::lock_guard<std::mutex> g(lock);
        std::unique_ptr<Stage>& st = bySignature[key];
        if (!st) {
            st.reset(new Stage);
            st->out = e;
            st->key = key;
        }
        stages[shader] = st.get();   // an address reused by a later shader is noted again at its creation
    }

    void target(ID3D11RenderTargetView* v, ID3D11DepthStencilView* d) {
        inScene = active && ((v && v == rtv) || (!v && d && d == dsv));
    }

    ID3D11GeometryShader* shader(Stage& st, bool ground) {
        const int w = ground ? 1 : 0;
        if (st.tried[w]) return st.gs[w];
        st.tried[w] = true;
        std::string src = std::string(kConstants) + kNet, pos;
        src += "struct V {\n";
        // members in register order; the packing rule then gives back the same registers (checked below)
        std::vector<Element> e = st.out;
        for (size_t i = 0; i < e.size(); ++i) {
            int n = 0;
            for (UINT m = e[i].mask; m; m >>= 1) ++n;       // up to the highest component
            int lo = 0;
            while (lo < 4 && !(e[i].mask >> lo & 1)) ++lo;
            n -= lo;
            char t[200];
            std::snprintf(t, sizeof t, "    %s%s%d m%zu : %s%u;\n", e[i].type == D3D_REGISTER_COMPONENT_FLOAT32 ? "" : "nointerpolation ",
                          e[i].type == D3D_REGISTER_COMPONENT_UINT32 ? "uint" : e[i].type == D3D_REGISTER_COMPONENT_SINT32 ? "int" : "float", n, i,
                          e[i].name.c_str(), e[i].index);
            src += t;
            if (e[i].position) pos = "m" + std::to_string(i);
        }
        src += "};\n";
        if (pos.empty()) {
            st.why = "no SV_Position";
            return nullptr;
        }
        src += kMain;
        const D3D_SHADER_MACRO mac[] = {{"POS", pos.c_str()}, {"GROUND", ground ? "1" : "0"}, {"MAXV", ground ? "6" : "3"}, {nullptr, nullptr}};
        ID3DBlob *b = nullptr, *err = nullptr;
        HRESULT h = D3DCompile(src.data(), src.size(), "globe_bend.hlsl", mac, nullptr, "main", "gs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &b, &err);
        if (FAILED(h) || !b) {
            st.why = err ? static_cast<const char*>(err->GetBufferPointer()) : "compile failed";
            if (err) err->Release();
            say("LOUD: globe: the bending stage for outputs [%s] did not compile: %s", st.key.c_str(), st.why.c_str());
            return nullptr;
        }
        if (err) err->Release();
        ID3D11ShaderReflection* rf = nullptr;
        bool same = SUCCEEDED(D3DReflect(b->GetBufferPointer(), b->GetBufferSize(), __uuidof(ID3D11ShaderReflection), reinterpret_cast<void**>(&rf))) && rf;
        for (size_t i = 0; same && i < e.size(); ++i) {
            D3D11_SIGNATURE_PARAMETER_DESC a = {}, c = {};
            same = SUCCEEDED(rf->GetInputParameterDesc(static_cast<UINT>(i), &a)) && SUCCEEDED(rf->GetOutputParameterDesc(static_cast<UINT>(i), &c)) &&
                   a.Register == e[i].reg && c.Register == e[i].reg && a.Mask == e[i].mask && c.Mask == e[i].mask;
        }
        if (rf) rf->Release();
        if (!same) {
            st.why = "registers differ";
            say("LOUD: globe: the bending stage for outputs [%s] has other registers: not drawn%s", st.key.c_str());
        } else if (FAILED(h = dev.r->CreateGeometryShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &st.gs[w]))) {
            st.why = "CreateGeometryShader failed";
            st.gs[w] = nullptr;
            say("LOUD: globe: CreateGeometryShader failed for outputs [%s]%s", st.key.c_str());
        } else
            say("globe: bending stage (%s) for outputs [%s]", ground ? "ground" : "object", st.key.c_str());
        b->Release();
        return st.gs[w];
    }

    void stage() {
        ID3D11GeometryShader* want = nullptr;
        if (inScene && s_layer != Layer::Off) {
            ID3D11DeviceChild* last = ds ? static_cast<ID3D11DeviceChild*>(ds) : static_cast<ID3D11DeviceChild*>(vs);
            std::lock_guard<std::mutex> g(lock);
            auto it = stages.find(last);
            if (it != stages.end()) want = shader(*it->second, s_layer == Layer::Ground);
            if (want) ++draws;
            else ++failures;
        }
        if (want != bound) {
            ctx.r->GSSetShader(want, nullptr, 0);
            bound = want;
            if (want) ctx.r->GSSetConstantBuffers(0, 1, &cb);
        }
    }

    void release() {
        for (auto& s : bySignature)
            for (ID3D11GeometryShader*& g : s.second->gs) {
                if (g) g->Release();
                g = nullptr;
            }
        bySignature.clear();
        stages.clear();
        if (cb) cb->Release();
        cb = nullptr;
        if (ctx.r) ctx.r->Release();
        if (dev.r) dev.r->Release();
        ctx.r = nullptr;
        dev.r = nullptr;
        vs = nullptr;
        ds = nullptr;
        bound = nullptr;
        active = inScene = false;
    }
};

Bend::Bend() : p_(new Impl) {
    p_->dev.o = p_.get();
    p_->ctx.o = p_.get();
}
Bend::~Bend() { p_->release(); }

void Bend::wrap(ID3D11Device* dev, ID3D11DeviceContext* ctx, LogFn log) {
    p_->release();
    p_->dev.r = dev;
    p_->ctx.r = ctx;
    p_->log = log;
    if (dev) dev->AddRef();
    if (ctx) ctx->AddRef();
}
void Bend::reset() { p_->release(); }
ID3D11Device* Bend::device() const { return p_->dev.r ? &p_->dev : nullptr; }
ID3D11DeviceContext* Bend::context() const { return p_->ctx.r ? &p_->ctx : nullptr; }
long long Bend::draws() const { return p_->draws; }
long long Bend::failures() const { return p_->failures; }

void Bend::begin(ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv) {
    Impl& p = *p_;
    p.active = p.inScene = false;
    if (!on() || !p.dev.r) return;
    const Frame& f = frame();
    Constants c = {};
    for (int i = 0; i < 16; ++i) {
        c.unproj[i] = static_cast<float>(f.unproj[i]);
        c.proj[i] = static_cast<float>(f.proj[i]);
    }
    double q = f.q;
    const double w = 5.0 * f.n;
    q -= std::floor(q / w) * w;
    c.latInt[0] = static_cast<float>(std::floor(q));
    c.latInt[1] = static_cast<float>(std::floor(f.r));
    c.latInt[2] = static_cast<float>(f.n);
    c.latInt[3] = static_cast<float>(f.radius);
    c.lat[0] = static_cast<float>(q - std::floor(q));
    c.lat[1] = static_cast<float>(f.r - std::floor(f.r));
    c.lat[2] = static_cast<float>(1.0 / (64.0 * f.place.sx));
    c.lat[3] = static_cast<float>(1.0 / (64.0 * f.place.sy));
    auto put = [](float* o, const GlobeNet::Vec& v, double l) {
        o[0] = static_cast<float>(v.x);
        o[1] = static_cast<float>(v.y);
        o[2] = static_cast<float>(v.z);
        o[3] = static_cast<float>(l);
    };
    put(c.east, f.east, 0);
    put(c.north, f.north, 0);
    put(c.up, f.up, 0);
    put(c.eyeDir, f.eyeDir, f.cosHorizon);
    if (!p.cb) {
        D3D11_BUFFER_DESC d = {};
        d.ByteWidth = sizeof(Constants);
        d.Usage = D3D11_USAGE_DEFAULT;
        d.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(p.dev.r->CreateBuffer(&d, nullptr, &p.cb))) return;
    }
    p.ctx.r->UpdateSubresource(p.cb, 0, nullptr, &c, 0, 0);
    p.rtv = rtv;
    p.dsv = dsv;
    p.active = true;
    s_layer = Layer::Ground;
}

void Bend::end() {
    Impl& p = *p_;
    p.active = p.inScene = false;
    if (p.bound && p.ctx.r) p.ctx.r->GSSetShader(nullptr, nullptr, 0);
    p.bound = nullptr;
}

const char* netShader() { return kNet; }

void setLayer(Layer l) { s_layer = l; }
LayerScope::LayerScope(Layer l) : before(s_layer) { s_layer = l; }
LayerScope::~LayerScope() { s_layer = before; }

}  // namespace globe
}  // namespace c5r
