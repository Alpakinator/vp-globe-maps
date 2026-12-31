// c5r/minimap/panel.h - the minimap panel of a globe: a small globe seen from above the place the camera looks at, or the
// whole world as one oval map (the Equal Earth projection). Both are made from one picture of the flat net, drawn by
// c5r::minimap as it draws a flat map, carried onto the six sides of a cube once per change of the world. Turning the
// globe then only reads the cube.
// Until the whole globe may be seen, both show a map of what the player knows instead: no edge of the planet, no space, and
// nothing that tells how much is missing.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <vector>

#include "../../../../../CvGameCoreDLL_Expansion2/CvGlobeNet.h"
#include "c5r/minimap/minimap.h"

namespace c5r { namespace minimap {

enum class Look { Flat = 0, Globe = 1, World = 2 };

struct Axes { GlobeNet::Vec east, north, up; };   // up: the sphere point in the middle of the picture
Axes axesAt(double lon, double lat);              // north up
Axes blend(const Axes& a, const Axes& b, double t);

// What is asked of a picture: how the globe is turned and what is marked on it.
// The map of the known part: the sphere laid flat around axes.up, equal in area, as a flat map around that place would be.
struct Excerpt {
    double x = 0, y = 0;                          // the middle of the picture, in radii of the globe
    double scale = 0;                             // pixels for a radius
};

struct GlobeView {
    Look look = Look::Globe;
    int width = 0, height = 0;
    Axes axes;                                    // Globe: the way it is turned
    double lon = 0;                               // World: the longitude in the middle
    // 0: only the known part is shown, as `part` says. 1: the whole globe. Between: the known part opens up into it.
    double open = 1;
    Excerpt part;
    bool still = true;                            // the excerpt moves no more: it is worth a finer picture
    std::vector<GlobeNet::Vec> outline;           // what the camera sees: a closed line on the sphere, empty: none
};

// The plot (storage grid) under a pixel; false beside the globe.
bool pickPlot(int n, const GlobeView& v, double x, double y, int& plotX, int& plotY);
// The excerpt that holds the known cells, with some room around them, in a panel of this size. a: the way the map is turned.
Excerpt excerptOf(int n, const std::vector<GlobeNet::Vec>& cells, const Axes& a, int width, int height);
// The widest there is, around a.up: for one who knows so much that a map of all of it would show the shape of the world.
Excerpt widestExcerpt(int width, int height);
// The way from the excerpt to the whole globe: t 0 to 1.
Excerpt opening(const Excerpt& from, double t, Look look, int width, int height);
// How far the world map turns for a pixel of dragging, at the equator.
double worldTurnPerPixel(int width, int height);
// The sphere's radius in pixels in a globe panel.
double globeRadius(int width, int height);
// The lattice point under a point of the sphere, as GlobeNet::fromSphere finds it, in a few steps.
void latticeOf(int n, const GlobeNet::Vec& p, double& q, double& r);

class GlobePanel {
public:
    Status init(const Textures& tex);
    // in: the flat map's inputs (the panel's size and the camera frame in them are not used)
    Status update(const Inputs& in, int n, const GlobeView& v, bool* changed);
    void invalidate() { net_.invalidate(); haveNet_ = drawn_ = false; }
    void redraw() { drawn_ = false; }          // the next update() makes a picture in any case
    void takePicture(std::vector<uint8_t>& to) { to.swap(out_); }   // the newest picture, once; draw() fills out_ anew
    const std::vector<uint8_t>& rgba() const { return out_; }
    int width() const { return w_; }
    int height() const { return h_; }

private:
    void buildCube(int n);      // where each texel of the cube lies on the net
    void fillCube();
    // the cube's picture at a place; bytes: of a texel, 4 in cube_, 3 in fogCube_
    static void look(const std::vector<uint8_t>& cube, int bytes, const GlobeNet::Vec& p, float out[3]);
    void draw(const Inputs& in, const GlobeView& v);
    void drawPart(const Inputs& in, const GlobeView& v);
    void drawMarks(const Inputs& in, const GlobeView& v, bool part);
    void onNet(const GlobeNet::Vec& p, const float fog[3], float out[3]) const;
    void parchment(double u, double v, float out[3]) const;
    struct Place { float x, y; };
    bool sameNet(const Inputs& in, int n) const;   // the net's picture was made from these plots, colours and meshes
    Minimap net_;
    Inputs netIn_;                    // what the net was drawn from: the plots beside it stand for the cells across the cut
    std::vector<Plot> netPlots_;      // the plots as they were given
    bool haveNet_ = false;
    bool cubeOld_ = true;             // the cube does not show the net's picture yet
    Texture fog_;
    int n_ = 0;
    float ox_ = 0, oy_ = 0, scaleX_ = 1, scaleY_ = 1, x0_ = 0, y1_ = 0;
    std::vector<Place> place_;
    std::vector<uint8_t> fogCube_, cube_;
    struct Spot { float z, x, y; };               // a sample of the world map at longitude 0; z 2: beside the map
    std::vector<Spot> world_;
    int worldW_ = 0, worldH_ = 0;
    std::vector<uint8_t> out_;
    std::vector<uint8_t> marks_;
    std::vector<uint8_t> partGround_;             // the known part without its marks, as `partView_` shows it
    GlobeView partView_;
    GlobeView last_;
    bool drawn_ = false;
    int w_ = 0, h_ = 0;
};

}}  // namespace c5r::minimap
