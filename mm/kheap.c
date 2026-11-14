#include "kheap.h"
#include "pmm.h"
#include "../drivers/serial.h"
#include <stddef.h>

/* ── Constants ── */

#define HEADER_SIZE      8           /* size(4) + free(4) */
#define MIN_BLOCK_SIZE   16          /* header + room for next/prev ptrs */
#define ALIGN            8
#define HEAP_INIT_PAGES  16          /* 64 KB initial heap */
#define MAX_HEAP_PAGES   256         /* 1 MB max heap */
#define EXPAND_PAGES     4           /* growth unit — keeps multi-KB blocks available */

/* One table slot per contiguous heap region: initial + every expansion. */
#define MAX_HEAP_REGIONS (((MAX_HEAP_PAGES - HEAP_INIT_PAGES) / EXPAND_PAGES) + 1)

/* ── Block header (8 bytes, placed before every block) ── */

typedef struct block_header {
    uint32_t size;       /* total block size (header + data), 8-byte aligned */
    uint32_t free;       /* 1 = free, 0 = in use */
} block_header_t;

/* ── Free-list helpers ──
 * When a block is free, its data area stores:
 *   offset 0: next free block ptr (4 bytes)
 *   offset 4: prev free block ptr (4 bytes)  */

static block_header_t *free_head;

static block_header_t **next_ptr(block_header_t *b) {
    return (block_header_t **)((uint8_t *)b + HEADER_SIZE);
}
static block_header_t **prev_ptr(block_header_t *b) {
    return (block_header_t **)((uint8_t *)b + HEADER_SIZE + 4);
}

static void fl_insert(block_header_t *b)
{
    b->free = 1;
    *next_ptr(b) = free_head;
    *prev_ptr(b) = NULL;
    if (free_head) *prev_ptr(free_head) = b;
    free_head = b;
}

static void fl_remove(block_header_t *b)
{
    block_header_t *n = *next_ptr(b);
    block_header_t *p = *prev_ptr(b);
    if (p) *next_ptr(p) = n;
    else   free_head = n;
    if (n) *prev_ptr(n) = p;
}

/* ── Heap page tracking── */

static uint32_t heap_pages[MAX_HEAP_PAGES];
static uint32_t heap_page_count;

static inline uint32_t page_of(void *p) {
    return (uint32_t)p & ~(PAGE_SIZE - 1);
}

/* ── Heap regions ──
 * A region is one contiguous pmm allocation (initial heap or one expansion).
 * Blocks may span pages inside a region, so the region base — not a page
 * base — is the only safe starting point for a size-chain walk. */

typedef struct {
    uint32_t base;
    uint32_t end;
} heap_region_t;

static heap_region_t heap_regions[MAX_HEAP_REGIONS];
static uint32_t      heap_region_count;

static int region_add(uint32_t base, uint32_t bytes)
{
    if (heap_region_count >= MAX_HEAP_REGIONS) return 0;
    heap_regions[heap_region_count].base = base;
    heap_regions[heap_region_count].end  = base + bytes;
    heap_region_count++;
    return 1;
}

static heap_region_t *region_of(const void *p)
{
    uint32_t a = (uint32_t)p;
    for (uint32_t i = 0; i < heap_region_count; i++)
        if (a >= heap_regions[i].base && a < heap_regions[i].end)
            return &heap_regions[i];
    return NULL;
}

/* ── Block header validity ──
 * A header is trustworthy only if it is 8-byte aligned, large enough to
 * hold the free-list links, and entirely inside its region.  These checks
 * bound every chain walk to the region; corrupted sizes cannot spin. */

static int header_valid(const block_header_t *b, const heap_region_t *r)
{
    uint32_t addr = (uint32_t)b;
    if (addr & (ALIGN - 1))              return 0;
    if (addr < r->base || addr >= r->end) return 0;
    if (addr + HEADER_SIZE > r->end)     return 0;

    uint32_t sz = b->size;
    if (sz < MIN_BLOCK_SIZE || (sz & (ALIGN - 1))) return 0;
    if (sz > r->end - addr)              return 0;
    return 1;
}

