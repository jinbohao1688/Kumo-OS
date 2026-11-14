#ifndef WM_TEXTBOX_H
#define WM_TEXTBOX_H

#include <stdint.h>
#include "window.h"
#include "wm.h"
#include "textbox_model.h"

/* Single-line textbox widget: editing model + parent window + relative
 * rectangle + colours.  Drawing is a pure function of the model and focus
 * state; the widget never draws from the keyboard/IRQ path. */

typedef struct {
    /* Must stay first: on_key receives a key_focus_t* and casts it back. */
    key_focus_t     focus;
    textbox_model_t model;
    window_t       *parent;
    int32_t         x, y;    /* top-left relative to the parent window */
    uint32_t        w, h;
    uint32_t        bg_color;
    uint32_t        text_color;
    uint32_t        border_color;
    uint32_t        focus_border_color;
    uint32_t        caret_color;
} textbox_t;

void textbox_init(textbox_t *tb, window_t *parent,
                  int32_t x, int32_t y, uint32_t w, uint32_t h,
                  uint32_t bg_color, uint32_t text_color,
                  uint32_t border_color, uint32_t focus_border_color,
                  uint32_t caret_color);

/* Visible character capacity for the current width. */
uint16_t textbox_inner_width(const textbox_t *tb);

/* Absolute-coordinate hit test. */
int textbox_hit_test(const textbox_t *tb, int32_t abs_x, int32_t abs_y);

/* Repaint border, background, the visible slice and (when focused) the
 * static caret line.  Caller must already be in a drawing context
 * (wm_flush_dirty / on_redraw / init). */
void textbox_draw(const textbox_t *tb);

#ifdef KUMO_DEV_BUILD
/* Restart the bounded model-snapshot diagnostics (called when a click
 * gives the widget focus, so each focus session gets a fresh budget). */
void textbox_diag_reset(void);
#endif

#endif
