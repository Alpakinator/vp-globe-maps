// globe_hlsl.h - the globe's net in shader form, for the server's programs (render/src/globe) and the compositor's
// (shell/composite/globe_overlay.cpp).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// GlobeFlat_Turned (globe_flat.h): p with its angle from `up` times f
#define GLOBEHLSL_TURNED R"(
float3 turned(float3 p, float3 up, float f) {
    if (f == 1) return p;
    const float c = dot(p, up);
    const float3 e = p - up * c;
    const float s = length(e);
    if (s < 1e-7) return p;
    const float t = atan2(s, c) * f;
    return e * (sin(t) / s) + up * cos(t);
}
)"

namespace globehlsl {

static const char kConstants[] = R"(
cbuffer Globe : register(b0) {
    row_major float4x4 cUnproj;    // clip -> offset from the touching point (x, y), height, 1
    row_major float4x4 cProj;      // the same space, bent -> clip
    float4 cLatInt;                // whole part of the touching point's lattice place (q, r); N; the ball's radius
    float4 cLat;                   // its fraction; lattice units per world unit in x and y
    float4 cEast, cNorth, cUp;     // the sphere's axes at the touching point; cUp.w: an angle on the ball per one on the globe (globe_flat.h)
    float4 cEyeDir;                // the sphere point under the camera; w the horizon's cosine
    float4 cEyeAt;                 // the camera in the bent space
    float4 cTouch;                 // the touching point in the world, x y; z whole turns to the map's own q; w the sea's height (the overlay: 1 for the ring)
    float4 cSeen;                  // the fog mask's u and v from an offset: x scale, x shift, y scale, y shift
    float4 cSeen2;                 // x: one time around the map in u, 0 without a mask
};
)";

// resolve() and toSphere() are CvGlobeNet.h's, in shader form; keep the two alike.
static const char kNet[] = GLOBEHLSL_TURNED R"(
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

// What the player has never seen is not there: clouds hide it from above only, and a globe is looked at from the side too.
// Its ground lies level at the sea's height and nothing stands on it. The mask is the one the clouds are drawn with: 1 on a
// seen tile, less and less outside of it. For kMain with FOG 1 (the ground) or 2 (what stands on it), and for kShadow.
static const char kSeen[] = R"(
Texture2D tSeen : register(t0);
SamplerState sSeen : register(s0);
float seen(float2 at) {
    if (cSeen2.x == 0) return 1;
    float2 uv = at * cSeen.xz + cSeen.yw;
    uv.x -= floor(uv.x / cSeen2.x) * cSeen2.x;
    return saturate((tSeen.SampleLevel(sSeen, uv, 0).x - 0.6) / 0.35);
}
float seen(float4 clip) { const float4 w = mul(clip, cUnproj); return seen(w.xy / w.w); }
float high(float4 clip) { const float4 w = mul(clip, cUnproj); return w.z / w.w; }
// The clouds end at 51 (cloud.cpp) and the game shows what flies over them: planes at 90, a nuclear missile at 160.
bool unseen(float4 a, float4 b, float4 c) { return max(seen(a), max(seen(b), seen(c))) == 0 && min(high(a), min(high(b), high(c))) < 70; }
)";

// Macros: V the program's outputs, POS its position; GROUND, MAXV; OVERLAY 1 for the overlay's target;
// SCREEN 1 for draws that may be no part of the world (MAXV 24, and V mixed(V, V, V, float3 weights));
// SINK 1 with GROUND for the ice; VEIL 1 with GROUND for large triangles that are seen through (it needs
// V part(V a, V b, float t), the way from a to b).
static const char kMain[] = R"(
struct O {
    V v;
#if LIT
    float4 lx : GLOBELIGHT0; float4 ly : GLOBELIGHT1; float4 lz : GLOBELIGHT2;
#endif
#if SEAM
    float3 fade : GLOBEFADE0;
#endif
#if !SCREEN
    float4 cut : SV_ClipDistance0;                       // the game's own programs may have one themselves
#endif
};

struct P {
    float2 lat; float3 on; float4 pos; float front;
#if LIT
    float4 lx, ly, lz;             // xyz: a direction in the middle of the view -> the same light on the ground there; w: the camera as if all ground were flat
#endif
};

