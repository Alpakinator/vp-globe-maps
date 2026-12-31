// bend.cpp - see c5r/globe/bend.h
// SPDX-License-Identifier: GPL-3.0-or-later
#include "c5r/globe/bend.h"

#include <d3d11shader.h>
#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "../../../shell/common/globe_hlsl.h"
#include "../../../shell/common/hlsl_ahead.h"
#include "c5r/globe/ahead.h"
#include "c5r/globe/globe.h"
#include "c5r/globe/lit.h"

namespace c5r {
namespace globe {
namespace {

using globehlsl::kConstants;
using globehlsl::kMain;
using globehlsl::kNet;
using globehlsl::kSeen;
using globehlsl::kShadow;

#include "forward.inl"

struct Element {
    std::string name;
    UINT index, reg, mask, type;
    bool position;
};
struct Stage {   // one output signature with its geometry shaders: whole or cut, plain or with the light
    std::vector<Element> out;
    std::string key, why;
    ID3D11GeometryShader* gs[12] = {};   // the last four: into the map of shadows; the ice, plain and with the light; a veil
    bool tried[12] = {};
};

// The bending stage's program for the outputs e; pos: the member with the clip position, empty when there is none.
std::string source(const std::vector<Element>& e, bool shadow, bool veil, std::string& pos) {
    std::string src = std::string(kConstants) + kNet + kSeen;
    src += "struct V {\n";
    // members in register order; the packing rule then gives back the same registers (checked below)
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
    if (veil) {
        src += "V part(V a, V b, float t) {\n    V v = a;\n";
        for (size_t i = 0; i < e.size(); ++i)
            if (e[i].type == D3D_REGISTER_COMPONENT_FLOAT32) src += "    v.m" + std::to_string(i) + " = lerp(a.m" + std::to_string(i) + ", b.m" + std::to_string(i) + ", t);\n";
        src += "    return v;\n}\n";
    }
    src += shadow ? kShadow : kMain;
    return src;
}

struct Kind {
    bool ground, light, seam, shadow, ice, veil;
};

// ahead: only have it compiled on another thread, for later
HRESULT compile(const std::string& src, const std::string& pos, const Kind& k, bool ahead, ID3DBlob** b, ID3DBlob** err, double* ms) {
    const char* const fog = k.veil ? "0" : (k.ground || k.seam) && !k.ice ? "1" : "2";
    const D3D_SHADER_MACRO mac[] = {{"FOG", fog}, {"POS", pos.c_str()}, {"GROUND", k.ground ? "1" : "0"}, {"MAXV", k.veil ? "11" : k.ground ? "6" : "3"}, {"OVERLAY", "0"}, {"LIT", k.light ? "1" : "0"}, {"SEAM", k.seam ? "1" : "0"}, {"SINK", k.ice ? "1" : "0"}, {"VEIL", k.veil ? "1" : "0"}, {nullptr, nullptr}};
    if (!ahead) return hlslahead::Compile(&D3DCompile, src.data(), src.size(), "globe_bend.hlsl", mac, "main", "gs_5_0", b, err, ms);
    hlslahead::Ahead(&D3DCompile, src.data(), src.size(), "globe_bend.hlsl", mac, "main", "gs_5_0");
    return S_OK;
}

struct Wanted {
    Kind kind;
    const char* outputs;   // a Stage's key
};

// The stages the renderer's own programs need, as the log names them ("bending stage"), the longest to compile first. One
// that is missing here is made at its first draw; one too many costs a moment of another thread.
const Wanted* wanted(size_t& n) {
    static const Kind ice = {true, true, false, false, true, false}, litGround = {true, true, false, false, false, false},
                      veil = {true, false, false, false, false, true}, ground = {true, false, false, false, false, false},
                      seam = {false, false, true, false, false, false}, lit = {false, true, false, false, false, false},
                      object = {false, false, false, false, false, false}, shadow = {false, false, false, true, false, false};
    static const char kIce[] = "TEXCOORD0:0:7:3 TEXCOORD1:1:7:3 TEXCOORD2:2:7:3 TEXCOORD3:3:3:3 TEXCOORD4:3:c:3 TEXCOORD5:4:3:3 SV_Position0:5:f:3 ";
    static const char kWater[] = "SV_Position0:0:f:3 TEXCOORD0:1:3:3 TEXCOORD1:1:c:3 TEXCOORD2:2:3:3 TEXCOORD3:2:c:3 TEXCOORD4:3:7:3 TEXCOORD5:4:7:3 TEXCOORD6:5:f:3 ";
    static const char kTerrain[] = "SV_POSITION0:0:f:3 NORMAL0:1:7:3 TEXCOORD0:2:f:3 TEXCOORD1:3:f:3 TEXCOORD2:4:7:3 TEXCOORD3:5:3:3 ";
    static const char kModel[] = "SV_Position0:0:f:3 TEXCOORD0:1:f:3 TEXCOORD1:2:7:3 TEXCOORD2:3:3:3 TEXCOORD3:3:c:3 NORMAL0:4:7:3 ";
    static const char kUnit[] = "SV_Position0:0:f:3 TEXCOORD0:1:f:3 TEXCOORD1:2:f:3 TEXCOORD2:3:7:3 TEXCOORD3:4:7:3 InstID0:5:1:1 ";
    static const char kPicture[] = "SV_Position0:0:f:3 TEXCOORD0:1:3:3 TEXCOORD1:1:c:3 ";
    static const Wanted list[] = {{ice, kIce},
                                  {litGround, kWater},
                                  {ground, kTerrain},
                                  {veil, kPicture},
                                  {ground, kPicture},
                                  {ground, "TEXCOORD0:0:3:3 TEXCOORD1:0:c:3 SV_Position0:1:f:3 "},
                                  {seam, kTerrain},
                                  {object, "SV_POSITION0:0:f:3 TEXCOORD0:1:f:3 TEXCOORD1:2:7:3 TEXCOORD2:3:3:3 TEXCOORD3:3:c:3 "},
                                  {lit, kModel},
                                  {lit, kUnit},
                                  {shadow, kModel},
                                  {shadow, kUnit},
                                  {shadow, kIce},
                                  {shadow, "SV_Position0:0:f:3 TEXCOORD0:1:7:3 InstanceID0:2:1:1 "}};
    n = sizeof list / sizeof list[0];
    return list;
}

std::vector<Element> elements(const char* p) {   // a key, read back
    std::vector<Element> e;
    char name[32];
    unsigned reg, mask, type;
    int n = 0;
    while (std::sscanf(p, "%31[^:]:%u:%x:%u %n", name, &reg, &mask, &type, &n) == 4) {
        Element o;
        const size_t end = std::strlen(name) - 1;       // the index is one digit
        o.name.assign(name, end);
        o.index = static_cast<UINT>(name[end] - '0');
        o.reg = reg;
        o.mask = mask;
        o.type = type;
        o.position = o.name == "SV_Position" || o.name == "SV_POSITION";
        e.push_back(o);
        p += n;
    }
    return e;
}

struct Fresh {       // a vertex shader whose pairs are still to be drawn
    ID3D11VertexShader* vs;
    ID3D11InputLayout* in;
    Stage* st;
};

struct Lit {     // a pixel shader that takes the light from the bending stage
    struct Made {
        UINT after;      // the first register after those of what is drawn
        bool fade, lit;
        UINT reg;        // where the light, or without one the fading, comes in
        ID3D11PixelShader* ps;
    };
    std::vector<uint8_t> code;
    std::vector<LightConstant> rows;
    bool light = false, seam = false;    // takes light; is drawn in Layer::Seam
    std::vector<Made> made;
    void release() {
        for (Made& m : made)
            if (m.ps) m.ps->Release();
        made.clear();
    }
};

struct Constants {
    float unproj[16], proj[16], latInt[4], lat[4], east[4], north[4], up[4], eyeDir[4], eyeAt[4], touch[4], seen[4], seen2[4];
};

Layer s_layer = Layer::Ground;
float s_sea = 10;
float s_window[4] = {};                   // of the fog mask, see Bend::seen
ID3D11SamplerState* s_shadow = nullptr;   // of the one Bend

}  // namespace

struct Bend::Impl {
    struct Device : ForwardDevice {
        Impl* o = nullptr;
        HRESULT STDMETHODCALLTYPE CreateVertexShader(const void* b, SIZE_T n, ID3D11ClassLinkage* l, ID3D11VertexShader** out) override {
            const HRESULT h = r->CreateVertexShader(b, n, l, out);
            if (SUCCEEDED(h) && out && *out) {
                Stage* const st = o->note(*out, b, n);
                o->wait(*out, *st, b, n);
            }
            return h;
        }
        HRESULT STDMETHODCALLTYPE CreateDomainShader(const void* b, SIZE_T n, ID3D11ClassLinkage* l, ID3D11DomainShader** out) override {
            const HRESULT h = r->CreateDomainShader(b, n, l, out);
            if (SUCCEEDED(h) && out && *out) o->note(*out, b, n);
            return h;
        }
        HRESULT STDMETHODCALLTYPE CreatePixelShader(const void* b, SIZE_T n, ID3D11ClassLinkage* l, ID3D11PixelShader** out) override {
            const HRESULT h = r->CreatePixelShader(b, n, l, out);
            if (SUCCEEDED(h) && out && *out) o->notePixel(*out, b, n);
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
        void STDMETHODCALLTYPE PSSetShader(ID3D11PixelShader* s, ID3D11ClassInstance* const* c, UINT n) override {
            o->ps = o->psBound = s;
            r->PSSetShader(s, c, n);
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
            o->ps = o->psBound = nullptr;
            o->inScene = false;
            r->ClearState();
        }
        void STDMETHODCALLTYPE DrawIndexed(UINT a, UINT b, INT c) override { if (o->stage()) r->DrawIndexed(a, b, c); }
        void STDMETHODCALLTYPE Draw(UINT a, UINT b) override { if (o->stage()) r->Draw(a, b); }
        void STDMETHODCALLTYPE DrawIndexedInstanced(UINT a, UINT b, UINT c, INT d, UINT e) override { if (o->stage()) r->DrawIndexedInstanced(a, b, c, d, e); }
        void STDMETHODCALLTYPE DrawInstanced(UINT a, UINT b, UINT c, UINT d) override { if (o->stage()) r->DrawInstanced(a, b, c, d); }
        void STDMETHODCALLTYPE DrawAuto() override { if (o->stage()) r->DrawAuto(); }
        void STDMETHODCALLTYPE DrawIndexedInstancedIndirect(ID3D11Buffer* a, UINT b) override { if (o->stage()) r->DrawIndexedInstancedIndirect(a, b); }
        void STDMETHODCALLTYPE DrawInstancedIndirect(ID3D11Buffer* a, UINT b) override { if (o->stage()) r->DrawInstancedIndirect(a, b); }
    } ctx;

