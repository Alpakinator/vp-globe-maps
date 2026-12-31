// globe_scene.cpp - see globe_scene.h
// SPDX-License-Identifier: GPL-3.0-or-later
#include "globe_scene.h"

#include <d3d11shader.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <string.h>

#include <string>

#include "globe_cam.h"
#include "shadow_tap.h"
#include "shell_exe.h"
#include "../common/globe_hlsl.h"
#include "../common/hlsl_ahead.h"

volatile LONG g_globeScene, g_globeWorld;

namespace {

struct Ctx { ID3D11DeviceContext* c; bool scene, shadow; uint32_t frame, shadowFrame; ID3D11ShaderResourceView* window; };   // window: the mask to put back after the draw
struct Stage { ID3D11VertexShader* vs; ID3D11GeometryShader* gs; bool shadow, masked; };   // gs null: this shader's draws stay as they are

const UINT kMaxHandles = 1024;                // the EXE's table of vertex shaders
const UINT kMaskSlot = 7;                     // the fog of war in the pixel shaders of its models
// The vertex shaders of its models, all with their place in the world and in the mask among their outputs
const char* const kModels = "SV_Position0 TEXCOORD0 TEXCOORD1 TEXCOORD2 TEXCOORD3 NORMAL0 ";

SRWLOCK s_lock = SRWLOCK_INIT;
Ctx s_ctx[32];
Stage s_stages[256];
int s_nStages;
uint32_t s_frame;
GlobeSceneConstants s_constants;
ID3D11Device* s_dev;
ID3D11Buffer *s_cb, *s_cbShadow;
ID3D11ShaderResourceView *s_window, *s_whole;
float s_wholeProj[16];
uintptr_t s_base;
int s_build = -2;
pD3DCompile s_compile;
HRESULT(WINAPI* s_reflect)(LPCVOID, SIZE_T, REFIID, void**);
void (*s_log)(const char* fmt, ...);

bool Ready(ID3D11Device* dev, uintptr_t base)
{
	if (s_build != -2) return s_build >= 0;
	s_build = -1;
	char why[256] = "";
	static const int kNeed[] = { VPX_uf_vs_obj, VPX_uf_vs_bc, VPX_uf_vs_size };
	const int build = ShellExeResolve(base, kNeed, 3, why, sizeof(why));
	HMODULE m = LoadLibraryW(L"d3dcompiler_47.dll");
	s_compile = m ? (pD3DCompile)GetProcAddress(m, "D3DCompile") : nullptr;
	s_reflect = m ? (decltype(s_reflect))GetProcAddress(m, "D3DReflect") : nullptr;
	if (build < 0 || !s_compile || !s_reflect)
	{
		s_log("globe scene: LOUD: the EXE's effects stay flat: %s", build < 0 ? why : "d3dcompiler_47.dll not found");
		return false;
	}
	D3D11_BUFFER_DESC d = {};
	d.ByteWidth = sizeof(GlobeSceneConstants);
	d.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	if (FAILED(dev->CreateBuffer(&d, nullptr, &s_cb)) || FAILED(dev->CreateBuffer(&d, nullptr, &s_cbShadow))) { s_log("globe scene: LOUD: no constant buffer: the EXE's effects stay flat"); return false; }
	s_dev = dev;
	s_dev->AddRef();
	s_base = base;
	s_build = build;
	return true;
}

struct Out { UINT reg; BYTE mask; };

// The bending stage's program behind a vertex shader: its outputs are the members of struct V. false: it has no position,
// or cannot be read.
bool Source(const void* code, SIZE_T size, bool shadow, Out (&out)[32], UINT& n, std::string& names, std::string& pos, std::string& src)
{
	ID3D11ShaderReflection* rf = nullptr;
	if (FAILED(s_reflect(code, size, __uuidof(ID3D11ShaderReflection), (void**)&rf)) || !rf) { names = "its code cannot be read"; return false; }
	D3D11_SHADER_DESC sd = {};
	rf->GetDesc(&sd);
	std::string v = "struct V {\n", mix = "V mixed(V a, V b, V c, float3 w) {\n    V o = a;\n";
	n = sd.OutputParameters < 32 ? sd.OutputParameters : 32;
	for (UINT i = 0; i < n; ++i)
	{
		D3D11_SIGNATURE_PARAMETER_DESC p = {};
		rf->GetOutputParameterDesc(i, &p);
		out[i].reg = p.Register;
		out[i].mask = p.Mask;
		int lo = 0, hi = 0;
		while (lo < 4 && !(p.Mask >> lo & 1)) ++lo;
		for (int k = 0; k < 4; ++k) if (p.Mask >> k & 1) hi = k + 1;
		const bool f = p.ComponentType == D3D_REGISTER_COMPONENT_FLOAT32;
		char t[200];
		_snprintf_s(t, sizeof(t), _TRUNCATE, "    %s%s%d m%u : %s%u;\n", f ? "" : "nointerpolation ",
			f ? "float" : p.ComponentType == D3D_REGISTER_COMPONENT_UINT32 ? "uint" : "int", hi - lo, i, p.SemanticName, p.SemanticIndex);
		v += t;
		if (f)
		{
			_snprintf_s(t, sizeof(t), _TRUNCATE, "    o.m%u = a.m%u * w.x + b.m%u * w.y + c.m%u * w.z;\n", i, i, i, i);
			mix += t;
		}
		_snprintf_s(t, sizeof(t), _TRUNCATE, "%s%u ", p.SemanticName, p.SemanticIndex);
		names += t;
		if (p.SystemValueType == D3D_NAME_POSITION) { _snprintf_s(t, sizeof(t), _TRUNCATE, "m%u", i); pos = t; }
	}
	rf->Release();
	v += "};\n" + mix + "    return o;\n}\n";
	src = std::string(globehlsl::kConstants) + globehlsl::kNet + v + (shadow ? globehlsl::kShadow : globehlsl::kMain);
	return !pos.empty();
}

// Is this one of the EXE's models? Then its member with the place in the world is m2, the one in the mask m4.
bool Masked(const std::string& names, const Out (&out)[32], bool shadow) { return !shadow && names == kModels && out[2].mask == 7 && out[4].mask == 12; }

// ahead: only have it compiled on another thread, for later
HRESULT Compile(const std::string& src, const std::string& pos, bool masked, bool ahead, ID3DBlob** b, ID3DBlob** e)
{
	const D3D_SHADER_MACRO mac[] = { {"POS", pos.c_str()}, {"GROUND", "0"}, {"MAXV", "24"}, {"OVERLAY", "0"}, {"LIT", "0"}, {"SEAM", "0"}, {"SCREEN", "1"}, {"VEIL", "0"},
		{masked ? "MASKED" : nullptr, "m4"}, {"WORLD", "m2"}, {nullptr, nullptr} };
	if (!ahead) return hlslahead::Compile(s_compile, src.data(), src.size(), "globe_scene.hlsl", mac, "main", "gs_5_0", b, e);
	hlslahead::Ahead(s_compile, src.data(), src.size(), "globe_scene.hlsl", mac, "main", "gs_5_0");
	return S_OK;
}

ID3D11GeometryShader* Make(const void* code, SIZE_T size, bool shadow, bool& masked, char* what, size_t whatN)
{
	Out out[32] = {};
	UINT n = 0;
	std::string names, pos, src;
	const bool can = Source(code, size, shadow, out, n, names, pos, src);
	_snprintf_s(what, whatN, _TRUNCATE, "%s", names.c_str());
	if (!can) return nullptr;
	ID3DBlob *b = nullptr, *e = nullptr;
	masked = Masked(names, out, shadow);
	HRESULT h = Compile(src, pos, masked, false, &b, &e);
	ID3D11GeometryShader* gs = nullptr;
	if (FAILED(h) || !b) s_log("globe scene: LOUD: the stage for [%s] did not compile: %s", names.c_str(), e ? (const char*)e->GetBufferPointer() : "");
	else
	{
		// the pixel shader reads by register: they must be where the vertex shader had them
		ID3D11ShaderReflection* g = nullptr;
		bool same = SUCCEEDED(s_reflect(b->GetBufferPointer(), b->GetBufferSize(), __uuidof(ID3D11ShaderReflection), (void**)&g)) && g;
		for (UINT i = 0; same && i < n; ++i)
		{
			D3D11_SIGNATURE_PARAMETER_DESC a = {}, c = {};
			same = SUCCEEDED(g->GetInputParameterDesc(i, &a)) && SUCCEEDED(g->GetOutputParameterDesc(i, &c)) &&
				a.Register == out[i].reg && c.Register == out[i].reg && a.Mask == out[i].mask && c.Mask == out[i].mask;
		}
		if (g) g->Release();
		if (!same) s_log("globe scene: LOUD: the stage for [%s] has other registers", names.c_str());
		else if (FAILED(h = s_dev->CreateGeometryShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &gs))) { gs = nullptr; s_log("globe scene: LOUD: CreateGeometryShader 0x%08X", h); }
	}
	if (b) b->Release();
	if (e) e->Release();
	return gs;
}

