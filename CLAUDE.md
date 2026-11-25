# rigc

## Rule 0: oracle or it didn't happen
Every new instruction or feature ships with an oracle test in `tests/`:
compile a tiny program -> run the emitted ELF -> assert exact exit code + stdout -> `objdump -d -M intel` and assert the exact expected opcodes.
Never trust hand-written x86 ModR/M / REX / VEX bitfields without this. Run `make test` before every commit. All tests must pass.

## Zero-touch invariant
No human reads, edits, or formats this code. Only LLMs. Optimize for: LLM token efficiency, zero ambiguity, compile speed, runtime speed on the target.
- No prose comments. Use `require` / `ensure` / `invariant` contracts in `.rig`; use `assert`-style checks in C.
- No colored or pretty output. All errors, dumps, and timings are single-line compact JSON on stderr:
  `{"err":"<code>","span":[start,end],"expected":"...","got":"...","patch":"..."}`

## Target lock
- `x86_64-linux-znver3` only (Ryzen 7 5800X: 8C/16T, AVX2, 2x256-bit FMA, 64B lines, L1d 32KiB, L2 512KiB, L3 32MiB).
- RTX 3070 later via SPIR-V/Vulkan (slice 5).
- Zero target abstraction. No OS/arch enums. No `if windows`.
- Note: CI/cloud boxes may be Intel. Correctness tests must pass anywhere with AVX2+FMA; perf tuning is only meaningful on the 5800X.

## Compiler architecture (v0 bootstrap in C)
- C11, zero external deps. Single file `src/rigc.c` until it hurts.
- Memory: one 4 GiB `mmap` reserved arena (MAP_NORESERVE), bump allocation, flat arrays indexed by `u32`. Never `free()`.
- Emit static ELF64 directly into a RAM buffer: ELF header, PT_LOAD headers, code, rodata, data. One linear fixup loop patches rel32 displacements. `write()` + `chmod +x`. No `.o`, no linker, no libc in the output.
- Pipeline target (from slice 2): parse `.rig` (flat typed SSA) -> one analysis pass (RPO block layout, linear live ranges) -> single-pass x86-64 emit (TPDE style). No AST, no visitor classes, no LLVM.
- Goal: self-host rigc in rigc ASAP.

## Language: `.rig` = typed SSA source
- One canonical way to write everything. No infix, no precedence, no inference, no implicit casts, no macros, no overloading, no implicit heap allocs.
- Every SSA value has an explicit type: `%x: f32x8 = fma.f32x8 %a, %b, %c`.
- Plain-word ops: `add`, `fma`, `load`, `br`, `ret`.
- Blocks with params: `loop(%i: u32):`, `br loop(%next)`.
- Hardware types map 1:1 to ymm: `f32x8 f64x4 i32x8 u8x32`.
- Explicit hints: `align(64)`, `@unroll(n)`, `@prefetch(l1, 256)`, `br.prob(p)`, `@arena(name)`.
- Fn headers carry `effects [...]`, `require`, `ensure`, optional `perf_budget {...}`.
- `soa` structs: each field is its own 64B-aligned array.
- `syscall(num, a1..a6)` is a builtin. No glibc ever.
- No build files: `rigc main.rig` follows imports.

## Vertical slices (do one at a time, each ends in a running binary)
1. [x] Raw ELF64 hello: `_start` -> write "hello\n" -> exit(42). Binary < 2 KB.
2. [ ] Typed SSA parser + i64/f64 arithmetic, blocks, branches, calls, stack frames. `fib(35)` runs native. Add `rigc --map`.
3. [ ] Pointers, slices, `soa`, `f32x8` with VEX `vmovaps`/`vfmadd231ps`. Zero legacy SSE in objdump.
4. [ ] 100k-LOC synthetic generator + per-phase timings JSON (lex, parse, check, codegen, elf) in microseconds.
5. [ ] Stdlib: io_uring, 16-thread pinned pool (clone3, futex, sched_setaffinity), `--profile-json` via perf_event_open, SPIR-V hooks.

## Commands
- `make` -> builds `build/rigc`
- `make test` -> runs all oracle tests
- `build/rigc -o out` -> slice 1 emits the hello binary
