# Native compilation on BeagleY-AI (ARM64 Debian): make
# Cross compile on an x86_64 Debian/Ubuntu PC: make CC=aarch64-linux-gnu-gcc
CC = gcc
CFLAGS = -O3 -std=c11 -Wall -Wextra -Wpedantic
LDLIBS = -lm

.PHONY: all clean
all: hist_tracker

hist_tracker: hist_tracker.c
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

clean:
	rm -f hist_tracker
