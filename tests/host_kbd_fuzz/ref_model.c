#include "ref_model.h"

/* Same public modifier bit layout as keyboard_core.h; restated here so the
 * reference does not include the implementation header. */
enum {
    REF_LSHIFT    = 1u << 0,
    REF_RSHIFT    = 1u << 1,
    REF_CAPS_LOCK = 1u << 2,
    REF_CAPS_DOWN = 1u << 3,
    REF_LCTRL     = 1u << 4,
    REF_RCTRL     = 1u << 5,
    REF_LALT      = 1u << 6,
    REF_RALT      = 1u << 7
};

enum {
    REF_NORMAL,
    REF_E0,
    REF_E1_1D,
    REF_E1_45,
    REF_E1_E1,
    REF_E1_9D,
    REF_E1_C5
};

/* Set 1 make codes, keyed by byte so the table can be audited against a
 * scancode chart without counting slots. */
static const uint8_t plain[128] = {
    [0x01] = 27,  [0x02] = '1', [0x03] = '2', [0x04] = '3', [0x05] = '4',
    [0x06] = '5', [0x07] = '6', [0x08] = '7', [0x09] = '8', [0x0A] = '9',
    [0x0B] = '0', [0x0C] = '-', [0x0D] = '=', [0x0E] = '\b', [0x0F] = '\t',
    [0x10] = 'q', [0x11] = 'w', [0x12] = 'e', [0x13] = 'r', [0x14] = 't',
    [0x15] = 'y', [0x16] = 'u', [0x17] = 'i', [0x18] = 'o', [0x19] = 'p',
    [0x1A] = '[', [0x1B] = ']', [0x1C] = '\n',
    [0x1E] = 'a', [0x1F] = 's', [0x20] = 'd', [0x21] = 'f', [0x22] = 'g',
    [0x23] = 'h', [0x24] = 'j', [0x25] = 'k', [0x26] = 'l', [0x27] = ';',
    [0x28] = '\'', [0x29] = '`', [0x2B] = '\\',
    [0x2C] = 'z', [0x2D] = 'x', [0x2E] = 'c', [0x2F] = 'v', [0x30] = 'b',
    [0x31] = 'n', [0x32] = 'm', [0x33] = ',', [0x34] = '.', [0x35] = '/',
    [0x37] = '*', [0x39] = ' ',
};

static const uint8_t shifted[128] = {
    [0x01] = 27,  [0x02] = '!', [0x03] = '@', [0x04] = '#', [0x05] = '$',
    [0x06] = '%', [0x07] = '^', [0x08] = '&', [0x09] = '*', [0x0A] = '(',
    [0x0B] = ')', [0x0C] = '_', [0x0D] = '+', [0x0E] = '\b', [0x0F] = '\t',
    [0x10] = 'Q', [0x11] = 'W', [0x12] = 'E', [0x13] = 'R', [0x14] = 'T',
    [0x15] = 'Y', [0x16] = 'U', [0x17] = 'I', [0x18] = 'O', [0x19] = 'P',
    [0x1A] = '{', [0x1B] = '}', [0x1C] = '\n',
    [0x1E] = 'A', [0x1F] = 'S', [0x20] = 'D', [0x21] = 'F', [0x22] = 'G',
    [0x23] = 'H', [0x24] = 'J', [0x25] = 'K', [0x26] = 'L', [0x27] = ':',
    [0x28] = '"', [0x29] = '~', [0x2B] = '|',
    [0x2C] = 'Z', [0x2D] = 'X', [0x2E] = 'C', [0x2F] = 'V', [0x30] = 'B',
    [0x31] = 'N', [0x32] = 'M', [0x33] = '<', [0x34] = '>', [0x35] = '?',
    [0x37] = '*', [0x39] = ' ',
};

/* Literal Set 1 → HID Usage Page 0x07 values, transcribed from the USB HID
 * Usage Tables.  Not generated from (and not shared with) the core's map. */
