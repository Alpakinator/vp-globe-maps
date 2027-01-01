// globe_cam.cpp - see globe_cam.h
#include <windows.h>
#include <intrin.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

#include "exe_import.h"
#include "globe_cam.h"
#include "globe_overlay.h"
#include "globe_scene.h"
#include "../common/exe_camera.h"
#include "../common/globe_flat.h"
#include "../common/globe_pick.h"
#include "../../../CvGameCoreDLL_Expansion2/CvGlobeNet.h"

using GlobeNet::Vec;

namespace {

const int GVS_POSITION = VPCAM_GVS_CAMWORLD + 48;   // the matrix's last row
const int GVS_BACK = VPCAM_GVS_CAMWORLD + 32;
const int GVS_GOAL = 0x120;                         // where the camera glides to, x y z
const int GVS_ZOOM_MIN = 0x138;                     // the closest zoom level
const int GVS_ZOOM_MAX = 0x13C;                     // the farthest zoom level; a level is a height of 50 e^(0.15 level)
const int GVS_BOX = 0x154;                          // the box it may be in: min x, max x, min y, max y

const int VIEW_BOX_MIN = 0x850 / 4, VIEW_BOX_MAX = 0x880 / 4;   // floats from the views to the ground box of view 0
const int VIEW_PLANES = 0x200 / 4;                       // and to the sides of each view: four views of six planes (n, d), n*p + d >= 0 inside

const double kJump = 320.0;                         // a goal moved farther than this in a frame is a place, not a pan
const double kPole = 0.9997;                        // sine of the latitude where a pan north ends: north stays up

typedef float* (WINAPI* ProjectFn)(float* out, const float* v, const void* viewport, const float* proj, const float* view, const float* world);
typedef float* (WINAPI* LineFn)(float* out, const float* plane, const float* p1, const float* p2);
ProjectFn s_project;
LineFn s_line;
DWORD* s_projectSlot;
DWORD* s_lineSlot;
typedef float* (WINAPI* LookAtFn)(float* out, const float* eye, const float* at, const float* up);
typedef float* (WINAPI* OrthoFn)(float* out, float l, float r, float b, float t, float zn, float zf);
LookAtFn s_lookAt;
OrthoFn s_ortho;
DWORD* s_lookAtSlot;
DWORD* s_orthoSlot;
typedef float* (WINAPI* TranslationFn)(float* out, float x, float y, float z);
TranslationFn s_move;
DWORD* s_moveSlot;

struct State
{
	bool on, fresh;                // fresh: the view's ground box is still the EXE's own
	bool widened;                  // it was, to wide: least x, y, most x, y; box: the EXE's
	float box[4], wide[4];
	int n;
	double radius, sx, sy, ox, oy, width;
	double ball, flat;             // the ground lies on a larger ball close up: its radius, and an angle on it per one on the globe
	Vec at, goal;                  // sphere points
	double ax, ay, gx, gy;         // their flat ground points as last left in the EXE
	double gz;                     // and the goal's height
	double mx, my;                 // the goal's move in the last frame
	double tx, ty;                 // this frame's touching point, and the sphere's axes there
	Vec east, north, up;
	double eye[3], cosHorizon;     // the camera from the middle of the sphere, along east, north, up
	float cam[12];                 // the camera's own axes, as the EXE has them
	Vec eyeDir;
	const float* view0;
	const float* proj;
	const unsigned char* heights;  // the EXE's height field, and the height of one of its steps
	double step;
	int picked;                    // the ground under the mouse: 1 known, -1 the sky, 0 not asked yet
	Vec pick;                      // its sphere point, and the place the EXE was given for it
	double px, py, pz;
	uint32_t moves, jumps, maps;
	DWORD since;                   // when what the player knows was last there, or this globe came up
	void (*projected)(const float* v, const float* out);
	void (*log)(const char* fmt, ...);
};
State s;

template <class T> T& Mem(uintptr_t a) { return *reinterpret_cast<T*>(a); }

void ToLattice(double x, double y, double& q, double& r)
{
	const double Y = ((y + s.oy) / s.sy - 128.0) / 64.0;
	r = Y - GlobeNet::MARGIN;
	q = ((x + s.ox) / s.sx - 32.0) / 64.0 - Y * 0.5;
}
void ToWorld(double q, double r, double& x, double& y)
{
	const double Y = r + GlobeNet::MARGIN;
	x = (64.0 * (q + Y * 0.5) + 32.0) * s.sx - s.ox;
	y = (64.0 * Y + 128.0) * s.sy - s.oy;
}
Vec Sphere(double x, double y)
{
	double q, r;
	ToLattice(x, y, q, r);
	return GlobeNet::toSphere(s.n, q, r);
}
void Flat(const Vec& p, double& x, double& y)
{
	double q, r;
	GlobeNet::fromSphere(s.n, p, q, r);
	ToWorld(q, r, x, y);
	while (x > s.width * 0.5) x -= s.width;
	while (x < -s.width * 0.5) x += s.width;
}
double WrapX(double d) { return d - s.width * floor(d / s.width + 0.5); }

void Axes(const Vec& up, Vec& east, Vec& north)
{
	Vec e = GlobeNet::vec(-up.y, up.x, 0);
	if (GlobeNet::dot(e, e) < 1e-16) e = GlobeNet::vec(0, 1, 0);
	east = GlobeNet::unit(e);
	north = GlobeNet::cross(up, east);
}
Vec Mix(const Vec& a, double ka, const Vec& b, double kb) { return GlobeNet::vec(a.x * ka + b.x * kb, a.y * ka + b.y * kb, a.z * ka + b.z * kb); }

Vec OffPole(const Vec& p)
{
	if (fabs(p.z) <= kPole) return p;
	const double l = sqrt(p.x * p.x + p.y * p.y), k = sqrt(1 - kPole * kPole);
	const double z = p.z > 0 ? kPole : -kPole;
	return l > 1e-12 ? GlobeNet::vec(p.x / l * k, p.y / l * k, z) : GlobeNet::vec(k, 0, z);
}
// Where a step of the player's own ends. At the pole, and where it would pass the pole, it stops on the meridian it came on:
// beyond the pole north points back, and a pan held on would turn the picture over and over.
Vec ShortOfPole(const Vec& from, const Vec& to)
{
	const double l = sqrt(from.x * from.x + from.y * from.y);
	if ((fabs(to.z) <= kPole && from.x * to.x + from.y * to.y >= 0) || l < 1e-12) return OffPole(to);
	const double k = sqrt(1 - kPole * kPole) / l;
	return GlobeNet::vec(from.x * k, from.y * k, from.z + to.z > 0 ? kPole : -kPole);
}
// from p, dx east and dy north along the ground
Vec Move(const Vec& p, double dx, double dy)
{
	const double d = sqrt(dx * dx + dy * dy);
	if (d < 1e-9) return p;
	Vec e, n;
	Axes(p, e, n);
	const double a = d / s.radius;
	return GlobeNet::unit(Mix(p, cos(a), Mix(e, dx / d, n, dy / d), sin(a)));
}
double Angle(const Vec& a, const Vec& b)
{
	const Vec c = GlobeNet::cross(a, b);
	return atan2(sqrt(GlobeNet::dot(c, c)), GlobeNet::dot(a, b));
}
Vec Between(const Vec& a, const Vec& b, double k)
{
	const double t = Angle(a, b);
	if (t < 1e-9) return b;
	if (t > GlobeNet::PI - 1e-4)
	{
		// opposite places: every way is as short. Due east, which keeps clear of the poles
		if (k >= 1) return b;
		Vec e, n;
		Axes(a, e, n);
		return GlobeNet::unit(Mix(a, cos(k * t), e, sin(k * t)));
	}
	return GlobeNet::unit(Mix(a, sin((1 - k) * t), b, sin(k * t)));
}
// the middle of a plot: what a look at a plot sets
bool PlotCentre(double x, double y)
{
	double q, r, cx, cy;
	ToLattice(x, y, q, r);
	ToWorld(floor(q + 0.5), floor(r + 0.5), cx, cy);
	return fabs(cx - x) < 0.4 && fabs(cy - y) < 0.4;
}

// the ball's point of a flat place, and the globe's point of one of the ball
Vec Ball(double x, double y) { return GlobeFlat_Turned(Sphere(x, y), s.up, s.flat); }
Vec OfBall(const Vec& p) { return GlobeFlat_Turned(p, s.up, 1 / s.flat); }

void Bend(const float* v, double out[3])
{
	const Vec p = Ball(v[0], v[1]);
	const double k = s.ball + v[2];
	out[0] = s.tx + GlobeNet::dot(p, s.east) * k;
	out[1] = s.ty + GlobeNet::dot(p, s.north) * k;
	out[2] = GlobeNet::dot(p, s.up) * k - s.ball;
}

float* WINAPI Project(float* out, const float* v, const void* viewport, const float* proj, const float* view, const float* world)
{
	if (!s.on || !v || !out || view < s.view0 || view >= s.view0 + 64 || proj != s.proj) return s_project(out, v, viewport, proj, view, world);
	double b[3];
	Bend(v, b);
	const float f[3] = { (float)b[0], (float)b[1], (float)b[2] };
	s_project(out, f, viewport, proj, s.view0, world);
	// behind the globe: well off the screen, where the EXE hides it
	if (GlobeNet::dot(Ball(v[0], v[1]), s.eyeDir) < s.cosHorizon) out[0] = out[1] = -100000.0f;
	if (s.projected) s.projected(v, out);
	return out;
}

// The height field the terrain is made from: tiles of 16 x 16 heights, each either in a pool or the same all over.
struct Heights
{
	uint32_t w, h, across, pooled;
	const unsigned char* dir;
	const unsigned char* pool;
	double step, level;

