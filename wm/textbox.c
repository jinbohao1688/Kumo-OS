#include "textbox.h"
#include "../gfx/primitives.h"
#include "../gfx/font.h"
#include "../drivers/serial.h"

#define TEXTBOX_PAD_X  4
#define TEXTBOX_PAD_Y  3

#ifdef KUMO_DEV_BUILD
/* Bounded diagnostics (Decision-013): 16 per-event snapshots, 16 scroll
 * change lines, up to 64 full-buffer drop lines and one full-buffer line
 * per focus session.  The drop lines exist because the one-shot full line
 * fires at the fill instant, when full_drops is still zero. */
static uint32_t g_tb_diag_lines;
static uint32_t g_tb_scroll_lines;
static uint16_t g_tb_scroll_last;
static uint32_t g_tb_drop_lines;
static uint32_t g_tb_drops_last;
static int      g_tb_full_reported;

void textbox_diag_reset(void)
{
    g_tb_diag_lines = 0;
    g_tb_scroll_lines = 0;
    g_tb_scroll_last = 0;
    g_tb_drop_lines = 0;
    g_tb_drops_last = 0;
    g_tb_full_reported = 0;
}
#endif

uint16_t textbox_inner_width(const textbox_t *tb)
{
    if (tb->w <= 2 * TEXTBOX_PAD_X)
        return 0;
    return (uint16_t)((tb->w - 2 * TEXTBOX_PAD_X) / FONT_WIDTH);
}

int textbox_hit_test(const textbox_t *tb, int32_t abs_x, int32_t abs_y)
{
    int32_t ax = tb->parent->x + tb->x;
    int32_t ay = tb->parent->y + tb->y;
    return (abs_x >= ax && abs_x < ax + (int32_t)tb->w &&
            abs_y >= ay && abs_y < ay + (int32_t)tb->h);
}

/* Runs inside keyboard_pump_events() with IF=0.  Mutates the model and
 * marks the widget rectangle dirty; painting happens later in wm_flush_dirty. */
static void textbox_on_key(key_focus_t *self, const key_event_t *ev)
{
    textbox_t *tb = (textbox_t *)self;
    int32_t ax, ay;

    if (!ev->pressed)
        return;

    textbox_model_handle_event(&tb->model, ev->usage, ev->ascii, ev->mods,
                               ev->pressed, textbox_inner_width(tb));

    ax = tb->parent->x + tb->x;
    ay = tb->parent->y + tb->y;
    wm_mark_dirty(ax, ay, tb->w + 1, tb->h + 1);

#ifdef KUMO_DEV_BUILD
    if (g_tb_diag_lines < 16) {
        g_tb_diag_lines++;
        serial_write_string("[tb] ");
        serial_write_hex(g_tb_diag_lines);
        serial_write_string(" buf=\"");
        serial_write_string(tb->model.buf);
        serial_write_string("\" len=");
        serial_write_hex(tb->model.len);
        serial_write_string(" caret=");
        serial_write_hex(tb->model.caret);
        serial_write_string(" scroll=");
        serial_write_hex(tb->model.scroll);
        serial_write_string("\n");
    } else if (tb->model.scroll != g_tb_scroll_last &&
               g_tb_scroll_lines < 16) {
        g_tb_scroll_lines++;
        g_tb_scroll_last = tb->model.scroll;
        serial_write_string("[tb] scroll caret=");
        serial_write_hex(tb->model.caret);
        serial_write_string(" scroll=");
        serial_write_hex(tb->model.scroll);
        serial_write_string(" len=");
        serial_write_hex(tb->model.len);
        serial_write_string("\n");
    }

    if (tb->model.full_drops != g_tb_drops_last && g_tb_drop_lines < 64) {
        g_tb_drop_lines++;
        g_tb_drops_last = tb->model.full_drops;
        serial_write_string("[tb] drop n=");
        serial_write_hex(g_tb_drop_lines);
        serial_write_string(" caret=");
        serial_write_hex(tb->model.caret);
        serial_write_string(" scroll=");
        serial_write_hex(tb->model.scroll);
        serial_write_string(" len=");
        serial_write_hex(tb->model.len);
        serial_write_string(" drops=");
        serial_write_hex(tb->model.full_drops);
        serial_write_string("\n");
    }

    if (!g_tb_full_reported && tb->model.len == TEXTBOX_MODEL_CAPACITY) {
        g_tb_full_reported = 1;
        serial_write_string("[tb] full caret=");
        serial_write_hex(tb->model.caret);
        serial_write_string(" scroll=");
        serial_write_hex(tb->model.scroll);
        serial_write_string(" drops=");
        serial_write_hex(tb->model.full_drops);
        serial_write_string("\n");
    }
#endif
}

void textbox_init(textbox_t *tb, window_t *parent,
                  int32_t x, int32_t y, uint32_t w, uint32_t h,
                  uint32_t bg_color, uint32_t text_color,
                  uint32_t border_color, uint32_t focus_border_color,
                  uint32_t caret_color)
{
    textbox_model_init(&tb->model);
    tb->parent = parent;
    tb->x = x;
    tb->y = y;
    tb->w = w;
    tb->h = h;
    tb->bg_color = bg_color;
    tb->text_color = text_color;
    tb->border_color = border_color;
    tb->focus_border_color = focus_border_color;
    tb->caret_color = caret_color;

    tb->focus.on_key = textbox_on_key;
    tb->focus.window = parent;
}

void textbox_draw(const textbox_t *tb)
{
    int32_t  ax = tb->parent->x + tb->x;
    int32_t  ay = tb->parent->y + tb->y;
    int32_t  tx = ax + TEXTBOX_PAD_X;
    int32_t  ty = ay + (int32_t)(tb->h - FONT_HEIGHT) / 2;
    uint16_t inner = textbox_inner_width(tb);
    uint16_t count = 0;
    int      focused = (wm_get_key_focus() == &tb->focus);
    char     visible[TEXTBOX_MODEL_CAPACITY + 1];

    fill_rect((uint32_t)(ax + 1), (uint32_t)(ay + 1), tb->w - 2, tb->h - 2,
              tb->bg_color);
    draw_rect((uint32_t)ax, (uint32_t)ay, tb->w - 1, tb->h - 1,
              focused ? tb->focus_border_color : tb->border_color);

    if (tb->model.scroll <= tb->model.len) {
        count = (uint16_t)(tb->model.len - tb->model.scroll);
        if (count > inner)
            count = inner;
        if (count > TEXTBOX_MODEL_CAPACITY)
            count = TEXTBOX_MODEL_CAPACITY;
    }

    for (uint16_t i = 0; i < count; i++)
        visible[i] = tb->model.buf[tb->model.scroll + i];
    visible[count] = '\0';
    if (count > 0)
        draw_string((uint32_t)tx, (uint32_t)ty, visible, tb->text_color);

    if (focused) {
        int32_t col = (int32_t)tb->model.caret - (int32_t)tb->model.scroll;
        if (col >= 0 && (inner == 0 || col < (int32_t)inner)) {
            fill_rect((uint32_t)(tx + col * FONT_WIDTH), (uint32_t)ty,
                      1, FONT_HEIGHT, tb->caret_color);
        }
    }
}