#if LIT
// One sun, far away, that stands still over the picture: its light comes from the same side on all ground in view, and as
// high as on a flat map. By the globe's own curve it would stand lower and lower toward the far side, which would be dark;
// CURVE is the share of that which is let through. The game's shallow water is glaring in a light only a little lower.
static const float CURVE = 0;
float3 sunward(float3 v, float3 on) {
    const float3 a = cross(cUp.xyz, on);
    const float s = length(a), c = dot(cUp.xyz, on);
    float3 r = v;
    if (s > 1e-5) {
        const float t = -(1 - CURVE) * atan2(s, c);
        const float3 k = a / s;
        r = v * cos(t) + cross(k, v) * sin(t) + k * dot(k, v) * (1 - cos(t));
    }
    return float3(dot(r, cEast.xyz), dot(r, cNorth.xyz), dot(r, cUp.xyz));
}
#endif

float2 lattice(float3 p) {
    float2 s = p.xy * cLat.zw;
    return cLatInt.xy + (cLat.xy + float2(s.x - 0.5 * s.y, s.y));
}

#if SINK
// The game breaks its ice into floes on the flat net, so the two sides of a cut have other floes and a cut through them
// shows. Each side's go on past the cut there and dive into the sea, and the two meet as floes do. x, y: how far within
// the cuts a corner is, in tiles; negative beyond one.
static const float REACH = 0.45;
float sunk(float e, float f) { return 70 * max(0, -min(e, f)); }
// what is under water shows through it: right within the cuts, not beyond
float afloat(float4 clip, float e, float f) {
    const float4 w = mul(clip, cUnproj);
    return w.z / w.w - sunk(e, f) - cTouch.w + 400 * max(0, min(e, f));
}
#endif

// at: the flat place; lat: where its ground is on the net; east: a short step there
P place(float3 at, float2 lat, float2 east, float strip, bool given, float down) {
    P p;
    p.front = 1;
    p.lat = lat;
    p.on = turned(toSphereOf(p.lat, cLatInt.z, strip, given), cUp.xyz, cUp.w);
    float k = cLatInt.w + at.z - down;
#if SEAM
    k += 0.6;                                            // over the ground of the other side
#endif
    float3 b = float3(dot(p.on, cEast.xyz) * k, dot(p.on, cNorth.xyz) * k, dot(p.on, cUp.xyz) * k - cLatInt.w);
    p.pos = mul(float4(b, 1), cProj);
#if LIT
    const float3 ahead = turned(toSphereOf(p.lat + east, cLatInt.z, strip, given), cUp.xyz, cUp.w);
    const float3 x = normalize(ahead - p.on * dot(ahead, p.on)), y = cross(p.on, x);
    const float3 d = cEyeAt.xyz - b, w3 = d.x * cEast.xyz + d.y * cNorth.xyz + d.z * cUp.xyz;
    const float3 eye = at + float3(cTouch.xy, 0) + float3(dot(w3, x), dot(w3, y), dot(w3, p.on));
    p.lx = float4(sunward(x, p.on), eye.x);
    p.ly = float4(sunward(y, p.on), eye.y);
    p.lz = float4(sunward(p.on, p.on), eye.z);
#endif
    return p;
}

P place(float4 clip, float strip, bool given, float down) {
    const float4 w = mul(clip, cUnproj);
    float3 at = w.xyz / w.w;
#if FOG == 1
    at.z = lerp(cTouch.w, at.z, seen(at.xy));
#endif
    P p = place(at, lattice(at), float2(0.02, 0), strip, given, down);
#if OVERLAY
    p.pos.z = clip.z * p.pos.w;                          // the order of the overlay's layers
    p.front = dot(p.on, cEyeDir.xyz) - cEyeDir.w;        // what lies beyond the horizon falls on what is before it
#endif
    return p;
}

#if SCREEN || OVERLAY
float3 flatly(float4 clip) { const float4 w = mul(clip, cUnproj); return w.xyz / w.w; }
// a place at the way (to) from the sphere point on, whose east and north are x and y
P beside(float3 on, float3 x, float3 y, float2 to, float height) {
    P p;
    const float l = length(to), t = l / (cLatInt.w * cUp.w), k = cLatInt.w + height;   // the angle on the globe itself
    p.lat = 0;
    p.front = 1;
    p.on = turned(l > 0 ? on * cos(t) + (x * to.x + y * to.y) / l * sin(t) : on, cUp.xyz, cUp.w);
    p.pos = mul(float4(dot(p.on, cEast.xyz) * k, dot(p.on, cNorth.xyz) * k, dot(p.on, cUp.xyz) * k - cLatInt.w, 1), cProj);
    return p;
}
#endif

