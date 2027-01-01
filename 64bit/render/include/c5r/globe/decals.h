// decals.h - what the game paints on the ground, on both sides of a cut: resources, ruins, improvements. The game knows
// them on their cell alone, so beside a cut they would end where the copy of the cell begins.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "c5r/decal/decal.h"

namespace c5r {
namespace globe {

// Makes `out` the set with every decal of a cell on the copies of the cell too, turned as the cell is seen from there; one
// that the game has put there itself stays the only one. Copies so deep in a gap of the net that none of them is seen are
// left out. Returns the number added; 0, and `out` untouched, on a flat map and when the set cannot be extended.
// Render thread.
size_t copyDecals(const decal::DecalSet& set, decal::DecalSet& out);

}  // namespace globe
}  // namespace c5r
