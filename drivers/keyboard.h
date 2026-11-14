#ifndef DRIVERS_KEYBOARD_H
#define DRIVERS_KEYBOARD_H

#include <stdint.h>
#include "keyboard_core.h"

/* PS/2 keyboard driver (IRQ1, Set 1 scancodes).
 *
 * keyboard_init()        — wire IDT[33] + unmask IRQ1.
 * keyboard_handle_interrupt() — called by irq_handler on vector 33; feeds
 *                          one byte to the pure core and enqueues the
 *                          resulting ASCII bytes and key events.
 * keyboard_poll_char()   — non-blocking ASCII dequeue; -1 if empty.
 * keyboard_pump_events() — idle-only bounded consumer of the key-event
 *                          ring (IF=0; call with interrupts disabled). */

void keyboard_init(void);
void keyboard_handle_interrupt(void);
int  keyboard_poll_char(void);
void keyboard_pump_events(void);

#endif
