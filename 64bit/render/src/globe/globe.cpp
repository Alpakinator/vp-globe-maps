// globe.cpp - see c5r/globe/globe.h
// SPDX-License-Identifier: GPL-3.0-or-later
#include "c5r/globe/globe.h"
#include "c5r/globe/ahead.h"

#include "../../../shell/common/globe_flat.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

namespace c5r {
namespace globe {
namespace {

using GlobeNet::Vec;

const double kTallest = 90.0;   // nothing on the ground stands higher (world units)

std::atomic<int> s_announced{0};
std::atomic<bool> s_on{false};
std::atomic<double> s_flatter{0.0};
Frame s_f;

// per plot of the storage grid (height(N) + the engine's 4 margin rows): the sphere point of its centre, how many steps
// it is from the drawn net (0 inside), and whether it is a cell's own place
struct Table {
    int n = 0, w = 0, h = 0;
    std::vector<float> p;
    std::vector<uint8_t> away, own;
    // squares of kSide x kSide places of the height field: a ball on the sphere around the plots that are nearest to a
    // point in one (middle, how far their centres reach, as an angle), and up to which half diagonal (squared) this frame
    // shows nothing of a box whose middle lies there
    int cols = 0, rows = 0;
    std::vector<double> ball;
    std::vector<float> dark;
    std::vector<float> fine;             // the sphere points of the height field's quarter plots, from its first corner on
} s_t;

const int kSide = 4;
const double kFlat[2] = {60, 160}, kLow = -60, kHigh = 200;   // boxes of a plot or of a wonder, between these heights

void build(int n) {
    Table& t = s_t;
    t.n = n;
    t.w = GlobeNet::width(n);
    t.h = GlobeNet::height(n);
    const size_t c = static_cast<size_t>(t.w) * t.h;
    t.p.assign(c * 3, 0);
    t.away.assign(c, 0);
    t.own.assign(c, 0);
    for (int y = 0; y < t.h; ++y)
        for (int x = 0; x < t.w; ++x) {
            int q, r;
            GlobeNet::toLattice(x, y, q, r);
            const Vec v = GlobeNet::toSphere(n, q, r);
            const size_t i = static_cast<size_t>(y) * t.w + x;
            t.p[i * 3] = static_cast<float>(v.x);
            t.p[i * 3 + 1] = static_cast<float>(v.y);
            t.p[i * 3 + 2] = static_cast<float>(v.z);
            int cx, cy, turn;
            GlobeNet::canonical(n, q, r, cx, cy, turn);
            t.own[i] = cx == x && cy == y;
            // steps to the net: rows beyond a pole, and hexes east or west of the cap's triangle
            const int a = r > 2 * n ? q : -q, b = r > 2 * n ? r : 3 * n - r;
            if (b > 2 * n) {
                int m = 2 * a + b - 3 * n;   // half steps from the first apex
                m = ((m % (2 * n)) + 2 * n) % (2 * n);
                if (m > n) m = 2 * n - m;
                const int half = b <= 3 * n ? 3 * n - b : 0;
                const int side = m > half ? (m - half + 1) / 2 : 0;
                t.away[i] = static_cast<uint8_t>(std::min(255, std::max(side, b - 3 * n)));
            }
        }
    t.fine.clear();
    t.fine.reserve(static_cast<size_t>(4 * t.w + 1) * (4 * (t.h + 4) + 1) * 3);
    for (int j = 0; j <= 4 * (t.h + 4); ++j)
        for (int i = 0; i <= 4 * t.w; ++i) {
            const double Y = j * 0.25 - 2;
            const Vec v = GlobeNet::toSphere(n, i * 0.25 - 0.5 - Y * 0.5, Y - GlobeNet::MARGIN);
            t.fine.insert(t.fine.end(), {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)});
        }
    t.cols = (t.w + kSide - 1) / kSide;
    t.rows = (t.h + 4 + kSide - 1) / kSide;
    t.ball.assign(static_cast<size_t>(t.cols) * t.rows * 4, 0);
    t.dark.assign(static_cast<size_t>(t.cols) * t.rows, 0);
    for (int k = 0; k < t.cols * t.rows; ++k) {
        // the field's rows begin two below the storage's, and an odd row stands half a plot to the east
        const int x0 = k % t.cols * kSide - 3, y0 = std::max(0, k / t.cols * kSide - 4), x1 = x0 + kSide + 5, y1 = std::min(t.h, k / t.cols * kSide + kSide + 2);
        const auto at = [](int x, int y) { const float* v = &s_t.p[(static_cast<size_t>(y) * s_t.w + (x + s_t.w) % s_t.w) * 3]; return GlobeNet::vec(v[0], v[1], v[2]); };
        Vec m = GlobeNet::vec(0, 0, 0);
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) {
                const Vec v = at(x, y);
                m = GlobeNet::vec(m.x + v.x, m.y + v.y, m.z + v.z);
            }
        double* b = &t.ball[static_cast<size_t>(k) * 4];
        b[3] = GlobeNet::PI;     // plots from all sides: never hidden as one
        if (GlobeNet::dot(m, m) < 1) continue;
        m = GlobeNet::unit(m);
        double least = 1;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) least = std::min(least, GlobeNet::dot(m, at(x, y)));
        b[0] = m.x;
        b[1] = m.y;
        b[2] = m.z;
        b[3] = std::acos(std::max(-1.0, least)) + 1e-3;
    }
}

