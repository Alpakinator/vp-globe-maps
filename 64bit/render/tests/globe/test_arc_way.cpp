// test_arc_way.cpp - the ranged-attack arc over a globe's net (arc::layOnNet): on the sphere it is one whole line from the
// attacker to the target, over every cut. Plain C++, no device.
// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "c5r/arc/arc.h"
#include "c5r/globe/route.h"

using namespace GlobeNet;

int main() {
    const double sx = 1, sy = 0.86602540378443864676, ox = 100, oy = 200;
    std::srand(2);
    int bad = 0, arcs = 0, crossing = 0;
    long corners = 0, apart = 0;
    double worstSize = 1, worstGap = 0, worstEnd = 0;
    for (int n : {8, 11, 17, 32, 44}) {
        const int W = width(n), H = height(n);
        std::vector<int> cells;
        for (int y = MARGIN; y < H - MARGIN; ++y)
            for (int x = 0; x < W; ++x) {
                int q, r, X, Y, t;
                toLattice(x, y, q, r);
                canonical(n, q, r, X, Y, t);
                if (X == x && Y == y) cells.push_back(y * W + x);
            }
        const auto world = [&](int c, double& x, double& y) {
            const int cx = c % W, cy = c / W;
            x = (64.0 * (cx + 0.5 * (cy & 1)) + 32) * sx - ox;
            y = (64.0 * cy + 128) * sy - oy;
        };
        const auto sphere = [&](double x, double y) {
            const double Y = ((y + oy) / sy - 128) / 64, r = Y - MARGIN, q = ((x + ox) / sx - 32) / 64 - Y / 2;
            return toSphere(n, q, r);
        };
        const double R = radius(n);
        // where the bending puts a corner: straight on over the net from its triangle's middle, on that one's side of a cut
        const auto corner = [&](const c5r::arc::Mesh& m, size_t k) {
            double mx = 0, my = 0;
            for (size_t j = k - k % 3; j < k - k % 3 + 3; ++j) { mx += m.vertices[m.indices[j]].pos[0] / 3.0; my += m.vertices[m.indices[j]].pos[1] / 3.0; }
            const c5r::arc::Vertex& v = m.vertices[m.indices[k]];
            const double e = 1e-3;
            const Vec o = sphere(mx, my), d = sphere(mx + e * (v.pos[0] - mx), my + e * (v.pos[1] - my));
            return unit(vec(o.x + (d.x - o.x) / e, o.y + (d.y - o.y) / e, o.z + (d.z - o.z) / e));
        };
        for (int i = 0; i < 400; ++i) {
            const int a = cells[std::rand() % cells.size()], b = cells[std::rand() % cells.size()];
            double ax, ay, bx, by, tx, ty, turn;
            world(a, ax, ay);
            world(b, bx, by);
            const double far = std::acos((std::max)(-1.0, (std::min)(1.0, dot(sphere(ax, ay), sphere(bx, by))))) * R / 64;
            if (a == b || far > 12) continue;
            const c5r::globe::Route way(n, sx, sy, ox, oy, ax, ay, bx, by);
            if (!way.ground(bx, by, tx, ty, turn)) { ++bad; continue; }
            const float start[3] = {(float)ax, (float)ay, 10}, end[3] = {(float)tx, (float)ty, 20};
            c5r::arc::Mesh flat, m;
            if (!c5r::arc::buildMesh(c5r::arc::Settings(), start, end, 0.9999f, flat).ok()) { ++bad; continue; }
            m = flat;
            c5r::arc::layOnNet(way, m);
            ++arcs;
            if (std::hypot(tx - bx, ty - by) > 1) ++crossing;
            if (m.indices.size() != flat.indices.size() || m.vertices.size() > c5r::arc::kMaxVertices) ++bad;
            std::vector<long> shares(flat.vertices.size(), -1);
            double toEnd = 1e9;
            for (size_t k = 0; k < m.indices.size(); ++k) {
                const c5r::arc::Vertex &v = m.vertices[m.indices[k]], &w = m.vertices[m.indices[k - k % 3 + (k + 1) % 3]];
                const c5r::arc::Vertex &f = flat.vertices[flat.indices[k]], &g = flat.vertices[flat.indices[k - k % 3 + (k + 1) % 3]];
                // a triangle stays what it was
                const double was = std::hypot(f.pos[0] - g.pos[0], f.pos[1] - g.pos[1]), is = std::hypot(v.pos[0] - w.pos[0], v.pos[1] - w.pos[1]);
                if (was > 8) worstSize = (std::max)(worstSize, (std::max)(is / was, was / is));
                // and one corner of several triangles stays one place of the sphere
                long& other = shares[flat.indices[k]];
                const Vec p = corner(m, k);
                if (other >= 0) {
                    const Vec o = corner(m, (size_t)other);
                    const double gap = std::acos((std::min)(1.0, dot(p, o))) * R;
                    worstGap = (std::max)(worstGap, gap);
                    ++corners;
                    apart += gap > 3;
                }
                other = (long)k;
                toEnd = (std::min)(toEnd, std::acos((std::min)(1.0, dot(p, sphere(bx, by)))) * R);
            }
            worstEnd = (std::max)(worstEnd, toEnd);
        }
    }
    // A tile is 64 wide. About a tile with five sides a sixth of the ground is missing: there a triangle over the cut cannot
    // meet all its neighbours. Few corners, and not far.
    const bool ok = !bad && arcs > 100 && crossing > 20 && worstSize < 1.6 && worstGap < 20 && apart * 200 < corners && worstEnd < 8;
    std::printf("%d arcs, %d over a cut: an edge changes by at most x%.2f, %ld of %ld corners part by more than 3, the worst by %.2f, the end is at most %.2f off the target; %d bad\n%s\n",
                arcs, crossing, worstSize, apart, corners, worstGap, worstEnd, bad, ok ? "ok" : "FAILED");
    return ok ? 0 : 1;
}
