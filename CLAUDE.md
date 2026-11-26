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
- Pipeline per fn: parse -> flat `Ins[]` IR (values = u32 ids, literals are const values) -> RPO block order -> positions (2 per ins) -> bitset liveness (also rejects uses not dominated by a def: `use_not_dominated`) -> interval hull per value -> linear scan -> single-pass emit. No AST, no visitor classes, no LLVM.
- Regalloc rules:
  - GPR scratch (never allocated): rax rcx rdx r11. Pool: rsi rdi r8 r9 r10 (only for values whose interval touches no call/syscall) + rbx r12-r15 (callee-saved, pushed in prologue if used).
  - Vector scratch: xmm/ymm0-2. Pool: ymm8-15, only for values that touch no call (SysV has no callee-saved vector regs); else spill.
  - Call/syscall args are always sourced from callee-saved/stack/const, so loading arg regs never clobbers a source. Call result defined at pos+1 so it does not "touch" its own call.
  - No free reg -> spill current value to its own stack slot `[rbp - csave - off]` (slots never reused).
  - Block args = parallel move at the branch (cycle temp: rax / ymm0; mem-mem temp: r11 / ymm1). Fn params are staged via push/pop in the prologue.
  - int add/sub/mul/and/or/xor/cmp operate directly on allocated regs with imm32 when the constant fits. div/rem/shifts still go through rax/rcx.
- cmp+br fusion: an O_CMP whose bool is used only by the very next O_BRC emits `cmp`/`vucomisd` + `jcc` (no setcc/test, no reg for the bool). f64 eq/ne are not fused (need ZF+PF).
- Perf TODO (in order): drop `mov d,a` when a dies here and can be reused, spill-furthest-end heuristic, addressing modes for load/store.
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

