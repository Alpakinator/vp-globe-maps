// globe.h - globe maps. The game's world stays the flat net of CvGlobeNet.h: every renderer keeps drawing flat ground
// at flat places. This module knows where each flat place is on the sphere. The camera's own spot on the flat map is
// where the sphere touches it: there, bent and flat space agree (same axes, same units), so the scene's view and
// projection serve both, and only the positions are bent.
//
// The renderers ask it two things: may this box be skipped (instead of testing the flat frustum), and is this object on
// a cell of its own or on a copy beside a cut. The GPU's half is bend.h.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>

#include "../../../../../CvGameCoreDLL_Expansion2/CvGlobeNet.h"
#include "c5r/heightfield/heightfield.h"
#include <cstdint>
#include <vector>

namespace c5r {
namespace globe {

// The globe's size as the game announced it: N of GP(N,0), 0 on a flat map. Any thread.
void announce(int n, bool far = false);
int announced();
void flatter(double share);   // how much flatter the ground lies close up, 0 the true globe .. 1; from the next frame on
bool announcedFar();   // the camera may go out until the whole globe is in view

// The flat world's grid: plot rows of 64 samples with two rows of margin below the map.
struct Place {
    double sx = 1, sy = 0.866, ox = 0, oy = 0;
    void toLattice(double x, double y, double& q, double& r) const {
        const double Y = ((y + oy) / sy - 128.0) / 64.0;
        r = Y - GlobeNet::MARGIN;
        q = ((x + ox) / sx - 32.0) / 64.0 - Y * 0.5;
    }
    void toWorld(double q, double r, double& x, double& y) const {
        const double Y = r + GlobeNet::MARGIN;
        x = (64.0 * (q + Y * 0.5) + 32.0) * sx - ox;
        y = (64.0 * Y + 128.0) * sy - oy;
    }
};

// One frame's globe under one flat camera.
struct Frame {
    int n = 0;                       // 0: flat
    double radius = 0;               // of the ball the ground lies on: the globe's, or a larger one close up (globe_flat.h)
    double flat = 1;                 // an angle on the ball per one on the globe, from the middle of the view
    Place place;
    double tx = 0, ty = 0;           // the flat ground point at the middle of the view
    double q = 0, r = 0;             // the same as a lattice point
    GlobeNet::Vec east, north, up;   // the globe's axes there: x, y, z of the bent space
    float viewProj[16] = {0};        // the scene's flat ViewProj, D3DX row vectors
    double proj[16] = {0};           // (x, y, z) from the touching point -> clip
    double unproj[16] = {0};         // its inverse
    double planes[6][4] = {{0}};     // the frustum in the same space, unit normals pointing in
    double eye[3] = {0, 0, 0};       // the camera in the same space
    GlobeNet::Vec eyeDir;            // the direction of the camera from the middle of the ball
    double cosHorizon = -1;          // ground whose dot with eyeDir is below this is behind the globe
    double horizon = 0;              // the same as an angle
    double across = 0, along = 0;    // from flat units to boxHidden's squares
};

// Takes the view for the calls below. Called by the scene before anything is culled for a frame; a flat map, or a grid
// that is not the announced globe's, switches the module off.
bool beginFrame(const heightfield::HeightGrid& g, const float view[16], const float proj[16]);
void switchOff();
bool on();
const Frame& frame();
// the factor on the game's distance fog: none on a globe, where the ground's flat places say nothing of its distance
inline float hazeScale() { return on() ? 0.0f : 1.0f; }

// The bent place of a flat world position, in world coordinates.
void bend(double x, double y, double z, double out[3]);
// The globe's own point of one of the ball the ground lies on.
GlobeNet::Vec ofBall(const GlobeNet::Vec& p);
// True when nothing in the box of flat ground can be seen.
bool boxHidden(float x0, float x1, float y0, float y1, float z0, float z1);
// How many steps lattice place (q, r) of a globe of size n is from the drawn net, 0 inside it.
int stepsToNet(int n, int q, int r);
// True when none of the ground there runs on over a cut (Layer::Seam draws nothing of it).
bool offSeams(float x0, float x1, float y0, float y1);
// True when the nearest plot is a copy beside a cut (its object is drawn at the cell itself).
bool onCopy(float x, float y);
// False in the net's gaps, where a flat place lies on the globe again somewhere else.
bool inNet(double x, double y);
// One unit east and one north of a flat place, as ways on the globe there.
void steps(double x, double y, double east[3], double north[3]);
// The way from plot (x0, y0) to plot (x1, y1) in the flat world, walking on over a cut: what is drawn along it is in the
// right place on the globe. False when they are more than 16 steps apart (dx, dy unchanged).
bool wayTo(int x0, int y0, int x1, int y1, float& dx, float& dy);

// How the ground at a sample of the height field is turned against north: a flat direction (x, y) is
// (x c - y s, x s + y c) to the east and to the north. For what is lit before it is drawn: the pieces of the net then take
// the sun from the same side. False on a flat map (c = 1, s = 0).
bool groundTurn(const heightfield::HeightGrid& g, double sampleX, double sampleY, float& c, float& s);

// Where the flat place (x, y) comes to lie when the net is unfolded around the middle of the view (kShadow in
// globe_hlsl.h): the way there for its surroundings, a matrix for row vectors. False: it lies where it is.
bool unfold(double x, double y, float way[16]);
bool inverse(const double m[16], double out[16]);

// For what is modelled to face the flat map's one camera (the trees' cards): the turn that makes it face the camera from
// its place on the globe, counter-clockwise in the flat world, in radians. 0 on a flat map and where the camera looks.
float facing(double x, double y);

// The plots in view, sorted by the way their surroundings go when the net is unfolded: what has one matrix a draw (the sea)
// is drawn once a way. Made on the first call of a frame.
struct Ways {
    static constexpr uint8_t kHidden = 255;
    std::vector<uint8_t> of;         // by plot of the height field (y * width + x): its way, or kHidden
    std::vector<float> way;          // 16 floats each; the first one stays where it is
    float box[4] = {0};              // minX, minY, maxX, maxY of the unfolded ground in view
    bool any = false;
};
const Ways& ways();

}  // namespace globe
}  // namespace c5r
