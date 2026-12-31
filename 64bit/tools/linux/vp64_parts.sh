#!/bin/bash
# VP64's own programs, built on Linux from any VP64 source tree.
#   vp64_parts.sh SRC OUT [server] [proxy] [shell] [libs]      (default: all; libs is made once and then kept)
# SRC is the top of the tree (the folder that holds 64bit/ and CvGameCoreDLL_Expansion2/), with this tooling in it.
# Result: OUT/parts/{VP64Server.exe, CvGameCore_Expansion2.dll (the 32-bit proxy), vp64helper.exe, shell_composite.*}
# Environment, see README.md beside this file: C5_EXE_TABLES, VP_LLVM_BIN, VP_XWIN, VP_WINE_PYTHON, VP64_THIRD_PARTY,
# VP64_RELEASE_PACK (a release's pack folder: its x64 game DLL stands in for the one build_server.py copies along), VP_JOBS.
set -euo pipefail
S=$(realpath "$1"); mkdir -p "$2"; O=$(realpath "$2"); shift 2
steps=${*:-libs shell server proxy}
export CCACHE_DIR=${CCACHE_DIR:-$O/ccache} CCACHE_SLOPPINESS=pch_defines,time_macros
export VP64_TOOLS=${VP64_TOOLS:-$O/tools} VP_WINEPREFIX=${VP_WINEPREFIX:-$O/wineprefix} VP_JOBS=${VP_JOBS:-6}
: "${C5_EXE_TABLES:?}" "${VP64_RELEASE_PACK:?}"
DEPS=${VP64_THIRD_PARTY:?the folder with the lua, sqlite and zlib archives, extracted}
mkdir -p "$O/logs" "$O/parts"
commit=$(git -C "$S" rev-parse HEAD 2>/dev/null || echo unknown)
step() { local n=$1; shift; "$@" > "$O/logs/$n.log" 2>&1 || { echo "$n FAILED (see $O/logs/$n.log)"; tail -n 25 "$O/logs/$n.log"; exit 1; }; echo "$n OK"; }

libs() {
  step libs python3 "$S/64bit/tools/linux/build_libs.py" --jobs "$VP_JOBS" --deps "$DEPS" --out "$O/libs"
}
deps() {
  [ -f "$O/libs/CvLocalization_x64.lib" ] || libs
  mkdir -p "$O/deps/stubs" "$O/deps/dll"
  cp -f "$O"/libs/*.lib "$O"/libs/*.dll "$O"/libs/*.pdb "$O/deps/stubs/"
  cp -f "$VP64_RELEASE_PACK/VP64/CvGameCore_Expansion2_x64.dll" "$O/deps/dll/CvGameCore_Expansion2.dll"
  printf '{"config":"release","render_events":"absent","steps":[%s]}' \
    "$(for s in stubs lua cvgamedatabase cvlocalization dll; do printf '{"step":"%s","rc":0},' $s; done | sed 's/,$//')" > "$O/deps/build_all.json"
}
for s in $steps; do case $s in
  libs) libs ;;
  shell) step shell python3 "$S/64bit/shell/build_linux.py" --out "$O/shell" --jobs "$VP_JOBS"
    cp -f "$O"/shell/bin/shell_composite.{dll,ini} "$O/parts/" ;;
  server) deps
    step server python3 "$S/64bit/server/build_server.py" --src "$S" --unlocked --out "$O/server" --config release --deps "$O/deps" \
      --repo-commit "$commit" --offline --zlib-tarball "$DEPS/zlib-1.2.3.tar.gz" --jobs "$VP_JOBS" --no-proxy
    cp -f "$O/server/bin/VP64Server.exe" "$O/parts/" ;;
  proxy) # its generated half is the server's, so both sides share one schema
    [ -d "$O/server/gen" ] || { echo "proxy: build the server first"; exit 2; }
    step proxy python3 "$S/64bit/proxy/build_proxy.py" --out "$O/proxy" --src "$S" --gen "$O/server/gen" --config release \
      --unlocked --no-purity-test --repo-commit "$commit" --jobs "$VP_JOBS"
    cp -f "$O"/proxy/bin/{CvGameCore_Expansion2.dll,vp64helper.exe} "$O/parts/" ;;
  *) echo "unknown step $s"; exit 2 ;;
esac; done
# The proxy refuses a compositor it was not paired with: write the pairing whenever both are here.
if [ -f "$O/parts/shell_composite.dll" ] && [ -f "$O/parts/CvGameCore_Expansion2.dll" ]; then
  step pair python3 "$S/64bit/proxy/tools/shell_manifest.py" write --proxy "$O/parts/CvGameCore_Expansion2.dll" --composite "$O/parts/shell_composite.dll"
fi
ls -l "$O/parts"
