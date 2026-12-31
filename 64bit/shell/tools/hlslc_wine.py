"""fxc /Fh for the shell's shaders on a machine without fxc: D3DCompile of d3dcompiler_47.dll through ctypes.

Run with a Windows Python (under Wine, its d3dcompiler_47 is vkd3d-shader):
    python.exe hlslc_wine.py PROFILE ENTRY OUT.h VARNAME SOURCE.hlsl OPTLEVEL
Writes OUT.h as fxc's /Fh does (`const BYTE g_NAME[] = { ... };`). OPTLEVEL 0..3 = fxc /O0../O3. Exit 1 with the
compiler's messages on an error. Standard library only.
"""
import ctypes
import sys
from ctypes import wintypes

OPT = {0: 1 << 14, 1: 0, 2: (1 << 14) | (1 << 15), 3: 1 << 15}   # D3DCOMPILE_OPTIMIZATION_LEVEL0..3


class Blob(ctypes.Structure):   # ID3DBlob: QueryInterface AddRef Release GetBufferPointer GetBufferSize
    _fields_ = [('vtbl', ctypes.POINTER(ctypes.c_void_p))]


def blob_bytes(p):
    if not p:
        return b''
    vt = ctypes.cast(p, ctypes.POINTER(Blob)).contents.vtbl
    ptr = ctypes.WINFUNCTYPE(ctypes.c_void_p, ctypes.c_void_p)(vt[3])(p)
    size = ctypes.WINFUNCTYPE(ctypes.c_size_t, ctypes.c_void_p)(vt[4])(p)
    return ctypes.string_at(ptr, size)


def main():
    profile, entry, out, name, src, opt = sys.argv[1:7]
    text = open(src, 'rb').read()
    d3dc = ctypes.WinDLL('d3dcompiler_47')
    f = d3dc.D3DCompile
    f.restype = ctypes.c_long
    f.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_char_p,
                  ctypes.c_char_p, wintypes.UINT, wintypes.UINT, ctypes.POINTER(ctypes.c_void_p),
                  ctypes.POINTER(ctypes.c_void_p)]
    code, err = ctypes.c_void_p(), ctypes.c_void_p()
    # D3D_COMPILE_STANDARD_FILE_INCLUDE ((ID3DInclude*)1): #include relative to the source, as fxc
    hr = f(text, len(text), src.encode(), None, ctypes.c_void_p(1), entry.encode(), profile.encode(), OPT[int(opt)], 0,
           ctypes.byref(code), ctypes.byref(err))
    msg = blob_bytes(err.value).decode('utf-8', 'replace')
    if hr < 0 or not code.value:
        sys.stderr.write(f'D3DCompile {entry} {profile} failed (hr=0x{hr & 0xffffffff:08x})\n{msg}\n')
        sys.exit(1)
    data = blob_bytes(code.value)
    lines = [f'// {entry} ({profile}) from {src}: D3DCompile of d3dcompiler_47 (tools/hlslc_wine.py), {len(data)} bytes',
             '', f'const BYTE {name}[] =', '{']
    for i in range(0, len(data), 12):
        lines.append('    ' + ', '.join(f'{b:3d}' for b in data[i:i + 12]) + (',' if i + 12 < len(data) else ''))
    lines += ['};', '']
    open(out, 'w', newline='\r\n').write('\n'.join(lines))
    if msg.strip():
        sys.stderr.write(msg)


if __name__ == '__main__':
    main()
