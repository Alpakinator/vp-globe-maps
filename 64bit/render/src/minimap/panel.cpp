// render/src/minimap/panel.cpp - see c5r/minimap/panel.h
// SPDX-License-Identifier: GPL-3.0-or-later
#include "c5r/minimap/panel.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace c5r { namespace minimap {

namespace {

using GlobeNet::Vec;
using GlobeNet::cross;
using GlobeNet::dot;
using GlobeNet::unit;
using GlobeNet::vec;

const int kNetWidth = 1024;    // the net's picture: about one pixel for a pixel in the middle of the globe
const int kNetWidthNear = 2048; // the same while only a part is shown, and larger for it
const double kRoom = 3;        // cells around the known ones
const double kLeast = 17;      // cells across the smaller side of the picture at least
const int kSide = 320;         // a side of the cube
const int kCell = kSide + 2;   // with a border of one texel, so that no lookup crosses an edge
const double kRow = 55.42562584220407;

float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }
float smooth(float a, float b, float v) { const float t = clamp01((v - a) / (b - a)); return t * t * (3 - 2 * t); }

Vec ofSide(int side, double u, double v)
{
    switch (side) {
    case 0: return unit(vec(1, u, v));
    case 1: return unit(vec(-1, u, v));
    case 2: return unit(vec(u, 1, v));
    case 3: return unit(vec(u, -1, v));
    case 4: return unit(vec(u, v, 1));
    default: return unit(vec(u, v, -1));
    }
}

Vec along(const Axes& a, double x, double y, double z)
{
    return vec(a.east.x * x + a.north.x * y + a.up.x * z, a.east.y * x + a.north.y * y + a.up.y * z,
               a.east.z * x + a.north.z * y + a.up.z * z);
}

// ---- the Equal Earth projection (Savric, Patterson and Jenny 2018)
const double kA1 = 1.340264, kA2 = -0.081106, kA3 = 0.000893, kA4 = 0.003796;
const double kM = 0.86602540378443864676;
const double kEqualEarthW = 2.7066299836960748, kEqualEarthH = 1.3173627591574133;   // half the map

double polyY(double t) { const double t2 = t * t, t6 = t2 * t2 * t2; return t * (kA1 + kA2 * t2 + t6 * (kA3 + kA4 * t2)); }
double slopeY(double t) { const double t2 = t * t, t6 = t2 * t2 * t2; return kA1 + 3 * kA2 * t2 + t6 * (7 * kA3 + 9 * kA4 * t2); }

// the sine of the latitude and the longitude from the middle one
bool worldToLatLon(double x, double y, double& s, double& l)
{
    if (std::fabs(y) > kEqualEarthH) return false;
    double t = y;
    for (int i = 0; i < 8; ++i) t -= (polyY(t) - y) / slopeY(t);
    s = std::sin(t) / kM;
    if (s < -1 || s > 1) return false;
    l = kM * x * slopeY(t) / std::cos(t);
    return std::fabs(l) <= GlobeNet::PI;
}

bool worldToSphere(double x, double y, double lon, Vec& p)
{
    double s, l;
    if (!worldToLatLon(x, y, s, l)) return false;
    const double c = std::sqrt(1 - s * s);
    p = vec(c * std::cos(l + lon), c * std::sin(l + lon), s);
    return true;
}

void sphereToWorld(const Vec& p, double lon, double& x, double& y)
{
    double l = std::atan2(p.y, p.x) - lon;
    l -= 2 * GlobeNet::PI * std::floor((l + GlobeNet::PI) / (2 * GlobeNet::PI));
    const double t = std::asin(std::max(-1.0, std::min(1.0, kM * p.z)));
    x = l * std::cos(t) / (kM * slopeY(t));
    y = polyY(t);
}

// The sphere laid flat: a point t away from the middle comes to lie k sin(t / k) from it. k 2 is the equal-area map, on which
// the whole sphere is a disc of radius 2; k 1 is the globe seen from afar.
Vec fromPart(const Axes& a, double k, double x, double y, bool& on)
{
    const double r = std::hypot(x, y);
    on = r < k;
    if (!on) return a.up;
    if (r < 1e-9) return a.up;
    const double t = k * std::asin(r / k), s = std::sin(t) / r;
    return along(a, x * s, y * s, std::cos(t));
}

bool toPart(const Axes& a, double k, const Vec& p, double& x, double& y)
{
    x = dot(p, a.east);
    y = dot(p, a.north);
    const double s = std::hypot(x, y), t = std::atan2(s, dot(p, a.up));
    if (t >= k * GlobeNet::PI / 2) return false;
    const double f = s > 1e-9 ? k * std::sin(t / k) / s : 1;
    x *= f;
    y *= f;
    return true;
}

// how round the excerpt is while it opens: the world map takes its place as a flat one
double roundness(const GlobeView& v) { return v.look == Look::World ? 2 : 2 - v.open; }

