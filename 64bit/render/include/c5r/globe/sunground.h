// c5r/globe/sunground.h - the ground of a globe map in the light of the one sun. The game paints its light and the
// mountains' shadows into every tile once, each tile with the sun of its own place on the flat map, so around a pole the
// shadows fanned out. With this on the tiles are painted without the shadows, and each frame the finished picture of the
// ground is laid over with what the light of now is to the light painted: the same light from all sides (the style's two
// cube maps) and the same rule of shadows over the same height field, with the sun that stands still over the picture.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <d3d11.h>

#include <memory>

#include "c5r/globe/globe.h"

namespace c5r {
namespace globe {

// Set before a map's tiles are painted; off: all as if this file were not there.
void sunOnGround(bool on);
bool sunOnGround();         // and the map is a globe

// Toward the poles the light of the moment turns ever further from the painted one, and slopes painted dark would have
// to be lit up again, with all their grain. So there the paint takes the ground as level: 0 not at all, 1 fully.
float paintedPlain(float polar);

// From the paint of a tile: its style and that style's light, in the sun and in the shade.
void groundPainted(int sampleX, int sampleY, unsigned style, ID3D11ShaderResourceView* sun, ID3D11ShaderResourceView* shade);

class GroundSun {
public:
    GroundSun();
    ~GroundSun();
    void reset();           // the device goes
    void changed();         // the height field is another
    // Under globe::frame(), after the ground and before all else. fog, fogProj: GroundOverlay::Input's.
    void draw(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv, unsigned w, unsigned h,
              const heightfield::HeightGrid& g, ID3D11ShaderResourceView* fog, const float* fogProj);
    const char* failure() const;   // null while all is well
    struct Impl;

private:
    std::unique_ptr<Impl> p_;
};

}  // namespace globe
}  // namespace c5r
