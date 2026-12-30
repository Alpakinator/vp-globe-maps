// route.h - globe maps: a fight or a flight on its own flat ground. The game's fights know straight lines on one plane only.
// On a globe that plane is the net unrolled along the way from the start to the target: walk straight on from the start, and
// at every cut of the net go on over the piece that lies beyond it on the globe. Everything is worked out on that ground, and
// each place is taken to its own spot of the net (net()) when it is drawn, where the bending (bend.h) puts it on the sphere.
// Pure functions; CvGlobeNet.h is the only layout they know.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cmath>
#include <cstdint>
#include <map>
#include <utility>

#include "../../../../../CvGameCoreDLL_Expansion2/CvGlobeNet.h"

namespace c5r {
namespace globe {

class Route {
public:
    // N of the globe; the height field's scale and offset (globe::Place's); the start and the target in the flat world.
    Route(int n, double sx, double sy, double ox, double oy, double startX, double startY, double targetX, double targetY)
        : n_(n), sx_(sx), sy_(sy), ox_(ox), oy_(oy) {
        lattice(startX, startY, aq_, ar_);
        tq_ = aq_;
        tr_ = ar_;
        double q = 0, r = 0;
        int turn = 0;
        if (image(targetX, targetY, q, r, turn)) {
            tq_ = q;
            tr_ = r;
            images_.clear();   // until now they were looked for around the start alone
            sa_ = sphere(aq_, ar_);
            sb_ = sphere(tq_, tr_);
            great_ = length2(tq_ - aq_, tr_ - ar_) > 3.5 * 3.5 && GlobeNet::dot(sa_, sb_) > -0.3;
        }
    }

