#!/bin/bash
# Build and run the native topology checks. CvGlobeTopology.cpp is compiled as C++03, as the DLL needs.
#   tools/globe/check.sh [N ...] [-sK]    -sK: distance against BFS from K sampled sources instead of all pairs
set -e
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../../CvGameCoreDLL_Expansion2
out=${GLOBE_BUILD:-$HOME/.cache/vp-globe/check}
mkdir -p "$out"
# the DLL file includes the precompiled header first; compile a copy beside an empty stub of it
mkdir -p "$out/src"
cp "$src/CvGlobeTopology.cpp" "$src/CvGlobeTopology.h" "$src/CvGlobeNet.h" "$out/src/"
: > "$out/src/CvGameCoreDLLPCH.h"
clang++ -std=c++03 -O2 -Wall -Wextra -c "$out/src/CvGlobeTopology.cpp" -o "$out/topology.o"
clang++ -std=c++11 -O2 -Wall -c "$here/check_topology.cpp" -o "$out/check.o"
clang++ "$out/topology.o" "$out/check.o" -o "$out/check_topology"
exec "$out/check_topology" "$@"
