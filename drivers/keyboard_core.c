#include "keyboard_core.h"

/* ── Scancode → ASCII (Set 1) ──
 * The 8042 is left at its BIOS default with translation enabled, so the
 * Set 2 codes a keyboard sends arrive at port 0x60 already converted to
 * Set 1.  Index 0..127.  Entry 0 = "no mapping". */
static const uint8_t scancode_ascii[128] = {
    0,   27,  '1', '2', '3', '4', '5', '6', '7', '8', '9', '0',
    '-', '=', '\b','\t','q', 'w', 'e', 'r', 't', 'y', 'u', 'i',
    'o', 'p', '[', ']', '\n',0,   'a', 's', 'd', 'f', 'g', 'h',
    'j', 'k', 'l', ';', '\'','`', 0,   '\\','z', 'x', 'c', 'v',
    'b', 'n', 'm', ',', '.', '/', 0,   '*', 0,   ' ', 0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,
};

static const uint8_t scancode_ascii_shift[128] = {
    0,   27,  '!', '@', '#', '$', '%', '^', '&', '*', '(', ')',
    '_', '+', '\b','\t','Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I',
    'O', 'P', '{', '}', '\n',0,   'A', 'S', 'D', 'F', 'G', 'H',
    'J', 'K', 'L', ':', '"', '~', 0,   '|', 'Z', 'X', 'C', 'V',
    'B', 'N', 'M', '<', '>', '?', 0,   '*', 0,   ' ', 0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,
};

/* ── Scancode → HID usage (page 0x07) ──
 * Covers the base keys that already have an ASCII mapping, plus Caps Lock
 * and the Shift/Ctrl/Alt make codes.  Extended (0xE0) usages are added in
 * the next commit; unmapped codes emit no event. */
static const uint16_t scancode_usage[128] = {
    [0x01] = 0x29, [0x02] = 0x1E, [0x03] = 0x1F, [0x04] = 0x20,
    [0x05] = 0x21, [0x06] = 0x22, [0x07] = 0x23, [0x08] = 0x24,
    [0x09] = 0x25, [0x0A] = 0x26, [0x0B] = 0x27, [0x0C] = 0x2D,
    [0x0D] = 0x2E, [0x0E] = KBD_USAGE_BACKSPACE,
    [0x0F] = KBD_USAGE_TAB, [0x10] = 0x14,
    [0x11] = 0x1A, [0x12] = 0x08, [0x13] = 0x15, [0x14] = 0x17,
    [0x15] = 0x1C, [0x16] = 0x18, [0x17] = 0x0C, [0x18] = 0x12,
    [0x19] = 0x13, [0x1A] = 0x2F, [0x1B] = 0x30, [0x1C] = KBD_USAGE_ENTER,
    [0x1D] = 0xE0, [0x1E] = 0x04, [0x1F] = 0x16, [0x20] = 0x07,
    [0x21] = 0x09, [0x22] = 0x0A, [0x23] = 0x0B, [0x24] = 0x0D,
    [0x25] = 0x0E, [0x26] = 0x0F, [0x27] = 0x33, [0x28] = 0x34,
    [0x29] = 0x35, [0x2A] = 0xE1, [0x2B] = 0x31, [0x2C] = 0x1D,
    [0x2D] = 0x1B, [0x2E] = 0x06, [0x2F] = 0x19, [0x30] = 0x05,
    [0x31] = 0x11, [0x32] = 0x10, [0x33] = 0x36, [0x34] = 0x37,
    [0x35] = 0x38, [0x36] = 0xE5, [0x37] = 0x55, [0x38] = 0xE2,
    [0x39] = 0x2C, [0x3A] = 0x39,
};

/* ── Extended (0xE0) scancode → HID usage ──
 * Fake shifts (0x2A/0x36) are handled before this table; unknown codes
 * return 0 and are swallowed. */