    LogFn log = nullptr;
    std::mutex lock;   // shaders may be made on another thread
    std::unordered_map<ID3D11DeviceChild*, Stage*> stages;
    std::map<std::string, std::unique_ptr<Stage>> bySignature;
    std::vector<Fresh> fresh;
    ID3D11Buffer *cb = nullptr, *cbShadow = nullptr;
    ID3D11RenderTargetView* rtvShadow = nullptr;
    ID3D11BlendState* over = nullptr;
    ID3D11SamplerState* edge = nullptr;
    ID3D11ShaderResourceView* mask = nullptr;   // what was seen; the fog's, not referenced
    ID3D11SamplerState* smooth = nullptr;
    ID3D11VertexShader* vs = nullptr;
    ID3D11DomainShader* ds = nullptr;
    ID3D11GeometryShader* bound = nullptr;
    ID3D11PixelShader *ps = nullptr, *psBound = nullptr;   // as the renderer set it, as it is
    std::unordered_map<ID3D11PixelShader*, Lit> lit;
    ID3D11RenderTargetView* rtv = nullptr;   // the scene's targets, not referenced
    ID3D11DepthStencilView* dsv = nullptr;
    bool active = false, inScene = false, inShadow = false;
    long long draws = 0, failures = 0;

    void say(const char* f, const char* a, const char* b = "") {
        if (!log) return;
        char line[900];
        std::snprintf(line, sizeof line, f, a, b);
        log(line);
    }