/* ── Forward coalescing ──
 * If the block physically after `b` (within the same page) is free,
 * absorb it into `b`.  Merge scope is unchanged; only validity checks
 * were added so a corrupt chain cannot be followed out of the region. */

static void coalesce_forward(block_header_t *b)
{
    heap_region_t *r = region_of(b);
    if (!r || !header_valid(b, r)) return;

    uint32_t ps   = page_of(b);
    uint32_t pend = ps + PAGE_SIZE;
    block_header_t *next = (block_header_t *)((uint8_t *)b + b->size);

    if ((uint32_t)next >= pend)                  return;
    if (!header_valid(next, r))                  return;
    if (!next->free)                             return;

    fl_remove(next);
    b->size += next->size;
}

/* ── Backward coalescing ──
 * Walk the size chain from the REGION base (not the page base — blocks may
 * span pages) to find the block immediately before `b`.  Every step must
 * advance and stay inside the region; the walk must land exactly on `b`.
 * If it is free, it absorbs `b`.  Returns 1 if merge happened, else 0. */

static int coalesce_backward(block_header_t *b)
{
    heap_region_t *r = region_of(b);
    if (!r || !header_valid(b, r)) return 0;

    uint32_t baddr = (uint32_t)b;
    if (baddr == r->base) return 0;              /* first block in region */

    uint32_t budget = (r->end - r->base) / MIN_BLOCK_SIZE;
    uint32_t steps  = 0;
    block_header_t *prev = NULL;
    block_header_t *curr = (block_header_t *)r->base;

    while ((uint32_t)curr < baddr) {
        if (++steps > budget) return 0;          /* cycle / corrupt chain */
        if (!header_valid(curr, r)) return 0;
        if ((uint32_t)curr + curr->size > baddr) return 0;  /* overshoot */

        prev = curr;
        curr = (block_header_t *)((uint8_t *)curr + curr->size);
    }

    if ((uint32_t)curr != baddr || !prev) return 0;
    if (!prev->free) return 0;

    /* prev absorbs b.  prev is already in the free list — just grow it. */
    prev->size += b->size;
    return 1;
}

/* ══ DEV_BUILD-only heap verification ══
 * heap_check(): walk every region's size chain (must land exactly on
 * region_end) and cross-check the free list against the chain's free flags.
 * Silent checks run after each kfree; failures are reported at most once
 * (Decision-013: bounded output).
 *
 * heap_selftest(): deterministic repro for the "page start is not a block
 * header" bug.  Allocates a spanning block, then frees a block inside the
 * following page.  Pre-fix coalesce_backward() walks from the page base,
 * reads size=0 out of another block's payload, and spins forever. */

#ifdef KUMO_DEV_BUILD

#define HEAP_MAX_BLOCKS ((MAX_HEAP_PAGES * PAGE_SIZE) / MIN_BLOCK_SIZE)

static int heap_check_failed;

