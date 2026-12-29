#pragma once
#ifndef CV_GLOBE_NOISE_H
#define CV_GLOBE_NOISE_H

// Random patterns on a sphere, for the land of globe maps (see CvFractal.cpp). A pattern is a function of the direction from
// the middle of the globe, so it has no edges, no seam and no poles. Plain C++03, header only, no dependencies.

#include <cmath>
#include "CvGlobeNet.h"

namespace GlobeNoise
{
	using GlobeNet::Vec;

	enum { REACH = 2 };	// cubes to each side whose bumps can reach a place
	const double RADIUS = 1.25;	// of a bump, in cubes
	const double HEIGHT = 0.86;	// brings the heights to the spread that the game's flat fractals have

	inline unsigned int mix(unsigned int h)
	{
		h ^= h >> 16; h *= 0x85ebca6bu;
		h ^= h >> 13; h *= 0xc2b2ae35u;
		return h ^ (h >> 16);
	}

	// Round bumps, up and down, at one random place in every cube of a lattice; a place's height is the sum of the bumps that
	// reach it. About -1 to 1, features about one cube wide. Values blended between the corners of the cubes would be quicker,
	// but make land in the shape of boxes.
	struct Lattice
	{
		unsigned int uSeed;
		double fPerUnit;  // cubes per unit of length
		Vec kOffset;

		static double part(unsigned int h) { return (double)(h >> 8) / 16777216.0; }
		// how far, squared, a place lies outside a cube along one axis
		static double beside(double t) { return t < 0 ? t * t : t > 1 ? (t - 1) * (t - 1) : 0; }
		double at(const Vec& p) const
		{
			const double x = p.x * fPerUnit + kOffset.x, y = p.y * fPerUnit + kOffset.y, z = p.z * fPerUnit + kOffset.z;
			const int ix = (int)std::floor(x), iy = (int)std::floor(y), iz = (int)std::floor(z);
			double fSum = 0;
			for (int i = ix - REACH; i <= ix + REACH; i++)
			{
				const double ax = beside(x - i);
				const unsigned int hx = mix(uSeed + 0x9e3779b9u * (unsigned int)i);
				for (int j = iy - REACH; j <= iy + REACH; j++)
				{
					const double ay = ax + beside(y - j);
					if (ay >= RADIUS * RADIUS)
						continue;
					const unsigned int hy = mix(hx + 0x7f4a7c15u * (unsigned int)j);
					for (int k = iz - REACH; k <= iz + REACH; k++)
					{
						if (ay + beside(z - k) >= RADIUS * RADIUS)
							continue;
						unsigned int h = mix(hy + 0x94d049bbu * (unsigned int)k);
						const double dx = i + part(h) - x; h = mix(h + 0x9e3779b9u);
						const double dy = j + part(h) - y; h = mix(h + 0x9e3779b9u);
						const double dz = k + part(h) - z;
						const double t = 1 - (dx * dx + dy * dy + dz * dz) / (RADIUS * RADIUS);
						if (t > 0)
							fSum += t * t * t * (2 * part(mix(h + 0x9e3779b9u)) - 1);
					}
				}
			}
			return fSum * HEIGHT;
		}
	};

	// A turn of the whole sphere, so that the lattice's axes lie anywhere.
	struct Turn
	{
		Vec x, y, z;
		Vec apply(const Vec& p) const { return GlobeNet::vec(GlobeNet::dot(p, x), GlobeNet::dot(p, y), GlobeNet::dot(p, z)); }
	};

	template <class Random> inline double unitDraw(Random& random, const char* szLog) { return (double)random.get(65536, szLog) / 65536.0; }

	template <class Random> inline Vec drawDirection(Random& random, const char* szLog)
	{
		const double z = 2 * unitDraw(random, szLog) - 1 + 1.0 / 65536, l = 2 * GlobeNet::PI * unitDraw(random, szLog);
		const double r = std::sqrt(z * z < 1 ? 1 - z * z : 0);
		return GlobeNet::vec(r * std::cos(l), r * std::sin(l), z);
	}

	// two unit vectors that make a right angle with p and with each other
	inline void tangents(const Vec& p, Vec& a, Vec& b)
	{
		a = GlobeNet::unit(GlobeNet::cross(std::fabs(p.z) < 0.8 ? GlobeNet::vec(0, 0, 1) : GlobeNet::vec(1, 0, 0), p));
		b = GlobeNet::cross(p, a);
	}

	template <class Random> inline Turn drawTurn(Random& random, const char* szLog)
	{
		Turn t;
		t.z = drawDirection(random, szLog);
		tangents(t.z, t.x, t.y);
		return t;
	}

	template <class Random> inline Lattice drawLattice(Random& random, double fSpacing, const char* szLog)
	{
		Lattice l;
		l.uSeed = (unsigned int)random.get(65536, szLog) << 16;
		l.uSeed |= (unsigned int)random.get(65536, szLog);
		l.fPerUnit = 1 / fSpacing;
		l.kOffset.x = 256 * unitDraw(random, szLog);
		l.kOffset.y = 256 * unitDraw(random, szLog);
		l.kOffset.z = 256 * unitDraw(random, szLog);
		return l;
	}

	inline Vec direction(double fLatitude, double fLongitude) // radians
	{
		return GlobeNet::vec(std::cos(fLatitude) * std::cos(fLongitude), std::cos(fLatitude) * std::sin(fLongitude), std::sin(fLatitude));
	}
	inline double latitude(const Vec& p) { return std::asin(p.z < -1 ? -1 : p.z > 1 ? 1 : p.z); }
	inline double longitudeTurns(const Vec& p) // 0 to 1
	{
		const double l = std::atan2(p.y, p.x) / (2 * GlobeNet::PI);
		return l < 0 ? l + 1 : l;
	}
	inline double angle(const Vec& a, const Vec& b)
	{
		const double c = GlobeNet::dot(a, b);
		return std::acos(c < -1 ? -1 : c > 1 ? 1 : c);
	}
}

#endif
