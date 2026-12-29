#!/bin/bash
# Native checks of CvFractal, no game needed:
#   check.sh same [BASE]   flat maps: every height, threshold and random draw is what the commit BASE gives (default the
#                          import of Vox Populi, base-0.1b10)
#   check.sh globe         the patterns on a globe against the flat ones: spread of heights, coast, land at the poles
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../../.." && pwd); src=$root/CvGameCoreDLL_Expansion2
out=${GLOBE_BUILD:-$HOME/.cache/vp-globe/fractal}; mkdir -p "$out"
build() { # NAME, fractal sources in $out/NAME
	local d=$out/$1
	cp "$here/stub.h" "$d/"
	for h in CvGameCoreDLLPCH CvRandom CvGameCoreUtils CvMap LintFree; do echo '#include "stub.h"' > "$d/$h.h"; done
	cp "$src/CvGlobeTopology.cpp" "$src/CvGlobeTopology.h" "$src/CvGlobeNet.h" "$d/"
	clang++ -std=c++03 -O2 -w -I"$d" -c "$d/CvFractal.cpp" -o "$d/fractal.o" & local a=$!
	clang++ -std=c++03 -O2 -w -I"$d" -c "$d/CvGlobeTopology.cpp" -o "$d/topology.o" & local b=$!
	clang++ -std=c++11 -O2 -Wall -I"$d" -c "$here/check_fractal.cpp" -o "$d/check.o"
	wait $a; wait $b
	clang++ "$d/fractal.o" "$d/topology.o" "$d/check.o" -o "$d/check"
}
mkdir -p "$out/new"; cp "$src/CvFractal.cpp" "$src/CvFractal.h" "$src/CvGlobeNoise.h" "$out/new/"; build new
if [ "$1" = same ]; then
	mkdir -p "$out/old"
	for f in CvFractal.cpp CvFractal.h; do git -C "$root" show "${2:-base-0.1b10}:CvGameCoreDLL_Expansion2/$f" > "$out/old/$f"; done
	build old
	"$out/old/check" same > "$out/old.txt"; "$out/new/check" same > "$out/new.txt"
	cmp "$out/old.txt" "$out/new.txt" && echo "flat maps are the same: $(wc -l < "$out/new.txt") lines, $(tail -1 "$out/new.txt")"
else
	"$out/new/check" globe
fi
