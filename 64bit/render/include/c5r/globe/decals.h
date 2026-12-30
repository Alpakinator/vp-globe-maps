// decals.h - what the game paints on the ground, on both sides of a cut: resources, ruins, improvements. The game knows
// them on their cell alone, so beside a cut they would end where the copy of the cell begins.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "c5r/decal/decal.h"

namespace c5r {
namespace globe {

// Adds every decal of a cell to the copies of the cell too, turned as the cell is seen from there; one that the game has
// put there itself stays the only one. The set is unchanged on a flat map, and when it cannot be extended.
// Returns the number added.
size_t copyDecals(decal::DecalSet& set);

}  // namespace globe
}  // namespace c5r
