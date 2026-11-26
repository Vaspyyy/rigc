CC ?= cc
CFLAGS ?= -std=gnu11 -O2 -march=x86-64-v3 -mtune=znver3 -ffreestanding -fno-stack-protector -fno-asynchronous-unwind-tables -fcf-protection=none -fno-pie -Wall -Wextra -Werror
LDFLAGS ?= -nostdlib -static -no-pie -Wl,--build-id=none -Wl,-z,noseparate-code

build/rigc: src/rigc.c
	@mkdir -p build
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $<

test: build/rigc
	@sh tests/run.sh

bench: build/rigc
	@python3 tools/bench.py

clean:
	rm -rf build

.PHONY: test bench clean
