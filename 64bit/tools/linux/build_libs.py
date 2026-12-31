#!/usr/bin/env python3
"""Build the x64 libraries VP64's programs link, on Linux.

VP64's own build makes them on Windows (tools/x64-dll: closedlib-stubs, cvgamedatabase, cvlocalization). This builds the
same sources with clang-cl/lld-link against the MSVC 14 STL and the Windows SDK 10 (linux_toolchain.py).

    python3 64bit/tools/linux/build_libs.py --deps DIR --out DIR [--jobs N]

  FireWorks.lib FLua.lib CvGameCoreDLLUtil.lib CvWorldBuilderMap.lib lua51.lib   static
  lua51_x64.dll/.lib            Lua 5.1.4 with VP64's x64 lua_number2int rounding patch
  CvGameDatabase_x64.dll/.lib   over SQLite 3.7.17
  CvLocalization_x64.dll/.lib
  zlib1_x64.dll                 zlib 1.2.3

The third-party archives (lua-5.1.4, sqlite-amalgamation-3071700, zlib-1.2.3) are checked against the hashes of
64bit/deps/third-party.lock and read from --deps, where they must also be extracted.
"""
import argparse
import hashlib
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
X64 = ROOT / "64bit/tools/x64-dll"
sys.path.insert(0, str(X64))
import linux_toolchain  # noqa: E402

CLANG, LLD = linux_toolchain.wrappers()
LIB = linux_toolchain.LLVM_BIN / "llvm-lib"
NM = shutil.which("llvm-nm") or linux_toolchain.LLVM_BIN / "llvm-nm"
CRT_LIBS = ["msvcrt.lib", "vcruntime.lib", "ucrt.lib"]
INCLUDE_DIRS = ["CvWorldBuilderMap/include", "CvGameCoreDLLUtil/include", "CvLocalization/include",
                "CvGameDatabase/include", "FirePlace/include", "FirePlace/include/FireWorks", "ThirdPartyLibs/Lua51/include"]
# As 64bit/tools/x64-dll/closedlib-stubs/build_stubs.py PREDEFS['release'].
PREDEFS = ["FXS_IS_DLL", "WIN32", "_WINDOWS", "_USRDLL", "EXTERNAL_PAUSING", "FINAL_RELEASE", "_CRT_SECURE_NO_WARNINGS",
           "_WINDLL", "VP_OUT_OF_PROCESS", "STRONG_ASSUMPTIONS", "NDEBUG", "VPRELEASE_ERRORMSG",
           "_HAS_AUTO_PTR_ETC=1", "_SILENCE_ALL_CXX17_DEPRECATION_WARNINGS", "_SILENCE_STDEXT_HASH_DEPRECATION_WARNINGS",
           "_SILENCE_TR1_NAMESPACE_DEPRECATION_WARNING"]
SUPPRESS = ["invalid-offsetof", "comment", "c++11-narrowing", "microsoft-include", "pragma-pack", "unused-function",
            "tautological-constant-out-of-range-compare", "enum-constexpr-conversion"]
SQLITE_DEFINES = ["SQLITE_THREADSAFE=1", "SQLITE_TEMP_STORE=2", "SQLITE_OMIT_TCL_VARIABLE", "SQLITE_OMIT_PROGRESS_CALLBACK",
                  "SQLITE_OMIT_DEPRECATED", "SQLITE_OMIT_AUTOINIT", "SQLITE_OMIT_AUTHORIZATION"]
STUB_GROUPS = ["FireWorks", "FLua", "CvGameCoreDLLUtil", "CvWorldBuilderMap", "lua51"]
LUA_EXCLUDE = {"lua.c", "luac.c", "print.c"}
LUAC_ANCHOR = "/* On a Pentium, resort to a trick */\n#if defined(LUA_NUMBER_DOUBLE)"
LUAC_PATCH = ("/* x64: round like the 32-bit game's x87 fistp (build_stubs.py LUAC_PATCH) */\n"
              "#if defined(_M_X64) && defined(LUA_NUMBER_DOUBLE)\n#include <emmintrin.h>\n"
              "#define lua_number2int(i,d)\t((i)=_mm_cvtsd_si32(_mm_set_sd(d)))\n"
              "#define lua_number2integer(i,n)\t((i)=(lua_Integer)_mm_cvtsd_si32(_mm_set_sd(n)))\n\n"
              "/* On a Pentium, resort to a trick */\n#elif defined(LUA_NUMBER_DOUBLE)")