// The outputs of the vertex shaders the EXE itself draws with in a globe's scene, and in its map of shadows. One that is
// missing here is made at its first draw.
void AheadOf(const void* code, SIZE_T size)
{
	static const char* const kScene[] = { kModels, "SV_Position0 TEXCOORD0 TEXCOORD1 TEXCOORD2 TEXCOORD3 InstID0 ",
		"SV_Position0 COLOR0 TEXCOORD0 TEXCOORD1 ", "SV_Position0 TEXCOORD0 TEXCOORD1 " };
	static const char* const kShadow[] = { "SV_Position0 TEXCOORD0 ", "SV_Position0 TEXCOORD0 InstanceID0 " };
	Out out[32] = {};
	UINT n = 0;
	std::string names, pos, src;
	if (!Source(code, size, false, out, n, names, pos, src)) return;
	for (const char* k : kScene) if (names == k) Compile(src, pos, Masked(names, out, false), true, nullptr, nullptr);
	for (const char* k : kShadow)
		if (names == k)
		{
			names.clear(); pos.clear();
			if (Source(code, size, true, out, n, names, pos, src)) Compile(src, pos, false, true, nullptr, nullptr);
			return;
		}
}

// under the lock
ID3D11GeometryShader* StageOf(ID3D11VertexShader* vs, bool shadow, bool& masked)
{
	for (int i = 0; i < s_nStages; ++i)
		if (s_stages[i].vs == vs && s_stages[i].shadow == shadow) { masked = s_stages[i].masked; return s_stages[i].gs; }
	if (s_nStages == (int)(sizeof(s_stages) / sizeof(s_stages[0]))) return nullptr;
	ID3D11GeometryShader* gs = nullptr;
	char what[300] = "not one of the EXE's own";
	const uint32_t* const obj = (const uint32_t*)ShellExeAddr(s_build, VPX_uf_vs_obj, s_base);
	for (UINT h = 0; h < kMaxHandles; ++h)
	{
		if (obj[h] != (uint32_t)(uintptr_t)vs) continue;
		const uint32_t code = ((const uint32_t*)ShellExeAddr(s_build, VPX_uf_vs_bc, s_base))[h];
		const uint32_t size = ((const uint32_t*)ShellExeAddr(s_build, VPX_uf_vs_size, s_base))[h];
		if (code && size >= 32 && size <= 65536 && memcmp((const void*)(uintptr_t)code, "DXBC", 4) == 0) gs = Make((const void*)(uintptr_t)code, size, shadow, masked, what, sizeof(what));
		break;
	}
	s_log("globe scene: vertex shader %d of the EXE's own %s draws: %s [%s]", s_nStages + 1, shadow ? "shadow" : "scene", gs ? "bent" : "left as it is", what);
	vs->AddRef();   // its address stays its own
	s_stages[s_nStages].vs = vs;
	s_stages[s_nStages].shadow = shadow;
	s_stages[s_nStages].masked = masked;
	s_stages[s_nStages++].gs = gs;
	return gs;
}

