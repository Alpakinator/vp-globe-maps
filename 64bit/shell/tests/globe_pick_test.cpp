// The ground a line meets first (common/globe_pick.h) on a globe with made-up hills and mountains, against the same line
// followed in steps of a quarter of a unit. Any compiler: g++ -O2 globe_pick_test.cpp && ./a.out
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "../common/globe_pick.h"
#include "../../../CvGameCoreDLL_Expansion2/CvGlobeNet.h"
using namespace GlobeNet;

static const double LEVEL = 12, TOP = 51.4;
struct Peak { Vec at; double wide, high; };
struct World
{
	int n; double R; std::vector<Peak> peaks; Vec e, no, up; bool cost;
	double operator()(const double p[3], double l) const
	{
		const Vec v = vec((e.x * p[0] + no.x * p[1] + up.x * p[2]) / l, (e.y * p[0] + no.y * p[1] + up.y * p[2]) / l, (e.z * p[0] + no.z * p[1] + up.z * p[2]) / l);
		if (cost) { double q, r; fromSphere(n, v, q, r); if (q == 1e9) return 0; }      // what the game's own reading costs
		double z = LEVEL;
		for (const Peak& k : peaks)
		{
			const double c = dot(v, k.at); if (c < 0.9) continue;
			const double a = R * std::acos(c > 1 ? 1 : c) / k.wide; if (a < 1) z = std::fmax(z, LEVEL + k.high * (1 - a) * (1 + a));
		}
		return z;
	}
};
static double rnd() { return std::rand() / (double)RAND_MAX; }
static int cell(const World& w, const double* o, const double* d, double t)
{
	const double p[3] = { o[0] + d[0] * t, o[1] + d[1] * t, o[2] + d[2] * t };
	const Vec v = unit(vec(w.e.x * p[0] + w.no.x * p[1] + w.up.x * p[2], w.e.y * p[0] + w.no.y * p[1] + w.up.y * p[2], w.e.z * p[0] + w.no.z * p[1] + w.up.z * p[2]));
	double q, r; fromSphere(w.n, v, q, r);
	int iq = (int)std::floor(q + .5), ir = (int)std::floor(r + .5); const int is = (int)std::floor(-q - r + .5);
	const double dq = std::fabs(iq - q), dr = std::fabs(ir - r), ds = std::fabs(is + q + r);
	if (dq > dr && dq > ds) iq = -ir - is; else if (dr > ds) ir = -iq - is;
	int x, y, turn; canonical(w.n, iq, ir, x, y, turn); return y * 1000 + x;
}
int main()
{
	int bad = 0;
	for (int n : { 4, 17, 35 })
	{
		World w; w.n = n; w.R = radius(n); w.cost = false;
		std::srand(n);
		for (int i = 0; i < 10 * n * n / 5; ++i)
		{
			const double z = 2 * rnd() - 1, a = 2 * PI * rnd(), c = std::sqrt(1 - z * z);
			w.peaks.push_back({ vec(c * std::cos(a), c * std::sin(a), z), 20 + 25 * rnd(), rnd() < .3 ? 25 + 14 * rnd() : 4 + 12 * rnd() });
		}
		w.peaks.push_back({ vec(0, 0, 1), 32, 30 }); w.peaks.push_back({ cornerU(2), 32, 30 });          // a pole and a five-sided cell
		int lines = 0, sky = 0, wrongSky = 0, wrongCell = 0, wrongLevel = 0, most = 0, edge = 0; double us = 0, worst = 0;
		for (int view = 0; view < 60; ++view)
		{
			const Vec at[3] = { vec(0, 0, view % 2 ? .9999 : -.9999), cornerU(view % 5), cornerL(view % 5) };
			const double z = 1.8 * rnd() - .9, a = 2 * PI * rnd(), c = std::sqrt(1 - z * z);
			w.up = view % 4 < 3 ? unit(vec(at[view % 4].x + .01, at[view % 4].y, at[view % 4].z)) : vec(c * std::cos(a), c * std::sin(a), z);
			w.e = unit(vec(-w.up.y, w.up.x, 0)); w.no = cross(w.up, w.e);
			const double slope = (35 + 55 * rnd()) * PI / 180, high = 261 * std::exp(3 * rnd());
			const double o[3] = { 0, -high / std::tan(slope), high + w.R };
			for (int k = 0; k < 250; ++k)
			{
				const double sx = 1.2 * (rnd() - .5), sy = .7 * (rnd() - .5);
				double d[3] = { sx, std::cos(slope) + sy * std::sin(slope), -std::sin(slope) + sy * std::cos(slope) };
				const double l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]); for (double& v : d) v /= l;
				double t = 0; int steps = 0; w.cost = true;
				const auto t0 = std::chrono::steady_clock::now();
				const bool met = GlobePick::FirstGround(o, d, w.R, LEVEL, TOP, w, t, steps);
				const double u = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count(); us += u; worst = std::fmax(worst, u); w.cost = false;
				if (steps > most) most = steps;
				// the truth
				const double b = o[0] * d[0] + o[1] * d[1] + o[2] * d[2], e2 = o[1] * o[1] + o[2] * o[2], hi = b * b - e2 + (w.R + TOP) * (w.R + TOP);
				bool want = false; double s = 0;
				if (hi >= 0) for (s = -b - std::sqrt(hi); s < -b + std::sqrt(hi); s += .25)
				{
					const double p[3] = { o[0] + d[0] * s, o[1] + d[1] * s, o[2] + d[2] * s }, h = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
					if (h - w.R <= w(p, h)) { want = true; break; }
				}
				++lines; sky += !want;
				if (want != met) { ++wrongSky; continue; }
				if (!met) continue;
				if (cell(w, o, d, t) != cell(w, o, d, s)) { if (std::fabs(t - s) < 2) ++edge; else ++wrongCell; }
				const double lo = b * b - e2 + (w.R + LEVEL) * (w.R + LEVEL);
				if (lo < 0 || cell(w, o, d, -b - std::sqrt(lo)) != cell(w, o, d, s)) ++wrongLevel;
			}
		}
		std::printf("N %d: %d lines, %d sky; another tile than drawn: %d, sky for ground or ground for sky: %d (on a border, within 2 units: %d); with one level: %d; %.1f us each, %.1f at most, %d steps at most\n",
			n, lines, sky, wrongCell, wrongSky, edge, wrongLevel, us / lines, worst, most);
		if ((wrongCell + wrongSky) * 100 > lines || most >= GlobePick::MAX_STEPS) bad = 1;
	}
	std::puts(bad ? "FAILED" : "ok");
	return bad;
}