double worldScale(int w, int h) { return std::min((w - 8) / (2 * kEqualEarthW), (h - 8) / (2 * kEqualEarthH)); }

// a few still stars on dark blue
void space(int x, int y, float c[3])
{
    c[0] = 9; c[1] = 13; c[2] = 26;
    uint32_t k = (uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u;
    k ^= k >> 13; k *= 0x5bd1e995u; k ^= k >> 15;
    if (k % 211 == 0) {
        const float s = 40.0f + (float)((k >> 8) % 150);
        c[0] += s * 0.9f; c[1] += s * 0.93f; c[2] += s;
    }
}

struct Canvas {
    std::vector<uint8_t>& px;
    int w, h;
    void mix(int x, int y, const float c[3], float a)
    {
        if (x < 0 || y < 0 || x >= w || y >= h || a <= 0) return;
        uint8_t* p = &px[4 * ((size_t)y * w + x)];
        for (int k = 0; k < 3; ++k) p[k] = (uint8_t)(p[k] + (c[k] - p[k]) * std::min(a, 1.0f) + 0.5f);
    }
    void disc(double cx, double cy, float radius, const float c[3], float a)
    {
        for (int y = (int)(cy - radius - 1); y <= (int)(cy + radius + 1); ++y)
            for (int x = (int)(cx - radius - 1); x <= (int)(cx + radius + 1); ++x)
                mix(x, y, c, a * clamp01(radius + 0.5f - (float)std::hypot(x + 0.5 - cx, y + 0.5 - cy)));
    }
    // the coverage of a line, the largest of its pieces
    void cover(std::vector<float>& m, double ax, double ay, double bx, double by, float half) const
    {
        const int x0 = std::max(0, (int)(std::min(ax, bx) - half - 1)), x1 = std::min(w - 1, (int)(std::max(ax, bx) + half + 1));
        const int y0 = std::max(0, (int)(std::min(ay, by) - half - 1)), y1 = std::min(h - 1, (int)(std::max(ay, by) + half + 1));
        const double dx = bx - ax, dy = by - ay, l = dx * dx + dy * dy;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const double px = x + 0.5 - ax, py = y + 0.5 - ay;
                const double t = l > 0 ? std::max(0.0, std::min(1.0, (px * dx + py * dy) / l)) : 0;
                const float d = (float)std::hypot(px - t * dx, py - t * dy);
                float& c = m[(size_t)y * w + x];
                c = std::max(c, clamp01(half + 0.5f - d));
            }
    }
};

}  // namespace

Axes axesAt(double lon, double lat)
{
    Axes a;
    a.up = vec(std::cos(lat) * std::cos(lon), std::cos(lat) * std::sin(lon), std::sin(lat));
    a.east = vec(-std::sin(lon), std::cos(lon), 0);
    a.north = cross(a.up, a.east);
    return a;
}

Axes blend(const Axes& a, const Axes& b, double t)
{
    auto mix = [t](const Vec& p, const Vec& q) { return vec(p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t, p.z + (q.z - p.z) * t); };
    Axes c;
    c.up = mix(a.up, b.up);
    c.east = mix(a.east, b.east);
    if (dot(c.up, c.up) < 1e-6) return b;
    c.up = unit(c.up);
    c.north = cross(c.up, c.east);
    if (dot(c.north, c.north) < 1e-6) return b;
    c.north = unit(c.north);
    c.east = cross(c.north, c.up);
    return c;
}

Excerpt excerptOf(int n, const std::vector<Vec>& cells, const Axes& a, int width, int height)
{
    const double cell = GlobeNet::EDGE / n;
    double x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
    for (const Vec& p : cells) {
        double x, y;
        if (!toPart(a, 2, p, x, y)) continue;
        x0 = std::min(x0, x); x1 = std::max(x1, x);
        y0 = std::min(y0, y); y1 = std::max(y1, y);
    }
    if (x0 > x1) x0 = x1 = y0 = y1 = 0;
    Excerpt e;
    e.x = 0.5 * (x0 + x1);
    e.y = 0.5 * (y0 + y1);
    const double w = std::min(4.0, x1 - x0 + 2 * kRoom * cell), h = std::min(4.0, y1 - y0 + 2 * kRoom * cell);
    e.scale = std::min(std::min(width / w, height / h), std::min(width, height) / (kLeast * cell));
    return e;
}

Excerpt widestExcerpt(int width, int height)
{
    Excerpt e;   // 80 degrees to the nearer side, and the corners well inside the sphere
    e.scale = std::max(0.5 * std::min(width, height) / (2 * std::sin(GlobeNet::PI * 40 / 180)), 0.5 * std::hypot((double)width, (double)height) / 1.9);
    return e;
}

