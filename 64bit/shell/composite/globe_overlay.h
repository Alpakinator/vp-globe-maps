// globe_overlay.h - globe maps: the game's ground overlay (borders, highlights, the selection ring) on the sphere.
//
// The EXE draws it top-down into its Terrain Overlay target, through a window of the flat map around the camera. On a
// globe the ground in view comes from several places of that map, so this module puts one more stage behind those draws:
// a geometry shader that lays each corner on the sphere and looks at it with the scene's camera, a little wider. The target
// then holds the ground in view, whole over the net's edges and about as fine as the screen, and the renderer lays it back
// on the ground. The hex grid's mesh covers only the EXE's flat window, so its draw is repeated, moved by whole cells, for
// every other part of the map in view.
//
// Nothing of the EXE is changed; draws are recorded on its own (deferred) contexts with one more shader bound.
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <stdint.h>

// The window of a frame. (q, r): the cell of GP(n,0) nearest the middle of the view. proj: the bent space at the touching
// point (axes east, north, up; x, y, height) -> the picture's clip space. sphere: a point of the unit sphere, 1 -> the same.
// eye: the sphere point under the camera, w the horizon's cosine. up[3]: an angle on the ball the ground lies on per one on
// the globe (common/globe_flat.h); proj, sphere and eye are the ball's.
struct GlobeOverlayWindow { int n, q, r; float proj[16], sphere[16], east[3], north[3], up[4], eye[4]; };

// Once, while a globe's map loads: its programs are compiled on other threads (common/hlsl_ahead.h).
void GlobeOverlay_Ahead();

// The EXE's main thread, with the frame's views: the window for the overlay that is drawn next. n 0: flat, all off.
void GlobeOverlay_SetFrame(ID3D11Device* dev, const GlobeOverlayWindow& w, double latticePerX, double latticePerY,
                           double originQx, double originRy, void (*log)(const char* fmt, ...));

// The composite's detours, every context.
void GlobeOverlay_OnOMSet(ID3D11DeviceContext* c, UINT n, ID3D11RenderTargetView* const* rtvs);
typedef void (STDMETHODCALLTYPE* PFN_GoDrawII)(ID3D11DeviceContext*, UINT, UINT, UINT, INT, UINT);
// True: the draw was the overlay's and is dealt with.
bool GlobeOverlay_Draw(PFN_GoDrawII tr, ID3D11DeviceContext* c, UINT indices, UINT instances, UINT start, INT base, UINT first);

// At the Present: the window of the overlay just drawn; false when it is the EXE's own flat one.
bool GlobeOverlay_Current(GlobeOverlayWindow& w);
void GlobeOverlay_Shutdown();