static const uint16_t ext_usage[128] = {
    [0x1C] = 0x58,   /* keypad Enter */
    [0x1D] = 0xE4,   /* right Ctrl */
    [0x35] = 0x54,   /* keypad / */
    [0x37] = 0x46,   /* Print Screen */
    [0x38] = 0xE6,   /* right Alt */
    [0x47] = KBD_USAGE_HOME,
    [0x48] = KBD_USAGE_UP,
    [0x49] = 0x4B,   /* Page Up */
    [0x4B] = KBD_USAGE_LEFT,
    [0x4D] = KBD_USAGE_RIGHT,
    [0x4F] = KBD_USAGE_END,
    [0x50] = KBD_USAGE_DOWN,
    [0x51] = 0x4E,   /* Page Down */
    [0x52] = 0x49,   /* Insert */
    [0x53] = KBD_USAGE_DELETE,
    [0x5B] = 0xE3,   /* left GUI */
    [0x5C] = 0xE7,   /* right GUI */
    [0x5D] = 0x65,   /* Menu */
};

static uint32_t mod_state;
static uint8_t  parser_state;
static uint32_t step_count;

static inline int shift_down(void)
{
    return (mod_state & (KBD_MOD_LSHIFT | KBD_MOD_RSHIFT)) != 0;
}

/* Caps Lock only affects letter keys; digits and punctuation follow Shift. */
static int sc_is_letter(uint8_t sc)
{
    return (sc >= 0x10 && sc <= 0x19) ||
           (sc >= 0x1E && sc <= 0x26) ||
           (sc >= 0x2C && sc <= 0x32);
}

static void emit_char(kbd_core_out_t *out, uint8_t c)
{
    if (c != 0 && out->ascii_count < KBD_OUT_MAX)
        out->ascii[out->ascii_count++] = c;
}

/* Modifier bits are already updated when this is called, so ev->mods is the
 * bitmap "at event time" including the key's own effect. */
static void emit_event(kbd_core_out_t *out, uint16_t usage, uint8_t ascii,
                       uint8_t pressed)
{
    key_event_t *ev;

    if (usage == 0 || out->event_count >= KBD_OUT_MAX_EVENTS)
        return;
    ev = &out->events[out->event_count++];
    ev->usage = usage;
    ev->ascii = ascii;
    ev->mods = (uint8_t)mod_state;
    ev->flags = ascii ? KEY_FLAG_ASCII : 0;
    ev->pressed = pressed;
}

static void kbd_make(uint8_t sc, kbd_core_out_t *out)
{
    if (sc == 0x2A) {
        mod_state |= KBD_MOD_LSHIFT;
        emit_event(out, 0xE1, 0, 1);
        return;
    }
    if (sc == 0x36) {
        mod_state |= KBD_MOD_RSHIFT;
        emit_event(out, 0xE5, 0, 1);
        return;
    }
    if (sc == 0x1D) {
        mod_state |= KBD_MOD_LCTRL;
        emit_event(out, 0xE0, 0, 1);
        return;
    }
    if (sc == 0x38) {
        mod_state |= KBD_MOD_LALT;
        emit_event(out, 0xE2, 0, 1);
        return;
    }
    if (sc == 0x3A) {
        /* Typematic resends make codes; toggle only once per press, gated
         * by the break code clearing KBD_MOD_CAPS_DOWN. */
        if (!(mod_state & KBD_MOD_CAPS_DOWN))
            mod_state ^= KBD_MOD_CAPS_LOCK;
        mod_state |= KBD_MOD_CAPS_DOWN;
        emit_event(out, 0x39, 0, 1);
        return;
    }

    int shifted = shift_down();
    if (sc_is_letter(sc))
        shifted ^= (mod_state & KBD_MOD_CAPS_LOCK) != 0;
    uint8_t ascii = shifted ? scancode_ascii_shift[sc] : scancode_ascii[sc];
    emit_char(out, ascii);
    emit_event(out, scancode_usage[sc], ascii, 1);
}