bool invert(const double m[16], double out[16]) {
    double a[4][8];
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            a[i][j] = m[i * 4 + j];
            a[i][j + 4] = i == j;
        }
    for (int c = 0; c < 4; ++c) {
        int p = c;
        for (int i = c + 1; i < 4; ++i)
            if (std::fabs(a[i][c]) > std::fabs(a[p][c])) p = i;
        if (!(std::fabs(a[p][c]) > 1e-12)) return false;
        std::swap_ranges(a[c], a[c] + 8, a[p]);
        const double d = a[c][c];
        for (double& v : a[c]) v /= d;
        for (int i = 0; i < 4; ++i)
            if (i != c) {
                const double k = a[i][c];
                for (int j = 0; j < 8; ++j) a[i][j] -= k * a[c][j];
            }
    }
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) out[i * 4 + j] = a[i][j + 4];
    return true;
}

inline void fromSphereAxes(const Frame& f, const Vec& p, double h, double out[3]) {
    const double k = f.radius + h;
    out[0] = GlobeNet::dot(p, f.east) * k;
    out[1] = GlobeNet::dot(p, f.north) * k;
    out[2] = GlobeNet::dot(p, f.up) * k - f.radius;
}

// A place on the globe -> on the ball. On the ball ground is stretched across the way from the middle, by up to 1.6 where any
// can be in view; on the far side of the globe without end, and only a bound for its angle from the camera is known.
inline Vec onBall(const Frame& f, const Vec& p) { return GlobeFlat_Turned(p, f.up, f.flat); }
inline double stretch(const Frame& f) { return f.flat < 1 ? 1.6 : 1; }
inline bool farSide(const Frame& f, const Vec& p) { return f.flat < 1 && GlobeNet::dot(p, f.up) < -0.5; }
// the cosine of the least angle from the camera's direction
inline double leastAway(const Frame& f, const Vec& p) {
    const auto angle = [](double c) { return std::acos(std::max(-1.0, std::min(1.0, c))); };
    return std::cos(std::max(0.0, angle(GlobeNet::dot(p, f.up)) * f.flat - angle(GlobeNet::dot(f.eyeDir, f.up))));
}

