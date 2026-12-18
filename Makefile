CC ?= cc
CFLAGS ?= -std=c99 -Wall -Wextra -O2

build/test_sysex: tests/test_sysex.c firmware/an1x/an1x_sysex.c firmware/an1x/an1x_sysex.h firmware/an1x/an1x_voice.h
	@mkdir -p build
	$(CC) $(CFLAGS) -I firmware/an1x tests/test_sysex.c firmware/an1x/an1x_sysex.c -o $@

test: build/test_sysex
	./build/test_sysex

clean:
	rm -rf build

.PHONY: test clean
