// icon_scale.cpp - see icon_scale.h
// SPDX-License-Identifier: GPL-3.0-or-later
#include "icon_scale.h"
#include "../common/hlsl_ahead.h"

#include <d3dcompiler.h>
#include <math.h>
#include <string.h>

#include "globe_cam.h"
#include "shell_exe.h"

// How large a thing is drawn whose place on the map is at this distance: 1 in the middle of the view. The one place for
// a fade, a strength or a least size.
static double Globe_IconScale(double middle, double distance)
{
	return distance > 1.0 ? middle / distance : 1.0;
}

namespace {

// ---- the EXE's controls ----------------------------------------------------------------------------------------------

const int CTL_POS = 0x28, CTL_SIZE = 0x30, CTL_FLAGS = 0x40, CTL_CHILDREN = 0x78;
const int ANCHOR_SET = 0x70, ANCHOR_WORLD = 0x9C;
const int ANCHOR_SPOT = 0xA8;              // the place a "Scaling" anchor is drawn at in the world; free in the others: scale, x, y of the projection
const uint32_t ANCHOR_SCALING = 0x400000;
const int IMAGE_SIZE = 0x24;               // the drawable's width, height
const int IMAGE_SAMPLER = 0x3C;            // which of the EXE's samplers it is read with: most by the nearest texel
const uint32_t SAMPLER_SMOOTH = 5;         // the one an image with Sampler="Linear" gets
const int GRID_PIECES = 0xC8, GRID_FLOATS = 36;     // nine places, nine sizes
const int LINE_ENDS = 0x94;
const uint32_t PULL_OPEN = 0x400000;       // while it is, the UI draws it itself, over everything, at the place it had
const int PULL_PLACE = 0x494;
const int UI_MOUSE = 0x654, UI_LIST = 0x6F0;
const int LIST_BASE = 0x24, LIST_USED = 0x40, BATCH_BASE = 0x134, BATCH_USED = 0x138;    // the constants of what is drawn
const uint32_t TEXT_CONSTANTS = 0x90;
const float TEXT_MARK = 7351.0f;           // beside the scale in a text's constants

enum Kind { ANCHOR, LABEL, GRID, RAW, LINE, PULLDOWN, CONTAINER, KINDS };
const uint32_t kType[KINDS] = { 0x12, 0x03, 0x0A, 0x0E, 0x19, 0x17, 0x08 };
// the functions of a control, back from the one that tells its type
enum Slot { INPUT, DRAW_LIST, DRAW_BATCH, CLIP_LIST, CLIP_BATCH, WORLD_LIST, WORLD_BATCH, SLOTS };
const int kBack = 13, kHit = 6, kSort = 4;

typedef void(__fastcall* DrawFn)(char* o, void*, void* to, const float* pos, const float* alpha, const float* w, const float* depth);
typedef void(__fastcall* ClipFn)(char* o, void*, void* to, const float* pos, const float* alpha, const float* w, const float* depth, const float* clip);
typedef bool(__fastcall* InputFn)(char* o, void*, uint32_t msg, uint32_t wp, uint32_t lp, const float* pos);

DWORD* s_slot[KINDS][SLOTS];
DWORD s_own[KINDS][SLOTS];
DWORD *s_imageSlot[4], s_imageOwn[4];      // the drawable: batch, list, and both with a clip
const DWORD* s_anchor;                     // the anchors' table
char** s_ui;                               // the EXE's variable that points to its UI manager
bool s_installed, s_dead;

volatile LONG s_on;                        // icons are scaled in this frame
bool s_globe;
void (*s_log)(const char* fmt, ...);
uintptr_t s_base;

struct Frame { bool on; float s, x, y; };  // everything is scaled by s around x, y
__declspec(thread) Frame t_f;

template <class T> T& At(void* o, int offset) { return *reinterpret_cast<T*>((char*)o + offset); }

struct Scope
{
	Frame was;
	Scope(bool on, float s = 1, float x = 0, float y = 0) : was(t_f) { t_f.on = on; t_f.s = s; t_f.x = x; t_f.y = y; }
	~Scope() { t_f = was; }
};

void Clip(const float* clip, float to[4])
{
	for (int i = 0; i < 4; ++i) { const float c = i & 1 ? t_f.y : t_f.x; to[i] = c + (clip[i] - c) * t_f.s; }
}
void Call(DWORD fn, int slot, char* o, void* to, const float* pos, const float* alpha, const float* w, const float* depth, const float* clip)
{
	if (slot == CLIP_LIST || slot == CLIP_BATCH) ((ClipFn)fn)(o, nullptr, to, pos, alpha, w, depth, clip);
	else ((DrawFn)fn)(o, nullptr, to, pos, alpha, w, depth);
}

// a text's constants, from where they were to where they are
struct TextMark
{
	char* at; int base, used; uint32_t from;
	TextMark(int slot, void* batch)
	{
		const bool list = slot == DRAW_LIST || slot == CLIP_LIST;
		at = list ? At<char*>(*s_ui, UI_LIST) : (char*)batch;
		base = list ? LIST_BASE : BATCH_BASE;
		used = list ? LIST_USED : BATCH_USED;
		from = At<uint32_t>(at, used);
	}
	void Set(float s)
	{
		const uint32_t to = At<uint32_t>(at, used);
		if (to < from || (to - from) % TEXT_CONSTANTS || to - from > 64 * TEXT_CONSTANTS) return;
		for (uint32_t k = from; k < to; k += TEXT_CONSTANTS) { float* c = (float*)(At<char*>(at, base) + k); c[0] = s; c[1] = TEXT_MARK; }
	}
};

// ---- the wrapped functions -------------------------------------------------------------------------------------------

void DrawLeaf(int kind, int slot, char* o, void* to, const float* pos, const float* alpha, const float* w, const float* depth, const float* clip)
{
	const DWORD own = s_own[kind][slot];
	if (!t_f.on) { Call(own, slot, o, to, pos, alpha, w, depth, clip); return; }
	const float s = t_f.s;
	float p[2], cl[4];
	for (int i = 0; i < 2; ++i)
	{
		const float c = i ? t_f.y : t_f.x, at = At<float>(o, CTL_POS + 4 * i);
		p[i] = c + (pos[i] + at - c) * s - at;
	}
	if (clip) Clip(clip, cl);

	float kept[GRID_FLOATS];
	int field = 0, n = 0;
	if (kind == GRID) { field = GRID_PIECES; n = GRID_FLOATS; }
	else if (kind == RAW) { field = CTL_SIZE; n = 2; }
	else if (kind == LINE) { field = LINE_ENDS; n = 4; }
	float* const f = &At<float>(o, field);
	for (int i = 0; i < n; ++i) { kept[i] = f[i]; f[i] *= s; }

	// what hangs on it is drawn after it, from the place it was given
	void* const children = At<void*>(o, CTL_CHILDREN);
	if (kind != LINE) At<void*>(o, CTL_CHILDREN) = nullptr;
	if (kind == LABEL)
	{
		TextMark mark(slot, to);
		Call(own, slot, o, to, p, alpha, w, depth, clip ? cl : nullptr);
		mark.Set(s);
	}
	else Call(own, slot, o, to, p, alpha, w, depth, clip ? cl : nullptr);
	for (int i = 0; i < n; ++i) f[i] = kept[i];
	if (kind == LINE) return;
	At<void*>(o, CTL_CHILDREN) = children;
	if (children) Call(s_own[CONTAINER][slot], slot, o, to, pos, alpha, w, depth, clip);
}

// How much smaller the things on this anchor are drawn; 0: not at all. Only where the EXE has it at the place that was
// projected (the strategic view places anchors its own way).
float ScaleOf(char* o)
{
	if (!s_on || (At<uint32_t>(o, CTL_FLAGS) & ANCHOR_SCALING)) return 0;
	for (int i = 0; i < 2; ++i) if (fabsf(At<float>(o, ANCHOR_SPOT + 4 + 4 * i) - At<float>(o, ANCHOR_SET + 4 * i)) > 1.0f) return 0;
	return At<float>(o, ANCHOR_SPOT);
}

void DrawAnchor(int slot, char* o, void* to, const float* pos, const float* alpha, const float* w, const float* depth, const float* clip)
{
	const DWORD own = s_own[ANCHOR][slot];
	if (s_globe && (At<uint32_t>(o, CTL_FLAGS) & ANCHOR_SCALING) && !clip)
	{
		// Drawn in the world, at a size that goes with the depth of its place: that place on the sphere, moved along the
		// ray from the camera until its depth is what its distance was. It covers the same point of the screen.
		double p[3], eye[3], middle[3], back[3];
		const float* const place = &At<float>(o, ANCHOR_WORLD);
		const float ground[3] = { place[0], place[1], 0 };
		double low[3];
		if (GlobeCam_Place(place, p, eye, middle, back) && GlobeCam_Place(ground, low, eye, middle, back))
		{
			// Seen from the side, near the globe's edge, its height above the ground would put it on the sky: down to the ground.
			double up = 0, high = 0, far2 = 0;
			for (int i = 0; i < 3; ++i) { const double h = p[i] - low[i], t = eye[i] - low[i]; up += h * t; high += h * h; far2 += t * t; }
			const double steep = high > 1e-6 ? fabs(up) / sqrt(high * far2) : 1, k = steep < 0.35 ? steep / 0.35 : 1;
			for (int i = 0; i < 3; ++i) p[i] = low[i] + (p[i] - low[i]) * k;
			if (s_on)
			{
				double d[3], dist = 0, deep = 0, mid = 0;
				for (int i = 0; i < 3; ++i) { d[i] = p[i] - eye[i]; dist += d[i] * d[i]; deep -= d[i] * back[i]; mid += (middle[i] - eye[i]) * (middle[i] - eye[i]); }
				dist = sqrt(dist);
				mid = sqrt(mid);
				if (deep > 1.0) for (int i = 0; i < 3; ++i) p[i] = eye[i] + d[i] / deep * (mid / Globe_IconScale(mid, dist));
			}
			for (int i = 0; i < 3; ++i) At<float>(o, ANCHOR_SPOT + 4 * i) = (float)p[i];
		}
		Call(own, slot, o, to, pos, alpha, w, depth, clip);
		return;
	}
	const float s = ScaleOf(o);
	if (s <= 0) { Call(own, slot, o, to, pos, alpha, w, depth, clip); return; }
	Scope scope(true, s, pos[0] + At<float>(o, CTL_POS), pos[1] + At<float>(o, CTL_POS + 4));
	Call(own, slot, o, to, pos, alpha, w, depth, clip);
}

// Shut, it notes where it was drawn, and it opens there.
void PullPlace(char* o, const float* pos, const Frame& f)
{
	for (int i = 0; i < 2; ++i)
	{
		const float c = i ? f.y : f.x, at = At<float>(o, CTL_POS + 4 * i);
		At<float>(o, PULL_PLACE + 4 * i) = c + (pos[i] + at - c) * f.s - at;
	}
}
void DrawPull(int slot, char* o, void* to, const float* pos, const float* alpha, const float* w, const float* depth, const float* clip)
{
	const DWORD own = s_own[PULLDOWN][slot];
	if (t_f.on && (At<uint32_t>(o, CTL_FLAGS) & PULL_OPEN)) { Scope full(false); Call(own, slot, o, to, pos, alpha, w, depth, clip); return; }
	Call(own, slot, o, to, pos, alpha, w, depth, clip);
	if (t_f.on) PullPlace(o, pos, t_f);
}

template <int K, int S> void __fastcall Draw(char* o, void*, void* to, const float* pos, const float* alpha, const float* w, const float* depth)
{
	if (K == ANCHOR) DrawAnchor(S, o, to, pos, alpha, w, depth, nullptr);
	else if (K == PULLDOWN) DrawPull(S, o, to, pos, alpha, w, depth, nullptr);
	else DrawLeaf(K, S, o, to, pos, alpha, w, depth, nullptr);
}
template <int K, int S> void __fastcall DrawClip(char* o, void*, void* to, const float* pos, const float* alpha, const float* w, const float* depth, const float* clip)
{
	if (K == ANCHOR) DrawAnchor(S, o, to, pos, alpha, w, depth, clip);
	else if (K == PULLDOWN) DrawPull(S, o, to, pos, alpha, w, depth, clip);
	else DrawLeaf(K, S, o, to, pos, alpha, w, depth, clip);
}

struct ImageScope
{
	char* o; float kept[2], p[2]; uint32_t sampler;
	ImageScope(char* object, const float* pos) : o(object), sampler(At<uint32_t>(object, IMAGE_SAMPLER))
	{
		At<uint32_t>(o, IMAGE_SAMPLER) = SAMPLER_SMOOTH;
		for (int i = 0; i < 2; ++i)
		{
			float& size = At<float>(o, IMAGE_SIZE + 4 * i);
			const float c = i ? t_f.y : t_f.x;
			kept[i] = size;
			size *= t_f.s;
			p[i] = c + (pos[i] - c) * t_f.s;
		}
	}
	~ImageScope() { At<uint32_t>(o, IMAGE_SAMPLER) = sampler; for (int i = 0; i < 2; ++i) At<float>(o, IMAGE_SIZE + 4 * i) = kept[i]; }
};
template <int R> void __fastcall Image(char* o, void*, void* to, const float* pos, const float* alpha, const float* w, const float* depth)
{
	if (!t_f.on) { ((DrawFn)s_imageOwn[R])(o, nullptr, to, pos, alpha, w, depth); return; }
	ImageScope k(o, pos);
	((DrawFn)s_imageOwn[R])(o, nullptr, to, k.p, alpha, w, depth);
}
template <int R> void __fastcall ImageClip(char* o, void*, void* to, const float* pos, const float* alpha, const float* w, const float* depth, const float* clip)
{
	if (!t_f.on) { ((ClipFn)s_imageOwn[R])(o, nullptr, to, pos, alpha, w, depth, clip); return; }
	ImageScope k(o, pos);
	float cl[4];
	Clip(clip, cl);
	((ClipFn)s_imageOwn[R])(o, nullptr, to, k.p, alpha, w, depth, cl);
}

// The mouse where it would be if the things on this anchor had their full size; the EXE's own again afterwards.
struct Mouse
{
	float *m, was[2], put[2]; bool on;
	Mouse(bool move, float x, float y) : m(&At<float>(*s_ui, UI_MOUSE)), on(move)
	{
		if (!on) return;
		was[0] = m[0]; was[1] = m[1];
		m[0] = put[0] = x;
		m[1] = put[1] = y;
	}
	~Mouse() { if (on) for (int i = 0; i < 2; ++i) if (m[i] == put[i]) m[i] = was[i]; }
};
struct Pointer { bool on; float x, y; };
__declspec(thread) Pointer t_real;          // the mouse as it is, while an anchor sees the other

bool __fastcall AnchorInput(char* o, void*, uint32_t msg, uint32_t wp, uint32_t lp, const float* pos)
{
	const InputFn own = (InputFn)s_own[ANCHOR][INPUT];
	const float s = ScaleOf(o);
	if (s <= 0) return own(o, nullptr, msg, wp, lp, pos);
	const float x = pos[0] + At<float>(o, CTL_POS), y = pos[1] + At<float>(o, CTL_POS + 4);
	const float* const m = &At<float>(*s_ui, UI_MOUSE);
	const Pointer before = t_real;
	t_real.on = true;
	t_real.x = m[0];
	t_real.y = m[1];
	bool r;
	{
		Scope scope(true, s, x, y);
		Mouse mouse(true, x + (m[0] - x) / s, y + (m[1] - y) / s);
		r = own(o, nullptr, msg, wp, lp, pos);
	}
	t_real = before;
	return r;
}
bool __fastcall PullInput(char* o, void*, uint32_t msg, uint32_t wp, uint32_t lp, const float* pos)
{
	const InputFn own = (InputFn)s_own[PULLDOWN][INPUT];
	const Frame f = t_f;
	const bool open = (At<uint32_t>(o, CTL_FLAGS) & PULL_OPEN) != 0;
	bool r;
	{
		Mouse mouse(open && t_real.on, t_real.x, t_real.y);
		r = own(o, nullptr, msg, wp, lp, pos);
	}
	// It notes its place here too, before it hears the click that opens it.
	if (f.on && !open) PullPlace(o, pos, f);
	return r;
}

// ---- finding them ----------------------------------------------------------------------------------------------------

struct Section { uint32_t from, to; };
Section Find(uintptr_t base, const char* name)
{
	const IMAGE_NT_HEADERS* const nt = (const IMAGE_NT_HEADERS*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);
	const IMAGE_SECTION_HEADER* h = IMAGE_FIRST_SECTION(nt);
	for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++h)
		if (strncmp((const char*)h->Name, name, 8) == 0) { const Section s = { (uint32_t)base + h->VirtualAddress, (uint32_t)base + h->VirtualAddress + h->Misc.VirtualSize }; return s; }
	const Section none = { 0, 0 };
	return none;
}
// the number a function returns if that is all it does, else 0
uint32_t Returns(uint32_t fn, const Section& text)
{
	if (fn < text.from || fn >= text.to - 6) return 0;
	const uint8_t* const b = (const uint8_t*)(uintptr_t)fn;
	return b[0] == 0xB8 && b[5] == 0xC3 ? *(const uint32_t*)(b + 1) : 0;
}
bool Holds(uint32_t fn, const Section& text, const uint8_t* bytes, int n, int within)
{
	if (fn < text.from || fn >= text.to - (within + n)) return false;
	for (int i = 0; i < within; ++i) if (memcmp((const uint8_t*)(uintptr_t)fn + i, bytes, n) == 0) return true;
	return false;
}

