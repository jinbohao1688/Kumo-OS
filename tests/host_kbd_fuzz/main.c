/* Host-side fuzz + differential test for drivers/keyboard_core.c.
 *
 * Checks per fed byte:
 *   1. Bounded output: 0..KBD_OUT_MAX bytes, no zero character, no crash.
 *   2. Shift bits change only for the four real Shift codes
 *      (make 0x2A/0x36, break 0xAA/0xB6).
 *   3. At checkpoints, a garbage stream is resynced by 0x00 (any state →
 *      NORMAL, no output), then 0x1E must emit exactly 'a'/'A' as the
 *      current modifiers dictate.
 *   4. Every fed byte costs at most 2 state-machine passes (kbd_core_steps).
 * Every byte is also compared against an independent reference model
 * (ASCII, modifier bits and parser state). */

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

#include "keyboard_core.h"
#include "golden.h"
#include "ref_model.h"

#define SEED_COUNT 4
#define BYTES_PER_SEED 1000000u
#define CHECKPOINT_INTERVAL 1024u

static ref_model_t ref;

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

static const uint32_t seeds[SEED_COUNT] = {
    0x12345678u, 0xDEADBEEFu, 0x0BADF00Du, 0x5EED1234u
};

static void fail(const char *prop, uint32_t seed, uint32_t index,
                 uint8_t sc, unsigned got, unsigned want)
{
    fprintf(stderr,
            "FAIL property=%s seed=0x%08X byte_index=%u scancode=0x%02X "
            "got=%u want=%u\n", prop, seed, index, sc, got, want);
    exit(1);
}

/* Feed one byte through core and reference, checking properties 1, 2 and
 * differential equivalence.  The core's output is returned to the caller. */
static void run_feed(uint32_t seed, uint32_t index, uint8_t sc,
                     int check_shift, kbd_core_out_t *out)
{
    uint8_t ref_ascii = 0;
    ref_event_t rev;
    int ref_count;
    int ref_ascii_count;
    uint32_t before = kbd_core_mods();
    uint32_t steps_before = kbd_core_steps();

    kbd_core_feed(sc, out);

    if (kbd_core_steps() - steps_before < 1 ||
        kbd_core_steps() - steps_before > 2)
        fail("steps-per-byte", seed, index, sc,
             kbd_core_steps() - steps_before, 2);

    if (out->ascii_count < 0 || out->ascii_count > KBD_OUT_MAX)
        fail("out-bounds", seed, index, sc,
             (unsigned)out->ascii_count, KBD_OUT_MAX);
    if (out->ascii_count == 1 && out->ascii[0] == 0)
        fail("out-zero", seed, index, sc, 0, 1);

    if (out->event_count < 0 || out->event_count > KBD_OUT_MAX_EVENTS)
        fail("event-bounds", seed, index, sc,
             (unsigned)out->event_count, KBD_OUT_MAX_EVENTS);
    for (int e = 0; e < out->event_count; e++) {
        const key_event_t *ev = &out->events[e];
        if (ev->usage == 0)
            fail("event-usage-zero", seed, index, sc, 0, 1);
        if (ev->pressed > 1)
            fail("event-pressed", seed, index, sc, ev->pressed, 1);
        if (ev->flags & ~KEY_FLAG_ASCII)
            fail("event-flags", seed, index, sc, ev->flags, KEY_FLAG_ASCII);
        if ((ev->flags & KEY_FLAG_ASCII) != (ev->ascii != 0))
            fail("event-ascii-flag", seed, index, sc, ev->flags, ev->ascii);
        if (ev->mods != (uint8_t)kbd_core_mods())
            fail("event-mods", seed, index, sc, ev->mods, kbd_core_mods());
    }

    if (check_shift &&
        ((before ^ kbd_core_mods()) & (KBD_MOD_LSHIFT | KBD_MOD_RSHIFT))) {
        if (sc != 0x2A && sc != 0x36 && sc != 0xAA && sc != 0xB6)
            fail("shift-changed-by-non-shift", seed, index, sc, sc, 0);
    }

    ref_count = ref_model_feed(&ref, sc, &ref_ascii, &rev);
    ref_ascii_count = ref_ascii ? 1 : 0;
    if (out->ascii_count != ref_ascii_count)
        fail("diff-ascii-count", seed, index, sc,
             (unsigned)out->ascii_count, (unsigned)ref_ascii_count);
    if (ref_ascii_count && out->ascii[0] != ref_ascii)
        fail("diff-ascii", seed, index, sc, out->ascii[0], ref_ascii);
    if (out->event_count != ref_count)
        fail("diff-event-count", seed, index, sc,
             (unsigned)out->event_count, (unsigned)ref_count);
    if (ref_count) {
        const key_event_t *got = &out->events[0];
        if (got->usage != rev.usage)
            fail("diff-event-usage", seed, index, sc, got->usage, rev.usage);
        if (got->ascii != rev.ascii)
            fail("diff-event-ascii", seed, index, sc, got->ascii, rev.ascii);
        if (got->flags != rev.flags)
            fail("diff-event-flags", seed, index, sc, got->flags, rev.flags);
        if (got->mods != rev.mods)
            fail("diff-event-mods", seed, index, sc, got->mods, rev.mods);
        if (got->pressed != rev.pressed)
            fail("diff-event-pressed", seed, index, sc,
                 got->pressed, rev.pressed);
    }
    if (kbd_core_mods() != ref.mods)
        fail("diff-mods", seed, index, sc, kbd_core_mods(), ref.mods);
    if (kbd_core_state() != (uint8_t)ref.state)
        fail("diff-state", seed, index, sc, kbd_core_state(), ref.state);
}

