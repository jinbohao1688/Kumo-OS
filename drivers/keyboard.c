#include "keyboard.h"
#include "keyboard_core.h"
#include "../arch/x86/idt.h"
#include "serial.h"
#include <stdint.h>

/* ── I/O port helpers ── */

static inline uint8_t inb(uint16_t port)
{
    uint8_t val;
    __asm__ volatile("inb %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

static inline void outb(uint16_t port, uint8_t val)
{
    __asm__ volatile("outb %0, %1" :: "a"(val), "Nd"(port));
}

/* ── PS/2 + PIC ports ── */
#define PS2_DATA    0x60
#define PIC1_DATA   0x21

/* ── Ring buffer ──
 * Single-producer (IRQ1) / single-consumer (READCHAR).  No cli needed:
 * both sides run with IF=0 (interrupt gate 0x8E for IRQ1, syscall gate
 * 0xEE for READCHAR) and are non-nestable on this single core. */
#define KBD_RING_SIZE 256

static volatile uint8_t kbd_ring[KBD_RING_SIZE];
static volatile uint32_t kbd_head;         /* IRQ1 writes here */
static volatile uint32_t kbd_tail;         /* poll_char reads here */
static volatile uint32_t kbd_drop_count;   /* full-buffer drops */

static void kbd_ring_put(uint8_t c)
{
    uint32_t next = (kbd_head + 1) % KBD_RING_SIZE;
    if (next == kbd_tail) {
        kbd_drop_count++;
        return;
    }
    kbd_ring[kbd_head] = c;
    kbd_head = next;
}

int keyboard_poll_char(void)
{
#ifdef KUMO_DEV_BUILD
    /* Non-interrupt path (READCHAR).  Report at most once per boot so a
     * burst of drops cannot flood the serial log (Decision-013). */
    static int drop_reported;
    if (!drop_reported && kbd_drop_count) {
        drop_reported = 1;
        serial_write_string("[kbd] dropped=");
        serial_write_hex(kbd_drop_count);
        serial_write_string("\n");
    }
#endif
    if (kbd_head == kbd_tail) return -1;
    uint8_t c = kbd_ring[kbd_tail];
    kbd_tail = (kbd_tail + 1) % KBD_RING_SIZE;
    return (int)c;
}

/* ── Key-event ring ──
 * 64 slots, one kept free to distinguish empty from full → 63 usable.
 * Single-producer (IRQ1 writes key_head, data before index) / single-
 * consumer (idle-only keyboard_pump_events() writes key_tail, data before
 * index).  The consumer runs with IF=0, but the SPSC rules are kept so a
 * future IF=1 consumer remains correct.  Full ring: drop, never overwrite. */
#define KEY_RING_SIZE 64

static key_event_t key_ring[KEY_RING_SIZE];
static volatile uint32_t key_head;
static volatile uint32_t key_tail;
static volatile uint32_t key_drop_count;
static uint32_t key_consumed;   /* idle pump only */

static void key_ring_put(const key_event_t *ev)
{
    uint32_t next = (key_head + 1) & (KEY_RING_SIZE - 1);
    if (next == key_tail) {
        key_drop_count++;
        return;
    }
    key_ring[key_head] = *ev;
    __asm__ volatile("" ::: "memory");   /* payload before head */
    key_head = next;
}

/* Bounded consumer: at most 32 events per call.  No focus-aware routing
 * exists yet, so events are consumed and discarded; the routing commit
 * hands them to the textbox or the READCHAR compatibility ring. */
void keyboard_pump_events(void)
{
    int budget = 32;

    while (budget-- > 0 && key_tail != key_head) {
        key_event_t ev = key_ring[key_tail];
        __asm__ volatile("" ::: "memory");   /* payload before tail */
        key_tail = (key_tail + 1) & (KEY_RING_SIZE - 1);
        key_consumed++;

#ifdef KUMO_DEV_BUILD
        /* Bounded trace: first 16 events only, printed from the idle pump,
         * never from IRQ1 (Decision-013).  Absent from release builds. */
        static int traced;
        if (traced < 16) {
            traced++;
            serial_write_string("[kbd] ev u=");
            serial_write_hex(ev.usage);
            serial_write_string(" p=");
            serial_write_hex(ev.pressed);
            serial_write_string(" m=");
            serial_write_hex(ev.mods);
            serial_write_string(" f=");
            serial_write_hex(ev.flags);
            serial_write_string(" a=");
            serial_write_hex(ev.ascii);
            serial_write_string("\n");
        }
#endif
        (void)ev;
    }

#ifdef KUMO_DEV_BUILD
    /* One line per boot, after the ring demonstrably moved or dropped
     * (Decision-013: bounded diagnostics).  Not in release builds. */
    static int reported;
    if (!reported && (key_consumed >= 32 || key_drop_count)) {
        reported = 1;
        serial_write_string("[kbd] events=");
        serial_write_hex(key_consumed);
        serial_write_string(" dropped=");
        serial_write_hex(key_drop_count);
        serial_write_string("\n");
    }
#endif
}

/* Scancode parsing (Set 1 tables, modifier state, E0/E1 machine) lives in
 * keyboard_core.c so it can be fuzzed on the host.  The driver keeps only
 * port I/O and the two rings.  One inb, at most one ASCII byte and one
 * event per IRQ; no outb, allocation, serial output or drawing here. */
void keyboard_handle_interrupt(void)
{
    kbd_core_out_t out;

    kbd_core_feed(inb(PS2_DATA), &out);

    for (int i = 0; i < out.ascii_count; i++)
        kbd_ring_put(out.ascii[i]);
    for (int i = 0; i < out.event_count; i++)
        key_ring_put(&out.events[i]);
}

void keyboard_init(void)
{
    /* Wire IDT[33] = IRQ1 (0x8E = present, DPL0, 32-bit interrupt gate) */
    extern void irq1_entry(void);
    idt_set_gate(33, (uint32_t)&irq1_entry, 0x08, 0x8E);

    /* Unmask IRQ1 (master PIC bit 1).  irq_init() masks it because there
     * was no driver; now that there is one, clear that bit. */
    uint8_t m1 = inb(PIC1_DATA);
    m1 &= ~(1 << 1);
    outb(PIC1_DATA, m1);

    serial_write_string("Keyboard: IDT[33] wired, IRQ1 unmasked (mask1=0x");
    serial_write_hex(m1);
    serial_write_string(")\n");
}

