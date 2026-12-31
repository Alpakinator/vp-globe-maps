// ahead.h - the globe's programs, compiled while the map loads (shell/common/hlsl_ahead.h). One function for each file that
// has some; all are called once, by globe::announce.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace c5r {
namespace globe {
void bendAhead();
void sunGroundAhead();
void groundPaintAhead();
void skyAhead();
void groundOverlayAhead();
}  // namespace globe
namespace fow {
void cloudAhead();
void particlesAhead();
}  // namespace fow
}  // namespace c5r
