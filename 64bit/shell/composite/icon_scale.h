// icon_scale.h - globe maps: what stands over the map (flags, banners, resource icons, yields) grows smaller with its
// distance from the camera.
//
// The EXE draws all of it at one size. Every such thing hangs on an anchor with a place on the map; on a globe its size
// is the distance from the camera to the middle of the view over the distance from the camera to that place
// (Globe_IconScale in icon_scale.cpp). The anchors, and the few kinds of control that hand something to the renderer,
// get their draw functions wrapped: around the anchor's own point, places and sizes are scaled before the EXE sees them.
// Text is scaled in the vertex shader, which has a free constant for it. The pixel shaders of text, images and grids are
// replaced by ones that draw what is smaller than its own size smoothly, and all else as before. The mouse is scaled the other way while an
// anchor looks at it. A list that is pulled down is left at its full size.
//
// It writes entries of the EXE's tables of virtual functions (data), no code. They are found from a live anchor by what
// the functions are, not by addresses. If anything is not as expected, nothing is changed and one line is logged.
#pragma once
#include <d3d11.h>
#include <stdint.h>

// Once, while a globe's map loads: its programs are compiled on other threads (common/hlsl_ahead.h).
void IconScale_Ahead();

// Once a frame after GlobeCam_OnViews: whether icons are scaled (a globe is shown and the setting is on).
void IconScale_SetFrame(ID3D11Device* dev, uintptr_t exeBase, bool globe, bool scale, void (*log)(const char* fmt, ...));
// The EXE has projected the place of an anchor (v points into it) to the screen (out).
void IconScale_OnProject(const float* v, const float* out);
// The shaders to set in place of these (the EXE's text, images and grids).
ID3D11VertexShader* IconScale_Shader(ID3D11VertexShader* vs);
ID3D11PixelShader* IconScale_Shader(ID3D11PixelShader* ps);
void IconScale_Shutdown();