    Stage* note(ID3D11DeviceChild* shader, const void* code, size_t size) {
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
        return st.get();
    }

    // For prepare(): the shader, and an input layout with all it reads.
    void wait(ID3D11VertexShader* s, Stage& st, const void* code, size_t size) {
        size_t n;
        const Wanted* const list = wanted(n);
        bool any = false;
        for (size_t i = 0; i < n; ++i) any = any || st.key == list[i].outputs;
        ID3D11ShaderReflection* rf = nullptr;
        if (!any || FAILED(D3DReflect(code, size, __uuidof(ID3D11ShaderReflection), reinterpret_cast<void**>(&rf))) || !rf) return;
        D3D11_SHADER_DESC d = {};
        rf->GetDesc(&d);
        std::vector<D3D11_INPUT_ELEMENT_DESC> e;
        for (UINT i = 0; i < d.InputParameters; ++i) {
            D3D11_SIGNATURE_PARAMETER_DESC p = {};
            if (FAILED(rf->GetInputParameterDesc(i, &p)) || p.SystemValueType != D3D_NAME_UNDEFINED) continue;
            D3D11_INPUT_ELEMENT_DESC x = {p.SemanticName, p.SemanticIndex, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0};
            if (p.ComponentType == D3D_REGISTER_COMPONENT_UINT32) x.Format = DXGI_FORMAT_R32G32B32A32_UINT;
            if (p.ComponentType == D3D_REGISTER_COMPONENT_SINT32) x.Format = DXGI_FORMAT_R32G32B32A32_SINT;
            e.push_back(x);
        }
        Fresh f = {s, nullptr, &st};
        if (!e.empty() && FAILED(dev.r->CreateInputLayout(e.data(), static_cast<UINT>(e.size()), code, size, &f.in))) {
            rf->Release();
            return;   // its pairs are made at their first draw
        }
        rf->Release();
        s->AddRef();   // its address stays its own
        std::lock_guard<std::mutex> g(lock);
        fresh.push_back(f);
    }

