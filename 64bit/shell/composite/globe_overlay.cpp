// globe_overlay.cpp - see globe_overlay.h
#include "globe_overlay.h"

#include <d3dcompiler.h>
#include <math.h>
#include <string.h>

#include <string>
#include <vector>

#include "../common/globe_flat.h"
#include "../common/globe_hlsl.h"
#include "../common/hlsl_ahead.h"
#include "../../../CvGameCoreDLL_Expansion2/CvGlobeNet.h"
#include "overlay_tap.h"

using GlobeNet::Vec;

namespace {

// kConstants of globe_hlsl.h
struct Constants { float unproj[16], proj[16], latInt[4], lat[4], east[4], north[4], up[4], eyeDir[4], eyeAt[4], touch[4]; };

struct Ctx { ID3D11DeviceContext* c; bool bound; uint32_t frame; };

SRWLOCK s_lock = SRWLOCK_INIT;
Ctx s_ctx[32];
volatile LONG s_live;                       // a globe is shown and the shaders are ready
uint32_t s_frame;
GlobeOverlayWindow s_window;
Constants s_constants;                      // but for the EXE's own window, read when a draw is recorded
double s_flatX, s_flatY;                    // the flat ground point of cell (q, r)
ID3D11Device* s_dev;
ID3D11Buffer* s_cb;
ID3D11GeometryShader* s_gs[2][2];           // [with TEXCOORD][cut along the net]
bool s_tried;
void (*s_log)(const char* fmt, ...);

// the two outputs of the EXE's overlay programs: the borders' and everybody else's
const char kPlain[] = "struct V { float4 m0 : SV_Position; float4 m1 : COLOR0; };\n";
const char kTextured[] = "struct V { float4 m0 : SV_Position; float4 m1 : COLOR0; float4 m2 : TEXCOORD0; };\n";

pD3DCompile Compiler()
{
	HMODULE m = LoadLibraryW(L"d3dcompiler_47.dll");
	return m ? (pD3DCompile)GetProcAddress(m, "D3DCompile") : nullptr;
}

// ahead: only have it compiled on another thread, for later
HRESULT Compile(pD3DCompile compile, int t, int g, bool ahead, ID3DBlob** b, ID3DBlob** e)
{
	const std::string src = std::string(globehlsl::kConstants) + globehlsl::kNet + (t ? kTextured : kPlain) + globehlsl::kMain;
	const D3D_SHADER_MACRO mac[] = { {"POS", "m0"}, {"GROUND", g ? "1" : "0"}, {"MAXV", g ? "6" : "3"}, {"OVERLAY", "1"}, {"GRID", t && g ? "1" : "0"}, {"LIT", "0"}, {"SEAM", "0"}, {"VEIL", "0"}, {nullptr, nullptr} };
	if (!ahead) return hlslahead::Compile(compile, src.data(), src.size(), "globe_overlay.hlsl", mac, "main", "gs_5_0", b, e);
	hlslahead::Ahead(compile, src.data(), src.size(), "globe_overlay.hlsl", mac, "main", "gs_5_0");
	return S_OK;
}

bool Make(ID3D11Device* dev)
{
	if (s_tried) return s_cb != nullptr;
	s_tried = true;
	const pD3DCompile compile = Compiler();
	if (!compile) { s_log("globe overlay: LOUD: d3dcompiler_47.dll not found: borders and highlights stay flat"); return false; }
	for (int t = 0; t < 2; ++t)
		for (int g = 0; g < 2; ++g)
		{
			ID3DBlob *b = nullptr, *e = nullptr;
			HRESULT h = Compile(compile, t, g, false, &b, &e);
			if (SUCCEEDED(h)) h = dev->CreateGeometryShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &s_gs[t][g]);
			if (FAILED(h)) s_log("globe overlay: LOUD: shader %d %d failed 0x%08X: %s", t, g, h, e ? (const char*)e->GetBufferPointer() : "");
			if (b) b->Release();
			if (e) e->Release();
			if (FAILED(h)) return false;
		}
	D3D11_BUFFER_DESC d = {};
	d.ByteWidth = sizeof(Constants);
	d.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	if (FAILED(dev->CreateBuffer(&d, nullptr, &s_cb))) return false;
	s_dev = dev;
	s_dev->AddRef();
	s_log("globe overlay: borders and highlights are laid on the sphere");
	return true;
}

bool IsTarget(ID3D11RenderTargetView* v)
{
	ID3D11Texture2D* const t = OverlayTap_Target();
	if (!v || !t) return false;
	ID3D11Resource* r = nullptr;
	v->GetResource(&r);
	const bool same = r == static_cast<ID3D11Resource*>(t);
	if (r) r->Release();
	return same;
}

