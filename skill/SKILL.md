---
name: rigc
description: How to learn and write rig, the typed-SSA language compiled by rigc (`.rig` files, `rigc file.rig -o out`, `import "std/..."`). Use before writing, reading or debugging any `.rig` code in any repo (yozora and other rig apps), or when asked how rig or rigc works. Gives the reading order through the language reference, tests, std and examples, a verified starter program, the compile-and-check loop and the mistakes newcomers make.
---

# Learning rig

rig is typed SSA source (no infix, no inference, no implicit casts, strict layout). rigc compiles it to a static no-libc x86-64 ELF. There is no tutorial: the reference is written for LLMs and lives in the rigc repo. Do not guess syntax from other languages. Read first, then write.

- Repo: `~/Projekte/rigc` (github.com/Vaspyyy/rigc). Compiler: `~/Projekte/rigc/build/rigc` (run `make` there if missing).
- `import "std/x.rig"` resolves to `<dir of rigc binary>/../std/x.rig`; other imports are relative to the importing file.
- Source of truth: `~/Projekte/rigc/CLAUDE.md`. This skill only points into it; when they disagree, CLAUDE.md wins.

## Reading order

Paths are relative to `~/Projekte/rigc`.

1. `CLAUDE.md` (`glint -A CLAUDE.md` lists its sections with line numbers). Read these sections fully: "Language", "Canonical layout", "Grammar as implemented" plus the bullets under it (semantics of every op), "Hints", "Commands". For the std API read slice 5e under "Vertical slices" (signatures and memory layouts). Read the "Custom ABI" bullet under "Compiler architecture" only for perf work. Skip the rest of the compiler internals (pipeline, cache, threads) unless you change rigc itself.
2. `tests/rig/*.rig`: tiny programs, one feature each. Start with `hello`, `fib`, `loop`, `calls`, `memops`, `contracts`, `vecint`, `threads`. Their expected exit code and the opcodes they must emit are in `tests/run.sh` (`seek fib tests/run.sh`).
3. `tests/err/<code>*.rig`: the smallest program that triggers each error code. When rigc rejects your code, open the file named after its `err` value (`ls tests/err | grep <code>`).
4. Real code: `std/*.rig` (idiomatic loops, SIMD, syscalls, memory layouts), `tests/std/*.rig` (std calls in use), then `examples/seek.rig` (thread pool, directory walk), `examples/life.rig` (u8x32 SIMD, raw terminal), `examples/pulse.rig` (/proc parsing, JSON output).
5. GPU code (`kernel fn` -> SPIR-V/Vulkan): slice 5d under "Vertical slices" (kernel subset, calls from kernels, `std/gpu.rig`), then `tests/gpu/e2e.rig` (dispatch from the CPU) and `tests/gpu/e2e_calls.rig` (kernels calling shared helper fns, GPU result checked against the same fns on the CPU).
6. To see how a feature is used: `seek atomic_cas std examples tests`.

## Starter (compiles and prints `sum=5050`)

```
import "std/fmt.rig"

fn sum_to(%n: i64) -> i64
  effects [pure]
  require {
    %nn: bool = ge.i64 %n, 0:i64
    check %nn
  }
{
entry:
  br loop(1:i64, 0:i64)
loop(%i: i64, %acc: i64):
  %acc2: i64 = add.i64 %acc, %i
  %i2: i64 = add.i64 %i, 1:i64
  %more: bool = le.i64 %i2, %n
  br %more, loop(%i2, %acc2), done(%acc2)
done(%r: i64):
  ret %r
}

fn main() -> i64 {
entry:
  %w: ptr = call w_new(1:i64, 4096:i64)
  %s: i64 = call sum_to(100:i64)
  %label: ptr = str "sum="
  call w_bytes(%w, %label, 4:i64)
  call w_i64(%w, %s)
  call w_char(%w, 10:i64)
  %f: i64 = call w_flush(%w)
  ret 0:i64
}
```

## Compile and check loop