    void prepare() {
        if (!announced() || !dev.r || !ctx.r) return;
        std::lock_guard<std::mutex> g(lock);
        if (fresh.empty() || !hlslahead::Idle()) return;
        LARGE_INTEGER a, b, q;
        QueryPerformanceCounter(&a);
        ID3D11Texture2D* t = nullptr;
        ID3D11DepthStencilView* view = nullptr;
        const D3D11_TEXTURE2D_DESC td = {4, 4, 1, 1, DXGI_FORMAT_D32_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL, 0, 0};
        if (SUCCEEDED(dev.r->CreateTexture2D(&td, nullptr, &t))) dev.r->CreateDepthStencilView(t, nullptr, &view);
        int pairs = 0, lights = 0;
        size_t n;
        const Wanted* const list = wanted(n);
        if (view) {
            ID3D11DeviceContext* const c = ctx.r;
            ID3D11VertexShader* vs0 = nullptr;
            ID3D11GeometryShader* gs0 = nullptr;
            ID3D11PixelShader* ps0 = nullptr;
            ID3D11InputLayout* in0 = nullptr;
            D3D11_PRIMITIVE_TOPOLOGY top0;
            ID3D11RenderTargetView* rt0[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
            ID3D11DepthStencilView* ds0 = nullptr;
            D3D11_VIEWPORT vp0[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
            UINT nvp = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
            c->VSGetShader(&vs0, nullptr, nullptr);
            c->GSGetShader(&gs0, nullptr, nullptr);
            c->PSGetShader(&ps0, nullptr, nullptr);
            c->IAGetInputLayout(&in0);
            c->IAGetPrimitiveTopology(&top0);
            c->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rt0, &ds0);
            c->RSGetViewports(&nvp, vp0);
            const D3D11_VIEWPORT one = {0, 0, 4, 4, 0, 1};
            c->OMSetRenderTargets(0, nullptr, view);
            c->RSSetViewports(1, &one);
            c->PSSetShader(nullptr, nullptr, 0);
            c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            for (const Fresh& x : fresh) {
                UINT after = 0;
                for (const Element& e : x.st->out) after = std::max(after, e.reg + 1);
                for (size_t i = 0; i < n; ++i) {
                    const Kind& k = list[i].kind;
                    if (x.st->key != list[i].outputs) continue;
                    ID3D11GeometryShader* const s = shader(*x.st, k.ground, k.light ? after : 0, k.seam ? after : 0, k.shadow, k.ice, k.veil);
                    if (!s) continue;
                    c->IASetInputLayout(x.in);
                    c->VSSetShader(x.vs, nullptr, 0);
                    c->GSSetShader(s, nullptr, 0);
                    c->Draw(3, 0);
                    ++pairs;
                    if (k.light || k.seam)          // and the pixel shaders that take the light from it
                        for (auto& l : lit)
                            if (pixel(l.first, *x.st, k.seam, true)) ++lights;
                }
            }
            c->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rt0, ds0);
            c->RSSetViewports(nvp, vp0);
            c->IASetPrimitiveTopology(top0);
            c->IASetInputLayout(in0);
            c->PSSetShader(ps0, nullptr, 0);
            c->GSSetShader(gs0, nullptr, 0);
            c->VSSetShader(vs0, nullptr, 0);
            c->Flush();
            for (ID3D11RenderTargetView* r : rt0)
                if (r) r->Release();
            if (ds0) ds0->Release();
            if (in0) in0->Release();
            if (ps0) ps0->Release();
            if (gs0) gs0->Release();
            if (vs0) vs0->Release();
            view->Release();
        }
        if (t) t->Release();
        const size_t shaders = fresh.size();
        dropFresh();
        QueryPerformanceCounter(&b);
        QueryPerformanceFrequency(&q);
        char line[160];
        std::snprintf(line, sizeof line, "%zu vertex shaders, %d pairs, %d looks for a pixel shader, %.1f ms", shaders, pairs, lights,
                      1000.0 * static_cast<double>(b.QuadPart - a.QuadPart) / static_cast<double>(q.QuadPart));
        say("globe: prepared before they are drawn: %s%s", line);
    }