Ctx* Find(ID3D11DeviceContext* c, bool make)
{
	Ctx* spare = nullptr;
	for (Ctx& x : s_ctx)
	{
		if (x.c == c) return &x;
		if (!spare && (!x.c || !x.bound)) spare = &x;
	}
	if (!make || !spare) return nullptr;
	*spare = Ctx();
	spare->c = c;
	return spare;
}

// what the draw is, from the state it is recorded with: the borders are the only ones that test the depth
bool Borders(ID3D11DeviceContext* c)
{
	ID3D11DepthStencilState* s = nullptr;
	UINT ref;
	D3D11_DEPTH_STENCIL_DESC d = {};
	d.DepthEnable = TRUE;   // none set: the default, on
	c->OMGetDepthStencilState(&s, &ref);
	if (s) { s->GetDesc(&d); s->Release(); }
	return d.DepthEnable && d.DepthFunc != D3D11_COMPARISON_ALWAYS;
}

// the grid's texture is the only one of 512 texels that is not the ring's
bool GridTexture(ID3D11DeviceContext* c)
{
	ID3D11ShaderResourceView* v = nullptr;
	c->PSGetShaderResources(0, 1, &v);
	UINT w = 0;
	if (!v) return false;
	ID3D11Resource* r = nullptr;
	v->GetResource(&r);
	ID3D11Texture2D* t = nullptr;
	if (r && SUCCEEDED(r->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&t)) && t)
	{
		D3D11_TEXTURE2D_DESC d;
		t->GetDesc(&d);
		w = d.Width;
		t->Release();
	}
	if (r) r->Release();
	v->Release();
	return w == 512;
}

// The ring is drawn like all else, twice, one map's width apart. A ship that sails over the map's east edge is counted on
// past it, and neither ring lies on the map then. So the first is drawn wherever it is, and the second not at all: it
// follows at once, the next frame's does not.
bool RingAgain()
{
	static LONGLONG s_last;
	LARGE_INTEGER now, f;
	QueryPerformanceCounter(&now);
	QueryPerformanceFrequency(&f);
	AcquireSRWLockExclusive(&s_lock);
	const bool again = now.QuadPart - s_last < f.QuadPart / 500;
	if (!again) s_last = now.QuadPart;
	ReleaseSRWLockExclusive(&s_lock);
	return again;
}