static int heap_check_impl(uint32_t *out_blocks, uint32_t *out_free)
{
    uint32_t blocks = 0;
    uint32_t frees  = 0;

    for (uint32_t i = 0; i < heap_region_count; i++) {
        uint32_t start  = heap_regions[i].base;
        uint32_t end    = heap_regions[i].end;
        uint32_t curr   = start;
        uint32_t budget = (end - start) / MIN_BLOCK_SIZE;
        uint32_t region_blocks = 0;

        while (curr < end) {
            if (region_blocks >= budget) return 0;   /* cycle / corrupt chain */
            block_header_t *b = (block_header_t *)curr;
            uint32_t sz = b->size;
            uint32_t avail = end - curr;

            if (sz < MIN_BLOCK_SIZE || (sz & (ALIGN - 1))) return 0;
            if (sz > avail) return 0;
            if (b->free) frees++;
            region_blocks++;
            blocks++;
            curr += sz;
        }
        if (curr != end) return 0;                   /* must land exactly */
    }

    if (blocks > HEAP_MAX_BLOCKS) return 0;

    uint32_t nodes = 0;
    block_header_t *prev = NULL;
    block_header_t *n    = free_head;

    while (n) {
        if (nodes >= HEAP_MAX_BLOCKS) return 0;      /* cycle */
        heap_region_t *r = region_of(n);
        if (!r) return 0;
        uint32_t addr = (uint32_t)n;
        if (addr & (ALIGN - 1)) return 0;
        if (addr + HEADER_SIZE > r->end) return 0;

        uint32_t sz = n->size;
        if (!n->free) return 0;
        if (sz < MIN_BLOCK_SIZE || (sz & (ALIGN - 1))) return 0;
        if (sz > r->end - addr) return 0;
        if (*prev_ptr(n) != prev) return 0;          /* doubly-linked intact */

        nodes++;
        prev = n;
        n = *next_ptr(n);
    }

    if (nodes != frees) return 0;                    /* list == free blocks */

    if (out_blocks) *out_blocks = blocks;
    if (out_free)   *out_free   = frees;
    return 1;
}

static void heap_check(void)
{
    uint32_t blocks = 0;
    uint32_t frees  = 0;

    if (heap_check_impl(&blocks, &frees)) {
        serial_write_string("[heap_check] OK regions=");
        serial_write_hex(heap_region_count);
        serial_write_string(" blocks=");
        serial_write_hex(blocks);
        serial_write_string(" free=");
        serial_write_hex(frees);
        serial_write_string("\n");
    } else {
        heap_check_failed = 1;
        serial_write_string("[heap_check] FAIL\n");
    }
}

static void heap_check_silent(void)
{
    if (!heap_check_failed && !heap_check_impl(NULL, NULL)) {
        heap_check_failed = 1;
        serial_write_string("[heap_check] FAIL (post-kfree)\n");
    }
}

static void heap_selftest(void)
{
    /* Heap is pristine here: free_head is the single initial region block. */
    uint32_t base = (uint32_t)free_head;

    serial_write_string("[selftest] heap: begin\n");

    void *a = kmalloc(0x1000 - HEADER_SIZE);  /* block 0x1000 at base        */
    void *p = kmalloc(0x1550);                /* block 0x1558 at base+0x1000 */
    void *b = kmalloc(0x100);                 /* block 0x0108 at base+0x2558 */
    if (!a || !p || !b) {
        serial_write_string("[selftest] heap: SKIP (alloc failed)\n");
        return;
    }

    serial_write_string("[selftest] heap: a=");
    serial_write_hex((uint32_t)a);
    serial_write_string(" p=");
    serial_write_hex((uint32_t)p);
    serial_write_string(" b=");
    serial_write_hex((uint32_t)b);
    serial_write_string("\n");

    /* Page 2 starts inside p's payload.  Zero it so the old page-based
     * backward walk reads size == 0 instead of relying on stale memory. */
    *(uint32_t *)(base + 2 * PAGE_SIZE) = 0;

    serial_write_string("[selftest] heap: kfree mid-page block (pre-fix hang expected)\n");
    kfree(b);
    serial_write_string("[selftest] heap: kfree returned\n");

    kfree(p);
    kfree(a);

    heap_check();
    serial_write_string("[selftest] heap: done\n");
}

#endif /* KUMO_DEV_BUILD */

/* ── Heap expansion ──
 * Allocates 4 contiguous pages (16 KB) at a time so the free list
 * contains blocks large enough for multi-KB allocations. */

