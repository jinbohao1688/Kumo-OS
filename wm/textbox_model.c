#include "textbox_model.h"

#define TB_CTRL_ALT_MASK \
    (KBD_MOD_LCTRL | KBD_MOD_RCTRL | KBD_MOD_LALT | KBD_MOD_RALT)

static void insert_char(textbox_model_t *tb, char c)
{
    if (tb->len >= TEXTBOX_MODEL_CAPACITY) {
        tb->full_drops++;
        return;
    }

    for (uint16_t i = tb->len; i > tb->caret; i--)
        tb->buf[i] = tb->buf[i - 1];
    tb->buf[tb->caret] = c;
    tb->len++;
    tb->caret++;
    tb->buf[tb->len] = '\0';
}

static void remove_at(textbox_model_t *tb, uint16_t idx)
{
    for (uint16_t i = idx; i < tb->len; i++)
        tb->buf[i] = tb->buf[i + 1];
    tb->len--;
    tb->buf[tb->len] = '\0';
}

void textbox_model_init(textbox_model_t *tb)
{
    tb->buf[0] = '\0';
    tb->len = 0;
    tb->caret = 0;
    tb->scroll = 0;
    tb->full_drops = 0;
}

void textbox_model_ensure_visible(textbox_model_t *tb, uint16_t inner_width)
{
    if (inner_width == 0) {
        tb->scroll = tb->caret;
        return;
    }

    if (tb->caret < tb->scroll) {
        tb->scroll = tb->caret;
    } else if ((uint32_t)tb->caret >= (uint32_t)tb->scroll + inner_width) {
        tb->scroll = (uint16_t)(tb->caret - inner_width + 1);
    }
}

void textbox_model_handle_event(textbox_model_t *tb,
                                uint16_t usage, uint8_t ascii,
                                uint8_t mods, uint8_t pressed,
                                uint16_t inner_width)
{
    if (!pressed)
        return;

    switch (usage) {
    case KBD_USAGE_BACKSPACE:
        if (tb->caret > 0) {
            remove_at(tb, (uint16_t)(tb->caret - 1));
            tb->caret--;
        }
        break;

    case KBD_USAGE_DELETE:
        if (tb->caret < tb->len)
            remove_at(tb, tb->caret);
        break;

    case KBD_USAGE_LEFT:
        if (tb->caret > 0)
            tb->caret--;
        break;

    case KBD_USAGE_RIGHT:
        if (tb->caret < tb->len)
            tb->caret++;
        break;

    case KBD_USAGE_HOME:
        tb->caret = 0;
        break;

    case KBD_USAGE_END:
        tb->caret = tb->len;
        break;

    case KBD_USAGE_TAB:
    case KBD_USAGE_UP:
    case KBD_USAGE_DOWN:
        /* Not handled by the single-line editor: ignored even if the
         * event carries a printable ASCII byte. */
        break;

    case KBD_USAGE_ENTER:
        /* First version: no submit callback, no clear, no insert. */
        break;

    default:
        if (!(mods & TB_CTRL_ALT_MASK) &&
            ascii >= 0x20 && ascii <= 0x7E)
            insert_char(tb, (char)ascii);
        break;
    }

    textbox_model_ensure_visible(tb, inner_width);
}
