/* Host-side differential + property test for wm/textbox_model.c.
 *
 * The kernel build and this test compile the same wm/textbox_model.c file;
 * there is no host-only #ifdef split.
 *
 * Every generated event is applied to the implementation and to an
 * independent reference model, then compared field by field (buffer bytes,
 * len, caret, scroll, full_drops).  After every step the structural
 * invariants are re-checked:
 *   - caret <= len <= TEXTBOX_MODEL_CAPACITY
 *   - buf[len] == '\0'
 *   - every stored character is printable ASCII 0x20..0x7E
 *   - with inner_width > 0, scroll <= caret < scroll + inner_width
 *   - full_drops never decreases
 * Break events are separately probed to be complete no-ops. */

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "textbox_model.h"
#include "ref_textbox.h"
#include "golden.h"

#define SEED_COUNT 4
#define EVENTS_PER_CASE 10000u

static const uint16_t inner_widths[] = { 0, 1, 2, 3, 5, 8, 16, 32 };

static const uint16_t usages[] = {
    0x04, 0x05, 0x06, 0x07, 0x08, 0x10, 0x1D, 0x1E, 0x2C, 0x2D,
    0x28, 0x2A, 0x2B, 0x4A, 0x4C, 0x4D, 0x4F, 0x50, 0x51, 0x52,
    0x00, 0x35, 0xE0
};
#define USAGE_COUNT ((uint16_t)(sizeof(usages) / sizeof(usages[0])))

static const uint32_t seeds[SEED_COUNT] = {
    0x13579BDFu, 0x2468ACE0u, 0x0F1E2D3Cu, 0xA5A5F00Du
};

static uint32_t rng_state;