- Build and run: `~/Projekte/rigc/build/rigc app.rig -o app && ./app; echo $?` (`main`'s return value is the exit code).
- Errors are one JSON line on stderr, e.g. `{"err":"undef_value","file":"a.rig","span":[65,67],"line":4,"expected":"%value defined earlier in this fn","got":"%y","hint":"in scope: %x:i64"}`. Fix by `expected`, `got`, `got_type`, and `hint`, then compare with `tests/err/<err>.rig`.
- `--map`: one JSON line with every fn (address, size, declared `effects`, inferred `does`). Writes no binary.
- Disassembly: the ELF has no sections, so plain `objdump -d` prints nothing. Use `objdump -D -b binary -m i386:x86-64 -M intel --start-address=128 app` (file offset 128 = address 0x400080; match fns via `--map` addresses).
- `--profile-json` runs the binary under perf counters; `--time` prints compile phase timings.

## Mistakes newcomers make

- Every value and literal carries a type: `1:i64`, `0:ptr`, `1:bool`, `1.5:f64`. Ops carry it too: `add.i64`, `fma.f32x8`.
- `,` and `:` attach to the word before and need a space after: `%a, 2:i64`. `1:i64,2:i64` is one word -> `bad_literal`.
- `fn` / `soa` / `import` / `kernel fn` / `const` at column 0; block labels at column 0 inside a fn; instructions indented.
- There is no comment syntax (`;` and `#` are errors). Express intent with `require` / `ensure` contracts and clear value names.
- No `if` / `while`: blocks with params plus `br`. Loop-carried values are block params; a value used in another block must dominate it, else pass it as a block arg (`use_not_dominated`).
- Compares return `bool`; turn it into a number with `zext.i64`. No implicit casts anywhere.
- `i32` exists (wrapping 32-bit int, native on the GPU: prefer it over i64 in kernels for hashes and counters); convert with `sext.i64` / `zext.i64` / `trunc.i32`. Integer compares, div/rem, `min`/`max`/`abs`/`clamp` (.i64/.i32) are signed; the unsigned forms are `ult ule ugt uge udiv urem umin umax uclamp` (.i32 and .i64). `clamp.{f32,f64}` exists too; `elem_ptr.<T> %base, %idx` = `%base + %idx * sizeof(T)` (index i64, may be negative). No u8 / i16 scalars: `load8` / `load16.i64` zero-extend. Specialization constants: `%aa: i32 = spec.i32 0:i64, 4:i32` inside a kernel fn (ids 0..15); the host sets values with `gpu_spec(g, id, v)` and prepares each combination with `gpu_prepare_all` before the frame loop; unset ids use the default. Half floats live only in memory: `load16.f32` / `store16.f32` (and `.f32x4` for 4 halves) convert to and from f32 (round to nearest even); in kernels they need 16-bit storage (`gpu_storage16(g)`), and a thread that reads back its own just-stored half may get the unrounded value on NVIDIA: read halves in a later record.
- Named constants instead of magic numbers and hand-summed offsets: `const PRM_SUN: i64 = 184:i64`, `const PRM_HAZE: i64 = add.i64 $PRM_SUN, 36:i64` (one op per const, folded at compile time, overflow is an error), used as `$PRM_SUN` wherever a literal fits. Global across imports, any order.
- `str "..."` adds no NUL: write `\0` yourself when a syscall wants a C string.
- Maths: `import "std/math.rig"` for `sin_f32 cos_f32 tan_f32 asin_f32 acos_f32 atan_f32 atan2_f32 exp_f32 exp2_f32 log_f32 log2_f32 pow_f32 fract_f32 clamp_f32 mix_f32 smoothstep_f32` (f32, ~1-2 ulp, callable from CPU code and from `kernel fn`s). f64 (CPU code): `sin_f64 cos_f64 tan_f64 sincos_f64(x, out16) exp_f64 log_f64 log1p_f64 atan_f64 atan2_f64 tanh_f64 pow_f64 asinh_f64` (< 1 ulp for sin cos tan exp log log1p atan; tanh 1.5, atan2 1.41, pow and asinh <= 2) and the op `sqrt.f64`. In kernels prefer the op words `sin.f32 %x` ... `pow.f32 %x, %y` (fast GPU hardware; on the CPU they call the std/math.rig fn, so import it): ~1e-6 apart from the std versions.
- 3D vectors: `f32x4` (xmm on the CPU, vec4 on the GPU): `vec4.f32x4 %x, %y, %z, %w`, `splat.f32x4`, `insert.f32x4 %v, %x, 1:i64`, `extract.f32 %v, 2:i64`, `swizzle.f32x4 %v, yzxw`, `shuffle.f32x4 %a, %b, xyXY` (uppercase = second operand), `dot3.f32`, `cross3.f32x4`, `length3.f32`, `normalize3.f32x4` (zero vector -> zero), `add/mul/fma/min/max.f32x4`, `load3/store3.f32x4` (exactly 12 bytes: packed xyz); helpers `vec_mix vec_clamp vec_smoothstep vec_box3 vec_reflect ...` in `std/vec.rig`. Pass and return them like scalars. Not as `kernel fn` params (pass through memory). `i32x4` is the integer twin (hashes of 4 lattice corners at once: `mul/xor/shr/and.i32x4`, `sitofp.f32x4`, `extract.i32`, `vec4.i32x4`).
- Kernels accept any reducible control flow (several loop exits, `ret` inside loops, break/continue to outer loops, direct `br loop(...)` continues); rigc structures it for SPIR-V. Use `global_id.i32` / `local_id.i32` / `group_id.i32` when the index fits 32 bits: 64-bit integer maths is emulated on the GPU.
- Subgroups (kernel bodies only): `sg_size sg_lane sg_id sg_elect`, `sg_any/sg_all %b`, `sg_ballot.i64 %b`, `sg_bcast/sg_add/sg_min/sg_max/sg_prefix.{i32,f32} %v` (prefix = exclusive), `sg_shuffle.T %v, %lane`; cpu_dispatch emulates them with subgroup size 32 (keep every subgroup op in subgroup-uniform control flow). Sparse work without a CPU round trip: a kernel writes {x,y,z} counts, then `gpu_add_dispatch_indirect(g, name, args)` once and `gpu_add_dispatch_indirect_reuse(g, name, args)` for later records reading the same counts (3 us vs 1 us per record). Copy the pattern from `tests/gpu/e2e_bricks.rig` (mark, halo, compact with sg_prefix + one atomic per subgroup, indirect substeps).
- CPU oracle for whole kernels: `import "std/kcpu.rig"`, then `%r: i64 = cpu_dispatch mykernel, %pc, %gx, %gy, %gz` runs the same `kernel fn` on the CPU (pc = 128-byte block laid out like `gpu_pc`, ptr params are CPU pointers; barriers and shared memory are emulated). Compare its output with the GPU's instead of hand-writing a reference loop.
- Textures: `tex3d.f32x4 %slot, %uvw, %lod`, `imgload3d.f32x4`, `imgstore3d.f32x4` (and 2D twins) in kernels; the GPU side is set up with std/gpu.rig `gpu_tex_*`, the CPU side (for shared helpers and tests) needs `import "std/tex.rig"` + `tex_cpu_init`/`tex_cpu_bind`/`tex_cpu_mip`. The slot may differ per invocation (loaded from memory, picked per ray): rigc marks such slots NonUniform by itself, nothing to write; slots built only from kernel params, literals, consts and spec constants (plain arithmetic, select) stay plain.
- Shared GPU in test scripts: `export RIGVK_VRAM_WAIT_MS=60000` makes the helper wait (with backoff) whenever VRAM is short (device creation, `gpu_open`'s heaps, every texture and export creation) instead of failing at once; the refusal line (`{"err":"vk","call":"vram_budget",...}`, `{"err":"rigvk_texture","result":-2,...}`) carries asked/budget/in_use/waited_ms. Never count such a refusal as a test result. `RIGVK_COMPILE_MAX_MB=N` / `RIGVK_COMPILE_MAX_S=N` stop a runaway pipeline compile (`{"err":"rigvk_compile_limit",...}`, status -9 `$GPU_COMPILE_LIMIT`).
- Several test scripts on one card: take one reservation per script, `RIGVK_GPU_SLOTS=machine rigvk --slot --ctx N --vram-mb M -- your-test-script` (without the variable `--slot` joins the machine line too; only `RIGVK_GPU_SLOTS=` empty turns the queue off) (machine-wide FIFO over driver contexts and VRAM, totals in `$XDG_RUNTIME_DIR/rigvk-slots/config`, default ctx 6 / 6144 MiB: one below what fits, the spare context is the owner's; a hidden KWin costs 3 contexts with `KWIN_DISABLE_VULKAN=1`, 7 with Vulkan). Sessions started inside draw on the reservation (`RIGVK_GPU_SLOT_RESERVATION` + `RIGVK_GPU_SLOT_DIR`; pass them through `env -i`) and fail at once with `reservation_exceeded` instead of waiting. `RIGVK_GPU_SLOT_WAIT_MS` caps the queue wait. Never set any of it in products. A vkCreateDevice failure line with `"reason":"contexts"` means the driver ran out of contexts with memory free: an environment failure, not a test result. Inside the line the helper learns from it (a `cap` file in the slot dir lowers the total, growing back by one per 15 min): the refused session prints `rigvk_slot_requeued` and waits for room, or fails at once with `{"err":"rigvk_slot","reason":"capacity",...}` when nobody in the line could free a context or inside a reservation (no device retries there).
- Pipeline compile too slow or too big (one large SDF fn called from many places in a kernel): mark it `fn name(...) -> f32 @noinline`. GPU only (SPIR-V DontInline; NVIDIA honours it), CPU code unchanged. It does not fix divergence and costs a real call, so keep it off small hot helpers. If the driver crashes while compiling, rigvk prints `{"err":"rigvk_driver_crash","signal":N,"entry":"KERNEL"}` and the request returns -8 (`$GPU_DRIVER_CRASH`): report the kernel to rigc.
- Denormals slow float loops (filters, reverb decaying to ~1e-40) about 100x: call `fpu_ftz_daz()` from `std/fpu.rig` before creating the threads that need it (MXCSR is per thread and new threads copy their creator's), or inside each existing worker; `fpu_restore(old)` undoes it.
- Big constant tables (primitive records, fonts, keymaps): `data NAME: f32 [ 1.5, -2.0, 3:i32, ... ]` at column 0 (default element type, `LIT:TYPE` per element, little-endian, no padding), then `%p: ptr = data NAME` and `%n: i64 = sizeof NAME`. Read-only, CPU only (copy it into GPU memory yourself). Never generate thousands of `store` lines instead.
- GPU start-up: call `gpu_prepare_all(g)` once after `gpu_load` (compiles every kernel in parallel); compiled pipelines persist in `~/.cache/rigvk` (or `$RIGVK_PIPELINE_CACHE`, `off` disables), so the second start skips the driver compile. `RIGVK_TIME=1` prints where helper time goes.
- Per-pipeline switches (scene id, AA mode): `%s: i32 = spec.i32 0:i64, 3:i32` (also `spec.f32`, `spec.bool`; id 0..15, default = today's literal) in kernel bodies only; host `gpu_spec(g, id, bits)` / `gpu_spec_reset(g)` before `gpu_add_dispatch` (the record snapshots the block). Prepare each combination ahead: set the values, then `gpu_prepare_all(g)`; an unprepared combination compiles on the spot and prints `{"rigvk_unprepared_spec":...}`. Unset ids give exactly the default pipeline. `cpu_dispatch` of such a kernel needs its own 256-byte pc block with `kcpu_spec_reset(pc)` called first (then `kcpu_spec_set`), never `gpu_pc(g)`; forgetting the reset stops with a `kcpu_spec` require failure (exit 134).
- Several GPU lists in flight without a CPU wait (render list, then next sim step behind it): `%seq: i64 = call gpu_submit_chain(%g)` (or `gpu_submit_chain_signal(%g, %point)` for the compositor timeline) returns at once; lists run in order and each sees the previous ones' writes. Up to 4 in flight (a fifth blocks). Read results only after `gpu_poll_seq(g, seq)` returns 1 or `gpu_wait_seq(g, seq)` returns (that list's status, -7 = contract failures); `gpu_chain_steps(g, seq, dst)` for per-record times. Any non-chain request (plain submit, dispatch, textures, close) first waits for all chain lists. Refused (-1 + `rigvk_chain` line) in copy mode, with video records, and with a point while the timeline is in CPU mode. Do not mix with `gpu_submit_async`, and do not `gpu_load` while chain lists are in flight.
- Allocating sparse bricks on the GPU: `import "std/gpool.rig"`; one buffer of `gpool_bytes(cap)` holds a free-index stack. In kernels `gpool_alloc(pool) -> i32` (-1 when empty) or `gpool_alloc_n` + `gpool_take` for one claim per subgroup, `gpool_free(pool, idx)`; once per pass the host adds `gpool_add_commit(g, pool, cap)` (freed indices come back only after it). Reset with `gpool_add_reset`; stats are the first 24 bytes (free, pending, allocated, high-water, failed, cap). `cpu_dispatch` runs the same pool code.
- Hardware video decode (H.264, H.265, AV1 via Vulkan Video): open with `gpu_open_video` (plain `gpu_open` has no video), check `gpu_video(g)` bits and `gpu_video_caps`, create a session with `gpu_video_session`, then per frame write a decode request block (header + Std structs from `import "std/vkvideo.rig"`, pointers as block-relative offsets) and the slice NALs / OBUs into the host heap and add `gpu_add_video_decode` + `gpu_add_video_copy` (NV12 / P010 planes into heap or VRAM for your kernels) to a list. Rejections print `{"err":"rigvk_invalid_step","video":"<why>"}`. Layouts, rules and the per-codec hand-over: CLAUDE.md "Video decode"; worked example `tests/gpu/video.rig`.
- Showing GPU frames in a Wayland window without copies: `gpu_tex_export(g, id, w, h, fourcc, mods)` makes a 2D texture slot backed by a dmabuf (the compositor's modifier list in, rigvk picks one), `gpu_tex_export_info(g, id, out72)` returns an fd in your process plus fourcc/modifier/stride/offset for zwp_linux_dmabuf_v1. Sync with `std/drm.rig` (syncobj timeline create/export/signal/wait/eventfd); `gpu_timeline(g)` + `gpu_submit_async_signal(g, point)` let the helper signal the acquire point when the GPU finishes, so you can commit right after submitting. Details and failure codes: CLAUDE.md "dmabuf export"; example `tests/gpu/e2e_export.rig`.
- `alloca` is static per instruction (same address on every loop iteration), not a fresh allocation.
- Build test binaries with `--stack-guard`: a write past the end of an `alloca` then fails every run at the fn's return with `{"err":"stack_smash","fn":...,"alloca":"%name","base_ptr":...,"buf_size":N,"smash_offset":M,"wrote_u32":...}` and exit 134 (instead of corrupting saved registers in some runs only), and any segfault, stack overflows included (also in spawned threads), prints `{"err":"segfault","fault_addr":...,"rip":...}` and exits 139. Without the flag nothing changes.
- More vector ops: horizontal sums `hsum.{f32x8,f32x4,i32x8,i32x4}` (fixed pairwise order, see CLAUDE.md; f32x4/i32x4 also in kernels), nibble unpack `unpack_u4.i32x8` / `unpack_u4_lo.i32x4` / `unpack_u4_hi.i32x4` (i32 -> lanes of 4-bit values; lo/hi also in kernels), `load_u8x8.i32x8` (8 bytes zero-extended), 8 halves `load16.f32x8` / `store16.f32x8`.
- `load` / `store.f32x8` (and int vectors) need 32B alignment; use `loadu` / `storeu` otherwise. No vector literals: use `splat`.
- Limits: 6 int/ptr args, 8 float/vector args, 16 block params / edge args.
- `icall` does not check the signature. Clause (`require` / `ensure`) value names share the fn's namespace.
- `check %ok` is also a plain statement inside a block (asserts mid-fn). In kernels and fns they call, failed checks do not stop the GPU: rigvk records them (kernel, check index, global id, the two compare operands), prints up to 8 `{"gpu_contract":...}` lines on stderr and the submit returns -7 (`$GPU_CONTRACT`); `gpu_contract_count(g)` / `gpu_contract_rec(g, i)` read them. Checks cost a compare and a branch when they pass; `--no-contracts` removes them.
- Returning from `main` exits the process and kills every thread.

## When rig lacks something

rig is young; missing pieces are listed as "Debt" under the slices in CLAUDE.md (for example 256-bit shuffles, unsigned int types, f64x4 compares/select). If your app needs one, add it to rigc itself, with the oracle test its Rule 0 requires, pushed to rigc main, instead of a slow workaround. That is how `bswap.i64` arrived for yozora's MKV parser.
