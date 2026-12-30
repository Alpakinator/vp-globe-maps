// c5r/globe/ground.h - what the game marks on the ground of a globe map: borders, highlights, the selection ring and the
// hex grid. The game's overlay comes as the camera's picture of the ground (shell/composite/globe_overlay.h); it is laid on
// the ground after the water by the depth of what is drawn there, and once more into the trees' Screen Overlay.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <d3d11.h>

#include <memory>

#include "c5r/globe/bend.h"

namespace c5r {
namespace globe {

class GroundOverlay {
public:
    struct Input {
        ID3D11ShaderResourceView* picture = nullptr;   // premultiplied
        float sphere[16] = {};                         // a point of the unit sphere, 1 -> the picture's clip space
        float eye[4] = {};                             // the sphere point under its camera, the horizon's cosine
        float up[4] = {0, 0, 1, 1};                    // the globe's point in its middle; an angle on its ball per one on the globe
        ID3D11ShaderResourceView* fog = nullptr;       // the fog's mask of the flat map (green: never seen), in fogProj's window
        const float* fogProj = nullptr;                // 16 floats, world -> its NDC
        float waterZ = 0;                              // the sea's height: ground below it is marked on the water
    };
    GroundOverlay();
    ~GroundOverlay();
    void reset();   // the device goes
    // Under globe::frame(), into the scene's colour; reads its depth. Does nothing while globe::on() is false.
    void draw(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv, unsigned w, unsigned h, const Input& in);
    // After draw(), before the trees: what stock's terrain pass lays into their Screen Overlay. Nothing on flat maps.
    static void forTrees(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, unsigned w, unsigned h);
    struct Impl;

private:
    std::unique_ptr<Impl> p_;
};

}  // namespace globe
}  // namespace c5r