Excerpt opening(const Excerpt& from, double t, Look look, int width, int height)
{
    const double to = look == Look::World ? 0.25 * std::min(width, height) : globeRadius(width, height);
    Excerpt e;
    e.scale = from.scale * std::pow(to / from.scale, t);
    // what leads away from the middle closes in as fast in pixels, not in radii
    e.x = from.x * (1 - t);
    e.y = from.y * (1 - t);
    return e;
}

double worldTurnPerPixel(int width, int height) { return kM * kA1 / worldScale(width, height); }

double globeRadius(int width, int height) { return 0.5 * std::min(width, height) - 7; }

void latticeOf(int n, const Vec& p, double& q, double& r)
{
    struct Face { Vec n[3]; int type, k; };
    static const std::vector<Face> faces = [] {
        std::vector<Face> f;
        for (int t = 0; t < 4; ++t)
            for (int k = 0; k < 5; ++k) {
                Vec v[3];
                GlobeNet::faceCorners(t, k, v);
                Face a;
                a.type = t;
                a.k = k;
                const Vec c[3] = {cross(v[1], v[2]), cross(v[2], v[0]), cross(v[0], v[1])};
                const double d = dot(v[0], c[0]);
                for (int i = 0; i < 3; ++i) a.n[i] = vec(c[i].x / d, c[i].y / d, c[i].z / d);
                f.push_back(a);
            }
        return f;
    }();
    const Face* face = nullptr;
    double best = -1e30, g[3] = {0, 0, 0};
    for (const Face& f : faces) {
        const double a = dot(p, f.n[0]), b = dot(p, f.n[1]), c = dot(p, f.n[2]), m = std::min(a, std::min(b, c));
        if (m > best) { best = m; face = &f; g[0] = a; g[1] = b; g[2] = c; }
        if (m >= 0) break;
    }
    for (double& a : g) a = std::max(a, 0.0);
    // the multiple of g for which the three weights sum to 1: the sum grows ever faster, so Newton's steps close in
    const double top = 1 / std::max(g[0], std::max(g[1], g[2]));
    double s = std::min(0.9 * top, 1.0), w[3];
    for (int i = 0; i < 12; ++i) {
        double f = -1, d = 0;
        for (int k = 0; k < 3; ++k) {
            const double x = std::min(g[k] * s, 1.0);
            f += std::asin(x) / GlobeNet::EDGE;
            d += g[k] / (GlobeNet::EDGE * std::sqrt(std::max(1 - x * x, 1e-12)));
        }
        const double next = std::max(0.0, std::min(s - f / d, top));
        if (std::fabs(next - s) < 1e-12) break;
        s = next;
    }
    for (int k = 0; k < 3; ++k) w[k] = std::asin(std::min(g[k] * s, 1.0)) / GlobeNet::EDGE;
    const int k = face->k;
    switch (face->type) {
    case 0: q = (k + w[1]) * n; r = (2 + w[2]) * n; break;
    case 1: q = (k + w[1]) * n; r = (1 + w[2]) * n; break;
    case 2: q = (k + 1 - w[0]) * n; r = (2 - w[2]) * n; break;
    default: q = (k + w[1] + w[2]) * n; r = (1 - w[2]) * n; break;
    }
}

bool pickPlot(int n, const GlobeView& v, double x, double y, int& plotX, int& plotY)
{
    Vec p;
    if (v.open < 1) {
        bool on;
        p = fromPart(v.axes, roundness(v), v.part.x + (x - 0.5 * v.width) / v.part.scale, v.part.y + (0.5 * v.height - y) / v.part.scale, on);
        if (!on) return false;
    } else if (v.look == Look::World) {
        const double s = worldScale(v.width, v.height);
        if (!worldToSphere((x - 0.5 * v.width) / s, (0.5 * v.height - y) / s, v.lon, p)) return false;
    } else {
        const double s = globeRadius(v.width, v.height);
        const double a = (x - 0.5 * v.width) / s, b = (0.5 * v.height - y) / s, d = a * a + b * b;
        if (d >= 1) return false;
        p = along(v.axes, a, b, std::sqrt(1 - d));
    }
    double q, r;
    latticeOf(n, p, q, r);
    int iq = (int)std::floor(q + 0.5), ir = (int)std::floor(r + 0.5);
    const double t = -q - r;
    const int it = (int)std::floor(t + 0.5);
    const double dq = std::fabs(iq - q), dr = std::fabs(ir - r), dt = std::fabs(it - t);
    if (dq > dr && dq > dt) iq = -ir - it;
    else if (dr > dt) ir = -iq - it;
    int turn;
    GlobeNet::canonical(n, iq, ir, plotX, plotY, turn);
    return true;
}

Status GlobePanel::init(const Textures& tex)
{
    Options o;
    o.fogAsAlpha = true;
    C5R_TRY(net_.init(tex, o));
    fog_ = tex.t[kTexFog];
    n_ = 0;
    drawn_ = false;
    return Status::Ok();
}

