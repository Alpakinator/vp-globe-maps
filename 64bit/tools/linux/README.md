# Building VP64's programs on Linux

`vp64_parts.sh SRC OUT` builds `VP64Server.exe`, the 32-bit proxy `CvGameCore_Expansion2.dll`, `vp64helper.exe` and
`shell_composite.dll` from this source tree into `OUT/parts`. The 64-bit game DLL is not built here: the Vox Populi
Launcher builds it.

You supply:

- `C5_EXE_TABLES`: the folder with the EXE address tables, made by `64bit/tools/exebuild/gen_table.py` from your own
  copies of the game's EXE of Steam builds 4390913 and 26577625. The second one needs hand answers (`hand-review.tsv`)
  for the symbols the matcher cannot carry. They are not part of this source, as `64bit/BUILDING.md` says.
- `VP_LLVM_BIN`: the `bin` folder of LLVM 19.1.7 (`clang-cl`, `lld-link`, `llvm-lib`, `llvm-rc`).
- `VP_XWIN`: the MSVC 14.43 and Windows SDK 10.0.26100 files as `xwin` unpacks them, winsysroot layout, x86 and x86_64.
- The Vox Populi Launcher's toolchain folder (`~/.local/share/civ5vp-installer/toolchain-cache/winsdk-7.0`): the VC9
  files for the 32-bit proxy. The launcher downloads it when it builds a DLL.
- `VP64_THIRD_PARTY`: a folder with the archives of `64bit/deps/third-party.lock` (Lua 5.1.4, SQLite 3.7.17,
  zlib 1.2.3), also extracted there.
- `VP_WINE_PYTHON`: the `python.exe` of a Windows Python. Wine runs it to compile the shaders.
- `VP64_RELEASE_PACK`: the unpacked pack of the VP64 release this source is based on.
- `llvm-nm` and `llvm-readobj` in `/usr/bin`, `wine`, and optionally `ccache`.

The changes to VP64's own build scripts are marked `LINUX`. A Windows build is unchanged.
