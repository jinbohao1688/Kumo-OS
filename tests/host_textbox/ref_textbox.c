#include "ref_textbox.h"

/* HID usage page 0x07 values, restated here on purpose. */
#define REF_ENTER     0x28
#define REF_BACKSPACE 0x2A
#define REF_TAB       0x2B
#define REF_HOME      0x4A
#define REF_DELETE    0x4C
#define REF_END       0x4D
#define REF_RIGHT     0x4F
#define REF_LEFT      0x50
#define REF_DOWN      0x51
#define REF_UP        0x52

/* Ctrl or Alt in either position suppress printable inserts. */
#define REF_MODIFIER_MASK 0xF0u

static void ref_insert(ref_textbox_t *r, uint8_t c)
{
    uint8_t tmp[REF_TEXTBOX_CAPACITY];

    if (r->size >= REF_TEXTBOX_CAPACITY) {
        r->rejected++;
        return;
    }
    for (uint16_t i = 0; i < r->pos; i++)
        tmp[i] = r->ch[i];
    tmp[r->pos] = c;
    for (uint16_t i = r->pos; i < r->size; i++)
        tmp[i + 1] = r->ch[i];
    r->size++;
    r->pos++;
    for (uint16_t i = 0; i < r->size; i++)
        r->ch[i] = tmp[i];
}

static void ref_delete(ref_textbox_t *r, uint16_t idx)
{
    uint8_t tmp[REF_TEXTBOX_CAPACITY];

    for (uint16_t i = 0; i < idx; i++)
        tmp[i] = r->ch[i];
    for (uint16_t i = idx; i + 1 < r->size; i++)
        tmp[i] = r->ch[i + 1];
    r->size--;
    for (uint16_t i = 0; i < r->size; i++)
        r->ch[i] = tmp[i];
}

static void ref_visible(ref_textbox_t *r, uint16_t inner_width)
{
    if (inner_width == 0) {
        r->first = r->pos;
        return;
    }
    if (r->pos < r->first)
        r->first = r->pos;
    while ((uint32_t)r->pos >= (uint32_t)r->first + inner_width)
        r->first++;
}

void ref_textbox_reset(ref_textbox_t *r)
{
    r->size = 0;
    r->pos = 0;
    r->first = 0;
    r->rejected = 0;
}

void ref_textbox_event(ref_textbox_t *r, uint16_t usage, uint8_t ascii,
                       uint8_t mods, uint8_t pressed, uint16_t inner_width)
{
    if (pressed == 0)
        return;

    if (usage == REF_BACKSPACE) {
        if (r->pos > 0) {
            ref_delete(r, (uint16_t)(r->pos - 1));
            r->pos--;
        }
    } else if (usage == REF_DELETE) {
        if (r->pos < r->size)
            ref_delete(r, r->pos);
    } else if (usage == REF_LEFT) {
        if (r->pos > 0)
            r->pos--;
    } else if (usage == REF_RIGHT) {
        if (r->pos < r->size)
            r->pos++;
    } else if (usage == REF_HOME) {
        r->pos = 0;
    } else if (usage == REF_END) {
        r->pos = r->size;
    } else if (usage == REF_ENTER || usage == REF_TAB ||
               usage == REF_UP || usage == REF_DOWN) {
        /* No insert, no clear, no caret movement in the first version. */
    } else {
        if ((mods & REF_MODIFIER_MASK) == 0 &&
            ascii >= 0x20 && ascii <= 0x7E)
            ref_insert(r, ascii);
    }

    ref_visible(r, inner_width);
}
