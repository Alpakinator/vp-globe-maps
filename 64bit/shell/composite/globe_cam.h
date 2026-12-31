// globe_cam.h - globe maps: the camera, the mouse and the flags on the sphere.
//
// The EXE's camera glides over a flat map. On a globe this module keeps the two sphere points the camera means - the
// one in the middle of the view and the one it glides to - and moves them the way the EXE moved its flat ones: a pan to
// the right goes east from there, a jump to a plot goes to that cell. Then it writes back the flat places of those
// sphere points, so the EXE (and everything that reads its camera) stands on the net where the globe is looked at.
// The mouse's ray is met with the sphere, and the places of flags and banners are bent before they are projected.
//
// It writes the camera object's position and goal (heap), the view matrix the EXE has just computed from them, and two
// import slots; no code.
#pragma once
#include <stdint.h>

#include "../common/globe_angle.h"
#include "../common/globe_known.h"

struct GlobeCamEnv
{
	uintptr_t gvs;                   // the EXE's view state (its camera checked by the caller)
	float* view0;                    // the EXE's view matrix of the camera
	const float* proj;
	const float* grid;               // sx, sy, height scale, ox, oy
	uint32_t samplesX, samplesY;
	int n;                           // the globe's size as the server announced it, 0 flat
	bool farView;                        // the camera may go out until the whole globe is in view
	GlobeAngles angles;              // how steeply the camera looks down, by zoom
	double slope;                    // a fixed angle in place of those (a setting for tests), 0 none
	volatile uint32_t* look;         // gets the angle and zoom of this frame (GlobeLook_Pack)
	const GlobeKnown* known;         // what the player knows of the globe: the middle of the view stays near it
	void (*log)(const char* fmt, ...);
	void (*projected)(const float* v, const float* out);   // hears of every place the EXE has projected, and where to
};

// The EXE has computed its views for a frame (its main thread), before anything uses them.
void GlobeCam_OnViews(const GlobeCamEnv& env);
// When the EXE has handed out what it made from its views (min, max: the ground box in there). It leaves out the pieces of
// borders and outlines outside that box; on the sphere they may stand in the middle of the picture, across a cut of the
// net. So the box it asks for them becomes the whole map. What was handed out, the minimap's frame for one, stays as it is.
void GlobeCam_AfterViews(const float min[3], const float max[3]);
void GlobeCam_SoundPlots(int32_t* least, int32_t* most, uint32_t views);
void GlobeCam_Ear(float* ear);
void GlobeCam_OpenSides(float* snap, uint32_t floats);
// The two import slots; once. False: the reason is logged and nothing is changed.
bool GlobeCam_Install(uintptr_t exeBase, void (*log)(const char* fmt, ...));
void GlobeCam_Uninstall();
// This frame's window for the ground overlay (globe_overlay.h), after GlobeCam_OnViews; n 0 when no globe is shown.
struct GlobeOverlayWindow;
void GlobeCam_OverlayWindow(GlobeOverlayWindow& w, double& perX, double& perY, double& flatX, double& flatY);
// The same frame's constants for what the EXE draws into the scene itself (globe_scene.h); false when no globe is shown.
struct GlobeSceneConstants;
bool GlobeCam_SceneConstants(GlobeSceneConstants& c);
bool GlobeCam_Invert(const double m[16], double out[16]);
// The game's matrix of its map of shadows, slanted so that they fall as they do on a flat map in the picture, however the
// net is turned under the middle of the view. For what casts and what is cast on alike. Flat maps: the matrix as it is.
void GlobeCam_SlantShadow(const float m[16], float out[16]);
// A place on the flat map (x, y, height) as this frame shows it on the sphere; the camera, the point in the middle of the
// view, and the camera's axis pointing back, all in the same frame. False when no globe is shown.
bool GlobeCam_Place(const float place[3], double out[3], double eye[3], double middle[3], double back[3]);
// Around the ground in view: least x, y, most x, y in the flat world. All around the map where the view reaches over its
// eastern edge or a pole. False when no globe is shown.
bool GlobeCam_SeenBox(float box[4]);
// A globe is being shown.
bool GlobeCam_On();
