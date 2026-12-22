# Local core changes

- `libpcsxcore/cdrom.c` recovers XA from US Silent Hill (SLUS00707) images
  rebuilt from 2048-byte sectors. It requires a streaming read in the HILL
  region, two blank subheaders, 16 valid sound groups and a matching Form 1
  checksum. It leaves the image and read cache untouched. The US game
  [selects files and channels](https://github.com/shdecompilations/silent-hill-decomp/blob/ae9ba34f3788ee6fe2a7e4bde02126d48ea0cdcd/src/bodyprog/sound/sd_call.c#L918-L935)
  in eight-way audio banks. Recovery checks the running game's clip table
  for file boundaries. Movies carry a single interleaved audio stream.
  [XA framing](https://psx-spx.consoledev.net/cdromformat/#cdrom-xa-subheader-file-channel-interleave)
  requires 2,016 stereo frames per sector at 37.8 kHz. A short crossfaded
  repeat supplies the missing 224 frames. A raw dump of the original disc
  is preferable for exact audio. Run `sh tests/cdrom_seek/run.sh` on Linux
  for synthetic CD controller and decoder checks.
- `plugins/gpu_pica/gpu_pica.c` skips a display-query worker call after the
  frontend fence when both vertex queues are empty. `pica_scanout.h` narrows
  held-frame GPU copies on New 3DS while stereo mirroring is inactive. The
  frontend selects this path in `systems/ps1/gpustereo.c`, where the GPU
  thread owns the mirroring state. See `tests/pica_scanout/` and
  `tools/gpu-compare/regress.c`.
- `plugins/gpulib/gpu_async.c`, `plugins/gpu_pica/gpu_pica.c` and
  `gpu_pica_thread.h` batch contiguous commands on the New 3DS GPU worker
  path. The producer checks space once and copies each uninterrupted run.
  Ring wrap and low space use the original per-packet checks. The worker
  finishes drawing and flushing before executing an owner callback. A pure
  fence waits for idle without sending a no-op to the worker. PICA always
  synchronizes scanout, so it can omit the delayed-flip search. Aligning
  the first renderer function keeps the following code at its original
  addresses in the pinned build. See `tests/gpu_async/` for regression tests.
- `libpcsxcore/cdriso.c`: propagate failed CHD hunk reads as `-1` before copying
  sector or subchannel data. Invalidate the overwritten cache slot on failure;
  record a hunk identity only after a successful read. Regression coverage:
  `tests/chd_read/`.
- `libpcsxcore/cdriso.c`: retain one audio file handle for multi-file CUE
  playback. Invalid CUE files fail when opened directly. A stale sidecar
  preserves fallback to the selected image. During playback, an unavailable
  audio track stays silent until the disc is reopened. Regression coverage:
  `tests/cue_tracks/`.
- `libpcsxcore/cdrom.c`: keep the drive moving to an explicit seek's target
  when a new command replaces its pending completion response. Pause can
  return a temporary not-ready error and succeed after the seek finishes.
  Regression coverage: `tests/cdrom_seek/`.
- `libpcsxcore/cdrom.c`: deliver queued sector read failures as DiskError
  after the outstanding interrupt is acknowledged. Preserve the last good
  sector buffer on failure. Regression coverage: `tests/cdrom_seek/`.
- `libpcsxcore/gte_arm.S`: on ARMv6 the flagless MAC-to-IR conversion with
  lm=1 saturated IR to 0..65535; the PS1 (and the flag version, the C GTE
  and the ARMv5 form) limit it to 0..32767. `usatx` now saturates to
  bit-1 bits like its ARMv5 form. Regression coverage: `tests/gte_flagless/`
  (also checks the flagless ARM RTPS, RTPT and NCLIP against the C GTE).
- `libpcsxcore/gte_dpcs_arm.S`: an ARMv6 `gteDPCS_part_shift` (same MAC and
  FLAG) that the recompiler calls for DPCS with sf=1; Silent Hill uses it
  about 1,200 times a frame. Linked after the PICA atlas helper
  (`core-first.ld`); the C version stays linked at its pinned address.
  Regression coverage: `tests/gte_dpcs/`.
- `libpcsxcore/gte_dpcs_arm.S`: `gteMVMVA_color_nf_arm`, a flagless colour-matrix
  MVMVA (mx=2) that leaves the GTE registers byte-for-byte as
  `gteMVMVA_generic_nf`. The recompiler still uses the generic handler path for
  it (same stall accounting and liveness); Gran Turismo 2 runs ~870 a frame.
  It keeps the stack 8-byte aligned for the parts' C fallback (cv=0/1
  translation that can overflow).
  Regression coverage: `tests/gte_dpcs/`, `tests/core/gte_sequences.c`.
- `new_dynarec/assem_arm.c`, `libpcsxcore/gte_dpcs_arm.S`: the rotation/light
  matrix MVMVA route no longer saves and restores r10 (the recompiler's cycle
  count) around the GTE stall check, which dropped the stall (MVMVA after
  RTPT: 9 cycles instead of 30, like the C handlers and DuckStation). It calls
  `gteMVMVA_part_*_keepcc_arm`, which keep r10 around the unchanged
  `gte_arm.S` parts (late section). Same sizes and addresses.
  Regression coverage: `tests/core/gte_sequences.c` (mx 0/1 timed like mx 2).
- `new_dynarec/new_dynarec.c`: the liveness pass treats a branch whose delay
  slot may raise an exception like an instruction that may except (every
  register needed), so a write before the branch is no longer deleted as dead
  when the exception handler would see it. The four "merge in delay slot" steps
  are one helper, `ds_unneeded` (gap-packed `.bb_menu.text.1`); `pass2b_unneeded_regs`
  keeps its pinned size. Regression coverage: `tests/core/liveness.c`.
- `libpcsxcore/gte_colour_arm.S`, `gte.c`: on ARMv6 the recompiler's flagless
  DPCT (sf=1, lm=0) and AVSZ4 are ARM versions that leave every GTE register
  as the C versions do (Crash 2, NFS and R4 run DPCT ~60-110 times a frame,
  ~250 instructions each in C). The flagless handler table points at them;
  the C versions stay linked (`gte_colour_c_nf`). In the pinned hot section `.bb_hot.text.gte` / `.bb_hot.rodata.gte` (placed at their measured addresses by
  systems/gba/core-text.ld and tools/build/system-linker.py, pinned in tools/layout/data-pins.json "hot").
  Regression coverage: `tests/gte_dpcs/colour.c`, `tests/core/gte_sequences.c`.
