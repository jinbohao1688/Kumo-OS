#ifndef KEYBOARD_CORE_H
#define KEYBOARD_CORE_H

#include <stdint.h>

/* Pure PS/2 Set 1 scancode parser.
 *
 * No port I/O, no allocation, no serial output, no blocking.  The driver
 * layer owns the ring buffer and calls kbd_core_feed() once per IRQ byte.
 * Host tests compile this file directly with a normal C compiler. */

#define KBD_MOD_LSHIFT    (1u << 0)
#define KBD_MOD_RSHIFT    (1u << 1)
#define KBD_MOD_CAPS_LOCK (1u << 2)
#define KBD_MOD_CAPS_DOWN (1u << 3)

#define KBD_OUT_MAX 1   /* current ASCII-only core: at most one char/byte */

enum kbd_core_state {
    KBD_NORMAL,
    KBD_E0,
    KBD_E1_1D,
    KBD_E1_45,
    KBD_E1_E1,
    KBD_E1_9D,
    KBD_E1_C5
};

typedef struct {
    uint8_t ascii[KBD_OUT_MAX];
    int count;
} kbd_core_out_t;

void kbd_core_reset(void);

/* Feed one scancode byte.  out->count is set to 0..KBD_OUT_MAX. */
void kbd_core_feed(uint8_t sc, kbd_core_out_t *out);

uint32_t kbd_core_mods(void);
uint8_t kbd_core_state(void);

/* Total state-machine passes since kbd_core_reset().  One fed byte uses
 * 1..2 passes (the second only when an E1 mismatch redispatches it), so
 * host tests can assert bounded work per byte.  Plain counter: no I/O. */
uint32_t kbd_core_steps(void);

#endif
