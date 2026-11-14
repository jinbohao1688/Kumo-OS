#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "textbox_model.h"
#include "golden.h"

/* HID usage page 0x07 (page 0x07) values used below. */
#define U_A         0x04
#define U_B         0x05
#define U_C         0x06
#define U_ENTER     0x28
#define U_BACKSPACE 0x2A
#define U_TAB       0x2B
#define U_HOME      0x4A
#define U_DELETE    0x4C
#define U_END       0x4D
#define U_RIGHT     0x4F
#define U_LEFT      0x50
#define U_UP        0x52

static void fail(const char *what, int line, long got, long want)
{
    fprintf(stderr, "FAIL golden line=%d %s got=%ld want=%ld\n",
            line, what, got, want);
    exit(1);
}

#define EXPECT(what, got, want) \
    do { if ((long)(got) != (long)(want)) \
        fail(what, __LINE__, (long)(got), (long)(want)); } while (0)

static void check(const textbox_model_t *tb, const char *want_buf,
                  uint16_t want_len, uint16_t want_caret,
                  uint16_t want_scroll, uint32_t want_drops, int line)
{
    if (strcmp(tb->buf, want_buf) != 0) {
        fprintf(stderr, "FAIL golden line=%d buf got=\"%s\" want=\"%s\"\n",
                line, tb->buf, want_buf);
        exit(1);
    }
    EXPECT("len", tb->len, want_len);
    EXPECT("caret", tb->caret, want_caret);
    EXPECT("scroll", tb->scroll, want_scroll);
    EXPECT("full_drops", tb->full_drops, want_drops);
}

/* Feed one make (or break) event with no modifiers. */
static void ev(textbox_model_t *tb, uint16_t usage, uint8_t ascii,
               uint8_t pressed, uint16_t width)
{
    textbox_model_handle_event(tb, usage, ascii, 0, pressed, width);
}

static void test_insert_sequence(void)
{
    textbox_model_t tb;

    textbox_model_init(&tb);
    ev(&tb, U_A, 'a', 1, 0);
    ev(&tb, U_B, 'b', 1, 0);
    ev(&tb, U_C, 'c', 1, 0);
    check(&tb, "abc", 3, 3, 3, 0, __LINE__);
}

static void test_middle_insert(void)
{
    textbox_model_t tb;

    textbox_model_init(&tb);
    ev(&tb, U_A, 'a', 1, 0);
    ev(&tb, U_C, 'c', 1, 0);
    ev(&tb, U_LEFT, 0, 1, 0);
    check(&tb, "ac", 2, 1, 1, 0, __LINE__);
    ev(&tb, U_B, 'b', 1, 0);
    check(&tb, "abc", 3, 2, 2, 0, __LINE__);
}

static void test_backspace_at_line_start(void)
{
    textbox_model_t tb;

    textbox_model_init(&tb);
    ev(&tb, U_A, 'a', 1, 0);
    ev(&tb, U_B, 'b', 1, 0);
    ev(&tb, U_C, 'c', 1, 0);
    ev(&tb, U_HOME, 0, 1, 0);
    check(&tb, "abc", 3, 0, 0, 0, __LINE__);
    ev(&tb, U_BACKSPACE, 0x08, 1, 0);
    check(&tb, "abc", 3, 0, 0, 0, __LINE__);
}

static void test_delete_at_line_end(void)
{
    textbox_model_t tb;

    textbox_model_init(&tb);
    ev(&tb, U_A, 'a', 1, 0);
    ev(&tb, U_B, 'b', 1, 0);
    ev(&tb, U_C, 'c', 1, 0);
    ev(&tb, U_END, 0, 1, 0);
    check(&tb, "abc", 3, 3, 3, 0, __LINE__);
    ev(&tb, U_DELETE, 0, 1, 0);
    check(&tb, "abc", 3, 3, 3, 0, __LINE__);
}

