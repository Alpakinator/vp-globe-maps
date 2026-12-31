"""Linux cross build of render/'s two static libraries, without CMake (2026-11-27).

    python3 render/build_linux.py --build-dir DIR [--jobs N]

What `render/build.py --target c5render` gives on Windows, as render/CMakeLists.txt and src/*/CMakeLists.txt define it:
  DIR/c5render.lib            src/common/status.cpp, every src/<module>/*.cpp of a module with a CMakeLists.txt, and
                              src/extras/units/*.cpp; /W4 /WX -Wno-unused-parameter; WIN32_LEAN_AND_MEAN NOMINMAX UNICODE
                              _UNICODE _CRT_SECURE_NO_WARNINGS; include/, ../exebuild/include, the generated
                              vp_exe_tables.gen.h folder, src/extras, ../shell/common, ../models/include
  DIR/src/units/c5r_models.lib  ../models/src/*.cpp with models' own flags
CMake's Release flags for clang-cl (/O2 /Ob2 /DNDEBUG, /DWIN32 /D_WINDOWS /EHsc /GR), C++14, /MD. The toolchain is
tools/x64-dll/linux_toolchain.py's (clang-cl and lld-link wrappers with /winsysroot of the xwin MSVC 14 tree).
The EXE address header: tools/exebuild/emit_header.py into DIR/gen-exebuild first (the setting exe_tables), as build.py.
"""
import argparse
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent
sys.path.insert(0, str(REPO / 'tools' / 'x64-dll'))
import linux_toolchain  # noqa: E402

BASE = ['-m64', '/c', '/nologo', '/MD', '/std:c++14', '/DWIN32', '/D_WINDOWS', '/EHsc', '/GR', '/O2', '/Ob2', '/DNDEBUG',
        '/Z7', '-fdiagnostics-absolute-paths']
DEFS = ['WIN32_LEAN_AND_MEAN', 'NOMINMAX', 'UNICODE', '_UNICODE', '_CRT_SECURE_NO_WARNINGS']
WARN = ['/W4', '/WX', '-Wno-unused-parameter']


def c5render_sources():
    srcs = [HERE / 'src' / 'common' / 'status.cpp']
    for mod in sorted(p for p in (HERE / 'src').iterdir() if p.is_dir()):
        if (mod / 'CMakeLists.txt').is_file():
            srcs += sorted(mod.glob('*.cpp'))
    srcs += sorted((HERE / 'src' / 'extras' / 'units').glob('*.cpp'))
    seen, out = set(), []
    for s in srcs:
        if s not in seen:
            seen.add(s)
            out.append(s)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--build-dir', type=Path, required=True)
    ap.add_argument('--jobs', type=int, default=2)
    a = ap.parse_args()
    out = a.build_dir.resolve()
    out.mkdir(parents=True, exist_ok=True)
    gen = out / 'gen-exebuild'
    cp = subprocess.run([sys.executable, '-I', str(REPO / 'tools' / 'exebuild' / 'emit_header.py'), '--out', str(gen)],
                        capture_output=True, text=True)
    if cp.returncode != 0:
        sys.exit(f'build_linux: FAILED: the EXE address header: {(cp.stdout + cp.stderr).strip()}')
    clang, _lld = linux_toolchain.wrappers()
    llvm_lib = linux_toolchain.LLVM_BIN / 'llvm-lib'
    env = linux_toolchain.env()
    inc = [HERE / 'include', REPO / 'exebuild' / 'include', gen, HERE / 'src' / 'extras', REPO / 'shell' / 'common',
           REPO / 'models' / 'include']
    r_args = BASE + WARN + [f'/D{d}' for d in DEFS] + [f'/I{p}' for p in inc]
    m_args = BASE + WARN + [f'/D{d}' for d in DEFS] + [f'/I{REPO / "models" / "include"}']
    jobs = [(r_args, s, out / 'obj' / 'c5render' / (s.parent.name + '__' + s.stem + '.obj')) for s in c5render_sources()]
    jobs += [(m_args, s, out / 'obj' / 'c5r_models' / (s.stem + '.obj')) for s in sorted((REPO / 'models' / 'src').glob('*.cpp'))]

    # deps/sqlite/c5sqlite.cmake: SQLite as published with warnings off, and its binder, inside c5r_models
    sq = [f'/D{d}' for d in ('SQLITE_THREADSAFE=1', 'SQLITE_OMIT_LOAD_EXTENSION=1')]
    if (REPO / 'deps' / 'sqlite' / 'sqlite3.c').is_file():
        jobs += [(BASE + ['/W0', '/TC'] + sq, REPO / 'deps' / 'sqlite' / 'sqlite3.c', out / 'obj' / 'c5r_models' / 'sqlite3.obj'),
                 (BASE + WARN + sq, REPO / 'server' / 'src' / 'common' / 'sqlite_api.cpp', out / 'obj' / 'c5r_models' / 'sqlite_api.obj')]

    def one(j):
        args, src, obj = j
        obj.parent.mkdir(parents=True, exist_ok=True)
        p = subprocess.run([str(clang), *args, str(src), f'/Fo{obj}'], capture_output=True, text=True, env=env)
        return src, p.returncode, (p.stdout + p.stderr).strip()
    with ThreadPoolExecutor(a.jobs) as ex:
        res = list(ex.map(one, jobs))
    bad = [(s, t) for s, rc, t in res if rc]
    for s, t in bad[:5]:
        print(f'FAILED {s}\n{t[:4000]}', file=sys.stderr)
    if bad:
        sys.exit(f'build_linux: FAILED: {len(bad)} of {len(jobs)} compiles')
    for name, sub, objs in (('c5render', '', [j[2] for j in jobs if j[2].parent.name == 'c5render']),
                            ('c5r_models', 'src/units', [j[2] for j in jobs if j[2].parent.name == 'c5r_models'])):
        lib = out / sub / f'{name}.lib'
        lib.parent.mkdir(parents=True, exist_ok=True)
        lib.unlink(missing_ok=True)
        p = subprocess.run([str(llvm_lib), '/nologo', f'/out:{lib}', *map(str, objs)], capture_output=True, text=True)
        if p.returncode:
            sys.exit(f'build_linux: FAILED: llvm-lib {name}: {p.stdout}{p.stderr}')
        print(f'{lib}: {len(objs)} objects')
    print(f'build_linux: OK {out}')


if __name__ == '__main__':
    main()