Ctx* Find(ID3D11DeviceContext* c, bool make)
{
	Ctx* spare = nullptr;
	for (Ctx& x : s_ctx)
	{
		if (x.c == c) return &x;
		if (!spare && (!x.c || !(x.scene || x.shadow))) spare = &x;
	}
	if (!make || !spare) return nullptr;
	*spare = Ctx();
	spare->c = c;
	return spare;
}

}  // namespace

void GlobeScene_Ahead(ID3D11Device* dev, uintptr_t exeBase, void (*log)(const char* fmt, ...))
{
	s_log = log;
	if (!dev || !Ready(dev, exeBase)) return;
	__try
	{
		const uint32_t* const obj = (const uint32_t*)ShellExeAddr(s_build, VPX_uf_vs_obj, s_base);
		const uint32_t* const code = (const uint32_t*)ShellExeAddr(s_build, VPX_uf_vs_bc, s_base);
		const uint32_t* const size = (const uint32_t*)ShellExeAddr(s_build, VPX_uf_vs_size, s_base);
		for (UINT h = 0; h < kMaxHandles; ++h)
			if (obj[h] && code[h] && size[h] >= 32 && size[h] <= 65536 && memcmp((const void*)(uintptr_t)code[h], "DXBC", 4) == 0) AheadOf((const void*)(uintptr_t)code[h], size[h]);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) { s_log("globe scene: the EXE's vertex shaders could not be read ahead: each is made at its first draw"); }
}