    // A place of the route's ground -> its spot in the net; yaw: how a direction is turned with it, about +z. Straight on
    // over the net bends where two of its faces meet, so a long way is laid on the great circle from the start to the
    // target, all but the ground about its two ends, where units stand: that is the net's own, turned by whole sixths.
    void net(double x, double y, double& ox, double& oy, double& yaw) const {
        double q, r;
        int turns;
        lattice(x, y, q, r);
        const double pq = q, pr = r;
        walk(q, r, turns);
        yaw = angle(turns);
        const double s = along(pq, pr), l = std::sqrt(length2(tq_ - aq_, tr_ - ar_));
        if (!great_ || share(s) <= 0) {
            world(q, r, ox, oy);
            return;
        }
        const GlobeNet::Vec at = laid(pq, pr), ahead = laid(pq + 0.02 * (tq_ - aq_) / l, pr + 0.02 * (tr_ - ar_) / l);
        GlobeNet::fromSphere(n_, at, q, r);
        world(q, r, ox, oy);
        double a, b;
        if (!onNet(q, r, at, ahead, a, b)) return;
        const double wq = tq_ - aq_, wr = tr_ - ar_, H = 0.86602540378443864676;
        double turn = std::atan2(b * H, a + b / 2) - std::atan2(wr * H, wq + wr / 2) - yaw;
        turn -= 2 * GlobeNet::PI * std::floor(turn / (2 * GlobeNet::PI) + 0.5);
        yaw += turn;
    }
    // The other way: where a place of the net lies on the route's ground, the copy nearest to the way; yaw: as net() turns a
    // direction there, by whole sixths. False (nothing changed): it has no copy.
    bool ground(double x, double y, double& ox, double& oy, double& yaw) const {
        double q, r;
        int t;
        if (!image(x, y, q, r, t)) return false;
        double gx, gy;
        world(q, r, gx, gy);
        lattice(x, y, q, r);
        const GlobeNet::Vec there = GlobeNet::toSphere(n_, q, r);
        if (great_)
            for (int i = 0; i < 6; ++i) {                                         // back over the great circle's shift
                double u, v, turn, a, b;
                net(gx, gy, u, v, turn);
                lattice(u, v, q, r);
                const GlobeNet::Vec is = GlobeNet::toSphere(n_, q, r);
                if (GlobeNet::dot(is, there) > 1 - 1e-11 || !onNet(q, r, is, there, a, b)) break;
                double dx = 64 * (a + b / 2) * sx_, dy = 64 * b * sy_;
                rotate(-turn, dx, dy);
                gx += dx;
                gy += dy;
            }
        ox = gx;
        oy = gy;
        yaw = angle(t);
        return true;
    }
    // Sixths of a turn clockwise as an angle about +z.
    static double angle(int turns) { return -turns * GlobeNet::PI / 3; }
    static void rotate(double a, double& x, double& y) {
        const double c = std::cos(a), s = std::sin(a), u = x;
        x = c * u - s * y;
        y = s * u + c * y;
    }

private:
    void lattice(double x, double y, double& q, double& r) const {
        const double Y = ((y + oy_) / sy_ - 128.0) / 64.0;
        r = Y - GlobeNet::MARGIN;
        q = ((x + ox_) / sx_ - 32.0) / 64.0 - Y * 0.5;
    }
    void world(double q, double r, double& x, double& y) const {
        const double Y = r + GlobeNet::MARGIN;
        x = (64.0 * (q + Y * 0.5) + 32.0) * sx_ - ox_;
        y = (64.0 * Y + 128.0) * sy_ - oy_;
    }
    static GlobeNet::Vec minus(const GlobeNet::Vec& a, const GlobeNet::Vec& b) { return GlobeNet::vec(a.x - b.x, a.y - b.y, a.z - b.z); }
    // the step on the net, a east and b north-east, that leads from its place (q, r), at on the sphere, toward another point
    bool onNet(double q, double r, const GlobeNet::Vec& at, const GlobeNet::Vec& to, double& a, double& b) const {
        const double d = 1e-3;
        const GlobeNet::Vec e = minus(GlobeNet::toSphere(n_, q + d, r), at), o = minus(GlobeNet::toSphere(n_, q, r + d), at), h = minus(to, at);
        const double ee = GlobeNet::dot(e, e), eo = GlobeNet::dot(e, o), oo = GlobeNet::dot(o, o), he = GlobeNet::dot(h, e), ho = GlobeNet::dot(h, o);
        const double k = ee * oo - eo * eo;
        if (!(k > 1e-6 * ee * oo)) return false;
        a = d * (he * oo - ho * eo) / k;
        b = d * (ho * ee - he * eo) / k;
        return true;
    }
    // the point a share s of the way from a to b on the sphere
    static GlobeNet::Vec between(const GlobeNet::Vec& a, const GlobeNet::Vec& b, double s) {
        const double c = GlobeNet::dot(a, b), g = std::acos(c > 1 ? 1 : c < -1 ? -1 : c);
        const double u = g < 1e-7 ? 1 - s : std::sin((1 - s) * g), v = g < 1e-7 ? s : std::sin(s * g);
        return GlobeNet::unit(GlobeNet::vec(u * a.x + v * b.x, u * a.y + v * b.y, u * a.z + v * b.z));
    }
    // the sphere over a place of the route's ground, straight on over the net
    GlobeNet::Vec sphere(double q, double r) const {
        int turns;
        walk(q, r, turns);
        return GlobeNet::toSphere(n_, q, r);
    }
    // How much of the great circle there is at a share s of the way: none about the two ends.
    double share(double s) const {
        const double l = std::sqrt(length2(tq_ - aq_, tr_ - ar_)), end = l * (s < 0.5 ? s : 1 - s) - 0.4;
        const double over = l < 6.8 ? 0.5 * l - 0.4 : 3, t = end < 0 ? 0 : end < over ? end / over : 1;
        return t * t * (3 - 2 * t);
    }
    // ... and moved with the point of the way beside it, by that share of the point's distance from the great circle
    GlobeNet::Vec laid(double q, double r) const {
        const double s = along(q, r), w = share(s);
        const GlobeNet::Vec p = sphere(q, r), from = sphere(aq_ + (tq_ - aq_) * s, ar_ + (tr_ - ar_) * s);
        const GlobeNet::Vec to = between(from, between(sa_, sb_, s), w), k = GlobeNet::cross(from, to), kp = GlobeNet::cross(k, p);
        const double c = GlobeNet::dot(from, to), f = GlobeNet::dot(k, p) / (1 + c);
        return GlobeNet::unit(GlobeNet::vec(p.x * c + kp.x + k.x * f, p.y * c + kp.y + k.y * f, p.z * c + kp.z + k.z * f));
    }
    // how far along the way a place of the route's ground is, 0 at the start and before it, 1 at the target and beyond
    double along(double q, double r) const {
        const double wq = tq_ - aq_, wr = tr_ - ar_, l = length2(wq, wr), pq = q - aq_, pr = r - ar_;
        const double s = l > 0 ? (pq * wq + 0.5 * (pq * wr + pr * wq) + pr * wr) / l : 0;
        return s < 0 ? 0 : s > 1 ? 1 : s;
    }
    static double length2(double q, double r) { return q * q + q * r + r * r; }

