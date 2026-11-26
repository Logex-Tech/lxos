/* Intrusive doubly linked lists and the ready bitmap. Kernel-internal.
 *
 * A list head and an unlinked node both point to themselves, so removing a
 * node twice is harmless. */
#ifndef LXOS_INTERNAL_LIST_H
#define LXOS_INTERNAL_LIST_H

#include "lxos/types.h"

#define LX_CONTAINER_OF(ptr, type, member) \
	((type *)(void *)((char *)(ptr) - offsetof(type, member)))

static inline void lx_list_init(struct lx_list *l)
{
	l->next = l;
	l->prev = l;
}

static inline bool lx_list_empty(const struct lx_list *l)
{
	return l->next == l;
}

/* Links n in front of pos. With pos == head, appends n at the tail. */
static inline void lx_list_insert_before(struct lx_list *pos, struct lx_list *n)
{
	n->next = pos;
	n->prev = pos->prev;
	pos->prev->next = n;
	pos->prev = n;
}

static inline void lx_list_append(struct lx_list *head, struct lx_list *n)
{
	lx_list_insert_before(head, n);
}

/* Unlinks n and leaves it pointing to itself. */
static inline void lx_list_remove(struct lx_list *n)
{
	n->prev->next = n->next;
	n->next->prev = n->prev;
	lx_list_init(n);
}

/* Index of the lowest set bit of map, which must not be 0. Bit p of the ready
 * bitmap is priority p, so this is the highest ready priority. Cores with a
 * count-zeros instruction use it; others (RV32EC without Zbb, Cortex-M0) use
 * the table version in list.c. LXOS_KERNEL_SOFT_CTZ forces the table version. */
#if !defined(LXOS_KERNEL_SOFT_CTZ) &&                                              \
	(defined(__riscv_zbb) || defined(__ARM_FEATURE_CLZ) || defined(__x86_64__) || \
	 defined(__i386__) || defined(__aarch64__))
static inline unsigned lx_bitmap_lowest(uint32_t map)
{
	return (unsigned)__builtin_ctz(map);
}
#else
#define LX_LIST_SOFT_CTZ 1
unsigned lx_ctz32(uint32_t x);
#define lx_bitmap_lowest(map) lx_ctz32(map)
#endif

#endif