P place(float4 clip, float strip, bool given) { return place(clip, strip, given, 0); }

#if !GROUND && !SEAM && !OVERLAY
// A corner of a thing beside a cut; m, k: the middle of its triangle, seen from the north, and the polar triangle that one
// is on. On a tile with five sides the gap begins in the tile's own middle, and at a pole the net is such a gap too: a sixth
// of what stands around that middle has no ground of its own, and a ship over the gap would be torn along it. There that
// sixth is drawn together onto the ground at the two cuts, and the sixths beside it make room. So it is up to 0.45 of a tile
// from the middle; from 0.65 on, where the neighbours stand, all is where the net has it.
P stand(float4 clip, float2 lat, float2 m, float k, bool north) {
    const float N = cLatInt.z;
    const float row = m.y > 2.5 * N ? 3 * N : 2 * N, q = N * round((m.x + 0.5 * (m.y - row)) / N);
    const float2 h = north ? lat : float2(-lat.x, 3 * N - lat.y);
    const float2 v = float2(h.x - q + 0.5 * (h.y - row), 0.8660254 * (h.y - row));   // from that middle; the gap's middle is up
    const float l = length(v);
    float2 to = lat, east = float2(0.02, 0);
    if (l < 0.65) {
        float side = m.x - q + 0.5 * (m.y - row) < 0 ? -1 : 1;
        float off = side * atan2(v.x, l > 0 ? v.y : 1);  // from the gap's middle
        if (off < -PI / 6) {                             // well on the other side of it: as its own side has it
            side = -side;
            off = -off;
        }
        if (row < 2.5 * N) k = q / N - (side < 0 ? 1 : 0);
        float sn, cs;
        sincos(side * max(0, PI / 6 - off / 3) * (1 - smoothstep(0.45, 0.65, l)), sn, cs);
        to.y = (v.y * cs - v.x * sn) / 0.8660254;
        to.x = v.x * cs + v.y * sn - 0.5 * to.y;
        to += float2(q, row);
        if (!north) to = float2(-to.x, 3 * N - to.y);
        east = 0.02 * float2(cs + 0.5 * sn / 0.8660254, -sn / 0.8660254);
    }
    const float4 w = mul(clip, cUnproj);
    return place(w.xyz / w.w, to, east, k, true, 0);
}
#endif

#if GRID
// The grid's picture is one hexagon, and its six sides are not alike: two are a third thicker. On the flat map each side
// runs one way everywhere and it hardly shows; across a cut a line would go on as another side and change its width halfway.
// So all sides of a tile take the same one, the upright, which is alike left and right. One corner of the mesh belongs to
// two sides, so the picture is turned triangle by triangle: each lies within one side's sixth.
static float2x2 sGrid = float2x2(1, 0, 0, 1);
void side(float2 a, float2 b, float2 c, float2 pa, float2 pb, float2 pc) {
    // the tile's middle, in lattice steps
    const float2 m = (a + b + c) / 3;
    float3 h = float3(m, -m.x - m.y), n = round(h), d = abs(n - h);
    if (d.x > d.y && d.x > d.z) n.x = -n.y - n.z; else if (d.y > d.z) n.y = -n.x - n.z;
    a -= n.xy; b -= n.xy; c -= n.xy;
    // a step along r goes half a column aside; upright sides, columns one unit apart
    a = float2(a.x + 0.5 * a.y, 0.8660254 * a.y); b = float2(b.x + 0.5 * b.y, 0.8660254 * b.y); c = float2(c.x + 0.5 * c.y, 0.8660254 * c.y);
    const float2 o = a + b + c;
    float sn, cs;
    sincos(-round(atan2(o.y, o.x) / 1.0471976) * 1.0471976, sn, cs);
    // how much wider than high the picture lies on the tile
    const float2 lies = (abs(pa - 0.5) + abs(pb - 0.5) + abs(pc - 0.5)) / max(abs(a) + abs(b) + abs(c), 1e-6);
    const float2 flip = float2(1, dot(float3(a.y, b.y, c.y), float3(pa.y, pb.y, pc.y) - 0.5) < 0 ? -1 : 1) * lies;
    sGrid = float2x2(cs, -sn * flip.x / flip.y, sn * flip.y / flip.x, cs);
}
#endif

