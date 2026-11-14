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

#define N(sc)      golden_feed((sc), 0, 0, __LINE__)
#define C(sc, ch)  golden_feed((sc), 1, (uint8_t)(ch), __LINE__)

#define EXPECT_MODS(want) \
    do { if (kbd_core_mods() != (uint32_t)(want)) \
        fail_at("mods", __LINE__, kbd_core_mods(), (want)); } while (0)
#define EXPECT_NO_MODS()  EXPECT_MODS(0)
#define EXPECT_NORMAL() \
    do { if (kbd_core_state() != KBD_NORMAL) \
        fail_at("state", __LINE__, kbd_core_state(), KBD_NORMAL); } while (0)

static void golden_feed(uint8_t sc, int want_count, uint8_t want_char, int line)
{
    kbd_core_out_t out;

    kbd_core_feed(sc, &out);
    if (out.count != want_count)
        fail_at("output-count", line, (unsigned)out.count, (unsigned)want_count);
    if (want_count && out.ascii[0] != want_char)
        fail_at("output-char", line, out.ascii[0], want_char);
    if (kbd_core_steps() < 1)
        fail_at("steps", line, kbd_core_steps(), 1);
}

/* Print Screen make = E0 2A E0 37; break = E0 B7 E0 AA.  The fake shifts
 * must neither change modifiers nor emit anything. */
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

/* Keypad Enter must not submit a shell line (no '\n'). */
static void case_keypad_enter(void)
{
    kbd_core_reset();
    N(0xE0); N(0x1C);
    EXPECT_NO_MODS();
    EXPECT_NORMAL();
}

/* Fake Shift followed by Up: no modifier effect, no character. */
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
    N(0x2A);
    EXPECT_MODS(KBD_MOD_LSHIFT);
    N(0x36);
    EXPECT_MODS(KBD_MOD_LSHIFT | KBD_MOD_RSHIFT);
    C(0x1E, 'A');
    N(0xB6);
    EXPECT_MODS(KBD_MOD_LSHIFT);
    C(0x1E, 'A');
    N(0xAA);
    EXPECT_NO_MODS();
    C(0x1E, 'a');
}

/* Right then left Shift, release left first, then release right. */
static void case_shift_cross_rl(void)
{
    kbd_core_reset();
    N(0x36);
    EXPECT_MODS(KBD_MOD_RSHIFT);
    N(0x2A);
    EXPECT_MODS(KBD_MOD_LSHIFT | KBD_MOD_RSHIFT);
    C(0x1E, 'A');
    N(0xAA);
    EXPECT_MODS(KBD_MOD_RSHIFT);
    C(0x1E, 'A');
    N(0xB6);
    EXPECT_NO_MODS();
    C(0x1E, 'a');
}

/* Caps Lock affects letters only; digits/punctuation follow Shift. */
static void case_caps(void)
{
    kbd_core_reset();

    N(0x3A);                                   /* Caps make */
    EXPECT_MODS(KBD_MOD_CAPS_LOCK | KBD_MOD_CAPS_DOWN);
    N(0xBA);                                   /* Caps break */
    EXPECT_MODS(KBD_MOD_CAPS_LOCK);

    C(0x1E, 'A');                              /* letter flips */
    C(0x02, '1');                              /* digit unchanged */
    C(0x27, ';');                              /* punctuation unchanged */

    N(0x2A);                                   /* Shift on */
    C(0x1E, 'a');                              /* Caps XOR Shift */
    C(0x02, '!');                              /* digit follows Shift */
    C(0x27, ':');                              /* punctuation follows Shift */
    N(0xAA);                                   /* Shift off */

    N(0x3A); N(0xBA);                          /* Caps off */
    EXPECT_NO_MODS();
    C(0x1E, 'a');
    C(0x02, '1');

    N(0x36);                                   /* right Shift on */
    C(0x02, '!');
    C(0x27, ':');
    N(0xB6);
    EXPECT_NO_MODS();
}

/* Typematic resends of Caps make must toggle only once per physical press. */
static void case_caps_typematic(void)
{
    kbd_core_reset();
    N(0x3A);
    N(0x3A);                                   /* repeat make while held */
    N(0x3A);
    EXPECT_MODS(KBD_MOD_CAPS_LOCK | KBD_MOD_CAPS_DOWN);
    N(0xBA);
    N(0x3A);                                   /* next physical press */
    N(0xBA);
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
