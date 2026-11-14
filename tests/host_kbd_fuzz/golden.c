#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

#include "keyboard_core.h"
#include "golden.h"

static void fail_at(const char *what, int line, unsigned got, unsigned want)
{
    fprintf(stderr, "FAIL golden line=%d %s got=%u want=%u\n",
            line, what, got, want);
    exit(1);
}

#define EXPECT_MODS(want) \
    do { if (kbd_core_mods() != (uint32_t)(want)) \
        fail_at("mods", __LINE__, kbd_core_mods(), (want)); } while (0)
#define EXPECT_NO_MODS()  EXPECT_MODS(0)
#define EXPECT_NORMAL() \
    do { if (kbd_core_state() != KBD_NORMAL) \
        fail_at("state", __LINE__, kbd_core_state(), KBD_NORMAL); } while (0)

static void expect_counts(const kbd_core_out_t *out, int ascii_count,
                          int event_count, int line)
{
    if (out->ascii_count != ascii_count)
        fail_at("ascii-count", line, (unsigned)out->ascii_count,
                (unsigned)ascii_count);
    if (out->event_count != event_count)
        fail_at("event-count", line, (unsigned)out->event_count,
                (unsigned)event_count);
}

static void expect_event(const kbd_core_out_t *out, uint16_t usage,
                         int pressed, uint8_t ascii, int line)
{
    const key_event_t *ev = &out->events[0];

    expect_counts(out, ascii ? 1 : 0, 1, line);
    if (ascii && out->ascii[0] != ascii)
        fail_at("ascii-char", line, out->ascii[0], ascii);
    if (ev->usage != usage)
        fail_at("usage", line, ev->usage, usage);
    if (ev->pressed != pressed)
        fail_at("pressed", line, ev->pressed, (unsigned)pressed);
    if (ev->ascii != ascii)
        fail_at("event-ascii", line, ev->ascii, ascii);
    if (ev->flags != (ascii ? KEY_FLAG_ASCII : 0))
        fail_at("event-flags", line, ev->flags,
                ascii ? KEY_FLAG_ASCII : 0);
    if (ev->mods != (uint8_t)kbd_core_mods())
        fail_at("event-mods", line, ev->mods, kbd_core_mods());
}

/* One byte that must produce neither ASCII nor an event. */
static void none(uint8_t sc, int line)
{
    kbd_core_out_t out;

    kbd_core_feed(sc, &out);
    expect_counts(&out, 0, 0, line);
    if (kbd_core_steps() < 1)
        fail_at("steps", line, kbd_core_steps(), 1);
}

/* A make event; ascii == 0 means the event carries no character. */
static void make(uint8_t sc, uint16_t usage, uint8_t ascii, int line)
{
    kbd_core_out_t out;

    kbd_core_feed(sc, &out);
    expect_event(&out, usage, 1, ascii, line);
    if (kbd_core_steps() < 1)
        fail_at("steps", line, kbd_core_steps(), 1);
}

/* A break event always carries ascii 0. */
static void brk(uint8_t sc, uint16_t usage, int line)
{
    kbd_core_out_t out;

    kbd_core_feed(sc, &out);
    expect_event(&out, usage, 0, 0, line);
    if (kbd_core_steps() < 1)
        fail_at("steps", line, kbd_core_steps(), 1);
}

#define N(sc)              none((sc), __LINE__)
#define MAKE(sc, u, ch)    make((sc), (u), (uint8_t)(ch), __LINE__)
#define BREAK(sc, u)       brk((sc), (u), __LINE__)

/* Print Screen make = E0 2A E0 37; break = E0 B7 E0 AA.  The fake shifts
 * must neither change modifiers nor emit ASCII or events. */
static void case_print_screen(void)
{
    kbd_core_reset();
    N(0xE0); N(0x2A); N(0xE0); N(0x37);
    N(0xE0); N(0xB7); N(0xE0); N(0xAA);
    EXPECT_NO_MODS();
    EXPECT_NORMAL();
}

/* Pause = E1 1D 45 E1 9D C5, swallowed as a whole. */
static void case_pause(void)
{
    kbd_core_reset();
    N(0xE1); N(0x1D); N(0x45); N(0xE1); N(0x9D); N(0xC5);
    EXPECT_NO_MODS();
    EXPECT_NORMAL();
}

/* Keypad Enter must not submit a shell line and emits no event (the E0
 * mapping table is not extended in this commit). */
static void case_keypad_enter(void)
{
    kbd_core_reset();
    N(0xE0); N(0x1C);
    EXPECT_NO_MODS();
    EXPECT_NORMAL();
}