## Grammar as implemented (slice 3)
```
program  = (import | fn | kernel | soa)*
kernel   = "kernel" fn                                          (+ clause "workgroup" "[" X "," Y "," Z "]", default [64,1,1])
import   = "import" "\"" PATH "\""          (std/x.rig -> <rigc>/../std/x.rig, else relative to importing file; deduped)
soa      = "soa" NAME "[" CAP "]" "{" FIELD ":" (i64|f64|f32) ("," ...)* "}"
fn       = "fn" NAME "(" params? ")" "->" TYPE clause* "{" block+ "}"
clause   = "effects" "[" EFFECT ("," EFFECT)* "]"                 EFFECT = pure | no_syscall | no_alloc | leaf
         | "require" "{" (inst | "check" opnd(bool))* "}"
         | "ensure" ("(" "%"NAME ")")? "{" (inst | "check" opnd(bool))* "}"   (name binds the return value; omit for void)
params   = "%"NAME ":" TYPE ("," ...)*
block    = LABEL ("(" params ")")? ":" inst* term
inst     = "%"NAME ":" TYPE "=" rhs | "call" NAME "(" args? ")" | "icall" opnd(ptr) "(" args? ")"
         | ("store"|"storeu") "." TYPE opnd(ptr) "," opnd | ("store8"|"store32") ".i64" opnd(ptr) "," opnd
         | "atomic_store.i64" opnd(ptr) "," opnd | "fence"
rhs      = OP "." TYPE opnd "," opnd | "fma." VT opnd "," opnd "," opnd | CAST "." TYPE opnd
         | ("load"|"loadu") "." TYPE opnd(ptr) | ("load8"|"load32") ".i64" opnd(ptr) | "ptradd.ptr" opnd(ptr) "," opnd(i64)
         | "call" NAME "(" args? ")" | "icall" opnd(ptr) "(" args? ")" | "syscall" opnd ("," opnd)*
         | "atomic_add.i64" p "," v | "atomic_cas.i64" p "," expected "," new | "atomic_load.i64" p   (all return old/current i64)
         | "global_id" 0|1|2:i64 (kernel only) | "spirv_module" (ptr to [u64 nbytes][SPIR-V words] of all kernels)
         | "fnaddr" NAME | "spawn" NAME "," opnd(stack_top ptr) "," opnd(arg ptr) "," opnd(tid_word ptr)
         | "alloca" (LITERAL:i64 | SOANAME) | "sizeof" SOANAME | "field" SOANAME "." FIELD "," opnd(ptr) | "str" "\"...\""
term     = "ret" opnd? | "br" target | "br" opnd "," target "," target
target   = LABEL ("(" args ")")?
opnd     = "%"NAME | LITERAL ":" TYPE
TYPE     = i64 | f64 | f32 | f32x8 | ptr | bool | void        VT = f64 | f32 | f32x8
OP       = add sub mul div rem and or xor shl shr sar (i64) | and or xor (bool) | add sub mul div (f64 f32 f32x8)
         | eq ne lt le gt ge (i64, f64; eq ne also bool, ptr) -> bool
CAST     = sitofp.f64(i64) fptosi.i64(f64) zext.i64(bool) fpext.f64(f32) fptrunc.f32(f64)
           splat.f32x8(f32) inttoptr.ptr(i64) ptrtoint.i64(ptr)
```
- Values must be defined textually before use. soa must be declared before use. Entry block has no params. Every block ends in `br`/`ret`; no fallthrough.
- `fma.T a, b, c` = a*b + c (vfmadd231). `load/store.f32x8` = aligned `vmovaps` (32B alignment required, faults otherwise); `loadu/storeu.f32x8` = `vmovups`.
- `alloca` is static per instruction (same address every loop iteration), 64B aligned, lives until fn returns. Max 1 GiB per fn; use mmap via `syscall 9` beyond that.
- `soa NAME[CAP]`: field k is a 64B-aligned array at `field` offset = sum of previous fields' `round64(CAP*elem_size)`. `sizeof` = total bytes.
- `load8/load32.i64` zero-extend 1/4 bytes into i64; `store8/store32.i64` write only the low 1/4 bytes (needed for u32 ring indices next to kernel-written fields). For signed i32: `shl 32` then `sar 32`.
- Contracts: `require` runs before the entry block (can use params). `ensure` runs on every `ret` (every `ret v` becomes `br __post(v)`), can use params + the bound return value, not body values. A failed `check` writes `{"contract":"require|ensure","fn":NAME,"check":K}\n` to fd 2 and exit_group(134). K counts checks per clause from 0. `--no-contracts` compiles checks away (clause values still computed).
- Effects (checked at compile time, transitively through direct calls): `pure` = no store/atomic write/fence/syscall/spawn/icall (loads allowed); `no_syscall` = no syscall/spawn/icall; `no_alloc` = no alloca/icall; `leaf` = no calls in this fn. Violation -> `effect_violation` at the clause. `--map` shows declared `effects`, inferred `does` (syscall, alloc, write, indirect, call) and require/ensure counts.
- Atomics: `atomic_add` = lock xadd, `atomic_cas` = lock cmpxchg, `atomic_store` = xchg (seq_cst), `atomic_load` = mov (x86 acquire), `fence` = mfence. i64 only. Futex words are the low 32 bits of an i64 slot.
- `icall` = indirect call through a `fnaddr` ptr. Signature is NOT checked: caller must match the target fn exactly.
- `spawn F, top, arg, tidp` = raw `clone` (VM|FS|FILES|SIGHAND|THREAD|SYSVSEM|PARENT_SETTID|CHILD_CLEARTID). F must be `(ptr) -> void`. `top` must be 16B aligned. Child runs F(arg) then exits the thread. Kernel writes tid to `*tidp` and zeroes + futex-wakes it on exit (use for join). Returns tid or -errno.
- Process exit (`main` return) uses `exit_group`, killing all threads.
- `str` = pointer to bytes in the code segment (read-only, no NUL added). Escapes: `\n \t \0 \\ \"`.
- ABI: int/ptr/bool args rdi rsi rdx rcx r8 r9 (max 6), f64/f32/f32x8 args xmm/ymm0-7 (max 8), return rax/xmm0/ymm0. Block args via push/pop (f32x8 = 32B on stack).
- `main() -> i64` is required; its return value is the process exit code. Literals: `42:i64`, `0xff:i64`, `1.5:f64`, `1.5:f32`, `0:ptr`, `1:bool`. No f32x8 literals: use `splat`.
- Float/vector code is VEX only. Tests assert zero legacy SSE.

## Vertical slices (do one at a time, each ends in a running binary)
1. [x] Raw ELF64 hello: `_start` -> write "hello\n" -> exit(42). Binary < 2 KB.
2. [x] Typed SSA parser + i64/f64 arithmetic, blocks, branches, calls, stack frames. `fib(35)` runs native. Add `rigc --map`.
   - Debt: `effects`/`require`/`ensure`/`perf_budget`, `mod`, imports not parsed yet.
