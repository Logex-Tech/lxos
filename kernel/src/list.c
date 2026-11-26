/* The ready bitmap's software count-trailing-zeros, for cores without one.
 * Uses shifts and a 16-entry table only: RV32EC has no multiplier, so the
 * usual de Bruijn multiply would call into libgcc. */
#include "lxos/internal/list.h"

#ifdef LX_LIST_SOFT_CTZ
unsigned lx_ctz32(uint32_t x)
{
	static const uint8_t low4[16] = {4, 0, 1, 0, 2, 0, 1, 0, 3, 0, 1, 0, 2, 0, 1, 0};
	unsigned n = 0;

	if (!(x & 0xffffu)) {
		n += 16;
		x >>= 16;
	}
	if (!(x & 0xffu)) {
		n += 8;
		x >>= 8;
	}
	if (!(x & 0xfu)) {
		n += 4;
		x >>= 4;
	}
	return n + low4[x & 0xfu];
}
#endif
