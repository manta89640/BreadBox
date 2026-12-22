#!/usr/bin/env python3
"""Compare compiled PS1 draw packets with a prior ELF and the linked citro3d.

Requires pyelftools and Unicorn. Runs synthetic 2D texture draws in ARM mode,
without any game data. This checks command construction, not GPU timing.
"""
import argparse
from random import Random
import struct

from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_SP

BUFFER, TEXTURES, STACK, STOP = 0x2000000, 0x2010000, 0x2020000, 0x2030000
WORD = struct.Struct("<I")
GUARD = b"\xa5" * 16


def decode(data):
    """Expand PICA packets to ordered (register, byte mask, value) writes."""
    words = struct.unpack("<%dI" % (len(data) // 4), data)
    result = []
    i = 0
    while i < len(words):
        header = words[i + 1]
        extra = (header >> 20) & 0x7ff
        assert header & 0xfc00 == 0
        for j in range(extra + 1):
            reg = (header & 1023) + j * (header >> 31)
            assert reg < 1024
            result.append((reg, (header >> 16) & 15, words[i if not j else i + j + 1]))
        i += extra + 2
        if i & 1:
            assert words[i] == 0
            i += 1
    return result


class Renderer:
    def __init__(self, path):
        cpu = self.cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        cpu.mem_map(0x100000, 0x1200000)
        cpu.mem_map(BUFFER - 4096, STOP - BUFFER + 4096)
        with open(path, "rb") as f:
            elf = ELFFile(f)
            for sec in elf.iter_sections():
                if sec["sh_flags"] & 2 and sec["sh_type"] == "SHT_PROGBITS":
                    cpu.mem_write(sec["sh_addr"], sec.data())
            self.sym = {s.name: s["st_value"] for s in elf.get_section_by_name(".symtab").iter_symbols()}
        cpu.mem_write(self.sym["gpuCmdBuf"], WORD.pack(BUFFER))
        cpu.mem_write(self.sym["gpuCmdBufSize"], WORD.pack(8192))
        for unit in range(3):
            tex = struct.pack("<6I", 0x14000000 + unit * 0x10000, unit, 0x00400040, 0, 123 + unit, 0)
            cpu.mem_write(TEXTURES + unit * 24, tex)

    def draw(self, symbol, ctx, first, size, dirty=None):
        cpu = self.cpu
        cpu.mem_write(self.sym["__C3D_Context"], bytes(ctx))
        # Start at different valid offsets, including an 8-byte boundary.
        start = 2 * (first % 8)
        base = BUFFER + start * 4
        cpu.mem_write(self.sym["gpuCmdBufOffset"], WORD.pack(start))
        cpu.mem_write(base - 16, GUARD * 80)
        if dirty:
            flag = self.sym[dirty[0]] + dirty[1]
            cpu.mem_write(flag, b"\x01")
        cpu.reg_write(UC_ARM_REG_SP, STACK)
        cpu.reg_write(UC_ARM_REG_LR, STOP)
        for index, value in enumerate((0, first, size)):
            cpu.reg_write(UC_ARM_REG_R0 + index, value)
        cpu.emu_start(self.sym[symbol], STOP, count=25000)
        assert cpu.reg_read(UC_ARM_REG_PC) == STOP and cpu.reg_read(UC_ARM_REG_SP) == STACK
        n, = WORD.unpack(cpu.mem_read(self.sym["gpuCmdBufOffset"], 4))
        if dirty:
            assert cpu.mem_read(flag, 1) == b"\x00"
        assert 22 <= n - start <= 256 and n % 2 == 0
        assert cpu.mem_read(base - 16, 16) == GUARD and cpu.mem_read(BUFFER + 4 * n, 16) == GUARD
        return bytes(cpu.mem_read(base, 4 * (n - start))), cpu.mem_read(self.sym["__C3D_Context"], 720)


def context(rng, flags, bound):
    # Pinned SDK layout from c3d_abi.h and vendor/citro3d/internal.h.
    ctx = bytearray(720)
    struct.pack_into("<I", ctx, 32, flags | 1)
    ctx[216:268] = rng.randbytes(52)  # effect, with valid boolean fields
    ctx[233:235] = bytes((1, 0))
    struct.pack_into("<II", ctx, 272, bound | 0x10000, 0x1234567)
    for unit in range(3):
        if bound & (1 << unit):
            struct.pack_into("<I", ctx, 280 + 4 * unit, TEXTURES + 24 * unit)
    ctx[292:412] = rng.randbytes(120)  # all six texture environments
    ctx[488:520] = rng.randbytes(32)   # viewport and scissor
    return ctx


def trace(previous, current):
    # Count instruction visits for fixed examples. ARM predication, cache
    # misses and PICA execution make this unsuitable as a cycle estimate.
    rng = Random(987)
    renderers = Renderer(previous), Renderer(current)
    visits = [0, 0]

    def visit(cpu, address, size, index):
        visits[index] += 1

    for i, renderer in enumerate(renderers):
        renderer.cpu.hook_add(UC_HOOK_CODE, visit, i)
    for flags, bound in [(0, 0), (16, 0), (1 << 26, 1), (63 << 26, 7), (1 << 23, 1), (0xff8040d0, 7)]:
        ctx = context(rng, flags, bound)
        visits[:] = [0, 0]
        for renderer in renderers:
            renderer.draw("picadirect_draw_arrays", ctx, 32, 24)
        print(f"flags {flags:#010x}, bound {bound}: {visits[0]} -> {visits[1]} ARM instruction visits")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline")
    parser.add_argument("candidate")
    parser.add_argument("--trace", action="store_true", help="also count ARM instruction visits")
    args = parser.parse_args()
    if args.trace:
        trace(args.baseline, args.candidate)
    baseline, candidate = Renderer(args.baseline), Renderer(args.candidate)
    rng = Random(0x3d5)
    # All stage and texture dirty masks, with variable bindings and effects.
    cases = [(0, 0), (1 << 26, 1), (63 << 26, 7), (0xff8040d0, 7)]
    cases += [(stages << 26 | units << 23 | rng.getrandbits(16) & 0x40d0, bound)
              for stages in range(64) for units in range(8) for bound in range(8)]
    uniforms = [(name, j) for name, n in (("C3D_FVUnifDirty", 192), ("C3D_IVUnifDirty", 8),
                                            ("C3D_BoolUnifsDirty", 2)) for j in range(n)]
    draw_cases = [(flags, bound, None) for flags, bound in cases]
    draw_cases += [(0xfc8040c0, 1, dirty) for dirty in uniforms]
    for i, (flags, bound, dirty) in enumerate(draw_cases):
        params = context(rng, flags, bound), rng.randrange(8192), 3 * rng.randint(1, 128), dirty
        old, before = baseline.draw("picadirect_draw_arrays", *params)
        new, after = candidate.draw("picadirect_draw_arrays", *params)
        sdk, reference = candidate.draw("C3D_DrawArrays", *params)
        assert before == after == reference, ("context", i, hex(flags), bound)
        assert decode(old) == decode(new) == decode(sdk), ("writes", i, hex(flags), bound)
        assert len(new) <= len(old)
        if not flags & 16:  # effect writes stay explicit in the direct path
            assert new == sdk, ("packet", i, hex(flags), bound)
        if i < 4:
            print(f"flags {flags:#010x}, bound {bound}: {len(old)//4} -> {len(new)//4} words")
    print(f"{len(draw_cases)} ARM draws matched prior and SDK register writes, masks and context")


if __name__ == "__main__":
    main()