// What boxHidden finds for every box of the size above on a whole square of plots, found once a frame: most of a globe is
// behind it or beside the picture, and everything on it is asked about.
void darken(const Frame& f) {
    Table& t = s_t;
    for (size_t k = 0; k < t.dark.size(); ++k) {
        const double* b = &t.ball[k * 4];
        t.dark[k] = -1;
        if (b[3] >= 1) continue;
        const Vec p = onBall(f, GlobeNet::vec(b[0], b[1], b[2]));
        const bool behind = farSide(f, GlobeNet::vec(b[0], b[1], b[2]));
        const double c = behind ? leastAway(f, GlobeNet::vec(b[0], b[1], b[2])) : GlobeNet::dot(p, f.eyeDir);
        double low[3], high[3];
        fromSphereAxes(f, p, kLow, low);
        fromSphereAxes(f, p, kHigh, high);
        for (const double flat : kFlat) {      // boxHidden's own test, for the farthest plot and the tallest box
            const double reach = (flat + 40) * 1.25 * stretch(f), lean = reach / f.radius, tall = (kHigh - kLow) * 0.5;
            if (lean >= 1) break;
            const double edge = f.horizon + lean * 1.05 + b[3];
            bool no = edge < GlobeNet::PI && c < std::cos(edge);
            const double ball = std::sqrt(reach * reach + tall * tall) + reach * lean * 0.5 + (f.radius + kHigh) * b[3];
            if (!behind) for (const double* q : f.planes)
                no = no || std::max(q[0] * low[0] + q[1] * low[1] + q[2] * low[2], q[0] * high[0] + q[1] * high[1] + q[2] * high[2]) + q[3] < -ball;
            if (!no) break;
            t.dark[k] = static_cast<float>(flat * flat);
        }
    }
}

}  // namespace

std::atomic<bool> s_far{false};
bool announcedFar() { return s_far.load(); }
void announce(int n, bool far) {
    s_far.store(far);
    n = n >= GlobeNet::MIN_N && n <= GlobeNet::MAX_N ? n : 0;
    static std::once_flag once;
    if (n)
        std::call_once(once, [] {   // the longest first
            bendAhead();
            sunGroundAhead();
            skyAhead();
            groundPaintAhead();
            fow::cloudAhead();
            fow::particlesAhead();
            groundOverlayAhead();
        });
    s_announced.store(n);   // after it: Bend::prepare() waits for what was asked for
}
void flatter(double share) { s_flatter.store(share); }
int announced() { return s_announced.load(); }
void switchOff() { s_on.store(false); }
bool on() { return s_on.load(std::memory_order_relaxed); }
const Frame& frame() { return s_f; }
static Ways s_ways;
static bool s_waysOld = true;

