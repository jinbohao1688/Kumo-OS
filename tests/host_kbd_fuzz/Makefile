# Host-side fuzz/differential/golden tests for the pure keyboard core.
# Uses the system compiler, not the i686-elf cross toolchain.
# The kernel build compiles this exact ../../drivers/keyboard_core.c file;
# there is no host-only #ifdef split inside the core.

CC       ?= cc
CFLAGS   ?= -std=c11 -O2 -Wall -Wextra -Werror
SANFLAGS := -fsanitize=address,undefined -fno-sanitize-recover=all \
            -fno-omit-frame-pointer
CORE     := ../../drivers/keyboard_core.c
SRCS     := main.c ref_model.c golden.c $(CORE)
HDRS     := ref_model.h golden.h ../../drivers/keyboard_core.h

.PHONY: all test run clean

all: host_kbd_fuzz

host_kbd_fuzz: $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) -I../../drivers -o $@ $(SRCS)

host_kbd_fuzz_asan: $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) $(SANFLAGS) -I../../drivers -o $@ $(SRCS)

test: host_kbd_fuzz host_kbd_fuzz_asan
	@test $(CORE) -ef ../../drivers/keyboard_core.c && \
	    echo "core source: kernel and host tests share $(CORE)"
	./host_kbd_fuzz
	./host_kbd_fuzz_asan

run: host_kbd_fuzz
	./host_kbd_fuzz

clean:
	rm -f host_kbd_fuzz host_kbd_fuzz_asan