// One corner as it is handed on. Only main() writes to the stream: Wine's shader compiler (since vkd3d of late 2026) refuses
// a stream that a function takes, when it is called in a branch.
O made(V v, P p, float4 cut, float3 fade) {
    O o;
    o.v = v;
#if GRID
    o.v.m2.xy = 0.5 + mul(sGrid, v.m2.xy - 0.5);
#endif
#ifdef MASKED
    if (cSeen.x != 0) o.v.MASKED = (v.WORLD.xy - cTouch.xy) * cSeen.xz + cSeen.yw;   // its place in the mask of the whole map
#endif
    o.v.POS = p.pos;
#if LIT
    o.lx = p.lx;
    o.ly = p.ly;
    o.lz = p.lz;
#endif
#if SEAM
    o.fade = fade;
#endif
#if !SCREEN
    o.cut = cut;
#endif
    return o;
}

#if VEIL
// One side's part of a triangle the cut goes through; h: how far on that side each corner is. The new corners lie on the
// sphere right on the cut, where the other side has its own. Cut out of the bent triangle instead, the two sides would end
// on two chords, a hair apart, and what is seen through shows that as a line.
// The corners in the order of the strip; true: there are four.
bool half_(out O o0, out O o1, out O o2, out O o3, V a, V b, V c, float strip, float3 h, float3 e, float3 f) {
    const bool3 on = h > 0;
    const bool one = (on.x ? 1 : 0) + (on.y ? 1 : 0) + (on.z ? 1 : 0) == 1;
    // turned until the corner that is alone comes first, or, if two are on this side, last
    const int turn = one ? (on.x ? 0 : on.y ? 1 : 2) : (!on.z ? 0 : !on.x ? 1 : 2);
    V p = a, q = b, r = c;
    if (turn == 1) { p = b; q = c; r = a; h = h.yzx; e = e.yzx; f = f.yzx; }
    if (turn == 2) { p = c; q = a; r = b; h = h.zxy; e = e.zxy; f = f.zxy; }
    const float pr = h.x / (h.x - h.z);
    const V vpr = part(p, r, pr);
    const P ppr = place(vpr.POS, strip, true), pp = place(p.POS, strip, true);
    o0 = made(p, pp, float4(e.x, f.x, 1, pp.front), 0);
    if (one) {
        const float pq = h.x / (h.x - h.y);
        const V vpq = part(p, q, pq);
        const P ppq = place(vpq.POS, strip, true);
        o1 = made(vpq, ppq, float4(lerp(e.x, e.y, pq), lerp(f.x, f.y, pq), 1, ppq.front), 0);
        o2 = made(vpr, ppr, float4(lerp(e.x, e.z, pr), lerp(f.x, f.z, pr), 1, ppr.front), 0);
        o3 = o2;
    } else {
        const float qr = h.y / (h.y - h.z);
        const V vqr = part(q, r, qr);
        const P pq = place(q.POS, strip, true), pqr = place(vqr.POS, strip, true);
        o1 = made(q, pq, float4(e.y, f.y, 1, pq.front), 0);
        o2 = made(vpr, ppr, float4(lerp(e.x, e.z, pr), lerp(f.x, f.z, pr), 1, ppr.front), 0);
        o3 = made(vqr, pqr, float4(lerp(e.y, e.z, qr), lerp(f.y, f.z, qr), 1, pqr.front), 0);
    }
    return !one;
}
#endif