bool beginFrame(const heightfield::HeightGrid& g, const float view[16], const float proj[16]) {
    const int n = announced();
    if (!n || !heightfield::gridFitsMap(g, GlobeNet::width(n), GlobeNet::height(n)) || !g.wrapX) {
        switchOff();
        return false;
    }
    if (s_t.n != n) build(n);
    Frame f;
    f.n = n;
    f.radius = GlobeNet::radius(n);
    f.place.sx = g.sx;
    f.place.sy = g.sy;
    f.place.ox = g.ox;
    f.place.oy = g.oy;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            float a = 0;
            for (int k = 0; k < 4; ++k) a += view[i * 4 + k] * proj[k * 4 + j];
            f.viewProj[i * 4 + j] = a;
        }
    double v[16], iv[16];
    for (int i = 0; i < 16; ++i) v[i] = view[i];
    if (!invert(v, iv)) {
        switchOff();
        return false;
    }
    // the ray through the middle of the view meets the ground
    const double ex = iv[12], ey = iv[13], ez = iv[14];
    const double larger = GlobeFlat_Factor(s_flatter.load(), ez, f.radius);
    f.radius *= larger;
    f.flat = 1 / larger;
    double dx = iv[8], dy = iv[9], dz = iv[10];
    if (dz > 0) { dx = -dx; dy = -dy; dz = -dz; }
    const double s = dz < -1e-3 ? ez / -dz : 0;
    f.tx = ex + dx * s;
    f.ty = ey + dy * s;
    f.place.toLattice(f.tx, f.ty, f.q, f.r);
    f.up = GlobeNet::toSphere(n, f.q, f.r);
    // north up everywhere; exactly on a pole the longitude of the net's own column stands in
    Vec e = GlobeNet::vec(-f.up.y, f.up.x, 0);
    if (GlobeNet::dot(e, e) < 1e-16) {
        const double l = 2 * GlobeNet::PI * (std::floor((f.q + 0.5) / n) + 0.5 + (f.r > 1.5 * n ? 1 : 0)) / 5;
        e = GlobeNet::vec(-std::sin(l), std::cos(l), 0);
    }
    f.east = GlobeNet::unit(e);
    f.north = GlobeNet::cross(f.up, f.east);
    double p[16];
    for (int i = 0; i < 16; ++i) p[i] = proj[i];
    // the view matrix with the origin moved to the touching point, in double: the translation cancels before rounding
    double vt[16];
    std::memcpy(vt, v, sizeof vt);
    for (int j = 0; j < 4; ++j) vt[12 + j] = f.tx * v[j] + f.ty * v[4 + j] + v[12 + j];
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            double a = 0;
            for (int k = 0; k < 4; ++k) a += vt[i * 4 + k] * p[k * 4 + j];
            f.proj[i * 4 + j] = a;
        }
    if (!invert(f.proj, f.unproj)) {
        switchOff();
        return false;
    }
    for (int k = 0; k < 6; ++k) {
        for (int i = 0; i < 4; ++i) {
            const double x = f.proj[i * 4], y = f.proj[i * 4 + 1], z = f.proj[i * 4 + 2], w = f.proj[i * 4 + 3];
            f.planes[k][i] = k == 0 ? w + x : k == 1 ? w - x : k == 2 ? w + y : k == 3 ? w - y : k == 4 ? z : w - z;
        }
        const double l = std::sqrt(f.planes[k][0] * f.planes[k][0] + f.planes[k][1] * f.planes[k][1] + f.planes[k][2] * f.planes[k][2]);
        if (l > 0)
            for (double& a : f.planes[k]) a /= l;
    }
    f.eye[0] = ex - f.tx;
    f.eye[1] = ey - f.ty;
    f.eye[2] = ez;
    const double c[3] = {f.eye[0], f.eye[1], f.eye[2] + f.radius};
    const double d = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
    f.eyeDir = GlobeNet::vec((c[0] * f.east.x + c[1] * f.north.x + c[2] * f.up.x) / d,
                             (c[0] * f.east.y + c[1] * f.north.y + c[2] * f.up.y) / d,
                             (c[0] * f.east.z + c[1] * f.north.z + c[2] * f.up.z) / d);
    f.cosHorizon = d > f.radius ? std::cos(std::min(GlobeNet::PI, std::acos(f.radius / d) + std::acos(f.radius / (f.radius + kTallest)))) : -1;
    f.horizon = std::acos(std::max(-1.0, std::min(1.0, f.cosHorizon)));
    f.across = 1 / (64.0 * kSide * f.place.sx);
    f.along = 1 / (64.0 * kSide * f.place.sy);
    darken(f);
    s_f = f;
    s_waysOld = true;
    s_on.store(true);
    return true;
}

Vec ofBall(const Vec& p) { return GlobeFlat_Turned(p, s_f.up, 1 / s_f.flat); }
void bend(double x, double y, double z, double out[3]) {
    const Frame& f = s_f;
    double q, r;
    f.place.toLattice(x, y, q, r);
    fromSphereAxes(f, onBall(f, GlobeNet::toSphere(f.n, q, r)), z, out);
    out[0] += f.tx;
    out[1] += f.ty;
}

namespace {
// the storage plot nearest a flat place; rows beyond the table are held at its first and last
size_t plotAt(const Frame& f, double x, double y) {
    double q, r;
    f.place.toLattice(x, y, q, r);
    int iq = static_cast<int>(std::floor(q + 0.5)), ir = static_cast<int>(std::floor(r + 0.5));
    const double s = -q - r;
    const int is = static_cast<int>(std::floor(s + 0.5));
    const double dq = std::fabs(iq - q), dr = std::fabs(ir - r), ds = std::fabs(is - s);
    if (dq > dr && dq > ds) iq = -ir - is;
    else if (dr > ds) ir = -iq - is;
    ir = std::min(std::max(ir, -static_cast<int>(GlobeNet::MARGIN)), s_t.h - 1 - GlobeNet::MARGIN);
    int px, py;
    GlobeNet::toStorage(f.n, iq, ir, px, py);
    return static_cast<size_t>(py) * s_t.w + px;
}
}  // namespace

