// decals.cpp - see c5r/globe/decals.h
// SPDX-License-Identifier: GPL-3.0-or-later
#include "c5r/globe/decals.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>
#include <vector>

#include "c5r/bake/grid.h"
#include "c5r/farmfields/farmfields.h"
#include "c5r/globe/globe.h"

namespace c5r {
namespace globe {
namespace {

struct Spot { int x, y, turn; };   // a copy's plot; clockwise turns of 60 degrees from its surroundings to the cell's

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

size_t copyDecals(decal::DecalSet& set) {
    const int n = announced();
    if (!n || set.decals.empty()) return 0;
    const int w = GlobeNet::width(n), h = GlobeNet::height(n);
    // a set of another map (a load under way)
    if (std::fabs(set.worldRect[2] - set.worldRect[0] - 64.0f * w) > 64 || std::fabs(set.worldRect[3] - set.worldRect[1] - 64.0f * (h + 4)) > 64) return 0;
    std::map<std::pair<int, int>, std::vector<Spot>> spots;   // of a cell (y, x)
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            Spot s = {x, y, 0};
            int q, r, cx, cy;
            GlobeNet::toLattice(x, y, q, r);
            GlobeNet::canonical(n, q, r, cx, cy, s.turn);
            if (cx != x || cy != y) spots[std::make_pair(cy, cx)].push_back(s);
        }
    std::map<std::pair<int, int>, std::vector<uint32_t>> on;  // what lies on a plot
    std::vector<std::pair<int, int>> home(set.decals.size());
    for (uint32_t i = 0; i < set.decals.size(); ++i) {
        float x, y;
        int px, py;
        middle(set.decals[i].rect, x, y);
        plotOf(x, y, w, px, py);
        home[i] = std::make_pair(py, px);
        on[home[i]].push_back(i);
    }
    farmfields::FarmDecals add;
    add.textures = set.textures;
    for (uint32_t i = 0; i < set.decals.size(); ++i) {
        const decal::Decal& d = set.decals[i];
        const auto it = spots.find(home[i]);
        if (it == spots.end() || d.vertexCount < 3 || static_cast<size_t>(d.firstVertex) + d.vertexCount > set.vertices.size()) continue;
        if (d.rect[2] - d.rect[0] > decal::kLargeDecal || d.rect[3] - d.rect[1] > decal::kLargeDecal) continue;
        for (const Spot& s : it->second) {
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
                    const auto o = on.find(std::make_pair(s.y + dy, (s.x + dx + w) % w));
                    if (o == on.end()) continue;
                    for (uint32_t j : o->second) {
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
    decal::DecalSet out;
    if (!farmfields::composeFarmSet(set, false, add, nullptr, out, nullptr).ok()) return 0;
    set = std::move(out);
    return add.decals.size();
}

}  // namespace globe
}  // namespace c5r
