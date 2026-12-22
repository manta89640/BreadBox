# PS1 draws on PICA200

The PS1 hardware renderer runs on both 3DS models. These changes target the
New 3DS and share its command encoder and vertex shader with the Old 3DS.
They leave the emulated PS1 clock, draw order, texture atlas, blend passes,
frame pacing and game presets alone.

## ARM command generation

`core/plugins/gpu_pica/gpu_pica.c` batches primitives with compatible state.
The stereo wrapper forwards each draw to `systems/ps1/picadirect.c`. Its fast
path writes directly into the command buffer owned by citro3d. A draw with
an unsupported state change still goes through citro3d. The 4,096-word room
check also stays in place. The comment in `cmdroom.c` records a previous
command-buffer overflow during Crash Bandicoot startup with stereo enabled.

The [libctru writer](https://github.com/devkitPro/libctru/blob/master/libctru/source/gpu/gpu.c)
and [command header](https://github.com/devkitPro/libctru/blob/master/libctru/include/3ds/gpu/gpu.h)
show how to encode a short sequence of adjacent registers. For instance,
when texture environment stage zero changes, the GPU needs five register
values starting at 0xC0. The old encoder emitted five pairs of words. The
new encoder emits six words in this order.

| Word | Contents |
|---|---|
| 0 | Value for register 0xC0 |
| 1 | 0x804F00C0, incrementing address, four more values, full byte mask |
| 2 through 5 | Values for registers 0xC1 through 0xC4 |

Each packet occupies an even number of words. A four-value block needs a
zero word at the end. The ARM writer reads the final value separately in
that case so it never reads past the source. The common five-value path uses
two paired loads after the first value. The compiled routine uses only
caller-saved registers.

The direct draw keeps its buffer position in a local variable when all
shader uniforms are clean. If uniforms need uploading, it publishes the
offset before the SDK appends them, then reloads the pointer and offset.
The final offset includes the unchanged 22-word draw template in both cases.

The ranges follow citro3d's [viewport and scissor setup](https://github.com/devkitPro/citro3d/blob/v1.7.1/source/base.c),
[2D texture binding](https://github.com/devkitPro/citro3d/blob/v1.7.1/source/texture.c)
and [texture combiner stages](https://github.com/devkitPro/citro3d/blob/master/source/texenv.c).
Each block ends before an address gap. The final two combiner stages skip
two register groups. Single writes and masked operations keep their own
headers. Every dirty stage still goes out in full. BreadBox previously
observed polygon-edge changes when individual writes were dropped.

The [PICA register map](https://3dbrew.org/wiki/GPU/Internal_Registers)
documents the texture cache clear in bit 16 of TEXUNIT_CONFIG. The direct
path preserves the separate masked clear and the post-draw vertex cache
operation in the [SDK draw sequence](https://github.com/devkitPro/citro3d/blob/master/source/drawArrays.c).
Smaller packets reduce CPU stores and command-buffer occupancy. The number
of register updates and triangles stays the same.

## Vertex shader

The PS1 vertex has two signed shorts for position, two for UV and four
colour bytes. All 12 bytes and the attribute stride are unchanged.
[3dbrew's hardware notes](https://www.3dbrew.org/wiki/GPU/Pitfalls)
describe the stride and output-write restrictions.

The old shader assembled (X, Y, 0, 1) in a temporary, then evaluated four
four-component dot products. The first two projection rows have a zero Z
coefficient even for clipped viewports and texture decoding. The other
rows always yield clip Z = −0.5 and W = 1. The new shader uses two
[homogeneous dot products](https://3dbrew.org/wiki/GPU/Shader_Instruction_Set)
and one masked move. The input swizzle repeats X in the unused Z lane.
[Picasso](https://github.com/devkitPro/picasso/blob/master/Manual.md)
selects DPHI so the second operand can be a uniform. No assumptions about
the two missing vertex components are needed.

The shader still adds 1/64 texel before scaling UV, multiplies the original
position by 1/128 for VRAM-anchored dithering and scales each colour byte
by the same 24-bit constant. The two scale vectors have zeros in ZW.
Writing directly to the texture outputs removes two temporary moves.
The compiled shader has eight instructions including END, down from 14.

## Reproducing the checks

Use an unstripped ELF from commit `d65b39a` as the baseline. Build with the
pinned SDK. The two optional Python checks use pyelftools 0.32 and the draw
check uses Unicorn 2.1.4. They were exercised on Linux ARM64.

```sh
bash tests/c3d_abi/run.sh
python3 tools/pica-layout/check-draw.py --trace previous.elf build/3ds/BreadBox.elf
python3 tools/pica-layout/check-shader.py previous.elf build/3ds/BreadBox.elf
```

The first test uses QEMU to check guards, padding, all valid one-to-five
register spans and the zero-length case. The draw comparison runs the real
ARM routines against 4,302 synthetic states. They cover all combinations of
six stage flags, three texture flags and three binding flags, plus separate
draws for each of the 202 shader uniform dirty flags. The check compares
the ordered register writes, byte masks and final context with the prior
direct path and linked SDK. Example whole-draw sizes in 32-bit words follow.

| Synthetic draw | Previous | Current |
|---|---:|---:|
| No state updates | 22 | 22 |
| One combiner stage | 32 | 28 |
| All six combiner stages | 82 | 58 |
| All supported blocks dirty, three textures bound | 176 | 136 |

With `--trace`, Unicorn counts ARM instruction visits for six fixed draws.
On the pinned build, a clean draw went from 165 to 158 visits and a full
state update from 866 to 836. These counts depend on compiler output and
include predicated instructions. They do not measure elapsed CPU cycles.

The shader check decodes the compiled instructions, constants, write masks,
swizzles and bindings. It checks finite-input expressions against the
renderer assumptions above. It does not simulate PICA rounding, rasterization
or timing. No hardware speedup is inferred from either count.

For hardware testing, follow the [A/B/A procedure](../performance.md#checking-a-change).
Check cold boot, pause and resume, stereo transitions, triangle seams,
dithering and coloured translucent effects. Compare the command-only build
against the combined build if rendering changes. The command-only build
also predates the final CPU offset and uniform optimizations.