/* Fake Shift followed by Up: no modifier effect, no character, no event. */
static void case_fake_shift_then_up(void)
{
    kbd_core_reset();
    N(0xE0); N(0x2A); N(0xE0); N(0x48);
    EXPECT_NO_MODS();
    EXPECT_NORMAL();
}

/* Left then right Shift, release right first, then release left. */
static void case_shift_cross_lr(void)
{
    kbd_core_reset();
    MAKE(0x2A, 0xE1, 0);
    EXPECT_MODS(KBD_MOD_LSHIFT);
    MAKE(0x36, 0xE5, 0);
    EXPECT_MODS(KBD_MOD_LSHIFT | KBD_MOD_RSHIFT);
    MAKE(0x1E, 0x04, 'A');
    BREAK(0xB6, 0xE5);
    EXPECT_MODS(KBD_MOD_LSHIFT);
    MAKE(0x1E, 0x04, 'A');
    BREAK(0xAA, 0xE1);
    EXPECT_NO_MODS();
    MAKE(0x1E, 0x04, 'a');
    BREAK(0x9E, 0x04);
}

/* Right then left Shift, release left first, then release right. */
static void case_shift_cross_rl(void)
{
    kbd_core_reset();
    MAKE(0x36, 0xE5, 0);
    EXPECT_MODS(KBD_MOD_RSHIFT);
    MAKE(0x2A, 0xE1, 0);
    EXPECT_MODS(KBD_MOD_LSHIFT | KBD_MOD_RSHIFT);
    MAKE(0x1E, 0x04, 'A');
    BREAK(0xAA, 0xE1);
    EXPECT_MODS(KBD_MOD_RSHIFT);
    MAKE(0x1E, 0x04, 'A');
    BREAK(0xB6, 0xE5);
    EXPECT_NO_MODS();
    MAKE(0x1E, 0x04, 'a');
    BREAK(0x9E, 0x04);
}

/* Caps Lock affects letters only; digits/punctuation follow Shift. */
static void case_caps(void)
{
    kbd_core_reset();

    MAKE(0x3A, 0x39, 0);                       /* Caps make */
    EXPECT_MODS(KBD_MOD_CAPS_LOCK | KBD_MOD_CAPS_DOWN);
    BREAK(0xBA, 0x39);                         /* Caps break */
    EXPECT_MODS(KBD_MOD_CAPS_LOCK);

    MAKE(0x1E, 0x04, 'A');                     /* letter flips */
    MAKE(0x02, 0x1E, '1');                     /* digit unchanged */
    MAKE(0x27, 0x33, ';');                     /* punctuation unchanged */

    MAKE(0x2A, 0xE1, 0);                       /* Shift on */
    MAKE(0x1E, 0x04, 'a');                     /* Caps XOR Shift */
    MAKE(0x02, 0x1E, '!');                     /* digit follows Shift */
    MAKE(0x27, 0x33, ':');                     /* punctuation follows Shift */
    BREAK(0xAA, 0xE1);                         /* Shift off */

    MAKE(0x3A, 0x39, 0); BREAK(0xBA, 0x39);    /* Caps off */
    EXPECT_NO_MODS();
    MAKE(0x1E, 0x04, 'a');
    MAKE(0x02, 0x1E, '1');

    MAKE(0x36, 0xE5, 0);                       /* right Shift on */
    MAKE(0x02, 0x1E, '!');
    MAKE(0x27, 0x33, ':');
    BREAK(0xB6, 0xE5);
    EXPECT_NO_MODS();
}

/* Typematic resends of Caps make must toggle only once per physical press;
 * each resend still produces a pressed event. */
static void case_caps_typematic(void)
{
    kbd_core_reset();
    MAKE(0x3A, 0x39, 0);
    MAKE(0x3A, 0x39, 0);
    MAKE(0x3A, 0x39, 0);
    EXPECT_MODS(KBD_MOD_CAPS_LOCK | KBD_MOD_CAPS_DOWN);
    BREAK(0xBA, 0x39);
    MAKE(0x3A, 0x39, 0);                       /* next physical press */
    BREAK(0xBA, 0x39);
    EXPECT_NO_MODS();
}

void run_golden_tests(void)
{
    case_print_screen();
    case_pause();
    case_keypad_enter();
    case_fake_shift_then_up();
    case_shift_cross_lr();
    case_shift_cross_rl();
    case_caps();
    case_caps_typematic();
    printf("GOLDEN PASS cases=8\n");
}
