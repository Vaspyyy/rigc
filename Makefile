CC ?= cc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Werror

build/rigc: src/rigc.c
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ $<

test: build/rigc
	@sh tests/run.sh

bench: build/rigc
	@python3 tools/bench.py

clean:
	rm -rf build

.PHONY: test bench clean
