# Host-side fuzz/differential test for the pure keyboard core.
# Uses the system compiler, not the i686-elf cross toolchain.

CC      ?= cc
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra -Werror
CORE    := ../../drivers/keyboard_core.c
SRCS    := main.c ref_model.c $(CORE)
HDRS    := ref_model.h ../../drivers/keyboard_core.h

.PHONY: run clean

host_kbd_fuzz: $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) -I../../drivers -o $@ $(SRCS)

run: host_kbd_fuzz
	./host_kbd_fuzz

clean:
	rm -f host_kbd_fuzz
