# rigc

## Rule 0: oracle or it didn't happen
Every new instruction or feature ships with an oracle test in `tests/`:
compile a tiny program -> run the emitted ELF -> assert exact exit code + stdout -> `objdump -d -M intel` and assert the exact expected opcodes.
Never trust hand-written x86 ModR/M / REX / VEX bitfields without this. Run `make test` before every commit. All tests must pass.
- Every `run NAME CODE` in `tests/run.sh` also recompiles with `--regs 0|1|2|3|6` x `--threads 1|3 --chunk 1` (spill paths, parallel paths) and with `--cache` cold+warm (output must be byte-identical).
- Self-checking oracles: `tools/gen.py` (big programs; `hints` mode adds `@inline`/`@unroll` without changing results), `tools/cfgfuzz.py SEED NFN [hints]` (random CFGs incl. irreducible loops), `tools/litcheck.py` (literal parsing vs exact rounding).

## Zero-touch invariant
No human reads, edits, or formats this code. Only LLMs. Optimize for: LLM token efficiency, zero ambiguity, compile speed, runtime speed on the target.
- No prose comments. Use `require` / `ensure` / `invariant` contracts in `.rig`; use `assert`-style checks in C.
- No colored or pretty output. All errors, dumps, and timings are single-line compact JSON on stderr:
  `{"err":"<code>","span":[start,end],"line":N,"expected":"...","got":"..."}`

## Target lock
- `x86_64-linux-znver3` only (Ryzen 7 5800X: 8C/16T, AVX2, 2x256-bit FMA, 64B lines, L1d 32KiB, L2 512KiB, L3 32MiB).
- RTX 3070 later via SPIR-V/Vulkan (slice 5).
- Zero target abstraction. No OS/arch enums. No `if windows`.
- Note: CI/cloud boxes may be Intel. Correctness tests must pass anywhere with AVX2+FMA+BMI2; perf tuning is only meaningful on the 5800X.

## Compiler architecture (v0 bootstrap in C)
- GNU C11, zero deps, no libc: `-nostdlib -static`, own `_start`, raw syscalls, own `memcpy`. Single file `src/rigc.c`. rigc itself needs AVX2+BMI2+SSE4.2 (`-march=x86-64-v3`).
- Global register variables: `w` (r15) = per-thread context `W`, `cp` (r14) = code emit pointer, `tp` (r13) = token cursor. Never call code that clobbers them.
- Memory: `mmap` MAP_NORESERVE, 1 GiB region set per thread (`tmp` reset per fn, `code`, `meta`, call refs, string refs, name table). Bump allocation, never `free()`. Source is `mmap`ed with zero padding.
- Pipeline:
  1. `scan` (serial, AVX2): items = lines starting with `fn ` / `soa ` at column 0. Parse all `soa`. Parse every `@inline` fn into a template.
  2. Chunks = consecutive items >= `--chunk` bytes (default 32768). Threads (raw `clone` + futex, main thread works too) take chunks from an atomic counter. Output is identical for any thread count.
  3. Per fn: [cache lookup] -> `lex` (AVX2, token = whitespace/bracket-delimited word) -> `parse` to flat `Ins[]` (values = u32 ids, use counts kept while parsing; `@inline` call sites expand templates in place) -> `unroll_pass` -> `prep` (cmp+br fusion, address folding `[base+idx*scale+disp]`, load-op fusion) -> `analyze` (RPO, dominators = strict-SSA check `use_not_dominated`, interval hull + back-edge extension, loop-depth weights) -> `regalloc` (linear scan, hints, weighted eviction) -> `emit_fn` -> `finish_fn` (rel8 relaxation, alignment padding, per-fn const pool, copy into chunk).
  4. `link` (serial): fn table, `call_sig`/`undef_fn`/`no_main`, patch call rel32 and string `lea`, entry stub, strings. `writev`.