bool boxHidden(float x0, float x1, float y0, float y1, float z0, float z1) {
    const Frame& f = s_f;
    const double hx = (x1 - x0) * 0.5, hy = (y1 - y0) * 0.5, hz = (z1 - z0) * 0.5;
    const double flat2 = hx * hx + hy * hy;
    if (flat2 <= kFlat[1] * kFlat[1] && z0 >= kLow && z1 <= kHigh) {
        const double x = ((x0 + x1) * 0.5 + f.place.ox) * f.across, y = ((y0 + y1) * 0.5 + f.place.oy) * f.along;
        if (x >= 0 && x < s_t.cols && y >= 0 && y < s_t.rows && flat2 <= s_t.dark[static_cast<size_t>(y) * s_t.cols + static_cast<size_t>(x)]) return true;
    }
    const double flat = std::sqrt(flat2);
    const size_t i = plotAt(f, (x0 + x1) * 0.5, (y0 + y1) * 0.5);
    if (s_t.away[i] > 1 + flat / 55.0) return true;   // wholly in a gap of the net
    const Vec own = GlobeNet::vec(s_t.p[i * 3], s_t.p[i * 3 + 1], s_t.p[i * 3 + 2]);
    const Vec p = onBall(f, own);
    const bool behind = farSide(f, own);
    // the box as a ball around its plot's centre: up to 40 from the box's middle, and hexes are stretched up to a fifth
    const double reach = (flat + 40.0) * 1.25 * stretch(f);
    const double lean = reach / f.radius;
    if (lean < 1) {
        const double c = behind ? leastAway(f, own) : GlobeNet::dot(p, f.eyeDir);
        const double horizon = f.horizon + lean * 1.05;
        if (horizon < GlobeNet::PI) {
            thread_local double last = -1, edge = 0;   // boxes of one size come in rows
            if (last != horizon) edge = std::cos(last = horizon);
            if (c < edge) return true;
        }
    } else return false;
    if (behind) return false;
    double b[3];
    fromSphereAxes(f, p, (z0 + z1) * 0.5, b);
    const double ball = std::sqrt(reach * reach + hz * hz) + reach * lean * 0.5;
    for (const double* k : f.planes)
        if (k[0] * b[0] + k[1] * b[1] + k[2] * b[2] + k[3] < -ball) return true;
    return false;
}

bool offSeams(float x0, float x1, float y0, float y1) {
    // globe_hlsl.h's strip beyond the eastern edge of a polar triangle, for the four corners
    const Frame& f = s_f;
    const double n = f.n, wide = 0.8;
    double q[4], r[4], high = -1e9, low = 1e9;
    for (int i = 0; i < 4; ++i) {
        f.place.toLattice((i & 1) ? x1 : x0, (i & 2) ? y1 : y0, q[i], r[i]);
        high = std::max(high, r[i]);
        low = std::min(low, r[i]);
    }
    for (int north = 0; north < 2; ++north) {
        if (north ? high <= 2 * n : low >= n) continue;
        double west = 1e9, east = -1e9;      // columns along that edge
        for (int i = 0; i < 4; ++i) {
            const double e = north ? q[i] + r[i] : 3 * n - q[i] - r[i];
            west = std::min(west, e);
            east = std::max(east, e);
        }
        // the edges are where that is a whole number of n
        if (std::floor(east / n) * n >= west - wide) return false;
    }
    return true;
}

