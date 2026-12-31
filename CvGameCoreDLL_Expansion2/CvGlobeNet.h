#pragma once
#ifndef CV_GLOBE_NET_H
#define CV_GLOBE_NET_H

// The unfolded globe: how a Goldberg polyhedron GP(N,0) lies in the game's flat hex grid, and the map between the flat
// world and the sphere. The game DLL, the 64-bit server's renderer and the 32-bit compositor all include this file, so
// there is one definition of the layout. Plain C++03, header only, no dependencies, no allocation.
//
// The net. The 20 faces of the icosahedron are laid out in three rows of N hexes: five triangles pointing north, a
// closed band of ten, five triangles pointing south. North is up. The band wraps from east to west exactly as a flat
// map does. The only places where flat neighbours are not neighbours on the globe are the ten cuts between the polar
// triangles.
//
//      P0      P1      P2      P3      P4         all five P are the north pole
//     /  \    /  \    /  \    /  \    /  \        .
//   U0----U1------U2------U3------U4------(U0)    row 2N
//     \  /  \  /  \  /  \  /  \  /  \  /          the band
//      L1----...                                  row N
//        \  /                                     all five S are the south pole
//
// Lattice coordinates (q, r): q steps east, r steps north-east (the game's hex-space axes). r runs from 0 (south pole)
// to 3N (north pole). The storage grid adds MARGIN rows above and below, so the height field and the coasts of the poles
// have something beside them.
//
// Ghosts. A lattice point outside the triangles still has a meaning: walk on from the nearest cut edge and you stand on
// a real cell, seen in a frame turned by a multiple of 60 degrees. resolve() gives that cell and turn. The game shows
// its flat 3D engine these cells beside each cut, so the engine blends terrain, rivers and coasts across the cut as if
// it were not there. Ghosts have no part in the rules.

#include <cmath>

namespace GlobeNet
{
	// The engine keeps rivers and other things of the map in tables with room for 200 columns; those past it would be
	// drawn in the row above. N = 40 has exactly 200.
	enum { MARGIN = 3, MIN_N = 4, MAX_N = 40 };

	inline int width(int N) { return 5 * N; }
	inline int height(int N) { return 3 * N + 1 + 2 * MARGIN; }
	inline int numCells(int N) { return 10 * N * N + 2; }

	// Clockwise from north-east, the game's DirectionTypes.
	inline int stepQ(int d) { static const int a[6] = { 0, 1, 1, 0, -1, -1 }; return a[d]; }
	inline int stepR(int d) { static const int a[6] = { 1, 0, -1, -1, 0, 1 }; return a[d]; }

	template <class T> inline void turnCW(T& q, T& r)  { const T a = q; q = q + r; r = -a; }  // NE -> E -> SE ...
	template <class T> inline void turnCCW(T& q, T& r) { const T b = r; r = q + r; q = -b; }

	// rounding room on the triangle's edges: none for integers
	inline int edgeRoom(int) { return 0; }
	inline double edgeRoom(double) { return 1e-9; }

	template <class T> inline T wrapQ(T q, int N) // q in [0, 5N)
	{
		const T W = (T)(5 * N);
		while (q < 0) q += W;
		while (q >= W) q -= W;
		return q;
	}

	// Moves a lattice point (integer or real) into the closed net. iTurn is the number of 60 degree clockwise turns that
	// takes a direction in the point's own surroundings to the same direction at the place it moved to. iRegion: -1 south
	// cap, 0 band, 1 north cap. iColumn is the triangle's column for a cap; q may reach 5N there.
	template <class T> inline void resolve(int N, T& q, T& r, int& iTurn, int& iRegion, int& iColumn)
	{
		iTurn = 0;
		iColumn = 0;
		if (r >= (T)N && r <= (T)(2 * N))
		{
			iRegion = 0;
			q = wrapQ(q, N);
			return;
		}
		const bool bNorth = r > (T)(2 * N);
		iRegion = bNorth ? 1 : -1;
		// the south cap is the north cap seen upside down: turn the point half way round the net's middle
		// (q, r) -> (-q, 3N - r) takes L_k to U_-k and S_k to P_-(k+1)
		T a = bNorth ? q : -q;
		T b = bNorth ? r : (T)(3 * N) - r;

		// v from the apex P_k = (kN, 3N); choose k by the nearest apex measured along the row
		// x (in half steps east) = 2a + b; the apex stands at 2kN + 3N
		T x2 = 2 * a + b - (T)(3 * N);
		const T W2 = (T)(10 * N);
		while (x2 < (T)(-N)) { x2 += W2; a += (T)(5 * N); }
		while (x2 >= W2 - (T)N) { x2 -= W2; a -= (T)(5 * N); }
		int k = 0;
		while (x2 >= (T)N) { x2 -= (T)(2 * N); a -= (T)N; k++; }
		T vq = a, vr = b - (T)(3 * N);

		// sector 0 is the triangle: directions from SW up to, but not, SE (the SE edge belongs to the next triangle)
		int n = 0;
		if (vq != 0 || vr != 0)
		{
			// turn a western point counterclockwise and an eastern one clockwise until it lies in the triangle
			const T e = edgeRoom(q);
			while (!(vr < 0 && vq >= -e && vq + vr < e) && n > -4 && n < 4)
			{
				if (x2 < 0)
				{
					turnCCW(vq, vr);
					n--;
				}
				else
				{
					turnCW(vq, vr);
					n++;
				}
			}
		}
		k = ((k + n) % 5 + 5) % 5;
		iTurn = ((n % 6) + 6) % 6;
		a = vq + (T)(k * N);
		b = vr + (T)(3 * N);
		if (bNorth)
		{
			q = a; r = b; iColumn = k;
		}
		else
		{
			iColumn = (9 - k) % 5; // S_j is P_-(j+1)
			q = (T)((iColumn + 1) * N) - vq;
			r = (T)(3 * N) - b;
		}
	}

