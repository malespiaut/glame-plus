/* Check the conversions between SAMPLE and integer formats in glsimd.h. */
#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <stdio.h>
#include "glsimd.h"

/* Every integer value must survive the way to SAMPLE and back. Fractions round
 * to the nearest integer, and values out of range clip. ZERO is silence. */
#define CHECK(FORMAT, MIN, MAX, ZERO) do { \
	const float step = 1.0f / ((MAX) - (ZERO)); \
	int bad = 0; \
	long i; \
	for (i = (MIN); i <= (MAX); i++) { \
		volatile SAMPLE s = FORMAT##2SAMPLE(i); \
		bad += SAMPLE2##FORMAT(s) != i; \
	} \
	bad += SAMPLE2##FORMAT(0.0f) != (ZERO); \
	bad += SAMPLE2##FORMAT(2.6f * step) != (ZERO) + 3; \
	bad += SAMPLE2##FORMAT(2.4f * step) != (ZERO) + 2; \
	bad += SAMPLE2##FORMAT(-2.6f * step) != (ZERO) - 3; \
	bad += SAMPLE2##FORMAT(-2.4f * step) != (ZERO) - 2; \
	bad += SAMPLE2##FORMAT(1e10f) != (MAX); \
	bad += SAMPLE2##FORMAT(-1e10f) != (MIN); \
	printf(#FORMAT ": %d wrong\n", bad); \
	failed += bad; \
} while (0)

int main(void)
{
	int failed = 0;

	CHECK(SHORT, -32768, 32767, 0);
	CHECK(USHORT, 0, 65535, 32768);
	CHECK(CHAR, -128, 127, 0);
	CHECK(UCHAR, 0, 255, 128);
	return failed != 0;
}