bool wayTo(int x0, int y0, int x1, int y1, float& dx, float& dy) {
    const Frame& f = s_f;
    int q, r, best = 17;
    GlobeNet::toLattice(x0, y0, q, r);
    for (int b = -16; b <= 16; ++b)
        for (int a = -16; a <= 16; ++a) {
            const int steps = (std::abs(a) + std::abs(b) + std::abs(a + b)) / 2;
            if (steps >= best) continue;
            int x, y, turn;
            GlobeNet::canonical(f.n, q + a, r + b, x, y, turn);
            if (x != x1 || y != y1) continue;
            best = steps;
            dx = static_cast<float>(64.0 * (a + 0.5 * b) * f.place.sx);
            dy = static_cast<float>(64.0 * b * f.place.sy);
        }
    return best < 17;
}

bool onCopy(float x, float y) { return !s_t.own[plotAt(s_f, x, y)]; }

bool inNet(double x, double y) {
    const Frame& f = s_f;
    double q, r, q1, r1;
    f.place.toLattice(x, y, q, r);
    GlobeNet::fromSphere(f.n, GlobeNet::toSphere(f.n, q, r), q1, r1);
    const double around = 5.0 * f.n;
    q1 -= q;
    q1 -= around * std::floor(q1 / around + 0.5);
    return std::fabs(q1) < 0.02 && std::fabs(r1 - r) < 0.02;
}

void steps(double x, double y, double east[3], double north[3]) {
    double at[3], e[3], n[3];
    bend(x, y, 0, at);
    bend(x + 1, y, 0, e);
    bend(x, y + 1, 0, n);
    double le = 0, ln = 0, both = 0;
    for (int i = 0; i < 3; ++i) {
        e[i] -= at[i];
        n[i] -= at[i];
        le += e[i] * e[i];
        ln += n[i] * n[i];
        both += e[i] * n[i];
    }
    if (le > 0.25 && le < 4 && ln > 0.25 && ln < 4 && std::fabs(both) < 0.8 * std::sqrt(le * ln)) {
        std::copy(e, e + 3, east);
        std::copy(n, n + 3, north);
        return;
    }
    // a cut runs between them, or there is a pole: any two directions along the ground will do
    const double up[3] = {(at[0] - s_f.tx) / s_f.radius, (at[1] - s_f.ty) / s_f.radius, at[2] / s_f.radius + 1};
    const double l = std::sqrt(up[1] * up[1] + up[2] * up[2]);
    if (l > 0.1) {
        const double a[3] = {0, up[2] / l, -up[1] / l};
        north[0] = a[0], north[1] = a[1], north[2] = a[2];
    } else north[0] = 0, north[1] = 1, north[2] = 0;
    east[0] = north[1] * up[2] - north[2] * up[1];
    east[1] = north[2] * up[0] - north[0] * up[2];
    east[2] = north[0] * up[1] - north[1] * up[0];
}

bool groundTurn(const heightfield::HeightGrid& g, double sampleX, double sampleY, float& c, float& s) {
    c = 1;
    s = 0;
    const int n = s_announced.load();
    if (!n || g.samplesX != 64u * GlobeNet::width(n) || g.samplesY != 64u * (GlobeNet::height(n) + 4)) return false;
    const double y = (sampleY - 128) / 64, r = y - GlobeNet::MARGIN, q = (sampleX - 32) / 64 - y * 0.5;
    const Vec up = GlobeNet::toSphere(n, q, r), ahead = GlobeNet::toSphere(n, q + 0.01, r);
    const Vec east = GlobeNet::vec(-up.y, up.x, 0), north = GlobeNet::cross(up, east);
    const double e = GlobeNet::dot(ahead, east), o = GlobeNet::dot(ahead, north), l = std::sqrt(e * e + o * o);
    if (!(l > 1e-9)) return true;   // a pole: any side will do
    c = static_cast<float>(e / l);
    s = static_cast<float>(o / l);
    return true;
}

bool inverse(const double m[16], double out[16]) { return invert(m, out); }

