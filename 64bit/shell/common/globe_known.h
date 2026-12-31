// globe_known.h - globe maps: the part of the globe a player knows, for the camera and the minimap.
//
// On a flat map the game keeps the camera near what the player has seen: the middle of the view stays inside the box around
// all revealed tiles and one tile more. On a globe the same is a region wrapped around the revealed cells: 32 great circles
// with every known cell on their inner side. It is as tight as the game's box or tighter, and has no edges of a map in it.
// For a picture of the region there is the smallest cap with all known cells in it as well.
//
// Great circles cannot be wrapped around more than half a ball. From a cap of 80 degrees on the region is `wide`: the camera
// then goes by how far the nearest known land is, on a coarse globe of its own (GLOBE_KNOWN_COARSE), one bit a cell.
//
// The server finds the region when the fog changes (GlobeKnownFinder) and hands it to the compositor (VPShellGlobeKnown in
// shell_shared.h). Both hold the middles of the known cells and no margin: who uses them adds their own.
#pragma once
#include <math.h>
#include <stdint.h>

#include <vector>

#include "../../../CvGameCoreDLL_Expansion2/CvGlobeNet.h"

enum GlobeKnownState
{
	GLOBE_KNOWN_NOTHING = 0,   // no known cell yet, or the map is still loading
	GLOBE_KNOWN_REGION = 1,
	GLOBE_KNOWN_OPEN = 2       // the whole globe may be shown
};
static const int GLOBE_KNOWN_SIDES = 32;
static const int GLOBE_KNOWN_COARSE = 15;                                      // the coarse globe's N
static const int GLOBE_KNOWN_LAND = (10 * GLOBE_KNOWN_COARSE * GLOBE_KNOWN_COARSE + 2 + 7) / 8;   // bytes for its cells

struct GlobeKnown
{
	int state;
	GlobeNet::Vec centre;                     // of the smallest cap, a unit vector
	double radius;                            // of the cap, in radians, to the middle of its farthest known cell; under PI
	bool wide;                                // side holds nothing, land counts
	GlobeNet::Vec side[GLOBE_KNOWN_SIDES];    // unit vectors; a place p is inside when dot(side[i], p) >= 0 for all of them
	uint8_t land[GLOBE_KNOWN_LAND];           // the coarse globe's cells with a known cell in them, in the order of GlobeKnown_Coarse
};

// The cells of the coarse globe.
inline const std::vector<GlobeNet::Vec>& GlobeKnown_Coarse()
{
	static const std::vector<GlobeNet::Vec> s_cells = [] {
		std::vector<GlobeNet::Vec> v;
		const int n = GLOBE_KNOWN_COARSE;
		for (int y = 0; y < GlobeNet::height(n); ++y)
			for (int x = 0; x < GlobeNet::width(n); ++x)
			{
				int q, r, cx, cy, turn;
				GlobeNet::toLattice(x, y, q, r);
				if (r < 0 || r > 3 * n) continue;
				GlobeNet::canonical(n, q, r, cx, cy, turn);
				if (cx == x && cy == y) v.push_back(GlobeNet::toSphere(n, q, r));
			}
		return v;
	}();
	return s_cells;
}
// The coarse cell nearest to p with known land in it (land null: any coarse cell), and the cosine of the angle to it; -1: none.
inline int GlobeKnown_Nearest(const uint8_t* land, const GlobeNet::Vec& p, double& cosine)
{
	const std::vector<GlobeNet::Vec>& c = GlobeKnown_Coarse();
	int at = -1;
	cosine = -2;
	for (size_t i = 0; i < c.size(); ++i)
		if (!land || (land[i >> 3] >> (i & 7) & 1))
		{
			const double d = GlobeNet::dot(c[i], p);
			if (d > cosine) { cosine = d; at = (int)i; }
		}
	return at;
}

// How far p lies outside the region, in radians; 0 or less: inside.
inline double GlobeKnown_Outside(const GlobeKnown& k, const GlobeNet::Vec& p, int* which = nullptr)
{
	double least = 2;
	int at = 0;
	for (int i = 0; i < GLOBE_KNOWN_SIDES; ++i)
	{
		const double d = GlobeNet::dot(k.side[i], p);
		if (d < least) { least = d; at = i; }
	}
	if (which) *which = at;
	return -asin(least < -1 ? -1 : least > 1 ? 1 : least);
}

// p turned by an angle toward q; false when they are the same place or opposite ones
inline bool GlobeKnown_Toward(GlobeNet::Vec& p, const GlobeNet::Vec& q, double angle)
{
	const double c = GlobeNet::dot(p, q);
	const GlobeNet::Vec in = GlobeNet::vec(q.x - p.x * c, q.y - p.y * c, q.z - p.z * c);
	const double l = sqrt(GlobeNet::dot(in, in));
	if (l < 1e-9) return false;
	const double a = cos(angle), b = sin(angle) / l;
	p = GlobeNet::unit(GlobeNet::vec(p.x * a + in.x * b, p.y * a + in.y * b, p.z * a + in.z * b));
	return true;
}

