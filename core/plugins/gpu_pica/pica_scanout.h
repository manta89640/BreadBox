/* The held RGBA5551 texture has exactly the same tile layout as PS1 VRAM. */
#ifndef PICA_SCANOUT_H
#define PICA_SCANOUT_H

#include <3ds.h>
#include <stdbool.h>

// src and dst already start on the first 8-row band. Keep one texel on
// either side for filtering, then round out to whole 8x8 tiles. A wrapping
// display or a stereo copy still needs the original unstrided transfer.
static inline void pica_copy_bands(u32 *src, u32 *dst, u32 bytes, u32 flags,
                                  int x, int w, bool narrow)
{
	const unsigned pitch = 1024;
	u32 dim = 0;
	if (narrow && (unsigned)x < pitch && w > 0 && (unsigned)w <= pitch - x) {
		unsigned left = x ? (x - 1) & ~7u : 0;
		unsigned right = x + w;
		if (right < pitch) right = (right + 8) & ~7u;
		unsigned width = right - left;
		if (width < pitch) {
			// Each column spans 16 bytes per band, one GX stride unit.
			dim = GX_BUFFER_DIM(width, pitch - width);
			src += left * 4;
			dst += left * 4;
			bytes = (bytes / pitch) * width;
		}
	}
	GX_TextureCopy(src, dim, dst, dim, bytes, flags);
}

// A drop-in GX call keeps the renderer on its measured cache lines.
// The GPU owner reads the display registers during the synchronous flip.
#ifdef __3DS__
void pica_copy_scanout(u32 *src, u32 sd, u32 *dst, u32 dd, u32 bytes, u32 flags);
#else
#define pica_copy_scanout(src, sd, dst, dd, bytes, flags) \
	pica_copy_bands(src, dst, bytes, flags, gpu.screen.src_x, gpu.screen.w, true)
#endif
#endif