    void dropFresh() {
        for (Fresh& f : fresh) {
            f.vs->Release();
            if (f.in) f.in->Release();
        }
        fresh.clear();
    }

    void notePixel(ID3D11PixelShader* s, const void* code, size_t size) {
        std::lock_guard<std::mutex> g(lock);
        auto old = lit.find(s);   // an address used again
        if (old != lit.end()) {
            old->second.release();
            lit.erase(old);
        }
        Lit l;
        l.rows = lightConstants();
        l.seam = lightSeam();
        std::vector<uint8_t> b;
        UINT reg = 0;
        const Status st = relight(static_cast<const uint8_t*>(code), size, l.rows, false, b, reg, l.light);
        if (!st.ok()) {
            l.light = false;
            if (st.code != Err::NotFound) say("LOUD: globe: a pixel shader keeps its flat light: %s%s", st.str().c_str());
        }
        if (!l.light && !l.seam) return;
        l.code.assign(static_cast<const uint8_t*>(code), static_cast<const uint8_t*>(code) + size);
        lit[s] = std::move(l);
    }

    // the pixel shader for what this stage hands on; null: as the game has it
    const Lit::Made* pixel(ID3D11PixelShader* s, const Stage& st, bool fade, bool ahead = false) {
        const auto i = lit.find(s);
        if (i == lit.end() || !(fade ? i->second.seam : i->second.light)) return nullptr;
        Lit& l = i->second;
        UINT after = 0;
        for (const Element& e : st.out) after = std::max(after, e.reg + 1);
        for (const Lit::Made& m : l.made)
            if (m.after == after && m.fade == fade) return m.ps ? &m : nullptr;
        Lit::Made m = {after, fade, false, after, nullptr};
        std::vector<uint8_t> b;
        const Status r = relight(l.code.data(), l.code.size(), l.rows, fade, b, m.reg, m.lit);
        if (ahead && (!r.ok() || m.reg != after)) return nullptr;   // not one of this stage's
        if (!r.ok()) say("LOUD: globe: a pixel shader keeps its flat light: %s%s", r.str().c_str());
        else if (m.reg != after) say("LOUD: globe: a pixel shader keeps its flat light: more inputs than [%s]%s", st.key.c_str());
        else if (FAILED(dev.r->CreatePixelShader(b.data(), b.size(), nullptr, &m.ps))) {
            m.ps = nullptr;
            say("LOUD: globe: CreatePixelShader refused a shader made for the globe (%s)%s", fade ? "seam" : "light");
        }
        l.made.push_back(m);
        return m.ps ? &l.made.back() : nullptr;
    }

    void target(ID3D11RenderTargetView* v, ID3D11DepthStencilView* d) {
        inShadow = v && v == rtvShadow;
        inScene = active && ((v && v == rtv) || (!v && d && d == dsv));
    }