- Errors in worker threads: recorded per chunk, lowest chunk index is reported (deterministic).
- Custom ABI (not SysV): no frame pointer, no stack alignment guarantee, rsp-relative spill slots.
  - GPR pool (14): rax rcx rdx rsi rdi r8 r9 r10 (caller-saved) + rbx rbp r12-r15 (callee-saved). Scratch: r11. Extra temps are pushed/popped (`tmp_gp`).
  - Vector pool: ymm0-11 caller-saved, ymm12-14 callee-saved, ymm15 scratch.
  - Args: int/ptr/bool rdi rsi rdx rcx r8 r9 (max 6), f64/f32/f32x8 ymm0-7 (max 8). Return rax / ymm0. Entry stub: `call main; mov rdi,rax; mov eax,60; syscall`.
  - Clobbers: call = all caller-saved; syscall = rax rcx r11 + used arg regs; div/rem = rax rdx (dividend may sit in rax if it dies there).
  - Hints (in order): use-site reg (call arg, ret, syscall arg) -> edge-target param reg (chained) -> dying operand reg -> incoming edge arg reg -> fixed result reg.
  - No free reg -> evict the active value with the lowest loop-weighted use count, or spill the new one. Slots never reused.
  - Block args / call args / fn params = parallel move (cycle temp r11 / ymm15, mem->mem via push/pop).
  - Shrink-wrap: if the entry block branches to a `ret` block and neither needs the frame, the prologue moves to the other successor.
- Emit rules: `lea` for 3-operand add / mul by 3,5,9; `shl` for mul by 2^k; BMI2 `shlx/shrx/sarx` for variable shifts; `test r,r` for cmp 0; `xor r32,r32` zero; imm8 forms; rel8 jumps; 2-byte VEX when possible; float consts rip-relative from a per-fn pool; aligned `load.f32x8` may fuse into the consumer (then it no longer faults on misalignment).
- Cache (`--cache FILE`): key = 128-bit hash of the fn item text mixed with env (compiler version, `--regs`, relax/shrink flags, all `soa` texts, all `@inline` fn texts). Entry = code + call refs + string refs (names/strings stored inline). Append-only; rewritten compact when > 4x live size. Any mismatch -> recompile, never wrong code.
- Goal: self-host rigc in rigc ASAP.

## Language: `.rig` = typed SSA source
- One canonical way to write everything. No infix, no precedence, no inference, no implicit casts, no macros, no overloading, no implicit heap allocs.
- Every SSA value has an explicit type: `%x: f32x8 = fma.f32x8 %a, %b, %c`.
- Plain-word ops: `add`, `fma`, `load`, `br`, `ret`.
- Blocks with params: `loop(%i: i64):`, `br loop(%next)`.
- Hardware types map 1:1 to ymm: `f32x8 f64x4 i32x8 u8x32` (only `f32x8` implemented).
- Fn headers carry `effects [...]`, `require`, `ensure`, optional `perf_budget {...}` (not parsed yet).
- `soa` structs: each field is its own 64B-aligned array.
- `syscall(num, a1..a6)` is a builtin. No glibc ever.
- No build files: `rigc main.rig` follows imports (imports not implemented yet).

## Canonical layout (strict, enforced by the lexer)
- Tokens are separated by whitespace or by `( ) [ ] { } "`. Everything else belongs to a word.
- `fn` / `soa` start at column 0. Anything else at column 0 inside a fn is a block label.
- `,` and `:` attach to the word before them: `%a, %b`, `%x: i64`, `entry:`, `1:i64,`. `op.type` is one word. `->` and `=` are words.
- After `)` a separator is its own word: `loop(%i2), done` and `loop(%i: i64):`.
- Value names: any word chars. Fn / block / soa / field names: `[A-Za-z_][A-Za-z0-9_]*`. `fn` and `soa` are reserved.
- Integer literals: decimal or `0x` hex, optional `-`, no leading zeros. Float literals: `[-]digits[.digits][e[+-]digits]`, `inf`, `nan`; correctly rounded.

