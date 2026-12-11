"""Build a Linux startup probe for the analyzed Ryojohen executable."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys

RECOMP = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(RECOMP))
from exepatch import c_table
from pe import PE
from x86lift import Lifter, LiftError

IMAGE_SHA256 = "152b579d32e8ea829e786b6e971ed7a7959c50aca847c0a48be2ac6820a2cf0a"
WINDOW = 0x4069f0
GRAPHICS = 0x401e90
INPUT = 0x4053e0
# Native CreateThread receives these three guest callback addresses.
SOUND_WORKERS = {0x408f70, 0x408fe0, 0x4090d0}
SOUND_TERM = 0x408c50
# Calls in WinMain's error paths and after the input boundary.
OUTSIDE_PROBE = {0x40b330, 0x477cc4, 0x475336,
                 0x4060d0, 0x401430, 0x461e40, 0x414c70}


def generate(pe, out):
    native = {WINDOW: "probe_window", GRAPHICS: "probe_graphics", INPUT: "probe_input"}
    roots = {pe.entry, SOUND_TERM} | SOUND_WORKERS
    # CRT initializer arrays passed to _initterm, plus its optional initializer.
    for start, end in ((0x4b2000, 0x4b2024), (0x4b2028, 0x4b203c),
                       (0x5822d8, 0x5822dc)):
        roots.update(filter(None, (pe.u32(p) for p in range(start, end, 4))))
    lifter = Lifter(pe, roots | set(native) | OUTSIDE_PROBE, native)
    lifter.intrinsics = False
    lifter.NATIVE_FPU_SIG = {}  # FINAL's native helpers have different addresses.
    lifter.inline_leaves = False
    lifter.preserve = False
    todo = roots.copy()
    functions = {}
    while todo:
        addr = todo.pop()
        try:
            if addr in OUTSIDE_PROBE:
                raise LiftError("outside startup probe")
            body, _ = lifter.function(addr)
        except LiftError as error:
            body = (f'RtRet F_{addr:08x}(RT_PARAMS) {{ RT_Fatal('
                    f'{json.dumps(str(error))}, 0x{addr:x}); RT_RET(); }}')
        functions[addr] = body
        refs = {int(a, 16) for a in re.findall(r'\bF_([0-9a-f]{8})\b', body)}
        todo.update(refs - functions.keys() - native.keys())

    lines = ['#include "recomp_rt.h"']
    lines.extend(f'void {name}(void);' for name in native.values())
    for addr in sorted(functions):
        lines.append(f'RtRet F_{addr:08x}(RT_PARAMS);')
    lines.extend(functions.values())
    dispatch = native.copy()
    for addr in sorted(functions):
        lines.append(lifter.adapter(addr))
        dispatch[addr] = f'A_{addr:08x}'
    lines.append('const struct { uint32_t addr; RecompFn fn; } RT_TABLE[] = {')
    lines.extend(f'{{0x{addr:x}, {name}}},' for addr, name in sorted(dispatch.items()))
    lines.extend(['};', f'const int RT_TABLE_N = {len(dispatch)};',
                  'const struct { uint32_t iat; const char *name; } RT_IMPORTS[] = {'])
    lines.extend(f'{{0x{addr:x}, {json.dumps(name)}}},' for addr, name in sorted(pe.imports.items()))
    lines.extend(['};', f'const int RT_IMPORTS_N = {len(pe.imports)};', c_table(pe.data, patches=[])])
    out.write_text('\n'.join(lines))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('exe', type=Path)
    parser.add_argument('build_dir', type=Path)
    args = parser.parse_args()
    image = args.exe.read_bytes()
    if hashlib.sha256(image).hexdigest() != IMAGE_SHA256:
        parser.error('unsupported nonbiri.exe image')
    out = args.build_dir.resolve()
    out.mkdir(parents=True, exist_ok=True)
    source = out / 'startup.c'
    generate(PE(image), source)
    host = RECOMP / 'host'
    objects = []
    for c_file in (source, host / 'runtime.c', host / 'win32.c'):
        obj = out / (c_file.stem + '.o')
        subprocess.run(['clang', '-O0', '-Wno-parentheses-equality', '-I', RECOMP,
                        '-Drt_import_sound=probe_extra_import', '-c', c_file, '-o', obj], check=True)
        objects.append(obj)
    renderer = RECOMP.parent / 'port/src/unb'
    subprocess.run(['clang++', '-std=c++17', '-I', RECOMP, '-I', renderer,
                    RECOMP / 'nonbiri/probe.cpp', host / 'dsound.cpp', renderer / 'Graphic.cpp',
                    renderer / 'Texture.cpp', renderer / 'TexturePack.cpp',
                    *objects, '-lSDL3', '-lm', '-pthread', '-o', out / 'nonbiri-startup'], check=True)


if __name__ == '__main__':
    main()