void GlobeScene_SetFrame(ID3D11Device* dev, uintptr_t exeBase, const GlobeSceneConstants* c, void (*log)(const char* fmt, ...))
{
	s_log = log;
	if (!c || !dev || !Ready(dev, exeBase)) { InterlockedExchange(&g_globeScene, 0); InterlockedExchange(&g_globeWorld, 0); return; }
	AcquireSRWLockExclusive(&s_lock);
	s_constants = *c;
	if (s_whole)
	{	// u and v of a place, given from the touching point
		GlobeSceneConstants& k = s_constants;
		k.seen[0] = 0.5f * s_wholeProj[0];
		k.seen[1] = 0.5f * (s_wholeProj[0] * k.touch[0] + s_wholeProj[12] + 1);
		k.seen[2] = -0.5f * s_wholeProj[5];
		k.seen[3] = 0.5f * (1 - s_wholeProj[5] * k.touch[1] - s_wholeProj[13]);
	}
	++s_frame;
	ReleaseSRWLockExclusive(&s_lock);
	InterlockedExchange(&g_globeScene, 1);
	InterlockedExchange(&g_globeWorld, 1);
}

void GlobeScene_SetMask(ID3D11ShaderResourceView* window, ID3D11ShaderResourceView* whole, const float* proj)
{
	AcquireSRWLockExclusive(&s_lock);
	if (!window || !whole) window = whole = nullptr;
	ID3D11ShaderResourceView* const old[2] = { s_window, s_whole };
	if (whole) { window->AddRef(); whole->AddRef(); memcpy(s_wholeProj, proj, sizeof(s_wholeProj)); }
	s_window = window;
	s_whole = whole;
	ReleaseSRWLockExclusive(&s_lock);
	for (ID3D11ShaderResourceView* v : old) if (v) v->Release();
}

void GlobeScene_OnOMSet(ID3D11DeviceContext* c, bool scene, bool shadow)
{
	AcquireSRWLockExclusive(&s_lock);
	if (Ctx* x = Find(c, scene || shadow))
	{
		if (shadow && !x->shadow) x->shadowFrame = 0;    // its constants are written anew for every pass
		x->scene = scene;
		x->shadow = shadow;
	}
	ReleaseSRWLockExclusive(&s_lock);
}

void GlobeScene_OnReset(ID3D11DeviceContext* c)
{
	AcquireSRWLockExclusive(&s_lock);
	if (Ctx* x = Find(c, false)) { x->scene = x->shadow = false; x->frame = x->shadowFrame = 0; }
	ReleaseSRWLockExclusive(&s_lock);
}

