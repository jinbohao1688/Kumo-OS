#ifndef REF_MODEL_H
#define REF_MODEL_H

#include <stdint.h>

/* Independent reference model for the Set 1 parser.
 *
 * Deliberately written from the specification rather than copied from
 * keyboard_core.c: sparse designated-initializer tables and its own state
 * layout.  Differential testing compares this against the kernel core byte
 * for byte (ASCII output, modifier bits, parser state). */

typedef struct {
    uint32_t mods;
    int state;
} ref_model_t;

void ref_model_reset(ref_model_t *m);

/* Returns the number of ASCII bytes emitted (0 or 1). */
int ref_model_feed(ref_model_t *m, uint8_t sc, uint8_t *out);

#endif
