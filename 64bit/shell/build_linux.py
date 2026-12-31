"""Linux cross build of the shipped shell pieces (2026-11-27): shell\\build.cmd's steps 0a, 1, 3, 4 and 5 for
the release set only (shell_composite.dll and its .ini). Test programs (shell_server.exe, test_host.exe, the tap hosts)
are left out.

    python3 shell/build_linux.py --out DIR [--jobs N]

  0a  tools/exebuild/emit_header.py into DIR/gen (the local EXE tables: setting exe_tables / C5_EXE_TABLES)
  1   the shaders, as build.cmd's fxc lines, through shell/tools/hlslc_wine.py: D3DCompile of d3dcompiler_47 in a
      Windows Python under Wine (VP_WINE_PYTHON, a python.exe of the Windows build; VP_WINEPREFIX). Under Wine that compiler is
      vkd3d-shader, not Microsoft's fxc: the bytecode differs from a Windows build's
  3   MinHook (x86, /MT, static) from third_party/minhook
  4   shell_composite.dll (x86, /MT, /SAFESEH) with clang-cl -m32 in place of cl, against the xwin MSVC 14 x86 tree
      (tools/x64-dll/linux_toolchain.py's /winsysroot wrappers)
  5   DIR/bin/shell_composite.ini, copied once
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent
sys.path.insert(0, str(REPO / 'tools' / 'x64-dll'))
import linux_toolchain  # noqa: E402

SHADERS = [('vs_4_0', 'VSFullscreen'), ('ps_4_0', 'PSComposite'), ('ps_4_0', 'PSCompositeDepth'), ('ps_4_0', 'PSServer'),
           ('vs_4_0', 'VSHostUi'), ('ps_4_0', 'PSHostUi'), ('vs_4_0', 'VSGrid'), ('ps_4_0', 'PSGrid')]
SHADERS_F = [('vs_4_0', 'VS', 'FowRsVS', 'composite/fow_models_resample.hlsl'),
             ('ps_4_0', 'PS', 'FowRsPS', 'composite/fow_models_resample.hlsl')]


def composite_sources():
    """The files build.cmd compiles into shell_composite.dll, read from it, so that a file added there is built here."""
    for line in (HERE / 'build.cmd').read_text(encoding='utf-8', errors='replace').splitlines():
        if 'composite\\shell_composite.cpp"' in line:
            return [s.replace('\\', '/') for s in re.findall(r'"%ROOT%((?:composite|frame)\\[^"]+\.(?:cpp|c))"', line)]
    sys.exit('build_linux: FAILED: build.cmd names no composite\\shell_composite.cpp')


MINHOOK = ['src/buffer.c', 'src/hook.c', 'src/trampoline.c', 'src/hde/hde32.c']
WINE_PYTHON = Path(os.environ.get('VP_WINE_PYTHON', ''))
WINEPREFIX = os.environ.get('VP_WINEPREFIX', str(Path.home() / '.cache/vp64-linux/wineprefix'))  # own prefix, own wineserver: never a game's


def wpath(p):
    return 'Z:' + str(Path(p).resolve()).replace('/', '\\')


def fail(msg):
    print(f'build_linux: FAILED: {msg}', flush=True)
    sys.exit(1)


def run(cmd, env=None, cwd=None):
    p = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, errors='replace', env=env, cwd=cwd)
    return p.returncode, (p.stdout + p.stderr).strip()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--out', type=Path, required=True)
    ap.add_argument('--jobs', type=int, default=2)
    a = ap.parse_args()
    out = a.out.resolve()
    gen, bin_, obj, mh = out / 'gen', out / 'bin', out / 'obj86', out / 'minhook86'
    for d in (gen, bin_, obj, mh):
        d.mkdir(parents=True, exist_ok=True)

    if not WINE_PYTHON.is_file():
        fail('VP_WINE_PYTHON must name the python.exe of a Windows Python (it runs under Wine)')
    rc, t = run([sys.executable, '-I', REPO / 'tools' / 'exebuild' / 'emit_header.py', '--out', gen])
    if rc:
        fail(f'the EXE address header: {t}')
    print('[0a] EXE address header', flush=True)

    wenv = dict(os.environ, WINEPREFIX=WINEPREFIX, WINEDEBUG='-all', WINEDLLOVERRIDES='mscoree,mshtml=')
    for k in ('DISPLAY', 'WAYLAND_DISPLAY'):
        wenv.pop(k, None)
    jobs = [(p, e, e, 'common/shaders.hlsl', 3) for p, e in SHADERS] + [(p, e, n, s, 1) for p, e, n, s in SHADERS_F]
    for profile, entry, name, src, opt in jobs:
        rc, t = run(['wine', WINE_PYTHON, wpath(HERE / 'tools' / 'hlslc_wine.py'), profile, entry, wpath(gen / f'{name}.h'),
                     f'g_{name}', wpath(HERE / src), str(opt)], env=wenv)
        if rc:
            fail(f'shader {name} ({entry}, {profile}): {t}')
        if t:
            print(f'  {name}: {t[:500]}')
    print(f'[1] {len(jobs)} shaders (d3dcompiler_47 under Wine)', flush=True)

    clang, lld = linux_toolchain.wrappers()
    env = linux_toolchain.env()
    llvm_lib = linux_toolchain.LLVM_BIN / 'llvm-lib'
    mhroot = HERE / 'third_party' / 'minhook'
    base = ['-m32', '/c', '/nologo', '/O2', '/MT', '/W3', '/Zi', '/FS']
    mjobs = [(base + [f'/I{mhroot / "include"}'], mhroot / s, mh / (Path(s).stem + '.obj')) for s in MINHOOK]
    inc = ['/I' + str(p) for p in (REPO / 'exebuild' / 'include', gen, HERE / 'common', HERE / 'frame', mhroot / 'include')]
    cjobs = [(base + ['/EHsc', '/DUNICODE', '/D_UNICODE'] + inc, HERE / s, obj / (Path(s).stem + '.obj')) for s in composite_sources()]

    def one(j):
        args, src, o = j
        return src, *run([clang, *args, src, f'/Fo{o}', f'/Fd{o.with_suffix(".pdb")}'], env=env)
    with ThreadPoolExecutor(a.jobs) as ex:
        res = list(ex.map(one, mjobs + cjobs))
    bad = [(s, t) for s, rc, t in res if rc]
    for s, t in bad[:5]:
        print(f'FAILED {s}\n{t[:4000]}', file=sys.stderr)
    if bad:
        fail(f'{len(bad)} compiles')
    mhlib = mh / 'minhook.x86.lib'
    mhlib.unlink(missing_ok=True)
    rc, t = run([llvm_lib, '/nologo', f'/OUT:{mhlib}', *[j[2] for j in mjobs]])
    if rc:
        fail(f'llvm-lib minhook: {t}')
    print('[3] MinHook x86', flush=True)

    dll = bin_ / 'shell_composite.dll'
    rc, t = run([lld, '/nologo', '/DLL', '/MACHINE:X86', f'/OUT:{dll}', f'/PDB:{dll.with_suffix(".pdb")}', '/DEBUG',
                 '/OPT:REF', '/PDBALTPATH:%_PDB%', '/SAFESEH', *[j[2] for j in cjobs], mhlib], env=env, cwd=obj)
    if rc or not dll.exists():
        fail(f'link shell_composite.dll: {t[:4000]}')
    print(f'[4] {dll}: {dll.stat().st_size:,} bytes' + (f'\n{t[:2000]}' if t else ''), flush=True)

    ini = bin_ / 'shell_composite.ini'
    if not ini.exists():
        shutil.copyfile(HERE / 'composite' / 'shell_composite.ini', ini)
    print(f'build_linux: OK {bin_}')


if __name__ == '__main__':
    main()