	// ---- storage grid <-> lattice

	inline void toLattice(int iX, int iY, int& q, int& r) { q = iX - (iY >> 1); r = iY - MARGIN; }
	// The same for a point between the middles of plots: columns along the row, with the half column odd rows are shifted by, and rows.
	inline void toLattice(double fColumn, double fRow, double& q, double& r) { q = fColumn - fRow / 2; r = fRow - MARGIN; }
	inline void toStorage(int N, int q, int r, int& iX, int& iY)
	{
		iY = r + MARGIN;
		iX = wrapQ(q + (iY >> 1), N);
	}

	// The one storage place of the cell a lattice point stands for, and the turn between their frames.
	inline void canonical(int N, int q, int r, int& iX, int& iY, int& iTurn)
	{
		int iRegion, k;
		resolve(N, q, r, iTurn, iRegion, k);
		if (r == 3 * N) q = 0;        // the poles are stored once
		if (r == 0) q = N;
		toStorage(N, q, r, iX, iY);
	}

	// The neighbour of a stored cell one step in direction d, and the direction back. Beside a five-sided cell the net's
	// gap is one hex wide and the step across it lands on the cell itself, seen from its other side: go on from there.
	inline void neighbor(int N, int iX, int iY, int d, int& iX2, int& iY2, int& iBack)
	{
		int q, r, t;
		toLattice(iX, iY, q, r);
		q += stepQ(d); r += stepR(d);
		canonical(N, q, r, iX2, iY2, t);
		if (iX2 == iX && iY2 == iY)
		{
			d = (d - t + 6) % 6;
			q += stepQ(d); r += stepR(d);
			canonical(N, q, r, iX2, iY2, t);
		}
		iBack = (d + 3 + t) % 6;
	}

	// ---- the sphere