static uint16_t base_usage(uint8_t sc)
{
    switch (sc) {
    case 0x01: return 0x29;   /* Esc */
    case 0x02: return 0x1E;   /* 1 */
    case 0x03: return 0x1F;   /* 2 */
    case 0x04: return 0x20;   /* 3 */
    case 0x05: return 0x21;   /* 4 */
    case 0x06: return 0x22;   /* 5 */
    case 0x07: return 0x23;   /* 6 */
    case 0x08: return 0x24;   /* 7 */
    case 0x09: return 0x25;   /* 8 */
    case 0x0A: return 0x26;   /* 9 */
    case 0x0B: return 0x27;   /* 0 */
    case 0x0C: return 0x2D;   /* - */
    case 0x0D: return 0x2E;   /* = */
    case 0x0E: return 0x2A;   /* Backspace */
    case 0x0F: return 0x2B;   /* Tab */
    case 0x10: return 0x14;   /* Q */
    case 0x11: return 0x1A;   /* W */
    case 0x12: return 0x08;   /* E */
    case 0x13: return 0x15;   /* R */
    case 0x14: return 0x17;   /* T */
    case 0x15: return 0x1C;   /* Y */
    case 0x16: return 0x18;   /* U */
    case 0x17: return 0x0C;   /* I */
    case 0x18: return 0x12;   /* O */
    case 0x19: return 0x13;   /* P */
    case 0x1A: return 0x2F;   /* [ */
    case 0x1B: return 0x30;   /* ] */
    case 0x1C: return 0x28;   /* Enter */
    case 0x1D: return 0xE0;   /* left Ctrl */
    case 0x1E: return 0x04;   /* A */
    case 0x1F: return 0x16;   /* S */
    case 0x20: return 0x07;   /* D */
    case 0x21: return 0x09;   /* F */
    case 0x22: return 0x0A;   /* G */
    case 0x23: return 0x0B;   /* H */
    case 0x24: return 0x0D;   /* J */
    case 0x25: return 0x0E;   /* K */
    case 0x26: return 0x0F;   /* L */
    case 0x27: return 0x33;   /* ; */
    case 0x28: return 0x34;   /* ' */
    case 0x29: return 0x35;   /* ` */
    case 0x2A: return 0xE1;   /* left Shift */
    case 0x2B: return 0x31;   /* \ */
    case 0x2C: return 0x1D;   /* Z */
    case 0x2D: return 0x1B;   /* X */
    case 0x2E: return 0x06;   /* C */
    case 0x2F: return 0x19;   /* V */
    case 0x30: return 0x05;   /* B */
    case 0x31: return 0x11;   /* N */
    case 0x32: return 0x10;   /* M */
    case 0x33: return 0x36;   /* , */
    case 0x34: return 0x37;   /* . */
    case 0x35: return 0x38;   /* / */
    case 0x36: return 0xE5;   /* right Shift */
    case 0x37: return 0x55;   /* keypad * */
    case 0x38: return 0xE2;   /* left Alt */
    case 0x39: return 0x2C;   /* Space */
    case 0x3A: return 0x39;   /* Caps Lock */
    default:   return 0;
    }
}

/* Extended codes, literals from USB HID Usage Tables (page 0x07). */
static uint16_t ext_usage(uint8_t code)
{
    switch (code) {
    case 0x1C: return 0x58;   /* keypad Enter */
    case 0x1D: return 0xE4;   /* right Ctrl */
    case 0x35: return 0x54;   /* keypad / */
    case 0x37: return 0x46;   /* Print Screen */
    case 0x38: return 0xE6;   /* right Alt */
    case 0x47: return 0x4A;   /* Home */
    case 0x48: return 0x52;   /* Up */
    case 0x49: return 0x4B;   /* Page Up */
    case 0x4B: return 0x50;   /* Left */
    case 0x4D: return 0x4F;   /* Right */
    case 0x4F: return 0x4D;   /* End */
    case 0x50: return 0x51;   /* Down */
    case 0x51: return 0x4E;   /* Page Down */
    case 0x52: return 0x49;   /* Insert */
    case 0x53: return 0x4C;   /* Delete */
    case 0x5B: return 0xE3;   /* left GUI */
    case 0x5C: return 0xE7;   /* right GUI */
    case 0x5D: return 0x65;   /* Menu */
    default:   return 0;
    }
}

static int is_letter(uint8_t sc)
{
    if (sc >= 0x10 && sc <= 0x19) return 1;
    if (sc >= 0x1E && sc <= 0x26) return 1;
    if (sc >= 0x2C && sc <= 0x32) return 1;
    return 0;
}