## Grammar as implemented
```
program  = (fn | soa)*
soa      = "soa" NAME "[" CAP "]" "{" FIELD ":" (i64|f64|f32) ("," ...)* "}"
fn       = "fn" NAME "(" params? ")" "->" TYPE ["@inline" | "@inline(" DEPTH ")"] "{" block+ "}"
params   = "%"NAME ":" TYPE ["@reduce"] ("," ...)*
block    = LABEL ["(" params ")"] ["@unroll(" N ")"] ["align(" 16|32|64 ")"] ":" inst* term      (LABEL ":" when no params/hints)
inst     = "%"NAME ":" TYPE "=" rhs | "call" NAME "(" args? ")" | ("store"|"storeu") "." TYPE opnd(ptr) "," opnd
rhs      = OP "." TYPE opnd "," opnd | "fma." VT opnd "," opnd "," opnd | CAST "." TYPE opnd
         | ("load"|"loadu") "." TYPE opnd(ptr) ["@prefetch(" l1|l2|l3 "," BYTES ")"] | "ptradd.ptr" opnd(ptr) "," opnd(i64)
         | "call" NAME "(" args? ")" | "syscall" opnd ("," opnd)*
         | "alloca" (LITERAL:i64 | SOANAME) | "sizeof" SOANAME | "field" SOANAME "." FIELD "," opnd(ptr) | "str" "\"...\""
term     = "ret" opnd? | "br" target | "br" opnd "," target "," target | "br.prob(" P ")" opnd "," target "," target
target   = LABEL ("(" args ")")?
opnd     = "%"NAME | LITERAL ":" TYPE
TYPE     = i64 | f64 | f32 | f32x8 | ptr | bool | void        VT = f64 | f32 | f32x8
OP       = add sub mul div rem and or xor shl shr sar (i64) | and or xor (bool) | add sub mul div (f64 f32 f32x8)
         | eq ne lt le gt ge (i64, f64; eq ne also bool, ptr) -> bool
CAST     = sitofp.f64(i64) fptosi.i64(f64) zext.i64(bool) fpext.f64(f32) fptrunc.f32(f64)
           splat.f32x8(f32) inttoptr.ptr(i64) ptrtoint.i64(ptr)
```
- Values must be defined textually before use and dominate every use. `soa` may be declared anywhere. Entry block has no params. Every block ends in `br`/`ret`; no fallthrough. Max 16 block params / edge args.
- `fma.T a, b, c` = a*b + c. `load/store.f32x8` = aligned (`vmovaps`), `loadu/storeu.f32x8` = unaligned. `load/store` of `i64 ptr bool` move 8 bytes.
- `alloca` is static per instruction (same address every loop iteration), 64B aligned, lives until fn returns. Max 1 GiB per fn; use mmap via `syscall 9` beyond that.
- `soa NAME[CAP]`: field k is a 64B-aligned array at `field` offset = sum of previous fields' `round64(CAP*elem_size)`. `sizeof` = total bytes.
- `str` = pointer to bytes after the code (read-only, no NUL added). Escapes: `\n \t \0 \\ \"`. One line only.
- `main() -> i64` is required; its return value is the process exit code. Literals: `42:i64`, `0xff:i64`, `1.5:f64`, `1.5:f32`, `0:ptr`, `1:bool`. No f32x8 literals: use `splat`.
- Float/vector code is VEX only. Tests assert zero legacy SSE.

## Hints (all explicit, none change results except `@reduce`)
- `@inline` on a fn: every call site (in any fn, any order in the file) is replaced by the body. `@inline(d)`: self-recursive calls are also expanded `d` levels (0..6), in the fn itself and at call sites. An `@inline` fn only inlines other `@inline` fns defined above it.
- `@unroll(n)` (2..16) on a self-loop block. Required shape, else `bad_unroll`:
  `L(%i: i64, ...) @unroll(n):` ... `%next: i64 = add.i64 %i, STEP:i64` (STEP > 0) ... `%more: bool = lt.i64 %next, %bound` ... `br %more, L(%next, ...), exit(...)`.
  `%bound` is a literal or defined outside the block; values defined in the block leave only through `br` args; `%i + n*STEP` must not overflow.
  Emits: guard -> unrolled loop (n bodies, one test) -> remainder loop (original block).
