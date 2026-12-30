// test_route.cpp - the way of a flight over the globe's net (c5r/globe/route.h). Plain C++, no device.
// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "c5r/globe/route.h"

using namespace GlobeNet;
static int g_bad = 0;
static void check(bool ok, const char* what, int n, int a, int b, double v) {
    if (ok) return;
    if (++g_bad <= 20) std::printf("FAILED %s: N=%d %d -> %d (%g)\n", what, n, a, b, v);
}

int main() {
    const double sx = 1, sy = 0.86602540378443864676, ox = 100, oy = 200;
    std::srand(1);
    double worstStep = 0, leastStep = 9, worstAside = 0, worstLonger = 0, worstTurn = 0;
    long looks = 0, askew = 0, ways = 0, others = 0, far1 = 0, far8 = 0;
    double worstOther = 0;
    for (int n : {8, 11, 17, 22, 32, 44}) {
        const int W = width(n), H = height(n);
        std::vector<int> cells;
        for (int y = MARGIN; y < H - MARGIN; ++y)
            for (int x = 0; x < W; ++x) {
                int q, r, X, Y, t;
                toLattice(x, y, q, r);
                canonical(n, q, r, X, Y, t);
                if (X == x && Y == y) cells.push_back(y * W + x);
            }
        check((int)cells.size() == numCells(n), "cells", n, 0, 0, (double)cells.size());
        const auto world = [&](int c, double& x, double& y) {
            const int cx = c % W, cy = c / W;
            x = (64.0 * (cx + 0.5 * (cy & 1)) + 32) * sx - ox;
            y = (64.0 * cy + 128) * sy - oy;
        };
        const auto sphere = [&](double x, double y) {
            const double Y = ((y + oy) / sy - 128) / 64, r = Y - MARGIN, q = ((x + ox) / sx - 32) / 64 - Y / 2;
            return toSphere(n, q, r);
        };
        for (int i = 0; i < 1500; ++i) {
            const int a = cells[std::rand() % cells.size()], b = cells[std::rand() % cells.size()];
            double ax, ay, bx, by, tx, ty, x, y;
            double turns = 0;
            world(a, ax, ay);
            world(b, bx, by);
            const Vec sa = sphere(ax, ay), sb = sphere(bx, by);
            const double angle = std::acos((std::max)(-1.0, (std::min)(1.0, dot(sa, sb))));
            if (angle * radius(n) / 64 > 34 || angle > 1.8 || a == b) continue;
            const c5r::globe::Route w(n, sx, sy, ox, oy, ax, ay, bx, by);
            if (!w.ground(bx, by, tx, ty, turns)) { check(false, "no way", n, a, b, 0); continue; }
            ++ways;
            // any other place, too, comes back to itself (an interceptor's base)
            {
                const int c = cells[std::rand() % cells.size()];
                double cx, cy, gx = 0, gy = 0, u, v, t = 0;
                world(c, cx, cy);
                if (std::acos((std::min)(1.0, dot(sphere(cx, cy), sb))) * radius(n) / 64 < 12) {
                    w.ground(cx, cy, gx, gy, t);
                    w.net(gx, gy, u, v, t);
                    const double off = std::acos((std::min)(1.0, dot(sphere(cx, cy), sphere(u, v)))) * radius(n);
                    ++others; far1 += off > 1; far8 += off > 8;
                    worstOther = (std::max)(worstOther, off);
                }
            }
            // the target's copy lies on the target, and a place beside it on the same place beside the target
            double back = 0;
            w.net(tx, ty, x, y, back);
            const Vec sc = sphere(x, y);
            check(std::acos((std::min)(1.0, dot(sc, sb))) < 2e-4, "target", n, a, b, std::acos((std::min)(1.0, dot(sc, sb))));
            double ox1 = 20, oy1 = 7, gx = 0, gy = 0, t2 = 0;
            w.ground(bx + ox1, by + oy1, gx, gy, t2);
            c5r::globe::Route::rotate(-t2, ox1, oy1);
            // (a cell of five sides has no one direction beside it: a sixth of the turn is missing there)
            int bq, br, fx, fy, ft;
            toLattice(b % W, b / W, bq, br);
            bool five = false;
            for (int k = 0; k < 5; ++k)
                for (int row : {n, 2 * n}) { canonical(n, k * n, row, fx, fy, ft); five = five || fy * W + fx == b; }
            for (int row : {0, 3 * n}) { canonical(n, row ? 0 : n, row, fx, fy, ft); five = five || fy * W + fx == b; }
            if (!five) check(std::fabs(gx - tx - ox1) + std::fabs(gy - ty - oy1) < 2, "beside", n, a, b, std::fabs(gx - tx - ox1) + std::fabs(gy - ty - oy1));
            // evenly along the way: no jump, near the shortest way of the sphere, and a heading that goes on
            const int steps = 200;
            const double len = std::hypot(tx - ax, ty - ay) / 64;
            const Vec pole = unit(cross(sa, sb));
            Vec last = sa, dir = vec(0, 0, 0);
            double sum = 0;
            for (int k = 1; k <= steps; ++k) {
                const double s = (double)k / steps;
                w.net(ax + (tx - ax) * s, ay + (ty - ay) * s, x, y, back);
                const Vec p = sphere(x, y);
                const double d = std::acos((std::min)(1.0, dot(last, p))) * radius(n) / 64;
                sum += d;
                worstStep = (std::max)(worstStep, d * steps / len);
                leastStep = (std::min)(leastStep, d * steps / len);
                check(d * steps / len < 1.35 && d * steps / len > 0.6, "step", n, a, b, d * steps / len);
                worstAside = (std::max)(worstAside, std::fabs(std::asin(dot(p, pole))) / angle);
                // the heading as a model there would be turned: a step ahead on the net
                double hx = tx - ax, hy = ty - ay;
                c5r::globe::Route::rotate(back, hx, hy);
                const double l = std::hypot(hx, hy);
                const Vec ahead = sphere(x + hx / l * 0.05, y + hy / l * 0.05);
                const Vec h = unit(vec(ahead.x - p.x, ahead.y - p.y, ahead.z - p.z));
                // ... is the way it goes: a plane looks where it flies
                const Vec going = unit(vec(p.x - last.x, p.y - last.y, p.z - last.z));
                if (d > 0) { const double side = std::acos((std::min)(1.0, dot(going, h))) * 180 / PI; ++looks; askew += side > 8; }
                if (k > 1 && k < steps) worstTurn = (std::max)(worstTurn, std::acos((std::min)(1.0, dot(h, dir))) * 180 / PI);
                dir = h;
                last = p;
            }
            worstLonger = (std::max)(worstLonger, sum / (angle * radius(n) / 64));
        }
    }
    std::printf("%ld ways: step %.3f to %.3f of the mean, longer than the shortest by at most %.3f, aside by at most %.3f of its length, sharpest bend %.1f degrees\n",
                ways, leastStep, worstStep, worstLonger, worstAside, worstTurn);
    std::printf("%ld other places: %ld come back more than 1 unit off, %ld more than 8, the worst %.1f\n", others, far1, far8, worstOther);
    std::printf("headings more than 8 degrees off the way: %ld of %ld\n", askew, looks);
    std::printf("%s, %d failed\n", g_bad ? "FAILED" : "ok", g_bad);
    return g_bad ? 1 : 0;
}