3. [x] Pointers, slices, `soa`, `f32x8` with VEX `vmovaps`/`vfmadd231ps`. Zero legacy SSE in objdump.
   - Debt: no i32/u32/u8 value types (use load8/load32 + shifts); no i32x8/f64x4/u8x32; no f32 compares; slices = ptr + i64 by convention (no slice type); soa capacity is compile-time only.
4. [x] 100k-LOC synthetic generator + per-phase timings JSON in microseconds.
   - `tools/gen.py LINES SEED` emits int chains (all ops incl div/rem/shifts), loops with block params, if/else diamonds, calls, soa + f32x8 fma kernels. It simulates every fn in Python (i64 wraparound, C trunc division) and bakes the expected hash into `main`; binary exits 0 iff compiler output matches.
   - Baseline (cloud Xeon 2.3GHz): 104,935 lines, 2,689 fns -> ~20 ms total (parse ~14, analyze ~2, codegen ~2). Lexing + type checking happen inside parse (no separate phases).
   - Debt: parse is ~70% of time (char-at-a-time scanning, strtoll for literals). Value names use a per-fn gen-stamped hash table (max 65,536 named values per fn).
5. [ ] Stdlib: io_uring, 16-thread pinned pool (clone3, futex, sched_setaffinity), `--profile-json` via perf_event_open, SPIR-V hooks.
   - [x] 5a thread pool: `std/thread.rig` = `thr_pool_new(n) -> ptr`, `thr_parallel_for(pool, fnaddr, ctx, n)` (job fn sig `(ptr ctx, i64 i) -> void`, caller thread also works), `thr_pool_join(pool)`. Workers pinned to core `idx & 63` (pin failure ignored on small boxes). Futex sleep/wake, no spinning. Uses `clone` not `clone3` (same semantics, simpler).
     Pool header layout (bytes): 0 fn, 8 ctx, 16 n, 32 quit, 40 nthreads, 64 next (own line), 128 parked (own line), 192 gen (own line), 1024+64*i worker rec {pool, idx, tid_word}. Max 64 workers.
     Correctness rule: parallel_for returns only after every worker has parked, so no straggler can touch `next` of the next job.
   - [x] 5b `--profile-json`: compile, fork, child blocks on a pipe, parent opens perf counters on child pid (inherit=1 so threads count, enable_on_exec=1), child execs. Prints one JSON line to stdout:
     `{"exit","signal"?,"wall_ns","counters":{cycles,instructions,branches,branch_misses,cache_refs,cache_misses,l1d_read_access,l1d_read_miss,llc_read_miss,task_clock_ns,page_faults,context_switches,cpu_migrations},"derived":{ipc,branch_miss_rate,cache_miss_rate,l1d_miss_rate},"multiplexed","perf_event_paranoid","unavailable":{name:reason}}`
     Missing counters are `null` and listed in `unavailable` with the reason. Values are scaled by enabled/running when multiplexed. HW events exclude kernel; SW events do not.
     Cloud VMs have no PMU: only SW counters work there (ENOENT for HW).
   - [x] 5c io_uring: `std/uring.rig` = `uring_new(entries) -> ptr` (null on failure), `uring_prep_rw(u, op, fd, buf, len, off) -> i64` (returns user_data tag = SQ tail, or -1 if full), `uring_submit(u, n, wait) -> i64` (io_uring_enter, GETEVENTS if wait>0), `uring_reap(u, out16) -> i64` (1 if a CQE was popped: out[0]=user_data, out[8]=res sign-extended).
     Assumes IORING_FEAT_SINGLE_MMAP (kernel >= 5.4). Opcodes: NOP 0, READ 22, WRITE 23 (off -1 = current position for pipes/tty).
     Control block (mmap'd 4 KiB): 0 fd, 8 ring ptr, 16 sqes ptr, 24 sq_entries, 256.. io_uring_params (sq_off at 296.., cq_off at 336..).
   - [x] 5d GPU (verified on lavapipe in cloud; RTX 3070 pending):
     - `kernel fn` -> SPIR-V 1.5 (Vulkan 1.2), PhysicalStorageBuffer64: a kernel `ptr` is a GPU buffer device address, so ptradd/load/store work like CPU code. Params arrive as push constants, 8 bytes per param in order (max 16 = 128 B). Types: i64, ptr, f32, f64 (bool only as values).
     - Kernel subset: int/bool/f32/f64 ops, cmp, casts (no splat), fma (GLSL Fma), load/store.{i64,ptr,f32,f64} (aligned), ptradd, global_id, br, ret. No calls/syscalls/alloca/atomics/vectors/contracts (`not_in_kernel`).
     - Structured CFG is derived automatically: block params -> OpPhi; loop = header with exactly one back edge (latch = continue target) and exactly one exit block (= loop merge); other conditional branches get OpSelectionMerge at the immediate post-dominator unless they break/continue. Violations -> `kernel_cfg` with a hint (e.g. "add a separate join block" when two constructs would share a merge).
     - `rigc f.rig --spirv out.spv` writes the module (main optional then). Every kernel test is validated with `spirv-val --target-env vulkan1.2`.
     - `tools/rigvk.c` (C, links libvulkan; `make gpu` -> build/rigvk) is the only libc/Vulkan code. rig binaries stay static/no-libc and talk to it over a shared memfd (dup2'd to fd 3 in the helper) + cross-process futexes.
       shm layout: ctl page [0 req, 8 done, 16 cmd(1 dispatch, 2 quit), 24 status, 32 spv_off=4096, 40/48/56 gx/gy/gz, 64 dev_base, 72 heap_off=1052672, 80 ready(1 ok, -1 fail), 88 mode(1 zero-copy, 2 copy), 96 force_copy, 128..255 push constants, 256..511 entry name, 512 pid, 520 fd, 528 size, 600 argv, 704 timespec] | 1 MiB SPIR-V area at 4096 | heap.
       Zero-copy via VK_EXT_external_memory_host (imports the shm heap); fallback: host-visible buffer + memcpy in/out per dispatch. Pipelines cached by (module hash, entry name).
     - `std/gpu.rig`: `gpu_open(helper_path, heap_bytes, force_copy) -> ptr` (null on failure), `gpu_load(g, spirv_module)`, `gpu_heap(g)`, `gpu_addr(g, cpu_ptr_in_heap) -> gpu ptr`, `gpu_pc(g)` (write params at +8k), `gpu_dispatch(g, "name\0", gx, gy, gz) -> status` (0 ok, -2 helper died), `gpu_mode(g)`, `gpu_close(g)`. Waits use 1 s futex timeouts + wait4(WNOHANG) so a dead helper never hangs the caller.
     - Cloud setup used: apt `spirv-tools mesa-vulkan-drivers libvulkan-dev vulkan-tools` (lavapipe = CPU Vulkan 1.4).

## Needs verification on the real 5800X (cloud box is an Intel Xeon VM, no PMU, 4 cores)
- [ ] `--profile-json` hardware counters return numbers (cycles, instructions, ipc, l1d misses). Check `perf_event_paranoid` <= 2 if they show EACCES.
- [ ] `std/thread.rig` pins 16 workers to cores 0-15 (on cloud only 0-3 exist; pin errors are ignored).
- [ ] `make test` and `make bench` pass on Zen 3; record the 100k bench number here.
- [ ] `make gpu && make test` runs `tests/gpu/e2e.rig` on the RTX 3070 (rigvk picks the discrete GPU). Check `gpu_mode` (1 = zero-copy via external_memory_host). Needs `spirv-tools`, `vulkan-headers`/`libvulkan-dev` and the NVIDIA Vulkan driver.

## Commands
- `make` -> builds `build/rigc`
- `make test` -> runs all oracle tests
- `build/rigc file.rig -o out` -> compile to static ELF
- `make bench` -> generate 100k lines, compile 5x, print best timing, fail if >= 100 ms or binary wrong
- `make gpu` -> build/rigvk (needs vulkan headers + libvulkan)
- `build/rigc file.rig --spirv out.spv` -> write the SPIR-V module of all `kernel fn`s
- `build/rigc file.rig --no-contracts` -> drop require/ensure checks
- `build/rigc file.rig -o out --profile-json` -> compile, run `out` under perf counters, print profile JSON (stdout)
- `build/rigc file.rig --time` -> stderr `{"us":{"read","parse","analyze","codegen","elf","write","total"},"lines","fns","ins","bytes"}`
- Hard limits (`MAX_*` macros) fail with `{"err":"limit_exceeded","got":"<what>"}` instead of overflowing.
- `build/rigc file.rig --map` -> one-line JSON manifest of fns (name, params, ret, addr, size) and soa layouts (cap, size, field offsets/bytes)
- `make test` also compiles+runs two generated 10k-line programs (seeds 2, 3).
- Tests: `tests/rig/*.rig` (run + exit code + objdump opcodes), `tests/err/<err_code>.rig` (must fail with that code). Wire new ones into `tests/run.sh`.

## Git
- Commit and push directly to `main`.