bool Put(DWORD* slot, DWORD value)
{
	DWORD old;
	if (!VirtualProtect(slot, 4, PAGE_READWRITE, &old)) return false;
	InterlockedExchange((volatile LONG*)slot, (LONG)value);
	VirtualProtect(slot, 4, old, &old);
	return true;
}

template <int K> void Wrappers(DWORD to[SLOTS])
{
	to[INPUT] = K == ANCHOR ? (DWORD)&AnchorInput : K == PULLDOWN ? (DWORD)&PullInput : 0;
	to[DRAW_LIST] = (DWORD)&Draw<K, DRAW_LIST>;
	to[DRAW_BATCH] = (DWORD)&Draw<K, DRAW_BATCH>;
	to[CLIP_LIST] = (DWORD)&DrawClip<K, CLIP_LIST>;
	to[CLIP_BATCH] = (DWORD)&DrawClip<K, CLIP_BATCH>;
	to[WORLD_LIST] = to[WORLD_BATCH] = 0;
}

const char* Search(const DWORD* anchor)
{
	const Section text = Find(s_base, ".text"), data = Find(s_base, ".rdata");
	if (!text.from || !data.from) return "no sections";
	if ((uint32_t)(uintptr_t)anchor < data.from || (uint32_t)(uintptr_t)anchor + 0x80 > data.to) return "that is no anchor";
	int type = 0;
	for (int i = 14; i <= 20 && !type; ++i) if (Returns(anchor[i], text) == kType[ANCHOR]) type = i;
	if (!type) return "no anchor type";

	// mov eax, [the UI manager]; mov edx, [eax + the anchors' list]
	const uint8_t* const draw = (const uint8_t*)(uintptr_t)anchor[type - kBack + DRAW_LIST];
	static const uint8_t kList[] = { 0x8B, 0x90, 0xF4, 0x06, 0x00, 0x00 };
	if (draw[0] != 0xA1 || memcmp(draw + 5, kList, sizeof(kList)) != 0) return "the anchor's draw function is another";
	s_ui = *(char***)(draw + 1);

	const DWORD* const end = (const DWORD*)(uintptr_t)(data.to - 0x80);
	static const uint8_t kImage[] = { 0x68, 0xF0, 0x00, 0x00, 0x00 };      // push the size of an image's constants
	int found[KINDS] = {}, images = 0;
	DWORD* image = nullptr;
	for (DWORD* v = (DWORD*)(uintptr_t)data.from; v < end; ++v)
	{
		if (v[0] < text.from || v[0] >= text.to) continue;
		if (v[type - kHit] == anchor[type - kHit] || v[type - kSort] == anchor[type - kSort])
		{
			const uint32_t t = Returns(v[type], text);
			for (int k = 0; t && k < KINDS; ++k) if (kType[k] == t && ++found[k]) for (int i = 0; i < SLOTS; ++i) s_slot[k][i] = &v[type - kBack + i];
		}
		if (Holds(v[1], text, kImage, sizeof(kImage), 0x40) && Holds(v[3], text, kImage, sizeof(kImage), 0x40) && Holds(v[5], text, kImage, sizeof(kImage), 0x40)) { image = v; ++images; }
	}
	for (int k = 0; k < KINDS; ++k) if (found[k] != 1) return "the kinds of control are not all there";
	if (images != 1) return "the image is not there";
	if (s_slot[ANCHOR][INPUT] != &anchor[type - kBack]) return "that is another anchor";
	for (int k = 0; k < KINDS; ++k) for (int i = 0; i < SLOTS; ++i)
	{
		s_own[k][i] = *s_slot[k][i];
		if (s_own[k][i] < text.from || s_own[k][i] >= text.to) return "a function is elsewhere";
	}
	s_anchor = anchor;
	for (int i = 0; i < 4; ++i) { s_imageSlot[i] = &image[1 + i]; s_imageOwn[i] = image[1 + i]; }
	return nullptr;
}