// the parchment below its lettering and inside its border, mirrored to and fro
void GlobePanel::parchment(double u, double v, float out[3]) const
{
    const Image& f = fog_.mips[std::min<size_t>(1, fog_.mips.size() - 1)];
    auto fold = [](double t) { t = std::fabs(t) * 0.5; t -= std::floor(t); return t < 0.5 ? 2 * t : 2 - 2 * t; };
    const double fx = (0.10 + 0.80 * fold(u)) * f.w - 0.5, fy = (0.62 + 0.24 * fold(v * 2)) * f.h - 0.5;
    const int x = (int)fx, y = (int)fy;
    const float tx = (float)(fx - x), ty = (float)(fy - y);
    for (int k = 0; k < 3; ++k) {
        auto at = [&](int i, int j) { return (float)f.rgba[4 * ((size_t)(y + j) * f.w + x + i) + k]; };
        out[k] = (at(0, 0) * (1 - tx) + at(1, 0) * tx) * (1 - ty) + (at(0, 1) * (1 - tx) + at(1, 1) * tx) * ty;
    }
}

// the ground at a place, read from the net's picture itself, and the given fog where it is not known
void GlobePanel::onNet(const Vec& p, const float fog[3], float out[3]) const
{
    double q, r;
    latticeOf(n_, p, q, r);
    const double Y = r + GlobeNet::MARGIN;
    const int w = net_.width(), h = net_.height();
    const uint8_t* const net = net_.rgba().data();
    const float fx = ((float)(64.0 * (q + Y * 0.5) + 32.0 - ox_) - x0_) * scaleX_ - 0.5f;
    const float fy = (y1_ - (float)(kRow * Y - oy_)) * scaleY_ - 0.5f;
    const float gx = std::floor(fx), gy = std::floor(fy), tx = fx - gx, ty = fy - gy;
    int xa = (int)gx % w;
    if (xa < 0) xa += w;
    const int xb = xa + 1 == w ? 0 : xa + 1;
    const int ya = std::min(std::max((int)gy, 0), h - 1), yb = std::min(std::max((int)gy + 1, 0), h - 1);
    const uint8_t* const c[4] = {net + 4 * ((size_t)ya * w + xa), net + 4 * ((size_t)ya * w + xb), net + 4 * ((size_t)yb * w + xa),
                                 net + 4 * ((size_t)yb * w + xb)};
    const float f[4] = {(1 - tx) * (1 - ty), tx * (1 - ty), (1 - tx) * ty, tx * ty};
    const float known = (c[0][3] * f[0] + c[1][3] * f[1] + c[2][3] * f[2] + c[3][3] * f[3]) / 255;
    for (int k = 0; k < 3; ++k)
        out[k] = fog[k] + (c[0][k] * f[0] + c[1][k] * f[1] + c[2][k] * f[2] + c[3][k] * f[3] - fog[k]) * known;
}

void GlobePanel::buildCube(int n)
{
    n_ = n;
    const size_t count = (size_t)6 * kCell * kCell;
    place_.resize(count);
    cube_.assign(count * 4, 0);
    fogCube_.resize(count * 3);
    auto fogAt = [this](double u, double v, float out[3]) { parchment(u, v, out); };
    size_t i = 0;
    for (int side = 0; side < 6; ++side)
        for (int y = 0; y < kCell; ++y)
            for (int x = 0; x < kCell; ++x, ++i) {
                const Vec p = ofSide(side, (x - 0.5) / kSide * 2 - 1, (y - 0.5) / kSide * 2 - 1);
                double q, r;
                latticeOf(n, p, q, r);
                const double Y = r + GlobeNet::MARGIN;
                place_[i].x = (float)(64.0 * (q + Y * 0.5) + 32.0 - ox_);
                place_[i].y = (float)(kRow * Y - oy_);
                // the parchment laid on from three sides, so that it has no seam and no pinch at the poles
                double wx = std::pow(std::fabs(p.x), 4), wy = std::pow(std::fabs(p.y), 4), wz = std::pow(std::fabs(p.z), 4);
                const double sum = wx + wy + wz;
                float a[3], b[3], c[3];
                fogAt(p.y + 1, p.z + 1, a);
                fogAt(p.x + 1, p.z + 1, b);
                fogAt(p.x + 1, p.y + 1, c);
                for (int k = 0; k < 3; ++k) fogCube_[i * 3 + k] = (uint8_t)((a[k] * wx + b[k] * wy + c[k] * wz) / sum + 0.5);
            }
}

