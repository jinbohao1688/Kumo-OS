#ifndef DRIVERS_KEYBOARD_H
#define DRIVERS_KEYBOARD_H

#include <stdint.h>

/* PS/2 keyboard driver (IRQ1, Set 1 scancodes).
 *
 * keyboard_init()        — wire IDT[33] + unmask IRQ1.
 * keyboard_handle_interrupt() — called by irq_handler on vector 33;
 *                          translates scancode→ASCII and enqueues into
 *                          a ring buffer.
 * keyboard_poll_char()   — non-blocking dequeue; -1 if empty. */

void keyboard_init(void);
void keyboard_handle_interrupt(void);
int  keyboard_poll_char(void);

#endif
