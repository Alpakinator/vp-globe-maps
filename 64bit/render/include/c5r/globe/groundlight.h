// groundlight.h - the light a globe's ground is painted with. The game paints every tile of the flat net with one sun;
// on the globe the net's pieces lie turned against each other, and a mountain's shadow may fall over a cut. This gives
// the paint its directions point by point, and casts the shadows with rays that turn where they pass from one side of a
// cut to the other.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <vector>

#include "c5r/status.h"
#include "c5r/heightfield/heightfield.h"

struct ID3D11Buffer;
struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;
struct ID3D11ShaderResourceView;

namespace c5r {
namespace globe {

// One tile's: its grid of gridW x gridH samples from (originX - 1, originY - 1).
struct GroundLight {
    int n = 0;                                      // the globe's size
    int originX = 0, originY = 0;
    uint32_t gridW = 0, gridH = 0;
    const heightfield::HeightGrid* ground = nullptr;
    std::vector<float> turn;                        // per point: cosine and sine of the flat axes against east and north
    bool level = false;                             // the ground is painted as if it were level (sunground.h)
    // the game's normals of the same grid (3 floats each) turned to east and north
    void turnNormals(std::vector<float>& normals) const;
};
// False on a flat map.
bool groundLight(const heightfield::HeightGrid& g, int originX, int originY, uint32_t gridW, uint32_t gridH, GroundLight& out);

struct ShadowInputs {
    ID3D11ShaderResourceView* heightPage = nullptr; // the game's page of heights, in alpha
    float offset[2] = {0, 0}, texel[2] = {0, 0};    // sample -> page
    float scale[3] = {1, 1, 1};                     // world units of a sample's steps and of a height step
    float sun[2] = {0, 0};                          // the shadow direction's flat part, on the flat map
    uint32_t draws = 1;
};

// Two passes of a tile's paint. Both draw into the bound target through a square viewport over the whole tile, with the
// bound sampler of slot 0, and leave their own buffers and programs bound.
class GroundPaint {
  public:
    ~GroundPaint();
    // The relief of the materials (their heights in the red of heights) as the game's normal map, turned to east and north.
    Status relief(ID3D11DeviceContext* ctx, const GroundLight& light, ID3D11ShaderResourceView* heights, const float step[2], float strength);
    // The shadows, ONE + ONE.
    Status shadow(ID3D11DeviceContext* ctx, const GroundLight& light, const ShadowInputs& in);
    // After relief: a little golden sunshine over a finished paint, on warm colours only. Snow and bare rock stay as they are.
    Status gild(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* paint, float much);

  private:
    struct Impl;
    Status begin(ID3D11DeviceContext* ctx, const GroundLight& light, unsigned& indices);
    Impl* p_ = nullptr;
};

}  // namespace globe
}  // namespace c5r
