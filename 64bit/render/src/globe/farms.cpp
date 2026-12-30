// farms.cpp - see c5r/globe/farms.h
// SPDX-License-Identifier: GPL-3.0-or-later
#include "c5r/globe/farms.h"

#include <map>
#include <utility>

#include "c5r/globe/globe.h"

namespace c5r {
namespace globe {
namespace {

struct Spot {
    int x, y;    // a copy's plot
    int turn;    // clockwise turns of 60 degrees from its surroundings to the cell's
};

bool isGlobe(const farmfields::LayoutInput& in, int n) {
    return n && !in.marginLeft && in.mapW == static_cast<uint32_t>(GlobeNet::width(n)) && in.mapH == static_cast<uint32_t>(GlobeNet::height(n));
}

// stride floats a point, x and y first, about the middle of the cell's plot: the same about the middle of the copy's.
// False when a point leaves the world.
bool carry(const farmfields::LayoutInput& in, const farmfields::FarmPlot& cell, const Spot& to, size_t stride, std::vector<float>& v) {
    float a[2], b[2];
    farmfields::plotCentre(cell.x, cell.y, a);
    farmfields::plotCentre(to.x, to.y, b);
    for (size_t k = 0; k + 1 < v.size(); k += stride) {
        double r = (v[k + 1] - a[1]) / 64.0, q = (v[k] - a[0]) / 64.0 - r * 0.5;
        for (int i = 0; i < to.turn; ++i) GlobeNet::turnCCW(q, r);
        v[k] = static_cast<float>(b[0] + 64.0 * (q + r * 0.5));
        v[k + 1] = static_cast<float>(b[1] + 64.0 * r);
        if (v[k] < in.worldRect[0] || v[k] > in.worldRect[2] || v[k + 1] < in.worldRect[1] || v[k + 1] > in.worldRect[3]) return false;
    }
    return true;
}

template <class T> void each(const farmfields::LayoutInput& in, const std::vector<std::vector<Spot>>& spots, size_t stride,
                             std::vector<float> T::*points, std::vector<T>& list) {
    std::vector<T> out;
    for (T& t : list) {
        const uint32_t plot = t.plot;
        const size_t cell = out.size();
        out.push_back(std::move(t));
        for (const Spot& s : spots[plot]) {
            T c = out[cell];
            if (carry(in, in.plots[plot], s, stride, c.*points)) out.push_back(std::move(c));
        }
    }
    list.swap(out);
}

}  // namespace

std::vector<uint8_t> farmCopies(const farmfields::LayoutInput& in) {
    std::vector<uint8_t> out;
    const int n = announced();
    if (!isGlobe(in, n)) return out;
    for (const farmfields::FarmPlot& p : in.plots) {
        int q, r, x, y, turn;
        GlobeNet::toLattice(p.x, p.y, q, r);
        GlobeNet::canonical(n, q, r, x, y, turn);
        out.push_back(x == p.x && y == p.y ? 0 : 1);
    }
    return out;
}

void copyFarms(const farmfields::LayoutInput& in, farmfields::FarmLayout& layout) {
    const int n = announced();
    if (!isGlobe(in, n) || in.plots.empty()) return;
    std::map<std::pair<int, int>, uint32_t> at;
    for (uint32_t i = 0; i < in.plots.size(); ++i) at[std::make_pair(in.plots[i].y, in.plots[i].x)] = i;
    std::vector<std::vector<Spot>> spots(in.plots.size());
    for (int y = 0; y < static_cast<int>(in.mapH); ++y)
        for (int x = 0; x < static_cast<int>(in.mapW); ++x) {
            Spot s = {x, y, 0};
            int q, r, cx, cy;
            GlobeNet::toLattice(x, y, q, r);
            GlobeNet::canonical(n, q, r, cx, cy, s.turn);
            if (cx == x && cy == y) continue;
            const auto it = at.find(std::make_pair(cy, cx));
            if (it != at.end()) spots[it->second].push_back(s);
        }
    // each followed by its copies, so what lies over what is the same everywhere
    each(in, spots, 2, &farmfields::FieldPolygon::corners, layout.fields);
    each(in, spots, 4, &farmfields::TrackStrip::xyuv, layout.tracks);
}

}  // namespace globe
}  // namespace c5r
