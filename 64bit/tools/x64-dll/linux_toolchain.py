"""The Linux cross toolchain of the 64-bit build (2026-11-27): what vcvars64.bat gives on Windows.

clang-cl and lld-link run on Linux (VP_LLVM_BIN, default the Vox Populi Launcher's LLVM 18.1.8). The MSVC 14.43 STL/CRT
and the Windows SDK 10.0.26100 come from an xwin splat in winsysroot layout (VP_XWIN, default
~/.cache/vp64-linux/xwin). xwin names the library folders x86_64 and x86, clang's /winsysroot wants x64 and x86, so a
folder of symbolic links with clang's names is made under VP64_TOOLS (default ~/.cache/vp64-linux/tools),
and wrapper scripts there call the real tools with /winsysroot of it. Standard library only.

    import linux_toolchain
    clang_cl, lld_link = linux_toolchain.wrappers()
    env = linux_toolchain.env()
"""
from __future__ import annotations

import os
import shutil
from pathlib import Path

LLVM_BIN = Path(os.environ.get('VP_LLVM_BIN', Path.home() / '.local/share/civ5vp-installer/toolchain-cache/llvm-18.1.8/bin'))
XWIN = Path(os.environ.get('VP_XWIN', Path.home() / '.cache/vp64-linux/xwin'))
TOOLS = Path(os.environ.get('VP64_TOOLS', Path.home() / '.cache/vp64-linux/tools'))
ARCHES = {'x64': 'x86_64', 'x86': 'x86'}


def _link(dst: Path, src: Path):
    dst.parent.mkdir(parents=True, exist_ok=True)
    if dst.is_symlink() and os.readlink(dst) == str(src):
        return
    if dst.is_symlink():
        dst.unlink()
    if not src.exists():
        raise FileNotFoundError(f'linux_toolchain: {src} missing (is VP_XWIN an xwin --use-winsysroot-style splat?)')
    dst.symlink_to(src)


def sysroot() -> Path:
    """TOOLS/winsysroot: VC/Tools/MSVC/<v>/{include,lib/x64,lib/x86} and Windows Kits/10/{Include,Lib}/<v>/... links."""
    root = TOOLS / 'winsysroot'
    msvc = sorted((XWIN / 'VC/Tools/MSVC').iterdir())[-1]
    _link(root / 'VC/Tools/MSVC' / msvc.name / 'include', msvc / 'include')
    for clang_arch, xwin_arch in ARCHES.items():
        _link(root / 'VC/Tools/MSVC' / msvc.name / 'lib' / clang_arch, msvc / 'lib' / xwin_arch)
    kits = XWIN / 'Windows Kits/10'
    for inc in (kits / 'Include').iterdir():
        _link(root / 'Windows Kits/10/Include' / inc.name, inc)
    for ver in (kits / 'Lib').iterdir():
        for part in ver.iterdir():
            for clang_arch, xwin_arch in ARCHES.items():
                _link(root / 'Windows Kits/10/Lib' / ver.name / part.name / clang_arch, part / xwin_arch)
    return root


def case_aliases() -> Path:
    """TOOLS/case: links for the system headers the sources include with another case than the file has (the game code
    was written on Windows: <MMSystem.h> is um/mmsystem.h). Every #include name of the worktree's C/C++ files that has
    no exact file in the sysroot's include folders, but one that differs only in case, gets a link."""
    import re
    root = Path(__file__).resolve().parents[3]
    names = set()
    rx = re.compile(rb'^[ \t]*#[ \t]*include[ \t]*[<"]([^>"]+)[>"]', re.M)
    for ext in ('*.h', '*.hpp', '*.inl', '*.c', '*.cpp'):
        for f in root.rglob(ext):
            if '.git' in f.parts:
                continue
            try:
                names.update(m.decode('latin-1') for m in rx.findall(f.read_bytes()))
            except OSError:
                pass
    msvc = sorted((XWIN / 'VC/Tools/MSVC').iterdir())[-1]
    dirs = [msvc / 'include'] + [d for v in (XWIN / 'Windows Kits/10/Include').iterdir() for d in v.iterdir()]
    index = {}
    for d in dirs:
        for f in d.rglob('*'):
            if f.is_file() or f.is_symlink():
                index.setdefault(str(f.relative_to(d)).lower(), []).append((d, f))
    out = TOOLS / 'case'
    for n in sorted(names):
        rel = n.replace('\\', '/')
        if any((d / rel).exists() for d in dirs):
            continue
        hit = index.get(rel.lower())
        if hit:
            _link(out / rel, hit[0][1])
    out.mkdir(parents=True, exist_ok=True)
    return out


def _wrapper(name: str, real: str, extra: str) -> Path:
    w = TOOLS / 'bin' / name
    w.parent.mkdir(parents=True, exist_ok=True)
    text = f'#!/bin/sh\nexec "{LLVM_BIN / real}" {extra} "$@"\n'
    if name == 'clang-cl' and shutil.which('ccache'):
        # ccache takes debug information inside the object only: /Z7 for /Zi, and no shared .pdb;
        # it hashes the /clang: options (the path maps) without understanding them, once told to
        text = ('#!/bin/bash\na=()\nfor x in "$@"; do case $x in /Zi) a+=(/Z7) ;; /FS|/Fd*) ;; /clang:*) a+=(--ccache-skip "$x") ;; *) a+=("$x") ;; esac; done\n'
                f'exec ccache "{LLVM_BIN / real}" {extra} "${{a[@]}}"\n')
    if not w.exists() or w.read_text() != text:
        w.write_text(text)
        w.chmod(0o755)
    return w


def wrappers():
    """(clang-cl, lld-link) wrapper paths, each with /winsysroot of sysroot()."""
    root = sysroot()
    case = case_aliases()
    return (_wrapper('clang-cl', 'clang-cl', f'"/winsysroot{root}" "/imsvc{case}"'),
            _wrapper('lld-link', 'lld-link', f'"/winsysroot:{root}"'))


def env() -> dict:
    """The compile environment: the caller's, without INCLUDE/LIB/LINK/_LINK_ (the wrappers carry the sysroot)."""
    e = {k: v for k, v in os.environ.items() if k.upper() not in ('INCLUDE', 'LIB', 'LIBPATH', 'LINK', '_LINK_', 'CL', '_CL_')}
    e['PATH'] = str(LLVM_BIN) + os.pathsep + e.get('PATH', '')
    e.setdefault('SYSTEMROOT', 'C:\\WINDOWS')
    return e
