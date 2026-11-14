#ifndef REF_MODEL_H
#define REF_MODEL_H

#include <stdint.h>

/* Independent reference model for the Set 1 parser.
 *
 * Deliberately written from the specification rather than copied from
 * keyboard_core.c: sparse designated-initializer ASCII tables, a literal
 * switch for HID usages, and its own state layout.  Differential testing
 * compares ASCII, modifier bits, parser state and the full event payload
 * (usage, ascii, flags, mods, pressed) against the kernel core. */

typedef struct {
    uint32_t mods;
    int state;
} ref_model_t;

typedef struct {
    uint16_t usage;
    uint8_t  ascii;
    uint8_t  flags;
    uint8_t  mods;
    uint8_t  pressed;
} ref_event_t;

#define REF_FLAG_ASCII (1u << 0)

void ref_model_reset(ref_model_t *m);

/* Returns the number of events emitted (0 or 1).  *ascii receives the
 * ASCII-channel character, or 0 when the byte emits none. */
int ref_model_feed(ref_model_t *m, uint8_t sc, uint8_t *ascii,
                   ref_event_t *ev);

#endif