static int emit(ref_model_t *m, uint16_t usage, uint8_t ascii,
                uint8_t pressed, ref_event_t *ev)
{
    if (!usage) return 0;
    ev->usage = usage;
    ev->ascii = ascii;
    ev->flags = ascii ? REF_FLAG_ASCII : 0;
    ev->mods = (uint8_t)m->mods;
    ev->pressed = pressed;
    return 1;
}

static uint8_t ascii_for(const ref_model_t *m, uint8_t sc)
{
    int use_shift = (m->mods & (REF_LSHIFT | REF_RSHIFT)) != 0;
    if (is_letter(sc))
        use_shift ^= (m->mods & REF_CAPS_LOCK) != 0;
    return use_shift ? shifted[sc] : plain[sc];
}

void ref_model_reset(ref_model_t *m)
{
    m->mods = 0;
    m->state = REF_NORMAL;
}

int ref_model_feed(ref_model_t *m, uint8_t sc, uint8_t *ascii,
                   ref_event_t *ev)
{
    *ascii = 0;

    for (;;) {
        if (sc == 0xFA || sc == 0xFE) return 0;

        switch (m->state) {
        case REF_E0: {
            uint8_t code;
            uint8_t pressed;
            uint16_t usage;
            uint8_t a = 0;

            m->state = REF_NORMAL;
            if (sc == 0xE0) { m->state = REF_E0; return 0; }
            if (sc == 0xE1) { m->state = REF_E1_1D; return 0; }

            code = sc & 0x7F;
            pressed = (sc & 0x80) ? 0 : 1;

            if (code == 0x2A || code == 0x36) return 0;  /* fake Shift */

            if (code == 0x1D) {
                if (pressed) m->mods |= REF_RCTRL;
                else         m->mods &= ~REF_RCTRL;
            } else if (code == 0x38) {
                if (pressed) m->mods |= REF_RALT;
                else         m->mods &= ~REF_RALT;
            }

            usage = ext_usage(code);
            if (!usage) return 0;                        /* unknown extended */

            if (code == 0x35 && pressed) {
                a = '/';
                *ascii = a;
            }
            return emit(m, usage, a, pressed, ev);
        }

        case REF_E1_1D:
            if (sc == 0x1D) { m->state = REF_E1_45; return 0; }
            break;
        case REF_E1_45:
            if (sc == 0x45) { m->state = REF_E1_E1; return 0; }
            break;
        case REF_E1_E1:
            if (sc == 0xE1) { m->state = REF_E1_9D; return 0; }
            break;
        case REF_E1_9D:
            if (sc == 0x9D) { m->state = REF_E1_C5; return 0; }
            break;
        case REF_E1_C5:
            if (sc == 0xC5) { m->state = REF_NORMAL; return 0; }
            break;

        case REF_NORMAL:
        default:
            if (sc == 0xE0) { m->state = REF_E0; return 0; }
            if (sc == 0xE1) { m->state = REF_E1_1D; return 0; }
            if (sc & 0x80) {
                uint8_t code = sc & 0x7F;
                if (code == 0x2A)      m->mods &= ~REF_LSHIFT;
                else if (code == 0x36) m->mods &= ~REF_RSHIFT;
                else if (code == 0x1D) m->mods &= ~REF_LCTRL;
                else if (code == 0x38) m->mods &= ~REF_LALT;
                else if (code == 0x3A) m->mods &= ~REF_CAPS_DOWN;
                return emit(m, base_usage(code), 0, 0, ev);
            }
            if (sc == 0x2A) { m->mods |= REF_LSHIFT; return emit(m, 0xE1, 0, 1, ev); }
            if (sc == 0x36) { m->mods |= REF_RSHIFT; return emit(m, 0xE5, 0, 1, ev); }
            if (sc == 0x1D) { m->mods |= REF_LCTRL;  return emit(m, 0xE0, 0, 1, ev); }
            if (sc == 0x38) { m->mods |= REF_LALT;   return emit(m, 0xE2, 0, 1, ev); }
            if (sc == 0x3A) {
                if (!(m->mods & REF_CAPS_DOWN)) m->mods ^= REF_CAPS_LOCK;
                m->mods |= REF_CAPS_DOWN;
                return emit(m, 0x39, 0, 1, ev);
            }
            {
                uint8_t a = ascii_for(m, sc);
                *ascii = a;
                return emit(m, base_usage(sc), a, 1, ev);
            }
        }

        /* E1 mismatch: drop to NORMAL and reinterpret this byte once. */
        m->state = REF_NORMAL;
    }
}