void Wrap()
{
	DWORD to[KINDS][SLOTS] = {};
	Wrappers<ANCHOR>(to[ANCHOR]);
	Wrappers<LABEL>(to[LABEL]);
	Wrappers<GRID>(to[GRID]);
	Wrappers<RAW>(to[RAW]);
	Wrappers<LINE>(to[LINE]);
	Wrappers<PULLDOWN>(to[PULLDOWN]);
	const DWORD image[4] = { (DWORD)&Image<0>, (DWORD)&Image<1>, (DWORD)&ImageClip<2>, (DWORD)&ImageClip<3> };
	for (int i = 0; i < 4; ++i) Put(s_imageSlot[i], image[i]);
	for (int k = KINDS - 1; k >= 0; --k)       // the anchors last
		for (int i = 0; i < SLOTS; ++i) if (to[k][i]) Put(s_slot[k][i], to[k][i]);
}

void Install(const DWORD* anchor)
{
	const char* why;
	__try { why = Search(anchor); }
	__except (EXCEPTION_EXECUTE_HANDLER) { why = "exception"; }
	if (why) { s_dead = true; s_log("globe icons: LOUD: they keep their size: %s", why); return; }
	Wrap();
	s_installed = true;
	s_log("globe icons: they grow smaller with their distance");
}