// The three corners are three variables: Wine's shader compiler gives an array of structs one place for all of them.
[maxvertexcount(MAXV)]
void main(triangle V i[3], inout TriangleStream<O> s) {
#if SCREEN
    // not in the world: something laid straight on the screen
    if (i[0].POS.w == 1 && i[1].POS.w == 1 && i[2].POS.w == 1) {
        [unroll] for (int k = 0; k < 3; k++) { O o; o.v = i[k]; s.Append(o); }
        s.RestartStrip();
        return;
    }
#endif
#if FOG == 2
    if (unseen(i[0].POS, i[1].POS, i[2].POS)) return;
#endif
    P a = place(i[0].POS, 0, false);
    P b = place(i[1].POS, 0, false);
    P c = place(i[2].POS, 0, false);
#if OVERLAY
    // The game draws the overlay twice, the second time one map's width aside. Only what lies on the map itself counts.
    const float2 mid = (a.lat + b.lat + c.lat) / 3 + float2(cTouch.z, 3);
    const float row = round(mid.y), column = mid.x + 0.5 * mid.y - 0.5 * (row - 2 * floor(row / 2));
    if (cTouch.w == 0 && (column < -0.5 || column >= 5 * cLatInt.z - 0.5)) return;
    if (cEyeAt.z > cEyeAt.x) {                            // the grid: one block of its mesh (globe_overlay.cpp)
        const float2 m = (mul(i[0].POS, cUnproj).xy + mul(i[1].POS, cUnproj).xy + mul(i[2].POS, cUnproj).xy) / 3;
        if (any(m < cEyeAt.xy) || any(m >= cEyeAt.zw)) return;
#if GRID
        side(a.lat, b.lat, c.lat, i[0].m2.xy, i[1].m2.xy, i[2].m2.xy);
#endif
    }
#endif
    // wholly behind the globe
    if (max(max(dot(a.on, cEyeDir.xyz), dot(b.on, cEyeDir.xyz)), dot(c.on, cEyeDir.xyz)) < cEyeDir.w) return;
#if SEAM
    // The ground of a polar triangle once more, over the next one beyond its eastern edge, thinning out: the two run into
    // each other instead of ending on a line.
    {
        const float N = cLatInt.z;
        const bool north = a.lat.y + b.lat.y + c.lat.y > 4.5 * N;
        const float2 la = north ? a.lat : float2(-a.lat.x, 3 * N - a.lat.y);
        const float2 lb = north ? b.lat : float2(-b.lat.x, 3 * N - b.lat.y);
        const float2 lc = north ? c.lat : float2(-c.lat.x, 3 * N - c.lat.y);
        const float3 y = float3(la.y, lb.y, lc.y) - 2 * N, q = float3(la.x, lb.x, lc.x), qr = q + y + 2 * N, x2 = q + qr;
        if (max(max(y.x, y.y), y.z) <= 0) return;
        const float j = round(((x2.x + x2.y + x2.z) / 3 - 2 * N) / (2 * N));
        const float wide = 0.75;
        const float3 f = (qr - (j + 2) * N) / wide, h = 2 * j * N + 2 * N - x2;      // 0..1 over the strip; to the gap's middle
        if (max(max(f.x, f.y), f.z) <= 0 || min(min(f.x, f.y), f.z) >= 1 || max(max(h.x, h.y), h.z) <= 0) return;
        a = place(i[0].POS, j - 1, true); b = place(i[1].POS, j - 1, true); c = place(i[2].POS, j - 1, true);
        s.Append(made(i[0], a, float4(f.x, 1 - f.x, h.x, y.x), float3(1 - f.x, h.x, y.x * 2)));
        s.Append(made(i[1], b, float4(f.y, 1 - f.y, h.y, y.y), float3(1 - f.y, h.y, y.y * 2)));
        s.Append(made(i[2], c, float4(f.z, 1 - f.z, h.z, y.z), float3(1 - f.z, h.z, y.z * 2)));
        s.RestartStrip();
        return;
    }
#endif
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
        const float room = OVERLAY ? 0.00004 : LIT || VEIL ? 0.0005 : 0.02;    // a hair over the cut: the two sides' triangles do not meet at the same points; what is seen through (the overlay, water) would show twice
        const bool both = max(max(x2.x, x2.y), x2.z) > axis && min(min(x2.x, x2.y), x2.z) < axis;
#if VEIL
        // The gap ends at a tile with five sides; its edges do not go on below that. What is below comes by itself.
        const float3 up = float3(la.y, lb.y, lc.y) - 2 * N;
        const bool across = min(min(up.x, up.y), up.z) < 0;
        if (across) {
            s.Append(made(i[0], a, float4(-up.x, 1, 1, a.front), 0));
            s.Append(made(i[1], b, float4(-up.y, 1, 1, b.front), 0));
            s.Append(made(i[2], c, float4(-up.z, 1, 1, c.front), 0));
            s.RestartStrip();
        }
#endif
        if (max(max(x2.x, x2.y), x2.z) > axis) {
            if (both || VEIL) { a = place(i[0].POS, j, true); b = place(i[1].POS, j, true); c = place(i[2].POS, j, true); }
#if SINK
            const float3 e0 = q - j * N, f0 = (j + 3) * N - qr, h = x2 - axis, e = e0 + REACH, f = f0 + REACH;
            a = place(i[0].POS, j, true, sunk(e0.x, f0.x)); b = place(i[1].POS, j, true, sunk(e0.y, f0.y)); c = place(i[2].POS, j, true, sunk(e0.z, f0.z));
            a.front = afloat(i[0].POS, e0.x, f0.x); b.front = afloat(i[1].POS, e0.y, f0.y); c.front = afloat(i[2].POS, e0.z, f0.z);
#else
#if VEIL
            const float3 e = q - j * N + room, f = across ? up : (j + 3) * N - qr + room, h = x2 - axis;
            if (both) {
                O o0, o1, o2, o3;
                const bool four = half_(o0, o1, o2, o3, i[0], i[1], i[2], j, h, e, f);
                s.Append(o0);
                s.Append(o1);
                s.Append(o2);
                if (four) s.Append(o3);
                s.RestartStrip();
            } else
#else
            const float3 e = q - j * N + room, f = (j + 3) * N - qr + room, h = x2 - axis;
#endif
#endif
            {
                s.Append(made(i[0], a, float4(e.x, f.x, h.x, a.front), 0));
                s.Append(made(i[1], b, float4(e.y, f.y, h.y, b.front), 0));
                s.Append(made(i[2], c, float4(e.z, f.z, h.z, c.front), 0));
                s.RestartStrip();
            }
        }
        if (min(min(x2.x, x2.y), x2.z) < axis) {
            if (both || VEIL) { a = place(i[0].POS, j - 1, true); b = place(i[1].POS, j - 1, true); c = place(i[2].POS, j - 1, true); }
#if SINK
            const float3 e0 = (j + 2) * N - qr, f0 = q - (j - 1) * N, h = axis - x2, e = e0 + REACH, f = f0 + REACH;
            a = place(i[0].POS, j - 1, true, sunk(e0.x, f0.x)); b = place(i[1].POS, j - 1, true, sunk(e0.y, f0.y)); c = place(i[2].POS, j - 1, true, sunk(e0.z, f0.z));
            a.front = afloat(i[0].POS, e0.x, f0.x); b.front = afloat(i[1].POS, e0.y, f0.y); c.front = afloat(i[2].POS, e0.z, f0.z);
#else
#if VEIL
            const float3 e = (j + 2) * N - qr + room, f = across ? up : q - (j - 1) * N + room, h = axis - x2;
            if (both) {
                O o0, o1, o2, o3;
                const bool four = half_(o0, o1, o2, o3, i[0], i[1], i[2], j - 1, h, e, f);
                s.Append(o0);
                s.Append(o1);
                s.Append(o2);
                if (four) s.Append(o3);
                s.RestartStrip();
            } else
#else
            const float3 e = (j + 2) * N - qr + room, f = q - (j - 1) * N + room, h = axis - x2;
#endif
#endif
            {
                s.Append(made(i[0], a, float4(e.x, f.x, h.x, a.front), 0));
                s.Append(made(i[1], b, float4(e.y, f.y, h.y, b.front), 0));
                s.Append(made(i[2], c, float4(e.z, f.z, h.z, c.front), 0));
                s.RestartStrip();
            }
        }
        return;
    }