LOCK = {"lua-5.1.4.tar.gz": "b038e225eaf2a5b57c9bcc35cd13aa8c6c8288ef493d52970c9545074098af3a",
        "sqlite-amalgamation-3071700.zip": "022ef41bd83a1333faf40dc8f1f8469205f4a18c30dc5e137889ba7ea924ef30",
        "zlib-1.2.3.tar.gz": "1795c7d067a43174113fdf03447532f373e1c6c57c08d61d9e4e9be5e244b05e"}

def sh(cmd, cwd=None):
    p = subprocess.run([str(c) for c in cmd], cwd=cwd, capture_output=True, text=True)
    return p.returncode, (p.stdout + p.stderr).strip()


def base(cxx=True):
    a = ["-m64", "-msse3", "/c", "/nologo", "/MD", "/GS", "/EHsc", "/fp:precise", "/Zc:wchar_t", "/Zc:threadSafeInit-",
         "/Z7", "/O2", "-fms-compatibility-version=19.43"]
    if cxx:
        a += ["/std:c++14"] + [f"/D{d}" for d in PREDEFS]
        a += [f"/I{ROOT / d}" for d in INCLUDE_DIRS] + [f"-Wno-{w}" for w in SUPPRESS]
    return a


def compile_all(jobs, n):
    """jobs: (args, source, obj). Stops at the first failure with its output."""
    def one(j):
        args, src, obj = j
        obj.parent.mkdir(parents=True, exist_ok=True)
        rc, out = sh([CLANG, *args, src, f"/Fo{obj}"])
        return src, rc, out
    with ThreadPoolExecutor(n) as ex:
        res = list(ex.map(one, jobs))
    bad = [(s, o) for s, rc, o in res if rc]
    for s, o in bad[:3]:
        print(f"FAILED {s}\n{o[:3000]}", file=sys.stderr)
    if bad:
        sys.exit(f"build_libs: {len(bad)} of {len(jobs)} compiles failed")
    return [j[2] for j in jobs]


def link_dll(out, name, objs, libs):
    dll = out / f"{name}.dll"
    cmd = [LLD, "/nologo", "/DLL", "/machine:x64", f"/out:{dll}", f"/implib:{dll.with_suffix('.lib')}",
           f"/pdb:{dll.with_suffix('.pdb')}", "/DEBUG", "/DYNAMICBASE", "/NXCOMPAT", "/OPT:REF", "/OPT:ICF",
           *objs, *libs, *CRT_LIBS, "kernel32.lib"]
    rc, text = sh(cmd)
    if rc:
        sys.exit(f"build_libs: linking {dll.name} failed\n{text[:3000]}")
    print(f"{dll.name}: {dll.stat().st_size:,} bytes")


def archive(out, name, objs):
    lib = out / f"{name}.lib"
    lib.unlink(missing_ok=True)
    rc, text = sh([LIB, "/nologo", f"/out:{lib}", *objs])
    if rc:
        sys.exit(f"build_libs: archiving {lib.name} failed\n{text}")
    print(f"{lib.name}: {len(objs)} objects")


def imp_pointers(objdir, objs):
    """__imp_ slots for the C++ symbols a static stub group defines (as build_stubs.py's write_imp_pointers): the closed-library headers
    declare their classes dllimport, and lld-link does not bind __imp_X to an X in a static library by itself."""
    names = set()
    for o in objs:
        rc, text = sh([NM, "-g", "--defined-only", o])
        if rc:
            sys.exit(f"build_libs: llvm-nm {o}: {text}")
        for line in text.splitlines():
            p = line.split()
            if len(p) == 3 and p[1] in "TDBR" and p[2].startswith("?") and not p[2].startswith("??_") \
                    and "std@@" not in p[2] and "type_info@@" not in p[2]:
                names.add(p[2])
    if not names:
        return None
    c = objdir / "_imp_pointers.c"
    lines = ["/* Generated by build_libs.py: __imp_ slots for the dllimport declarations. */"]
    for i, n in enumerate(sorted(names)):
        lines.append(f'extern char cv64_s{i} __asm__("{n}");')
        lines.append(f'__declspec(selectany) void* const cv64_i{i} __asm__("__imp_{n}") = &cv64_s{i};')
    c.write_text("\n".join(lines) + "\n")
    return c