static void kbd_break(uint8_t sc, kbd_core_out_t *out)
{
    if (sc == 0x2A) {
        mod_state &= ~KBD_MOD_LSHIFT;
        emit_event(out, 0xE1, 0, 0);
    } else if (sc == 0x36) {
        mod_state &= ~KBD_MOD_RSHIFT;
        emit_event(out, 0xE5, 0, 0);
    } else if (sc == 0x1D) {
        mod_state &= ~KBD_MOD_LCTRL;
        emit_event(out, 0xE0, 0, 0);
    } else if (sc == 0x38) {
        mod_state &= ~KBD_MOD_LALT;
        emit_event(out, 0xE2, 0, 0);
    } else if (sc == 0x3A) {
        mod_state &= ~KBD_MOD_CAPS_DOWN;
        emit_event(out, 0x39, 0, 0);
    } else {
        emit_event(out, scancode_usage[sc], 0, 0);
    }
}

void kbd_core_reset(void)
{
    mod_state = 0;
    parser_state = KBD_NORMAL;
    step_count = 0;
}

void kbd_core_feed(uint8_t sc, kbd_core_out_t *out)
{
    int redispatch = 1;

    out->ascii_count = 0;
    out->event_count = 0;

    while (redispatch) {
        redispatch = 0;
        step_count++;

        /* Controller replies can appear in any state. */
        if (sc == 0xFA || sc == 0xFE) return;

        switch (parser_state) {
        case KBD_E0: {
            uint8_t code;
            uint8_t pressed;
            uint16_t usage;
            uint8_t ascii = 0;

            parser_state = KBD_NORMAL;
            if (sc == 0xE0) { parser_state = KBD_E0; return; }    /* restarts prefix */
            if (sc == 0xE1) { parser_state = KBD_E1_1D; return; }

            code = sc & 0x7F;
            pressed = (sc & 0x80) ? 0 : 1;

            /* Fake Shift from Print/Pause sequences: no event, no mods. */
            if (code == 0x2A || code == 0x36) return;

            if (code == 0x1D) {
                if (pressed) mod_state |= KBD_MOD_RCTRL;
                else         mod_state &= ~KBD_MOD_RCTRL;
            } else if (code == 0x38) {
                if (pressed) mod_state |= KBD_MOD_RALT;
                else         mod_state &= ~KBD_MOD_RALT;
            }

            usage = ext_usage[code];
            if (usage == 0) return;   /* unknown extended code: swallow */

            if (code == 0x35 && pressed) {   /* keypad / still feeds ASCII */
                ascii = '/';
                emit_char(out, ascii);
            }
            emit_event(out, usage, ascii, pressed);
            return;
        }

        case KBD_E1_1D:
            if (sc == 0x1D) { parser_state = KBD_E1_45; return; }
            parser_state = KBD_NORMAL;
            redispatch = 1;
            break;
        case KBD_E1_45:
            if (sc == 0x45) { parser_state = KBD_E1_E1; return; }
            parser_state = KBD_NORMAL;
            redispatch = 1;
            break;
        case KBD_E1_E1:
            if (sc == 0xE1) { parser_state = KBD_E1_9D; return; }
            parser_state = KBD_NORMAL;
            redispatch = 1;
            break;
        case KBD_E1_9D:
            if (sc == 0x9D) { parser_state = KBD_E1_C5; return; }
            parser_state = KBD_NORMAL;
            redispatch = 1;
            break;
        case KBD_E1_C5:
            parser_state = KBD_NORMAL;
            if (sc == 0xC5) return;
            redispatch = 1;
            break;

        case KBD_NORMAL:
        default:
            if (sc == 0xE0) { parser_state = KBD_E0; return; }
            if (sc == 0xE1) { parser_state = KBD_E1_1D; return; }
            if (sc & 0x80) kbd_break(sc & 0x7F, out);
            else           kbd_make(sc, out);
            return;
        }
    }
}

uint32_t kbd_core_mods(void)
{
    return mod_state;
}

uint8_t kbd_core_state(void)
{
    return parser_state;
}

uint32_t kbd_core_steps(void)
{
    return step_count;
}