static uint32_t rng_next(void)
{
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static void fail(const char *prop, uint32_t seed, uint16_t width,
                 uint32_t index, long got, long want)
{
    fprintf(stderr,
            "FAIL property=%s seed=0x%08X width=%u event_index=%u "
            "got=%ld want=%ld\n", prop, seed, width, index, got, want);
    exit(1);
}

static void check_invariants(const textbox_model_t *tb, uint32_t seed,
                             uint16_t width, uint32_t index)
{
    if (tb->len > TEXTBOX_MODEL_CAPACITY)
        fail("len-bounds", seed, width, index, tb->len,
             TEXTBOX_MODEL_CAPACITY);
    if (tb->caret > tb->len)
        fail("caret-le-len", seed, width, index, tb->caret, tb->len);
    if ((unsigned char)tb->buf[tb->len] != '\0')
        fail("nul-terminator", seed, width, index,
             (unsigned char)tb->buf[tb->len], 0);
    for (uint16_t i = 0; i < tb->len; i++) {
        unsigned char c = (unsigned char)tb->buf[i];
        if (c < 0x20 || c > 0x7E)
            fail("printable-only", seed, width, index, c, 0x20);
    }
    if (width > 0) {
        if (tb->caret < tb->scroll)
            fail("scroll-le-caret", seed, width, index, tb->scroll,
                 tb->caret);
        if ((uint32_t)tb->caret >= (uint32_t)tb->scroll + width)
            fail("caret-visible", seed, width, index, tb->caret,
                 (long)((uint32_t)tb->scroll + width - 1));
        if (tb->scroll > tb->len)
            fail("scroll-le-len", seed, width, index, tb->scroll, tb->len);
    } else {
        if (tb->scroll != tb->caret)
            fail("scroll-follows-caret", seed, width, index, tb->scroll,
                 tb->caret);
    }
}

static void check_differential(const textbox_model_t *tb,
                               const ref_textbox_t *ref, uint32_t seed,
                               uint16_t width, uint32_t index)
{
    if (tb->len != ref->size)
        fail("diff-len", seed, width, index, tb->len, ref->size);
    if (tb->caret != ref->pos)
        fail("diff-caret", seed, width, index, tb->caret, ref->pos);
    if (tb->scroll != ref->first)
        fail("diff-scroll", seed, width, index, tb->scroll, ref->first);
    if (tb->full_drops != ref->rejected)
        fail("diff-full_drops", seed, width, index, tb->full_drops,
             ref->rejected);
    if (memcmp(tb->buf, ref->ch, tb->len) != 0) {
        fprintf(stderr,
                "FAIL property=diff-buf seed=0x%08X width=%u "
                "event_index=%u\n", seed, width, index);
        exit(1);
    }
}

int main(void)
{
    unsigned long long total_events = 0;
    unsigned long long total_break_probes = 0;

    run_textbox_golden_tests();

    for (int s = 0; s < SEED_COUNT; s++) {
        uint32_t seed = seeds[s];

        for (size_t w = 0; w < sizeof(inner_widths) / sizeof(inner_widths[0]);
             w++) {
            uint16_t width = inner_widths[w];
            textbox_model_t tb;
            ref_textbox_t ref;
            uint32_t prev_drops = 0;

            rng_state = seed ^ (uint32_t)(width * 2654435761u);
            if (rng_state == 0)
                rng_state = 1;
            textbox_model_init(&tb);
            ref_textbox_reset(&ref);

            for (uint32_t i = 0; i < EVENTS_PER_CASE; i++) {
                uint32_t r = rng_next();
                uint16_t usage = usages[r % USAGE_COUNT];
                uint8_t ascii;
                uint8_t mods;
                uint8_t pressed;

                if ((r >> 8) % 3u == 0)
                    ascii = (uint8_t)(0x20 + ((r >> 16) % 0x5Fu));
                else
                    ascii = (uint8_t)((r >> 16) & 0xFFu);
                mods = (uint8_t)((r >> 24) & 0x0Fu);
                if (((r >> 8) % 4u) == 0) {
                    /* Exercise Ctrl/Alt suppression through bits 4..7. */
                    mods |= (uint8_t)(1u << (4 + ((r >> 12) % 4u)));
                }
                /* Three out of four events are key-down. */
                pressed = (((r >> 8) % 4u) != 1u) ? 1u : 0u;

                textbox_model_handle_event(&tb, usage, ascii, mods,
                                           pressed, width);
                ref_textbox_event(&ref, usage, ascii, mods, pressed, width);

                if (tb.full_drops < prev_drops)
                    fail("drops-monotonic", seed, width, i,
                         (long)tb.full_drops, (long)prev_drops);
                prev_drops = tb.full_drops;

                check_invariants(&tb, seed, width, i);
                check_differential(&tb, &ref, seed, width, i);

                /* Every so often, prove a break event changes nothing. */
                if ((i % 997u) == 0) {
                    textbox_model_t before = tb;
                    ref_textbox_t ref_before = ref;
                    uint16_t bu = usages[(r >> 4) % USAGE_COUNT];
                    uint8_t ba = (uint8_t)((r >> 20) & 0xFFu);
                    uint8_t bm = (uint8_t)((r >> 28) & 0x0Fu);

                    textbox_model_handle_event(&tb, bu, ba, bm, 0, width);
                    ref_textbox_event(&ref, bu, ba, bm, 0, width);

                    if (memcmp(&before, &tb, sizeof(tb)) != 0)
                        fail("break-noop", seed, width, i, 1, 0);
                    if (memcmp(&ref_before, &ref, sizeof(ref)) != 0)
                        fail("break-noop-ref", seed, width, i, 1, 0);
                    total_break_probes++;
                }
                total_events++;
            }

            printf("seed=0x%08X width=%u events=%u len=%u drops=%u ok\n",
                   seed, width, EVENTS_PER_CASE, tb.len, tb.full_drops);
        }
    }

    printf("PASS cases=%d events=%llu break_probes=%llu "
           "properties=len-bounds,caret-le-len,nul-terminator,"
           "printable-only,scroll-le-caret,caret-visible,scroll-le-len,"
           "scroll-follows-caret,drop-monotonic,break-noop,"
           "diff-len,diff-caret,diff-scroll,diff-full_drops,diff-buf\n",
           SEED_COUNT * (int)(sizeof(inner_widths) / sizeof(inner_widths[0])),
           total_events, total_break_probes);
    return 0;
}
