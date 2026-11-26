CC ?= cc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Werror

build/rigc: src/rigc.c
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ $<

test: build/rigc
	@sh tests/run.sh

build/rigvk: tools/rigvk.c
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ $< -lvulkan

gpu: build/rigvk

bench: build/rigc
	@sh tests/bench.sh

clean:
	rm -rf build

.PHONY: test bench gpu clean
