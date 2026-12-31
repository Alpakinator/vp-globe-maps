// globe_scene.h - globe maps: what the EXE itself still draws into the scene (its particles, the models they carry), bent
// onto the sphere.
//
// The renderer draws the world on the globe, but the EXE's own effects stand in its flat world, which agrees with the
// globe only around the middle of the view. This module puts the renderer's bending stage (common/globe_hlsl.h) behind
// each of those draws: a geometry shader made for the outputs of the vertex shader that is bound. The shader's code is
// read from the EXE's own table of them; nothing of the EXE is changed.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <stdint.h>

// The space around the touching point: the constants of common/globe_hlsl.h in its order.
struct GlobeSceneConstants { float unproj[16], proj[16], latInt[4], lat[4], east[4], north[4], up[4], eyeDir[4], eyeAt[4], touch[4], seen[4], seen2[4]; };

// Once, while a globe's map loads: its programs are compiled on other threads (common/hlsl_ahead.h).
void GlobeScene_Ahead(ID3D11Device* dev, uintptr_t exeBase, void (*log)(const char* fmt, ...));

// The EXE's main thread, with the frame's views; null: no globe.
void GlobeScene_SetFrame(ID3D11Device* dev, uintptr_t exeBase, const GlobeSceneConstants* c, void (*log)(const char* fmt, ...));

// The composite's detours, every context. scene: the scene's picture is bound together with a depth; shadow: the map of
// shadows is, whose casters are laid out as the unfolded net (kShadow in common/globe_hlsl.h).
extern volatile LONG g_globeScene;          // a globe is shown: the contexts are followed
extern volatile LONG g_globeWorld;          // and this frame's world has its views: from there to the Present its draws are bent. A leader's room has none
// The EXE's models take the fog of war from a mask of the window around the view, past which it repeats; on a globe the
// ground beyond a cut is far outside of that window. whole: the mask of the whole map, with its OverlayProj, for the
// draws that have `window` bound. The main thread, before SetFrame; null: no such mask.
void GlobeScene_SetMask(ID3D11ShaderResourceView* window, ID3D11ShaderResourceView* whole, const float* proj);
void GlobeScene_OnOMSet(ID3D11DeviceContext* c, bool scene, bool shadow);
void GlobeScene_OnReset(ID3D11DeviceContext* c);
bool GlobeScene_Begin(ID3D11DeviceContext* c);   // before a draw; true: the stage is bound, call End after it
void GlobeScene_End(ID3D11DeviceContext* c);
struct GlobeSceneDraw
{
	ID3D11DeviceContext* c;
	explicit GlobeSceneDraw(ID3D11DeviceContext* x) : c(g_globeWorld && GlobeScene_Begin(x) ? x : nullptr) {}
	~GlobeSceneDraw() { if (c) GlobeScene_End(c); }
};
void GlobeScene_Shutdown();
