#ifndef WM_WM_H
#define WM_WM_H

#include <stdint.h>
#include "window.h"
#include "../drivers/keyboard_core.h"

#define MAX_WINDOWS 16

/* ── Phase 20: keyboard focus and routing ──
 * The WM owns the single keyboard focus.  A focus holder is any object
 * (a textbox in later commits) that wants raw key events; it registers an
 * on_key callback and the window it belongs to so window removal can
 * clear a dangling focus. */
typedef enum {
    ASCII_ROUTE_CONSOLE = 0,   /* legacy READCHAR ring (shell) */
    ASCII_ROUTE_WIDGET  = 1    /* focused widget's on_key */
} ascii_route_t;

typedef struct key_focus key_focus_t;

struct key_focus {
    void (*on_key)(key_focus_t *self, const key_event_t *ev);
    window_t *window;          /* must be in the Z-order while focused */
};

void wm_init(void);
void wm_set_key_focus(key_focus_t *f);
void wm_clear_key_focus(void);
key_focus_t *wm_get_key_focus(void);
void wm_dispatch_key(const key_event_t *ev);
ascii_route_t wm_ascii_route(void);

void wm_add_window(window_t *win);
void wm_draw_all(void);
void wm_handle_click(int32_t x, int32_t y, uint8_t buttons);

/* Phase 16: window drag support */
window_t *wm_find_window_at(int32_t x, int32_t y);
void      wm_bring_to_top(window_t *win);

/* Phase 17: close button */
void wm_remove_window(window_t *win);
int  wm_is_window_active(window_t *win);

/* Phase 18: damage tracking — incremental redraw (drag only) */
int  wm_has_dirty(void);
void wm_mark_dirty(int32_t x, int32_t y, uint32_t w, uint32_t h);
void wm_flush_dirty(void);

#endif
