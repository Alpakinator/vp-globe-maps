// c5r/globe/ground.h - what the game marks on the ground of a globe map: borders, highlights, the selection ring and the
// hex grid. The game's overlay comes as a picture of the sphere from above a cell near the middle of the view
// (shell/composite/globe_overlay.h); it is laid on the ground after the water by the depth of what is drawn there. The
// grid is not in that picture: it is worked out here for each pixel, so it is as sharp as the screen everywhere.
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
        int q = 0, r = 0;                              // the cell it is seen from
        float sx = 0, sy = 0, tx = 0, ty = 0;          // world units there -> NDC of the picture
        bool grid = false;
        ID3D11ShaderResourceView* fog = nullptr;       // the fog's mask of the flat map (green: never seen), in fogProj's window
        const float* fogProj = nullptr;                // 16 floats, world -> its NDC
        float waterZ = 0;                              // the sea's height: ground below it is marked on the water
    };
    GroundOverlay();
    ~GroundOverlay();
    void reset();   // the device goes
    // Under globe::frame(), into the scene's colour; reads its depth. Does nothing while globe::on() is false.
    void draw(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv, unsigned w, unsigned h, const Input& in);

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

}  // namespace globe
}  // namespace c5r
