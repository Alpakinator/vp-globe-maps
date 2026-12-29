#!/usr/bin/env python3
"""Writes 64bit/render/src/globe/forward.inl: classes that pass every D3D11 device and context call on to a real one.
usage: gen_forward.py <Windows SDK>/um/d3d11.h"""
import re, sys
from pathlib import Path
src = open(sys.argv[1], errors='replace').read()

def methods(name):
    m = re.search(r'MIDL_INTERFACE\("[^"]+"\)\s*' + name + r' : public (\w+)\s*\{\s*public:(.*?)\n\s*\};', src, re.S)
    out = []
    for ret, fn, args in re.findall(r'virtual (.*?) STDMETHODCALLTYPE (\w+)\((.*?)\) = 0;', m.group(2), re.S):
        args = re.sub(r'/\*.*?\*/', '', args, flags=re.S)
        while True:  # SAL annotations, with nested brackets
            n = re.sub(r'\b_[A-Z]\w*_\b(\((?:[^()]|\([^()]*\))*\))?', '', args)
            if n == args: break
            args = n
        args = ' '.join(args.split())
        names = [] if args in ('', 'void') else [re.search(r'(\w+)\s*(\[[^\]]*\])?$', a.strip()).group(1) for a in split(args)]
        out.append((ret.strip(), fn, '' if args == 'void' else args, names))
    return out

def split(s):
    r, d, c = [], 0, ''
    for ch in s:
        d += ch in '(['; d -= ch in ')]'
        if ch == ',' and d == 0: r.append(c); c = ''
        else: c += ch
    return r + [c]

def cls(name, iface, bases):
    o = [f'class {name} : public {iface} {{', 'public:', f'    {iface}* r = nullptr;   // the real object']
    for b in bases:
        for ret, fn, args, names in methods(b):
            o.append(f'    {ret} STDMETHODCALLTYPE {fn}({args}) override {{ {"return " if ret != "void" else ""}r->{fn}({", ".join(names)}); }}')
    return '\n'.join(o + ['};', ''])

out = '// Written by tools/globe/gen_forward.py; do not edit.\n// SPDX-License-Identifier: GPL-3.0-or-later\n\n'
out += cls('ForwardDevice', 'ID3D11Device', ['ID3D11Device']) + '\n'
out += cls('ForwardContext', 'ID3D11DeviceContext', ['ID3D11DeviceChild', 'ID3D11DeviceContext'])
Path(__file__).resolve().parents[2].joinpath('64bit/render/src/globe/forward.inl').write_text(out)
