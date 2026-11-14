#ifndef REF_TEXTBOX_H
#define REF_TEXTBOX_H

#include <stdint.h>

/* Independent reference model for the textbox editor.
 *
 * Written from the specification, not from wm/textbox_model.c: it packs
 * characters without a trailing NUL, rebuilds the buffer through a scratch
 * array on every edit, and computes scroll with a loop instead of the
 * arithmetic used by the implementation.  Capacity and modifier bits are
 * redefined locally so a mistake in the implementation header cannot leak
 * into the oracle. */

#define REF_TEXTBOX_CAPACITY 128

typedef struct {
    uint8_t  ch[REF_TEXTBOX_CAPACITY];
    uint16_t size;     /* number of characters, 0..REF_TEXTBOX_CAPACITY */
    uint16_t pos;      /* caret, 0..size */
    uint16_t first;    /* index of the first visible character */
    uint32_t rejected; /* printable inserts refused at capacity */
} ref_textbox_t;

void ref_textbox_reset(ref_textbox_t *r);

void ref_textbox_event(ref_textbox_t *r, uint16_t usage, uint8_t ascii,
                       uint8_t mods, uint8_t pressed, uint16_t inner_width);

#endif