// ---- text ------------------------------------------------------------------------------------------------------------

// The EXE's FontShader with a scale of the letters around the text's own point. 
const char kText[] =
	"cbuffer A : register(b0) { float4 a[3]; }\n"
	"cbuffer B : register(b1) { float4 b[4]; }\n"
	"void main(float4 p : POSITION0, float2 t : TEXCOORD0, float4 c : COLOR0, out float2 ot : TEXCOORD0, out float4 oc : COLOR0, out float4 o : SV_POSITION)\n"
	"{\n"
	"    const float2 q = p.xy * (a[0].y == MARK ? a[0].x : 1.0) + a[0].zw;\n"
	"    ot = t;\n"
	"    oc = float4(c.rgb, c.a * a[1].w);\n"
	"    o = (q.x * b[0] + q.y * b[1] + b[3]) * (a[2].x + a[2].y);\n"
	"}\n";
const uint32_t kTextCode[] = { 0x3AE55C87, 0x7B3C264E, 0x5AC8A207 };   // FNV-1a of its instructions, shader models 5.0, 4.1 and 4.0
const uint32_t kTextLeast = 680, kTextMost = 684;

// Its pixel shaders take the nearest texel, by themselves when the letters are in a texture of pages. Letters of another
// size than their own would lose lines that way: these mix the four nearest. PASS 0: letters or pictures; 1: the shadow;
// 2: pictures in the text.
const char kLetter[] =
	"cbuffer A : register(b0) { float4 a[9]; }\n"
	"Texture2D table : register(t0);\n"
	"Texture2D sheet : register(t1);\n"
	"SamplerState s0 : register(s0);\n"
	"SamplerState s1 : register(s1);\n"
	"static float2 gx, gy;\n"
	"float4 Nearest(float2 uv)\n"
	"{\n"
	"    [branch] if (PASS == 1 || !(a[5].x > 0.5)) return sheet.SampleGrad(s1, uv, gx, gy);\n"
	"    const float2 at = uv * a[7].xy, page = floor(at);\n"
	"    const float n = round(table.SampleLevel(s0, (page + 0.5) / a[7].xy, 0).x * a[6].x) + 0.5;\n"
	"    const float across = round(a[8].x / a[5].x);\n"
	"    const float2 cell = float2(floor(frac(n / across) * across), floor(n / across));\n"
	"    return sheet.SampleLevel(s1, (floor((at - page + cell) * a[5].x) + 0.5) / a[8].xy, 0);\n"
	"}\n"
	"float4 main(float2 uv : TEXCOORD0, float4 c : COLOR0) : SV_Target0\n"
	"{\n"
	"    gx = ddx(uv);\n"
	"    gy = ddy(uv);\n"
	"    float2 size;\n"
	"    sheet.GetDimensions(size.x, size.y);\n"
	"    if (PASS != 1 && a[5].x > 0.5) size = a[7].xy * a[5].x;\n"
	"    float4 t;\n"
	"    [branch] if (abs(abs(gx.x) * size.x - 1.0) < 0.01 && abs(abs(gy.y) * size.y - 1.0) < 0.01) t = Nearest(uv);\n"
	"    else\n"
	"    {\n"
	"        const float2 p = uv * size - 0.5, i = floor(p), w = p - i;\n"
	"        const float4 k = float4((1.0 - w.x) * (1.0 - w.y), w.x * (1.0 - w.y), (1.0 - w.x) * w.y, w.x * w.y);\n"
	"        const float4 q0 = Nearest((i + 0.5) / size), q1 = Nearest((i + float2(1.5, 0.5)) / size);\n"
	"        const float4 q2 = Nearest((i + float2(0.5, 1.5)) / size), q3 = Nearest((i + 1.5) / size);\n"
	"        t = q0 * k.x + q1 * k.y + q2 * k.z + q3 * k.w;\n"
	"        if (PASS != 1 && t.a > 0.0) t.rgb = (q0.rgb * q0.a * k.x + q1.rgb * q1.a * k.y + q2.rgb * q2.a * k.z + q3.rgb * q3.a * k.w) / t.a;\n"
	"    }\n"
	"    if (PASS == 1) return float4(asuint(a[4].x) ? c.rgb : 1.0 - t.xxx, (1.0 - t.x) * c.a);\n"
	"    return float4(PASS == 0 && asuint(a[4].x) ? c.rgb : t.rgb, t.a * c.a);\n"
	"}\n";