float facing(double x, double y) {
    if (!on()) return 0;
    double q, r;
    s_f.place.toLattice(x, y, q, r);
    const Vec up = onBall(s_f, GlobeNet::toSphere(s_f.n, q, r)), ahead = onBall(s_f, GlobeNet::toSphere(s_f.n, q + 0.01, r));
    // the flat x and y of that ground, and the picture's own x laid onto it
    const double d = GlobeNet::dot(ahead, up);
    const Vec along = GlobeNet::vec(ahead.x - up.x * d, ahead.y - up.y * d, ahead.z - up.z * d);
    return static_cast<float>(std::atan2(GlobeNet::dot(s_f.east, GlobeNet::cross(up, along)), GlobeNet::dot(s_f.east, along)));
}

const Ways& ways() {
    Ways& w = s_ways;
    if (!s_waysOld) return w;
    s_waysOld = false;
    const int rows = s_t.h + 4;              // the height field goes four plots further
    w.of.assign(static_cast<size_t>(s_t.w) * rows, Ways::kHidden);
    w.way.assign({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});
    w.any = false;
    const Frame& f = s_f;
    const double dx = 64.0 * f.place.sx, dy = 64.0 * f.place.sy;
    std::vector<uint8_t> gone(static_cast<size_t>((s_t.w + 7) / 8) * ((rows + 7) / 8));   // eight by eight plots at once
    for (int by = 0; by < rows; by += 8)
        for (int bx = 0; bx < s_t.w; bx += 8) {
            const double x = bx * dx - f.place.ox, y = by * dy - f.place.oy;
            gone[static_cast<size_t>(by / 8) * ((s_t.w + 7) / 8) + bx / 8] =
                boxHidden(static_cast<float>(x), static_cast<float>(x + 8 * dx), static_cast<float>(y), static_cast<float>(y + 8 * dy), 0, 20);
        }
    for (int py = 0; py < rows; ++py)
        for (int px = 0; px < s_t.w; ++px) {
            if (gone[static_cast<size_t>(py / 8) * ((s_t.w + 7) / 8) + px / 8]) {
                px |= 7;
                continue;
            }
            const double x = px * dx - f.place.ox, y = py * dy - f.place.oy;
            if (boxHidden(static_cast<float>(x), static_cast<float>(x + dx), static_cast<float>(y), static_cast<float>(y + dy), 0, 20)) continue;
            const double cx = x + dx * 0.5, cy = y + dy * 0.5;
            float m[16];
            size_t k = 0;
            double ox = cx, oy = cy;
            if (unfold(cx, cy, m)) {
                ox = cx * m[0] + cy * m[4] + m[12];
                oy = cx * m[1] + cy * m[5] + m[13];
                const size_t n = w.way.size() / 16;
                for (k = 1; k < n; ++k) {      // the same way: it takes this place to the same one
                    const float* o = &w.way[k * 16];
                    if (std::fabs(cx * o[0] + cy * o[4] + o[12] - ox) + std::fabs(cx * o[1] + cy * o[5] + o[13] - oy) < 1) break;
                }
                if (k == n) w.way.insert(w.way.end(), m, m + 16);
            }
            w.of[static_cast<size_t>(py) * s_t.w + px] = static_cast<uint8_t>(k);
            // the box holds what is really on the screen, a quarter of a plot more at most
            if (w.any) {
                bool within = true;    // a plot that lies in it already adds nothing
                for (int c = 0; c < 4; ++c) {
                    const double sx = x + dx * (c & 1), sy = y + dy * (c >> 1);
                    const float ux = static_cast<float>(k ? sx * m[0] + sy * m[4] + m[12] : sx), uy = static_cast<float>(k ? sx * m[1] + sy * m[5] + m[13] : sy);
                    within = within && ux >= w.box[0] && uy >= w.box[1] && ux <= w.box[2] && uy <= w.box[3];
                }
                if (within) continue;
            }
            for (int j = 0; j <= 4; ++j)
                for (int i = 0; i <= 4; ++i) {
                    const double sx = x + dx * i / 4, sy = y + dy * j / 4;
                    double e[3], c[4];
                    const float* at = &s_t.fine[(static_cast<size_t>(4 * py + j) * (4 * s_t.w + 1) + 4 * px + i) * 3];
                    const Vec v = onBall(f, GlobeNet::vec(at[0], at[1], at[2]));
                    if (GlobeNet::dot(v, f.eyeDir) < f.cosHorizon) continue;
                    fromSphereAxes(f, v, 0, e);
                    for (int l = 0; l < 4; ++l) c[l] = e[0] * f.proj[l] + e[1] * f.proj[4 + l] + e[2] * f.proj[8 + l] + f.proj[12 + l];
                    if (c[3] <= 0 || std::fabs(c[0]) > c[3] * 1.05 || std::fabs(c[1]) > c[3] * 1.05) continue;
                    const float ux = static_cast<float>(k ? sx * m[0] + sy * m[4] + m[12] : sx), uy = static_cast<float>(k ? sx * m[1] + sy * m[5] + m[13] : sy);
                    if (!w.any) { w.box[0] = w.box[2] = ux; w.box[1] = w.box[3] = uy; }
                    w.any = true;
                    w.box[0] = std::min(w.box[0], ux);
                    w.box[1] = std::min(w.box[1], uy);
                    w.box[2] = std::max(w.box[2], ux);
                    w.box[3] = std::max(w.box[3], uy);
                }
        }
    return w;
}