#endif
#if SCREEN
    // The EXE's particles are squares of two triangles, about the middle of either one's longest edge. One that reaches
    // over a cut is laid whole about that middle, along the globe itself. So is a large one, in pieces: flat, the middle
    // of a blast wave would be under the ground and only its corners would show. Large is what is wide along the ground.
    // Narrow things keep their corners, which their neighbours share (the panels of the light over a selected unit).
    {
        const float N = cLatInt.z;
        const float3 pa = flatly(i[0].POS), pb = flatly(i[1].POS), pc = flatly(i[2].POS);
        const float ab = distance(pa, pb), bc = distance(pb, pc), ca = distance(pc, pa), l = max(ab, max(bc, ca));
        const float2 mid = (ab == l ? pa.xy + pb.xy : bc == l ? pb.xy + pc.xy : pc.xy + pa.xy) / 2;
        const float2 m = lattice(float3(mid, 0)), h = m.y > 1.5 * N ? m : float2(-m.x, 3 * N - m.y);
        const float wide = ab == l ? distance(pa.xy, pb.xy) : bc == l ? distance(pb.xy, pc.xy) : distance(pc.xy, pa.xy);
        const float tiles = wide * cLat.z, reach = 0.5 * tiles / 0.866;
        const float up = h.y - 2 * N, k = floor((2 * h.x + h.y - 2 * N) / (2 * N));
        const float room = min(h.x - k * N, (k + 3) * N - h.x - h.y);
        const bool cut = up > -reach && (up < reach || room < reach), large = tiles > 1;
        // A ship's wake is foam lying flat, which the EXE sows along the way since its last frame. Where the ship goes over a
        // cut its place on the net jumps, and that row of foam lies in the empty wedge between two pieces of the net, where
        // no tile reaches (an edge tile's corner does by 0.58): at no place of the globe. (Heights come back from the screen: 0.4.)
        const float high = max(pa.z, max(pb.z, pc.z)) - min(pa.z, min(pb.z, pc.z));
        if (up > 0 && room < -0.6 && high < 0.1 * wide + 0.4) return;
        if (large || cut && tiles > 0.5) {
            const float3 on = toSphereOf(m, N, 0, false), e = toSphereOf(m + float2(0.02, 0), N, 0, false);
            const float3 x = normalize(e - on * dot(e, on)), y = cross(on, x);
            const int n = large ? 4 : 1;
            [loop] for (int r = 0; r < n; r++) {
                [loop] for (int j = 0; j < 2 * r + 3; j++) {
                    // down and up between the rows r and r + 1 below the first corner
                    const int row = r + 1 - (j & 1), at = j / 2;
                    const float3 w = float3(n - row, at, row - at) / n;
                    const float3 p = pa * w.x + pb * w.y + pc * w.z;
                    s.Append(made(mixed(i[0], i[1], i[2], w), beside(on, x, y, p.xy - mid, p.z), 1, 0));
                }
                s.RestartStrip();
            }
            return;
        }
    }
