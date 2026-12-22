#ifndef BREADBOX_PICADIRECT_WORDS_H
#define BREADBOX_PICADIRECT_WORDS_H

#include <3ds/gpu/gpu.h>

// The direct path passes 1..5 adjacent full-mask registers. As in libctru's
// GPUCMD_Add, the first value precedes the header. Bits 20..27 count extra
// values and bit 31 advances the register. Pad to an even word count.
// Single writes (viewport XY) retain their original non-incrementing header.
static __attribute__((noinline, target("arm"))) u32 *put_words(
	u32 *p, u32 reg, const u32 *v, unsigned n)
{
	register u32 *dst asm("r0") = p;
	register u32 first asm("r1") = reg;
	register const u32 *src asm("r2") = v;
	register unsigned count asm("r3") = n;

	// Use only caller-saved registers. The common five-word texture block
	// takes two paired loads after the header, with no stack or scratch copy.
	__asm__ volatile(
		"subs r3, r3, #1\n"
		"blo 2f\n"
		"orr ip, r1, #0xf0000\n"
		"orrne ip, ip, #0x80000000\n"
		"orr ip, ip, r3, lsl #20\n"
		"ldr r1, [r2], #4\n"
		"stmia r0!, {r1, ip}\n"
		"beq 2f\n"
		"1:\n"
		"subs r3, r3, #2\n"
		"ldmge r2!, {r1, ip}\n"
		"ldrlt r1, [r2]\n"
		"movlt ip, #0\n"
		"stmia r0!, {r1, ip}\n"
		"bgt 1b\n"
		"2:\n"
		: "+r"(dst), "+r"(first), "+r"(src), "+r"(count)
		:
		: "ip", "cc", "memory");
	return dst;
}

#endif
