"""Build the native game host for the supported Ryojohen executable."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import sys

RECOMP = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(RECOMP))
from capstone.x86 import X86_OP_IMM
from exepatch import c_table
from pe import PE
from x86lift import Lifter, LiftError

IMAGE_SHA256 = "152b579d32e8ea829e786b6e971ed7a7959c50aca847c0a48be2ac6820a2cf0a"
WINDOW = 0x4069f0
GRAPHICS = 0x401e90
MESSAGE_LOOP = 0x407020
# Native CreateThread receives these three guest callback addresses.
SOUND_WORKERS = {0x408f70, 0x408fe0, 0x4090d0}
SOUND_TERM = 0x408c50
# Calls in WinMain's error paths and after the input boundary.
OUTSIDE_PROBE = {0x40b330, 0x477cc4, 0x475336,
                 0x414c70}


def callback_candidate(pe, target):
    code = pe.sections[0]
    return (code['va'] < target < code['va'] + len(code['raw'])
            and target % 16 == 0
            and (pe.read(target - 1, 1) in (b'\x90', b'\xcc', b'\xc3')
                 or code['va'] <= pe.u32(target - 4) < target))


def generate(pe, out, *, split=False):
    native = {WINDOW: "N_probe_window", GRAPHICS: "N_probe_graphics", MESSAGE_LOOP: "N_game_loop",
              0x406160: "N_open_movie", 0x407100: "N_frame_due", 0x412100: "N_dma_chain", 0x4129f0: "N_swap_draw_env",
              0x409f70: "N_texture_load", 0x40a020: "N_texture_unload", 0x40a350: "N_texture_update",
              0x40f6b0: "N_model_register", 0x40f7c0: "N_model_unregister"}
    roots = {pe.entry, SOUND_TERM, 0x4014e0, 0x401470, 0x405540, 0x414ef0} | SOUND_WORKERS
    roots.update(int(line, 16) for line in (RECOMP / 'nonbiri/indirect.txt').read_text().split())
    # CRT initializer arrays passed to _initterm, plus its optional initializer.
    for start, end in ((0x4b2000, 0x4b2024), (0x4b2028, 0x4b203c),
                       (0x5822d8, 0x5822dc)):
        roots.update(filter(None, (pe.u32(p) for p in range(start, end, 4))))
    # State machines dispatch through static tables of guest function pointers.
    for section in pe.sections:
        if section['name'] in ('.data', '.rdata'):
            raw = section['raw']
            for (target,) in struct.iter_unpack('<I', raw[:len(raw) // 4 * 4]):
                if callback_candidate(pe, target):
                    roots.add(target)
    roots.difference_update(native)
    lifter = Lifter(pe, roots | set(native) | OUTSIDE_PROBE, native)
    # The route camera scales four clipping/fog distances by 0x55c1d8.
    # Both branches overwrite the prior value. A zero host setting passes
    # through the original pair (including the object scale at 0x55c0e0).
    lifter.imm_overrides = {
        addr: f'RD32(0x7ffc0008u) ? RD32(0x{slot:x}u) : 0x{default:x}u'
        for addr, slot, default in (
            (0x46c9eb, 0x7ffc0008, 0x3ee147ae), (0x46c9f5, 0x7ffc000c, 0x3eb33333),
            (0x46c9fc, 0x7ffc0008, 0x3f000000), (0x46ca06, 0x7ffc000c, 0x3ecccccd))
    }
    lifter.intrinsics = False
    lifter.NATIVE_FPU_SIG = {}  # FINAL's native helpers have different addresses.
    lifter.inline_leaves = False
    lifter.preserve = False
    todo = roots.copy()
    functions = {}
    while todo:
        addr = todo.pop()
        refs = set()
        try:
            if addr in OUTSIDE_PROBE:
                raise LiftError("outside startup probe")
            body, instructions = lifter.function(addr)
            # Game tasks and RPC callbacks often only occur as pointer immediates.
            for instruction in instructions.values():
                if instruction.mnemonic not in ('mov', 'push', 'and'):
                    continue
                op = instruction.operands[-1]
                if op.type == X86_OP_IMM:
                    target = op.imm & 0xffffffff
                    if callback_candidate(pe, target):
                        refs.add(target)
        except LiftError as error:
            body = (f'RtRet F_{addr:08x}(RT_PARAMS) {{ RT_Fatal('
                    f'{json.dumps(str(error))}, 0x{addr:x}); RT_RET(); }}')
        functions[addr] = body
        refs.update(int(a, 16) for a in re.findall(r'\bF_([0-9a-f]{8})\b', body))
        todo.update(refs - functions.keys() - native.keys())

    lines = ['#include "recomp_rt.h"']
    lines.extend(f'void {name}(void);' for name in native.values())
    for addr in sorted(functions):
        lines.append(f'RtRet F_{addr:08x}(RT_PARAMS);')
    if split:
        # The first-run compiler schedules a job per translation unit.
        (out.parent / 'decls.h').write_text('\n'.join(lines) + '\n')
        lines = ['#include "decls.h"']
        bodies = list(functions.values())
        for i in range(16):
            (out.parent / f'game_{i:02}.c').write_text('\n'.join(lines + bodies[i::16]))
    else:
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


def translate(exe, out, *, split=False):
    image = Path(exe).read_bytes()
    if hashlib.sha256(image).hexdigest() != IMAGE_SHA256:
        sys.exit('Unsupported nonbiri.exe. Choose the supported PC version of Ryojohen.')
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    generate(PE(image), out / 'startup.c', split=split)


def main():
    import subprocess
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('exe', type=Path)
    parser.add_argument('build_dir', type=Path)
    parser.add_argument('--generate-only', action='store_true')
    parser.add_argument('--renderer', choices=('gpu', 'gl'), default='gpu')
    args = parser.parse_args()
    out = args.build_dir.resolve()
    translate(args.exe, out)
    source = out / 'startup.c'
    if args.generate_only:
        return
    subprocess.run(['make', '-C', RECOMP, '-j4', 'GAME=nonbiri', 'LTO=0', 'OPT=-O1',
                    f'RENDERER={args.renderer}', f'NONBIRI_SRC={source}',
                    f'OBJ={out}/obj-{args.renderer}', f'TARGET={out}/nonbiri-startup'], check=True)


if __name__ == '__main__':
    main()