const int kLetters = 3;
const uint32_t kLetterSize[kLetters] = { 2316, 484, 1304 };
const uint32_t kLetterCode[kLetters] = { 0x63D4863A, 0x8679BB80, 0xF2EECF00 };

ID3D11VertexShader* s_text;
ID3D11PixelShader* s_smooth[kLetters];
ID3D11PixelShader* s_theirLetters[kLetters];
volatile LONG s_nLetters;
ID3D11VertexShader* volatile s_theirs[4];
volatile LONG s_nTheirs;
int s_textState;                           // 0 not tried, 1 there, -1 not to be had
int s_wait;

// FNV-1a of a shader's instructions; 0: that is no shader of this size
uint32_t CodeOf(const uint8_t* code, uint32_t size)
{
	if (memcmp(code, "DXBC", 4) != 0 || *(const uint32_t*)(code + 24) != size) return 0;
	const uint32_t n = *(const uint32_t*)(code + 28);
	for (uint32_t i = 0; i < n && i < 8; ++i)
	{
		const uint32_t at = *(const uint32_t*)(code + 32 + 4 * i);
		if (at + 8 > size || (memcmp(code + at, "SHDR", 4) != 0 && memcmp(code + at, "SHEX", 4) != 0)) continue;
		const uint32_t len = *(const uint32_t*)(code + at + 4);
		if (at + 8 + len > size) return 0;
		uint32_t h = 0x811C9DC5;
		for (uint32_t k = 0; k < len; ++k) h = (h ^ code[at + 8 + k]) * 0x01000193;
		return h;
	}
	return 0;
}
bool IsText(const uint8_t* code, uint32_t size)
{
	if (size < kTextLeast || size > kTextMost) return false;
	const uint32_t h = CodeOf(code, size);
	return h == kTextCode[0] || h == kTextCode[1] || h == kTextCode[2];
}

