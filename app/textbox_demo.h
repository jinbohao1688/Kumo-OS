#ifndef APP_TEXTBOX_DEMO_H
#define APP_TEXTBOX_DEMO_H

#include <stdint.h>

/* Phase 20 demo: one window containing a single-line textbox.  Created in
 * release builds too; keys are routed to it only while it holds WM focus. */
void textbox_demo_init(void);

/* Mouse-down routing helper.  Returns 1 if (x,y) landed inside the demo
 * textbox (and keyboard focus was set), 0 otherwise. */
int textbox_demo_handle_click(int32_t x, int32_t y);

#endif