void GlobePanel::fillCube()
{
    const int w = net_.width(), h = net_.height();
    const uint8_t* const net = net_.rgba().data();
    const size_t count = place_.size();
    for (size_t i = 0; i < count; ++i) {
        const float fx = (place_[i].x - x0_) * scaleX_ - 0.5f, fy = (y1_ - place_[i].y) * scaleY_ - 0.5f;
        const float gx = std::floor(fx), gy = std::floor(fy);
        const int tx = (int)((fx - gx) * 256), ty = (int)((fy - gy) * 256);
        int xa = (int)gx % w;
        if (xa < 0) xa += w;
        const int xb = xa + 1 == w ? 0 : xa + 1;
        const int ya = std::min(std::max((int)gy, 0), h - 1), yb = std::min(std::max((int)gy + 1, 0), h - 1);
        const uint8_t* const p[4] = {net + 4 * ((size_t)ya * w + xa), net + 4 * ((size_t)ya * w + xb), net + 4 * ((size_t)yb * w + xa),
                                     net + 4 * ((size_t)yb * w + xb)};
        const int f[4] = {(256 - tx) * (256 - ty), tx * (256 - ty), (256 - tx) * ty, tx * ty};
        const int known = (p[0][3] * f[0] + p[1][3] * f[1] + p[2][3] * f[2] + p[3][3] * f[3]) >> 16;
        for (int k = 0; k < 3; ++k) {
            const int c = (p[0][k] * f[0] + p[1][k] * f[1] + p[2][k] * f[2] + p[3][k] * f[3]) >> 16;
            cube_[i * 4 + k] = (uint8_t)((c * known + fogCube_[i * 3 + k] * (255 - known)) / 255);
        }
    }
}

void GlobePanel::look(const std::vector<uint8_t>& cube, int bytes, const Vec& p, float out[3])
{
    const double ax = std::fabs(p.x), ay = std::fabs(p.y), az = std::fabs(p.z);
    int side;
    double u, v, m;
    if (ax >= ay && ax >= az) { side = p.x > 0 ? 0 : 1; m = ax; u = p.y; v = p.z; }
    else if (ay >= az) { side = p.y > 0 ? 2 : 3; m = ay; u = p.x; v = p.z; }
    else { side = p.z > 0 ? 4 : 5; m = az; u = p.x; v = p.y; }
    const float fx = (float)((u / m * 0.5 + 0.5) * kSide + 0.5), fy = (float)((v / m * 0.5 + 0.5) * kSide + 0.5);
    const int x = std::min((int)fx, kCell - 2), y = std::min((int)fy, kCell - 2);
    const float tx = fx - x, ty = fy - y;
    const uint8_t* a = &cube[bytes * (((size_t)side * kCell + y) * kCell + x)];
    const uint8_t* b = a + bytes * kCell;
    for (int k = 0; k < 3; ++k)
        out[k] = (a[k] * (1 - tx) + a[k + bytes] * tx) * (1 - ty) + (b[k] * (1 - tx) + b[k + bytes] * tx) * ty;
}

bool GlobePanel::sameNet(const Inputs& in, int n) const
{
    const MapInfo &m = in.map, &o = netIn_.map;
    return haveNet_ && n == n_ && in.meshKey != 0 && in.meshKey == netIn_.meshKey && m.width == o.width && m.height == o.height &&
           m.wrapX == o.wrapX && m.gridWorldW == o.gridWorldW && m.gridWorldH == o.gridWorldH && m.ox == o.ox && m.oy == o.oy &&
           in.plots.size() == netPlots_.size() &&
           std::memcmp(in.plots.data(), netPlots_.data(), netPlots_.size() * sizeof(Plot)) == 0 &&
           std::memcmp(in.colours, netIn_.colours, sizeof in.colours) == 0;
}

