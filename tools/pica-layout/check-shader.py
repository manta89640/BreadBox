#!/usr/bin/env python3
"""Check the compiled PS1 vertex shader without approximating the PICA's float arithmetic.

Pass one or more pica.shbin files, or BreadBox ELF files with symbols (requires
pyelftools for ELF). Decode only the straight-line opcodes used by this shader.
Compare expressions in the same order, reducing exact operations on zero and
one for finite inputs. Texture ZW are unused. This is not a rasterizer test.
"""
import struct
import sys
from pathlib import Path


def shader(path):
    with open(path, "rb") as f:
        if f.read(4) == b"DVLB":
            return Path(path).read_bytes()
        from elftools.elf.elffile import ELFFile
        elf = ELFFile(f)
        symbols = elf.get_section_by_name(".symtab")
        start, end = (symbols.get_symbol_by_name(n)[0]["st_value"]
                      for n in ("pica_shbin", "pica_shbin_end"))
        f.seek(next(elf.address_offsets(start)))
        return f.read(end - start)


def product(a, b):
    assert a is not None and b is not None
    if a == 0 or b == 0:
        return 0
    if a == 1 or b == 1:
        return b if a == 1 else a
    # Multiplication commutes for the finite inputs here.
    return ("mul", *sorted((a, b), key=str))


def verify(data):
    assert data[:8] == b"DVLB\1\0\0\0" and data[12:16] == b"DVLP"
    entry, = struct.unpack_from("<I", data, 8)
    code, length, table, descriptors = struct.unpack_from("<4I", data, 20)
    assert data[entry:entry+4] == b"DVLE"
    assert struct.unpack_from("<2I", data, entry + 8) == (0, length)
    constants, count = struct.unpack_from("<2I", data, entry + 24)
    outputs, nout = struct.unpack_from("<2I", data, entry + 40)
    assert nout == 4
    for i, semantic in enumerate((0, 3, 5, 2)):
        assert struct.unpack_from("<HHI", data, entry + outputs + i * 8) == (semantic, i, 15)

    uniforms, num, symbols, _ = struct.unpack_from("<4I", data, entry + 48)
    bindings = {}
    for i in range(num):
        name, start, end = struct.unpack_from("<IHH", data, entry + uniforms + i * 8)
        bindings[data[entry + symbols + name:].split(b"\0", 1)[0]] = (start, end)
    assert bindings == {b"proj": (16, 19), b"texscale": (20, 20)}

    # Sixteenth-pixel screen coordinates and atlas UVs are two signed shorts
    # each. No output may depend on the other input components.
    regs = {0: ("X", "Y", "unused0.z", "unused0.w"),
            1: ("U", "V", "unused1.z", "unused1.w"), 2: tuple("RGBA"),
            32: ("sx", 0, 0, "tx"), 33: (0, "sy", 0, "ty"),
            34: (0, 0, 0, -0.5), 35: (0, 0, 0, 1), 36: ("su", "sv", 0, 0)}
    # Exact PICA constants emitted by picasso, including the rounded 1/255.
    values = {0: 0, 0x3f0000: 1, 0x3e0000: 0.5, 0xbe0000: -0.5,
              0x370101: "colour", 0x380000: "dither", 0x390000: "bias"}
    for i in range(count):
        kind, idx, *vector = struct.unpack_from("<HH4I", data, entry + constants + i * 20)
        assert kind == 2
        regs[32 + idx] = [values[v] for v in vector]

    out = [[None] * 4 for _ in range(4)]
    instructions = struct.unpack_from(f"<{length}I", data, code + 12)
    assert instructions[-1] == 0x88000000
    for ins in instructions[:-1]:
        op, dst, k = ins >> 26, (ins >> 21) & 31, ins & 127
        assert k < descriptors and not (ins & (3 << 19))
        desc, = struct.unpack_from("<I", data, table + 12 + k * 8)
        assert not desc & (1 << 4 | 1 << 13)  # no source negation

        def source(index, shift):
            return [regs[index][(desc >> (shift + j)) & 3] for j in (6, 4, 2, 0)]

        if op == 0x18:  # DPHI gives the second operand the wide register field
            a = source((ins >> 14) & 31, 5)
            b = source((ins >> 7) & 127, 14)
            a[3] = 1
        else:
            a = source((ins >> 12) & 127, 5)
            if op != 0x13:
                b = source((ins >> 7) & 31, 14)
        target = out[dst] if dst < 16 else regs.setdefault(dst, [None] * 4)
        for j in range(4):
            if not desc & (8 >> j):
                continue
            if dst < 16:
                assert target[j] is None, "output component written twice"
            if op == 0x13:
                target[j] = a[j]
            elif op == 0:
                target[j] = ("add", a[j], b[j])
            elif op == 8:
                target[j] = product(a[j], b[j])
            elif op in (2, 0x18):
                terms = [product(x, y) for x, y in zip(a, b)]
                terms = [t for t in terms if t != 0]
                target[j] = terms[0] if len(terms) == 1 else ("dot", *terms)
            else:
                raise AssertionError(f"unexpected opcode {op:#x}")

    assert out[0] == [("dot", product("sx", "X"), "tx"),
                      ("dot", product("sy", "Y"), "ty"), -0.5, 1], out[0]
    assert out[1] == [product("su", ("add", "bias", "U")),
                      product("sv", ("add", "bias", "V")), 0, 0], out[1]
    assert out[2] == [product("dither", "X"), product("dither", "Y"), 0, 0], out[2]
    assert out[3] == [product("colour", c) for c in "RGBA"], out[3]
    return length


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit("usage: check-shader.py FILE.elf|FILE.shbin ...")
    for name in sys.argv[1:]:
        print(f"{name}: {verify(shader(name))} instructions including END, all output expressions match")
