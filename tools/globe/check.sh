#!/bin/bash
# Build and run the native topology checks. CvGlobeTopology.cpp is compiled as C++03, as the DLL needs.
#   tools/globe/check.sh [N ...] [-sK]    -sK: distance against BFS from K sampled sources instead of all pairs
set -e
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../../CvGameCoreDLL_Expansion2
out=${GLOBE_BUILD:-$HOME/.cache/vox-alpa/globe-check}
mkdir -p "$out"
clang++ -std=c++03 -O2 -Wall -Wextra -DGLOBE_STANDALONE -c "$src/CvGlobeTopology.cpp" -o "$out/topology.o"
clang++ -std=c++11 -O2 -Wall -DGLOBE_STANDALONE -c "$here/check_topology.cpp" -o "$out/check.o"
clang++ "$out/topology.o" "$out/check.o" -o "$out/check_topology"
exec "$out/check_topology" "$@"
