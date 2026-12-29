// stitch.cpp - see c5r/globe/stitch.h
// SPDX-License-Identifier: GPL-3.0-or-later
#include "c5r/globe/stitch.h"

#include <algorithm>
#include <cmath>
#include <thread>

#include "c5r/globe/globe.h"

namespace c5r {
namespace globe {
namespace {

const double kStep = 0.86602540378443864676;   // the height of a triangle of side 1
const double kBand = 0.6;                       // half the width over which two sides mix, in steps between cells

double hash(int x, int y, int z) {
    uint32_t h = static_cast<uint32_t>(x) * 73856093u ^ static_cast<uint32_t>(y) * 19349663u ^ static_cast<uint32_t>(z) * 83492791u;
    h = (h ^ h >> 13) * 1274126177u;
    return ((h ^ h >> 16) & 0xffff) / 65535.0;
}
double soft(double t) { return t * t * (3 - 2 * t); }
// 0..1, smooth, the same wherever on the net a place of the sphere is met
double noise(const GlobeNet::Vec& p) {
    const double fx = std::floor(p.x), fy = std::floor(p.y), fz = std::floor(p.z);
    const int x = static_cast<int>(fx), y = static_cast<int>(fy), z = static_cast<int>(fz);
    const double u = soft(p.x - fx), v = soft(p.y - fy), w = soft(p.z - fz);
    double s = 0;
    for (int i = 0; i < 8; ++i)
        s += hash(x + (i & 1), y + (i >> 1 & 1), z + (i >> 2)) * (i & 1 ? u : 1 - u) * (i & 2 ? v : 1 - v) * (i & 4 ? w : 1 - w);
    return s;
}

struct Net {
    const heightfield::HeightGrid& src;
    int n;

    // a place in the triangle (or beside it) under apex k, seen from the apex; the south cap upside down
    void sampleAt(bool north, int k, double vq, double vr, double& c, double& row) const {
        double q = k * n + vq, r = 3.0 * n + vr;
        if (!north) { q = -q; r = 3.0 * n - r; }
        const double Y = r + GlobeNet::MARGIN;
        c = 64 * (q + Y * 0.5) + 32;
        row = 64 * Y + 128;
        const double W = src.samplesX;
        c -= std::floor(c / W) * W;
    }
    double height(double c, double row) const {
        const int W = static_cast<int>(src.samplesX), H = static_cast<int>(src.samplesY);
        row = std::min(std::max(row, 0.0), H - 1.001);
        const int x = static_cast<int>(c), y = static_cast<int>(row), x1 = (x + 1) % W;
        const double u = c - x, v = row - y;
        const uint16_t* a = &src.h[static_cast<size_t>(y) * W];
        const uint16_t* b = a + W;
        return (a[x % W] * (1 - u) + a[x1] * u) * (1 - v) + (b[x % W] * (1 - u) + b[x1] * u) * v;
    }
    uint8_t material(double c, double row) const {
        const int W = static_cast<int>(src.samplesX), H = static_cast<int>(src.samplesY);
        const int x = static_cast<int>(c + 0.5) % W, y = std::min(std::max(static_cast<int>(row + 0.5), 0), H - 1);
        return src.mat[static_cast<size_t>(y) * W + x];
    }
};

void rows(const Net& net, heightfield::HeightGrid& out, int from, int to) {
    const int n = net.n, W = static_cast<int>(out.samplesX);
    for (int y = from; y < to; ++y)
        for (int x = 0; x < W; ++x) {
            const double Y = (y - 128) / 64.0, r = Y - GlobeNet::MARGIN, q = (x - 32) / 64.0 - Y * 0.5;
            if (r >= n && r <= 2 * n) continue;
            const bool north = r > 2 * n;
            const double a = north ? q : -q, vr = (north ? r : 3.0 * n - r) - 3.0 * n;
            const int k0 = static_cast<int>(std::floor((2 * a + vr + n) / (2.0 * n)));
            const double vq0 = a - k0 * n;
            const double far = std::sqrt(vq0 * vq0 + vq0 * vr + vr * vr);
            const double band = std::max(0.02, std::min(kBand, 0.8 * (n - far)));
            // Every triangle the place could belong to. Most places are deep in their own.
            if (vr < 0 && vq0 * kStep > band && -(vq0 + vr) * kStep > band) continue;
            double sum = 0, h = 0, best = -1e30, c, row;
            int k = 0;
            double mq = 0, mr = 0;
            for (int j = -2; j <= 2; ++j) {
                double vq = vq0, vw = vr;
                for (int i = 0; i < j; ++i) GlobeNet::turnCW(vq, vw);
                for (int i = 0; i > j; --i) GlobeNet::turnCCW(vq, vw);
                const double in = std::min(vq, -(vq + vw)) * kStep;   // how deep inside
                if (in > best) { best = in; k = k0 + j; mq = vq; mr = vw; }
                const double w = in <= -band ? 0 : in >= band ? 1 : soft(0.5 + 0.5 * in / band);
                if (w <= 0) continue;
                net.sampleAt(north, k0 + j, vq, vw, c, row);
                h += w * net.height(c, row);
                sum += w;
            }
            const size_t at = static_cast<size_t>(y) * W + x;
            if (sum > 0) out.h[at] = static_cast<uint16_t>(std::min(65535.0, h / sum + 0.5));
            if (out.mat.empty()) continue;
            if (std::fabs(best) < band) {   // the border between two kinds of ground wanders
                const GlobeNet::Vec p = GlobeNet::toSphere(n, q, r);
                const double s = GlobeNet::radius(n) / 64 * 2.5;
                const double turn = (noise(GlobeNet::vec(p.x * s, p.y * s, p.z * s)) - 0.5) * 1.6 * band;
                best = -1e30;
                for (int j = -2; j <= 2; ++j) {
                    double vq = vq0, vw = vr;
                    for (int i = 0; i < j; ++i) GlobeNet::turnCW(vq, vw);
                    for (int i = 0; i > j; --i) GlobeNet::turnCCW(vq, vw);
                    const double in = std::min(vq * kStep - turn, -(vq + vw) * kStep + turn);
                    if (in > best) { best = in; k = k0 + j; mq = vq; mr = vw; }
                }
            }
            net.sampleAt(north, k, mq, mr, c, row);
            out.mat[at] = net.material(c, row);
        }
}

}  // namespace

bool stitch(heightfield::HeightGrid& g, int n) {
    if (n < GlobeNet::MIN_N || g.samplesX != 64u * GlobeNet::width(n) || g.samplesY != 64u * (GlobeNet::height(n) + 4) ||
        g.h.size() != static_cast<size_t>(g.samplesX) * g.samplesY)
        return false;
    heightfield::HeightGrid out = g;
    const Net net = {g, n};
    const int threads = static_cast<int>(std::min(8u, std::max(1u, std::thread::hardware_concurrency()))), H = static_cast<int>(g.samplesY);
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t) pool.emplace_back([&, t] { rows(net, out, H * t / threads, H * (t + 1) / threads); });
    for (std::thread& t : pool) t.join();
    g = std::move(out);
    return true;
}

}  // namespace globe
}  // namespace c5r