- `@reduce` on a param of an `@unroll` block: the param is an accumulator updated once per iteration by `add.T acc, v` or `fma.T x, y, acc` and passed back. The unrolled loop keeps n independent accumulators and adds them at exit (reassociates; exact for i64, changes float rounding).
- `br.prob(p) %c, a, b`: p = probability of `a`. The likely target falls through; blocks only reachable through edges with p <= 0.1 move to the end of the fn.
- `@prefetch(l1|l2|l3, BYTES)` after a load operand: `prefetcht0/1/2 [addr + BYTES]` before the load.
- `align(16|32|64)` on a block: pads with NOPs so the block starts at that alignment.

## Vertical slices (do one at a time, each ends in a running binary)
1. [x] Raw ELF64 hello: `_start` -> write "hello\n" -> exit(42). Binary < 2 KB.
2. [x] Typed SSA parser + i64/f64 arithmetic, blocks, branches, calls. `fib(35)` runs native. `rigc --map`.
   - Debt: `effects`/`require`/`ensure`/`perf_budget`, `mod`, imports not parsed yet.
3. [x] Pointers, slices, `soa`, `f32x8` with VEX `vmovaps`/`vfmadd231ps`. Zero legacy SSE in objdump.
   - Debt: no i32/u32/u8/i32x8/f64x4/u8x32 yet; no f32 compares; no byte loads; slices = ptr + i64 by convention; soa capacity is compile-time only.
4. [x] 100k-LOC synthetic generator + per-phase timings JSON in microseconds.
   - `tools/gen.py LINES SEED [hints]` simulates every fn in Python and bakes the expected hash into `main`; binary exits 0 iff compiler output matches.
4b. [x] Speed pass: no-libc build, AVX2 lexer, strict layout, new backend (addressing modes, fusion, custom ABI, shrink-wrap), threads, `--cache`, `@inline`, `@unroll`/`@reduce`, `br.prob`, `@prefetch`, `align`.
   - Baseline numbers of the previous compiler: `bench/baseline.json` (cloud Xeon 2.1 GHz, 4 vCPU). `python3 tools/bench.py --compare bench/baseline.json` prints the table.
   - Debt: per-fn clobber sets (conflicts with per-fn parallel compile and cache), live-range splitting, loop rotation for while-style loops, parallel `scan`, f64 `eq/ne` branch fusion, hint propagation through `zext`.
5. [ ] Stdlib: io_uring, 16-thread pinned pool (clone3, futex, sched_setaffinity), `--profile-json` via perf_event_open, SPIR-V hooks.

## Commands
- `make` -> builds `build/rigc`
- `make test` -> runs all oracle tests (needs objdump, readelf, python3)
- `make bench` -> compile + runtime benches as JSON lines; fails if the 100k-line compile >= 100 ms or any bench binary is wrong
- `build/rigc file.rig -o out` -> compile to static ELF
- `--time` -> stderr `{"us":{"read","scan","lex","parse","analyze","codegen","link","write","total"},"lines","fns","ins","bytes","threads","par_us","pre_us"}`. Phase values are CPU time summed over threads; `total` is wall time.
- `--map` -> one-line JSON manifest of fns (name, params, ret, addr, size) and soa layouts; writes no binary
- `--threads N` (default: online CPUs, max 64), `--chunk BYTES`, `--cache FILE`
- Test-only: `--regs N` (shrink both register pools), `--no-relax`, `--no-shrink`, `--lits` (file of `literal:type` lines -> hex bits)
- Tests: `tests/rig/*.rig` (run + exit code + objdump opcodes), `tests/err/*.rig` (must fail with the given code). Wire new ones into `tests/run.sh`.

## Git
- Commit and push directly to `main`.
