#ifndef WM_TEXTBOX_MODEL_H
#define WM_TEXTBOX_MODEL_H

#include <stdint.h>

#include "../drivers/keyboard_core.h"

/* Pure textbox editing model.  No I/O, no drawing, no kernel services:
 * keyboard_core.h is the only dependency and it is host-buildable, so the
 * kernel and the host tests compile the same wm/textbox_model.c. */

#define TEXTBOX_MODEL_CAPACITY 128

typedef struct {
    char     buf[TEXTBOX_MODEL_CAPACITY + 1];  /* always NUL-terminated */
    uint16_t len;        /* 0..TEXTBOX_MODEL_CAPACITY */
    uint16_t caret;      /* insertion point, 0..len */
    uint16_t scroll;     /* index of the first visible character */
    uint32_t full_drops; /* printable inserts rejected at capacity */
} textbox_model_t;

void textbox_model_init(textbox_model_t *tb);

/* One key event.  Only make events (pressed != 0) act.  Editing keys are
 * dispatched by usage, never by the ASCII field; printable characters are
 * accepted only from ascii 0x20..0x7E and suppressed while Ctrl or Alt is
 * held.  inner_width is the visible character count used to keep the caret
 * on screen (0 = no scrolling, scroll follows caret). */
void textbox_model_handle_event(textbox_model_t *tb,
                                uint16_t usage, uint8_t ascii,
                                uint8_t mods, uint8_t pressed,
                                uint16_t inner_width);

/* Recompute scroll so the caret is visible in inner_width characters. */
void textbox_model_ensure_visible(textbox_model_t *tb, uint16_t inner_width);

#endif
