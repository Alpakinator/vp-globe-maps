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
void sunDepth(float deeper);    // 0: as deep as the game paints its light; 1: darker valleys, richer shade. At any time
float sunDepth();           // the same; 0 without that sun
bool sunOnGround();         // and the map is a globe

// Meanwhile the ground is painted as if it were level: the light on level ground is never dark. A slope that was painted
// nearly black would have to be lit up again many times over, with all its grain and with too much of the shade's blue.

// From the paint of a tile: its style and that style's light, in the sun and in the shade.
void groundPainted(int sampleX, int sampleY, unsigned style, ID3D11ShaderResourceView* sun, ID3D11ShaderResourceView* shade);
// And its normals as the game works them out (they are steeper than the ground is), 3 floats each, on the flat map's axes:
// gridW x gridH samples from (sampleX - 1, sampleY - 1).
void groundNormals(int sampleX, int sampleY, const float* normals, uint32_t gridW, uint32_t gridH);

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
