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

	inline unsigned int mix(unsigned int h)
	{
		h ^= h >> 16; h *= 0x85ebca6bu;
		h ^= h >> 13; h *= 0xc2b2ae35u;
		return h ^ (h >> 16);
	}

	// Random values at the corners of a lattice of cubes, blended in between: -1 to 1, features about one cube wide.
	struct Lattice
	{
		unsigned int uSeed;
		double fPerUnit;  // cubes per unit of length
		Vec kOffset;

		double corner(int x, int y, int z) const
		{
			const unsigned int h = mix(mix(mix(uSeed + 0x9e3779b9u * (unsigned int)x) + 0x7f4a7c15u * (unsigned int)y) + 0x94d049bbu * (unsigned int)z);
			return (double)(h >> 8) / 8388607.5 - 1;
		}
		static double fade(double t) { return t * t * (3 - 2 * t); }
		double at(const Vec& p) const
		{
			const double x = p.x * fPerUnit + kOffset.x, y = p.y * fPerUnit + kOffset.y, z = p.z * fPerUnit + kOffset.z;
			const int ix = (int)std::floor(x), iy = (int)std::floor(y), iz = (int)std::floor(z);
			const double u = fade(x - ix), v = fade(y - iy), w = fade(z - iz);
			double a[2];
			for (int k = 0; k < 2; k++)
			{
				const double b = corner(ix, iy, iz + k) * (1 - u) + corner(ix + 1, iy, iz + k) * u;
				const double c = corner(ix, iy + 1, iz + k) * (1 - u) + corner(ix + 1, iy + 1, iz + k) * u;
				a[k] = b * (1 - v) + c * v;
			}
			return a[0] * (1 - w) + a[1] * w;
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