// With a wide region: as far as this from the nearest known land, in radians, for a player's room of so many. A coarse cell
// reaches 3 degrees from its middle.
inline double GlobeKnown_WideRoom(double room) { return 5 * room + 0.0524; }

// Where a camera that was over `from` and wants to go to `to` may go: not farther outside than `room` (radians), or than it is
// already. At the border it slides along.
inline GlobeNet::Vec GlobeKnown_Kept(const GlobeKnown& k, const GlobeNet::Vec& from, const GlobeNet::Vec& to, double room)
{
	if (k.state == GLOBE_KNOWN_OPEN) return to;
	if (k.state != GLOBE_KNOWN_REGION) return from;
	GlobeNet::Vec p = to;
	if (k.wide)
	{
		double c;
		if (GlobeKnown_Nearest(k.land, from, c) < 0) return from;
		const double was = acos(c > 1 ? 1 : c), most = GlobeKnown_WideRoom(room), reach = was > most ? was : most;
		const int i = GlobeKnown_Nearest(k.land, p, c);
		const double over = acos(c > 1 ? 1 : c) - reach;
		return over <= 1e-7 || GlobeKnown_Toward(p, GlobeKnown_Coarse()[i], over) ? p : from;
	}
	const double was = GlobeKnown_Outside(k, from);
	if (was > room) room = was;
	for (int n = 0; n < 64; ++n)
	{
		int i;
		const double over = GlobeKnown_Outside(k, p, &i) - room;
		if (over <= 1e-7) return p;
		if (!GlobeKnown_Toward(p, k.side[i], over)) return from;   // the far side of the globe: no way is the shorter one
	}
	return GlobeKnown_Outside(k, p) <= room + 1e-4 ? p : from;
}

class GlobeKnownFinder
{
public:
	// known(x, y): whether the player knows the cell stored there; asked once for every cell of a globe of size n. far_: the
	// whole globe may be shown whatever is known. False: nothing changed since the last call.
	template <class Known> bool find(int n, const Known& known, bool far_)
	{
		if (n != n_) cells(n);
		bool changed = first_ || far_ != wasFar_;
		size_t count = 0;
		for (Cell& c : cells_)
		{
			const bool k = known(c.x, c.y);
			changed |= k != c.known;
			c.known = k;
			count += k;
		}
		if (!changed) return false;
		first_ = false;
		wasFar_ = far_;
		out = GlobeKnown();
		// a few cells nobody can see must not keep it closed
		if (far_ || count * 100 >= cells_.size() * 98) out.state = GLOBE_KNOWN_OPEN;
		else if (count)
		{
			out.state = GLOBE_KNOWN_REGION;
			const bool half = cap();
			if (!half) largeCap();
			const double degrees = out.radius * 180 / GlobeNet::PI;
			out.wide = !half || degrees >= (wasWide_ ? 78 : 80);
			if (!out.wide) sides();
			else
				for (const Cell& c : cells_)
					if (c.known) out.land[c.coarse >> 3] |= (uint8_t)(1 << (c.coarse & 7));
		}
		wasWide_ = out.wide;
		return true;
	}
	GlobeKnown out = GlobeKnown();

private:
	struct Cell { GlobeNet::Vec p; int x, y, coarse; bool known; };
	std::vector<Cell> cells_;
	int n_ = 0;
	bool first_ = true, wasFar_ = false, wasWide_ = false;

	void cells(int n)
	{
		n_ = n;
		first_ = true;
		cells_.clear();
		for (int y = 0; y < GlobeNet::height(n); ++y)
			for (int x = 0; x < GlobeNet::width(n); ++x)
			{
				int q, r, cx, cy, turn;
				GlobeNet::toLattice(x, y, q, r);
				if (r < 0 || r > 3 * n) continue;
				GlobeNet::canonical(n, q, r, cx, cy, turn);
				if (cx != x || cy != y) continue;
				Cell c = { GlobeNet::toSphere(n, q, r), x, y, 0, false };
				double cosine;
				c.coarse = GlobeKnown_Nearest(nullptr, c.p, cosine);
				cells_.push_back(c);
			}
	}