// The pixel shaders of the text. The EXE keeps no code of those, but it makes each at one place: push the code, call,
// then store the handle (66 A3) behind that.
bool FindLetters(int build)
{
	const Section text = Find(s_base, ".text"), code = Find(s_base, ".shader");
	if (!text.from || !code.from) return false;
	uint32_t blob[kLetters] = {};
	for (uint32_t p = code.from; p + 2400 < code.to; p += 4)
		if (*(const uint32_t*)(uintptr_t)p == 0x43425844)
			for (int i = 0; i < kLetters; ++i)
				if (!blob[i] && *(const uint32_t*)(uintptr_t)(p + 24) == kLetterSize[i] && CodeOf((const uint8_t*)(uintptr_t)p, kLetterSize[i]) == kLetterCode[i]) blob[i] = p;
	const uint32_t* const obj = (const uint32_t*)ShellExeAddr(build, VPX_uf_ps_obj, s_base);
	int n = 0;
	for (int i = 0; i < kLetters; ++i)
	{
		if (!blob[i]) return false;
		for (uint32_t p = text.from; p < text.to - 0x40 && !s_theirLetters[i]; ++p)
		{
			const uint8_t* const b = (const uint8_t*)(uintptr_t)p;
			if (b[0] != 0x68 || *(const uint32_t*)(b + 1) != blob[i]) continue;
			int k = 5;
			while (k < 0x20 && b[k] != 0xE8) ++k;                   // the call
			for (k += 5; k < 0x38; ++k)
				if (b[k] == 0x66 && b[k + 1] == 0xA3)
				{
					const uint32_t h = *(const uint16_t*)(uintptr_t)*(const uint32_t*)(b + k + 2);
					if (h < 1024) s_theirLetters[i] = (ID3D11PixelShader*)(uintptr_t)obj[h];
					break;
				}
		}
		if (s_theirLetters[i]) ++n;
	}
	return n == kLetters;
}
// ahead: only have it compiled on another thread, for later
HRESULT CompileLetter(pD3DCompile compile, int i, bool ahead, ID3DBlob** b, ID3DBlob** e)
{
	const char pass[2] = { (char)('0' + i), 0 };
	const D3D_SHADER_MACRO mac[] = { { "PASS", pass }, { nullptr, nullptr } };
	if (!ahead) return hlslahead::Compile(compile, kLetter, sizeof(kLetter) - 1, "icon_letter.hlsl", mac, "main", "ps_5_0", b, e);
	hlslahead::Ahead(compile, kLetter, sizeof(kLetter) - 1, "icon_letter.hlsl", mac, "main", "ps_5_0");
	return S_OK;
}
HRESULT CompileText(pD3DCompile compile, bool ahead, ID3DBlob** b, ID3DBlob** e)
{
	const D3D_SHADER_MACRO mac[] = { { "MARK", "7351.0" }, { nullptr, nullptr } };
	if (!ahead) return hlslahead::Compile(compile, kText, sizeof(kText) - 1, "icon_text.hlsl", mac, "main", "vs_4_0", b, e);
	hlslahead::Ahead(compile, kText, sizeof(kText) - 1, "icon_text.hlsl", mac, "main", "vs_4_0");
	return S_OK;
}
void MakeLetters(ID3D11Device* dev, int build, pD3DCompile compile)
{
	bool found = false;
	memset(s_theirLetters, 0, sizeof(s_theirLetters));
	__try { found = FindLetters(build); }
	__except (EXCEPTION_EXECUTE_HANDLER) { found = false; }
	if (!found) { s_log("globe icons: LOUD: the EXE's pixel shaders for text were not found: small letters are rough"); return; }
	for (int i = 0; i < kLetters; ++i)
	{
		ID3DBlob *b = nullptr, *e = nullptr;
		const HRESULT hr = CompileLetter(compile, i, false, &b, &e);
		const bool made = SUCCEEDED(hr) && b && SUCCEEDED(dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &s_smooth[i]));
		if (!made) { s_smooth[i] = nullptr; s_log("globe icons: LOUD: small letters are rough: %s", e ? (const char*)e->GetBufferPointer() : "no pixel shader"); }
		if (b) b->Release();
		if (e) e->Release();
		if (!made) return;
	}
	InterlockedExchange(&s_nLetters, kLetters);
}