// The grid's mesh lies on the hexes of the EXE's flat window. Its part on the map, a block of whole columns and pairs of
// rows, is laid side by side over the map; the blocks in view are drawn. k.eyeAt: the block, as offsets from the cell (q, r).
struct Part { float q, r; };
// The mesh is made ahead of the draw, for the window of a frame or two before. While the camera glides it holds only what the
// last windows have in common; without the newest frames' neighbours a strip along each block would lack its lines.
struct Rect { double x0, y0, x1, y1; };
const int WINDOWS = 4;
Rect s_windows[WINDOWS];                        // flat places; [0] the newest
UINT s_windowFrame;
Rect Common(const Rect& now, double col, double row)
{
	Rect c = now;
	for (const Rect& w : s_windows)
	{
		const Rect t = { fmax(c.x0, w.x0), fmax(c.y0, w.y0), fmin(c.x1, w.x1), fmin(c.y1, w.y1) };
		if (t.x1 - t.x0 < 5 * col || t.y1 - t.y0 < 5 * row) break;               // a jump, or a turn around the map
		c = t;
	}
	return c;
}
const int HEXES = 1024;                         // 12 points each, in a buffer of 12,288
// has: the part of the EXE's window its mesh surely covers; rows: of the tallest window it can be of;
// skipped: columns it may hold to the left of that part
void GridParts(const GlobeOverlayWindow& w, Constants& k, const Rect& has, double rows, double skipped, std::vector<Part>& out)
{
	const double col = 1 / k.lat[2], row = 1 / k.lat[3], r3 = -3 - w.r;
	const double mapX = (r3 * 0.5 - w.q) * col, mapY = r3 * row;                // plot (0, 0)
	// A cell whose middle lies outside the window is missing from the mesh, and the first and last row and the last column
	// inside have a part of it: they are left to the next block.
	const double x0 = fmax(has.x0, mapX + 0.5 * col), x1 = fmin(has.x1 - col, mapX + (5 * w.n - 0.5) * col);
	const double y0 = fmax(has.y0 + row, mapY), y1 = fmin(has.y1 - row, mapY + (3 * w.n + 6) * row);
	// The EXE fills its mesh from the left, whole columns of the rows in view, and stops at HEXES: from far out it lacks the
	// columns to the right. The first starts up to a column and a half before the block.
	const int whole = HEXES / ((int)ceil(rows) + 1) - 2 - (int)ceil(skipped);
	const int a = (int)fmin(floor((x1 - x0) / col), whole), b = (int)floor((y1 - y0) / (2 * row));
	if (a < 1 || b < 1) return;
	const double W = a * col, H = 2 * b * row;
	k.eyeAt[0] = (float)x0; k.eyeAt[1] = (float)y0; k.eyeAt[2] = (float)(x0 + W); k.eyeAt[3] = (float)(y0 + H);
	const int i0 = (int)floor((mapX - col - x0) / W), i1 = (int)floor((mapX + (5 * w.n + 1) * col - x0) / W);
	const int j0 = (int)floor((mapY - row - y0) / H), j1 = (int)floor((mapY + (3 * w.n + 7) * row - y0) / H);
	for (int j = j0; j <= j1; ++j)
		for (int i = i0; i <= i1; ++i)
		{
			const int nx = 2 + (int)(W / (3 * col)), ny = 2 + (int)(H / (3 * row));
			bool seen = false;
			for (int v = 0; v < ny && !seen; ++v)
				for (int u = 0; u < nx && !seen; ++u)
				{
					const double x = x0 + (i + u / (nx - 1.0)) * W, y = y0 + (j + v / (ny - 1.0)) * H, r = w.r + y / row;
					if (r < -0.5 || r > 3 * w.n + 0.5) continue;
					const Vec s = GlobeFlat_Turned(GlobeNet::toSphere(w.n, w.q + x / col - 0.5 * y / row, r), GlobeNet::vec(w.up[0], w.up[1], w.up[2]), w.up[3]);
					const double at[4] = { s.x, s.y, s.z, 1 };
					if (at[0] * w.eye[0] + at[1] * w.eye[1] + at[2] * w.eye[2] < w.eye[3] - 0.1) continue;
					double c[4] = {};
					for (int m = 0; m < 4; ++m) for (int n = 0; n < 4; ++n) c[n] += at[m] * w.sphere[m * 4 + n];
					const double e = c[3] * 1.3 + 3 * col;
					seen = c[3] > -3 * col && fabs(c[0]) < e * 1.5 && fabs(c[1]) < e * 1.5;
				}
			if (seen) out.push_back({ (float)(i * a - j * b), (float)(2 * j * b) });
		}
}

}  // namespace

void GlobeOverlay_Ahead()
{
	for (int g = 1; g >= 0; --g)
		for (int t = 0; t < 2; ++t) Compile(Compiler(), t, g, true, nullptr, nullptr);
}

void GlobeOverlay_SetFrame(ID3D11Device* dev, const GlobeOverlayWindow& w, double perX, double perY, double flatX, double flatY,
                           void (*log)(const char* fmt, ...))
{
	s_log = log;
	if (!w.n || !dev || !Make(dev)) { InterlockedExchange(&s_live, 0); return; }
	Constants c = {};
	memcpy(c.east, w.east, 12);
	memcpy(c.north, w.north, 12);
	memcpy(c.up, w.up, 16);
	memcpy(c.eyeDir, w.eye, 16);
	memcpy(c.proj, w.proj, 64);
	int q = w.q % (5 * w.n);
	if (q < 0) q += 5 * w.n;
	c.latInt[0] = (float)q;
	c.touch[2] = (float)(w.q - q);
	c.latInt[1] = (float)w.r;
	c.latInt[2] = (float)w.n;
	c.latInt[3] = (float)(GlobeNet::radius(w.n) / w.up[3]);
	c.lat[2] = (float)perX;
	c.lat[3] = (float)perY;
	AcquireSRWLockExclusive(&s_lock);
	s_window = w;
	s_constants = c;
	s_flatX = flatX;
	s_flatY = flatY;
	++s_frame;
	ReleaseSRWLockExclusive(&s_lock);
	InterlockedExchange(&s_live, 1);
}

void GlobeOverlay_OnOMSet(ID3D11DeviceContext* c, UINT n, ID3D11RenderTargetView* const* rtvs)
{
	if (!s_live) return;
	const bool is = n && rtvs && IsTarget(rtvs[0]);
	AcquireSRWLockExclusive(&s_lock);
	if (Ctx* x = Find(c, is)) x->bound = is;
	ReleaseSRWLockExclusive(&s_lock);
}

