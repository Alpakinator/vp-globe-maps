#pragma once
// What CvFractal.cpp needs of the game, for the native checks.
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "CvGlobeNet.h"
#include "CvGlobeTopology.h"
typedef unsigned char byte;
typedef unsigned char BYTE;
using std::vector; using std::min; using std::max;
#define ASSERT(...)
#define FAssert(...)
#define DEBUG_VARIABLE(x) ((void)(x))
enum DirectionTypes { NUM_DIRECTION_TYPES = 6 };
inline int range(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
inline int xToHexspaceX(int iX, int iY) { return iX - (iY >= 0 ? iY >> 1 : (iY - 1) / 2); }
inline int hexDistance(int iDX, int iDY)
{
	if ((iDX >= 0) == (iDY >= 0)) return abs(iDX) + abs(iDY);
	return max(abs(iDX), abs(iDY));
}
inline DirectionTypes estimateDirection(int x, int y, int x2, int y2)
{
	const double dx = (x2 - x) + 0.5 * (y2 - y), dy = 0.8660254 * (y2 - y);
	const int d = (int)std::floor(std::atan2(dx, dy) / (GlobeNet::PI / 3));
	return (DirectionTypes)((d % 6 + 6) % 6);
}
// the game's generator and scaling; every draw goes into a hash
class CvRandom
{
public:
	explicit CvRandom(unsigned long long s) : seed(s), calls(0), hash(1469598103934665603ull) {}
	unsigned long get(unsigned long n, const char* = 0)
	{
		if (n < 2) return 0;
		calls++;
		seed = 0x5851f42d4c957f2dull * seed + 0x14057b7ef767814full;
		hash = (hash ^ n) * 1099511628211ull;
		return (unsigned long)((((seed >> 32) & 0xffffffffull) * n) >> 32);
	}
	unsigned long long seed, calls, hash;
};
// a flat map, or a globe whose cells stand in the grid as CvGlobeTopology stores them
struct CvMap
{
	CvMap() : pGlobe(0) {}
	const CvGlobeTopology* pGlobe;
	bool isRoundWorld(int w, int h) const { return pGlobe && w == pGlobe->storageWidth() && h == pGlobe->storageHeight(); }
	bool globeDirection(int x, int y, GlobeNet::Vec& v) const
	{
		const int c = pGlobe->cellAtStorage(x, y);
		if (c < 0) return false;
		pGlobe->position(c, v.x, v.y, v.z);
		return true;
	}
};
struct CvGlobals { CvMap map; CvMap& getMap() { return map; } };
extern CvGlobals GC;