bool unfold(double x, double y, float way[16]) {
    if (!on()) return false;
    const Frame& f = s_f;
    const double N = f.n;
    double q, r;
    f.place.toLattice(x, y, q, r);
    const bool north = f.r > 2 * N, polar = north || f.r < N;
    const auto mirror = [&](double& a, double& b) { if (!north) { a = -a; b = 3 * N - b; } };
    double mq = q, mr = r, tq = f.q, tr = f.r;
    mirror(mq, mr);
    mirror(tq, tr);
    const bool turn = polar && mr > 2 * N;
    double k = 0, own = 0, d = 0, shift = 0;
    if (turn) {
        k = std::floor((2 * mq + mr - 2 * N) / (2 * N));
        own = std::floor((2 * tq + tr - 2 * N) / (2 * N));
        d = k - own;
        d -= 5 * std::round(d / 5);
        if (k == own) return false;
    } else {
        shift = 5 * N * std::round((f.q + 0.5 * f.r - q - 0.5 * r) / (5 * N));
        if (shift == 0) return false;
    }
    const auto go = [&](double a, double b, double& ox, double& oy) {
        if (turn) {
            mirror(a, b);
            a -= k * N;
            b -= 3 * N;
            for (int i = 0; i < d; ++i) GlobeNet::turnCCW(a, b);
            for (int i = 0; i > d; --i) GlobeNet::turnCW(a, b);
            a += own * N;
            b += 3 * N;
            mirror(a, b);
        } else
            a += shift;
        f.place.toWorld(a, b, ox, oy);
    };
    // the way is a straight one: three points tell it, the same ones for all places that go it
    double x0, y0, x1, y1, x2, y2, u0, v0, u1, v1, u2, v2;
    f.place.toWorld(0, 0, x0, y0);
    f.place.toWorld(N, 0, x1, y1);
    f.place.toWorld(0, N, x2, y2);
    go(0, 0, u0, v0);
    go(N, 0, u1, v1);
    go(0, N, u2, v2);
    const double e = x1 - x0, g = x2 - x0, h = y2 - y0;    // y1 == y0
    const double a = (u1 - u0) / e, b = (v1 - v0) / e, c = (u2 - u0 - g * a) / h, w = (v2 - v0 - g * b) / h;
    const double m[16] = {a, b, 0, 0, c, w, 0, 0, 0, 0, 1, 0, u0 - x0 * a - y0 * c, v0 - x0 * b - y0 * w, 0, 1};
    for (int i = 0; i < 16; ++i) way[i] = static_cast<float>(m[i]);
    return true;
}

}  // namespace globe
}  // namespace c5r
