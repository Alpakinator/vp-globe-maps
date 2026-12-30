// globe_highlight.h - very wide maps: the EXE's tile highlights are cleared for the map's own plots only.
//
// The EXE keeps one entry a plot for its highlights, in a fixed block of 32,768. Three of its event listeners go through all
// of them and count width x width instead of width x height: from 182 plots across on (flat maps too) they write past the
// block, into the EXE's message queue, and the game stops or ends at the next message. While such an event is handed out
// on such a map the listeners see a width of 0, and what they were to do is done here for width x height entries.
// Three entries of the EXE's table of event handlers (.data) are written; no code.
#pragma once
#include <stdint.h>

// Finds the listeners by their bytes and the table entries by the code that registers them; what is not recognised is logged
// and left alone.
void GlobeHighlight_Install(uintptr_t base, void (*log)(const char* fmt, ...));
