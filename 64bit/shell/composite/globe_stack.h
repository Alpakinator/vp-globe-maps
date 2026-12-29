// globe_stack.h - very wide maps: room for the EXE's own step that lays out the map when a game is loaded.
//
// That step keeps 48 bytes a plot on the main thread's stack, which the EXE file limits to 1 MB: at about 21,800 plots
// it overflows and the game is gone. On a wide map the step runs on a larger stack of its own (a fiber of the same
// thread) and returns to the usual one. One entry of a function table (.rdata) is written; no code.
#pragma once
#include <stdint.h>

// base: the EXE image; period: the map's width in world units, read when the step runs. Finds the step by its first bytes and
// the one table entry that names it; without exactly one of each it logs that and leaves everything alone.
void GlobeStack_Install(uintptr_t base, const volatile float* period, void (*log)(const char* fmt, ...));
