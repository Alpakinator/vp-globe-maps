// decals.cpp - see c5r/globe/decals.h
// SPDX-License-Identifier: GPL-3.0-or-later
#include "c5r/globe/decals.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "c5r/bake/grid.h"
#include "c5r/farmfields/farmfields.h"
#include "c5r/globe/globe.h"

namespace c5r {
namespace globe {
namespace {

struct Spot { int x, y, turn, away; };   // a copy's plot; clockwise turns of 60 degrees from its surroundings to the cell's; steps to the net

// Ground is drawn up to 0.75 of a plot beyond the net (globe_hlsl.h), so on plots one step from it at most. What lies there
// reaches over 1.5 of its half side (by the sixths of a turn), and its middle and the seen place may be 2/3 of a step from
// their plots' own; the rest is for the edges of the bake.
int seenTo(const decal::Decal& d) {
    return static_cast<int>(2.6 + 1.5 * 0.5 / 64 * std::max(d.rect[2] - d.rect[0], d.rect[3] - d.rect[1]));
}

// the copies of every plot (y * width + x) that can be seen; the same for all globes of a size
const std::vector<std::vector<Spot>>& spotsOf(int n) {
    static int s_n = 0;
    static std::vector<std::vector<Spot>> s_spots;
    if (s_n == n) return s_spots;
    const int w = GlobeNet::width(n), h = GlobeNet::height(n);
    decal::Decal largest;
    largest.rect[0] = largest.rect[1] = 0;
    largest.rect[2] = largest.rect[3] = decal::kLargeDecal;
    const int most = seenTo(largest);
    s_spots.assign(static_cast<size_t>(w) * h, std::vector<Spot>());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            Spot s = {x, y, 0, 0};
            int q, r, cx, cy;
            GlobeNet::toLattice(x, y, q, r);
            GlobeNet::canonical(n, q, r, cx, cy, s.turn);
            s.away = stepsToNet(n, q, r);
            if ((cx != x || cy != y) && s.away <= most) s_spots[static_cast<size_t>(cy) * w + cx].push_back(s);
        }
    s_n = n;
    return s_spots;
}

void middle(const float r[4], float& x, float& y) { x = (r[0] + r[2]) * 0.5f; y = (r[1] + r[3]) * 0.5f; }

// the plot whose hex holds a place given in samples of the height field
void plotOf(double x, double y, int w, int& px, int& py) {
    const double Y = (y - 128) / 64, a = (x - 32) / 64 - Y * 0.5;
    int q = static_cast<int>(std::lround(a)), r = static_cast<int>(std::lround(Y));
    const int s = static_cast<int>(std::lround(-a - Y));
    const double dq = std::fabs(q - a), dr = std::fabs(r - Y), ds = std::fabs(s + a + Y);
    if (dq > dr && dq > ds) q = -r - s;
    else if (dr > ds) r = -q - s;
    py = r;
    px = ((q + (r >> 1)) % w + w) % w;
}

}  // namespace

size_t copyDecals(const decal::DecalSet& set, decal::DecalSet& out) {
    const int n = announced();
    if (!n || set.decals.empty()) return 0;
    const int w = GlobeNet::width(n), h = GlobeNet::height(n);
    // a set of another map (a load under way)
    if (std::fabs(set.worldRect[2] - set.worldRect[0] - 64.0f * w) > 64 || std::fabs(set.worldRect[3] - set.worldRect[1] - 64.0f * (h + 4)) > 64) return 0;
    const std::vector<std::vector<Spot>>& spots = spotsOf(n);
    const int kPast = 4;                                      // the world goes on past the plots' first and last row
    std::vector<std::vector<uint32_t>> on(static_cast<size_t>(w) * (h + 2 * kPast));   // what lies on a plot
    std::vector<std::pair<int, int>> home(set.decals.size());
    for (uint32_t i = 0; i < set.decals.size(); ++i) {
        float x, y;
        int px, py;
        middle(set.decals[i].rect, x, y);
        plotOf(x, y, w, px, py);
        home[i] = std::make_pair(py, px);
        if (py >= -kPast && py < h + kPast) on[static_cast<size_t>(py + kPast) * w + px].push_back(i);
    }
    farmfields::FarmDecals add;
    add.textures = set.textures;
    for (uint32_t i = 0; i < set.decals.size(); ++i) {
        const decal::Decal& d = set.decals[i];
        if (home[i].first < 0 || home[i].first >= h || d.vertexCount < 3 || static_cast<size_t>(d.firstVertex) + d.vertexCount > set.vertices.size()) continue;
        if (d.rect[2] - d.rect[0] > decal::kLargeDecal || d.rect[3] - d.rect[1] > decal::kLargeDecal) continue;
        const int seen = seenTo(d);
        for (const Spot& s : spots[static_cast<size_t>(home[i].first) * w + home[i].second]) {
            if (s.away > seen) continue;
            float a[2], b[2];
            farmfields::plotCentre(home[i].second, home[i].first, a);
            farmfields::plotCentre(s.x, s.y, b);
            const float wrap = std::floor(((d.rect[0] + d.rect[2]) * 0.5f - a[0]) / (64.0f * w) + 0.5f) * 64.0f * w;
            std::vector<float> at(2 * static_cast<size_t>(d.vertexCount));
            decal::Decal c = d;
            c.rect[0] = c.rect[1] = 1e30f;
            c.rect[2] = c.rect[3] = -1e30f;
            for (uint32_t k = 0; k < d.vertexCount; ++k) {
                const decal::DecalVertex& v = set.vertices[d.firstVertex + k];
                const double y = d.rect[1] + static_cast<double>(bake::halfToFloat(v.py)) * (d.rect[3] - d.rect[1]) - a[1];
                const double x = d.rect[0] + static_cast<double>(bake::halfToFloat(v.px)) * (d.rect[2] - d.rect[0]) - a[0] - wrap;
                double r = y / 64, q = x / 64 - r * 0.5;
                for (int t = 0; t < s.turn; ++t) GlobeNet::turnCCW(q, r);
                const float X = static_cast<float>(b[0] + 64 * (q + r * 0.5)), Y = static_cast<float>(b[1] + 64 * r);
                at[2 * k] = X;
                at[2 * k + 1] = Y;
                c.rect[0] = std::min(c.rect[0], X);
                c.rect[1] = std::min(c.rect[1], Y);
                c.rect[2] = std::max(c.rect[2], X);
                c.rect[3] = std::max(c.rect[3], Y);
            }
            if (!(c.rect[0] < c.rect[2] && c.rect[1] < c.rect[3]) || c.rect[0] < set.worldRect[0] || c.rect[1] < set.worldRect[1] ||
                c.rect[2] > set.worldRect[2] || c.rect[3] > set.worldRect[3])
                continue;
            float mx, my;
            middle(c.rect, mx, my);
            bool there = false;
            for (int dy = -1; dy <= 1 && !there; ++dy)
                for (int dx = -1; dx <= 1 && !there; ++dx) {
                    for (uint32_t j : on[static_cast<size_t>(s.y + dy + kPast) * w + (s.x + dx + w) % w]) {
                        const decal::Decal& e = set.decals[j];
                        float ex, ey;
                        middle(e.rect, ex, ey);
                        if (e.texture[0] == d.texture[0] && e.pass == d.pass && std::fabs(ex - mx) < 16 && std::fabs(ey - my) < 16) there = true;
                    }
                }
            if (there) continue;
            c.firstVertex = static_cast<uint32_t>(add.vertices.size());
            const float ix = 1.0f / (c.rect[2] - c.rect[0]), iy = 1.0f / (c.rect[3] - c.rect[1]);
            for (uint32_t k = 0; k < d.vertexCount; ++k) {
                decal::DecalVertex v = set.vertices[d.firstVertex + k];
                v.px = bake::floatToHalf((at[2 * k] - c.rect[0]) * ix);
                v.py = bake::floatToHalf((at[2 * k + 1] - c.rect[1]) * iy);
                add.vertices.push_back(v);
            }
            c.hash = (d.hash ^ (static_cast<uint64_t>(s.y) * w + s.x + 1)) * 1099511628211ull;
            add.decals.push_back(c);
            add.owner.push_back(0);
            add.track.push_back(0);
        }
    }
    if (add.decals.empty()) return 0;
    decal::DecalSet with;
    if (!farmfields::composeFarmSet(set, false, add, nullptr, with, nullptr).ok()) return 0;
    out = std::move(with);
    return add.decals.size();
}

}  // namespace globe
}  // namespace c5r
