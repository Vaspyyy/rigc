# rigc

## Rule 0: oracle or it didn't happen
Every new instruction or feature ships with an oracle test in `tests/`:
compile a tiny program -> run the emitted ELF -> assert exact exit code + stdout -> `objdump -d -M intel` and assert the exact expected opcodes.
Never trust hand-written x86 ModR/M / REX / VEX bitfields without this. Run `make test` before every commit. All tests must pass.
- Every `run NAME CODE` in `tests/run.sh` also recompiles with `--regs 0|1|2|3|6` x `--threads 1|3 --chunk 1` (spill paths, parallel paths) and with `--cache` cold+warm (output must be byte-identical).
- Vector/float op oracles: `tools/vecref.py vecfp|vecshift|scalarfp` = independent Python model of the x86 semantics (NaN/zero rules of min/max, ordered compares, shift counts, cvt rounding/out of range); its output is the expected stdout of `tests/rig/<name>.rig`.
- Self-checking oracles: `tools/gen.py` (big programs; `hints` mode adds `@inline`/`@unroll` without changing results), `tools/cfgfuzz.py SEED NFN [hints]` (random CFGs incl. irreducible loops), `tools/litcheck.py` (literal parsing vs exact rounding).

## Zero-touch invariant
No human reads, edits, or formats this code. Only LLMs. Optimize for: LLM token efficiency, zero ambiguity, compile speed, runtime speed on the target.
- No prose comments. Use `require` / `ensure` / `invariant` contracts in `.rig`; use `assert`-style checks in C.
- No colored or pretty output. All errors, dumps, and timings are single-line compact JSON on stderr:
  `{"err":"<code>","file":"path","span":[start,end],"line":N,"expected":"...","got":"..."}` (`span` = byte offsets into all loaded files concatenated, `line` = line in `file`)

## Target lock
- `x86_64-linux-znver3` only (Ryzen 7 5800X: 8C/16T, AVX2, 2x256-bit FMA, 64B lines, L1d 32KiB, L2 512KiB, L3 32MiB).
- RTX 3070 later via SPIR-V/Vulkan (slice 5).
- Zero target abstraction. No OS/arch enums. No `if windows`.
- Note: CI/cloud boxes may be Intel. Correctness tests must pass anywhere with AVX2+FMA+BMI2; perf tuning is only meaningful on the 5800X.

