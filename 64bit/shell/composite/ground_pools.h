// ground_pools.h - gives back the graphics memory of the EXE's own ground pictures while a globe is played.
//
// At its start the EXE makes 6,144 ground pictures of 256 x 256 (BC1) and 336 of 256 and 512 (RGBA8), and with every map
// the pages of its heights: up to 590 MB on a Huge map. On a globe VP64's server draws the ground and nothing reads them.
// While a globe is played every picture of such a pool is the pool's first one: the EXE's tables keep valid objects of the
// right kind, each with its own reference, so whatever the EXE still does with them stays harmless. When a flat map is
// announced the pictures are made anew, so it finds its pools as the EXE made them.
#pragma once
#include <d3d11.h>
#include <stdint.h>

// Render thread, every Present. base: the EXE image, validated; globe: a globe is announced, its map may still be loading; log: the shell's.
void GroundPools_OnPresent(ID3D11Device* dev, uintptr_t base, bool globe, void (*log)(const char* fmt, ...));
