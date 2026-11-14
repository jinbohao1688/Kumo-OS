#include "ref_model.h"

/* Same public modifier bit layout as keyboard_core.h; restated here so the
 * reference does not include the implementation header. */
enum {
    REF_LSHIFT    = 1u << 0,
    REF_RSHIFT    = 1u << 1,
    REF_CAPS_LOCK = 1u << 2,
    REF_CAPS_DOWN = 1u << 3,
    REF_LCTRL     = 1u << 4,
    REF_LALT      = 1u << 6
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

static int is_letter(uint8_t sc)
{
    if (sc >= 0x10 && sc <= 0x19) return 1;
    if (sc >= 0x1E && sc <= 0x26) return 1;
    if (sc >= 0x2C && sc <= 0x32) return 1;
    return 0;
}

static int emit(uint8_t sc, ref_model_t *m, uint8_t *out)
{
    int use_shift = (m->mods & (REF_LSHIFT | REF_RSHIFT)) != 0;
    if (is_letter(sc))
        use_shift ^= (m->mods & REF_CAPS_LOCK) != 0;
    uint8_t c = use_shift ? shifted[sc] : plain[sc];
    if (!c) return 0;
    out[0] = c;
    return 1;
}

void ref_model_reset(ref_model_t *m)
{
    m->mods = 0;
    m->state = REF_NORMAL;
}

int ref_model_feed(ref_model_t *m, uint8_t sc, uint8_t *out)
{
    for (;;) {
        if (sc == 0xFA || sc == 0xFE) return 0;

        switch (m->state) {
        case REF_E0:
            m->state = REF_NORMAL;
            if (sc == 0xE0) { m->state = REF_E0; return 0; }
            if (sc == 0xE1) { m->state = REF_E1_1D; return 0; }
            if (sc == 0x35) { out[0] = '/'; return 1; }
            return 0;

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
                if (code == 0x2A) m->mods &= ~REF_LSHIFT;
                else if (code == 0x36) m->mods &= ~REF_RSHIFT;
                else if (code == 0x3A) m->mods &= ~REF_CAPS_DOWN;
                else if (code == 0x1D) m->mods &= ~REF_LCTRL;
                else if (code == 0x38) m->mods &= ~REF_LALT;
                return 0;
            }
            if (sc == 0x2A) { m->mods |= REF_LSHIFT; return 0; }
            if (sc == 0x36) { m->mods |= REF_RSHIFT; return 0; }
            if (sc == 0x1D) { m->mods |= REF_LCTRL; return 0; }
            if (sc == 0x38) { m->mods |= REF_LALT; return 0; }
            if (sc == 0x3A) {
                if (!(m->mods & REF_CAPS_DOWN)) m->mods ^= REF_CAPS_LOCK;
                m->mods |= REF_CAPS_DOWN;
                return 0;
            }
            return emit(sc, m, out);
        }

        /* E1 mismatch: drop to NORMAL and reinterpret this byte once. */
        m->state = REF_NORMAL;
    }
}