void FindText(ID3D11Device* dev)
{
	if (s_wait > 0) { --s_wait; return; }
	static int s_build = -2;
	static const int kNeed[] = { VPX_uf_vs_obj, VPX_uf_vs_bc, VPX_uf_vs_size, VPX_uf_ps_obj };
	char why[256] = "";
	if (s_build == -2) s_build = ShellExeResolve(s_base, kNeed, 4, why, sizeof(why));
	if (s_build < 0) { s_textState = -1; s_log("globe icons: LOUD: they keep their size: %s", why); return; }
	const uint32_t* const obj = (const uint32_t*)ShellExeAddr(s_build, VPX_uf_vs_obj, s_base);
	const uint32_t* const code = (const uint32_t*)ShellExeAddr(s_build, VPX_uf_vs_bc, s_base);
	const uint32_t* const size = (const uint32_t*)ShellExeAddr(s_build, VPX_uf_vs_size, s_base);
	int n = 0;
	__try
	{
		for (int h = 0; h < 1024 && n < 4; ++h)
			if (obj[h] && code[h] && IsText((const uint8_t*)(uintptr_t)code[h], size[h])) s_theirs[n++] = (ID3D11VertexShader*)(uintptr_t)obj[h];
	}
	__except (EXCEPTION_EXECUTE_HANDLER) { n = 0; }
	if (!n)
	{
		static bool s_said;
		if (!s_said) s_log("globe icons: the EXE's text shader is not there yet: they keep their size until it is");
		s_said = true;
		s_wait = 120;
		return;
	}

	HMODULE m = LoadLibraryW(L"d3dcompiler_47.dll");
	const pD3DCompile compile = m ? (pD3DCompile)GetProcAddress(m, "D3DCompile") : nullptr;
	ID3DBlob *b = nullptr, *e = nullptr;
	const HRESULT hr = CompileText(compile, false, &b, &e);
	if (FAILED(hr) || !b || FAILED(dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &s_text))) s_text = nullptr;
	if (!s_text) { s_textState = -1; s_log("globe icons: LOUD: they keep their size: no text shader: %s", e ? (const char*)e->GetBufferPointer() : ""); }
	else
	{
		s_textState = 1;
		InterlockedExchange(&s_nTheirs, n);
		MakeLetters(dev, s_build, compile);
		s_log("globe icons: %d shader(s) of the EXE's text found, letters %s", n, s_nLetters ? "smooth" : "rough");
	}
	if (b) b->Release();
	if (e) e->Release();
}

}  // namespace