static int heap_expand(void)
{
    if (heap_page_count + EXPAND_PAGES > MAX_HEAP_PAGES) return 0;
    /* Check region capacity before allocating: pmm has no free path, so a
     * late table overflow would leak the pages. */
    if (heap_region_count >= MAX_HEAP_REGIONS) return 0;

    uint32_t base = pmm_alloc_contiguous_pages(EXPAND_PAGES);
    if (!base) return 0;

    block_header_t *block = (block_header_t *)base;
    block->size = EXPAND_PAGES * PAGE_SIZE;
    fl_insert(block);

    for (uint32_t i = 0; i < EXPAND_PAGES; i++)
        heap_pages[heap_page_count++] = base + i * PAGE_SIZE;

    (void)region_add(base, EXPAND_PAGES * PAGE_SIZE);

    serial_write_string("kheap: expanded, base ");
    serial_write_hex(base);
    serial_write_string(" (");
    serial_write_hex(EXPAND_PAGES);
    serial_write_string(" pages)\n");

    return 1;
}

/* ── Public API ── */

void kheap_init(void)
{
    free_head = NULL;
    heap_page_count = 0;

    serial_write_string("KHeap: allocating ");
    serial_write_hex(HEAP_INIT_PAGES);
    serial_write_string(" initial pages...\n");

    /* Allocate all initial pages contiguously → one large block.
     * Per-page allocation + per-page free list entries can't serve
     * kmalloc requests larger than PAGE_SIZE because coalescing
     * doesn't cross page boundaries. */
    uint32_t base = pmm_alloc_contiguous_pages(HEAP_INIT_PAGES);
    if (!base) {
        serial_write_string("KHeap: ERROR — PMM out of memory\n");
        return;
    }
    block_header_t *block = (block_header_t *)base;
    block->size = HEAP_INIT_PAGES * PAGE_SIZE;
    fl_insert(block);

    for (uint32_t i = 0; i < HEAP_INIT_PAGES; i++)
        heap_pages[heap_page_count++] = base + i * PAGE_SIZE;

    (void)region_add(base, HEAP_INIT_PAGES * PAGE_SIZE);

    uint32_t total = HEAP_INIT_PAGES * PAGE_SIZE;
    serial_write_string("KHeap: init done, ");
    serial_write_hex(HEAP_INIT_PAGES);
    serial_write_string(" pages (");
    serial_write_hex(total);
    serial_write_string(" bytes)\n");

#ifdef KUMO_DEV_BUILD
    heap_check();
    heap_selftest();
#endif
}

void *kmalloc(uint32_t size)
{
    uint32_t aligned = (size + ALIGN - 1) & ~(ALIGN - 1);
    uint32_t needed  = aligned + HEADER_SIZE;
    if (needed < MIN_BLOCK_SIZE) needed = MIN_BLOCK_SIZE;

    /* First-fit */
    block_header_t *b = free_head;
    while (b) {
        if (b->size >= needed) {
            if (b->size - needed >= MIN_BLOCK_SIZE) {
                /* Split */
                block_header_t *r =
                    (block_header_t *)((uint8_t *)b + needed);
                r->size = b->size - needed;
                r->free = 1;

                block_header_t *n = *next_ptr(b);
                block_header_t *p = *prev_ptr(b);
                *next_ptr(r) = n;
                *prev_ptr(r) = p;
                if (p) *next_ptr(p) = r;
                else   free_head = r;
                if (n) *prev_ptr(n) = r;

                b->size = needed;
            } else {
                fl_remove(b);
            }

            b->free = 0;
            return (uint8_t *)b + HEADER_SIZE;
        }
        b = *next_ptr(b);
    }

    if (!heap_expand()) return NULL;
    return kmalloc(size);
}

void kfree(void *ptr)
{
    if (!ptr) return;

    block_header_t *b = (block_header_t *)ptr - 1;

    if (b->free) {
        serial_write_string("kfree: double free at 0x");
        serial_write_hex((uint32_t)ptr);
        serial_write_string("\n");
        return;
    }

    b->free = 1;

    /* 1. Forward: b absorbs any adjacent free block after it */
    coalesce_forward(b);

    /* 2. Backward: the block before b absorbs b (if free).
     *    If merge happens, prev is already in free list.
     *    If not, insert b into free list. */
    if (!coalesce_backward(b))
        fl_insert(b);

#ifdef KUMO_DEV_BUILD
    heap_check_silent();
#endif
}
