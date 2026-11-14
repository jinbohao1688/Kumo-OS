#ifndef DRIVERS_KEYBOARD_H
#define DRIVERS_KEYBOARD_H

#include <stdint.h>
#include "keyboard_core.h"

/* PS/2 keyboard driver (IRQ1, Set 1 scancodes).
 *
 * keyboard_init()        — wire IDT[33] + unmask IRQ1.
 * keyboard_handle_interrupt() — called by irq_handler on vector 33; feeds
 *                          one byte to the pure core and enqueues the
 *                          resulting key events.  ASCII routing happens
 *                          later in the idle pump, never in this path.
 * keyboard_poll_char()   — non-blocking ASCII dequeue; -1 if empty.
 * keyboard_pump_events() — idle-only bounded consumer of the key-event
 *                          ring (IF=0; call with interrupts disabled).
 *
 * Phase 20 routing: the pump hands each event to the registered sink
 * (the WM's wm_dispatch_key).  With no sink, ASCII events fall back to
 * the legacy READCHAR ring so the shell keeps working before WM init. */

typedef void (*kbd_key_sink_t)(const key_event_t *ev);

void keyboard_init(void);
void keyboard_handle_interrupt(void);
int  keyboard_poll_char(void);
void keyboard_pump_events(void);

void keyboard_set_key_sink(kbd_key_sink_t sink);

/* Idle-pump-only ASCII routing into the legacy READCHAR ring. */
void kbd_ascii_push(uint8_t c);

/* Focus gained: discard unconsumed legacy ASCII on the next pump. */
void kbd_ascii_request_flush(void);
void kbd_ascii_flush_pending(void);

#ifdef KUMO_DEV_BUILD
/* Deterministic injection for DEV self-tests: same enqueue path as IRQ1
 * without port I/O.  Compiles out of release builds. */
void     keyboard_dev_feed(uint8_t sc);
uint32_t keyboard_dev_event_drops(void);
uint32_t keyboard_dev_ascii_drops(void);
#endif

#endif