static void test_left_right_bounds(void)
{
    textbox_model_t tb;

    textbox_model_init(&tb);
    ev(&tb, U_LEFT, 0, 1, 0);
    check(&tb, "", 0, 0, 0, 0, __LINE__);
    ev(&tb, U_RIGHT, 0, 1, 0);
    check(&tb, "", 0, 0, 0, 0, __LINE__);

    ev(&tb, U_A, 'a', 1, 0);
    ev(&tb, U_B, 'b', 1, 0);
    ev(&tb, U_RIGHT, 0, 1, 0);
    check(&tb, "ab", 2, 2, 2, 0, __LINE__);
    ev(&tb, U_LEFT, 0, 1, 0);
    ev(&tb, U_LEFT, 0, 1, 0);
    ev(&tb, U_LEFT, 0, 1, 0);
    check(&tb, "ab", 2, 0, 0, 0, __LINE__);
}

static void test_home_end(void)
{
    textbox_model_t tb;

    textbox_model_init(&tb);
    ev(&tb, U_A, 'a', 1, 0);
    ev(&tb, U_B, 'b', 1, 0);
    ev(&tb, U_C, 'c', 1, 0);
    ev(&tb, U_HOME, 0, 1, 0);
    check(&tb, "abc", 3, 0, 0, 0, __LINE__);
    ev(&tb, U_C, 'X', 1, 0);
    check(&tb, "Xabc", 4, 1, 1, 0, __LINE__);
    ev(&tb, U_END, 0, 1, 0);
    check(&tb, "Xabc", 4, 4, 4, 0, __LINE__);
}

static void test_mid_delete(void)
{
    textbox_model_t tb;

    textbox_model_init(&tb);
    ev(&tb, U_A, 'a', 1, 0);
    ev(&tb, U_B, 'b', 1, 0);
    ev(&tb, U_C, 'c', 1, 0);
    ev(&tb, U_LEFT, 0, 1, 0);
    ev(&tb, U_LEFT, 0, 1, 0);
    check(&tb, "abc", 3, 1, 1, 0, __LINE__);
    ev(&tb, U_DELETE, 0, 1, 0);
    check(&tb, "ac", 2, 1, 1, 0, __LINE__);
}

static void test_full_buffer(void)
{
    textbox_model_t tb;

    textbox_model_init(&tb);
    for (int i = 0; i < TEXTBOX_MODEL_CAPACITY; i++)
        ev(&tb, U_A, 'a', 1, 0);
    check(&tb,
          "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
          "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
          "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
          "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
          TEXTBOX_MODEL_CAPACITY, TEXTBOX_MODEL_CAPACITY,
          TEXTBOX_MODEL_CAPACITY, 0, __LINE__);

    ev(&tb, U_B, 'b', 1, 0);
    check(&tb,
          "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
          "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
          "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
          "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
          TEXTBOX_MODEL_CAPACITY, TEXTBOX_MODEL_CAPACITY,
          TEXTBOX_MODEL_CAPACITY, 1, __LINE__);

    /* Every rejected insert counts: 20 extra chars -> full_drops == 20. */
    for (int i = 0; i < 19; i++)
        ev(&tb, U_B, 'b', 1, 0);
    check(&tb,
          "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
          "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
          "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
          "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
          TEXTBOX_MODEL_CAPACITY, TEXTBOX_MODEL_CAPACITY,
          TEXTBOX_MODEL_CAPACITY, 20, __LINE__);
}

static void test_enter_no_op(void)
{
    textbox_model_t tb;

    textbox_model_init(&tb);
    ev(&tb, U_A, 'x', 1, 0);
    ev(&tb, U_ENTER, '\r', 1, 0);
    check(&tb, "x", 1, 1, 1, 0, __LINE__);
    /* Enter's ASCII field is never inserted even when it is printable. */
    ev(&tb, U_ENTER, 'E', 1, 0);
    check(&tb, "x", 1, 1, 1, 0, __LINE__);
}

