# Host-side differential/property tests for the pure textbox model.
# Uses the system compiler, not the i686-elf cross toolchain.
# The kernel build compiles this exact ../../wm/textbox_model.c file;
# there is no host-only #ifdef split inside the model.

CC       ?= cc
CFLAGS   ?= -std=c11 -O2 -Wall -Wextra -Werror
SANFLAGS := -fsanitize=address,undefined -fno-sanitize-recover=all \
            -fno-omit-frame-pointer
MODEL    := ../../wm/textbox_model.c
SRCS     := main.c ref_textbox.c golden.c $(MODEL)
HDRS     := ref_textbox.h golden.h ../../wm/textbox_model.h

.PHONY: all test run clean

all: host_textbox

host_textbox: $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) -I../../wm -o $@ $(SRCS)

host_textbox_asan: $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) $(SANFLAGS) -I../../wm -o $@ $(SRCS)

test: host_textbox host_textbox_asan
	@test $(MODEL) -ef ../../wm/textbox_model.c && \
	    echo "model source: kernel and host tests share $(MODEL)"
	./host_textbox
	./host_textbox_asan

run: host_textbox
	./host_textbox

clean:
	rm -f host_textbox host_textbox_asan
