// srv_fight_seam.h - ticket 5978 (epic 0042): a fight across the east-west seam of a wrapping map (unit-combat-server.md
// 18.138, 18.146). Hand-written for this repository. SPDX-License-Identifier: GPL-3.0-or-later
//
// The plots on both sides of the seam lie a whole period apart in world x, and the fight's core knows no period: every place
// of a fight is first taken to the copy of the map nearest the attacker's centre. Pure functions; nothing moves on a map
// without wrapX (the EXE's wrap period can be non-zero there, so the period alone is no test).
#pragma once
#include <cmath>
#include <memory>
#include <vector>

#include "c5r/globe/globe.h"
#include "c5r/globe/route.h"
#include "c5r/heightfield/heightfield.h"
#include "c5r/unitanim/combat.h"
#include "c5r/units/placement.h"

namespace srvunits {

// The world distance between two copies of the map: its columns times a column step of plotCentre.
inline float SeamPeriod(const c5r::heightfield::HeightGrid& g)
{
	return (float)g.mapW * g.hexToWorld[0] * g.sx;
}
// The whole periods that take x to the copy nearest ref: 0 when that is x itself, without wrapX, and for a number not finite.
inline float SeamShift(float x, float ref, float period, bool wrapX)
{
	if(!wrapX || !std::isfinite(period) || period <= 0 || !std::isfinite(x) || !std::isfinite(ref))
		return 0.0f;
	const float k = std::round((ref - x) / period);
	return k == 0.0f ? 0.0f : k * period;
}
// A unit's placement input moved to the copy nearest ref BEFORE its places are computed (its root, or its plot's centre);
// the shift. Places computed there are bit for bit those of its slots there, which the walk home goes to; places computed
// in its own copy and moved afterwards can differ in the last digit, and a figure then arrives a frame later.
inline float SeamBringInput(c5r::units::PlacementInput& in, const c5r::heightfield::HeightGrid& g, float ref)
{
	float x = in.rootX, y = in.rootY;
	if(!in.hasRoot && !c5r::units::plotCentre(g, in.plotX, in.plotY, x, y).ok())
		return 0.0f;
	const float d = SeamShift(x, ref, SeamPeriod(g), g.wrapX);
	if(d != 0.0f)
	{
		in.hasRoot = true;
		in.rootX = x + d;
		in.rootY = y;
	}
	return d;
}
// A participant's places (its centre, its standing figures, its whole layout) taken to the copy nearest ref; the shift.
inline float SeamBring(c5r::unitanim::CombatUnitFigures& u, float ref, float period, bool wrapX)
{
	const float d = u.has_centre ? SeamShift(u.centre_x, ref, period, wrapX) : 0.0f;
	if(d != 0.0f)
	{
		u.centre_x += d;
		for(std::vector<float>* v : {&u.x, &u.layout_x})
			for(float& x : *v)
				x += d;
	}
	return d;
}
// Every participant but the attacker, by the attacker's centre (none known: nothing moves); how many moved.
inline int SeamBringFight(const c5r::unitanim::CombatUnitFigures& att, c5r::unitanim::CombatUnitFigures& def,
                          std::vector<c5r::unitanim::CombatUnitFigures>& others, float period, bool wrapX)
{
	if(!att.has_centre)
		return 0;
	int n = SeamBring(def, att.centre_x, period, wrapX) != 0.0f ? 1 : 0;
	for(c5r::unitanim::CombatUnitFigures& u : others)
		n += SeamBring(u, att.centre_x, period, wrapX) != 0.0f ? 1 : 0;
	return n;
}

// ---- globe maps: the cell under a flat place, its own or a ghost beside a cut (CvGlobeNet.h)
struct NetSpot
{
	int q = 0, r = 0;       // the nearest lattice point
	int x = 0, y = 0;       // the grid place of the cell it stands for
	int turn = 0;           // direction d there is direction (d + turn) % 6 of the cell
	bool ghost = false;     // it is not the cell's own place
	double off = 0;         // how far the flat place is from its middle, in plots
};
inline NetSpot SpotAt(int n, int q, int r)
{
	NetSpot s;
	s.q = q;
	s.r = r;
	GlobeNet::canonical(n, q, r, s.x, s.y, s.turn);
	int gx, gy;
	GlobeNet::toStorage(n, q, r, gx, gy);
	s.ghost = gx != s.x || gy != s.y;
	if(s.ghost && (r == 0 || r == 3 * n) && q % n == 0)
	{
		// a pole's other corners of the net: each step to the next one turns by a direction, the fifth is beside the first
		const int k = (((r ? q : n - q) / n) % 5 + 5) % 5;
		s.turn = k == 4 ? 1 : (6 - k) % 6;
	}
	return s;
}
inline NetSpot SpotAt(int n, const c5r::heightfield::HeightGrid& g, double x, double y)
{
	c5r::globe::Place p;
	p.sx = g.sx;
	p.sy = g.sy;
	p.ox = g.ox;
	p.oy = g.oy;
	double q, r;
	p.toLattice(x, y, q, r);
	int a = (int)std::floor(q + 0.5), b = (int)std::floor(r + 0.5);
	const double da = std::fabs(q - a), db = std::fabs(r - b), dc = std::fabs(q + r - std::floor(q + r + 0.5));
	if(da > db && da > dc)
		a = (int)std::floor(q + r + 0.5) - b;
	else if(db > dc)
		b = (int)std::floor(q + r + 0.5) - a;
	NetSpot s = SpotAt(n, a, b);
	const double u = q - a, v = r - b;
	s.off = std::sqrt(u * u + u * v + v * v);
	return s;
}

// ---- globe maps: a fight on the ground unrolled along its way (c5r/globe/route.h), in place of a copy of the map a period
// aside. Every place of the fight is taken onto that ground before the fight sees it, and back to the net when it is drawn.

using FightRoute = std::shared_ptr<const c5r::globe::Route>;
// The ground of a fight from (ax, ay) to (tx, ty); null on a flat map.
inline FightRoute MakeFightRoute(const c5r::heightfield::HeightGrid& g, float ax, float ay, float tx, float ty)
{
	const int n = c5r::globe::announced();
	if(!n || !g.wrapX || !c5r::heightfield::gridFitsMap(g, GlobeNet::width(n), GlobeNet::height(n)))
		return FightRoute();
	return std::make_shared<const c5r::globe::Route>(n, g.sx, g.sy, g.ox, g.oy, ax, ay, tx, ty);
}
// A place of the net on the fight's ground (nothing changed when it has none); yaw: how the way back to the net turns.
inline bool ToFight(const FightRoute& way, float& x, float& y, double& yaw)
{
	double u, v;
	yaw = 0;
	if(!way || !way->ground(x, y, u, v, yaw))
		return false;
	x = (float)u;
	y = (float)v;
	return true;
}
// ... and back.
inline void ToNet(const FightRoute& way, float& x, float& y, double& yaw)
{
	yaw = 0;
	if(!way)
		return;
	double u, v;
	way->net(x, y, u, v, yaw);
	x = (float)u;
	y = (float)v;
}
// A unit's placement input taken onto the fight's ground, its heading with it. False: it stays as it is.
inline bool BringInput(const FightRoute& way, c5r::units::PlacementInput& in, const c5r::heightfield::HeightGrid& g)
{
	float x = in.rootX, y = in.rootY;
	double yaw;
	if((!in.hasRoot && !c5r::units::plotCentre(g, in.plotX, in.plotY, x, y).ok()) || !ToFight(way, x, y, yaw))
		return false;
	in.hasRoot = true;
	in.rootX = x;
	in.rootY = y;
	in.yaw = (float)((in.hasYaw ? in.yaw : c5r::units::facingYaw(in.facing)) - yaw);
	in.hasYaw = true;
	return true;
}

}  // namespace srvunits
