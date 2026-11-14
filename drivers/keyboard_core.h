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
#define KBD_MOD_LCTRL     (1u << 4)
#define KBD_MOD_RCTRL     (1u << 5)
#define KBD_MOD_LALT      (1u << 6)
#define KBD_MOD_RALT      (1u << 7)

/* USB HID Usage Page 0x07 IDs used by GUI key consumers.  Declared here so
 * the driver tables, wm/textbox_model.c and the host tests share one
 * definition instead of mirroring numeric literals. */
#define KBD_USAGE_ESCAPE    0x29
#define KBD_USAGE_ENTER     0x28
#define KBD_USAGE_BACKSPACE 0x2A
#define KBD_USAGE_TAB       0x2B
#define KBD_USAGE_HOME      0x4A
#define KBD_USAGE_DELETE    0x4C
#define KBD_USAGE_END       0x4D
#define KBD_USAGE_RIGHT     0x4F
#define KBD_USAGE_LEFT      0x50
#define KBD_USAGE_DOWN      0x51
#define KBD_USAGE_UP        0x52

#define KBD_OUT_MAX         1   /* ASCII channel: at most one char/byte */
#define KBD_OUT_MAX_EVENTS  1   /* key events: at most one event/byte */

#define KEY_FLAG_ASCII (1u << 0)

typedef struct {
    uint16_t usage;     /* USB HID Usage Page 0x07 usage ID */
    uint8_t  ascii;     /* 0 = event carries no printable ASCII */
    uint8_t  mods;      /* KBD_MOD_* bitmap at event time */
    uint8_t  flags;     /* KEY_FLAG_* */
    uint8_t  pressed;   /* 1 = make, 0 = break */
} key_event_t;

_Static_assert(sizeof(key_event_t) == 6,
               "key_event_t layout changed; update event ring capacity math");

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
    key_event_t events[KBD_OUT_MAX_EVENTS];
    int event_count;
    uint8_t ascii[KBD_OUT_MAX];
    int ascii_count;
} kbd_core_out_t;

void kbd_core_reset(void);

/* Feed one scancode byte.  Sets out->ascii_count to 0..KBD_OUT_MAX and
 * out->event_count to 0..KBD_OUT_MAX_EVENTS. */
void kbd_core_feed(uint8_t sc, kbd_core_out_t *out);

uint32_t kbd_core_mods(void);
uint8_t kbd_core_state(void);

/* Total state-machine passes since kbd_core_reset().  One fed byte uses
 * 1..2 passes (the second only when an E1 mismatch redispatches it), so
 * host tests can assert bounded work per byte.  Plain counter: no I/O. */
uint32_t kbd_core_steps(void);

#endif