bool GlobeOverlay_Draw(PFN_GoDrawII tr, ID3D11DeviceContext* c, UINT indices, UINT instances, UINT start, INT base, UINT first)
{
	if (!s_live) return false;
	AcquireSRWLockExclusive(&s_lock);
	Ctx* x = Find(c, false);
	if (!x || !x->bound) { ReleaseSRWLockExclusive(&s_lock); return false; }
	const bool fresh = x->frame != s_frame;
	x->frame = s_frame;
	Constants k = s_constants;
	const double flatX = s_flatX, flatY = s_flatY;
	const GlobeOverlayWindow w = s_window;
	const UINT frame = s_frame;
	ReleaseSRWLockExclusive(&s_lock);

	const bool borders = Borders(c);
	const bool sheet = !borders && GridTexture(c), grid = sheet && indices > 36, ring = sheet && indices == 6;
	if (ring && RingAgain()) return true;
	// The EXE draws the grid once more for the wrapped side of its window, on another thread, so either may come first.
	// Both go through: the wrapped side's cells lie beside the block (GridParts), where the shader drops them.
	if (fresh || grid || ring)
	{
		float p[16];
		if (!OverlayTap_ExeWindow(p) || p[0] == 0 || p[5] == 0) return false;
		// clip -> offset from the cell's flat place; the height is the ground's
		k.unproj[0] = 1 / p[0];
		k.unproj[5] = 1 / p[5];
		k.unproj[12] = (float)(-(double)p[12] / p[0] - flatX);
		k.unproj[13] = (float)(-(double)p[13] / p[5] - flatY);
		k.unproj[15] = 1;
		if (grid)
		{
			std::vector<Part> parts;
			const double cx = k.unproj[12] + flatX, cy = k.unproj[13] + flatY, hx = fabs(k.unproj[0]), hy = fabs(k.unproj[5]);
			const double col = 1 / k.lat[2], row = 1 / k.lat[3];
			const Rect now = { cx - hx, cy - hy, cx + hx, cy + hy };
			AcquireSRWLockExclusive(&s_lock);
			if (s_windowFrame != frame) { memmove(s_windows + 1, s_windows, sizeof(Rect) * (WINDOWS - 1)); s_windowFrame = frame; }
			s_windows[0] = now;
			Rect has = Common(now, col, row);
			double rows = 0, left = has.x0;
			for (const Rect& a : s_windows)
			{
				rows = fmax(rows, (a.y1 - a.y0) / row);
				if (fabs(a.x0 - has.x0) < 20 * col) left = fmin(left, a.x0);
			}
			ReleaseSRWLockExclusive(&s_lock);
			has.x0 -= flatX; has.x1 -= flatX; has.y0 -= flatY; has.y1 -= flatY;
			GridParts(w, k, has, rows, (has.x0 + flatX - left) / col, parts);
			c->GSSetShader(s_gs[1][1], nullptr, 0);
			c->GSSetConstantBuffers(0, 1, &s_cb);
			const float q = k.latInt[0], r = k.latInt[1];
			for (const Part& a : parts)
			{
				k.latInt[0] = q + a.q;
				k.latInt[1] = r + a.r;
				c->UpdateSubresource(s_cb, 0, nullptr, &k, 0, 0);
				tr(c, indices, instances, start, base, first);
			}
			c->GSSetShader(nullptr, nullptr, 0);
			k.latInt[0] = q;
			k.latInt[1] = r;
			memset(k.eyeAt, 0, sizeof(k.eyeAt));
		}
		k.touch[3] = ring ? 1.0f : 0.0f;
		c->UpdateSubresource(s_cb, 0, nullptr, &k, 0, 0);
	}
	if (grid) return true;
	// the selection ring is one square on its cell, whole wherever that is; all else ends at the net's edges, where the
	// cells across have their own
	c->GSSetShader(s_gs[!borders][indices != 6], nullptr, 0);
	c->GSSetConstantBuffers(0, 1, &s_cb);
	tr(c, indices, instances, start, base, first);
	c->GSSetShader(nullptr, nullptr, 0);
	if (ring)
	{
		k.touch[3] = 0;
		c->UpdateSubresource(s_cb, 0, nullptr, &k, 0, 0);
	}
	return true;
}

bool GlobeOverlay_Current(GlobeOverlayWindow& w)
{
	if (!s_live) return false;
	AcquireSRWLockShared(&s_lock);
	w = s_window;
	ReleaseSRWLockShared(&s_lock);
	return true;
}

void GlobeOverlay_Shutdown()
{
	InterlockedExchange(&s_live, 0);
	for (auto& a : s_gs)
		for (ID3D11GeometryShader*& g : a) { if (g) g->Release(); g = nullptr; }
	if (s_cb) s_cb->Release();
	if (s_dev) s_dev->Release();
	s_cb = nullptr;
	s_dev = nullptr;
	s_tried = false;
}
