// Verify the GX command for every non-wrapping horizontal display window.
#include <assert.h>
#include <limits.h>
#include "../../core/plugins/gpu_pica/pica_scanout.h"

static u32 source[1024 * 512 / 2], target[1024 * 512 / 2];
static unsigned calls, first, width, bytes;

int GX_TextureCopy(u32 *src, u32 sd, u32 *dst, u32 dd, u32 n, u32 flags)
{
    assert(flags == 8 && sd == dd);
    assert(src - source == dst - target);
    assert((src - source) % 32 == 0);
    first = (src - source) / 4;
    width = sd ? sd & 65535 : 1024;
    assert(width > 0 && width % 8 == 0 && first + width <= 1024);
    assert((sd >> 16) + width == 1024);
    assert(width != 1024 || sd == 0);
    bytes = n;
    ++calls;
    return 0;
}

static void check_full(int x, int w, bool narrow)
{
    calls = 0;
    pica_copy_bands(source, target, sizeof(source), 8, x, w, narrow);
    assert(calls == 1 && first == 0 && width == 1024 && bytes == sizeof(source));
}

int main(void)
{
    unsigned windows = 0;
    for (unsigned x = 0; x < 1024; x++) {
        for (unsigned end = x + 1; end <= 1024; end++) {
            calls = 0;
            pica_copy_bands(source, target, 1024 * 240 * 2, 8, x, end - x, true);
            assert(calls == 1 && bytes == width * 240 * 2);
            assert(first <= x && x - first <= 8 && (!x || first < x));
            assert(first + width >= end && first + width - end <= 8);
            assert(end == 1024 || first + width > end);
            if (!x && (end == 320 || end == 512))
                printf("%ux240 held picture: %u bytes (previously 491520)\n", end, bytes);
            windows++;
        }
    }
    check_full(0, 320, false);  // Old 3DS and stereo
    check_full(512, 320, false);
    check_full(900, 320, true);
    check_full(-1, 320, true);
    check_full(1024, 1, true);
    check_full(1, INT_MAX, true);
    check_full(0, 0, true);
    check_full(0, -1, true);
    printf("Held picture: %u windows and full-width fallbacks passed\n", windows);
}