bool GlobeScene_Begin(ID3D11DeviceContext* c)
{
	AcquireSRWLockExclusive(&s_lock);
	Ctx* x = Find(c, false);
	ID3D11GeometryShader* gs = nullptr;
	bool fresh = false, masked = false;
	ID3D11ShaderResourceView* whole = nullptr;
	GlobeSceneConstants k;
	const bool shadow = x && x->shadow;
	if (x && (x->scene || shadow))
	{
		ID3D11VertexShader* vs = nullptr;
		ID3D11GeometryShader* own = nullptr;
		ID3D11HullShader* hull = nullptr;
		c->VSGetShader(&vs, nullptr, nullptr);
		c->GSGetShader(&own, nullptr, nullptr);
		c->HSGetShader(&hull, nullptr, nullptr);
		D3D11_PRIMITIVE_TOPOLOGY t;
		c->IAGetPrimitiveTopology(&t);
		if (vs && !own && !hull && (t == D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST || t == D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP)) gs = StageOf(vs, shadow, masked);
		if (vs) vs->Release();
		if (own) own->Release();
		if (hull) hull->Release();
		uint32_t& filled = shadow ? x->shadowFrame : x->frame;
		fresh = gs && filled != s_frame;
		if (fresh) { filled = s_frame; k = s_constants; }
		if (gs && masked && s_whole)
		{
			ID3D11ShaderResourceView* bound = nullptr;
			c->PSGetShaderResources(kMaskSlot, 1, &bound);
			if (bound == s_window) { x->window = bound; whole = s_whole; whole->AddRef(); }
			else if (bound) bound->Release();
		}
	}
	ReleaseSRWLockExclusive(&s_lock);
	if (!gs) return false;
	if (whole) { c->PSSetShaderResources(kMaskSlot, 1, &whole); whole->Release(); }
	ID3D11Buffer* const cb = shadow ? s_cbShadow : s_cb;
	if (fresh && shadow)
	{	// the net's place to the map and back, from the touching point
		float m[16], turned[16];
		if (!ShadowTap_Matrix(m)) return false;
		GlobeCam_SlantShadow(m, turned);
		double from[16], to[16], back[16];
		for (int i = 0; i < 16; ++i) { from[i] = m[i]; to[i] = turned[i]; }
		for (int j = 0; j < 4; ++j)
		{
			from[12 + j] += (double)k.touch[0] * m[j] + (double)k.touch[1] * m[4 + j];
			to[12 + j] += (double)k.touch[0] * turned[j] + (double)k.touch[1] * turned[4 + j];
		}
		if (!GlobeCam_Invert(from, back)) return false;
		for (int i = 0; i < 16; ++i) { k.proj[i] = (float)to[i]; k.unproj[i] = (float)back[i]; }
	}
	if (fresh) c->UpdateSubresource(cb, 0, nullptr, &k, 0, 0);
	c->GSSetShader(gs, nullptr, 0);
	c->GSSetConstantBuffers(0, 1, &cb);
	return true;
}

void GlobeScene_End(ID3D11DeviceContext* c)
{
	c->GSSetShader(nullptr, nullptr, 0);
	AcquireSRWLockExclusive(&s_lock);
	Ctx* x = Find(c, false);
	ID3D11ShaderResourceView* const window = x ? x->window : nullptr;
	if (x) x->window = nullptr;
	ReleaseSRWLockExclusive(&s_lock);
	if (window) { c->PSSetShaderResources(kMaskSlot, 1, &window); window->Release(); }
}

void GlobeScene_Shutdown()
{
	GlobeScene_SetMask(nullptr, nullptr, nullptr);
	InterlockedExchange(&g_globeScene, 0);
	InterlockedExchange(&g_globeWorld, 0);
	for (int i = 0; i < s_nStages; ++i) { if (s_stages[i].gs) s_stages[i].gs->Release(); s_stages[i].vs->Release(); }
	s_nStages = 0;
	if (s_cb) s_cb->Release();
	if (s_dev) s_dev->Release();
	if (s_cbShadow) s_cbShadow->Release();
	s_cb = s_cbShadow = nullptr;
	s_dev = nullptr;
	s_build = -2;
}
