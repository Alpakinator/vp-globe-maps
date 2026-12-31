// bend.h - draws the flat scene on the globe. The renderers keep their own shaders and their flat camera. A device
// wrapper notes the outputs of every vertex and domain shader; a context wrapper puts one more stage behind them while
// the scene's own picture is drawn: a geometry shader that takes each corner's clip position back to its flat place,
// bends it onto the sphere (globe.h) and projects it again. All other outputs pass through untouched, so a pixel shader
// still sees flat ground: height field, caches, fog and overlay need no change.
// Ground is cut along the edges of the net; both sides of a cut show the same land there, so the two halves meet.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <d3d11.h>

#include <memory>
#include <string>

namespace c5r {
namespace globe {

enum class Layer {
    Ground,   // cut along the net's edges
    Veil,     // cut too; for large triangles that are seen through
    Seam,     // only the strip beyond the cuts, laid over the other side; programs made for it only (lit.h)
    Ice,      // cut too, but each side goes on a little beyond the cut and sinks into the sea there
    Object,   // whole, wherever its corners are
    Off       // not in the world (screen space)
};

class Bend {
public:
    Bend();
    ~Bend();
    Bend(const Bend&) = delete;
    Bend& operator=(const Bend&) = delete;
    typedef void (*LogFn)(const char* line);
    // Wraps the device and its immediate context (both kept, referenced) until reset().
    void wrap(ID3D11Device* dev, ID3D11DeviceContext* ctx, LogFn log);
    void reset();
    ID3D11Device* device() const;
    ID3D11DeviceContext* context() const;   // the wrapper: draws into the targets given to begin() are bent
    // Before begin() and shadow(), every frame: the fog mask and the matrix from the flat world to it. What was never seen is
    // then not drawn: its ground lies level, nothing stands on it and it casts no shadow. Null: all is drawn.
    void seen(ID3D11ShaderResourceView* mask, const float* window);
    // The scene's picture under globe::frame(); no-ops when the module is off.
    void begin(ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv);
    void end();
    // While a globe's map loads, on the thread that draws, between frames: draws one unseen triangle with each pair of a
    // vertex shader and its bending stage. DXVK gives such a pair to the graphics driver at its first draw only, and the
    // picture waits for it (up to a second each). Cheap when there is nothing new.
    void prepare();
    // Before begin(): draws into rtv, the game's map of shadows under the matrix m, are laid out as globe::unfold says.
    // Null ends it.
    void shadow(ID3D11RenderTargetView* rtv, const float m[16]);
    long long draws() const, failures() const;

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

// The layer of the draws that follow, of the Bend that is between begin() and end() (one per process).
// HLSL: float3 toSphere(float2 lattice, float N), for a program that needs the sphere point itself. Exact on the net; a
// corner of a shape that reaches over the middle of a gap belongs to the other side: take it per pixel.
const char* netShader();

void setLayer(Layer l);
Layer layer();
void setSea(float height);   // the sea's height in the world, for Layer::Ice; from the next begin() on
// The sampler of the game's shadow map on a globe: the map covers the flat view only and ends in no shadow. Null: the own.
ID3D11SamplerState* shadowSampler();
struct LayerScope {
    explicit LayerScope(Layer l);
    ~LayerScope();
    Layer before;
};

}  // namespace globe
}  // namespace c5r