Status GlobePanel::update(const Inputs& in, int n, const GlobeView& v, bool* changed)
{
    *changed = false;
    if (n < GlobeNet::MIN_N || in.map.width != GlobeNet::width(n) || in.map.height < 3 * n + 1 + 2 * GlobeNet::MARGIN)
        return Status::fail(Err::BadLayout, "minimap: the map is not the net of this globe");
    if (v.width < 32 || v.height < 32 || v.width > 2048 || v.height > 2048)
        return Status::fail(Err::BadLayout, "minimap: the panel's size");
    bool netChanged = false;
    const int netWidth = v.open < 1 ? kNetWidthNear : kNetWidth;
    if (!sameNet(in, n) || net_.width() != netWidth) {
        // the whole net, every place known; the places beside the net stand for the cells across the cut
        haveNet_ = false;
        Inputs& a = netIn_;
        a.fit = Fit::World;
        a.map = in.map;
        a.panel.width = a.panel.drawnWidth = netWidth;
        a.panel.paddingX = 0;
        const ContentRect c = contentRect(a.map);
        a.panel.height = std::max(16, (int)(netWidth * (c.ymax - c.ymin) / (c.xmax - c.xmin) + 0.5f));
        std::copy(std::begin(in.colours), std::end(in.colours), std::begin(a.colours));
        if (in.meshKey == 0 || in.meshKey != a.meshKey) {
            a.iceTriangles = in.iceTriangles;
            a.riverMesh = in.riverMesh;
            a.riverTriangles = in.riverTriangles;
            a.shoreline = in.shoreline;
            a.shoreError = in.shoreError;
            a.meshKey = in.meshKey;
        }
        netPlots_ = in.plots;
        a.plots = in.plots;
        for (int y = 0; y < a.map.height; ++y)
            for (int x = 0; x < a.map.width; ++x) {
                int q, r, cx, cy, turn;
                GlobeNet::toLattice(x, y, q, r);
                GlobeNet::canonical(n, q, r, cx, cy, turn);
                if (cx == x && cy == y) continue;
                Plot& p = a.plots[(size_t)y * a.map.width + x];
                const uint8_t rivers = p.riverEdges;
                p = in.plots[(size_t)cy * a.map.width + cx];
                p.riverEdges = rivers;
            }
        C5R_TRY(net_.update(a, &netChanged));
        if (n != n_ || ox_ != a.map.ox || oy_ != a.map.oy) {
            ox_ = a.map.ox;
            oy_ = a.map.oy;
            buildCube(n);
            netChanged = true;
        }
        if (netChanged) {
            x0_ = c.xmin;
            y1_ = c.ymax;
            scaleX_ = a.panel.width / (c.xmax - c.xmin);
            scaleY_ = a.panel.height / (c.ymax - c.ymin);
            cubeOld_ = true;
            partGround_.clear();
        }
        haveNet_ = true;
    }
    if (cubeOld_ && (v.open >= 1 || v.look == Look::World) && v.open > 0) {
        fillCube();
        cubeOld_ = false;
    }
    std::vector<uint8_t> marks;
    auto put = [&marks](const void* p, size_t s) { marks.insert(marks.end(), (const uint8_t*)p, (const uint8_t*)p + s); };
    for (const City& t : in.cities) { put(&t.plot, sizeof t.plot); put(in.colours[t.owner].a, 4); }
    for (const Dot& d : in.dots) { put(&d.plot, sizeof d.plot); put(d.rgba, 4); put(&d.size, sizeof d.size); }
    auto far = [](const Vec& p, const Vec& q) { return std::fabs(p.x - q.x) + std::fabs(p.y - q.y) + std::fabs(p.z - q.z) > 5e-4; };
    bool moved = !drawn_ || v.look != last_.look || v.width != last_.width || v.height != last_.height ||
                 std::fabs(v.lon - last_.lon) > 5e-4 || v.open != last_.open || (v.open < 1 && v.still != last_.still) || v.outline.size() != last_.outline.size();
    if (!moved && v.open < 1)   // a tenth of a pixel
        moved = std::fabs(v.part.scale / last_.part.scale - 1) > 5e-4 || std::hypot(v.part.x - last_.part.x, v.part.y - last_.part.y) * v.part.scale > 0.1;
    if (!moved && (v.look == Look::Globe || v.open < 1)) moved = far(v.axes.up, last_.axes.up) || far(v.axes.east, last_.axes.east);
    for (size_t i = 0; !moved && i < v.outline.size(); ++i) moved = far(v.outline[i], last_.outline[i]);
    if (!moved && !netChanged && marks == marks_) return Status::Ok();
    marks_.swap(marks);
    last_ = v;
    drawn_ = true;
    if (v.open <= 0) {
        drawPart(in, v);
    } else if (v.open < 1 && v.look == Look::World) {   // the two maps are not of one kind: one fades into the other
        drawPart(in, v);
        std::vector<uint8_t> part;
        part.swap(out_);
        draw(in, v);
        const int a = (int)(256 * smooth(0.35f, 1.0f, (float)v.open));
        for (size_t i = 0; i < out_.size(); ++i) out_[i] = (uint8_t)((part[i] * (256 - a) + out_[i] * a) >> 8);
    } else if (v.open < 1) {
        drawPart(in, v);
    } else {
        draw(in, v);
    }
    *changed = true;
    return Status::Ok();
}