#endif
#if OVERLAY && !GROUND
    // The selection ring is a square of two triangles. Beside a cut, and most of all on a tile with five sides, their
    // middles can be on two sides, which would take the halves apart: both are laid about the square's own middle.
    if (cTouch.w == 1) {
        const float N = cLatInt.z;
        const float3 pa = flatly(i[0].POS), pb = flatly(i[1].POS), pc = flatly(i[2].POS);
        const float ab = distance(pa.xy, pb.xy), bc = distance(pb.xy, pc.xy), ca = distance(pc.xy, pa.xy), l = max(ab, max(bc, ca));
        const float2 to = (ab == l ? pa.xy + pb.xy : bc == l ? pb.xy + pc.xy : pc.xy + pa.xy) / 2;
        const float2 m = lattice(float3(to, 0)), h = m.y > 1.5 * N ? m : float2(-m.x, 3 * N - m.y);
        const float up = h.y - 2 * N, k = floor((2 * h.x + h.y - 2 * N) / (2 * N));
        if (up > -1.5 && (up < 1.5 || min(h.x - k * N, (k + 3) * N - h.x - h.y) < 1.5)) {
            const float3 on = toSphereOf(m, N, 0, false), e = toSphereOf(m + float2(0.02, 0), N, 0, false);
            const float3 x = normalize(e - on * dot(e, on)), y = cross(on, x);
            a = beside(on, x, y, pa.xy - to, pa.z); b = beside(on, x, y, pb.xy - to, pb.z); c = beside(on, x, y, pc.xy - to, pc.z);
            a.pos.z = i[0].POS.z * a.pos.w; b.pos.z = i[1].POS.z * b.pos.w; c.pos.z = i[2].POS.z * c.pos.w;
            a.front = dot(a.on, cEyeDir.xyz) - cEyeDir.w; b.front = dot(b.on, cEyeDir.xyz) - cEyeDir.w; c.front = dot(c.on, cEyeDir.xyz) - cEyeDir.w;
        }
    }
    else
#endif
    // A thing beside a cut may reach over the middle of the gap: it stays whole, on the side its middle is on.
    {
        const float N = cLatInt.z;
        const bool north = max(max(a.lat.y, b.lat.y), c.lat.y) > 2 * N;
        if (north || min(min(a.lat.y, b.lat.y), c.lat.y) < N) {
            float2 m = (a.lat + b.lat + c.lat) / 3;
            if (!north) m = float2(-m.x, 3 * N - m.y);
            const float k = floor((2 * m.x + m.y - 2 * N) / (2 * N));
#if GROUND || SEAM || OVERLAY                             // the first two never get here, but they are compiled with it
            a = place(i[0].POS, k, true); b = place(i[1].POS, k, true); c = place(i[2].POS, k, true);
#else
            a = stand(i[0].POS, a.lat, m, k, north); b = stand(i[1].POS, b.lat, m, k, north); c = stand(i[2].POS, c.lat, m, k, north);
#endif
        }
    }
    s.Append(made(i[0], a, a.front, 0));
    s.Append(made(i[1], b, b.front, 0));
    s.Append(made(i[2], c, c.front, 0));
    s.RestartStrip();
}
)";