    // light: 0, or the register the pixel shader takes it from
    ID3D11GeometryShader* shader(Stage& st, bool ground, UINT light, UINT seam = 0, bool shadow = false, bool ice = false, bool veil = false) {
        ground = ground || ice || veil;
        const int w = veil ? 11 : ice ? (light ? 10 : 9) : shadow ? 8 : (ground ? 1 : 0) + (light ? 2 : 0) + (seam ? 4 : 0);
        if (st.tried[w]) return st.gs[w];
        st.tried[w] = true;
        std::string pos;
        const std::string src = source(st.out, shadow, veil, pos);
        if (pos.empty()) {
            st.why = "no SV_Position";
            return nullptr;
        }
        ID3DBlob *b = nullptr, *err = nullptr;
        double ms = 0;
        HRESULT h = compile(src, pos, Kind{ground, light != 0, seam != 0, shadow, ice, veil}, false, &b, &err, &ms);
        if (FAILED(h) || !b) {
            st.why = err ? static_cast<const char*>(err->GetBufferPointer()) : "compile failed";
            if (err) err->Release();
            say("LOUD: globe: the bending stage for outputs [%s] did not compile: %s", st.key.c_str(), st.why.c_str());
            return nullptr;
        }
        if (err) err->Release();
        ID3D11ShaderReflection* rf = nullptr;
        bool same = SUCCEEDED(D3DReflect(b->GetBufferPointer(), b->GetBufferSize(), __uuidof(ID3D11ShaderReflection), reinterpret_cast<void**>(&rf))) && rf;
        const std::vector<Element>& e = st.out;
        for (size_t i = 0; same && i < e.size(); ++i) {
            D3D11_SIGNATURE_PARAMETER_DESC a = {}, c = {};
            same = SUCCEEDED(rf->GetInputParameterDesc(static_cast<UINT>(i), &a)) && SUCCEEDED(rf->GetOutputParameterDesc(static_cast<UINT>(i), &c)) &&
                   a.Register == e[i].reg && c.Register == e[i].reg && a.Mask == e[i].mask && c.Mask == e[i].mask;
        }
        if (same && light) {
            D3D11_SIGNATURE_PARAMETER_DESC a = {}, c = {};
            same = SUCCEEDED(rf->GetOutputParameterDesc(static_cast<UINT>(e.size()), &a)) && SUCCEEDED(rf->GetOutputParameterDesc(static_cast<UINT>(e.size() + 2), &c)) &&
                   a.Register == light && c.Register == light + 2;
        }
        if (same && seam) {
            D3D11_SIGNATURE_PARAMETER_DESC a = {};
            same = SUCCEEDED(rf->GetOutputParameterDesc(static_cast<UINT>(e.size() + (light ? 3 : 0)), &a)) && a.Register == seam;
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
            say(light && ground ? "globe: bending stage (%s, lit ground) for outputs [%s]" : light ? "globe: bending stage (%s, lit) for outputs [%s]" : "globe: bending stage (%s) for outputs [%s]", shadow ? "shadow" : seam ? "seam" : ice ? "ice" : veil ? "veil" : light ? "lit" : ground ? "ground" : "object", st.key.c_str());
        if (ms > 5) {   // not ready when it was needed: bendAhead() should have asked for it, or asked too late
            char t[32];
            std::snprintf(t, sizeof t, "%.0f", ms);
            say("globe: waited %s ms for that stage's program%s", t);
        }
        b->Release();
        return st.gs[w];
    }

    // false: this draw has no part in the layer
    bool stage() {
        ID3D11GeometryShader* want = nullptr;
        ID3D11PixelShader* wantPs = ps;
        if (s_layer == Layer::Seam) {
            if (!inScene) return false;
            ID3D11DeviceChild* last = ds ? static_cast<ID3D11DeviceChild*>(ds) : static_cast<ID3D11DeviceChild*>(vs);
            std::lock_guard<std::mutex> g(lock);
            const auto it = stages.find(last);
            if (it == stages.end()) return false;
            const Lit::Made* m = pixel(ps, *it->second, true);
            if (!m) return false;
            want = shader(*it->second, false, m->lit ? m->reg : 0, m->lit ? m->reg + 3 : m->reg);
            if (!want || !seamState()) return false;
            wantPs = m->ps;
            ctx.r->OMSetBlendState(over, nullptr, 0xFFFFFFFFu);
        } else if (inShadow) {
            std::lock_guard<std::mutex> g(lock);
            const auto it = stages.find(ds ? static_cast<ID3D11DeviceChild*>(ds) : static_cast<ID3D11DeviceChild*>(vs));
            if (it != stages.end()) want = shader(*it->second, false, 0, 0, true);
        } else if (inScene && s_layer != Layer::Off) {
            ID3D11DeviceChild* last = ds ? static_cast<ID3D11DeviceChild*>(ds) : static_cast<ID3D11DeviceChild*>(vs);
            std::lock_guard<std::mutex> g(lock);
            auto it = stages.find(last);
            if (it != stages.end()) {
                const Lit::Made* m = pixel(ps, *it->second, false);
                if (m) want = shader(*it->second, s_layer == Layer::Ground, m->reg, 0, false, s_layer == Layer::Ice);
                if (want) wantPs = m->ps;
                else want = shader(*it->second, s_layer == Layer::Ground, 0, 0, false, s_layer == Layer::Ice, s_layer == Layer::Veil);
            }
            if (want) ++draws;
            else ++failures;
        }
        if (wantPs != psBound) {
            ctx.r->PSSetShader(wantPs, nullptr, 0);
            psBound = wantPs;
        }
        if (want != bound) {
            ctx.r->GSSetShader(want, nullptr, 0);
            bound = want;
            if (want) {
                ctx.r->GSSetConstantBuffers(0, 1, inShadow ? &cbShadow : &cb);
                ctx.r->GSSetShaderResources(0, 1, &mask);
                ctx.r->GSSetSamplers(0, 1, &smooth);
            }
        }
        return true;
    }

    void unbind() {
        ID3D11ShaderResourceView* const none = nullptr;     // the fog draws into it
        ctx.r->GSSetShader(nullptr, nullptr, 0);
        ctx.r->GSSetShaderResources(0, 1, &none);
    }

    bool seamState() {
        if (over) return true;
        D3D11_BLEND_DESC d = {};
        d.RenderTarget[0].BlendEnable = TRUE;
        d.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
        d.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        d.RenderTarget[0].DestBlend = d.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        d.RenderTarget[0].BlendOp = d.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        d.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        return SUCCEEDED(dev.r->CreateBlendState(&d, &over));
    }

    ID3D11SamplerState* shadowEdge() {
        if (edge || !dev.r) return edge;
        D3D11_SAMPLER_DESC d = {};   // the game's: linear; a border of no shadow
        d.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        d.AddressU = d.AddressV = d.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
        d.MaxAnisotropy = 1;
        d.ComparisonFunc = D3D11_COMPARISON_NEVER;
        d.MaxLOD = D3D11_FLOAT32_MAX;
        dev.r->CreateSamplerState(&d, &edge);
        return edge;
    }

    void release() {
        dropFresh();
        for (auto& s : bySignature)
            for (ID3D11GeometryShader*& g : s.second->gs) {
                if (g) g->Release();
                g = nullptr;
            }
        bySignature.clear();
        for (auto& l : lit)
            l.second.release();
        lit.clear();
        ps = psBound = nullptr;
        stages.clear();
        if (cb) cb->Release();
        cb = nullptr;
        if (cbShadow) cbShadow->Release();
        cbShadow = nullptr;
        rtvShadow = nullptr;
        if (over) over->Release();
        if (edge) edge->Release();
        if (smooth) smooth->Release();
        smooth = nullptr;
        mask = nullptr;
        over = nullptr;
        edge = s_shadow = nullptr;
        if (ctx.r) ctx.r->Release();
        if (dev.r) dev.r->Release();
        ctx.r = nullptr;
        dev.r = nullptr;
        vs = nullptr;
        ds = nullptr;
        bound = nullptr;
        active = inScene = inShadow = false;
    }
};

void bendAhead() {
    size_t n;
    const Wanted* const list = wanted(n);
    for (size_t i = 0; i < n; ++i) {
        std::string pos;
        const std::string src = source(elements(list[i].outputs), list[i].kind.shadow, list[i].kind.veil, pos);
        compile(src, pos, list[i].kind, true, nullptr, nullptr, nullptr);
    }
}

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
void Bend::prepare() { p_->prepare(); }
ID3D11Device* Bend::device() const { return p_->dev.r ? &p_->dev : nullptr; }
ID3D11DeviceContext* Bend::context() const { return p_->ctx.r ? &p_->ctx : nullptr; }
long long Bend::draws() const { return p_->draws; }
long long Bend::failures() const { return p_->failures; }

static Constants constants() {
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
    put(c.up, f.up, f.flat);
    put(c.eyeDir, f.eyeDir, f.cosHorizon);
    for (int i = 0; i < 3; ++i) c.eyeAt[i] = static_cast<float>(f.eye[i]);
    c.touch[0] = static_cast<float>(f.tx);
    c.touch[1] = static_cast<float>(f.ty);
    c.touch[3] = s_sea;
    if (s_window[0] != 0) {
        const float* m = s_window;               // clip x = x m0 + m1, clip y = y m2 + m3; the window begins with the map
        c.seen[0] = 0.5f * m[0];
        c.seen[1] = static_cast<float>(0.5 * (f.tx * m[0] + m[1]) + 0.5);
        c.seen[2] = -0.5f * m[2];
        c.seen[3] = static_cast<float>(0.5 - 0.5 * (f.ty * m[2] + m[3]));
        c.seen2[0] = static_cast<float>(0.5 * m[0] * 64 * f.place.sx * 5 * f.n);
    }
    return c;
}

void Bend::seen(ID3D11ShaderResourceView* mask, const float* window) {
    Impl& p = *p_;
    p.mask = nullptr;
    std::fill(s_window, s_window + 4, 0.0f);
    if (!mask || !window || !on() || !p.dev.r) return;
    if (!p.smooth) {
        D3D11_SAMPLER_DESC d = {};
        d.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        d.AddressU = d.AddressV = d.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        d.MaxAnisotropy = 1;
        d.ComparisonFunc = D3D11_COMPARISON_NEVER;
        d.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(p.dev.r->CreateSamplerState(&d, &p.smooth))) return;
    }
    p.mask = mask;
    s_window[0] = window[0];
    s_window[1] = window[12];
    s_window[2] = window[5];
    s_window[3] = window[13];
}

void Bend::begin(ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv) {
    Impl& p = *p_;
    p.active = p.inScene = false;
    if (!on() || !p.dev.r) return;
    const Constants c = constants();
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
    s_shadow = p.shadowEdge();
    s_layer = Layer::Ground;
}

void Bend::end() {
    Impl& p = *p_;
    p.active = p.inScene = false;
    if (p.bound && p.ctx.r) p.unbind();
    if (p.psBound != p.ps && p.ctx.r) p.ctx.r->PSSetShader(p.ps, nullptr, 0);
    p.psBound = p.ps;
    p.bound = nullptr;
}

void Bend::shadow(ID3D11RenderTargetView* rtv, const float m[16]) {
    Impl& p = *p_;
    p.rtvShadow = nullptr;
    p.inShadow = false;
    if (!rtv || !on() || !p.dev.r) {
        if (p.bound && p.ctx.r) p.unbind();
        p.bound = nullptr;
        return;
    }
    Constants c = constants();
    double to[16], back[16];
    for (int i = 0; i < 16; ++i) to[i] = m[i];
    for (int j = 0; j < 4; ++j) to[12 + j] += frame().tx * m[j] + frame().ty * m[4 + j];
    if (!inverse(to, back)) return;
    for (int i = 0; i < 16; ++i) {
        c.proj[i] = static_cast<float>(to[i]);
        c.unproj[i] = static_cast<float>(back[i]);
    }
    if (!p.cbShadow) {
        D3D11_BUFFER_DESC d = {};
        d.ByteWidth = sizeof(Constants);
        d.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(p.dev.r->CreateBuffer(&d, nullptr, &p.cbShadow))) return;
    }
    p.ctx.r->UpdateSubresource(p.cbShadow, 0, nullptr, &c, 0, 0);
    p.rtvShadow = rtv;
}

const char* netShader() { return kNet; }

ID3D11SamplerState* shadowSampler() { return on() ? s_shadow : nullptr; }

void setLayer(Layer l) { s_layer = l; }
void setSea(float height) { s_sea = height; }
Layer layer() { return s_layer; }
LayerScope::LayerScope(Layer l) : before(s_layer) { s_layer = l; }
LayerScope::~LayerScope() { s_layer = before; }

}  // namespace globe
}  // namespace c5r