void IconScale_Ahead()
{
	HMODULE m = LoadLibraryW(L"d3dcompiler_47.dll");
	const pD3DCompile compile = m ? (pD3DCompile)GetProcAddress(m, "D3DCompile") : nullptr;
	for (int i = 0; i < kLetters; ++i) CompileLetter(compile, i, true, nullptr, nullptr);
	CompileText(compile, true, nullptr, nullptr);
}

void IconScale_SetFrame(ID3D11Device* dev, uintptr_t exeBase, bool globe, bool scale, void (*log)(const char* fmt, ...))
{
	s_log = log;
	s_base = exeBase;
	s_globe = globe;
	if (globe && dev && !s_dead && s_textState == 0) FindText(dev);
	InterlockedExchange(&s_on, globe && scale && s_installed && s_textState == 1);
}

void IconScale_OnProject(const float* v, const float* out)
{
	char* const o = (char*)v - ANCHOR_WORLD;
	if (!s_installed)
	{
		if (s_dead || !s_log) return;
		Install(At<const DWORD*>(o, 0));
		if (!s_installed) return;
	}
	if (At<const DWORD*>(o, 0) != s_anchor) return;
	if (At<uint32_t>(o, CTL_FLAGS) & ANCHOR_SCALING) return;       // drawn in the world
	double p[3], eye[3], middle[3], back[3], dist = 0, mid = 0;
	if (!GlobeCam_Place(v, p, eye, middle, back)) return;
	for (int i = 0; i < 3; ++i) { dist += (p[i] - eye[i]) * (p[i] - eye[i]); mid += (middle[i] - eye[i]) * (middle[i] - eye[i]); }
	At<float>(o, ANCHOR_SPOT) = (float)Globe_IconScale(sqrt(mid), sqrt(dist));
	At<float>(o, ANCHOR_SPOT + 4) = out[0];
	At<float>(o, ANCHOR_SPOT + 8) = out[1];
}

ID3D11VertexShader* IconScale_Shader(ID3D11VertexShader* vs)
{
	if (!s_on || !vs) return vs;
	const LONG n = s_nTheirs;
	for (LONG i = 0; i < n; ++i) if (s_theirs[i] == vs) { ID3D11VertexShader* const t = s_text; return t ? t : vs; }
	return vs;
}

ID3D11PixelShader* IconScale_Shader(ID3D11PixelShader* ps)
{
	if (!s_on || !ps) return ps;
	const LONG n = s_nLetters;
	for (LONG i = 0; i < n; ++i) if (s_theirLetters[i] == ps) { ID3D11PixelShader* const t = s_smooth[i]; return t ? t : ps; }
	return ps;
}

void IconScale_Shutdown()
{
	InterlockedExchange(&s_on, 0);
	InterlockedExchange(&s_nTheirs, 0);
	InterlockedExchange(&s_nLetters, 0);
	for (ID3D11PixelShader*& p : s_smooth) { if (p) p->Release(); p = nullptr; }
	if (s_text) s_text->Release();
	s_text = nullptr;
	if (s_textState == 1) s_textState = 0;
	s_wait = 0;
}