## Compiler architecture (v0 bootstrap in C)
- GNU C11, zero deps, no libc: `-nostdlib -static`, own `_start`, raw syscalls, own `memcpy`. Single file `src/rigc.c`. rigc itself needs AVX2+BMI2+SSE4.2 (`-march=x86-64-v3`).
- Global register variables: `w` (r15) = per-thread context `W`, `cp` (r14) = code emit pointer, `tp` (r13) = token cursor. Never call code that clobbers them.
- Memory: `mmap` MAP_NORESERVE, 1 GiB region set per thread (`tmp` reset per fn, `code`, `meta`, call refs, string refs, name table). Bump allocation, never `free()`. Source is `mmap`ed with zero padding.
- THP: every anon map gets `MADV_NOHUGEPAGE` (with THP=always each first touch of a sparse region zero-fills 2 MiB: 16-thread 100k compile 8.1 -> 3.5 ms, tiny 0.52 -> 0.17 ms on the 5800X). Exception: the main thread's region keeps THP when the compile is single-threaded and the source is >= 1 MiB (dense use, ~5% faster; with workers its 2 MiB zero-fills would sit on the serial path).
- Name table (`hrg`, open addressing, 32 B `Slot`, gen-tagged so never cleared): sized per fn up front to pow2 >= max(128, 0.4 * tokens) (names are 8-19% of tokens), grows x4 only as fallback. New table pages are batch-populated with `MADV_POPULATE_WRITE` (per-thread high-water `hpop`), because a lookup reads a fresh page before the insert writes it (zero-page fault + COW fault). Giant 4.9k-line fn: 1036 -> 354 faults, 2.0 -> 1.4 ms.
- Output file: `unlink` then create, so rebuilding over a running binary works (O_TRUNC on a running exe = ETXTBSY; kernel 7.x keeps a threaded exe busy briefly after exit).
- Pipeline:
  0. Threads: `nt` = `--threads N`, default = CPUs in the affinity mask, halved when `/sys/devices/system/cpu/smt/active` is 1 (= physical cores; a `taskset` mask of distinct cores is halved too, use `--threads` there; 16 threads on the 5800X were no faster than 8 and burned ~20% more CPU). Workers start before chunking only when a parallel scan will run: right after `read` if the main file is >= 256 KiB, else right after imports are loaded if the combined source is >= 256 KiB (count = min(nt, bytes / chunk + 1)). Otherwise they start after chunking with min(nt, chunks). Then: main spawns worker 1, worker t spawns 2t and 2t+1 (binary tree, raw `clone`), so spawning overlaps the serial pre-phase. Workers sleep on futex `g.seq`; `g.job` = SCAN (help scan, then sleep again) or COMPILE (work_loop, then exit). A failed spawn zeroes the ctid of that whole subtree (join never waits on it). Surplus workers (nt > chunks) find no chunk and exit.
  1. `scan` (AVX2): items = lines starting with `fn ` / `soa ` / `import ` / `kernel fn ` at column 0. With workers and source >= 256 KiB it is parallel: 64 KiB blocks claimed by CAS on `g.sc_next` = (gen << 32 | block); before changing scan params main parks `sc_next` at (gen+1 << 32 | 0xFFFFFFFF) so a helper holding an old value can only fail its CAS; each block writes its items into its own section of `g.items` (a newline at a block's last byte belongs to that block), main merges in block order, then `scan_finish` (item ends, `@inline` flags) runs serially. If there is any `import`, all files are read into one contiguous buffer (each file once) and scanned again. Parse all `soa` (serial). Compile every `kernel fn` to SPIR-V (serial, source order), then every fn they call, transitively, as SPIR-V functions (first-call order; `kernel_calls_check`: call signatures + recursion). Parse every `@inline` fn into a template.
  2. Chunks = consecutive items >= `--chunk` bytes (default 32768). Work queue = chunks sorted by byte size, largest first (a giant fn no longer starts last and runs alone); threads (main works too) take queue slots from an atomic counter. Output is identical for any thread count (chunk layout follows chunk index, not processing order).
  3. Per fn: [cache lookup] -> `lex` (AVX2, token = whitespace/bracket-delimited word) -> `parse` to flat `Ins[]` (values = u32 ids, use counts kept while parsing; `@inline` call sites expand templates in place) -> `unroll_pass` -> `prep` (cmp+br fusion, address folding `[base+idx*scale+disp]`, load-op fusion) -> `analyze` (RPO, dominators = strict-SSA check `use_not_dominated`, interval hull + back-edge extension, loop-depth weights) -> `regalloc` (linear scan, hints, weighted eviction) -> `emit_fn` -> `finish_fn` (rel8 relaxation, alignment padding, per-fn const pool, copy into chunk).
  4. `link` (serial): fn table, `call_sig`/`undef_fn`/`no_main`, effects closure over direct calls (`effect_violation`), patch call/`fnaddr`/`spawn` rel32 and string `lea`, entry stub, strings. `writev`.
- Errors with threads: the failing thread keeps only its lowest-index error (`W.kerr`, `kerr_ci1` = chunk index + 1; `Chunk.em`/`errlen` point at it, a replaced entry gets `errlen` 0), `__builtin_longjmp`s back into `work_loop`, zeroes its per-fn scratch (`W.toks` .. `W.ph`, keeping `gen` and the region pointers; regions are never rewound because the main thread's `meta` holds shared tables) and keeps claiming; chunks with a higher index than the lowest error seen so far (`g.err_min1`, atomic min) are skipped. The recovery path allocates nothing (an allocation failure there used to recurse until it crashed). Every chunk is always checked, so the lowest chunk index with an error is reported, same as `--threads 1` (needed since the queue is size-ordered; tests `errmulti`, `errmulti:vlimit*`).
- Custom ABI (not SysV): no frame pointer, no stack alignment guarantee, rsp-relative spill slots.
  - GPR pool (14): rax rcx rdx rsi rdi r8 r9 r10 (caller-saved) + rbx rbp r12-r15 (callee-saved). Scratch: r11. Extra temps are pushed/popped (`tmp_gp`).
  - Vector pool: ymm0-11 caller-saved, ymm12-14 callee-saved, ymm15 scratch.
  - Args: int/ptr/bool rdi rsi rdx rcx r8 r9 (max 6), f64/f32/f32x8 ymm0-7 (max 8). Return rax / ymm0. Entry stub: `call main; mov rdi,rax; mov eax,231; syscall` (exit_group, kills all threads).
  - Clobbers: call/icall = all caller-saved; syscall = rax rcx r11 + used arg regs; spawn = rax rcx rdx rsi rdi r10 r11; div/rem = rax rdx (dividend may sit in rax if it dies there); atomic_cas = rax (expected value may sit in rax).
  - Hints (in order): use-site reg (call arg, ret, syscall arg) -> edge-target param reg (chained) -> dying operand reg -> incoming edge arg reg -> fixed result reg.
  - No free reg -> evict the active value with the lowest loop-weighted use count, or spill the new one. Slots never reused.
  - Block args / call args / fn params = parallel move (cycle temp r11 / ymm15, mem->mem via push/pop).
  - Shrink-wrap: if the entry block branches to a `ret` block and neither needs the frame, the prologue moves to the other successor.
- Emit rules: `lea` for 3-operand add / mul by 3,5,9; `shl` for mul by 2^k; BMI2 `shlx/shrx/sarx` for variable shifts; `test r,r` for cmp 0; `xor r32,r32` zero; imm8 forms; rel8 jumps; 2-byte VEX when possible; float consts rip-relative from a per-fn pool; aligned `load.f32x8` may fuse into the consumer (then it no longer faults on misalignment).
- Cache (`--cache FILE`): `RIGC_VERSION` = 5. key = 128-bit hash of the fn item text mixed with env (compiler version, `--regs`, relax/shrink/contracts flags, all `soa`, `kernel` and `@inline` fn texts, the SPIR-V blob). Entry = code + call refs + string refs (names/strings stored inline). Append-only; rewritten compact when > 4x live size. Any mismatch -> recompile, never wrong code.
- Goal: self-host rigc in rigc ASAP.

## Language: `.rig` = typed SSA source
- One canonical way to write everything. No infix, no precedence, no inference, no implicit casts, no macros, no overloading, no implicit heap allocs.
- Every SSA value has an explicit type: `%x: f32x8 = fma.f32x8 %a, %b, %c`.
- Plain-word ops: `add`, `fma`, `load`, `br`, `ret`.
- Blocks with params: `loop(%i: i64):`, `br loop(%next)`.
- Hardware types map 1:1 to ymm: `f32x8 f64x4 i32x8 u8x32` (`f64x4` not implemented).
- Fn headers carry `effects [...]`, `require`, `ensure`, optional `perf_budget {...}` (`perf_budget` not parsed yet).
- `soa` structs: each field is its own 64B-aligned array.
- `syscall(num, a1..a6)` is a builtin. No glibc ever.
- No build files: `rigc main.rig` follows imports.

## Canonical layout (strict, enforced by the lexer)
- Tokens are separated by whitespace or by `( ) [ ] { } "`. Everything else belongs to a word.
- `fn` / `soa` / `import` / `kernel fn` start at column 0. Anything else at column 0 inside a fn is a clause, `{`, or a block label.
- `,` and `:` attach to the word before them: `%a, %b`, `%x: i64`, `entry:`, `1:i64,`. `op.type` is one word. `->` and `=` are words.
- After `)` a separator is its own word: `loop(%i2), done` and `loop(%i: i64):`.
- Value names: any word chars. Fn / block / soa / field names: `[A-Za-z_][A-Za-z0-9_]*`. `fn` and `soa` are reserved.
- Integer literals: decimal or `0x` hex, optional `-`, no leading zeros. Float literals: `[-]digits[.digits][e[+-]digits]`, `inf`, `nan`; correctly rounded.

## Grammar as implemented
```
program  = (import | fn | kernel | soa)*
kernel   = "kernel" fn                                          (+ clause "workgroup" "[" X "," Y "," Z "]", default [64,1,1])
import   = "import" "\"" PATH "\""          (std/x.rig -> <rigc>/../std/x.rig, else relative to importing file; each file loaded once)
soa      = "soa" NAME "[" CAP "]" "{" FIELD ":" (i64|f64|f32) ("," ...)* "}"
fn       = "fn" NAME "(" params? ")" "->" TYPE ["@inline" | "@inline(" DEPTH ")"] clause* "{" block+ "}"
clause   = "effects" "[" EFFECT ("," EFFECT)* "]"                 EFFECT = pure | no_syscall | no_alloc | leaf
         | "require" "{" (inst | "check" opnd(bool))* "}"
         | "ensure" ("(" "%"NAME ")")? "{" (inst | "check" opnd(bool))* "}"   (name binds the return value; omit for void)
params   = "%"NAME ":" TYPE ["@reduce"] ("," ...)*
block    = LABEL ["(" params ")"] ["@unroll(" N ")"] ["align(" 16|32|64 ")"] ":" inst* term      (LABEL ":" when no params/hints)
inst     = "%"NAME ":" TYPE "=" rhs | "call" NAME "(" args? ")" | "icall" opnd(ptr) "(" args? ")"
         | ("store"|"storeu") "." TYPE opnd(ptr) "," opnd | ("store8"|"store16"|"store32") ".i64" opnd(ptr) "," opnd
         | "atomic_store.i64" opnd(ptr) "," opnd | "fence"
rhs      = OP "." TYPE opnd "," opnd | "fma." VT opnd "," opnd "," opnd | CAST "." TYPE opnd
         | ("load"|"loadu") "." TYPE opnd(ptr) ["@prefetch(" l1|l2|l3 "," BYTES ")"] | ("load8"|"load16"|"load32") ".i64" opnd(ptr)
         | "ptradd.ptr" opnd(ptr) "," opnd(i64)
         | "call" NAME "(" args? ")" | "icall" opnd(ptr) "(" args? ")" | "syscall" opnd ("," opnd)*
         | "atomic_add.i64" p "," v | "atomic_cas.i64" p "," expected "," new | "atomic_load.i64" p   (all return old/current i64)
         | "global_id" 0|1|2:i64 (kernel only) | "spirv_module" (ptr to [u64 nbytes][SPIR-V words] of all kernels)
         | "select." T opnd(bool) "," a "," b   (T = i64|ptr|bool via test+cmov; f32|f64 via mov+neg+vmovq xmm15 mask + vblendvps/vblendvpd (branchless); kernels OpSelect)
         | "select." VT8 opnd(VT8 mask) "," a "," b   (VT8 = f32x8|i32x8; per lane: mask sign bit ? a : b; vblendvps dst, b, a, mask; not in kernels)
         | "fnaddr" NAME | "spawn" NAME "," opnd(stack_top ptr) "," opnd(arg ptr) "," opnd(tid_word ptr)
         | "alloca" (LITERAL:i64 | SOANAME) | "sizeof" SOANAME | "field" SOANAME "." FIELD "," opnd(ptr) | "str" "\"...\""
term     = "ret" opnd? | "br" target | "br" opnd "," target "," target | "br.prob(" P ")" opnd "," target "," target
target   = LABEL ("(" args ")")?
opnd     = "%"NAME | LITERAL ":" TYPE
TYPE     = i64 | f64 | f32 | f32x8 | u8x32 | i32x8 | ptr | bool | void        VT = f64 | f32 | f32x8
OP       = add sub mul div rem and or xor shl shr sar (i64) | and or xor (bool) | add sub mul div min max (f64 f32 f32x8)
         | add sub and or xor andn eq gt min max (u8x32) | add sub mul and or xor andn eq gt min max shl shr sar (i32x8)   (vector eq/gt -> same vector type, lanes all-ones/zero)
         | and or xor andn eq ne lt le gt ge (f32x8)   (compares -> f32x8 lane mask all-ones/zero, ordered quiet: NaN -> false, except ne = unordered: NaN -> true, vcmpps imm 0x04)
         | eq ne lt le gt ge (i64, f64, f32; eq ne also bool, ptr) -> bool   (f64/f32: vucomisd/vucomiss; NaN -> false except ne -> true; lt/le/gt/ge fuse with br, eq/ne do not)
           andn a, b = ~a & b. min/max: f32x8/f64/f32 = vminps/vmaxps/vminsd/vmaxsd/vminss/vmaxss (x86: NaN in either operand or min(+0,-0) -> b; never
           commuted), i32x8 signed vpminsd/vpmaxsd, u8x32 unsigned vpminub/vpmaxub. No min/max for i64.
           i32x8 shifts: count = i64 LITERAL (vpslld/vpsrld/vpsrad imm8, ymm source only; literal clamped to 255 as unsigned, so -1 -> 255)
           or i32x8 per-lane count (vpsllvd/vpsrlvd/vpsravd). Counts >= 32 (unsigned): shl/shr -> 0, sar -> sign fill. Non-literal i64 count -> bad_literal.
CAST     = sitofp.f64(i64) sitofp.f32(i64) fptosi.i64(f64 | f32) zext.i64(bool) fpext.f64(f32) fptrunc.f32(f64)
           (sitofp.f32 = vcvtsi2ss, one rounding to nearest even, not via f64; fptosi.i64 truncates, vcvttsd2si/vcvttss2si, NaN/out of range -> 0x8000000000000000 on the CPU, undefined on the GPU)
           bitcast.i64(f32 | f64) bitcast.f32(i64) bitcast.f64(i64)   (bits unchanged: f32 -> low 32 bits, upper 32 zero (vmovd); f64 <-> i64 all 64 bits (vmovq); bitcast.f32 takes the low 32 bits)
           abs.{f32x8,f64,f32} (clears the sign bit, also of NaN: vpslld/vpsllq 1 then vpsrld/vpsrlq 1, no constant) ceil trunc round .{f32x8,f64,f32} (vroundps/sd/ss imm 10 / 11 / 8;
           round = nearest, ties to even: round(2.5) = 2, round(-0.5) = -0.0; GPU uses GLSL RoundEven, never GLSL Round) 
           fptosi.i64 and bitcast.i64 are the only ops whose source type comes from the operand (the result type cannot tell f32 from f64).
           splat.f32x8(f32) splat.u8x32(i64 low byte) splat.i32x8(i64 low 32) inttoptr.ptr(i64) ptrtoint.i64(ptr)
           movemask.i64(u8x32: bit i = top bit of byte i) popcnt.i64 tzcnt.i64 lzcnt.i64 (i64; tzcnt/lzcnt of 0 = 64)
           bswap.i64(i64: byte order reversed; reg -> `bswap r64`, a single-use `load.i64` in the same block or a spilled operand -> `movbe r64, m64` (Zen 3 has MOVBE), constant folded; not in kernels)
           sqrt.{f32x8,f64,f32} (vsqrtps/sd/ss; sqrt(-x) = default NaN) floor.{f32x8,f64,f32} (vroundps/sd/ss imm 9: floor, no precision exception; floor(-0.5) = -0.0)
           fptosi.i32x8(f32x8: truncating vcvttps2dq; NaN/out of range -> 0x80000000) sitofp.f32x8(i32x8: vcvtdq2ps, round to nearest even)
           bitcast.i32x8(f32x8) bitcast.f32x8(i32x8) (same bits, plain register move or none)
           The result type in the op word picks the variant (fptosi.i32x8 vs fptosi.i64). Kernels: sqrt/floor/ceil/trunc/round/abs (and min/max) of f32/f64 only (not f32x8).
```
- Values must be defined textually before use and dominate every use. `soa` may be declared anywhere. Entry block has no params. Every block ends in `br`/`ret`; no fallthrough. Max 16 block params / edge args.
- `fma.T a, b, c` = a*b + c. `load/store.f32x8` = aligned (`vmovaps`), `loadu/storeu.f32x8` = unaligned. `load/store` of `i64 ptr bool` move 8 bytes.
- `alloca` is static per instruction (same address every loop iteration), 64B aligned, lives until fn returns. Max 1 GiB per fn; use mmap via `syscall 9` beyond that.
- `soa NAME[CAP]`: field k is a 64B-aligned array at `field` offset = sum of previous fields' `round64(CAP*elem_size)`. `sizeof` = total bytes.
- `load8/load32.i64` zero-extend 1/4 bytes into i64; `store8/store32.i64` write only the low 1/4 bytes (needed for u32 ring indices next to kernel-written fields). For signed i32: `shl 32` then `sar 32`.
- Contracts: `require` runs before the entry block (can use params). `ensure` runs on every `ret` (every `ret v` becomes `br __post(v)`), can use params + the bound return value, not body values. A failed `check` writes `{"contract":"require|ensure","fn":NAME,"check":K}\n` to fd 2 and exit_group(134). K counts checks per clause from 0. `--no-contracts` compiles checks away (clause values still computed). Trap blocks are laid out cold (end of fn). Contracts of an `@inline` fn are inlined with it.
- Effects (checked at link time, transitively through direct calls and `spawn`): `pure` = no store/atomic write/fence/syscall/spawn/icall (loads allowed); `no_syscall` = no syscall/spawn/icall; `no_alloc` = no alloca/icall; `leaf` = no calls in this fn (an inlined call still counts). Violation -> `effect_violation` at the clause. `--map` shows declared `effects`, inferred `does` (syscall, alloc, write, indirect, call) and require/ensure counts.
- Atomics: `atomic_add` = lock xadd, `atomic_cas` = lock cmpxchg, `atomic_store` = xchg (seq_cst), `atomic_load` = mov (x86 acquire), `fence` = mfence. i64 only. Futex words are the low 32 bits of an i64 slot.
- `icall` = indirect call through a `fnaddr` ptr (`call rax`). Signature is NOT checked: caller must match the target fn exactly. `fnaddr` of an `@inline` fn gives its out-of-line copy.
- `spawn F, top, arg, tidp` = raw `clone` (VM|FS|FILES|SIGHAND|THREAD|SYSVSEM|PARENT_SETTID|CHILD_CLEARTID). F must be `(ptr) -> void`. `top` must be 16B aligned. Child runs F(arg) then exits the thread. Kernel writes tid to `*tidp` and zeroes + futex-wakes it on exit (use for join). Returns tid or -errno.
- Process exit (`main` return) uses `exit_group`, killing all threads.
- `str` = pointer to bytes after the code (read-only, no NUL added). Escapes: `\n \t \0 \\ \" \xHH` (exactly two hex digits, either case; else `bad_literal`). One line only.
- `load16.i64` zero-extends 2 bytes (`movzx r32, WORD PTR`), `store16.i64` writes the low 2 bytes (`66 89` / `66 C7 imm16`); same address folding as load8/store8. Not in kernels (`not_in_kernel`).
- `main() -> i64` or `main(%argc: i64, %argv: ptr, %envp: ptr) -> i64` is required (argv/envp = NULL-terminated arrays of C strings; entry stub: rdi=[rsp], rsi=rsp+8, rdx=rsi+8*argc+8). Any other signature -> `main_sig`. Its return value is the process exit code. Literals: `42:i64`, `0xff:i64`, `1.5:f64`, `1.5:f32`, `0:ptr`, `1:bool`. No vector literals (f32x8/u8x32/i32x8): use `splat`.
- Int vectors (u8x32, i32x8) live in ymm like f32x8 (same vector pool, 32B spill slots, ymm args/return, ymm12-14 across calls). `load/store` = vmovdqa (32B aligned), `loadu/storeu` = vmovdqu; register moves/spills use vmovaps/vmovups. add/sub wrap; `gt` is a signed compare (vpcmpgtb/d). splat = vmovd+vpbroadcastb/d (or broadcast from a stack slot / rip constant). movemask = vpmovmskb. i32x8 shifts exist (see OP); no u8x32 shifts, no shuffles yet.
- Load-op fusion applies to int-vector binops too (operands swapped only for commutative ops: add mul and or xor eq, and int min/max; never for sub/gt/andn/compares/float min-max). A fused aligned load no longer faults on misalignment (same as f32x8).
  It also covers f32x8 and/or/xor/andn/min/max/compares, f64/f32 min/max and the per-lane count of variable i32x8 shifts (vpsllvd ymm, ymm, m256). Not: literal shifts, select, unary ops.
- VEX imm8 forms: `vcmpps` predicate imm8 (eq 0x00, lt 0x11, le 0x12, gt 0x1E, ge 0x1D), `vroundps/sd/ss` imm8 9, `vpslld` count imm8, `vblendvps` mask register in imm8[7:4]. A RIP-relative operand is never combined with a trailing imm8 (pool fixups assume disp32 ends the instruction): floor of a literal loads the constant into a register first.
- `tmp_vec2` excludes vector temps already taken by the same instruction (vector select may need two: b and mask when the dst is spilled).
- `select` emits test+cmovne/cmove (never xor-zeroes after the test). popcnt/tzcnt/lzcnt take reg or memory sources and fold constants.
- Float/vector code is VEX only. Tests assert zero legacy SSE.

## Hints (all explicit, none change results except `@reduce`)
- `@inline` on a fn: every call site (in any fn, any order in the file) is replaced by the body. A single-block `@inline` fn is spliced straight into the calling block (so it can be called inside an `@unroll` block); others split the block. `@inline(d)`: self-recursive calls are also expanded `d` levels (0..6), in the fn itself and at call sites. An `@inline` fn only inlines other `@inline` fns defined above it.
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
   - Debt: `perf_budget`, `mod` not parsed yet.
3. [x] Pointers, slices, `soa`, `f32x8` with VEX `vmovaps`/`vfmadd231ps`. Zero legacy SSE in objdump.
   - Debt: no i32/u32/u8 scalar types (use load8/load32 + shifts); no f64x4; no u8x32 shifts, no shuffles; no u8x32 select (vpblendvb); no constant folding of the new vector/float ops; slices = ptr + i64 by convention; soa capacity is compile-time only.
4. [x] 100k-LOC synthetic generator + per-phase timings JSON in microseconds.
   - `tools/gen.py LINES SEED [hints]` simulates every fn in Python and bakes the expected hash into `main`; binary exits 0 iff compiler output matches.
4b. [x] Speed pass: no-libc build, AVX2 lexer, strict layout, new backend (addressing modes, fusion, custom ABI, shrink-wrap), threads, `--cache`, `@inline`, `@unroll`/`@reduce`, `br.prob`, `@prefetch`, `align`.
   - Baseline numbers of the previous compiler: `bench/baseline.json` (cloud Xeon 2.1 GHz, 4 vCPU). `python3 tools/bench.py --compare bench/baseline.json` prints the table.
   - Debt: per-fn clobber sets (conflicts with per-fn parallel compile and cache), live-range splitting, loop rotation for while-style loops, parallel `scan`, f64 `eq/ne` branch fusion, hint propagation through `zext`, `@unroll` needs a single-block loop (multi-block `@inline` callees inside it -> `bad_unroll`).
5. [ ] Stdlib: io_uring, 16-thread pinned pool (clone3, futex, sched_setaffinity), `--profile-json` via perf_event_open, SPIR-V hooks.
   - [x] 5a thread pool: `std/thread.rig` = `thr_pool_new(n) -> ptr`, `thr_parallel_for(pool, fnaddr, ctx, n)` (job fn sig `(ptr ctx, i64 i) -> void`, caller thread also works), `thr_pool_join(pool)`. `thr_parallel_for_w(pool, fnaddr, ctx, n)`: job sig `(ptr ctx, i64 i, i64 worker) -> void`, worker = stable index in [0, nthreads] (workers 0..n-1, caller = nthreads; one thread per index at a time) for per-worker scratch. `thr_ncpu() -> i64` (sched_getaffinity popcount, >= 1). Header offset 24 = job mode (0 = 2-arg, 1 = 3-arg). Workers pinned to core `idx & 63` (pin failure ignored on small boxes). Futex sleep/wake, no spinning. Uses `clone` not `clone3` (same semantics, simpler).
     Pool header layout (bytes): 0 fn, 8 ctx, 16 n, 32 quit, 40 nthreads, 64 next (own line), 128 parked (own line), 192 gen (own line), 1024+64*i worker rec {pool, idx, tid_word}. Max 64 workers.
     Correctness rule: parallel_for returns only after every worker has parked, so no straggler can touch `next` of the next job.
   - [x] 5b `--profile-json`: compile, fork, child blocks on a pipe, parent opens perf counters on child pid (inherit=1 so threads count, enable_on_exec=1), child execs. Prints one JSON line to stdout:
     `{"exit","signal"?,"wall_ns","counters":{cycles,instructions,branches,branch_misses,cache_refs,cache_misses,l1d_read_access,l1d_read_miss,llc_read_miss,task_clock_ns,page_faults,context_switches,cpu_migrations},"derived":{ipc,branch_miss_rate,cache_miss_rate,l1d_miss_rate},"multiplexed","perf_event_paranoid","unavailable":{name:reason}}`
     Missing counters are `null` and listed in `unavailable` with the reason. Values are scaled by enabled/running when multiplexed. HW events exclude kernel; SW events do not, except: on EACCES (perf_event_paranoid >= 2, the desktop default) `task_clock_ns`/`page_faults` retry user-only. `context_switches`/`cpu_migrations` then stay unavailable (user-only always reads 0).
     Cloud VMs have no PMU: only SW counters work there (ENOENT for HW). Zen 3 has no generic LLC event: `llc_read_miss` is ENOENT there.
   - [x] 5c io_uring: `std/uring.rig` = `uring_new(entries) -> ptr` (null on failure), `uring_prep_rw(u, op, fd, buf, len, off) -> i64` (returns user_data tag = SQ tail, or -1 if full), `uring_submit(u, n, wait) -> i64` (io_uring_enter, GETEVENTS if wait>0), `uring_reap(u, out16) -> i64` (1 if a CQE was popped: out[0]=user_data, out[8]=res sign-extended).
     Assumes IORING_FEAT_SINGLE_MMAP (kernel >= 5.4). Opcodes: NOP 0, READ 22, WRITE 23 (off -1 = current position for pipes/tty).
     Control block (mmap'd 4 KiB): 0 fd, 8 ring ptr, 16 sqes ptr, 24 sq_entries, 256.. io_uring_params (sq_off at 296.., cq_off at 336..).
   - [x] 5d GPU (headless RTX 3070 tests; original dispatch also verified on lavapipe):
     - `kernel fn` -> SPIR-V 1.5 (Vulkan 1.2), PhysicalStorageBuffer64: a kernel `ptr` is a GPU buffer device address, so ptradd/load/store work like CPU code. Params arrive as push constants, 8 bytes per param in order (max 16 = 128 B). Types: i64, ptr, f32, f64 (bool only as values).
     - Kernel subset: int/bool/f32/f64 ops, cmp, casts (no splat/movemask/popcnt/tzcnt/lzcnt), fma (GLSL Fma), sqrt/floor/min/max of f32/f64 (GLSL.std.450 Sqrt 31, Floor 8, FMin 37, FMax 40; NaN results are undefined on the GPU, unlike the CPU rule), load/store.{i64,ptr,f32,f64} (aligned), load32/store32.i64 (u32 in GPU memory, OpUConvert to/from u64), select (OpSelect), ptradd, global_id, call, br, ret, f32 compares (OpFOrd*, ne = OpFUnordNotEqual), abs/ceil/trunc/round (GLSL FAbs 4, Ceil 9, Trunc 3, RoundEven 2), sitofp.f32/fptosi.i64(f32) (OpConvertSToF/FToS), bitcast f32/f64 <-> i64 (OpBitcast, + OpUConvert for f32), load8/load16.i64 (emulated: aligned 32-bit load of the word holding the byte, shift, mask; load16 needs a 2-byte aligned address; store8/store16 stay CPU-only because a word read-modify-write would race with neighbour lanes). Kernel params: up to 16 of any kernel type (push constants), not the CPU 6+8 limit. GPU float ops are not bit-exact on odd inputs (denormals may flush to zero, NaN payloads/signs may change): compare GPU vs CPU only on normal values; pure bitcasts and integer ops are exact. Float add/sub/mul/div results are decorated `NoContraction` (no driver fma fusion). No 256-bit types. No icall/syscalls/alloca/atomics/vectors/contracts on kernels (`not_in_kernel`, span = the op word, `expected` names the fn).
     - Calls: a kernel (or a fn it calls) can `call` any ordinary fn whose body is kernel-legal; each called fn becomes one SPIR-V function (OpFunction/OpFunctionParameter/OpFunctionCall, OpReturnValue), compiled once however often it is called, and is still compiled for the CPU as usual, so one source runs on both (compare GPU against CPU results; drivers may contract mul+add into fma). Called fns: params/result i64|ptr|bool|f32|f64|void (else `not_in_kernel`); no `global_id` (`kernel_only`: pass it as a param); `@inline` is ignored on the GPU (plain function call; the driver inlines). Their `require`/`ensure` clauses are skipped on the GPU (not checked, not computed: there is no way to report a failure); they still run in the CPU build, so test contracts there. Recursion through fns called from kernels (direct or mutual) -> `kernel_recursion` at the call that closes the cycle. Calling a kernel -> `call_sig`; unknown fn -> `undef_fn`; mismatched args/result -> `call_sig`. Early `ret` inside a branch is fine (each such selection gets its own OpUnreachable merge block); a `ret` inside a loop body counts as a second loop exit (`kernel_cfg`), so leave loops through one exit block.
     - Structured CFG is derived automatically: block params -> OpPhi; loop = header with exactly one back edge (latch = continue target) and exactly one exit block (= loop merge); other conditional branches get OpSelectionMerge at the immediate post-dominator unless they break/continue. Violations -> `kernel_cfg` with a hint (e.g. "add a separate join block" when two constructs would share a merge).
     - `rigc f.rig --spirv out.spv` writes the module (main optional then). Every kernel test is validated with `spirv-val --target-env vulkan1.2`.
     - `tools/rigvk.c` (C, links libvulkan; `make gpu` -> build/rigvk) is the only libc/Vulkan code. rig binaries stay static/no-libc and talk to it over a shared memfd (dup2'd to fd 3 in the helper) + cross-process futexes.
       shm layout (little-endian u64 fields): control page | 1 MiB SPIR-V area at 4096 | 512 command records at 1052672 | page-rounded host heap at 1314816. Control offsets: 0 req, 8 done, 16 cmd (1 dispatch, 2 quit, 3 submit, 4 prepare), 24 status, 32 spv_off, 40/48/56 gx/gy/gz, 64 host heap device address, 72 heap_off, 80 ready (1 ok, -1 fail), 88 mode (1 import, 2 copy), 96 force_copy, 104 requested VRAM bytes, 112 VRAM device address, 120 record count, 128..255 push constants, 256..511 NUL-terminated entry name, 512 helper pid, 520 fd, 528 mapping size, 536 parent pid, 544 last submit ns, 552 terminal fault, 600 argv, 704 timespec. Old single-dispatch clients with heap_off=1052672 are accepted.
       Each 512-byte record has u64 kind/a/b/c at 0/8/16/24, push constants at 32, 256-byte NUL-terminated name at 160, elapsed ns at 416. Dispatch (1) uses group counts a/b/c. Copy (2) uses dst/src/bytes as GPU addresses and length, with disjoint ranges. Fill (3) uses dst/pattern/bytes, a repeating low u32, with 4-byte aligned offset and size. Both transfer operations require positive sizes fully within a heap. Invalid lists return -1 before queue submission.
     - `std/gpu.rig`: `gpu_open(helper_path, heap_bytes, force_copy)` and `gpu_open_ex(helper_path, heap_bytes, vram_bytes, force_copy)` return a handle or null. `gpu_open_checked(helper, heap_bytes, vram_bytes, force_copy, out_handle_ptr) -> status` exposes startup failures. VRAM size 0 disables the allocation. `gpu_vram(g)` returns its GPU address, never CPU mapped. Allocation uses device-local memory and checks the current heap budget when VK_EXT_memory_budget is present.
     - `gpu_load(g, spirv_module)`, `gpu_heap(g)`, `gpu_addr(g, cpu_ptr_in_heap)`, `gpu_pc(g)`, `gpu_dispatch(g, name, gx, gy, gz)`, `gpu_mode(g)`, `gpu_close(g)`. Write push constant k at byte 8*k. Names are NUL-terminated and limited to 255 bytes. `gpu_prepare(g, name)` compiles or reuses a pipeline for the loaded module. Cache grows on demand until close.
     - One caller per handle. `gpu_begin(g)` resets the list. `gpu_add_dispatch(g, name, gx, gy, gz)` snapshots name and 128 bytes from gpu_pc. All entries use the module loaded at submit. `gpu_add_copy(g, dst, src, bytes)` and `gpu_add_fill(g, dst, pattern, bytes)` take GPU addresses. Appends return 0 or -1 on overflow, which invalidates the list until begin. `gpu_submit(g) -> status` submits in order, with memory barriers, once and waits once. The list can be replayed. Copy mode stages the entire host heap in and out once per submit.
     - `gpu_time_ns(g)` reports the last successful submit or legacy dispatch. `gpu_step_ns(g, index)` reports an individual interval after successful list submission and before changing the list (-1 for invalid index). GPU timestamps include barriers and exclude pipeline setup, CPU staging and futex waits. Both return 0 for devices without queue timestamps. Status: 0 success, -1 invalid request or other failure, -2 helper died, -3 out of memory, -4 device lost. A Vulkan failure terminates the helper and latches its status. Futex waits check child liveness at least once a second. The helper arms PR_SET_PDEATHSIG and checks parent identity before Vulkan startup.
     - GPU oracles: `tests/gpu/e2e_vram.rig` exercises both heap modes and rejected lists. `tests/gpu/lifecycle.py` checks normal parent return and parent/child death, stdout EOF while the client is alive and stderr EOF after exit, injected device loss, and 65 prepared entry points. `tests/gpu/stencil.rig` runs a periodic 7-point f32 stencil plus constant heat input, 50 ping-pong steps and readback. Default test grid is 8^3. A benchmark argument selects 128^3. Only run after `pulse load` reports quiet. RTX 3070 median of three quiet runs: 106.751 ms imported host, 2.626 ms VRAM (one timed list, initialization and readback separate).
     - Cloud setup used: apt `spirv-tools mesa-vulkan-drivers libvulkan-dev vulkan-tools` (lavapipe = CPU Vulkan 1.4).
   - [x] 5e app stdlib (scalar; SIMD fast paths later). Tests: `tests/std/<m>.rig` + `tests/std.sh` (run by `make test`; default/--regs 0/--threads 3 --chunk 1, exact stdout, no legacy SSE). Shared check helper `tests/std/lib/t.rig`. Helpers `str_hex_digit`, `w_zeros`, `w_term_csi`, `time_clock_ns` are internal.
     - `std/mem.rig`: `mem_arena_new(bytes) -> ptr` (mmap NORESERVE; header 0 next, 8 end, 16 bytes; first alloc at +64; 0 if bytes < 64 or mmap fails), `mem_alloc(a, n, align) -> ptr` (0 if full; require align pow2, n >= 0), `mem_reset(a)`, `mem_copy(dst, src, n)` (forward: 32B vmovdqu loop, then 8B, then bytes; overlap only safe for dst <= src), `mem_set(dst, byte, n)` (32B storeu loop + overlapping final 32B store when n >= 32), `mem_eq(a, b, n) -> bool` (32B vpcmpeqb/vpmovmskb loop + overlapping final compare when n >= 32).
     - Bounded SIMD rule (mem + str): a 32B load/store is only issued when it lies fully inside [p, p+n); never touches bytes outside the range (tested against PROT_NONE guard pages, `tests/std/lib/simd.rig`).
     - `std/str.rig`: `str_len(cstr)` (SIMD: aligned 32B loads only, pointer aligned down to 32, movemask shifted by the misalignment; never crosses a page), `str_eq(a, an, b, bn)`, `cstr_eq(a, b)`, `str_starts_with(p, n, pre, pn)`, `str_find_byte(p, n, byte) -> idx|-1` (SIMD loadu loop + overlapping final vector), `str_find(hay, hn, needle, nn) -> idx|-1` (nn=0 -> 0; SIMD first-byte AND last-byte vpcmpeqb masks, candidates verified with mem_eq; 16 MiB absent-needle scan < 1 ms, ~65x the scalar version), `parse_i64(p, n, outpos)` (skips space/tab, optional '-', wraps; *outpos = index after digits or -1 and returns 0), `parse_u64_hex(p, n, outpos)` (skips space/tab, optional 0x/0X when a hex digit follows, either case).
     - `std/fmt.rig` (imports mem str io): writer = mmap [0 fd, 8 len, 16 cap | buf at +64]. `w_new(fd, cap) -> ptr|0`, `w_flush(w) -> written|0|-errno`, `w_bytes(w, p, n)` (flushes when full; n >= cap goes straight to io_write_all), `w_cstr`, `w_char`, `w_i64`, `w_u64_hex` (lowercase, no prefix), `w_i64_pad(w, v, width)` (spaces on the left), `w_f64(w, v, dec)` (dec clamped 0..9; half away from zero on the f64 product; `nan` `inf` `-inf`; sign printed iff v < 0, so -0.001 -> "-0.00", -0.0 -> "0.0"; |v| >= 9e18 prints ~17 significant digits then zeros), `fmt_i64(buf, v) -> len` (i64 min ok, max 20 bytes).
     - `std/io.rig`: `io_open(path, flags, mode)` (openat AT_FDCWD), `io_close(fd) -> i64`, `io_read`, `io_write_all(fd, p, n) -> n|-errno` (retries short writes and EINTR; write of 0 -> -5), `io_read_file(path, buf, cap) -> bytes|-errno` (reads to EOF or cap; fine for /proc), `dir_open(path) -> ptr|0` (mmap 36 KiB: 0 fd, 8 pos, 16 len, getdents64 buf 32 KiB at +4096), `dir_next(it) -> linux_dirent64|0` (skips . and ..), `ent_name(e)` (= e+19), `ent_type(e)` (4 dir, 8 file, 10 symlink, 0 unknown), `dir_close(it) -> i64` (close + munmap), `path_join(dst, a, b) -> len` (a + "/" + b + NUL; no slash added if a is empty or ends in '/').
     - `std/time.rig`: `time_now_ns()` (MONOTONIC), `time_wall_ns()` (REALTIME), `time_sleep_ns(ns)` (nanosleep, resumes on EINTR, ns <= 0 returns at once).
     - `std/term.rig` (imports fmt): `term_size(fd, out) -> 0|-errno` (out[0] cols, out[8] rows), `term_raw(fd, save64) -> 0|-errno` (TCGETS into save, TCSETS copy with ICANON|ECHO cleared, VTIME=1 VMIN=0), `term_restore(fd, save)`, `w_term_clear` (ESC[2J), `w_term_home` (ESC[H), `w_term_move(w, row, col)` (1-based ESC[r;cH), `w_term_hide_cursor` (ESC[?25l), `w_term_show_cursor` (ESC[?25h), `w_term_fg(w, n)` (ESC[38;5;nm), `w_term_reset` (ESC[0m).
     - `std/env.rig`: `env_get(envp, name) -> value ptr|0` (envp NULL-terminated "NAME=value"; envp 0 ok).
     - `std/shm.rig`: `shm_create(name, bytes) -> fd|-errno` (memfd_create CLOEXEC + ftruncate), `shm_map(fd, bytes) -> ptr|0` (MAP_SHARED), `futex_wait_shared(p, v, timeout_ns) -> 0|-11|-110` (non-private FUTEX_WAIT; timeout <= 0 = forever), `futex_wake_shared(p, n) -> woken`.
     - `std/mem.rig` (add): `mem_alloc_atomic(a, n, align) -> ptr` (thread-safe bump via atomic_cas loop on header `next`; 0 when full), `mem_count_byte(p, n, byte) -> count` (SIMD vpcmpeqb/vpmovmskb/popcnt, bounded).
     - `std/str.rig` (add): `str_rfind_byte(p, n, byte) -> last idx|-1` (SIMD backwards, lzcnt, bounded), `cstr_cmp(a, b)` (<0/0/>0, bytewise unsigned), `parse_i64_cstr(s, out) -> bool` (whole NUL-terminated string = optional '-' + >= 1 digit; rejects spaces/'+'/overflow; writes *out only on success).
     - `std/sort.rig` (imports mem str): `sort_ptrs(arr, n, cmp_fnaddr, scratch)` (stable bottom-up merge sort of n pointers; cmp `(ptr, ptr) -> i64` via icall, <= 0 keeps left; scratch = n pointers), `sort_cstrs(arr, n, scratch)` (cmp = cstr_cmp).
     - `std/fmt.rig` (add): `w_json_str(w, p, n)` (quoted JSON string; `"` and `\` escaped, bytes < 0x20 or >= 0x7f -> `\u00xx` lowercase).
     - `std/term.rig` (add, imports time): `term_raw_nosig(fd, save64)` (term_raw + ISIG cleared: Ctrl-C arrives as byte 3), `term_poll_key(fd, ms) -> byte|-1` (poll up to ms; on EOF/read error sleeps ms then -1 so frame loops never spin; ms 0 = non-blocking), `w_term_clear_eol` (ESC[K), `w_term_clear_below` (ESC[J).
     - `std/env.rig` (add): `env_auxv(envp, type) -> value|0` (skips past envp's NULL, scans auxv pairs; AT_PAGESZ 6, AT_CLKTCK 17).
     - `std/io.rig` (add): `io_stat(path, out) -> 0|-errno` (newfstatat AT_SYMLINK_NOFOLLOW; out[0] = type 4 dir / 8 file / 10 symlink / 0 other, out[8] = size).
     - `tests/std.sh` also runs `thread` (stdout = CPU count from os.sched_getaffinity) and `sort`.
     - `std/math.rig` (pure rig, no imports, every fn kernel-legal so kernels can call it; same code on CPU and GPU): `sin_f32 cos_f32 tan_f32 asin_f32 acos_f32 atan_f32 atan2_f32(y, x) exp_f32 exp2_f32 log_f32 log2_f32 pow_f32(x, y)` and `fract_f32(x)` (= x - floor x, GLSL), `clamp_f32(x, lo, hi)` (= min(max(x, lo), hi): NaN -> lo on the CPU), `mix_f32(a, b, t)` (= fma(t, b, fma(-t, a, a)): exact a at t=0 and b at t=1), `smoothstep_f32(e0, e1, x)` (GLSL, uses a div). Helpers `math_*` are internal.
       Algorithms: cephes f32 polynomials, Cody-Waite reduction with fma (pi/2 in 3 parts, ln2 in 2), branchless (selects only, no loops, no tables). sin/cos/tan: round(x*2/pi) quadrant; accurate to |x| <= 1e4 at least (tested), larger |x| degrade slowly, inf/NaN -> NaN. exp/exp2: 2^n applied as two exponent-bit multiplies (single rounding into denormals); overflow -> inf, underflow -> 0. log/log2: mantissa in [sqrt(.5), sqrt 2), denormal inputs scaled by 2^23; 0 -> -inf, < 0 -> NaN. pow: log2 of |x| as a hi/lo pair (2Sum/2Prod with fma), y*log2 as a pair, then exp2: ~1 ulp; C99 special cases (x^0 = 1, 1^y = 1, (-1)^+-inf = 1, 0^-y = inf, sign for odd integer y, negative x with non-integer y -> NaN). atan2: one division; atan2(+-inf, +-inf) -> NaN (not +-pi/4). Signed zero kept for sin tan asin atan.
       Measured max error vs f64 Python `math` (4096 points per range, `tools/mathref.py`, bounds enforced): sin 1.35 ulp ([-200, 200]; 1.28 on [-1e4, 1e4]), cos 1.42, tan 2.02, asin 1.61, acos 1.16, atan 1.04, atan2 1.35, exp 0.95, exp2 0.83, log 0.74, log2 1.12, pow 1.00 (x in [0.01, 100], y in [-10, 10]), mix 0.88 (in ulps of max(|a|,|b|)), smoothstep 2.9, fract/clamp exact.
       GPU (`tests/gpu/e2e_math.rig`, RTX 3070, same inputs): bit-identical to the CPU for sin cos exp exp2 log log2 pow fract clamp mix smoothstep; tan asin acos atan atan2 within 1-2 ulp of the CPU (Vulkan allows approximate OpFDiv/Sqrt). Kernel float add/sub/mul/div carry `NoContraction`, so the driver never fuses them into fma behind rig's back (rig fuses only where the source says `fma`).
       Tests: `tests/std/math.rig` + `tests/std/lib/mathsweep.rig` (`mathf(id, x, y)` dispatch shared by the CPU sweep and the GPU kernel; output bit-identical for default/--regs 0/--threads 3), `tests/std/math_special.rig` (exact bits for inf/NaN/zero/denormal cases, expected in `tests/std/math_special.want`).
     - Known limits: clause (require/ensure) value names share the fn's SSA namespace (pick distinct names). Tests: `tests/std.sh` requires vpcmpeqb/vpmovmskb/vmovdqu in std_str/std_mem and prints `{"bench":"str_find_1MiB","ms":..,"bytes":16777216}` (informational).

## Examples (`examples/`, tested by `tests/examples.sh`, run by `make test`)
- `examples/life.rig`: Game of Life. Grid rows = W+64 bytes (32 dead bytes each side, dead rows top/bottom), W % 32 == 0. Next gen = u8x32 neighbour sum (loadu at -1/+1, rows above/below), alive' = (n==3)|(alive&n==2); rows split by thr_parallel_for, double-buffered. xorshift64 seed (state = seed ^ 0x9E3779B97F4A7C15, alive iff (s>>32)&3==0), hash = FNV-1a 64 over W*H cells.
  `life [--headless] [--frames N] [--size WxH] [--seed S] [--pattern glider|random] [--dump]`; headless prints `gen=N alive=K hash=<hex>` (+ `#`/`.` grid with --dump). Interactive: term_raw + ISIG cleared (Ctrl-C = byte 3), poll 50 ms/frame, q/Ctrl-C quits and restores the tty. Reference: `tools/life_ref.py` (same args).
- `examples/pulse.rig`: /proc monitor. `pulse [--once] [--interval MS]`; --once samples twice (default 200 ms) and prints `{"cpu_pct","mem_total_kb","mem_avail_kb","load1","procs","top":[{"pid","comm","cpu_pct","rss_kb"}x<=10]}`. comm parsed up to the LAST ')'; CLK_TCK/page size from auxv; per-proc delta matched by pid+starttime.
- `examples/seek.rig`: `seek PATTERN [DIR]` = `grep -rn -F --exclude-dir=.git -I` (binary = NUL in first 1 KiB, symlinks skipped, no DIR -> paths without ./). Output deterministic: entries sorted bytewise per dir, files printed in walk order. Parallel: one `thr_parallel_for_w` job per file, per-worker buffer chosen by the worker index, results go to an atomic bump arena. Exit 0 match / 1 none / 2 error. /usr/include (4342 files): 52 ms vs grep 118 ms, identical output.
- `tests/examples.sh` (RIGC=...): compiles each example default, `--regs 0`, `--threads 3 --chunk 1`; life vs life_ref.py + glider shift; pulse JSON checks against /proc; seek vs grep on a fixture (build/t/seekfix) and the repo; tty tests drive the programs on a pty (q / Ctrl-C, terminal restored); checks vpcmpeqb/vpaddb/vpmovmskb and no legacy SSE.

## Verified on the real 5800X (2026-11-27, CachyOS kernel 7.3.6, GCC 16.2.1, THP=always, amd-pstate-epp performance, perf_event_paranoid=2)
- [x] `--profile-json` HW counters work (cycles, instructions, branches, l1d; ipc ~2.6 on tests/rig/threads.rig). `llc_read_miss` ENOENT (no generic LLC event on Zen 3).
- [x] `std/thread.rig` pins worker i to cpu i (verified via /proc/PID/task/*/status). SMT siblings are cpu i and i+8, so workers 0-7 = one per physical core.
- [x] `make test` passes (1154 ok; 1300 after the AVX2 renderer ops, 2026-11-28, incl. `tests/gpu/e2e.rig` `mathk` on the RTX 3070). `make bench` passes. Best-of runs, 5800X vs cloud Xeon (PR #1): 100k compile all threads 2.0 ms (Xeon 6.3), 1 thread 9.9 (14.4), whole process 2.1 (7.0), warm --cache 0.93 (2.4), tiny 0.22 (0.51), fib 30.2 (50.4), fib @inline 15.4 (31.8), saxpy 45.4 (46.1, DRAM-bound), dot 125 (183), dot @unroll 36.6 (57.4), loop 171 (261), mem 97 (147), calls 214 (260), calls @inline 101 (110).
- [x] `tests/gpu/e2e.rig` passes 5/5 on the RTX 3070; `gpu_mode` = 1 (zero-copy).
- Compiler threading (2026-11-28): 100k compile mean 4.4 -> 2.7 ms (hyperfine), best 3.6 -> 2.0 ms, peak RSS 14 -> 5.5 MiB. Fixes: largest-chunk-first queue (gen.py's 4.9k-line `main` used to start last), name table sized up front + batch-populated, main region THP only when single-threaded, physical-core default, tree spawn, parallel scan. 8 = 12 = 16 threads in wall time. Remaining serial path (~0.6 ms): read 0.09, scan ~0.17, 525 `soa` parsed serially ~0.13 (synthetic; real code has few), link+write ~0.2. Debt: parallel `soa` parse, batch-populate the code region (finish_fn = half of the remaining 444 faults).
- Desktop toolchain differences seen: GCC 16 `-Werror=unused-but-set-variable`; kernel 7.x ETXTBSY window; THP=always (cloud: madvise).

## Commands
- `make` -> builds `build/rigc`
- `make test` -> runs all oracle tests (needs objdump, readelf, python3)
- `make bench` -> compile + runtime benches as JSON lines; fails if the 100k-line compile >= 100 ms or any bench binary is wrong
- `build/rigc file.rig -o out` -> compile to static ELF
- `--time` -> stderr `{"us":{"read","scan","lex","parse","analyze","codegen","link","write","total"},"lines","fns","ins","bytes","threads","par_us","pre_us"}`. Phase values are CPU time summed over threads; `total` is wall time.
- `--map` -> one-line JSON manifest of fns (name, params, ret, addr, size) and soa layouts; writes no binary
- `--threads N` (default: physical cores in the affinity mask, max 64), `--chunk BYTES`, `--cache FILE`
- `make gpu` -> build/rigvk (needs vulkan headers + libvulkan; the only libc code in the repo)
- `--spirv out.spv` -> write the SPIR-V module of all `kernel fn`s (`main` optional then)
- `--no-contracts` -> drop require/ensure checks
- `--profile-json` -> compile, run the binary under perf counters, print one JSON line to stdout
- Test-only: `--regs N` (shrink both register pools), `--no-relax`, `--no-shrink`, `--lits` (file of `literal:type` lines -> hex bits)
- Tests: `tests/rig/*.rig` (run + exit code + objdump opcodes), `tests/err/*.rig` (must fail with the given code). Wire new ones into `tests/run.sh`.
- `skill/SKILL.md` = the global `rigc` skill (symlinked as `~/.claude/skills/rigc`): tells agents in other repos how to learn rig (reading order, starter, gotchas). Keep its section names, paths and gotchas in sync with this file.

## Git
- Commit and push directly to `main`.
