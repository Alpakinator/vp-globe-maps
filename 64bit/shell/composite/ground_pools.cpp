// ground_pools.cpp - see ground_pools.h
#include "ground_pools.h"
#include "exe_camera.h"
#include <string.h>
#include <vector>

namespace {

// The EXE's records (addresses from the build table; research/05-graphics-composition/terrain-bake-passes.md 3.5,
// terrain-detail-0-interface-icons.md 1).
const uint32_t TS_TR = 0x75FA4;                       // TerrainSystem -> the terrain's renderer, 0 without a map
const uint32_t TR_GRID = 0x1ADC, TR_TILES = 0x2318;   // its tiles: a list of pointers, and how many
const uint32_t TILE_HEIGHTS = 0xEC;                   // a tile's page of heights (a texture handle)
const uint32_t HANDLES = 0x3000;                      // handles are below this
const uint32_t REC_BYTES = 0x398, REC_TEXTURE = 0x2B8;  // the second table: the texture, then 54 more objects (targets)
const int OBJECTS = 3 + 1 + 54;                       // of one handle: its views, its texture, its targets

struct PoolAt { uint32_t count, handles, most; UINT size; DXGI_FORMAT format, typeless; };
const PoolAt POOLS[] = {                              // offsets in the TerrainSystem
	{ 0x629F4, 0x62A08, 0x1FA0, 64, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_TYPELESS },
	{ 0x629F8, 0x6A888, 0x400, 128, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_TYPELESS },
	{ 0x629FC, 0x6B888, 0x400, 256, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_TYPELESS },
	{ 0x62A00, 0x6C888, 0x400, 512, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_TYPELESS },
	{ 0x62A04, 0x6D888, 0x1F00, 0, DXGI_FORMAT_BC1_UNORM, DXGI_FORMAT_BC1_TYPELESS },
};
const int WAIT = 180;                                 // Presents a globe must have been on the screen

struct Pool { std::vector<uint32_t> handles; D3D11_TEXTURE2D_DESC desc; };
std::vector<Pool> s_shared;      // the pools whose pictures are one now; made anew when no globe is played
uintptr_t s_map;                 // the renderer of the map on the screen, 0 without one
int s_seen;                      // Presents it has been there
bool s_tried, s_pages;           // the pools, and this map's pages of heights, have been looked at
bool s_dead;
uintptr_t s_views, s_records;    // the EXE's two tables of a handle's objects

uint32_t Rd(uintptr_t a) { return *(const volatile uint32_t*)a; }
IUnknown** Object(uint32_t handle, int k)
{
	return k < 3 ? (IUnknown**)(s_views + 12u * handle) + k : (IUnknown**)(s_records + REC_BYTES * handle + REC_TEXTURE) + (k - 3);
}

// The second table's address stands in the code that writes both when a texture is made: mov [views+..], ecx; mov
// [views+4+..], edx; add eax, eax; mov eax, [esi]; add ebp, records; mov [ebp+2B4h], eax.
bool Tables(uintptr_t base)
{
	const int build = VPCamBuild();
	const uintptr_t at = VpExeAddr(build, VPX_bake_texcreate_viewtab, base);
	s_views = VpExeAddr(build, VPX_pxw_tex_views, base);
	if (!at || !s_views) return false;
	const uint8_t* p = (const uint8_t*)at;
	const uint8_t tail[] = { 0x89, 0x85, 0xB4, 0x02, 0x00, 0x00 };
	if (p[0] != 0x89 || p[1] != 0x8C || p[2] != 0x00 || Rd(at + 3) != s_views || p[7] != 0x89 || p[8] != 0x94 || p[9] != 0x00 ||
		Rd(at + 10) != s_views + 4 || p[14] != 0x03 || p[15] != 0xC0 || p[16] != 0x8B || p[17] != 0x06 || p[18] != 0x81 || p[19] != 0xC5 ||
		memcmp(p + 24, tail, sizeof(tail))) return false;
	s_records = Rd(at + 20);
	return s_records != 0;
}

ID3D11Texture2D* TextureOf(uint32_t handle, D3D11_TEXTURE2D_DESC& d)
{
	ID3D11Texture2D* t = (ID3D11Texture2D*)*Object(handle, 3);
	if (t) t->GetDesc(&d);
	return t;
}

bool SameKind(const D3D11_TEXTURE2D_DESC& a, const D3D11_TEXTURE2D_DESC& b) { return !memcmp(&a, &b, sizeof(a)); }

// Every object of `h` becomes the one of `first` in the same place.
bool ShareOne(uint32_t first, uint32_t h)
{
	for (int k = 0; k < OBJECTS; ++k)
	{
		IUnknown* const a = *Object(first, k); IUnknown* const b = *Object(h, k);
		if ((a != nullptr) != (b != nullptr) || (a && *(void**)a != *(void**)b)) return false;
	}
	for (int k = 0; k < OBJECTS; ++k)
	{
		IUnknown** const at = Object(h, k);
		IUnknown* const old = *at; IUnknown* const one = *Object(first, k);
		if (!old || old == one) continue;
		one->AddRef();
		*at = one;
		old->Release();
	}
	return true;
}

// The handles whose texture is as the first one's: shared. Returns the megabytes given back.
double Share(std::vector<uint32_t>& handles, UINT size, DXGI_FORMAT f0, DXGI_FORMAT f1, bool again)
{
	Pool p;
	ID3D11Texture2D* const first = handles.empty() ? nullptr : TextureOf(handles[0], p.desc);
	if (!first || (size && (p.desc.Width != size || p.desc.Height != size)) || (p.desc.Format != f0 && p.desc.Format != f1)) return 0;
	for (size_t i = 0; i < handles.size(); ++i)
	{
		D3D11_TEXTURE2D_DESC d;
		ID3D11Texture2D* const t = TextureOf(handles[i], d);
		if (!t || !SameKind(d, p.desc)) return 0;
		if (i && t == first) return 0;              // shared already
	}
	size_t n = 0;
	p.handles.push_back(handles[0]);
	for (size_t i = 1; i < handles.size(); ++i)
		if (ShareOne(handles[0], handles[i])) { p.handles.push_back(handles[i]); ++n; }
	if (again) s_shared.push_back(p);
	double texels = 0;
	for (UINT m = 0; m < p.desc.MipLevels; ++m) texels += (double)((p.desc.Width >> m) ? p.desc.Width >> m : 1) * ((p.desc.Height >> m) ? p.desc.Height >> m : 1);
	const double perTexel = f0 == DXGI_FORMAT_BC1_UNORM ? 0.5 : f0 == DXGI_FORMAT_A8_UNORM ? 1 : 4;
	return n * texels * perTexel / 1048576;
}

// The pools stand from the EXE's start, so they go as soon as a globe is announced, before its map is loaded: what the
// map needs then takes their place on the card instead of coming on top of them.
bool SharePools(uintptr_t ts, void (*log)(const char* fmt, ...))
{
	double mb = 0;
	size_t pictures = 0;
	bool any = false;
	std::vector<uint32_t> h;
	for (const PoolAt& at : POOLS)
	{
		const uint32_t n = Rd(ts + at.count);
		if (n < 2 || n > at.most) continue;
		any = true;
		h.clear();
		for (uint32_t i = 0; i < n; ++i)
		{
			const uint32_t v = Rd(ts + at.handles + 4 * i);
			if (!v || v >= HANDLES) { h.clear(); break; }
			h.push_back(v);
		}
		const double got = Share(h, at.size, at.format, at.typeless, true);
		if (got > 0) pictures += h.size();
		mb += got;
	}
	if (any) log("ground pools: a globe is played: %u ground pictures (%.0f MB) of the EXE given back", (unsigned)pictures, mb);
	return any;
}

// The pages of heights belong to the map: the EXE lets them go with it.
void SharePages(uintptr_t map, void (*log)(const char* fmt, ...))
{
	std::vector<uint32_t> h;
	const uint32_t tiles = Rd(map + TR_TILES);
	const uintptr_t grid = Rd(map + TR_GRID);
	if (grid && tiles && tiles <= 0x100000)
	{
		std::vector<bool> have(HANDLES);
		for (uint32_t i = 0; i < tiles; ++i)
		{
			const uintptr_t t = Rd(grid + 4 * i);
			const uint32_t v = t ? Rd(t + TILE_HEIGHTS) : 0;
			if (v && v < HANDLES && !have[v]) { have[v] = true; h.push_back(v); }
		}
	}
	const double pages = h.size() > 1 ? Share(h, 1024, DXGI_FORMAT_A8_UNORM, DXGI_FORMAT_R8_TYPELESS, false) : 0;
	log("ground pools: %u pages of heights (%.0f MB) of the EXE given back", (unsigned)h.size(), pages);
}

// A picture of its own again for every handle of the pool but the first.
bool MakeAnew(ID3D11Device* dev, const Pool& p)
{
	IUnknown* like[OBJECTS];
	for (int k = 0; k < OBJECTS; ++k) like[k] = *Object(p.handles[0], k);
	for (size_t i = 1; i < p.handles.size(); ++i)
	{
		const uint32_t h = p.handles[i];
		if (*Object(h, 3) != like[3]) continue;     // the EXE has put another there
		IUnknown* made[OBJECTS] = {};
		ID3D11Texture2D* t = nullptr;
		bool ok = SUCCEEDED(dev->CreateTexture2D(&p.desc, nullptr, &t));
		for (int k = 0; ok && k < OBJECTS; ++k)
		{
			if (!like[k]) continue;
			ID3D11ShaderResourceView* s = nullptr; ID3D11RenderTargetView* r = nullptr;
			if (k == 3) { made[k] = t; t->AddRef(); }
			else if (SUCCEEDED(like[k]->QueryInterface(__uuidof(ID3D11ShaderResourceView), (void**)&s)))
			{
				D3D11_SHADER_RESOURCE_VIEW_DESC d; s->GetDesc(&d); s->Release();
				ok = SUCCEEDED(dev->CreateShaderResourceView(t, &d, (ID3D11ShaderResourceView**)&made[k]));
			}
			else if (SUCCEEDED(like[k]->QueryInterface(__uuidof(ID3D11RenderTargetView), (void**)&r)))
			{
				D3D11_RENDER_TARGET_VIEW_DESC d; r->GetDesc(&d); r->Release();
				ok = SUCCEEDED(dev->CreateRenderTargetView(t, &d, (ID3D11RenderTargetView**)&made[k]));
			}
			else ok = false;
		}
		if (t) t->Release();
		for (int k = 0; k < OBJECTS; ++k)
		{
			if (!made[k]) continue;
			if (!ok) { made[k]->Release(); continue; }
			IUnknown** const at = Object(h, k);
			IUnknown* const old = *at;
			*at = made[k];
			if (old) old->Release();
		}
		if (!ok) return false;
	}
	return true;
}

void OnPresent(ID3D11Device* dev, uintptr_t base, bool globe, void (*log)(const char* fmt, ...))
{
	const uintptr_t ts = VpExeAddr(VPCamBuild(), VPX_bake_ts, base);
	if (!ts) return;
	const uintptr_t map = Rd(ts + TS_TR);
	if (map != s_map) { s_map = map; s_seen = 0; s_pages = false; }
	if (!globe)
	{
		s_seen = 0;
		s_tried = false;
		if (s_shared.empty()) return;
		bool ok = true;
		size_t n = 0;
		for (const Pool& p : s_shared) { ok = MakeAnew(dev, p) && ok; n += p.handles.size(); }
		log("ground pools: no globe any more: %u ground pictures of the EXE made anew%s", (unsigned)n, ok ? "" : ", LOUD: not all of them");
		s_shared.clear();
		return;
	}
	if (s_tried && (s_pages || !map || ++s_seen < WAIT)) return;
	if (!Tables(base)) { s_dead = true; log("ground pools: LOUD: the EXE's texture tables are not as known: nothing given back"); return; }
	if (!s_tried) { s_tried = SharePools(ts, log); return; }
	s_pages = true;
	SharePages(map, log);
}

}  // namespace

void GroundPools_OnPresent(ID3D11Device* dev, uintptr_t base, bool globe, void (*log)(const char* fmt, ...))
{
	if (s_dead || !dev || !base) return;
	__try { OnPresent(dev, base, globe, log); }
	__except (EXCEPTION_EXECUTE_HANDLER) { s_dead = true; log("ground pools: LOUD: EXCEPTION 0x%08X - off", GetExceptionCode()); }
}
