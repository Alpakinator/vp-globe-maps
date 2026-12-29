// globe_pick.h - globe maps: the ground a straight line from the camera meets first.
//
// The game takes the ground under the mouse to be one level plane. Seen from above that is near enough; at the globe's edge
// the line runs almost along the ground, and a hill stands far in front of the place where the line would meet that level.
// So the line is followed from where it comes within reach of the highest ground to the first ground it meets.
#pragma once
#include <math.h>

namespace GlobePick
{
	enum { MAX_STEPS = 220, HALVINGS = 5 };
	const double LEAST_STEP = 4, MOST_STEP = 24;       // in the world's units, 64 to a hex

	// eye: the camera from the middle of the sphere; d: the line's direction, of length 1. level: the ground's height where
	// nothing stands higher, the sea's for one; top: no ground is higher. ground(p, h): the height of the ground under the
	// point p, h away from the middle. True: t is the distance to the first ground met. False: the sky.
	template <class Ground> bool FirstGround(const double eye[3], const double d[3], double radius, double level, double top, Ground& ground, double& t, int& steps)
	{
		steps = 0;
		const double b = eye[0] * d[0] + eye[1] * d[1] + eye[2] * d[2], e2 = eye[0] * eye[0] + eye[1] * eye[1] + eye[2] * eye[2];
		const double lo = b * b - e2 + (radius + level) * (radius + level);
		const bool meets = lo >= 0 && -b - sqrt(lo) >= 0;
		const double end = meets ? -b - sqrt(lo) : 0;
		const double hi = b * b - e2 + (radius + top) * (radius + top);
		if (!(top > level) || hi < 0) { t = end; return meets; }
		double at = -b - sqrt(hi);
		if (at < 0) at = 0;
		// a line that passes over the level ground can still meet a hill, also a little behind the horizon, where one shows
		const double last = meets ? end : -b + sqrt(hi);
		double before = at;
		for (; at < last && steps < MAX_STEPS; ++steps)
		{
			const double p[3] = { eye[0] + d[0] * at, eye[1] + d[1] * at, eye[2] + d[2] * at };
			const double h = sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]), over = h - radius - ground(p, h);
			if (over <= 0)
			{
				double a = before, z = at;
				for (int i = 0; i < HALVINGS && z > a; ++i)
				{
					const double m = 0.5 * (a + z), q[3] = { eye[0] + d[0] * m, eye[1] + d[1] * m, eye[2] + d[2] * m };
					const double l = sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
					if (l - radius - ground(q, l) <= 0) z = m; else a = m;
				}
				t = z;
				return true;
			}
			before = at;
			at += over * 0.5 < LEAST_STEP ? LEAST_STEP : over * 0.5 > MOST_STEP ? MOST_STEP : over * 0.5;
		}
		t = end;
		return meets;
	}
}