int main(void)
{
    unsigned total_emitted = 0, total_checkpoints = 0;
    unsigned long long total_bytes = 0;

    run_golden_tests();

    for (int s = 0; s < SEED_COUNT; s++) {
        uint32_t seed = seeds[s];
        unsigned emitted = 0, checkpoints = 0;
        uint32_t index;

        rng_state = seed ? seed : 1u;
        kbd_core_reset();
        ref_model_reset(&ref);

        for (index = 0; index < BYTES_PER_SEED; index++) {
            kbd_core_out_t out;
            uint8_t sc = (uint8_t)rng_next();

            run_feed(seed, index, sc, 1, &out);
            emitted += (unsigned)out.ascii_count;

            /* Property 3: garbage prefix, then two known-good bytes. */
            if ((index + 1) % CHECKPOINT_INTERVAL == 0) {
                int shift = (kbd_core_mods() &
                             (KBD_MOD_LSHIFT | KBD_MOD_RSHIFT)) != 0;
                int caps = (kbd_core_mods() & KBD_MOD_CAPS_LOCK) != 0;
                uint8_t expect = (shift ^ caps) ? 'A' : 'a';

                run_feed(seed, index, 0x00, 0, &out);
                emitted += (unsigned)out.ascii_count;
                if (kbd_core_state() != KBD_NORMAL)
                    fail("resync-state", seed, index, 0x00,
                         kbd_core_state(), KBD_NORMAL);
                if (out.ascii_count != 0 || out.event_count != 0)
                    fail("resync-output", seed, index, 0x00,
                         (unsigned)out.ascii_count + (unsigned)out.event_count,
                         0);

                index++;
                run_feed(seed, index, 0x1E, 0, &out);
                emitted += (unsigned)out.ascii_count;
                if (out.ascii_count != 1 || out.ascii[0] != expect)
                    fail("resync-letter", seed, index, 0x1E,
                         out.ascii_count ? out.ascii[0] : 0, expect);
                if (out.event_count != 1 || out.events[0].usage != 0x04 ||
                    out.events[0].pressed != 1 ||
                    out.events[0].ascii != expect)
                    fail("resync-event", seed, index, 0x1E,
                         out.event_count ? out.events[0].usage : 0, 0x04);
                checkpoints++;
            }
        }

        printf("seed=0x%08X bytes=%u emitted=%u checkpoints=%u ok\n",
               seed, BYTES_PER_SEED + 2u * checkpoints, emitted, checkpoints);
        total_emitted += emitted;
        total_checkpoints += checkpoints;
        total_bytes += BYTES_PER_SEED + 2ull * checkpoints;
    }

    printf("PASS seeds=%d bytes=%llu emitted=%u checkpoints=%u "
           "properties=steps-per-byte,out-bounds,out-zero,event-bounds,"
           "event-usage-zero,event-pressed,event-flags,event-ascii-flag,"
           "event-mods,shift-changed-by-non-shift,resync-state,"
           "resync-output,resync-letter,resync-event,diff-ascii-count,"
           "diff-ascii,diff-event-count,diff-event-usage,diff-event-ascii,"
           "diff-event-flags,diff-event-mods,diff-event-pressed,"
           "diff-mods,diff-state\n",
           SEED_COUNT, total_bytes, total_emitted, total_checkpoints);
    return 0;
}
