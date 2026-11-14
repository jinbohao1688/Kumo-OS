#include "textbox_demo.h"
#include "../wm/wm.h"
#include "../wm/window.h"
#include "../wm/textbox.h"
#include "../gfx/primitives.h"
#include "../drivers/serial.h"
#include <stddef.h>

#define DEMO_X   60
#define DEMO_Y   400
#define DEMO_W   360
#define DEMO_H   90

#define TB_X     10
#define TB_Y     36
#define TB_W     340
#define TB_H     40

static window_t  g_demo_win;
static textbox_t g_demo_tb;

static void demo_redraw(struct window *win)
{
    (void)win;
    window_draw(&g_demo_win);
    textbox_draw(&g_demo_tb);
}

void textbox_demo_init(void)
{
    g_demo_win.x = DEMO_X;
    g_demo_win.y = DEMO_Y;
    g_demo_win.w = DEMO_W;
    g_demo_win.h = DEMO_H;
    g_demo_win.title = "Textbox";
    g_demo_win.title_bar_color = make_color(0x40, 0x30, 0x60);
    g_demo_win.body_color       = make_color(0xF0, 0xF0, 0xF8);
    g_demo_win.on_redraw        = demo_redraw;

    textbox_init(&g_demo_tb, &g_demo_win, TB_X, TB_Y, TB_W, TB_H,
                 make_color(0xFF, 0xFF, 0xFF),
                 make_color(0x10, 0x10, 0x10),
                 make_color(0x80, 0x80, 0x90),
                 make_color(0x20, 0x60, 0xC0),
                 make_color(0x10, 0x10, 0x10));

    wm_add_window(&g_demo_win);
    window_draw(&g_demo_win);
    textbox_draw(&g_demo_tb);

    serial_write_string("Textbox: demo window created\n");
}

int textbox_demo_handle_click(int32_t x, int32_t y)
{
    if (!wm_is_window_active(&g_demo_win))
        return 0;
    if (wm_find_window_at(x, y) != &g_demo_win)
        return 0;
    if (!textbox_hit_test(&g_demo_tb, x, y))
        return 0;

    wm_set_key_focus(&g_demo_tb.focus);
#ifdef KUMO_DEV_BUILD
    textbox_diag_reset();
#endif
    serial_write_string("Textbox: focused\n");
    return 1;
}
