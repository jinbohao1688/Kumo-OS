#include "keyboard.h"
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
static volatile uint32_t kbd_head;   /* IRQ1 writes here */
static volatile uint32_t kbd_tail;   /* poll_char reads here */

static void kbd_ring_put(uint8_t c)
{
    uint32_t next = (kbd_head + 1) % KBD_RING_SIZE;
    if (next == kbd_tail) return;   /* full — drop */
    kbd_ring[kbd_head] = c;
    kbd_head = next;
}

int keyboard_poll_char(void)
{
    if (kbd_head == kbd_tail) return -1;
    uint8_t c = kbd_ring[kbd_tail];
    kbd_tail = (kbd_tail + 1) % KBD_RING_SIZE;
    return (int)c;
}

/* ── Scancode → ASCII (Set 1, untranslated by hardware to Set 1) ──
 * Index 0..127.  Entry 0 = "no mapping". */
static const uint8_t scancode_ascii[128] = {
    0,   27,  '1', '2', '3', '4', '5', '6', '7', '8', '9', '0',
    '-', '=', '\b','\t','q', 'w', 'e', 'r', 't', 'y', 'u', 'i',
    'o', 'p', '[', ']', '\n',0,   'a', 's', 'd', 'f', 'g', 'h',
    'j', 'k', 'l', ';', '\'','`', 0,   '\\','z', 'x', 'c', 'v',
    'b', 'n', 'm', ',', '.', '/', 0,   '*', 0,   ' ', 0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,
};

static const uint8_t scancode_ascii_shift[128] = {
    0,   27,  '!', '@', '#', '$', '%', '^', '&', '*', '(', ')',
    '_', '+', '\b','\t','Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I',
    'O', 'P', '{', '}', '\n',0,   'A', 'S', 'D', 'F', 'G', 'H',
    'J', 'K', 'L', ':', '"', '~', 0,   '|', 'Z', 'X', 'C', 'V',
    'B', 'N', 'M', '<', '>', '?', 0,   '*', 0,   ' ', 0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,
};

/* ── Modifier state ──
 * One bit per physical key so the two shifts are independent: releasing
 * one while the other is held leaves Shift active. */
#define MOD_LSHIFT    (1u << 0)
#define MOD_RSHIFT    (1u << 1)
#define MOD_CAPS_LOCK (1u << 2)   /* toggled state */
#define MOD_CAPS_DOWN (1u << 3)   /* Caps key physically held */

static uint32_t mod_state;

static inline int shift_down(void)
{
    return (mod_state & (MOD_LSHIFT | MOD_RSHIFT)) != 0;
}

/* Caps Lock only affects letter keys; digits and punctuation follow Shift. */
static int sc_is_letter(uint8_t sc)
{
    return (sc >= 0x10 && sc <= 0x19) ||
           (sc >= 0x1E && sc <= 0x26) ||
           (sc >= 0x2C && sc <= 0x32);
}

void keyboard_handle_interrupt(void)
{
    uint8_t sc = inb(PS2_DATA);

    /* Controller reply bytes are not scancodes — ignore. */
    if (sc == 0xFA || sc == 0xFE) return;

    if (sc == 0xE0) return;   /* extended prefix — ignore (arrows/etc. not needed) */

    /* Break code: high bit set.  Only track modifier release. */
    if (sc & 0x80) {
        uint8_t make = sc & 0x7F;
        if (make == 0x2A)      mod_state &= ~MOD_LSHIFT;
        else if (make == 0x36) mod_state &= ~MOD_RSHIFT;
        else if (make == 0x3A) mod_state &= ~MOD_CAPS_DOWN;
        return;
    }

    /* Make codes */
    if (sc == 0x2A) { mod_state |= MOD_LSHIFT; return; }
    if (sc == 0x36) { mod_state |= MOD_RSHIFT; return; }
    if (sc == 0x3A) {
        /* Typematic resends make codes; toggle only once per press, gated
         * by the break code clearing MOD_CAPS_DOWN. */
        if (!(mod_state & MOD_CAPS_DOWN))
            mod_state ^= MOD_CAPS_LOCK;
        mod_state |= MOD_CAPS_DOWN;
        return;
    }

    int shifted = shift_down();
    if (sc_is_letter(sc))
        shifted ^= (mod_state & MOD_CAPS_LOCK) != 0;
    uint8_t ascii = shifted ? scancode_ascii_shift[sc] : scancode_ascii[sc];
    if (ascii != 0)
        kbd_ring_put(ascii);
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

