// globe_overlay.h - globe maps: the game's ground overlay (borders, highlights, the selection ring) on the sphere.
//
// The EXE draws it top-down into its Terrain Overlay target, through a window of the flat map around the camera. On a
// globe the ground in view comes from several places of that map, so this module puts one more stage behind those draws:
// a geometry shader that lays each corner on the sphere and looks at it from above a cell beside the middle of the view.
// The target then holds a picture of the ground in view, whole over the net's edges, and the renderer lays it back on
// the ground. The hex grid is left out of it: the renderer draws it itself, all around the globe.
//
// Nothing of the EXE is changed; draws are recorded on its own (deferred) contexts with one more shader bound.
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <stdint.h>

// The window of a frame: the picture's middle is the sphere point of lattice cell (q, r) of GP(n,0), its axes east and
// north there, in world units; NDC = (x * sx + tx, y * sy + ty).
struct GlobeOverlayWindow { int n, q, r; double sx, sy, tx, ty; };

// The EXE's main thread, with the frame's views: the window for the overlay that is drawn next. n 0: flat, all off.
void GlobeOverlay_SetFrame(ID3D11Device* dev, const GlobeOverlayWindow& w, double latticePerX, double latticePerY,
                           double originQx, double originRy, void (*log)(const char* fmt, ...));

// The composite's detours, every context.
void GlobeOverlay_OnOMSet(ID3D11DeviceContext* c, UINT n, ID3D11RenderTargetView* const* rtvs);
typedef void (STDMETHODCALLTYPE* PFN_GoDrawII)(ID3D11DeviceContext*, UINT, UINT, UINT, INT, UINT);
// True: the draw was the overlay's and is dealt with.
bool GlobeOverlay_Draw(PFN_GoDrawII tr, ID3D11DeviceContext* c, UINT indices, UINT instances, UINT start, INT base, UINT first);

// At the Present: the window of the overlay just drawn; false when it is the EXE's own flat one. grid: the grid is on.
bool GlobeOverlay_Current(GlobeOverlayWindow& w, bool& grid);
void GlobeOverlay_Shutdown();
