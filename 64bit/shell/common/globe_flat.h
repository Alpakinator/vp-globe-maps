// globe_flat.h - globe maps: flatter ground close up. The ground lies on a larger ball that touches the globe where the camera
// looks: each place keeps its way and its distance from there. The farther out, the smaller the ball, down to the globe itself:
// else the far side of the globe would come into view, much too wide.
//
// In numbers: an angle on the globe, from the middle of the view, is that angle divided by the factor on the ball, whose
// radius is the globe's times the factor. GlobeFlat_Turned does both ways; its shader form is in globe_hlsl.h.
#pragma once
#include <math.h>

#include "../../../CvGameCoreDLL_Expansion2/CvGlobeNet.h"

// How many times as large the ball is. share: the player's choice, 0 (the true globe) to 1; height: the camera's over the sea;
// radius: the globe's.
inline double GlobeFlat_Factor(double share, double height, double radius)
{
	if (!(share > 0) || !(height > 1)) return 1;
	// how far around the globe the ground right under a camera that high reaches to the horizon
	const auto seen = [&](double k) { return k * acos(k * radius / (k * radius + height)); };
	const double far_ = 1.19;                                        // 68 degrees
	double low = 1, high = 2.5;
	if (seen(low) >= far_) return 1;
	if (seen(high) > far_)
		for (int i = 0; i < 24; ++i) { const double k = (low + high) / 2; (seen(k) > far_ ? high : low) = k; }
	return 1 + (high - 1) * (share < 1 ? share : 1);
}

// p with its angle from `up` times f
inline GlobeNet::Vec GlobeFlat_Turned(const GlobeNet::Vec& p, const GlobeNet::Vec& up, double f)
{
	if (f == 1) return p;
	const double c = GlobeNet::dot(p, up);
	const GlobeNet::Vec e = GlobeNet::vec(p.x - up.x * c, p.y - up.y * c, p.z - up.z * c);
	const double s = sqrt(GlobeNet::dot(e, e));
	if (s < 1e-12) return p;
	const double t = atan2(s, c) * f, a = sin(t) / s, b = cos(t);
	return GlobeNet::vec(e.x * a + up.x * b, e.y * a + up.y * b, e.z * a + up.z * b);
}
