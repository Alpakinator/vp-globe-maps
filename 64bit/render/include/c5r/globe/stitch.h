// stitch.h - one ground on both sides of a cut. The game builds the height field over the flat net and picks its hills
// and mountains at random, so the copies beside a cut differ from the cells they stand for.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "c5r/heightfield/heightfield.h"

namespace c5r {
namespace globe {

// Gives every sample beside a cut of GP(n,0)'s net the ground of the place it stands for, and lets the two sides run into
// each other over a little more than half a cell. False (g unchanged) when g is not that globe's grid.
bool stitch(heightfield::HeightGrid& g, int n);

}  // namespace globe
}  // namespace c5r
