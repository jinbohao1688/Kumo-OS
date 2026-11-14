#ifndef MM_KHEAP_H
#define MM_KHEAP_H

#include <stdint.h>

/* ── Kernel heap allocator ──
 *
 * Free-list based. Each pmm allocation is a contiguous "region" (the initial
 * heap or one 4-page expansion). Inside a region, blocks form a size chain and
 * MAY span pages; blocks never cross region boundaries.
 *
 * Invariant: a region's chain starts at the region base and lands exactly on
 * the region end (sum of block sizes == region length).
 * Forward coalescing uses address arithmetic (header + size) and stays within
 * the current page. Backward coalescing walks from the REGION base through the
 * size chain — the page base is not a block header (see Decision-014).
 *
 * HARD DEPENDENCY: pmm_init() and paging_init() must complete before kheap_init(). */

void  kheap_init(void);
void *kmalloc(uint32_t size);
void  kfree(void *ptr);

#endif