    // From (q, r) inside the net straight on by (dq, dr): where that ends, with the turns added on the way.
    void go(double& q, double& r, double dq, double dr, int& turns) const {
        const double N = n_;
        for (int i = 0; i < 24; ++i) {
            if (r + dr >= N && r + dr <= 2 * N && r >= N && r <= 2 * N) break;   // the band has no cuts
            const bool band = r > N && r < 2 * N;
            if (band || (r == 2 * N && dr < 0) || (r == N && dr > 0)) {          // over the band to its edge
                const double edge = dr > 0 ? 2 * N : N, s = (edge - r) / dr;
                q += dq * s; r = edge; dq *= 1 - s; dr *= 1 - s;
                continue;
            }
            // in a polar triangle; the southern ones are the northern ones seen upside down
            const bool north = r >= 2 * N;
            double a = north ? q : -q, b = north ? r : 3 * N - r, da = north ? dq : -dq, db = north ? dr : -dr;
            const double k = std::floor((2 * a + b - 2 * N) / (2 * N));          // the triangle under apex (kN, 3N)
            a -= k * N;
            b -= 3 * N;                                                           // a >= 0, a + b <= 0, b >= -N
            double s = 1;
            int out = 0;                                                          // 1 west cut, 2 east cut, 3 the band
            if (da < 0 && a + da < 0 && -a / da < s) { s = -a / da; out = 1; }
            if (da + db > 0 && a + b + da + db > 0 && -(a + b) / (da + db) < s) { s = -(a + b) / (da + db); out = 2; }
            if (db < 0 && b + db < -N && (-N - b) / db < s) { s = (-N - b) / db; out = 3; }
            if (s < 0) s = 0;
            a += da * s; b += db * s; da *= 1 - s; db *= 1 - s;
            double K = k;
            if (out == 1)      { GlobeNet::turnCCW(a, b); GlobeNet::turnCCW(da, db); --turns; --K; a = -b; }
            else if (out == 2) { GlobeNet::turnCW(a, b); GlobeNet::turnCW(da, db); ++turns; ++K; a = 0; }
            else if (out == 3) b = -N;
            a += K * N;
            b += 3 * N;
            q = north ? a : -a; r = north ? b : 3 * N - b; dq = north ? da : -da; dr = north ? db : -db;
            if (out == 3) r = north ? 2 * N : N;
            if (!out) return;
        }
        q += dq;
        r += dr;
    }
    // a place of the route's ground (lattice) -> the net: along the way to the point of it that is nearest, then aside
    void walk(double& q, double& r, int& turns) const {
        const double wq = tq_ - aq_, wr = tr_ - ar_, pq = q - aq_, pr = r - ar_, s = along(q, r);
        double cq = aq_, cr = ar_;
        int region, column;
        GlobeNet::resolve(n_, cq, cr, turns, region, column);                     // the start may be a copy beside a cut
        cq += 1.3e-7;                                                             // no way runs exactly into a corner
        cr += 0.7e-7;
        const auto step = [&](double dq, double dr) {
            for (int i = ((turns % 6) + 6) % 6; i > 0; --i) GlobeNet::turnCW(dq, dr);
            go(cq, cr, dq, dr, turns);
        };
        step(wq * s, wr * s);
        step(pq - wq * s, pr - wr * s);
        turns = ((turns % 6) + 6) % 6;
        // the grid's own columns
        const double c = cq + 0.5 * (cr + GlobeNet::MARGIN), W = 5.0 * n_;
        cq -= W * std::floor((c + 0.25) / W);
        q = cq;
        r = cr;
    }
    // how far a place of the route's ground is from the way, squared
    double aside(double q, double r) const {
        const double wq = tq_ - aq_, wr = tr_ - ar_, s = along(q, r);
        return length2(q - aq_ - wq * s, r - ar_ - wr * s);
    }
    bool image(double x, double y, double& q, double& r, int& turns) const {
        double pq, pr;
        lattice(x, y, pq, pr);
        int copied, region, column;
        GlobeNet::resolve(n_, pq, pr, copied, region, column);                    // it may be a copy too
        const int cq = (int)std::floor(pq + 0.5), cr = (int)std::floor(pr + 0.5);
        const std::pair<int, int> key(cq, cr);
        auto it = images_.find(key);
        if (it == images_.end()) it = images_.insert(std::make_pair(key, find(cq, cr))).first;
        if (!it->second.any) return false;
        double dq = pq - cq, dr = pr - cr;
        for (int i = it->second.turns; i > 0; --i) GlobeNet::turnCCW(dq, dr);
        q = it->second.q + dq;
        r = it->second.r + dr;
        turns = (it->second.turns + 6 - copied) % 6;
        return true;
    }
    struct Image { bool any = false; double q = 0, r = 0; int turns = 0; };
    // The copy of a cell nearest to the way, looked for ring by ring around its start.
    Image find(int cellQ, int cellR) const {
        int x1, y1, t1;
        GlobeNet::canonical(n_, cellQ, cellR, x1, y1, t1);
        Image best;
        double bestD = 1e30;
        const int bq = (int)std::floor(aq_ + 0.5), br = (int)std::floor(ar_ + 0.5);
        const double way = std::sqrt(length2(tq_ - aq_, tr_ - ar_));
        const int most = 3 * n_ + (int)way;
        for (int ring = 0; ring <= most; ++ring) {
            // nothing so far out is nearer to the way (a ring's nearest point is 0.866 of its number away)
            if (best.any && ring * 0.86 - 1 - way > std::sqrt(bestD)) break;
            int q = -ring, r = ring;                                              // from the north-western corner on
            for (int d = 0; d < (ring ? 6 : 1); ++d)
                for (int i = 0; i < (ring ? ring : 1); ++i) {
                    static const int dir[6] = {1, 2, 3, 4, 5, 0};
                    const double a = bq + q, b = br + r, far = aside(a, b);
                    if (far < bestD - 1e-9) {
                        double u = a, v = b;
                        int turns = 0;
                        walk(u, v, turns);
                        const double fu = std::floor(u + 0.5), fv = std::floor(v + 0.5);
                        if (std::fabs(u - fu) < 1e-3 && std::fabs(v - fv) < 1e-3) {
                            int x, y, t;
                            GlobeNet::canonical(n_, (int)fu, (int)fv, x, y, t);
                            if (x == x1 && y == y1) {
                                best.any = true;
                                best.q = a;
                                best.r = b;
                                best.turns = ((turns + t - t1) % 6 + 6) % 6;          // its frame as the cell itself has it
                                bestD = far;
                            }
                        }
                    }
                    if (ring) { q += GlobeNet::stepQ(dir[d]); r += GlobeNet::stepR(dir[d]); }
                }
        }
        return best;
    }

    int n_;
    double sx_, sy_, ox_, oy_;
    double aq_ = 0, ar_ = 0, tq_ = 0, tr_ = 0;   // the way, in lattice steps
    GlobeNet::Vec sa_ = {0, 0, 1}, sb_ = {0, 0, 1};
    bool great_ = false;
    mutable std::map<std::pair<int, int>, Image> images_;
};

}  // namespace globe
}  // namespace c5r