	// The smallest cap: two or three of the cells lie on its rim. Each round takes in the cell farthest outside, and the cap
	// grows; a dozen rounds do. False: no half of the globe holds them all.
	bool cap()
	{
		using namespace GlobeNet;
		Vec rim[3];
		int m = 0;
		Vec c = vec(0, 0, 1);
		double cosR = 2;
		for (const Cell& k : cells_)
			if (k.known) { c = rim[0] = k.p; m = 1; cosR = 1; break; }
		for (int round = 0; round < 200; ++round)
		{
			const Cell* far_ = nullptr;
			double least = cosR - 1e-10;
			for (const Cell& k : cells_)
				if (k.known) { const double d = dot(k.p, c); if (d < least) { least = d; far_ = &k; } }
			if (!far_) break;
			// the smallest cap of the rim and the new cell, whose rim has the new cell on it
			const Vec p = far_->p;
			Vec best = c, on[3];
			int bestM = 0;
			double bestCos = -2;
			const auto fits = [&](Vec to, const Vec* with, int n) {
				const double l = sqrt(dot(to, to));
				if (l < 1e-12) return;
				to = vec(to.x / l, to.y / l, to.z / l);
				if (dot(to, p) < 0) to = vec(-to.x, -to.y, -to.z);
				const double cr = dot(to, p);
				if (cr <= bestCos) return;
				for (int i = 0; i < m; ++i) if (dot(rim[i], to) < cr - 1e-9) return;
				bestCos = cr; best = to; bestM = n + 1;
				on[0] = p;
				for (int i = 0; i < n; ++i) on[i + 1] = with[i];
			};
			for (int i = 0; i < m; ++i)
			{
				fits(vec(p.x + rim[i].x, p.y + rim[i].y, p.z + rim[i].z), &rim[i], 1);
				for (int j = i + 1; j < m; ++j)
				{
					const Vec two[2] = { rim[i], rim[j] };
					const Vec a = vec(rim[i].x - p.x, rim[i].y - p.y, rim[i].z - p.z), b = vec(rim[j].x - p.x, rim[j].y - p.y, rim[j].z - p.z);
					fits(cross(a, b), two, 2);
				}
			}
			if (!bestM || bestCos >= cosR) return false;
			c = best; cosR = bestCos; m = bestM;
			for (int i = 0; i < m; ++i) rim[i] = on[i];
		}
		take(c);
		return out.radius < PI / 2;
	}
	// c as the centre: the radius that holds every known cell
	void take(const GlobeNet::Vec& c)
	{
		const double least = farthest(c);
		out.centre = c;
		out.radius = acos(least > 1 ? 1 : least < -1 ? -1 : least);
	}
	double farthest(const GlobeNet::Vec& c) const
	{
		double least = 2;
		for (const Cell& k : cells_)
			if (k.known) { const double d = GlobeNet::dot(k.p, c); if (d < least) least = d; }
		return least;
	}
	// More than half the globe: the cap is what the largest cap without a known cell leaves over. That one is looked for from
	// the coarse globe's cells, then in smaller and smaller steps around the best.
	void largeCap()
	{
		using namespace GlobeNet;
		uint8_t land[GLOBE_KNOWN_LAND] = {};
		for (const Cell& k : cells_) if (k.known) land[k.coarse >> 3] |= (uint8_t)(1 << (k.coarse & 7));
		Vec c = vec(0, 0, 1);
		double nearest = 2;
		for (const Vec& p : GlobeKnown_Coarse())
		{
			double cosine;
			GlobeKnown_Nearest(land, p, cosine);
			if (cosine < nearest) { nearest = cosine; c = p; }
		}
		c = vec(-c.x, -c.y, -c.z);
		double least = farthest(c);
		for (double step = 0.05; step > 0.0005; step /= 2)
			for (int i = 0; i < 6; ++i)
			{
				const Vec e = unit(fabs(c.z) < 0.9 ? cross(vec(0, 0, 1), c) : cross(vec(1, 0, 0), c)), n = cross(c, e);
				const double a = cos(PI * i / 3) * step, b = sin(PI * i / 3) * step;
				const Vec t = unit(vec(c.x + e.x * a + n.x * b, c.y + e.y * a + n.y * b, c.z + e.z * a + n.z * b));
				const double l = farthest(t);
				if (l > least) { least = l; c = t; i = -1; }
			}
		take(c);
	}

	// Seen from the middle of the ball on a plane that touches it at the cap's centre, great circles are straight lines: the
	// sides are the lines that touch the known cells there, one for each of 32 directions.
	void sides()
	{
		using namespace GlobeNet;
		const Vec c = out.centre;
		const Vec e = unit(fabs(c.z) < 0.9 ? cross(vec(0, 0, 1), c) : cross(vec(1, 0, 0), c)), n = cross(c, e);
		double cs[GLOBE_KNOWN_SIDES], sn[GLOBE_KNOWN_SIDES], most[GLOBE_KNOWN_SIDES];
		for (int i = 0; i < GLOBE_KNOWN_SIDES; ++i)
		{
			cs[i] = cos(2 * PI * i / GLOBE_KNOWN_SIDES);
			sn[i] = sin(2 * PI * i / GLOBE_KNOWN_SIDES);
			most[i] = -1e30;
		}
		for (const Cell& k : cells_)
		{
			if (!k.known) continue;
			const double z = dot(k.p, c), x = dot(k.p, e) / z, y = dot(k.p, n) / z;
			for (int i = 0; i < GLOBE_KNOWN_SIDES; ++i)
			{
				const double h = x * cs[i] + y * sn[i];
				if (h > most[i]) most[i] = h;
			}
		}
		for (int i = 0; i < GLOBE_KNOWN_SIDES; ++i)
			out.side[i] = unit(vec(c.x * most[i] - e.x * cs[i] - n.x * sn[i], c.y * most[i] - e.y * cs[i] - n.y * sn[i],
			                       c.z * most[i] - e.z * cs[i] - n.z * sn[i]));
	}
};