def build_stock_lua(out, obj, lua_src, jobs):
    """Lua 5.1.4 as lua51_x64.dll, from a patched copy of luaconf.h."""
    lua = obj / "lua-src"
    shutil.copytree(lua_src, lua)
    conf = (lua / "luaconf.h").read_text(encoding="latin-1")
    if conf.count(LUAC_ANCHOR) != 1:
        sys.exit("build_libs: luaconf.h patch anchor not found exactly once")
    (lua / "luaconf.h").write_text(conf.replace(LUAC_ANCHOR, LUAC_PATCH), encoding="latin-1")
    lua_args = base(cxx=False) + ["/TC", "/DLUA_BUILD_AS_DLL", "/D_CRT_SECURE_NO_WARNINGS", f"/I{lua}"]
    lua_objs = compile_all([(lua_args, c, obj / "lua" / (c.stem + ".obj"))
                            for c in sorted(lua.glob("*.c")) if c.name not in LUA_EXCLUDE], jobs)
    link_dll(out, "lua51_x64", lua_objs, [])


def check_deps(deps):
    for name, want in LOCK.items():
        f = deps / name
        if not f.is_file() or hashlib.sha256(f.read_bytes()).hexdigest() != want:
            sys.exit(f"build_libs: {f} missing or not the locked file (sha256 {want})")
    lua, sq, zl = deps / "lua-5.1.4/src", deps / "sqlite-amalgamation-3071700", deps / "zlib-1.2.3"
    for d, what in ((lua, "tar xzf lua-5.1.4.tar.gz"), (sq, "unzip sqlite-amalgamation-3071700.zip"), (zl, "tar xzf zlib-1.2.3.tar.gz")):
        if not d.is_dir():
            sys.exit(f"build_libs: {d} missing: run `{what}` in {deps}")
    return lua, sq, zl


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--deps", type=Path, required=True)
    ap.add_argument("--jobs", type=int, default=2)
    a = ap.parse_args()
    out, deps = a.out.expanduser().resolve(), a.deps.expanduser().resolve()
    lua_src, sq, zl = check_deps(deps)
    obj = out / "obj"
    if obj.exists():
        shutil.rmtree(obj)
    obj.mkdir(parents=True)
    stubs = X64 / "closedlib-stubs"

    build_stock_lua(out, obj, lua_src, a.jobs)

    # zlib 1.2.3 as zlib1_x64.dll, exporting zlib's own win32/zlib.def.
    # The library without the example programs.
    zl_args = base(cxx=False) + ["/TC", "/DZLIB_DLL", "/D_CRT_SECURE_NO_WARNINGS", "/D_CRT_NONSTDC_NO_DEPRECATE", f"/I{zl}"]
    zl_objs = compile_all([(zl_args, c, obj / "zlib" / (c.stem + ".obj"))
                           for c in sorted(zl.glob("*.c")) if c.name not in ("example.c", "minigzip.c")], a.jobs)
    link_dll(out, "zlib1_x64", zl_objs, [f"/DEF:{zl / 'win32/zlib.def'}"])

    # Stub groups: each group's .cpp plus common/, archived, with their __imp_ slots.
    common = sorted((stubs / "common").glob("*.cpp"))
    stub_args = base() + [f"/I{stubs / 'common'}"]
    for g in STUB_GROUPS:
        srcs = sorted((stubs / g).glob("*.cpp")) + common
        objs = compile_all([(stub_args, s, obj / g / (s.stem + ".obj")) for s in srcs], a.jobs)
        c = imp_pointers(obj / g, objs)
        if c:
            objs += compile_all([(base(cxx=False) + ["/TC"], c, c.with_suffix(".obj"))], 1)
        archive(out, g, objs)

    # CvGameDatabase over SQLite 3.7.17.
    sq_args = base(cxx=False) + ["/TC"] + [f"/D{d}" for d in SQLITE_DEFINES] + ["-w"]
    db_args = base() + ["/DCvGameDatabaseAPI=__declspec(dllexport)", f"/I{sq}"]
    db_srcs = sorted((X64 / "cvgamedatabase/src").glob("*.cpp"))
    db_objs = compile_all([(sq_args, sq / "sqlite3.c", obj / "db/sqlite3.obj")]
                          + [(db_args, s, obj / "db" / (s.stem + ".obj")) for s in db_srcs], a.jobs)
    link_dll(out, "CvGameDatabase_x64", db_objs, [out / "lua51_x64.lib"])

    # CvLocalization.
    loc = X64 / "cvlocalization/src"
    loc_args = base() + ["/DCvLocalizationAPI=__declspec(dllexport)", f"/I{loc}"]
    loc_objs = compile_all([(loc_args, s, obj / "loc" / (s.stem + ".obj")) for s in sorted(loc.glob("*.cpp"))], a.jobs)
    link_dll(out, "CvLocalization_x64", loc_objs, [out / "CvGameDatabase_x64.lib"])
    print(f"build_libs: OK {out}")


if __name__ == "__main__":
    main()