void GlobePanel::draw(const Inputs& in, const GlobeView& v)
{
    const int w = v.width, h = v.height;
    w_ = w;
    h_ = h;
    out_.assign((size_t)w * h * 4, 255);
    const bool globe = v.look == Look::Globe;
    const double R = globe ? globeRadius(w, h) : worldScale(w, h), cx = 0.5 * w, cy = 0.5 * h;
    if (!globe && (worldW_ != w || worldH_ != h)) {
        worldW_ = w;
        worldH_ = h;
        world_.assign((size_t)w * h * 4, Spot{2, 0, 0});
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                for (int i = 0; i < 4; ++i) {
                    double s, l;
                    if (!worldToLatLon((x + 0.25 + 0.5 * (i & 1) - cx) / R, (cy - y - 0.25 - 0.5 * (i >> 1)) / R, s, l)) continue;
                    const double c = std::sqrt(1 - s * s);
                    world_[((size_t)y * w + x) * 4 + i] = Spot{(float)s, (float)(c * std::cos(l)), (float)(c * std::sin(l))};
                }
    }
    const double cosLon = std::cos(v.lon), sinLon = std::sin(v.lon);
    const float sun[3] = {-0.38f, 0.46f, 0.80f};
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float c[3];
            space(x, y, c);
            float sum[3] = {0, 0, 0};
            int hits = 0, tries = 0;
            // more samples where the ground is seen at a slant and at the rim
            const double mx = (x + 0.5 - cx) / R, my = (cy - y - 0.5) / R, d2 = mx * mx + my * my;
            const int k = globe && (d2 < 0.55 || d2 > 1.1) ? 1 : 2;
            for (int j = 0; j < k; ++j)
                for (int i = 0; i < k; ++i, ++tries) {
                    const double sx = (x + (i + 0.5) / k - cx) / R, sy = (cy - y - (j + 0.5) / k) / R;
                    Vec p;
                    float light = 1;
                    if (globe) {
                        const double d = sx * sx + sy * sy;
                        if (d >= 1) continue;
                        const double sz = std::sqrt(1 - d);
                        p = along(v.axes, sx, sy, sz);
                        light = 0.50f + 0.62f * std::max(0.0f, (float)(sx * sun[0] + sy * sun[1] + sz * sun[2]));
                    } else {
                        const Spot& a = world_[((size_t)y * w + x) * 4 + j * 2 + i];
                        if (a.z > 1) continue;
                        p = vec(a.x * cosLon - a.y * sinLon, a.x * sinLon + a.y * cosLon, a.z);
                    }
                    float t[3];
                    look(cube_, 4, p, t);
                    for (int m = 0; m < 3; ++m) sum[m] += t[m] * light;
                    ++hits;
                }
            if (globe) {   // the air: a thin blue ring outside, a breath of it inside the rim
                const float d = (float)((std::sqrt(d2) - 1) * R);
                const float glow = d > -0.5f ? 0.85f * std::exp(-std::max(d, 0.0f) / 2.2f) : 0.45f * smooth(-0.10f * (float)R, 0, d);
                const float air[3] = {112, 170, 235};
                if (hits < tries) for (int m = 0; m < 3; ++m) c[m] += (air[m] - c[m]) * 0.85f * std::exp(-std::max(d, 0.0f) / 2.2f);
                if (hits) for (int m = 0; m < 3; ++m) sum[m] += (air[m] * hits - sum[m]) * std::min(glow, 0.45f);
            }
            uint8_t* o = &out_[4 * ((size_t)y * w + x)];
            for (int m = 0; m < 3; ++m) o[m] = (uint8_t)std::min(255.0f, (c[m] * (tries - hits) + sum[m]) / tries + 0.5f);
        }
    drawMarks(in, v, false);
}

void GlobePanel::drawPart(const Inputs& in, const GlobeView& v)
{
    const int w = v.width, h = v.height;
    w_ = w;
    h_ = h;
    // only the marks are new: a blinking dot, the camera's window
    const GlobeView& o = partView_;
    auto same = [](const Vec& a, const Vec& b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
    if (partGround_.size() == (size_t)w * h * 4 && o.width == w && o.height == h && o.look == v.look && o.open == v.open && o.still == v.still &&
        o.part.x == v.part.x && o.part.y == v.part.y && o.part.scale == v.part.scale && same(o.axes.up, v.axes.up) && same(o.axes.east, v.axes.east)) {
        out_ = partGround_;
        drawMarks(in, v, true);
        return;
    }
    out_.assign((size_t)w * h * 4, 255);
    const bool globe = v.look == Look::Globe;
    const float open = globe ? (float)v.open : 0.0f;   // how much of the planet is to be seen in it
    const double k = roundness(v), s = v.part.scale;
    const float sun[3] = {-0.38f, 0.46f, 0.80f};
    // more samples when a cell is small in the picture and it lies still
    const int m = v.still && s * GlobeNet::EDGE / n_ < 9 ? 2 : 1;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float fog[3], sum[3] = {0, 0, 0}, beside[3];
            // it lies still behind the map, as large as it is on the game's own minimap
            parchment((x + 0.5) / 320, (y + 0.5) / 380, fog);
            space(x, y, beside);
            for (int c = 0; c < 3; ++c) beside[c] = fog[c] + (beside[c] - fog[c]) * smooth(0.1f, 0.7f, open);
            for (int j = 0; j < m; ++j)
                for (int i = 0; i < m; ++i) {
                    const double px = v.part.x + (x + (i + 0.5) / m - 0.5 * w) / s, py = v.part.y + (0.5 * h - y - (j + 0.5) / m) / s;
                    bool on;
                    const Vec p = fromPart(v.axes, k, px, py, on);
                    float t[3] = {beside[0], beside[1], beside[2]};
                    const float d = open > 0 ? (float)((std::hypot(px, py) - k) * s) : -1e6f;
                    float air = open * 0.85f * std::exp(-std::max(d, 0.0f) / 2.2f);
                    if (on) {
                        float f[3] = {fog[0], fog[1], fog[2]};
                        const float wrapped = smooth(0.4f, 1.0f, open);   // the parchment comes to lie on the globe
                        if (wrapped > 0) {
                            look(fogCube_, 3, p, f);
                            for (int c = 0; c < 3; ++c) f[c] = fog[c] + (f[c] - fog[c]) * wrapped;
                        }
                        onNet(p, f, t);
                        const float l = 0.50f + 0.62f * std::max(0.0f, (float)(dot(p, v.axes.east) * sun[0] + dot(p, v.axes.north) * sun[1] + dot(p, v.axes.up) * sun[2]));
                        for (int c = 0; c < 3; ++c) t[c] *= 1 + (l - 1) * open;
                        air = open * 0.45f * smooth(-0.10f * (float)(k * s), 0, d);
                    }
                    const float blue[3] = {112, 170, 235};
                    for (int c = 0; c < 3; ++c) sum[c] += t[c] + (blue[c] - t[c]) * air;
                }
            uint8_t* const o = &out_[4 * ((size_t)y * w + x)];
            for (int c = 0; c < 3; ++c) o[c] = (uint8_t)std::max(0.0f, std::min(255.0f, sum[c] / (m * m) + 0.5f));
        }
    partGround_ = out_;
    partView_ = v;
    drawMarks(in, v, true);
}