	struct Vec { double x, y, z; };
	inline Vec vec(double x, double y, double z) { Vec v; v.x = x; v.y = y; v.z = z; return v; }
	inline double dot(const Vec& a, const Vec& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
	inline Vec cross(const Vec& a, const Vec& b) { return vec(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
	inline Vec unit(const Vec& a) { const double l = std::sqrt(dot(a, a)); return vec(a.x / l, a.y / l, a.z / l); }

	const double PI = 3.14159265358979323846;
	const double EDGE = 1.10714871779409050302; // the angle between neighbouring corners of an icosahedron, atan 2

	// The corners: longitude grows with x, one whole turn over the grid's width.
	inline Vec cornerU(int k) { const double l = 2 * PI * (k + 1) / 5; return vec(2 / std::sqrt(5.0) * std::cos(l), 2 / std::sqrt(5.0) * std::sin(l), 1 / std::sqrt(5.0)); }
	inline Vec cornerL(int k) { const double l = 2 * PI * (k + 0.5) / 5; return vec(2 / std::sqrt(5.0) * std::cos(l), 2 / std::sqrt(5.0) * std::sin(l), -1 / std::sqrt(5.0)); }

	// A point of the closed net as a face (its three corners) and weights that sum to 1. type 0 north cap, 1 band pointing
	// up, 2 band pointing down, 3 south cap.
	inline void faceOf(int N, double q, double r, int iRegion, int iColumn, int& iType, int& k, double* w)
	{
		const double n = N;
		if (iRegion > 0)
		{
			iType = 0; k = iColumn;
			const double b = (r - 2 * n) / n, a = (q - k * n) / n;
			w[0] = 1 - a - b; w[1] = a; w[2] = b;              // U_k, U_k+1, P
			return;
		}
		if (iRegion < 0)
		{
			iType = 3; k = iColumn;
			const double b = (n - r) / n, a = (q - k * n) / n; // L_k + a E; one row south moves SE (1,-1)
			w[0] = 1 - a; w[1] = a - b; w[2] = b;              // L_k, L_k+1, S
			return;
		}
		double a = q / n;
		k = (int)std::floor(a);
		if (k > 4) k = 4;
		a -= k;
		const double b = (r - n) / n;
		if (a + b <= 1)
		{
			iType = 1;
			w[0] = 1 - a - b; w[1] = a; w[2] = b;              // L_k, L_k+1, U_k
		}
		else
		{
			iType = 2;
			w[0] = 1 - a; w[1] = a + b - 1; w[2] = 1 - b;      // U_k, U_k+1, L_k+1
		}
	}

	inline void faceCorners(int iType, int k, Vec* v)
	{
		switch (iType)
		{
		case 0: v[0] = cornerU(k); v[1] = cornerU(k + 1); v[2] = vec(0, 0, 1); break;
		case 1: v[0] = cornerL(k); v[1] = cornerL(k + 1); v[2] = cornerU(k); break;
		case 2: v[0] = cornerU(k); v[1] = cornerU(k + 1); v[2] = cornerL(k + 1); break;
		default: v[0] = cornerL(k); v[1] = cornerL(k + 1); v[2] = vec(0, 0, -1); break;
		}
	}

	// Equal steps along a face's edge are equal angles on the sphere, and the cells inside keep close to one size.
	inline double warp(double w) { return std::sin(w * EDGE); }
	inline double unwarp(double g) { return std::asin(g < -1 ? -1 : g > 1 ? 1 : g) / EDGE; }

	// The point of the unit sphere over a lattice point anywhere in the flat plane, cuts and margins included.
	inline Vec toSphere(int N, double q, double r)
	{
		int iTurn, iRegion, iColumn, iType, k;
		double w[3];
		Vec v[3];
		resolve(N, q, r, iTurn, iRegion, iColumn);
		faceOf(N, q, r, iRegion, iColumn, iType, k, w);
		faceCorners(iType, k, v);
		const double a = warp(w[0]), b = warp(w[1]), c = warp(w[2]);
		return unit(vec(a * v[0].x + b * v[1].x + c * v[2].x, a * v[0].y + b * v[1].y + c * v[2].y, a * v[0].z + b * v[1].z + c * v[2].z));
	}

	// The lattice point inside the net under a point of the unit sphere.
	inline void fromSphere(int N, const Vec& p, double& q, double& r)
	{
		double fBest = -1e30, g[3] = { 0, 0, 0 };
		int iType = 1, k = 0;
		for (int t = 0; t < 4; t++)
			for (int c = 0; c < 5; c++)
			{
				Vec v[3];
				faceCorners(t, c, v);
				const Vec n0 = cross(v[1], v[2]), n1 = cross(v[2], v[0]), n2 = cross(v[0], v[1]);
				const double d = dot(v[0], n0);
				const double a = dot(p, n0) / d, b = dot(p, n1) / d, e = dot(p, n2) / d;
				const double m = a < b ? (a < e ? a : e) : (b < e ? b : e);
				if (m > fBest) { fBest = m; iType = t; k = c; g[0] = a; g[1] = b; g[2] = e; }
			}
		for (int i = 0; i < 3; i++)
			if (g[i] < 0) g[i] = 0;
		// p is a multiple of sum warp(w_i) v_i: find the multiple for which the weights sum to 1
		double s = std::sin(EDGE), fLo = 0, fHi = 4;
		double w[3] = { 0, 0, 0 };
		for (int i = 0; i < 48; i++)
		{
			s = 0.5 * (fLo + fHi);
			w[0] = unwarp(g[0] * s); w[1] = unwarp(g[1] * s); w[2] = unwarp(g[2] * s);
			if (w[0] + w[1] + w[2] < 1) fLo = s; else fHi = s;
		}
		const double n = N;
		switch (iType)
		{
		case 0: q = (k + w[1]) * n; r = (2 + w[2]) * n; break;
		case 1: q = (k + w[1]) * n; r = (1 + w[2]) * n; break;
		case 2: q = (k + 1 - w[0]) * n; r = (2 - w[2]) * n; break;
		default: q = (k + w[1] + w[2]) * n; r = (1 - w[2]) * n; break;
		}
	}

	// The globe's radius in the units of the flat world, where neighbouring hexes stand 64 apart: the sphere has the area
	// of its cells.
	inline double radius(int N) { return 64.0 * std::sqrt(numCells(N) * 0.86602540378443864676 / (4 * PI)); }
}

#endif