static void test_ctrl_alt_suppressed(void)
{
    textbox_model_t tb;

    textbox_model_init(&tb);
    textbox_model_handle_event(&tb, U_A, 'a', KBD_MOD_LCTRL, 1, 0);
    check(&tb, "", 0, 0, 0, 0, __LINE__);
    textbox_model_handle_event(&tb, U_A, 'a', KBD_MOD_RCTRL, 1, 0);
    check(&tb, "", 0, 0, 0, 0, __LINE__);
    textbox_model_handle_event(&tb, U_A, 'a', KBD_MOD_LALT, 1, 0);
    check(&tb, "", 0, 0, 0, 0, __LINE__);
    textbox_model_handle_event(&tb, U_A, 'a', KBD_MOD_RALT, 1, 0);
    check(&tb, "", 0, 0, 0, 0, __LINE__);
    /* Shift/caps bits (0..3) must not suppress a printable insert. */
    textbox_model_handle_event(&tb, U_A, 'a', 0x01, 1, 0);
    check(&tb, "a", 1, 1, 1, 0, __LINE__);
}

static void test_break_events_ignored(void)
{
    textbox_model_t tb;

    textbox_model_init(&tb);
    ev(&tb, U_A, 'a', 1, 0);
    check(&tb, "a", 1, 1, 1, 0, __LINE__);

    /* Break of a printable key adds nothing. */
    ev(&tb, U_B, 'b', 0, 0);
    check(&tb, "a", 1, 1, 1, 0, __LINE__);
    /* Break of an editing key does nothing either. */
    ev(&tb, U_BACKSPACE, 0x08, 0, 0);
    check(&tb, "a", 1, 1, 1, 0, __LINE__);
    ev(&tb, U_LEFT, 0, 0, 0);
    check(&tb, "a", 1, 1, 1, 0, __LINE__);
}

static void test_editing_key_ascii_not_inserted(void)
{
    textbox_model_t tb;

    textbox_model_init(&tb);
    ev(&tb, U_A, 'a', 1, 0);
    ev(&tb, U_B, 'b', 1, 0);
    /* Backspace reports ascii '\b' (0x08): it deletes, never inserts. */
    ev(&tb, U_BACKSPACE, 0x08, 1, 0);
    check(&tb, "a", 1, 1, 1, 0, __LINE__);
    /* Enter reports ascii '\n' (0x0A): no insert, buffer untouched. */
    ev(&tb, U_ENTER, '\n', 1, 0);
    check(&tb, "a", 1, 1, 1, 0, __LINE__);
    /* Tab reports ascii '\t' (0x09): ignored entirely. */
    ev(&tb, U_TAB, '\t', 1, 0);
    check(&tb, "a", 1, 1, 1, 0, __LINE__);
    /* Up reports no ascii: ignored. */
    ev(&tb, U_UP, 0, 1, 0);
    check(&tb, "a", 1, 1, 1, 0, __LINE__);
}

static void test_scroll(void)
{
    textbox_model_t tb;

    textbox_model_init(&tb);
    ev(&tb, U_A, 'a', 1, 3);
    ev(&tb, U_B, 'b', 1, 3);
    check(&tb, "ab", 2, 2, 0, 0, __LINE__);
    ev(&tb, U_C, 'c', 1, 3);
    check(&tb, "abc", 3, 3, 1, 0, __LINE__);
    ev(&tb, U_A, 'd', 1, 3);
    check(&tb, "abcd", 4, 4, 2, 0, __LINE__);
    ev(&tb, U_A, 'e', 1, 3);
    check(&tb, "abcde", 5, 5, 3, 0, __LINE__);
    ev(&tb, U_HOME, 0, 1, 3);
    check(&tb, "abcde", 5, 0, 0, 0, __LINE__);
    ev(&tb, U_END, 0, 1, 3);
    check(&tb, "abcde", 5, 5, 3, 0, __LINE__);
}

void run_textbox_golden_tests(void)
{
    test_insert_sequence();
    test_middle_insert();
    test_backspace_at_line_start();
    test_delete_at_line_end();
    test_left_right_bounds();
    test_home_end();
    test_mid_delete();
    test_full_buffer();
    test_enter_no_op();
    test_ctrl_alt_suppressed();
    test_break_events_ignored();
    test_editing_key_ascii_not_inserted();
    test_scroll();
    printf("golden: 13 vectors ok\n");
}
