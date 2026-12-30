// c5r/globe/sky.h - what is around a globe map: the stars behind it and the air over it. The air stands in for the
// game's distance fog, which is reckoned on flat ground and would jump where the net is cut (globe.h hazeScale()).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <d3d11.h>

#include <memory>

#include "c5r/globe/bend.h"

namespace c5r {
namespace globe {

class Sky {
public:
    Sky();
    ~Sky();
    void reset();   // the device goes
    // both do nothing while globe::on() is false
    void space(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, unsigned w, unsigned h);   // before the world
    // clears the depth to what is before the horizon. The sea is seen through and writes no depth, so without this what stands
    // beyond it would show in it, and what reads the depth would take the far side of the globe for the near one.
    void horizon(ID3D11DeviceContext* ctx, ID3D11DepthStencilView* dsv, unsigned w, unsigned h, float sea);
    // after the clouds; the scene's depth says how much of the air is before each thing
    void air(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv, unsigned w, unsigned h);

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

}  // namespace globe
}  // namespace c5r
