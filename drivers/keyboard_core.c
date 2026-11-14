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
    if (c != 0 && out->count < KBD_OUT_MAX)
        out->ascii[out->count++] = c;
}

static void kbd_make(uint8_t sc, kbd_core_out_t *out)
{
    if (sc == 0x2A) { mod_state |= KBD_MOD_LSHIFT; return; }
    if (sc == 0x36) { mod_state |= KBD_MOD_RSHIFT; return; }
    if (sc == 0x3A) {
        /* Typematic resends make codes; toggle only once per press, gated
         * by the break code clearing KBD_MOD_CAPS_DOWN. */
        if (!(mod_state & KBD_MOD_CAPS_DOWN))
            mod_state ^= KBD_MOD_CAPS_LOCK;
        mod_state |= KBD_MOD_CAPS_DOWN;
        return;
    }

    int shifted = shift_down();
    if (sc_is_letter(sc))
        shifted ^= (mod_state & KBD_MOD_CAPS_LOCK) != 0;
    uint8_t ascii = shifted ? scancode_ascii_shift[sc] : scancode_ascii[sc];
    emit_char(out, ascii);
}

static void kbd_break(uint8_t sc)
{
    if (sc == 0x2A)      mod_state &= ~KBD_MOD_LSHIFT;
    else if (sc == 0x36) mod_state &= ~KBD_MOD_RSHIFT;
    else if (sc == 0x3A) mod_state &= ~KBD_MOD_CAPS_DOWN;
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

    out->count = 0;

    while (redispatch) {
        redispatch = 0;
        step_count++;

        /* Controller replies can appear in any state. */
        if (sc == 0xFA || sc == 0xFE) return;

        switch (parser_state) {
        case KBD_E0:
            parser_state = KBD_NORMAL;
            if (sc == 0xE0) { parser_state = KBD_E0; return; }    /* restarts prefix */
            if (sc == 0xE1) { parser_state = KBD_E1_1D; return; }
            if (sc == 0x35) { emit_char(out, '/'); return; }      /* keypad / */
            /* Fake shift, keypad Enter, arrows and every other extended
             * key: no character, no modifier change. */
            return;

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
            if (sc & 0x80) kbd_break(sc & 0x7F);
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
