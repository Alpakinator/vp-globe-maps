// lit.h - the light on a globe. The game's pixel shaders reckon with flat ground: one direction of the sun and one place
// of the camera for the whole map. On the globe the net's pieces stand turned against each other and the camera is
// somewhere else for each of them, so the shine of the water broke off where two pieces meet. The bending stage hands
// each pixel two values more - how its ground is turned against north and where the camera is as seen from it - and a
// shader made inside a LightScope reads those instead of the constants named there.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

#include "c5r/status.h"

namespace c5r {
namespace globe {

struct LightConstant {
    uint8_t slot;    // the constant buffer
    uint16_t row;    // the row: xyz
    bool place;      // the camera's place; else a direction
};

// For the pixel shaders created while it lives (through Bend's device). seam: they are drawn in Layer::Seam too.
struct LightScope {
    LightScope(const LightConstant* c, size_t n, bool seam = false);
    ~LightScope();
    LightScope(const LightScope&) = delete;
    LightScope& operator=(const LightScope&) = delete;
};
const std::vector<LightConstant>& lightConstants();   // of the scope now, on this thread
bool lightSeam();

// The program with its reads of those rows replaced: a direction d by (dot(d.xy, turn.xy), dot(d.xy, turn.zw), d.z), the
// place by eye.xyz. turn (GLOBETURN0) and eye (GLOBEEYE0) are new inputs in registers `reg` and `reg` + 1, the first after
// the program's own. With fade one more input follows (GLOBEFADE0): the least of its three values is a factor on the
// alpha of the first target. lit: turn and eye are there. Fails with NotFound when it reads none of the rows and has no fade.
Status relight(const uint8_t* code, size_t size, const std::vector<LightConstant>& rows, bool fade, std::vector<uint8_t>& out,
               uint32_t& reg, bool& lit);

}  // namespace globe
}  // namespace c5r
