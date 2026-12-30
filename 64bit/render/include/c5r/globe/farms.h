// farms.h - one pattern of fields on both sides of a cut. The farm layout draws its lines over the flat net, so a farm
// beside a cut would end there: the ground beyond it is a copy, which is no farm in the game's eyes.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <vector>

#include "c5r/farmfields/farmfields.h"

namespace c5r {
namespace globe {

// Per farm plot whether it is itself a copy of a cell that lies elsewhere on the net. Empty when the map is no globe.
std::vector<uint8_t> farmCopies(const farmfields::LayoutInput& in);

// Lays the fields and tracks of every cell on its copies too, turned as the cell is seen from there. They stay the cell's
// own (plot and group), and fields that overlap lie in the same order on both sides. Nothing on a flat map.
void copyFarms(const farmfields::LayoutInput& in, farmfields::FarmLayout& layout);

}  // namespace globe
}  // namespace c5r