	double operator()(const double p[3], double l) const
	{
		const Vec v = OfBall(Mix(Mix(s.east, p[0] / l, s.north, p[1] / l), 1, s.up, p[2] / l));
		double q, r;
		GlobeNet::fromSphere(s.n, v, q, r);
		const double Y = r + GlobeNet::MARGIN;
		int x = (int)floor(64.0 * (q + Y * 0.5) + 32.0) % (int)w;
		const int y = (int)floor(64.0 * Y + 128.0);
		if (x < 0) x += (int)w;
		if (y < 0 || y >= (int)h) return level;
		const unsigned char* const e = dir + (((uint32_t)y >> 4) * across + ((uint32_t)x >> 4)) * 8;
		const uint32_t what = *reinterpret_cast<const uint32_t*>(e + 4);
		uint16_t at = (uint16_t)what;
		if (!*reinterpret_cast<const uint16_t*>(e))
		{
			if (what >= pooled) return level;
			at = reinterpret_cast<const uint16_t*>(pool + what * 512)[(y & 15) * 16 + (x & 15)];
		}
		const double z = at * step;
		return z > level ? z : level;                    // the sea's bed lies lower than its surface
	}
};

// Where the line meets the ground, or false for the sky. Without a height field to read: the level the EXE asks for.
bool Meet(const double d[3], double level, double& t)
{
	int steps = 0;
	__try
	{
		const unsigned char* const g = s.heights;
		Heights h;
		h.w = Mem<uint32_t>((uintptr_t)g + VPCAM_GRID_SAMPLES_X);
		h.h = Mem<uint32_t>((uintptr_t)g + VPCAM_GRID_SAMPLES_Y);
		h.across = Mem<uint32_t>((uintptr_t)g + VPCAM_GRID_TILES_X);
		h.dir = Mem<const unsigned char*>((uintptr_t)g + VPCAM_GRID_TILE_DIR);
		h.pool = Mem<const unsigned char*>((uintptr_t)g + VPCAM_GRID_TILE_POOL);
		h.pooled = Mem<uint32_t>((uintptr_t)g + VPCAM_GRID_TILE_COUNT);
		h.step = s.step;
		h.level = level;
		if (g[VPCAM_GRID_READY] == 1 && h.w == 64u * GlobeNet::width(s.n) && h.h == 64u * (GlobeNet::height(s.n) + 4) &&
			h.across == h.w / 16 && h.dir && h.pool && h.step > 0 && h.step < 0.01)
		{
			LARGE_INTEGER a, b, f;
			QueryPerformanceCounter(&a);
			const bool met = GlobePick::FirstGround(s.eye, d, s.ball, level, 65535 * h.step, h, t, steps);
			QueryPerformanceCounter(&b);
			QueryPerformanceFrequency(&f);
			static uint32_t s_picks, s_steps;
			static double s_sum, s_worst;
			const double us = (b.QuadPart - a.QuadPart) * 1e6 / f.QuadPart;
			s_sum += us;
			if (us > s_worst) s_worst = us;
			if ((uint32_t)steps > s_steps) s_steps = steps;
			if (++s_picks == 200 || s_picks % 5000 == 0)
				s.log("globe camera: the ground under the mouse: %u times, %.1f us each, %.1f us and %u steps at most", s_picks, s_sum / s_picks, s_worst, s_steps);
			return met;
		}
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {}
	static bool s_told;
	if (!s_told) s.log("globe camera: LOUD: the height field is not where it should be: the mouse takes the ground as level");
	s_told = true;
	struct Level { double z; double operator()(const double*, double) const { return z; } } flat = { level };
	return GlobePick::FirstGround(s.eye, d, s.ball, level, level, flat, t, steps);
}

float* WINAPI Line(float* out, const float* plane, const float* p1, const float* p2)
{
	// the mouse, not the dragging of the map: that one compares two rays in this same frame and is fine on flat ground
	static const unsigned char kPick[4] = { 0xF3, 0x0F, 0x10, 0x0D };
	if (!s.on || memcmp(_ReturnAddress(), kPick, 4) != 0 || plane[0] != 0 || plane[1] != 0 || plane[2] != 1)
		return s_line(out, plane, p1, p2);
	const double h = -plane[3];
	// from the camera through whichever of the two points is farther from it: their order changes
	const double* o = s.eye;
	const double a1[3] = { p1[0] - s.tx - o[0], p1[1] - s.ty - o[1], p1[2] + s.ball - o[2] };
	const double a2[3] = { p2[0] - s.tx - o[0], p2[1] - s.ty - o[1], p2[2] + s.ball - o[2] };
	const bool first = a1[0] * a1[0] + a1[1] * a1[1] + a1[2] * a1[2] > a2[0] * a2[0] + a2[1] * a2[1] + a2[2] * a2[2];
	double d[3] = { first ? a1[0] : a2[0], first ? a1[1] : a2[1], first ? a1[2] : a2[2] };
	const double l = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	if (!(l > 0)) return s_line(out, plane, p1, p2);
	for (int i = 0; i < 3; ++i) d[i] /= l;
	// the EXE asks in every frame: the same line from the same place meets the same ground
	static struct { double eye[3], d[3], h, flat; Vec up; uint32_t map; float x, y; } s_last;
	if (s_last.map == s.maps && s_last.h == h && s_last.flat == s.flat && !memcmp(s_last.eye, o, sizeof(s_last.eye)) && !memcmp(s_last.d, d, sizeof(d)) && !memcmp(&s_last.up, &s.up, sizeof(Vec)))
	{
		out[0] = s_last.x; out[1] = s_last.y; out[2] = (float)h;
		return out;
	}
	memcpy(s_last.eye, o, sizeof(s_last.eye)); memcpy(s_last.d, d, sizeof(d));
	s_last.h = h; s_last.flat = s.flat; s_last.up = s.up; s_last.map = s.maps;
	double t;
	out[2] = (float)h;
	if (!Meet(d, h, t))
	{
		// the sky: north of the map's last row, where the EXE finds no plot
		out[0] = (float)s.tx;
		out[1] = (float)((64.0 * (GlobeNet::height(s.n) + 6) + 128.0) * s.sy - s.oy);
		s_last.x = out[0]; s_last.y = out[1];
		s.picked = -1;
		s.px = out[0]; s.py = out[1]; s.pz = h;
		return out;
	}
	const double x = o[0] + d[0] * t, y = o[1] + d[1] * t, z = o[2] + d[2] * t;
	const Vec p = OfBall(GlobeNet::unit(Mix(Mix(s.east, x, s.north, y), 1, s.up, z)));
	double q, r;
	GlobeNet::fromSphere(s.n, p, q, r);
	// the hex under it; beside a cut its cell may be stored across, then the cell's own middle stands for it
	int iq = (int)floor(q + 0.5), ir = (int)floor(r + 0.5);
	const int is = (int)floor(-q - r + 0.5);
	const double dq = fabs(iq - q), dr = fabs(ir - r), ds = fabs(is + q + r);
	if (dq > dr && dq > ds) iq = -ir - is;
	else if (dr > ds) ir = -iq - is;
	int cx, cy, turn, cq, cr;
	GlobeNet::canonical(s.n, iq, ir, cx, cy, turn);
	GlobeNet::toLattice(cx, cy, cq, cr);
	double wx, wy;
	if (cr == ir && (cq - iq) % (5 * s.n) == 0) ToWorld(q + (cq - iq), r, wx, wy);
	else ToWorld(cq, cr, wx, wy);
	out[0] = (float)wx;
	out[1] = (float)wy;
	s_last.x = out[0]; s_last.y = out[1];
	s.picked = 1;
	s.pick = p;
	s.px = out[0]; s.py = out[1]; s.pz = h;
	return out;
}

// A step of the mouse wheel takes the goal a part of the way to the ground under the mouse, or away from it. The place the
// EXE has for that ground is on the net and may lie across a cut, far from where it is on the globe. So the same part is
// gone on the globe. False: this move of the goal (dx, dy, and now at height z) is none of those. A look from far out at the
// very city the mouse is on goes that way too, but all of it: three notches in one frame go little more than half.
bool Zoomed(double dx, double dy, double z, Vec& to)
{
	if (!s.picked || fabs(z - s.gz) < 0.01 || !(s.gz - s.pz > 1)) return false;
	const double t = (s.gz - z) / (s.gz - s.pz);
	if (t > 0.7) return false;
	const double ex = WrapX(dx - t * (s.px - s.gx)), ey = dy - t * (s.py - s.gy);
	// a pan in the same frame, or a mouse that has just moved, may have added a little
	if (sqrt(ex * ex + ey * ey) > 4 + 0.25 * sqrt(dx * dx + dy * dy)) return false;
	to = s.goal;
	if (s.picked < 0) return true;                       // the sky: nothing to go to
	const double a = Angle(s.goal, s.pick) * t;
	GlobeKnown_Toward(to, s.pick, fmax(-1.2, fmin(1.2, a)));
	to = ShortOfPole(s.goal, to);
	return true;
}

// The EXE makes its shadow map's place out of the box of the ground in view, and does so once more when it draws, after
// that box was widened for the borders (GlobeCam_AfterViews). One map over the whole net would leave a city a few texels:
// where the widened box comes in, the shadows get the one the EXE had found.
bool OfWideBox(double v, double want) { return s.on && s.widened && fabs(v - want) < 0.01; }
float* WINAPI LookAt(float* out, const float* eye, const float* at, const float* up)
{
	if (at && eye && OfWideBox(at[0], (s.wide[0] + s.wide[2]) / 2) && OfWideBox(at[1], (s.wide[1] + s.wide[3]) / 2))
	{
		const float a[3] = { (s.box[0] + s.box[2]) / 2, (s.box[1] + s.box[3]) / 2, at[2] };
		const float e[3] = { eye[0] - at[0] + a[0], eye[1] - at[1] + a[1], eye[2] };
		return s_lookAt(out, e, a, up);
	}
	return s_lookAt(out, eye, at, up);
}
float* WINAPI Ortho(float* out, float l, float r, float b, float t, float zn, float zf)
{
	if (OfWideBox(r, (s.wide[2] - s.wide[0]) / 2) && OfWideBox(l, -r) && OfWideBox(fabs(t), (s.wide[3] - s.wide[1]) / 2) && OfWideBox(b, -t))
	{
		const float x = (s.box[2] - s.box[0]) / 2, y = (s.box[3] - s.box[1]) / 2 * (t < 0 ? -1 : 1);
		return s_ortho(out, -x, x, -y, y, zn, zf);
	}
	return s_ortho(out, l, r, b, t, zn, zf);
}

// The outlines of single tiles (highlight styles of type HexContour) are the only marks the EXE leaves out where they lie
// outside its window of the flat map; on the globe such tiles can be in the middle of the picture. For each style and each
// of its views it goes through a block of tiles, which it looks up by the view's number, an argument of its own. Right
// before that it makes a matrix with this function. So here the argument is set to one that leads to a block of ours: the
// tiles that are marked, in view 0; none in the view for the map's other side, whose tiles view 0 has now. Nothing the EXE's
// other threads read is changed.
struct Block { int32_t x0, y0, pad[6], x1, y1; };
static_assert(offsetof(Block, x1) == 0x20, "the EXE keeps the ends of its four views' blocks behind their starts");
struct Marks { BYTE a[0xB0]; int32_t wide, high; BYTE wraps, b[3]; const BYTE (*tile)[5]; };   // of one style; tile: on, colour; column by column
static_assert(offsetof(Marks, tile) == 0xBC, "marks of a style");

bool MarksCode(const BYTE* at, DWORD& block)
{
	static const BYTE view[] = { 0x8B, 0x8C, 0x24, 0x10, 0x02, 0x00, 0x00, 0x8B, 0x34, 0xCD };
	if (memcmp(at + 0x11, view, sizeof(view))) return false;
	static const BYTE y1[] = { 0x8B, 0x14, 0xCD }, x0[] = { 0x8B, 0x04, 0xCD }, y0[] = { 0x8D, 0x0C, 0xCD };
	if (memcmp(at + 0x1F, y1, 3) || memcmp(at + 0xCE, x0, 3) || memcmp(at + 0xE2, y0, 3)) return false;
	block = Mem<DWORD>((uintptr_t)at + 0xD1);
	return Mem<DWORD>((uintptr_t)at + 0xE5) == block + 4 && Mem<DWORD>((uintptr_t)at + 0x1B) == block + 0x20 &&
		Mem<DWORD>((uintptr_t)at + 0x22) == block + 0x24 && block % 8 == 0;
}
float* WINAPI Translation(float* out, float x, float y, float z)
{
	static const BYTE* s_at;                             // where the call for the marks returns to
	static DWORD s_block;
	const BYTE* const at = (const BYTE*)_ReturnAddress();
	const uintptr_t stack = (uintptr_t)_AddressOfReturnAddress() + 0x14;   // as the EXE has it once this returns
	if (s.on && (!s_at || at == s_at)) __try
	{
		DWORD block;
		if (!s_at && MarksCode(at, block)) { s_block = block; s_at = at; s.log("globe camera: outlines of tiles are drawn wherever they are"); }
		DWORD& view = Mem<DWORD>(stack + 0x210);
		const Marks& m = *Mem<const Marks*>(stack + 0x214);
		const int w = GlobeNet::width(s.n), h = GlobeNet::height(s.n);
		if (at == s_at && view < 4 && m.wide == w && m.high == h && m.tile)
		{
			alignas(8) static Block s_blocks[64];
			static volatile LONG s_next;
			Block& b = s_blocks[InterlockedIncrement(&s_next) & 63];
			b.x0 = b.y0 = b.x1 = b.y1 = 0;
			if (view == 0)
			{
				b.x0 = w; b.y0 = h;
				const BYTE (*t)[5] = m.tile;
				for (int i = 0; i < w; ++i)
					for (int j = 0; j < h; ++j, ++t)
						if ((*t)[0])
						{
							if (i < b.x0) b.x0 = i;
							b.x1 = i + 1;
							if (j < b.y0) b.y0 = j;
							if (j >= b.y1) b.y1 = j + 1;
						}
			}
			view = (DWORD)((intptr_t)((DWORD)&b - s_block) >> 3);
		}
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {}
	return s_move(out, x, y, z);
}

}  // namespace

using exe_import::FindSlot;
using exe_import::Put;

bool GlobeCam_Install(uintptr_t base, void (*log)(const char* fmt, ...))
{
	if (s_projectSlot) return true;
	__try
	{
		DWORD* a = FindSlot(base, "d3dx9_", "D3DXVec3Project");
		DWORD* b = FindSlot(base, "d3dx9_", "D3DXPlaneIntersectLine");
		if (!a || !b || !*a || !*b) { log("globe camera: import slots not found: the mouse and the flags stay flat"); return false; }
		s_project = (ProjectFn)*a;
		s_line = (LineFn)*b;
		if (!Put(a, (DWORD)&Project)) { log("globe camera: the import slots cannot be written"); return false; }
		if (!Put(b, (DWORD)&Line)) { Put(a, (DWORD)s_project); log("globe camera: the import slots cannot be written"); return false; }
		DWORD* const c = FindSlot(base, "d3dx9_", "D3DXMatrixLookAtRH");
		DWORD* const o = FindSlot(base, "d3dx9_", "D3DXMatrixOrthoOffCenterRH");
		if (c && o && *c && *o)
		{
			s_lookAt = (LookAtFn)*c;
			s_ortho = (OrthoFn)*o;
			if (Put(c, (DWORD)&LookAt)) s_lookAtSlot = c;
			if (Put(o, (DWORD)&Ortho)) s_orthoSlot = o;
		}
		DWORD* const m = FindSlot(base, "d3dx9_", "D3DXMatrixTranslation");
		if (m && *m)
		{
			s_move = (TranslationFn)*m;
			if (Put(m, (DWORD)&Translation)) s_moveSlot = m;
		}
		if (!s_moveSlot) log("globe camera: LOUD: outlines of tiles end at the EXE's window of the flat map");
		if (!s_lookAtSlot || !s_orthoSlot) log("globe camera: LOUD: the shadows of units and buildings stay without their place");
		s_projectSlot = a;
		s_lineSlot = b;
		log("globe camera: the mouse and the flags follow the globe");
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) { log("globe camera: exception 0x%08X at the import slots", GetExceptionCode()); return false; }
}

bool GlobeCam_On() { return s.on; }

bool GlobeCam_Place(const float place[3], double out[3], double eye[3], double middle[3], double back[3])
{
	if (!s.on) return false;
	Bend(place, out);
	eye[0] = s.tx + s.eye[0]; eye[1] = s.ty + s.eye[1]; eye[2] = s.eye[2] - s.ball;
	middle[0] = s.tx; middle[1] = s.ty; middle[2] = 0;
	for (int i = 0; i < 3; ++i) back[i] = s.cam[8 + i];
	return true;
}

bool GlobeCam_Invert(const double m[16], double out[16])
{
	double a[4][8];
	for (int i = 0; i < 4; ++i)
		for (int j = 0; j < 4; ++j) { a[i][j] = m[i * 4 + j]; a[i][4 + j] = i == j; }
	for (int c = 0; c < 4; ++c)
	{
		int p = c;
		for (int i = c + 1; i < 4; ++i) if (fabs(a[i][c]) > fabs(a[p][c])) p = i;
		if (fabs(a[p][c]) < 1e-12) return false;
		for (int j = 0; j < 8; ++j) { const double t = a[c][j]; a[c][j] = a[p][j]; a[p][j] = t; }
		const double k = 1 / a[c][c];
		for (int j = 0; j < 8; ++j) a[c][j] *= k;
		for (int i = 0; i < 4; ++i)
		{
			if (i == c) continue;
			const double f = a[i][c];
			for (int j = 0; j < 8; ++j) a[i][j] -= f * a[c][j];
		}
	}
	for (int i = 0; i < 4; ++i)
		for (int j = 0; j < 4; ++j) out[i * 4 + j] = a[i][4 + j];
	return true;
}

void GlobeCam_SlantShadow(const float m[16], float out[16])
{
	memmove(out, m, 64);
	if (!s.on) return;
	double a[16], b[16];
	for (int i = 0; i < 16; ++i) a[i] = out[i];
	// the light is what the matrix looks along; the net's own x, as it lies in the picture
	if (!GlobeCam_Invert(a, b) || fabs(b[10]) < 1e-12) return;
	double q, r;
	ToLattice(s.tx, s.ty, q, r);
	const Vec ahead = GlobeNet::toSphere(s.n, q + 0.01, r);
	const double e = GlobeNet::dot(ahead, s.east), n = GlobeNet::dot(ahead, s.north), l = sqrt(e * e + n * n);
	if (!(l > 1e-9)) return;
	const double x = b[8] / b[10], y = b[9] / b[10], cx = e / l, sx = n / l;
	const double dx = x - (cx * x + sx * y), dy = y - (cx * y - sx * x);
	for (int j = 0; j < 4; ++j) out[8 + j] = (float)(a[8 + j] + dx * a[j] + dy * a[4 + j]);
}

bool GlobeCam_SceneConstants(GlobeSceneConstants& c)
{
	memset(&c, 0, sizeof(c));
	if (!s.on) return false;
	// the view with its origin at the touching point, then the projection
	double v[16], p[16], u[16];
	for (int i = 0; i < 16; ++i) v[i] = s.view0[i];
	for (int j = 0; j < 4; ++j) v[12 + j] += s.tx * v[j] + s.ty * v[4 + j];
	for (int i = 0; i < 4; ++i)
		for (int j = 0; j < 4; ++j)
		{
			p[i * 4 + j] = 0;
			for (int k = 0; k < 4; ++k) p[i * 4 + j] += v[i * 4 + k] * s.proj[k * 4 + j];
		}
	if (!GlobeCam_Invert(p, u)) return false;
	for (int i = 0; i < 16; ++i) { c.proj[i] = (float)p[i]; c.unproj[i] = (float)u[i]; }
	double q, r;
	ToLattice(s.tx, s.ty, q, r);
	const double w = 5.0 * s.n;
	q -= floor(q / w) * w;
	c.latInt[0] = (float)floor(q);
	c.latInt[1] = (float)floor(r);
	c.latInt[2] = (float)s.n;
	c.latInt[3] = (float)s.ball;
	c.lat[0] = (float)(q - floor(q));
	c.lat[1] = (float)(r - floor(r));
	c.lat[2] = (float)(1 / (64.0 * s.sx));
	c.lat[3] = (float)(1 / (64.0 * s.sy));
	auto put = [](float* o, const Vec& a, double k) { o[0] = (float)a.x; o[1] = (float)a.y; o[2] = (float)a.z; o[3] = (float)k; };
	put(c.east, s.east, 0);
	put(c.north, s.north, 0);
	put(c.up, s.up, s.flat);
	const double l = sqrt(s.eye[0] * s.eye[0] + s.eye[1] * s.eye[1] + s.eye[2] * s.eye[2]);
	put(c.eyeDir, s.eyeDir, l > s.ball ? cos(acos(s.ball / l) + acos(s.ball / (s.ball + 90.0))) : -1);
	c.touch[0] = (float)s.tx;
	c.touch[1] = (float)s.ty;
	return true;
}

// How much of the overlay's picture the screen takes. There is some room around it: a tree at the screen's edge stands on
// ground beyond it. And the picture is laid on the ground a few frames later, when a gliding camera has gone on: the ground
// that has come into view by then must be in it already. So the room grows with the way of the last frames.
static float OverlayRoom(const float proj[16])
{
	const int BACK = 4;
	static struct { Vec up; double height; int n; } past[BACK];
	const double height = sqrt(s.eye[0] * s.eye[0] + s.eye[1] * s.eye[1] + s.eye[2] * s.eye[2]) - s.ball;
	double x[2] = {}, y[2] = {}, grown = 1;
	const auto& old = past[BACK - 1];
	bool seen = old.n == s.n && old.height > 1;
	for (int i = 0; i < 2 && seen; ++i)
	{
		const Vec p = i ? GlobeFlat_Turned(old.up, s.up, s.flat) : s.up;
		const double v[4] = { GlobeNet::dot(p, s.east) * s.ball, GlobeNet::dot(p, s.north) * s.ball, (GlobeNet::dot(p, s.up) - 1) * s.ball, 1 };
		double c[4] = {};
		for (int m = 0; m < 4; ++m) for (int k = 0; k < 4; ++k) c[k] += v[m] * proj[m * 4 + k];
		if (c[3] < 1) { seen = false; break; }
		x[i] = c[0] / c[3]; y[i] = c[1] / c[3];
	}
	// the ground before the camera passes faster than that in the middle of the view
	if (seen) grown = (1 + 2 * fmax(fabs(x[1] - x[0]), fabs(y[1] - y[0]))) * fmax(1, height / old.height);
	for (int i = BACK - 1; i > 0; --i) past[i] = past[i - 1];
	past[0].up = s.up; past[0].height = height; past[0].n = s.n;
	return (float)fmin(0.88, fmax(0.5, 0.97 / grown));
}

void GlobeCam_OverlayWindow(GlobeOverlayWindow& w, double& perX, double& perY, double& flatX, double& flatY)
{
	memset(&w, 0, sizeof(w));
	GlobeSceneConstants c;
	if (!GlobeCam_SceneConstants(c)) return;
	double q, r;
	ToLattice(s.tx, s.ty, q, r);
	w.n = s.n;
	w.q = (int)floor(q + 0.5);
	w.r = (int)floor(r + 0.5);
	ToWorld(w.q, w.r, flatX, flatY);
	perX = 1 / (64.0 * s.sx);
	perY = 1 / (64.0 * s.sy);
	const float room = OverlayRoom(c.proj);
	for (int i = 0; i < 16; ++i) w.proj[i] = c.proj[i] * (i % 4 < 2 ? room : 1);
	const float* axis[3] = { c.east, c.north, c.up };
	float* const to[3] = { w.east, w.north, w.up };
	for (int k = 0; k < 3; ++k) memcpy(to[k], axis[k], 12);
	w.up[3] = c.up[3];
	const float R = (float)s.ball;
	for (int j = 0; j < 4; ++j)
	{
		for (int i = 0; i < 3; ++i)
			for (int k = 0; k < 3; ++k) w.sphere[i * 4 + j] += R * axis[k][i] * w.proj[k * 4 + j];
		w.sphere[12 + j] = w.proj[12 + j] - R * w.proj[8 + j];
	}
	memcpy(w.eye, c.eyeDir, 12);
	const double l = sqrt(s.eye[0] * s.eye[0] + s.eye[1] * s.eye[1] + s.eye[2] * s.eye[2]);
	w.eye[3] = l > s.ball ? (float)(s.ball / l) : 1;
}

void GlobeCam_Uninstall()
{
	__try
	{
		if (s_projectSlot && *s_projectSlot == (DWORD)&Project) Put(s_projectSlot, (DWORD)s_project);
		if (s_lineSlot && *s_lineSlot == (DWORD)&Line) Put(s_lineSlot, (DWORD)s_line);
		if (s_lookAtSlot && *s_lookAtSlot == (DWORD)&LookAt) Put(s_lookAtSlot, (DWORD)s_lookAt);
		if (s_orthoSlot && *s_orthoSlot == (DWORD)&Ortho) Put(s_orthoSlot, (DWORD)s_ortho);
		if (s_moveSlot && *s_moveSlot == (DWORD)&Translation) Put(s_moveSlot, (DWORD)s_move);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {}
	s_projectSlot = s_lineSlot = s_lookAtSlot = s_orthoSlot = s_moveSlot = nullptr;
	s.on = false;
}

void GlobeCam_AfterViews(const float min[3], const float max[3])
{
	if (!s.on || !s.fresh) return;
	s.fresh = false;
	static bool s_told;
	__try
	{
		float* const lo = const_cast<float*>(s.view0) + VIEW_BOX_MIN;
		float* const hi = const_cast<float*>(s.view0) + VIEW_BOX_MAX;
		if (memcmp(lo, min, 12) || memcmp(hi, max, 12))
		{
			if (!s_told) s.log("globe camera: LOUD: the view's ground box is not where it should be: borders end at the net's edges");
			s_told = true;
			return;
		}
		s.box[0] = lo[0]; s.box[1] = lo[1]; s.box[2] = hi[0]; s.box[3] = hi[1];
		lo[0] = (float)-s.ox;
		lo[1] = (float)-s.oy;
		hi[0] = (float)(s.width - s.ox);
		hi[1] = (float)(64.0 * (GlobeNet::height(s.n) + 4) * s.sy - s.oy);
		s.wide[0] = lo[0]; s.wide[1] = lo[1]; s.wide[2] = hi[0]; s.wide[3] = hi[1];
		s.widened = true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {}
}

// Every third plot that is a tile of its own; a model stands within two plots of one of them.
bool GlobeCam_SeenBox(float box[4])
{
	if (!s.on || !s.proj) return false;
	struct Spot { float x, y; Vec p; };
	static Spot s_spots[(GlobeNet::MAX_N * 5 / 3 + 2) * (GlobeNet::MAX_N + 6)];
	static int s_count, s_n;
	static uint32_t s_map;
	const int step = 3;
	if (s_n != s.n || s_map != s.maps)
	{
		s_n = s.n; s_map = s.maps; s_count = 0;
		for (int y = 1; y < GlobeNet::height(s.n); y += step)
			for (int x = 1; x < GlobeNet::width(s.n); x += step)
			{
				int q, r, cx, cy, turn;
				GlobeNet::toLattice(x, y, q, r);
				GlobeNet::canonical(s.n, q, r, cx, cy, turn);
				GlobeNet::toLattice(cx, cy, q, r);
				double fx, fy;
				ToWorld(q, r, fx, fy);
				if (s_count == (int)(sizeof(s_spots) / sizeof(s_spots[0]))) return false;
				Spot& a = s_spots[s_count++];
				a.x = (float)fx; a.y = (float)fy;
				a.p = GlobeNet::toSphere(s.n, q, r);
			}
	}
	// how far around the globe from the middle of the view the ground can be in view at all
	const double room = 3 * 64, far_ = (Angle(s.up, s.eyeDir) + acos(s.cosHorizon < -1 ? -1 : s.cosHorizon)) / s.flat + room / s.radius;
	const double least = far_ < GlobeNet::PI ? cos(far_) : -2;
	const double eye[3] = { s.eye[0], s.eye[1], s.eye[2] };
	const double kx = room * sqrt(1.0 + (double)s.proj[0] * s.proj[0]), ky = room * sqrt(1.0 + (double)s.proj[5] * s.proj[5]);
	bool any = false;
	for (int i = 0; i < s_count; ++i)
	{
		const Spot& a = s_spots[i];
		if (GlobeNet::dot(a.p, s.up) < least) continue;
		const Vec p = GlobeFlat_Turned(a.p, s.up, s.flat);
		const double d[3] = { GlobeNet::dot(p, s.east) * s.ball - eye[0], GlobeNet::dot(p, s.north) * s.ball - eye[1], GlobeNet::dot(p, s.up) * s.ball - eye[2] };
		// along the camera's right, up and back
		const double r = d[0] * s.cam[0] + d[1] * s.cam[1] + d[2] * s.cam[2], u = d[0] * s.cam[4] + d[1] * s.cam[5] + d[2] * s.cam[6];
		const double w = -(d[0] * s.cam[8] + d[1] * s.cam[9] + d[2] * s.cam[10]);
		if (w < -room || fabs(r * s.proj[0]) > w + kx || fabs(u * s.proj[5]) > w + ky) continue;
		if (!any) { box[0] = box[2] = a.x; box[1] = box[3] = a.y; any = true; }
		if (a.x < box[0]) box[0] = a.x;
		if (a.x > box[2]) box[2] = a.x;
		if (a.y < box[1]) box[1] = a.y;
		if (a.y > box[3]) box[3] = a.y;
	}
	if (!any) return false;
	const float more = 64.0f * step;
	box[0] -= more; box[1] -= more; box[2] += more; box[3] += more;
	return true;
}

// The ambient sound asks the game about every plot in view, once a second and each time that rectangle changes. In view on the
// globe can be many times the net: it gets the ground around the middle of the picture. The EXE hands one snapshot of its
// views to all who listen; its plots are four views of x, y, first the least, then the most.
void GlobeCam_SoundPlots(int32_t* least, int32_t* most, uint32_t views)
{
	if (!s.on || views < 1 || views > 4) return;
	const int wide = 13, high = 10, map = (int)(s.width / 64 + 0.5);
	const int x = (int)floor((s.tx + s.ox) / 64), y = (int)floor((s.ty + s.oy) / (64 * s.sy));
	for (int v = 0; v < 4; ++v)
	{
		// the view of a copy of the map counts a map's width farther out, to one side or the other: it must add nothing
		const int away = v ? map : 0;
		least[2 * v] = x - wide + away;
		most[2 * v] = x + wide - away;
		least[2 * v + 1] = y - high;
		most[2 * v + 1] = y + high;
	}
}

// Where the player listens from: the camera's place and the way it looks, six floats of the sound system. The EXE takes the
// second from its view matrix along the camera's upward axis, which is the way it looks only at 45 degrees: a steeper camera
// would listen to the ground behind the horizon.
void GlobeCam_Ear(float* ear)
{
	if (!s.on || !ear) return;
	__try
	{
		const float l = ear[3] * ear[3] + ear[4] * ear[4] + ear[5] * ear[5];
		if (!(l > 0.98f && l < 1.02f)) return;                    // not set yet, or not what it is taken for
		ear[0] = (float)(s.tx + s.eye[0]);
		ear[1] = (float)(s.ty + s.eye[1]);
		ear[2] = (float)(s.eye[2] - s.ball);
		for (int i = 0; i < 3; ++i) ear[3 + i] = -s.cam[8 + i];
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {}
}

// What the EXE leaves out (effects, smoke) it leaves out by the sides of its views, but what stands beside the camera on the
// globe can be far away on the net: nothing is outside them. Before the EXE hands its views on, which copies them.
static void OpenSides(float* side, void (*log)(const char* fmt, ...))
{
	static bool s_told;
	for (int i = 0; i < 24; ++i)
	{
		const float* const p = side + 4 * i;
		const float l = p[0] * p[0] + p[1] * p[1] + p[2] * p[2];
		if (l == 0 || (l > 0.99f && l < 1.01f)) continue;        // 0: a view not in use
		if (!s_told) log("globe camera: LOUD: the view's sides are not where they should be: effects beside the net's cuts can be missing");
		s_told = true;
		return;
	}
	// Just clear of the map, no farther: the EXE makes the ground in view out of these sides, and what it does for every plot
	// of that ground (the ambient sound asks each one) must stay within the map.
	const double lo[3] = { -s.ox, -s.oy, -100 };
	const double hi[3] = { s.width - s.ox, 64.0 * (GlobeNet::height(s.n) + 4) * s.sy - s.oy, 300 };
	for (int i = 0; i < 24; ++i)
	{
		float* const p = side + 4 * i;
		if (p[0] == 0 && p[1] == 0 && p[2] == 0) continue;
		double nearest = 0;
		for (int k = 0; k < 3; ++k) nearest += p[k] * (p[k] > 0 ? lo[k] : hi[k]);
		if (p[3] < 64 - nearest) p[3] = (float)(64 - nearest);
	}
}

// Not before the EXE has made its shadow map's place out of the same sides: opened, one map would be spread over the globe.
void GlobeCam_OpenSides(float* snap, uint32_t floats)
{
	if (!s.on || !s.view0) return;
	__try
	{
		float* const own = const_cast<float*>(s.view0) + VIEW_PLANES;
		static uint32_t s_at;                                     // where the snapshot has them
		if (!s_at || memcmp(snap + s_at, own, 96 * 4))
		{
			s_at = 0;
			for (uint32_t i = 1; i + 96 <= floats && !s_at; ++i)
				if (!memcmp(snap + i, own, 96 * 4)) s_at = i;
			static bool s_told;
			if (!s_told) s.log("globe camera: %sthe views' sides are at 0x%X of the snapshot", s_at ? "" : "LOUD: not found: ", s_at * 4);
			s_told = true;
		}
		OpenSides(own, s.log);
		if (s_at) memcpy(snap + s_at, own, 96 * 4);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {}
}

// The EXE looks down at its map at 45 degrees. On a globe that shows much of the ground that curves away, so the camera
// stands steeper there, at the player's angle for the zoom. The EXE turns and moves the camera it has and never sets the
// slope again: what is written stays until the zoom or the angles change.
static const double kFlatSlope = 45.0;
static bool Tilt(float* m, float* view, double degrees)
{
	const double a = degrees * GlobeNet::PI / 180, sn = sin(a), cs = cos(a);
	if (fabs(m[10] - sn) < 1e-4 && fabs(sqrt((double)m[8] * m[8] + (double)m[9] * m[9]) - cs) < 1e-4) return false;
	const double l = sqrt((double)m[0] * m[0] + (double)m[1] * m[1]);
	if (!(l > 0.5)) return false;
	const double rx = m[0] / l, ry = m[1] / l;
	const double axes[3][3] = { { rx, ry, 0 }, { -ry * sn, rx * sn, cs }, { ry * cs, -rx * cs, sn } };   // right, up, back
	for (int i = 0; i < 3; ++i)
		for (int j = 0; j < 3; ++j) { m[i * 4 + j] = (float)axes[i][j]; view[j * 4 + i] = (float)axes[i][j]; }
	return true;
}

// How far out the camera may go. Beyond the EXE's own limit it rises until it stands straight above and the whole globe is in
// view. The limit and the far plane are plain numbers in the view state; the EXE's own come back with the next flat map.
static float s_ownMax, s_ownFar;
static double ZoomHeight(double level) { return 50.0 * exp(0.15 * level); }
static void Reach(const GlobeCamEnv& e, bool farView)
{
	float& top = Mem<float>(e.gvs + GVS_ZOOM_MAX);
	float& end = Mem<float>(e.gvs + VPCAM_GVS_FAR);
	if (!farView)
	{
		if (s_ownMax > 0) { top = s_ownMax; end = s_ownFar; e.log("globe camera: the zoom ends where it did"); }
		s_ownMax = 0;
		return;
	}
	if (s_ownMax > 0 && top > s_ownMax) return;
	if (!(top > 5 && top < 40) || !(end > 100 && end < 100000)) return;
	s_ownMax = top;
	s_ownFar = end;
	const double R = GlobeNet::radius(e.n), half = atan(1.0 / e.proj[5]), away = 1.16 * R / sin(half);
	const double level = log((away - R) / 50.0) / 0.15;
	top = (float)(level > s_ownMax + 2 ? level : s_ownMax + 2);
	const double depth = 1.15 * (ZoomHeight(top) + R);
	if (depth > end) end = (float)depth;
	e.log("globe camera: the whole globe can be seen, zoom to %.2f instead of %.2f, far plane %.0f", top, s_ownMax, end);
}
// The angle for a height of the camera. zoom: 0 at the closest, 1 at the EXE's own farthest, more on the way out to the
// whole globe, where the camera ends straight above.
static double Slope(const GlobeCamEnv& e, double height, double& zoom)
{
	const double low = Mem<float>(e.gvs + GVS_ZOOM_MIN), top = Mem<float>(e.gvs + GVS_ZOOM_MAX);
	const double own = s_ownMax > 0 ? s_ownMax : top, level = height > 1 ? log(height / 50.0) / 0.15 : low;
	zoom = own > low ? (level - low) / (own - low) : 1;
	const double slope = e.slope > 0 ? e.slope : GlobeAngle_At(e.angles, zoom);
	if (!(s_ownMax > 0) || !(top > own)) return slope;
	double k = (level - own) / (top - own);
	k = k < 0 ? 0 : k > 1 ? 1 : k;
	return slope + (90.0 - slope) * k * k * (3 - 2 * k);
}

void GlobeCam_OnViews(const GlobeCamEnv& e)
{
	const int n = e.n;
	if (n < GlobeNet::MIN_N || n > GlobeNet::MAX_N || e.samplesX != 64u * GlobeNet::width(n) || e.samplesY != 64u * (GlobeNet::height(n) + 4))
	{
		if (s.on)
		{
			// the next map may be flat: the EXE's own slope again, over the same place
			float* const m = &Mem<float>(e.gvs + VPCAM_GVS_CAMWORLD);
			float* const from[2] = { m + 12, &Mem<float>(e.gvs + GVS_GOAL) };
			const double ox = m[8] / m[10], oy = m[9] / m[10];
			if (m[10] > 0.05f && Tilt(m, e.view0, kFlatSlope))
			{
				for (int i = 0; i < 2; ++i)
				{
					from[i][0] += (float)((m[8] / m[10] - ox) * from[i][2]);
					from[i][1] += (float)((m[9] / m[10] - oy) * from[i][2]);
				}
				for (int c = 0; c < 3; ++c)
					e.view0[12 + c] = (float)-((double)m[12] * m[c * 4] + (double)m[13] * m[c * 4 + 1] + (double)m[14] * m[c * 4 + 2]);
			}
			Reach(e, false);
			e.log("globe camera: off");
		}
		*e.look = 0;
		s.on = false;
		return;
	}
	s.sx = e.grid[0]; s.sy = e.grid[1]; s.ox = e.grid[3]; s.oy = e.grid[4];
	s.width = 64.0 * GlobeNet::width(n) * s.sx;
	s.heights = reinterpret_cast<const unsigned char*>(e.grid) - VPCAM_GRID_SX;
	s.step = e.grid[2] / 255.0;
	s.view0 = e.view0;
	s.log = e.log;
	s.projected = e.projected;
	s.proj = e.proj;
	float* pos = &Mem<float>(e.gvs + GVS_POSITION);
	float* goal = &Mem<float>(e.gvs + GVS_GOAL);
	const float* back = &Mem<float>(e.gvs + GVS_BACK);
	if (!(back[2] > 0.05f)) { s.on = false; return; }        // a view that never meets the ground
	double lx = back[0] / back[2], ly = back[1] / back[2];
	const double ax = pos[0] - lx * pos[2], ay = pos[1] - ly * pos[2];
	const double gx = goal[0] - lx * goal[2], gy = goal[1] - ly * goal[2];

	if (!s.on || s.n != n)
	{
		s.n = n;
		s.radius = GlobeNet::radius(n);
		s.at = OffPole(Sphere(ax, ay));
		s.goal = OffPole(Sphere(gx, gy));
		s.on = true;
		s.maps++;
		s.since = GetTickCount();
		s.mx = s.my = 0;
		s.picked = 0;
		e.log("globe camera: on, GP(%d,0), radius %.1f", n, s.radius);
	}
	else
	{
		const double dx = WrapX(gx - s.gx), dy = gy - s.gy, d = sqrt(dx * dx + dy * dy);
		const bool nothing = !e.known || e.known->state == GLOBE_KNOWN_NOTHING;
		if (!nothing) s.since = GetTickCount();
		if (d > 0.02)
		{
			// A pan goes on in its direction frame after frame, and one of its steps may end on the middle of a plot by chance.
			const double m = sqrt(s.mx * s.mx + s.my * s.my);
			const bool pan = m > 0.02 && dx * s.mx + dy * s.my > 0.99 * d * m;
			Vec to;
			const bool zoom = Zoomed(dx, dy, goal[2], to);
			const bool place = !zoom && d > 40 && !pan && PlotCentre(gx, gy);
			if (zoom)
			{
				static bool s_told;
				if (!s_told) s.log("globe camera: the wheel goes by the ground under the mouse, %.0f units on the net", d);
				s_told = true;
			}
			else if (d > kJump || place) { to = OffPole(Sphere(gx, gy)); s.jumps++; }
			else { to = ShortOfPole(s.goal, Move(s.goal, dx, dy)); s.moves++; }
			// A look at a tile goes wherever that is; the player's own moves end near what they know, one tile past it as on
			// a flat map. For a moment that may be missing, after a load or while another player takes over: then the camera
			// waits. If it stays away there is no limit at all.
			const bool free_ = place || (nothing && (d > kJump || GetTickCount() - s.since > 2000));
			s.goal = free_ ? to : e.known ? GlobeKnown_Kept(*e.known, s.goal, to, 64.0 / s.radius) : s.goal;
		}
		s.mx = d > 0.02 ? dx : 0;
		s.my = d > 0.02 ? dy : 0;
		// how much of its way to the goal the EXE let the camera go
		const double vx = WrapX(gx - s.ax), vy = gy - s.ay, w = vx * vx + vy * vy;
		const double ex = WrapX(ax - s.ax), ey = ay - s.ay;
		double k = w > 1e-6 ? (ex * vx + ey * vy) / w : 1;
		k = k < 0 ? 0 : k > 1 ? 1 : k;
		if (ex * ex + ey * ey > 1e-8 || w <= 1e-6) s.at = Between(s.at, s.goal, k);
	}

	Reach(e, e.farView);
	double zoom;
	const bool tilted = Tilt(&Mem<float>(e.gvs + VPCAM_GVS_CAMWORLD), e.view0, Slope(e, pos[2], zoom));
	*e.look = GlobeLook_Pack(atan2((double)back[2], sqrt((double)back[0] * back[0] + (double)back[1] * back[1])) * 180 / GlobeNet::PI, zoom);
	lx = back[0] / back[2];
	ly = back[1] / back[2];

	// back to the net: the camera at its point, the goal as far and in the direction it really is. Short of half the map's
	// width, though: farther out the shorter way on the net is the other way around
	double nx, ny;
	Flat(s.at, nx, ny);
	Axes(s.at, s.east, s.north);
	const double a = fmin(Angle(s.at, s.goal) * s.radius, 0.45 * s.width);
	double hx = nx, hy = ny;
	if (a > 0.01)
	{
		const double te = GlobeNet::dot(s.goal, s.east), tn = GlobeNet::dot(s.goal, s.north), tl = sqrt(te * te + tn * tn);
		if (tl > 1e-9) { hx += a * te / tl; hy += a * tn / tl; }
	}
	if (tilted || fabs(nx - ax) > 0.01 || fabs(ny - ay) > 0.01)
	{
		pos[0] = (float)(nx + lx * pos[2]);
		pos[1] = (float)(ny + ly * pos[2]);
	}
	if (tilted || fabs(hx - gx) > 0.01 || fabs(hy - gy) > 0.01)
	{
		goal[0] = (float)(hx + lx * goal[2]);
		goal[1] = (float)(hy + ly * goal[2]);
	}
	s.ax = pos[0] - lx * pos[2]; s.ay = pos[1] - ly * pos[2];
	s.gx = goal[0] - lx * goal[2]; s.gy = goal[1] - ly * goal[2]; s.gz = goal[2];
	float* box = &Mem<float>(e.gvs + GVS_BOX);
	box[0] = box[2] = -1e6f;
	box[1] = box[3] = 1e6f;

	// the view the EXE computed from the old position: the same turn, the new place
	const float* m = &Mem<float>(e.gvs + VPCAM_GVS_CAMWORLD);
	for (int c = 0; c < 3; ++c)
		e.view0[12 + c] = (float)-((double)pos[0] * m[c * 4] + (double)pos[1] * m[c * 4 + 1] + (double)pos[2] * m[c * 4 + 2]);


	// this frame's place of the sphere, for the mouse and the flags; the same as the renderer takes from this view
	s.tx = s.ax; s.ty = s.ay;
	s.up = Sphere(s.tx, s.ty);
	Axes(s.up, s.east, s.north);
	const double larger = GlobeFlat_Factor(e.angles.flatter / 100.0, pos[2], s.radius);
	s.ball = s.radius * larger;
	s.flat = 1 / larger;
	const double cx = pos[0] - s.tx, cy = pos[1] - s.ty, cz = pos[2] + s.ball, cl = sqrt(cx * cx + cy * cy + cz * cz);
	s.eye[0] = cx; s.eye[1] = cy; s.eye[2] = cz;
	memcpy(s.cam, m, sizeof(s.cam));
	s.fresh = true;
	s.eyeDir = GlobeNet::unit(Mix(Mix(s.east, cx, s.north, cy), 1, s.up, cz));
	// a mark shows while its tile does: up to the tile's middle being half a tile behind the horizon. How high the mark
	// stands does not count, or marks of hidden tiles hang in the sky and over nearer ground
	const double rise = 40.0 / s.ball;
	s.cosHorizon = cl > s.ball ? cos(acos(s.ball / cl) + rise) : -1;
}
