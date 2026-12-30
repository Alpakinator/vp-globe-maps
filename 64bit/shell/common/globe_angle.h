// globe_angle.h - globe maps: how steeply the camera looks down at each zoom.
//
// The player sets the angle for the closest and the farthest zoom, and may set one for the middle; between them it follows
// a smooth curve that never goes beyond its neighbours. The server and the compositor pass the three on as one word, so
// that a reader never sees half of a change.
#pragma once
#include <stdint.h>

// Whole degrees from the ground: 45 is the game's own camera, 90 straight down. middle 0: halfway between the two others.
// flatter: how much flatter the ground lies close up, in hundredths (globe_flat.h); 0 the true globe.
struct GlobeAngles { int close, middle, far_, flatter; };

static const int GLOBE_ANGLE_LEAST = 40, GLOBE_ANGLE_MOST = 80;
static const GlobeAngles GLOBE_ANGLES_SUGGESTED = { 55, 0, 58, 0 };

inline int GlobeAngle_Clamp(int a) { return a < GLOBE_ANGLE_LEAST ? GLOBE_ANGLE_LEAST : a > GLOBE_ANGLE_MOST ? GLOBE_ANGLE_MOST : a; }
inline uint32_t GlobeAngles_Pack(const GlobeAngles& a)
{
	return (uint32_t)GlobeAngle_Clamp(a.close) | (a.middle ? (uint32_t)GlobeAngle_Clamp(a.middle) << 8 : 0u) | (uint32_t)GlobeAngle_Clamp(a.far_) << 16 |
	       (uint32_t)(a.flatter < 0 ? 0 : a.flatter > 100 ? 100 : a.flatter) << 24;
}
// 0, nothing said yet: the suggestion
inline GlobeAngles GlobeAngles_Unpack(uint32_t w)
{
	if (!w) return GLOBE_ANGLES_SUGGESTED;
	const GlobeAngles a = { (int)(w & 255), (int)(w >> 8 & 255), (int)(w >> 16 & 255), (int)(w >> 24) };
	return a;
}

// zoom: 0 the closest, 1 the farthest. Two cubics that meet in the middle; level at both ends, and level in the middle too
// when that is the highest or the lowest of the three. Halfway in the middle gives one plain S-curve.
inline double GlobeAngle_At(const GlobeAngles& a, double zoom)
{
	const double t = zoom > 0 ? (zoom < 1 ? zoom : 1) : 0;
	const double mid = a.middle ? a.middle : (a.close + a.far_) * 0.5;
	const double d0 = mid - a.close, d1 = a.far_ - mid;                    // over half the way each
	const double slope = d0 * d1 > 0 ? 3 * d0 * d1 / (d0 + d1) : 0;        // in the middle, over half the way
	const bool first = t < 0.5;
	const double u = first ? 2 * t : 2 * t - 1, from = first ? a.close : mid, d = first ? d0 : d1;
	const double s = u * u * (3 - 2 * u);
	return from + d * s + slope * (first ? u * u * (u - 1) : u * (1 - u) * (1 - u));
}

// What the camera does now, from the compositor back to the panel: the angle in hundredths of a degree and the zoom in
// thousandths of the way from the closest to the farthest (more than 1000 on the way out to the whole globe). 0: no globe.
inline uint32_t GlobeLook_Pack(double degrees, double zoom)
{
	const double z = zoom > 0 ? (zoom < 60 ? zoom : 60) : 0;
	return (uint32_t)(degrees * 100 + 0.5) | (uint32_t)(z * 1000 + 0.5) << 16;
}