// The game's map of shadows is one window of the flat net, but the ground beyond a cut lies elsewhere on the net. So the
// net is unfolded about the pole the view stands at: a turn by whole sixths about that pole, a turn of the whole map
// elsewhere. What casts and the ground (globe::unfold) take the same way. Macros: V, POS. cUnproj and cProj: the map's.
static const char kShadow[] = R"(
float2 mirror(float2 p, bool north) { return north ? p : float2(-p.x, 3 * cLatInt.z - p.y); }

// one way out: Microsoft's compiler takes a place that comes from several for one that may be missing
float2 unfold(float2 at, float2 mid) {
    const float N = cLatInt.z;
    const float2 t = cLatInt.xy + cLat.xy;
    const bool north = t.y > 2 * N;
    const float2 m = mirror(mid, north), h = mirror(t, north);
    float2 to = at + float2(5 * N * round((t.x + 0.5 * t.y - mid.x - 0.5 * mid.y) / (5 * N)), 0);
    if ((north || t.y < N) && m.y > 2 * N) {
        const float k = floor((2 * m.x + m.y - 2 * N) / (2 * N)), own = floor((2 * h.x + h.y - 2 * N) / (2 * N));
        float d = k - own;
        d -= 5 * round(d / 5);
        float2 v = mirror(at, north) - float2(k * N, 3 * N);
        [unroll] for (int i = 0; i < 2; i++) {
            if (d > 0.5) { turnCCW(v); d--; }
            else if (d < -0.5) { turnCW(v); d++; }
        }
        to = mirror(v + float2(own * N, 3 * N), north);
    }
    return to;
}

// Around a pole the unfolded net has an opening of a sixth, and each piece has copies of the tiles past its edges. Up to
// the middle of the opening they carry on what is there; past it they would lie on the ice of the other side.
bool stray(float2 mid) {
    const float N = cLatInt.z, y = cLatInt.y + cLat.y;
    if (y <= 2 * N && y >= N) return false;
    const float2 m = mirror(mid, y > 2 * N);
    if (m.y <= 2 * N) return false;
    const float2 v = m - float2(floor((2 * m.x + m.y - 2 * N) / (2 * N)) * N, 3 * N);
    return abs(v.x + 0.5 * v.y) > -1.5 * v.y;
}

float2 lattice(float2 p) {
    const float2 s = p * cLat.zw;
    return cLatInt.xy + (cLat.xy + float2(s.x - 0.5 * s.y, s.y));
}

float4 moved(float3 at, float2 mid) {
    const float2 l = (unfold(lattice(at.xy), mid) - cLatInt.xy) - cLat.xy;
    return mul(float4(float2(l.x + 0.5 * l.y, l.y) / cLat.zw, at.z, 1), cProj);
}

// The corners are changed in variables of their own, not in i: Wine's shader compiler gives an array of structs that is
// written to one place for all three, and nothing is left of the triangle.
void put(inout TriangleStream<V> s, V v, float3 at, float2 mid) {
    V o = v;
    o.POS = moved(at, mid);
    s.Append(o);
}

[maxvertexcount(3)]
void main(triangle V i[3], inout TriangleStream<V> s) {
    const float3 a = mul(i[0].POS, cUnproj).xyz, b = mul(i[1].POS, cUnproj).xyz, c = mul(i[2].POS, cUnproj).xyz;
    const float2 mid = lattice((a.xy + b.xy + c.xy) / 3);
    if (stray(mid)) return;
#if FOG
    if (max(seen(a.xy), max(seen(b.xy), seen(c.xy))) == 0) return;
#endif
    put(s, i[0], a, mid);      // cProj may be slanted against the matrix of the draw: every corner is laid anew
    put(s, i[1], b, mid);
    put(s, i[2], c, mid);
    s.RestartStrip();
}
)";

}  // namespace globehlsl