// the cities, the dots and what the camera sees
void GlobePanel::drawMarks(const Inputs& in, const GlobeView& v, bool part)
{
    const int w = v.width, h = v.height;
    const bool globe = v.look == Look::Globe;
    const double R = part ? v.part.scale : globe ? globeRadius(w, h) : worldScale(w, h), cx = 0.5 * w, cy = 0.5 * h;
    const double k = roundness(v);
    Canvas canvas{out_, w, h};
    auto project = [&](const Vec& p, double& x, double& y) {
        if (part) {
            if (!toPart(v.axes, k, p, x, y)) return -1.0;
            const double r = std::hypot(x, y) / k;   // the edge is only one when it is the globe's
            x = cx + (x - v.part.x) * R;
            y = cy - (y - v.part.y) * R;
            return globe && v.open > 0 ? std::sqrt(std::max(0.0, 1 - r * r)) : 1.0;
        }
        if (globe) {
            x = cx + dot(p, v.axes.east) * R;
            y = cy - dot(p, v.axes.north) * R;
            return dot(p, v.axes.up);
        }
        sphereToWorld(p, v.lon, x, y);
        x = cx + x * R;
        y = cy - y * R;
        return 1.0;
    };
    auto mark = [&](int plot, const uint8_t rgba[4], float radius) {
        // on the game's own minimap the fog is drawn over the marks: nothing shows on a plot never seen
        if (!(in.plots[(size_t)plot].flags & kExplored)) return;
        int q, r;
        GlobeNet::toLattice(plot % in.map.width, plot / in.map.width, q, r);
        double x, y;
        const double z = project(GlobeNet::toSphere(n_, q, r), x, y);
        if (z < 0.06 || !rgba[3]) return;
        const float dark[3] = {12, 12, 16}, c[3] = {(float)rgba[0], (float)rgba[1], (float)rgba[2]};
        const float a = smooth(0.06f, 0.2f, (float)z);
        canvas.disc(x, y, radius + 1, dark, 0.7f * a);
        canvas.disc(x, y, radius, c, a);
    };
    for (const City& t : in.cities) mark(t.plot, in.colours[t.owner].a, 2.2f);
    for (const Dot& d : in.dots) mark(d.plot, d.rgba, 2.8f * d.size);

    if (v.outline.size() > 2) {
        std::vector<float> dark((size_t)w * h, 0.0f), line((size_t)w * h, 0.0f);
        const size_t m = v.outline.size();
        for (size_t i = 0; i < m; ++i) {
            double ax, ay, bx, by;
            const double za = project(v.outline[i], ax, ay), zb = project(v.outline[(i + 1) % m], bx, by);
            if (za < 0 || zb < 0 || ((part || !globe) && std::hypot(ax - bx, ay - by) > 0.4 * w && (part ? R * k < w : true))) continue;   // behind the globe; round the map's sides
            canvas.cover(dark, ax, ay, bx, by, 1.5f);
            canvas.cover(line, ax, ay, bx, by, 0.7f);
        }
        const float black[3] = {0, 0, 0}, white[3] = {255, 250, 235};
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                canvas.mix(x, y, black, 0.45f * dark[(size_t)y * w + x]);
                canvas.mix(x, y, white, line[(size_t)y * w + x]);
            }
    }
}

}}  // namespace c5r::minimap
