#include <stddef.h>
#include <stdint.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t i8;
typedef int32_t i32;
typedef int64_t i64;

struct W;
register struct W *w __asm__("r15");
register u8 *cp __asm__("r14");
register u32 *tp __asm__("r13");

#include <immintrin.h>

#define INL static inline __attribute__((always_inline))
#define LIKELY(x) __builtin_expect(!!(x), 1)
#define UNLIKELY(x) __builtin_expect(!!(x), 0)
#define NONE 0xFFFFFFFFu
#define BASE_VADDR 0x400000ull
#define CODE_OFF 128u
#define MAXP 16
#define MAXT 64
#define ERR_BUF 2048u
#define RIGC_VERSION 10u

enum { SYS_read = 0, SYS_write = 1, SYS_open = 2, SYS_close = 3, SYS_fstat = 5, SYS_mmap = 9, SYS_munmap = 11, SYS_writev = 20, SYS_madvise = 28,
       SYS_clone = 56, SYS_exit = 60, SYS_unlink = 87, SYS_fchmod = 91, SYS_futex = 202, SYS_sched_getaffinity = 204, SYS_clock_gettime = 228,
       SYS_exit_group = 231 };

INL long sc(long n, long a, long b, long c, long d, long e, long f) {
  long r;
  register long r10 __asm__("r10") = d;
  register long r8 __asm__("r8") = e;
  register long r9 __asm__("r9") = f;
  __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9) : "rcx", "r11", "memory");
  return r;
}

void *memcpy(void *d, const void *s, size_t n) {
  void *r = d;
  __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory");
  return r;
}
void *memset(void *d, int c, size_t n) {
  void *r = d;
  __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory");
  return r;
}
void *memmove(void *d, const void *s, size_t n) {
  u8 *a = d;
  const u8 *b = s;
  if (a <= b || a >= b + n) return memcpy(d, s, n);
  a += n - 1;
  b += n - 1;
  __asm__ volatile("std\nrep movsb\ncld" : "+D"(a), "+S"(b), "+c"(n) : : "memory");
  return d;
}
int memcmp(const void *a, const void *b, size_t n) {
  const u8 *p = a, *q = b;
  for (size_t i = 0; i < n; i++)
    if (p[i] != q[i]) return p[i] < q[i] ? -1 : 1;
  return 0;
}

__asm__(".text\n.globl _start\n_start:\n mov %rsp,%rdi\n and $-16,%rsp\n call rigc_main\n mov %eax,%edi\n mov $231,%eax\n syscall\n"
        ".globl thr_spawn\nthr_spawn:\n sub $16,%rdi\n mov %rsi,0(%rdi)\n mov %rdx,8(%rdi)\n mov %rdi,%rsi\n mov %rcx,%r10\n mov %rcx,%rdx\n"
        " mov $0x350f00,%edi\n mov $56,%eax\n syscall\n test %eax,%eax\n jnz 1f\n xor %ebp,%ebp\n pop %rax\n pop %rdi\n call *%rax\n"
        " xor %edi,%edi\n mov $60,%eax\n syscall\n1: ret\n");
long thr_spawn(void *stack_top, void (*fn)(void *), void *arg, int *tid);

enum { TV, TB, TI, TF, TP, TF32, TV8, TU8, TI8, TI32, TV4, TI4, TD4, NTYPES };
static const char *const tname[] = {"void", "bool", "i64", "f64", "ptr", "f32", "f32x8", "u8x32", "i32x8", "i32", "f32x4", "i32x4", "f64x4"};
INL int isvec(u8 t) { return (0x1DE8 >> t) & 1; }
INL int ispk(u8 t) { return t == TV8 || t == TV4 || t == TD4; }
INL u32 vslot(u8 t) { return (0x11C0 >> t) & 1 ? 32 : t == TV4 || t == TI4 ? 16 : 8; }
INL int is256(u8 t) { return (0x11C0 >> t) & 1; }
INL int isivec(u8 t) { return (0x980 >> t) & 1; }
INL int is128(u8 t) { return t == TV4 || t == TI4; }
INL u8 vpp(u8 t) { return t == TF ? 3 : t == TF32 ? 2 : t == TD4 ? 1 : 0; }

enum { RAX, RCX, RDX, RBX, RSP, RBP, RSI, RDI, R8, R9, R10, R11, R12, R13, R14, R15 };
static const u8 int_arg_regs[6] = {RDI, RSI, RDX, RCX, R8, R9};
static const u8 sys_regs[7] = {RAX, RDI, RSI, RDX, R10, R8, R9};
#define GP_CALLER ((1u << RAX) | (1u << RCX) | (1u << RDX) | (1u << RSI) | (1u << RDI) | (1u << R8) | (1u << R9) | (1u << R10))
#define GP_CALLEE ((1u << RBX) | (1u << RBP) | (1u << R12) | (1u << R13) | (1u << R14) | (1u << R15))
#define VC_CALLER 0x0FFFu
#define VC_CALLEE 0x7000u
#define VTMP 15
#define SG_N 32u
#define SG_PAT 0xA5A5A5A5u
static const u8 gp_order[14] = {RAX, RCX, RDX, RSI, RDI, R8, R9, R10, RBX, RBP, R12, R13, R14, R15};
static const u8 gp_callee_list[6] = {RBX, RBP, R12, R13, R14, R15};

enum { O_NOP, O_BIN, O_CMP, O_CAST, O_FMA, O_LOAD, O_STORE, O_PTRADD, O_CALL, O_SYS, O_ALLOCA, O_STR, O_BR, O_BRC, O_RET,
       O_ICALL, O_SPAWN, O_FNADDR, O_ATOM, O_FENCE, O_TRAP, O_GID, O_SEL, O_VLANE, O_LDS, O_BARRIER, O_TEX, O_GREC, O_MXCSR, O_SG, O_SPEC };
enum { SG_SIZE, SG_LANE, SG_ID, SG_ELECT, SG_ANY, SG_ALL, SG_BALLOT, SG_BCAST, SG_SHUF, SG_ADD, SG_MIN, SG_MAX, SG_PREFIX };
enum { TX_S3, TX_S2, TX_L3, TX_L2, TX_W3, TX_W2 };
static const char *const tx_names[] = {"tex3d", "tex2d", "imgload3d", "imgload2d", "imgstore3d", "imgstore2d"};
static const u8 tx_na[] = {3, 3, 4, 3, 5, 4};
enum { LD_LOAD, LD_STORE, LD_ADD, LD_MIN, LD_MAX };
enum { VL_EXTRACT, VL_INSERT, VL_DOT3, VL_DOT4, VL_SHUF, VL_SWZ, VL_CROSS, VL_LEN3, VL_NORM3, VL_VEC4 };
enum { A_ADD, A_CAS, A_LOAD, A_STORE, A_MIN, A_MAX, A_XCHG };
enum { E_SYS = 1, E_ALLOC = 2, E_WRITE = 4, E_IND = 8, E_CALL = 16 };
enum { D_PURE = 1, D_NOSYS = 2, D_NOALLOC = 4, D_LEAF = 8 };
static const char *const decl_names[] = {"pure", "no_syscall", "no_alloc", "leaf", 0};
static const char *const does_names[] = {"syscall", "alloc", "write", "indirect", "call", 0};
enum { CK_CALL, CK_ADDR, CK_SPAWN, CK_SGTRAP };
enum { B_ADD, B_SUB, B_MUL, B_DIV, B_REM, B_AND, B_OR, B_XOR, B_SHL, B_SHR, B_SAR, B_VEQ, B_VGT, B_MIN, B_MAX, B_ANDN, B_VLT, B_VLE, B_VGE, B_VNE, B_POW, B_ATAN2 };
enum { C_EQ, C_NE, C_LT, C_LE, C_GT, C_GE };
enum { K_SITOFP, K_FPTOSI, K_ZEXT, K_FPEXT, K_FPTRUNC, K_SPLAT, K_INTTOPTR, K_PTRTOINT, K_SPLATB, K_SPLATD, K_MOVEMASK, K_POPCNT, K_TZCNT, K_LZCNT, K_BSWAP, NCASTS,
       K_SQRT = NCASTS, K_FLOOR, K_CVTTPS, K_CVTDQ, K_BITCAST, K_CEIL, K_TRUNC, K_ROUND, K_ABS, K_HSUM, K_UNPACK_LO, K_UNPACK_HI, K_SITOFP32, K_FPTOSI32, K_BITF2I, K_BITD2I, K_BITI2F, K_BITI2D,
       K_SEXT, K_ZEXT32, K_TRUNC32, K_I32TOF32, K_I32TOF64, K_F32TOI32, K_F64TOI32, K_SIN, K_COS, K_TAN, K_ASIN, K_ACOS, K_ATAN, K_EXP, K_EXP2, K_LOG, K_LOG2, K_RSQRT };
static const char *const tr_names[] = {"sin", "cos", "tan", "asin", "acos", "atan", "exp", "exp2", "log", "log2", "pow", "atan2"};
static const u8 tr_glsl[] = {13, 14, 15, 16, 17, 18, 27, 29, 28, 30, 26, 25};
INL int isround(u8 k) { return k == K_FLOOR || (k >= K_CEIL && k <= K_ROUND); }
INL int isfs(u8 t) { return t == TF || t == TF32; }
enum { KW_NONE, KW_BIN, KW_CMP, KW_CAST, KW_FMA, KW_LOAD, KW_STORE, KW_PTRADD, KW_CALL, KW_SYS, KW_ALLOCA, KW_SIZEOF, KW_FIELD, KW_STR,
       KW_BR, KW_BRP, KW_RET, KW_ICALL, KW_SPAWN, KW_FNADDR, KW_ATOM, KW_ASTORE, KW_FENCE, KW_GID, KW_SPVMOD, KW_SEL, KW_VLANE, KW_LDS, KW_LDSST, KW_BARRIER, KW_TEX, KW_TEXST, KW_CPUD, KW_CHECK, KW_DATA, KW_MXGET, KW_MXSET, KW_SG, KW_SPEC, KW_CLAMP, KW_ELEMPTR };
enum { F_FUSE = 1, F_MEM = 2, F_RMW = 4, F_UNAL = 8, F_UNS = 16 };
enum { VF_CONST = 1, VF_REDUCE = 2, VF_UNDEF = 4 };
enum { BF_CONT = 1, BF_JOIN = 2 };
enum { PH_READ, PH_SCAN, PH_LEX, PH_PARSE, PH_ANALYZE, PH_CODEGEN, PH_LINK, PH_WRITE, NPH };
static const char *const phname[] = {"read", "scan", "lex", "parse", "analyze", "codegen", "link", "write"};

typedef struct { u8 *p, *end; } Rg;
typedef struct { u64 a, b; u8 kw, sub, t, rt; } OpE;
typedef struct { u64 a, b; u32 id, gen, s, n; } Slot;
typedef struct { u64 bits; u32 start, end, def, nuse, wt, off; u8 type, fl; i8 reg; u8 hreg; u32 hpos; } Val;
typedef struct { u8 op, t, sub, fl; u32 dst, a, b, c, aux, aux2; i32 disp; u32 xa; u8 nx, scale, mslot, pf; } Ins;
typedef struct { u32 first, last, pa, ns; u16 nn, np; u8 defined, fl, unroll, align; u32 hedge, cfor; } Blk;
typedef struct { u32 blk, xa, na, s, e; } Edge;
typedef struct { u32 ns, nn; u64 nh, sig; u32 s, e; u8 na, ret, kind; } FCall;
typedef struct { const u8 *p; u32 n; u8 raw; } FStr;
typedef struct { u64 a, b; } K16;
typedef struct { u32 at, ns, nn; u64 nh, sig; u32 s, e; u8 na, ret, kind; const u8 *np; void *tgt; } CallRef;
typedef struct { u32 at, n; const u8 *p; u8 raw; } StrRef;
typedef struct { u32 magic, len; u64 ka, kb; u32 text_len, code_len, ncr, nsr, name_off, name_len; u64 sig; u32 nins; u8 np, ret, falign, pad; u32 eff_s, eff_e; u16 nreq, nens; u8 eff_decl, eff_local, pad2[2]; } CHdr;
typedef struct { u32 at, pos, nn, s_rel, e_rel, flags; u64 nh, sig; u8 na, ret, pad[6]; } CCr;
typedef struct { u32 at, pos, n, raw; } CSr;
typedef struct { u32 ns, nn; u64 nh, sig; u32 off, size, cr0, ncr, sr0, nsr, chunk, is, ie, nins, eff_s, eff_e; u16 nreq, nens; u8 np, ret, falign, eff_decl, eff_local, eff, kernel; K16 key; const CHdr *ce; } FnRec;
typedef struct { u32 ns, nn; u32 cap; u8 nf, ft[MAXP]; u32 fs[MAXP], fn[MAXP]; u64 foff[MAXP], fbytes[MAXP], size; } Soa;
typedef struct { u32 s, e, t; u8 kind, inl, cpu, gcr; } Item;
typedef struct { u32 ns, nn, ts, te, nv, vs[3], ve[3]; u8 t, st; u64 bits; } Cst;
typedef struct { u32 ns, nn; u8 t; u64 n, off, tkn; u8 *p; u32 *tk; } Dat;
typedef struct { u32 *t0, *t1, *tend; u8 *out; u32 dt, bad; } DSl;
enum { JOB_SCAN = 1, JOB_COMPILE = 2, JOB_DATA = 3 };
typedef struct {
  u32 ns, nn;
  u64 nh, sig;
  u32 nvals, nins, nblks, nedges, nxargs, nbpar, nfc, nfs, alloca_cur;
  Val *vals;
  Ins *ins;
  Blk *blks;
  Edge *edges;
  u32 *xargs, *bpar;
  FCall *fcalls;
  FStr *fstrs;
  u32 pids[MAXP];
  u8 pt[MAXP];
  u32 eff_s, eff_e;
  u16 nreq, nens;
  u8 np, ret, depth, has_mem, has_hint, eff, eff_decl;
} Tmpl;
struct W;
typedef struct SrcFile { const char *path; u32 start, end; } SrcFile;
typedef struct {
  u32 i0, i1;
  u8 *code;
  u32 len, base;
  FnRec *fns;
  u32 nfns;
  CallRef *crefs;
  u32 ncr;
  StrRef *srefs;
  u32 nsr;
  u32 errlen;
  const char *em;
} Chunk;
typedef struct { u32 at, label; u8 cc, shrt; } Br;
typedef struct { u32 at, idx; } PoolFix;
typedef struct { u64 bits; u32 off; u8 size; } PoolE;
typedef struct { i32 disp; i8 base, idx; u8 sc, k; } Rm;
typedef struct { u8 k, vec, t; i8 r; i32 off; u64 bits; } Loc;
enum { L_REG, L_MEM, L_IMM };
enum { M_REG, M_MEM, M_RIP };

typedef struct W {
  Rg tmp, code, meta, crg, srg, hrg;
  u8 *tmp0, *hpop;
  u32 *toks;
  u32 ntok, item_s, item_e;
  Slot *ht;
  u32 hmask, gen, hcount;
  Val *vals;
  u32 *vns;
  Ins *ins;
  Blk *blks;
  Edge *edges;
  u32 *xargs, *bpar;
  FCall *fcalls;
  FStr *fstrs;
  u32 nvals, cvals, nins, cins, nblks, cblks, nedges, cedges, nxargs, cxargs, nbpar, cbpar, nfc, cfc, nfs, cfs;
  u32 alloca_cur, cur, term;
  u8 has_mem, has_hint, np, ret, is_worker, inl, inl_depth, noframe, eff, eff_decl, kernel, first_user;
  u16 nreq, nens;
  u32 eff_s, eff_e, post_blk, pend_edge, wg[3], lds_bytes, kctx, klds, kpc, spec_used;
  u8 has_bar, gcr, noinl;
  u16 nchk;
  u8 pt[MAXP];
  u32 pids[MAXP];
  u32 fname_s, fname_n;
  K16 key;
  u32 *rpo, *rn, *lay;
  u32 nr;
  u32 frame, spill, vsave_off, alloca_off, csmask, vcsmask, spadj, nsg, *sgi, *sgl;
  u8 *fbuf;
  u32 *labels, *lorder;
  u32 nlabels, nbound, clabels;
  Br *brs;
  u32 nbrs, cbrs;
  PoolE *pool;
  PoolFix *pfix;
  u32 npool, npfix, cpool, cpfix;
  CallRef *fcr;
  StrRef *fsr;
  u32 nfcr, nfsr, cfsr;
  u32 tmpn, tmpmask, tmpregs[4], vtmpn, opmask;
  Chunk *ch;
  u32 ccr, csr;
  u64 ph[NPH];
  u64 st_ins, st_fns;
  int ctid;
  char err[ERR_BUF], kerr[ERR_BUF];
  u32 kerr_ci1;
  void *jb[5];
} W;

typedef struct {
  const u8 *srcp;
  u32 srclen, lines;
  Item *items;
  u32 nitems;
  Soa *soas;
  u32 nsoas;
  u32 *soa_ht;
  u32 soa_mask;
  Tmpl *tmpls;
  u32 ntmpl, tm_mask;
  u32 *tm_ht;
  Chunk *chunks;
  u32 *corder;
  u32 nchunks;
  volatile u32 next_chunk;
  W *ws;
  u32 nthreads;
  u8 *stk;
  volatile u32 seq, job, sc_done;
  u32 sc_n, sc_gen, err_min1;
  volatile u64 sc_next;
  u32 *scnt, *slines;
  u32 regs_gp, regs_vec, chunk_bytes, relax, shrink;
  const char *cache_path;
  const u8 *cache;
  u64 cache_len, cache_live;
  const CHdr **cht;
  u32 cmask, cache_on;
  K16 env;
  const u8 *spv_blob;
  u32 spv_blob_n, nkern, contracts_on, nfiles, profile, sguard;
  const char *spirv_path, *inpath;
  struct SrcFile *files;
  FnRec *kfns;
  u32 trfn_s[12], trfn_n[12], txfn_s[6], txfn_n[6];
  OpE ops[1024];
  Cst *csts;
  u32 *cst_ht, cst_mask, ncst;
  Dat *dats;
  u32 *dat_ht, dat_mask, ndat;
  DSl *dsl;
  u32 ndsl, dsl_cap;
  volatile u32 dsl_next, dsl_done;
  u64 *kmeta;
  u32 kdisp_s, kdisp_n, kbar_s, kbar_n, gc_n, ksg_s, ksg_n, kspec_s, kspec_n, spec_set, spec_def[16];
  u8 spec_t[16];
} G;
static G g;
#define src (g.srcp)

typedef struct { char *p, *e; } Bw;
static void bs(Bw *b, const char *s) { while (*s && b->p < b->e) *b->p++ = *s++; }
static void bu(Bw *b, u64 v) {
  char t[24];
  int n = 0;
  do t[n++] = (char)('0' + v % 10); while (v /= 10);
  while (n && b->p < b->e) *b->p++ = t[--n];
}
static void bj(Bw *b, const u8 *s, u32 n) {
  static const char hx[] = "0123456789abcdef";
  bs(b, "\"");
  for (u32 i = 0; i < n; i++) {
    u8 c = s[i];
    if (c == '"' || c == '\\') { char t[3] = {'\\', (char)c, 0}; bs(b, t); }
    else if (c < 0x20) { char t[7] = {'\\', 'u', '0', '0', hx[c >> 4], hx[c & 15], 0}; bs(b, t); }
    else { char t[2] = {(char)c, 0}; bs(b, t); }
  }
  bs(b, "\"");
}
static u32 slen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }
static void wr(int fd, const char *p, u64 n) {
  while (n) {
    long r = sc(SYS_write, fd, (long)p, (long)n, 0, 0, 0);
    if (r <= 0) break;
    p += r;
    n -= (u64)r;
  }
}

static void join_report(void);
static __attribute__((noreturn)) void err_out(Bw *b, char *base) {
  bs(b, "\n");
  u32 n = (u32)(b->p - base);
  if (w && w->is_worker && w->ch) {
    u32 ci = (u32)(w->ch - g.chunks);
    u32 em = __atomic_load_n(&g.err_min1, __ATOMIC_RELAXED);
    while ((!em || ci + 1 < em) && !__atomic_compare_exchange_n(&g.err_min1, &em, ci + 1, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
    if (!w->kerr_ci1 || ci + 1 < w->kerr_ci1) {
      if (w->kerr_ci1) g.chunks[w->kerr_ci1 - 1].errlen = 0;
      memcpy(w->kerr, base, n);
      w->kerr_ci1 = ci + 1;
      w->ch->em = w->kerr;
      w->ch->errlen = n;
    }
    __builtin_longjmp(w->jb, 1);
  }
  wr(2, base, n);
  sc(SYS_exit_group, 1, 0, 0, 0, 0, 0);
  __builtin_unreachable();
}
static char errbuf0[ERR_BUF];
static char *errbase(void) { return w && w->is_worker ? w->err : errbuf0; }

static __attribute__((noreturn, noinline)) void die(const char *code, const char *got) {
  char *base = errbase();
  Bw b = {base, base + ERR_BUF - 8};
  bs(&b, "{\"err\":\"");
  bs(&b, code);
  bs(&b, "\",\"got\":");
  bj(&b, (const u8 *)got, slen(got));
  bs(&b, "}");
  err_out(&b, base);
}

static u32 line_of(u32 pos) {
  if (pos > g.srclen) pos = g.srclen;
  u32 line = 1, fi = 0;
  while (fi + 1 < g.nfiles && g.files[fi + 1].start <= pos) fi++;
  for (u32 i = g.nfiles ? g.files[fi].start : 0; i < pos; i++) line += src[i] == '\n';
  return line;
}
static void bsn(Bw *b, const u8 *s, u32 n) {
  for (u32 i = 0; i < n && b->p < b->e; i++) *b->p++ = (char)(s[i] >= 0x20 ? s[i] : '?');
}
static __attribute__((noreturn, noinline)) void fail_ex(const char *code, u32 s, u32 e, const char *expected, const char *got_type, const char *hint) {
  u32 L = g.srclen;
  if (s > L) s = L;
  if (e < s) e = s;
  if (e == s) while (e < L && e - s < 40 && src[e] > 0x20) e++;
  if (e > L) e = L;
  u32 line = 1, fi = 0;
  while (fi + 1 < g.nfiles && g.files[fi + 1].start <= s) fi++;
  for (u32 i = g.nfiles ? g.files[fi].start : 0; i < s; i++) line += src[i] == '\n';
  const char *fpath = g.nfiles ? g.files[fi].path : g.inpath ? g.inpath : "";
  char *base = errbase();
  Bw b = {base, base + ERR_BUF - 8};
  bs(&b, "{\"err\":\"");
  bs(&b, code);
  bs(&b, "\",\"file\":");
  bj(&b, (const u8 *)fpath, slen(fpath) > 200 ? 200 : slen(fpath));
  bs(&b, ",\"span\":[");
  bu(&b, s);
  bs(&b, ",");
  bu(&b, e);
  bs(&b, "],\"line\":");
  bu(&b, line);
  bs(&b, ",\"expected\":");
  u32 en = slen(expected);
  bj(&b, (const u8 *)expected, en > 450 ? 450 : en);
  bs(&b, ",\"got\":");
  bj(&b, src + s, e - s > 40 ? 40 : e - s);
  if (got_type && *got_type) {
    u32 tn = slen(got_type);
    bs(&b, ",\"got_type\":");
    bj(&b, (const u8 *)got_type, tn > 24 ? 24 : tn);
  }
  if (hint && *hint) {
    u32 hn = slen(hint);
    bs(&b, ",\"hint\":");
    bj(&b, (const u8 *)hint, hn > 360 ? 360 : hn);
  }
  bs(&b, "}");
  err_out(&b, base);
}
static __attribute__((noreturn, noinline)) void fail(const char *code, u32 s, u32 e, const char *expected) {
  fail_ex(code, s, e, expected, 0, 0);
}

static u8 lcase(u8 c) { return (u8)(c >= 'A' && c <= 'Z' ? c + 32 : c); }
static int ch_eq(u8 a, u8 b) {
  a = lcase(a);
  b = lcase(b);
  return a == b || (a == '.' && b == '_') || (a == '_' && b == '.');
}
static u32 edit_dist(const u8 *a, u32 na, const u8 *b, u32 nb) {
  if (na > 48) na = 48;
  if (nb > 48) nb = 48;
  u8 pp[49], p[49], c[49];
  for (u32 j = 0; j <= nb; j++) pp[j] = p[j] = (u8)j;
  for (u32 i = 0; i < na; i++) {
    c[0] = (u8)(i + 1);
    for (u32 j = 0; j < nb; j++) {
      u8 v = (u8)(p[j] + (ch_eq(a[i], b[j]) ? 0 : 1));
      if (p[j + 1] + 1 < v) v = (u8)(p[j + 1] + 1);
      if (c[j] + 1 < v) v = (u8)(c[j] + 1);
      if (i > 0 && j > 0 && ch_eq(a[i], b[j - 1]) && ch_eq(a[i - 1], b[j]) && pp[j - 1] + 1 < v) v = (u8)(pp[j - 1] + 1);
      c[j + 1] = v;
    }
    memcpy(pp, p, nb + 1);
    memcpy(p, c, nb + 1);
  }
  return p[nb];
}
static u32 fuzzy_score(const u8 *q, u32 nq, const u8 *cand, u32 nc) {
  if (!nq || !nc) return 999;
  u32 best = 999, d = edit_dist(q, nq, cand, nc);
  u32 maxd = nq <= 2 ? 1 : nq <= 5 ? 2 : 3;
  if (d <= maxd && (d < nq || (nq == 1 && d == 1 && nc == 2 && ch_eq(q[0], cand[0])))) {
    u32 diff = nc > nq ? nc - nq : nq - nc;
    best = d * 8 + (diff > 20 ? 20 : diff);
  }
  if (nq >= 2 && nc > nq) {
    u32 extra = nc - nq > 20 ? 20 : nc - nq;
    u32 k = 0;
    while (k < nq && ch_eq(q[k], cand[k])) k++;
    if (k == nq) {
      u32 sc = (cand[nq] == '_' ? 4u : nq >= 3 ? 12u : 999u) + extra;
      if (sc < best) best = sc;
    }
    k = 0;
    while (k < nq && ch_eq(q[k], cand[nc - nq + k])) k++;
    if (k == nq) {
      u32 sc = (cand[nc - nq - 1] == '_' ? 5u : nq >= 3 ? 14u : 999u) + extra;
      if (sc < best) best = sc;
    }
    if (nq >= 3 && best > 20 + extra) {
      for (u32 off = 1; off + nq < nc; off++) {
        k = 0;
        while (k < nq && ch_eq(q[k], cand[off + k])) k++;
        if (k == nq) { best = 20 + extra; break; }
      }
    }
  } else if (nc >= 2 && nq > nc) {
    u32 k = 0;
    while (k < nc && ch_eq(q[k], cand[k])) k++;
    if (k == nc && (q[nc] == '_' || q[nc] == '.')) {
      u32 extra = nq - nc > 20 ? 20 : nq - nc;
      u32 sc = 15 + extra;
      if (sc < best) best = sc;
    }
  }
  return best;
}
static const char *cast_hint(u8 got, u8 want) {
  if (got == TI32 && want == TI) return "sext.i64 (signed) or zext.i64 (unsigned)";
  if (got == TI && want == TI32) return "trunc.i32";
  if (got == TB && want == TI) return "zext.i64";
  if (got == TB && want == TI32) return "select.i32 %b, 1:i32, 0:i32 (or zext.i64 then trunc.i32)";
  if (got == TI && want == TB) return "ne.i64 %x, 0:i64";
  if (got == TI32 && want == TB) return "ne.i32 %x, 0:i32";
  if ((got == TI || got == TI32) && want == TF) return "sitofp.f64";
  if ((got == TI || got == TI32) && want == TF32) return "sitofp.f32";
  if ((got == TF || got == TF32) && want == TI) return "fptosi.i64";
  if ((got == TF || got == TF32) && want == TI32) return "fptosi.i32";
  if (got == TF32 && want == TF) return "fpext.f64";
  if (got == TF && want == TF32) return "fptrunc.f32";
  if (got == TI && want == TP) return "inttoptr.ptr";
  if (got == TP && want == TI) return "ptrtoint.i64";
  if (got == TI32 && want == TP) return "zext.i64 then inttoptr.ptr";
  if (got == TF32 && want == TV8) return "splat.f32x8";
  if (got == TF32 && want == TV4) return "splat.f32x4";
  if (got == TF && want == TD4) return "splat.f64x4";
  if (got == TI32 && want == TI4) return "splat.i32x4";
  if (got == TI && want == TI8) return "splat.i32x8";
  if (got == TI && want == TU8) return "splat.u8x32";
  if (got == TI8 && want == TV8) return "sitofp.f32x8 (or bitcast.f32x8)";
  if (got == TV8 && want == TI8) return "fptosi.i32x8 (or bitcast.i32x8)";
  if (got == TI4 && want == TV4) return "sitofp.f32x4 (or bitcast.f32x4)";
  if (got == TV4 && want == TI4) return "fptosi.i32x4 (or bitcast.i32x4)";
  if (got == TB && (want == TV8 || want == TI8 || want == TV4 || want == TI4)) return "vector select needs a lane mask from vector cmp (e.g. lt.f32x8)";
  return 0;
}
static int is_lit_type(u8 t) { return t == TI || t == TI32 || t == TF || t == TF32 || t == TP || t == TB; }
static __attribute__((noreturn, noinline)) void need_fail(u32 s, u32 e, u8 got, u8 want) {
  char h[260];
  Bw b = {h, h + 250};
  const char *ch = cast_hint(got, want);
  int is_lit = e > s && src[s] != '%' && src[s] != '$';
  if (is_lit && is_lit_type(want)) {
    u32 col = e;
    while (col > s && src[col - 1] != ':') col--;
    bs(&b, "use :");
    bs(&b, tname[want]);
    bs(&b, " literal");
    if (want == TB) bs(&b, " (0:bool or 1:bool)");
    else if (col > s + 1 && col - 1 - s <= 24 && (want == TF || want == TF32 || (got != TF && got != TF32))) {
      bs(&b, " (e.g. ");
      bsn(&b, src + s, col - 1 - s);
      bs(&b, ":");
      bs(&b, tname[want]);
      bs(&b, ")");
    }
    if (ch) { bs(&b, " or convert with "); bs(&b, ch); }
  } else if (ch) {
    if (got == TB && (want == TV8 || want == TI8 || want == TV4 || want == TI4)) bs(&b, ch);
    else if (want == TB && (got == TI || got == TI32)) { bs(&b, "compare with "); bs(&b, ch); }
    else { bs(&b, "convert with "); bs(&b, ch); }
  }
  *b.p = 0;
  fail_ex("type_mismatch", s, e, tname[want], tname[got], h[0] ? h : 0);
}
static void fmt_sig(Bw *b, u8 np, u64 sig, u8 ret) {
  bs(b, "(");
  for (u32 j = 0; j < np; j++) {
    if (j) bs(b, ", ");
    u8 pt = (u8)((sig >> (4 * j)) & 15);
    bs(b, pt < NTYPES ? tname[pt] : "?");
  }
  bs(b, ") -> ");
  bs(b, ret < NTYPES ? tname[ret] : "?");
}
static u32 item_name(u32 i, u32 *nn) {
  u32 s = g.items[i].s + (g.items[i].kind == 3 ? 10 : 3), e = s;
  while (e < g.items[i].e && src[e] != '(' && src[e] > 0x20) e++;
  *nn = e - s;
  return s;
}
static void fmt_item_sig(Bw *b, u32 it) {
  u32 nn, ns = item_name(it, &nn), p = ns + nn, e = g.items[it].e;
  bsn(b, src + ns, nn > 32 ? 32 : nn);
  while (p < e && src[p] <= 0x20) p++;
  if (p >= e || src[p] != '(') return;
  p++;
  bs(b, "(");
  u32 np = 0;
  while (p < e && src[p] != ')') {
    while (p < e && src[p] <= 0x20) p++;
    if (p >= e || src[p] == ')') break;
    while (p < e && src[p] != ':' && src[p] != ')' && src[p] != '\n') p++;
    if (p >= e || src[p] != ':') break;
    p++;
    while (p < e && src[p] <= 0x20) p++;
    u32 ts = p;
    while (p < e && src[p] > 0x20 && src[p] != ',' && src[p] != ')') p++;
    if (np++) bs(b, ", ");
    bsn(b, src + ts, p - ts > 10 ? 10 : p - ts);
    while (p < e && src[p] != ',' && src[p] != ')') p++;
    if (p < e && src[p] == ',') p++;
  }
  if (p < e && src[p] == ')') p++;
  bs(b, ")");
  while (p < e && src[p] <= 0x20) p++;
  if (p + 2 <= e && src[p] == '-' && src[p + 1] == '>') {
    p += 2;
    while (p < e && src[p] <= 0x20) p++;
    u32 rs = p;
    while (p < e && src[p] > 0x20 && src[p] != '{') p++;
    bs(b, " -> ");
    bsn(b, src + rs, p - rs > 10 ? 10 : p - rs);
  }
}
static int eq_lit(const u8 *p, u32 n, const char *lit) {
  u32 m = slen(lit);
  return n == m && !memcmp(p, lit, m);
}
static const char *unknown_type_hint_str(const u8 *p, u32 n) {
  if (eq_lit(p, n, "u64") || eq_lit(p, n, "uint64") || eq_lit(p, n, "usize")) return "no unsigned types; use i64 with unsigned ops (ult/ule/ugt/uge/udiv/urem.i64)";
  if (eq_lit(p, n, "u32") || eq_lit(p, n, "uint32") || eq_lit(p, n, "uint")) return "no unsigned types; use i32 with unsigned ops (ult/ule/ugt/uge/udiv/urem.i32)";
  if (eq_lit(p, n, "u8") || eq_lit(p, n, "i8") || eq_lit(p, n, "byte") || eq_lit(p, n, "char")) return "no scalar byte type; use i64 with load8.i64/store8.i64 (or u8x32 for SIMD)";
  if (eq_lit(p, n, "i16") || eq_lit(p, n, "u16") || eq_lit(p, n, "short")) return "no scalar 16-bit int type; use i64 with load16.i64/store16.i64";
  if (eq_lit(p, n, "f16") || eq_lit(p, n, "half")) return "no scalar f16 type; use f32 with load16.f32/store16.f32";
  if (eq_lit(p, n, "i1")) return "use bool (literals 0:bool or 1:bool)";
  if (eq_lit(p, n, "int") || eq_lit(p, n, "long")) return "use i64 or i32";
  if (eq_lit(p, n, "float")) return "use f32";
  if (eq_lit(p, n, "double")) return "use f64";
  if (eq_lit(p, n, "vec4") || eq_lit(p, n, "float4")) return "use f32x4";
  if (eq_lit(p, n, "ivec4") || eq_lit(p, n, "uvec4") || eq_lit(p, n, "int4")) return "use i32x4";
  return 0;
}
static __attribute__((noreturn, noinline)) void unknown_type_fail(u32 s, u32 e) {
  const char *h = unknown_type_hint_str(src + s, e - s);
  fail_ex("unknown_type", s, e, "i64|i32|f64|f32|f32x4|i32x4|f32x8|f64x4|u8x32|i32x8|ptr|bool|void", 0, h ? h : "valid types: i64, i32, f64, f32, f32x4, i32x4, f32x8, f64x4, u8x32, i32x8, ptr, bool, void");
}
static __attribute__((noreturn, noinline)) void call_sig_fail(u32 s, u32 e, const u8 *fn, u32 fnn, u8 fnp, u64 fsig, u8 fret, u8 na, u64 sig, u8 ret, u8 kind) {
  char h[280];
  Bw b = {h, h + 270};
  if (kind == CK_SPAWN) {
    bs(&b, "spawn target must be fn(ptr) -> void; ");
    bsn(&b, fn, fnn > 32 ? 32 : fnn);
    fmt_sig(&b, fnp, fsig, fret);
  } else {
    bs(&b, "expected ");
    bsn(&b, fn, fnn > 32 ? 32 : fnn);
    fmt_sig(&b, fnp, fsig, fret);
    bs(&b, ", got ");
    fmt_sig(&b, na, sig, ret);
  }
  *b.p = 0;
  fail_ex("call_sig", s, e, "args/result matching fn signature", 0, h);
}
#define ASSERT(c, what) do { if (UNLIKELY(!(c))) die("internal", what); } while (0)

INL void *ra(Rg *r, u64 n, u64 al) {
  u8 *p = (u8 *)(((u64)r->p + al - 1) & ~(al - 1));
  if (UNLIKELY(p + n > r->end)) die("arena_full", "");
  r->p = p + n;
  return p;
}
#define TA(T, n) ((T *)ra(&w->tmp, sizeof(T) * (u64)(n), 8))
static void *tz(u64 bytes) { void *p = ra(&w->tmp, bytes, 8); memset(p, 0, bytes); return p; }
static void *grow_(void *old, u32 *cap, u32 esz) {
  u32 nc = *cap * 2 + 16;
  void *p = ra(&w->tmp, (u64)nc * esz, 8);
  memcpy(p, old, (u64)*cap * esz);
  *cap = nc;
  return p;
}
#define PUSH(arr, n, cap) (UNLIKELY((n) == (cap)) ? ((arr) = grow_((arr), &(cap), sizeof *(arr)), 0) : 0, &(arr)[(n)++])

INL u64 ld64(const u8 *p) { u64 v; __builtin_memcpy(&v, p, 8); return v; }
INL u64 hk(u64 a, u64 b) {
  u64 h = (a ^ (b * 0x9FB21C651E98DF25ull)) * 0x9E3779B97F4A7C15ull;
  return h ^ (h >> 29);
}
INL u32 hc(K16 k) { return (u32)_mm_crc32_u64(_mm_crc32_u64(0, k.a), k.b); }
INL u32 ld32(const u8 *p) { u32 v; __builtin_memcpy(&v, p, 4); return v; }
static const u8 mtab[32] = {255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255};
INL K16 key16(const u8 *p, u32 n) {
  __m128i v = _mm_and_si128(_mm_loadu_si128((const __m128i *)p), _mm_loadu_si128((const __m128i *)(mtab + 16 - n)));
  return (K16){(u64)_mm_cvtsi128_si64(v), (u64)_mm_extract_epi64(v, 1)};
}
static __attribute__((noinline)) K16 keyn_slow(const u8 *p, u32 n) {
  u64 a = n, b = 0x1234567;
  for (u32 i = 0; i < n; i += 16) {
    K16 k = key16(p + i, n - i < 16 ? n - i : 16);
    a = hk(a ^ k.a, k.b);
    b = hk(b ^ k.b, k.a + i);
  }
  return (K16){a, b | 1ull << 63};
}
INL K16 keyn(const u8 *p, u32 n) { return LIKELY(n <= 16) ? key16(p, n) : keyn_slow(p, n); }
INL int idok(const u8 *p, u32 n) {
  if (UNLIKELY(n == 0 || n > 16)) {
    if (!n || (u8)(p[0] - '0') < 10) return 0;
    for (u32 i = 0; i < n; i++) {
      u8 c = p[i];
      if (!((u8)((c | 0x20) - 'a') < 26 || (u8)(c - '0') < 10 || c == '_')) return 0;
    }
    return 1;
  }
  __m128i v = _mm_and_si128(_mm_loadu_si128((const __m128i *)p), _mm_loadu_si128((const __m128i *)(mtab + 16 - n)));
  __m128i lo = _mm_sub_epi8(_mm_or_si128(v, _mm_set1_epi8(0x20)), _mm_set1_epi8('a'));
  __m128i al = _mm_cmpeq_epi8(_mm_min_epu8(lo, _mm_set1_epi8(25)), lo);
  __m128i dg = _mm_sub_epi8(v, _mm_set1_epi8('0'));
  __m128i dd = _mm_cmpeq_epi8(_mm_min_epu8(dg, _mm_set1_epi8(9)), dg);
  __m128i ok = _mm_or_si128(_mm_or_si128(al, dd), _mm_or_si128(_mm_cmpeq_epi8(v, _mm_set1_epi8('_')), _mm_cmpeq_epi8(v, _mm_setzero_si128())));
  return _mm_movemask_epi8(ok) == 0xFFFF && (u8)(p[0] - '0') >= 10;
}

typedef struct { u32 d[84]; u32 n; } Big;
static void big_muladd(Big *b, u32 m, u32 a) {
  u64 c = a;
  for (u32 i = 0; i < b->n; i++) {
    u64 t = (u64)b->d[i] * m + c;
    b->d[i] = (u32)t;
    c = t >> 32;
  }
  if (c) b->d[b->n++] = (u32)c;
}
static void big_shl(Big *b, u32 k) {
  u32 ws = k >> 5, sh = k & 31;
  if (!b->n) return;
  for (u32 i = b->n; i-- > 0;) b->d[i + ws] = b->d[i];
  for (u32 i = 0; i < ws; i++) b->d[i] = 0;
  b->n += ws;
  if (sh) {
    u32 c = 0;
    for (u32 i = ws; i < b->n; i++) {
      u32 t = b->d[i];
      b->d[i] = (t << sh) | c;
      c = t >> (32 - sh);
    }
    if (c) b->d[b->n++] = c;
  }
}
static u32 big_bits(const Big *b) { return b->n ? 32 * (b->n - 1) + (32 - (u32)__builtin_clz(b->d[b->n - 1])) : 0; }
static int big_cmp(const Big *a, const Big *b) {
  if (a->n != b->n) return a->n < b->n ? -1 : 1;
  for (u32 i = a->n; i-- > 0;)
    if (a->d[i] != b->d[i]) return a->d[i] < b->d[i] ? -1 : 1;
  return 0;
}
static void big_mul64(Big *r, const Big *a, u64 q) {
  u32 ql = (u32)q, qh = (u32)(q >> 32);
  r->n = a->n + 2;
  for (u32 i = 0; i < r->n; i++) r->d[i] = 0;
  u64 c = 0;
  for (u32 i = 0; i < a->n; i++) {
    u64 t = (u64)a->d[i] * ql + c;
    r->d[i] = (u32)t;
    c = t >> 32;
  }
  r->d[a->n] = (u32)c;
  c = 0;
  for (u32 i = 0; i < a->n; i++) {
    u64 t = (u64)a->d[i] * qh + r->d[i + 1] + c;
    r->d[i + 1] = (u32)t;
    c = t >> 32;
  }
  r->d[a->n + 1] = (u32)c;
  while (r->n && !r->d[r->n - 1]) r->n--;
}

static int pfloat(const u8 *p, u32 n, int f32, u64 *out) {
  static const double p10[23] = {1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};
  static const float p10f[11] = {1e0f, 1e1f, 1e2f, 1e3f, 1e4f, 1e5f, 1e6f, 1e7f, 1e8f, 1e9f, 1e10f};
  int neg = 0;
  if (n && p[0] == '-') { neg = 1; p++; n--; }
  u64 sign = neg ? (f32 ? 1ull << 31 : 1ull << 63) : 0;
  u64 inf = f32 ? 0x7F800000ull : 0x7FF0000000000000ull;
  if (n == 3 && p[0] == 'i' && p[1] == 'n' && p[2] == 'f') { *out = sign | inf; return 1; }
  if (n == 3 && p[0] == 'n' && p[1] == 'a' && p[2] == 'n') { *out = sign | (f32 ? 0x7FC00000ull : 0x7FF8000000000000ull); return 1; }
  u8 dig[64];
  u32 nd = 0, i = 0;
  i32 e10 = 0;
  int any = 0;
  while (i < n && (u8)(p[i] - '0') < 10) { any = 1; if (nd || p[i] != '0') dig[nd++] = (u8)(p[i] - '0'); i++; }
  if (!any) return 0;
  if (i < n && p[i] == '.') {
    i++;
    int fr = 0;
    while (i < n && (u8)(p[i] - '0') < 10) { fr = 1; e10--; if (nd || p[i] != '0') dig[nd++] = (u8)(p[i] - '0'); i++; }
    if (!fr) return 0;
  }
  if (i < n && (p[i] == 'e' || p[i] == 'E')) {
    i++;
    int en = 0, ed = 0;
    u32 ev = 0;
    if (i < n && (p[i] == '-' || p[i] == '+')) { en = p[i] == '-'; i++; }
    while (i < n && (u8)(p[i] - '0') < 10) { ed = 1; if (ev < 100000) ev = ev * 10 + (u32)(p[i] - '0'); i++; }
    if (!ed) return 0;
    e10 += en ? -(i32)ev : (i32)ev;
  }
  if (i != n) return 0;
  if (!nd) { *out = sign; return 1; }
  if (nd <= 19) {
    u64 m = 0;
    for (u32 k = 0; k < nd; k++) m = m * 10 + dig[k];
    if (!f32 && m <= (1ull << 53) && e10 >= -22 && e10 <= 22) {
      double d = (double)m;
      d = e10 < 0 ? d / p10[-e10] : d * p10[e10];
      u64 b;
      __builtin_memcpy(&b, &d, 8);
      *out = b | sign;
      return 1;
    }
    if (f32 && m <= (1u << 24) && e10 >= -10 && e10 <= 10) {
      float f = (float)m;
      f = e10 < 0 ? f / p10f[-e10] : f * p10f[e10];
      u32 b;
      __builtin_memcpy(&b, &f, 4);
      *out = b | sign;
      return 1;
    }
  }
  if (nd <= 19 && e10 >= -27 && e10 <= 27) {
    static const long double p10l[28] = {1e0L, 1e1L, 1e2L, 1e3L, 1e4L, 1e5L, 1e6L, 1e7L, 1e8L, 1e9L, 1e10L, 1e11L, 1e12L, 1e13L,
                                         1e14L, 1e15L, 1e16L, 1e17L, 1e18L, 1e19L, 1e20L, 1e21L, 1e22L, 1e23L, 1e24L, 1e25L, 1e26L, 1e27L};
    u64 m = 0;
    for (u32 k = 0; k < nd; k++) m = m * 10 + dig[k];
    long double x = (long double)m;
    x = e10 < 0 ? x / p10l[-e10] : x * p10l[e10];
    u64 xm;
    u16 xe;
    __builtin_memcpy(&xm, &x, 8);
    __builtin_memcpy(&xe, (const u8 *)&x + 8, 2);
    i32 ex = (i32)(xe & 0x7FFF) - 16383;
    u64 low = f32 ? xm & ((1ull << 40) - 1) : xm & 0x7FF, half = f32 ? 1ull << 39 : 0x400;
    if ((xm >> 63) && low != half && ex >= (f32 ? -126 : -1022) && ex <= (f32 ? 127 : 1023)) {
      if (f32) {
        float f = (float)x;
        u32 b;
        __builtin_memcpy(&b, &f, 4);
        *out = b | sign;
      } else {
        double d = (double)x;
        u64 b;
        __builtin_memcpy(&b, &d, 8);
        *out = b | sign;
      }
      return 1;
    }
  }
  i32 mag = (i32)nd + e10;
  if (mag > 310) { *out = sign | inf; return 1; }
  if (mag < -345) { *out = sign; return 1; }
  Big N = {.n = 0}, M = {.n = 1}, A, B, T;
  M.d[0] = 1;
  for (u32 k = 0; k < nd; k++) {
    if (N.n) big_muladd(&N, 10, dig[k]);
    else if (dig[k]) { N.d[0] = dig[k]; N.n = 1; }
  }
  for (i32 k = e10; k > 0; k--) big_muladd(&N, 10, 0);
  for (i32 k = e10; k < 0; k++) big_muladd(&M, 10, 0);
  int P = f32 ? 24 : 53, Emin = f32 ? -126 : -1022, Emax = f32 ? 127 : 1023;
  i32 k = 63 - ((i32)big_bits(&N) - (i32)big_bits(&M));
  u64 q;
  int sticky;
  for (;;) {
    A = N;
    B = M;
    if (k >= 0) big_shl(&A, (u32)k); else big_shl(&B, (u32)-k);
    q = 0;
    for (int bit = 63; bit >= 0; bit--) {
      u64 t = q | 1ull << bit;
      big_mul64(&T, &B, t);
      if (big_cmp(&T, &A) <= 0) q = t;
    }
    big_mul64(&T, &B, q);
    sticky = big_cmp(&T, &A) != 0;
    if (q >> 63) break;
    k++;
  }
  i32 E = 63 - k;
  i32 shift = 64 - P;
  if (E < Emin) shift += Emin - E;
  u64 mant = 0, rb = 0;
  if (shift <= 64) {
    mant = shift == 64 ? 0 : q >> shift;
    rb = (q >> (shift - 1)) & 1;
    if (shift >= 2 && (q & ((1ull << (shift - 1)) - 1))) sticky = 1;
  } else sticky = 1;
  if (rb && (sticky || (mant & 1))) mant++;
  u64 bits;
  if (E < Emin) bits = mant;
  else {
    if (mant == 1ull << P) { mant >>= 1; E++; }
    if (E > Emax) bits = inf;
    else bits = ((u64)(E - Emin + 1) << (P - 1)) | (mant & ((1ull << (P - 1)) - 1));
  }
  *out = bits | sign;
  return 1;
}

static int pint(const u8 *p, u32 n, u64 *out) {
  int neg = 0;
  if (n && p[0] == '-') { neg = 1; p++; n--; }
  if (!n) return 0;
  u64 v = 0;
  if (n > 2 && p[0] == '0' && p[1] == 'x') {
    if (n > 18) return 0;
    for (u32 i = 2; i < n; i++) {
      u8 c = p[i], d = (u8)(c - '0') < 10 ? (u8)(c - '0') : (u8)((c | 0x20) - 'a') < 6 ? (u8)((c | 0x20) - 'a' + 10) : 255;
      if (d == 255) return 0;
      v = v << 4 | d;
    }
  } else {
    if (n > 20 || (p[0] == '0' && n > 1)) return 0;
    for (u32 i = 0; i < n; i++) {
      u8 d = (u8)(p[i] - '0');
      if (d > 9 || v > (~0ull - d) / 10) return 0;
      v = v * 10 + d;
    }
  }
  if (neg) {
    if (v > 1ull << 63) return 0;
    v = (u64)0 - v;
  }
  *out = v;
  return 1;
}

static char op_names[1024][24];
static void op_reg(const char *a, const char *b, u8 kw, u8 sub, u8 t, u8 rt) {
  u8 buf[32] = {0};
  u32 n = 0;
  for (; *a; a++) buf[n++] = (u8)*a;
  if (b) { buf[n++] = '.'; for (; *b; b++) buf[n++] = (u8)*b; }
  K16 k = keyn(buf, n);
  u32 h = hc(k) & 1023;
  while (g.ops[h].kw) h = (h + 1) & 1023;
  g.ops[h] = (OpE){k.a, k.b, kw, sub, t, rt};
  memcpy(op_names[h], buf, n + 1);
}
INL OpE *op_find(K16 k) {
  u32 h = hc(k) & 1023;
  for (;;) {
    OpE *o = &g.ops[h];
    if (LIKELY(o->a == k.a && o->b == k.b)) return o;
    if (!o->kw) return 0;
    h = (h + 1) & 1023;
  }
}
static const u8 cast_from[] = {TI, TF, TB, TF32, TF, TF32, TI, TP, TI, TI, TU8, TI, TI, TI, TI}, cast_to[] = {TF, TI, TI, TF, TF32, TV8, TP, TI, TU8, TI8, TI, TI, TI, TI, TI};
static void op_init(void) {
  static const char *const ib[] = {"add", "sub", "mul", "div", "rem", "and", "or", "xor", "shl", "shr", "sar"};
  static const char *const cm[] = {"eq", "ne", "lt", "le", "gt", "ge"};
  static const char *const cs[] = {"sitofp", "fptosi", "zext", "fpext", "fptrunc", "splat", "inttoptr", "ptrtoint", "splat", "splat", "movemask", "popcnt", "tzcnt", "lzcnt", "bswap"};
  static const u8 ft[] = {TF, TF32, TV8, TV4}, lt[] = {TB, TI, TF, TP, TF32, TV8, TU8, TI8, TI32, TV4, TI4}, iv[] = {TU8, TI8}, st[] = {TI, TP, TB, TF, TF32, TI32};
  for (u8 i = 0; i < 11; i++) { op_reg(ib[i], "i64", KW_BIN, i, TI, TI); op_reg(ib[i], "i32", KW_BIN, i, TI32, TI32); }
  for (u8 i = 0; i < 6; i++) op_reg(cm[i], "i32", KW_CMP, i, TI32, TB);
  {
    static const char *const ucm[] = {"ult", "ule", "ugt", "uge"};
    for (u8 i = 0; i < 4; i++) { op_reg(ucm[i], "i32", KW_CMP, (u8)((C_LT + i) | 0x80), TI32, TB); op_reg(ucm[i], "i64", KW_CMP, (u8)((C_LT + i) | 0x80), TI, TB); }
    op_reg("udiv", "i32", KW_BIN, B_DIV | 0x80, TI32, TI32);
    op_reg("urem", "i32", KW_BIN, B_REM | 0x80, TI32, TI32);
    op_reg("udiv", "i64", KW_BIN, B_DIV | 0x80, TI, TI);
    op_reg("urem", "i64", KW_BIN, B_REM | 0x80, TI, TI);
  }
  op_reg("sext", "i64", KW_CAST, K_SEXT, TI32, TI);
  op_reg("trunc", "i32", KW_CAST, K_TRUNC32, TI, TI32);
  op_reg("fptosi", "i32", KW_CAST, K_F32TOI32, TF32, TI32);
  op_reg("bitcast", "i32", KW_CAST, K_BITF2I, TF32, TI32);
  op_reg("min", "i64", KW_BIN, B_MIN, TI, TI);
  op_reg("max", "i64", KW_BIN, B_MAX, TI, TI);
  op_reg("min", "i32", KW_BIN, B_MIN, TI32, TI32);
  op_reg("max", "i32", KW_BIN, B_MAX, TI32, TI32);
  op_reg("umin", "i64", KW_BIN, B_MIN | 0x80, TI, TI);
  op_reg("umax", "i64", KW_BIN, B_MAX | 0x80, TI, TI);
  op_reg("umin", "i32", KW_BIN, B_MIN | 0x80, TI32, TI32);
  op_reg("umax", "i32", KW_BIN, B_MAX | 0x80, TI32, TI32);
  op_reg("abs", "i64", KW_CAST, K_ABS, TI, TI);
  op_reg("abs", "i32", KW_CAST, K_ABS, TI32, TI32);
  op_reg("clamp", "i64", KW_CLAMP, 0, TI, TI);
  op_reg("clamp", "i32", KW_CLAMP, 0, TI32, TI32);
  op_reg("clamp", "f64", KW_CLAMP, 0, TF, TF);
  op_reg("clamp", "f32", KW_CLAMP, 0, TF32, TF32);
  op_reg("uclamp", "i64", KW_CLAMP, 0x80, TI, TI);
  op_reg("uclamp", "i32", KW_CLAMP, 0x80, TI32, TI32);
  {
    static const u8 ep_t[] = {TI32, TF32, TI, TF, TP, TV4, TI4, TV8, TI8, TU8, TD4};
    static const u8 ep_sh[] = {2, 2, 3, 3, 3, 4, 4, 5, 5, 5, 5};
    for (int j = 0; j < 11; j++) op_reg("elem_ptr", tname[ep_t[j]], KW_ELEMPTR, ep_sh[j], ep_t[j], TP);
  }
  {
    static const char *const dn[] = {"add", "sub", "mul", "div", "min", "max"};
    static const u8 ds[] = {B_ADD, B_SUB, B_MUL, B_DIV, B_MIN, B_MAX};
    for (int j = 0; j < 6; j++) op_reg(dn[j], "f64x4", KW_BIN, ds[j], TD4, TD4);
    op_reg("fma", "f64x4", KW_FMA, 0, TD4, TD4);
    op_reg("load", "f64x4", KW_LOAD, 0, TD4, TD4);
    op_reg("store", "f64x4", KW_STORE, 0, TD4, TV);
    op_reg("loadu", "f64x4", KW_LOAD, 1, TD4, TD4);
    op_reg("storeu", "f64x4", KW_STORE, 1, TD4, TV);
    op_reg("splat", "f64x4", KW_CAST, K_SPLAT, TF, TD4);
    op_reg("abs", "f64x4", KW_CAST, K_ABS, TD4, TD4);
    op_reg("extract", "f64", KW_VLANE, VL_EXTRACT, TD4, TF);
    op_reg("insert", "f64x4", KW_VLANE, VL_INSERT, TD4, TD4);
    op_reg("vec4", "f64x4", KW_VLANE, VL_VEC4, TF, TD4);
  }
  for (u8 i = 5; i < 8; i++) op_reg(ib[i], "bool", KW_BIN, i, TB, TB);
  for (u8 i = 0; i < 4; i++) for (int j = 0; j < 4; j++) op_reg(ib[i], tname[ft[j]], KW_BIN, i, ft[j], ft[j]);
  for (u8 i = 0; i < 6; i++) { op_reg(cm[i], "i64", KW_CMP, i, TI, TB); op_reg(cm[i], "f64", KW_CMP, i, TF, TB); op_reg(cm[i], "f32", KW_CMP, i, TF32, TB); }
  for (u8 i = 0; i < 2; i++) { op_reg(cm[i], "bool", KW_CMP, i, TB, TB); op_reg(cm[i], "ptr", KW_CMP, i, TP, TB); }
  for (int j = 0; j < 2; j++) {
    const char *tn = tname[iv[j]];
    op_reg("add", tn, KW_BIN, B_ADD, iv[j], iv[j]);
    op_reg("sub", tn, KW_BIN, B_SUB, iv[j], iv[j]);
    op_reg("and", tn, KW_BIN, B_AND, iv[j], iv[j]);
    op_reg("or", tn, KW_BIN, B_OR, iv[j], iv[j]);
    op_reg("xor", tn, KW_BIN, B_XOR, iv[j], iv[j]);
    op_reg("eq", tn, KW_BIN, B_VEQ, iv[j], iv[j]);
    op_reg("gt", tn, KW_BIN, B_VGT, iv[j], iv[j]);
    op_reg("loadu", tn, KW_LOAD, 1, iv[j], iv[j]);
    op_reg("storeu", tn, KW_STORE, 1, iv[j], TV);
  }
  op_reg("mul", "i32x8", KW_BIN, B_MUL, TI8, TI8);
  {
    static const char *const fb[] = {"and", "or", "xor", "andn"}, *const fc[] = {"eq", "lt", "le", "gt", "ge"}, *const sh[] = {"shl", "shr", "sar"};
    static const u8 fbs[] = {B_AND, B_OR, B_XOR, B_ANDN}, fcs[] = {B_VEQ, B_VLT, B_VLE, B_VGT, B_VGE}, mm[] = {TV8, TF, TF32, TI8, TU8, TV4};
    for (int j = 0; j < 4; j++) op_reg(fb[j], "f32x4", KW_BIN, fbs[j], TV4, TV4);
    for (int j = 0; j < 5; j++) op_reg(fc[j], "f32x4", KW_BIN, fcs[j], TV4, TV4);
    op_reg("ne", "f32x4", KW_BIN, B_VNE, TV4, TV4);
    op_reg("select", "f32x4", KW_SEL, 0, TV4, TV4);
    op_reg("splat", "f32x4", KW_CAST, K_SPLAT, TF32, TV4);
    op_reg("loadu", "f32x4", KW_LOAD, 1, TV4, TV4);
    op_reg("storeu", "f32x4", KW_STORE, 1, TV4, TV);
    op_reg("extract", "f32", KW_VLANE, VL_EXTRACT, TV4, TF32);
    op_reg("insert", "f32x4", KW_VLANE, VL_INSERT, TV4, TV4);
    op_reg("dot3", "f32", KW_VLANE, VL_DOT3, TV4, TF32);
    op_reg("dot4", "f32", KW_VLANE, VL_DOT4, TV4, TF32);
    op_reg("shuffle", "f32x4", KW_VLANE, VL_SHUF, TV4, TV4);
    op_reg("swizzle", "f32x4", KW_VLANE, VL_SWZ, TV4, TV4);
    op_reg("cross3", "f32x4", KW_VLANE, VL_CROSS, TV4, TV4);
    op_reg("length3", "f32", KW_VLANE, VL_LEN3, TV4, TF32);
    op_reg("normalize3", "f32x4", KW_VLANE, VL_NORM3, TV4, TV4);
    op_reg("vec4", "f32x4", KW_VLANE, VL_VEC4, TF32, TV4);
    op_reg("load3", "f32x4", KW_LOAD, 5, TV4, TV4);
    op_reg("store3", "f32x4", KW_STORE, 5, TV4, TV);
    for (int j = 0; j < 6; j++) { op_reg("min", tname[mm[j]], KW_BIN, B_MIN, mm[j], mm[j]); op_reg("max", tname[mm[j]], KW_BIN, B_MAX, mm[j], mm[j]); }
    for (int j = 0; j < 4; j++) op_reg(fb[j], "f32x8", KW_BIN, fbs[j], TV8, TV8);
    for (int j = 0; j < 5; j++) op_reg(fc[j], "f32x8", KW_BIN, fcs[j], TV8, TV8);
    for (int j = 0; j < 3; j++) op_reg(sh[j], "i32x8", KW_BIN, (u8)(B_SHL + j), TI8, TI8);
    op_reg("andn", "i32x8", KW_BIN, B_ANDN, TI8, TI8);
    op_reg("andn", "u8x32", KW_BIN, B_ANDN, TU8, TU8);
    for (int j = 0; j < 4; j++) {
      op_reg("sqrt", tname[ft[j]], KW_CAST, K_SQRT, ft[j], ft[j]);
      op_reg("floor", tname[ft[j]], KW_CAST, K_FLOOR, ft[j], ft[j]);
      op_reg("ceil", tname[ft[j]], KW_CAST, K_CEIL, ft[j], ft[j]);
      op_reg("trunc", tname[ft[j]], KW_CAST, K_TRUNC, ft[j], ft[j]);
      op_reg("round", tname[ft[j]], KW_CAST, K_ROUND, ft[j], ft[j]);
      op_reg("abs", tname[ft[j]], KW_CAST, K_ABS, ft[j], ft[j]);
    }
    op_reg("ne", "f32x8", KW_BIN, B_VNE, TV8, TV8);
    for (int j = 0; j < 10; j++) op_reg(tr_names[j], "f32", KW_CAST, (u8)(K_SIN + j), TF32, TF32);
    op_reg("pow", "f32", KW_BIN, B_POW, TF32, TF32);
    op_reg("atan2", "f32", KW_BIN, B_ATAN2, TF32, TF32);
    op_reg("rsqrt", "f32", KW_CAST, K_RSQRT, TF32, TF32);
    op_reg("sitofp", "f32", KW_CAST, K_SITOFP32, TI, TF32);
    op_reg("bitcast", "i64", KW_CAST, K_BITF2I, TF32, TI);
    op_reg("bitcast", "f32", KW_CAST, K_BITI2F, TI, TF32);
    op_reg("bitcast", "f64", KW_CAST, K_BITI2D, TI, TF);
    op_reg("fptosi", "i32x8", KW_CAST, K_CVTTPS, TV8, TI8);
    op_reg("sitofp", "f32x8", KW_CAST, K_CVTDQ, TI8, TV8);
    op_reg("bitcast", "i32x8", KW_CAST, K_BITCAST, TV8, TI8);
    op_reg("bitcast", "f32x8", KW_CAST, K_BITCAST, TI8, TV8);
    op_reg("select", "f32x8", KW_SEL, 0, TV8, TV8);
    op_reg("select", "i32x8", KW_SEL, 0, TI8, TI8);
  }
  for (u8 i = 0; i < NCASTS; i++) op_reg(cs[i], tname[cast_to[i]], KW_CAST, i, cast_from[i], cast_to[i]);
  for (int j = 0; j < 6; j++) op_reg("select", tname[st[j]], KW_SEL, 0, st[j], st[j]);
  for (int j = 0; j < 11; j++) { op_reg("load", tname[lt[j]], KW_LOAD, 0, lt[j], lt[j]); op_reg("store", tname[lt[j]], KW_STORE, 0, lt[j], TV); }
  {
    static const char *const i4n[] = {"add", "sub", "mul", "and", "or", "xor", "andn", "eq", "gt", "min", "max", "shl", "shr", "sar"};
    static const u8 i4s[] = {B_ADD, B_SUB, B_MUL, B_AND, B_OR, B_XOR, B_ANDN, B_VEQ, B_VGT, B_MIN, B_MAX, B_SHL, B_SHR, B_SAR};
    for (int j = 0; j < 14; j++) op_reg(i4n[j], "i32x4", KW_BIN, i4s[j], TI4, TI4);
    op_reg("select", "i32x4", KW_SEL, 0, TI4, TI4);
    op_reg("splat", "i32x4", KW_CAST, K_SPLATD, TI32, TI4);
    op_reg("loadu", "i32x4", KW_LOAD, 1, TI4, TI4);
    op_reg("storeu", "i32x4", KW_STORE, 1, TI4, TV);
    op_reg("extract", "i32", KW_VLANE, VL_EXTRACT, TI4, TI32);
    op_reg("insert", "i32x4", KW_VLANE, VL_INSERT, TI4, TI4);
    op_reg("shuffle", "i32x4", KW_VLANE, VL_SHUF, TI4, TI4);
    op_reg("swizzle", "i32x4", KW_VLANE, VL_SWZ, TI4, TI4);
    op_reg("vec4", "i32x4", KW_VLANE, VL_VEC4, TI32, TI4);
    op_reg("sitofp", "f32x4", KW_CAST, K_CVTDQ, TI4, TV4);
    op_reg("fptosi", "i32x4", KW_CAST, K_CVTTPS, TV4, TI4);
    op_reg("bitcast", "i32x4", KW_CAST, K_BITCAST, TV4, TI4);
    op_reg("bitcast", "f32x4", KW_CAST, K_BITCAST, TI4, TV4);
  }
  op_reg("hsum", "f32x8", KW_CAST, K_HSUM, TV8, TF32);
  op_reg("hsum", "f32x4", KW_CAST, K_HSUM, TV4, TF32);
  op_reg("hsum", "i32x8", KW_CAST, K_HSUM, TI8, TI32);
  op_reg("hsum", "i32x4", KW_CAST, K_HSUM, TI4, TI32);
  op_reg("unpack_u4", "i32x8", KW_CAST, K_UNPACK_LO, TI32, TI8);
  op_reg("unpack_u4_lo", "i32x4", KW_CAST, K_UNPACK_LO, TI32, TI4);
  op_reg("unpack_u4_hi", "i32x4", KW_CAST, K_UNPACK_HI, TI32, TI4);
  op_reg("load_u8x8", "i32x8", KW_LOAD, 6, TI8, TI8);
  op_reg("load16", "f32x8", KW_LOAD, 4, TV8, TV8);
  op_reg("store16", "f32x8", KW_STORE, 4, TV8, TV);
  op_reg("load8", "i64", KW_LOAD, 2, TI, TI);
  op_reg("load32", "i64", KW_LOAD, 3, TI, TI);
  op_reg("load16", "i64", KW_LOAD, 4, TI, TI);
  op_reg("store8", "i64", KW_STORE, 2, TI, TV);
  op_reg("store32", "i64", KW_STORE, 3, TI, TV);
  op_reg("store16", "i64", KW_STORE, 4, TI, TV);
  op_reg("load16", "f32", KW_LOAD, 4, TF32, TF32);
  op_reg("store16", "f32", KW_STORE, 4, TF32, TV);
  op_reg("load16", "f32x4", KW_LOAD, 4, TV4, TV4);
  op_reg("store16", "f32x4", KW_STORE, 4, TV4, TV);
  op_reg("atomic_add", "i64", KW_ATOM, A_ADD, TI, TI);
  op_reg("atomic_cas", "i64", KW_ATOM, A_CAS, TI, TI);
  op_reg("atomic_load", "i64", KW_ATOM, A_LOAD, TI, TI);
  op_reg("atomic_store", "i64", KW_ASTORE, 0, TI, TV);
  op_reg("atomic_xchg", "i64", KW_ATOM, A_XCHG, TI, TI);
  op_reg("atomic_add", "i32", KW_ATOM, A_ADD, TI32, TI32);
  op_reg("atomic_cas", "i32", KW_ATOM, A_CAS, TI32, TI32);
  op_reg("atomic_load", "i32", KW_ATOM, A_LOAD, TI32, TI32);
  op_reg("atomic_store", "i32", KW_ASTORE, 0, TI32, TV);
  op_reg("atomic_min", "i32", KW_ATOM, A_MIN, TI32, TI32);
  op_reg("atomic_max", "i32", KW_ATOM, A_MAX, TI32, TI32);
  op_reg("atomic_xchg", "i32", KW_ATOM, A_XCHG, TI32, TI32);
  op_reg("atomic_add", "f32", KW_ATOM, A_ADD, TF32, TF32);
  op_reg("icall", 0, KW_ICALL, 0, 0, 0);
  op_reg("spawn", 0, KW_SPAWN, 0, 0, TI);
  op_reg("fnaddr", 0, KW_FNADDR, 0, 0, TP);
  op_reg("fence", 0, KW_FENCE, 0, 0, 0);
  op_reg("mxcsr_get", 0, KW_MXGET, 0, 0, TI);
  op_reg("mxcsr_set", 0, KW_MXSET, 0, 0, 0);
  op_reg("global_id", 0, KW_GID, 0, 0, TI);
  op_reg("spec", "i32", KW_SPEC, 0, TI32, TI32);
  op_reg("spec", "f32", KW_SPEC, 0, TF32, TF32);
  op_reg("spec", "bool", KW_SPEC, 0, TB, TB);
  op_reg("global_id", "i32", KW_GID, 0, 0, TI32);
  op_reg("local_id", "i32", KW_GID, 1, 0, TI32);
  op_reg("group_id", "i32", KW_GID, 2, 0, TI32);
  op_reg("cpu_dispatch", 0, KW_CPUD, 0, 0, TI);
  op_reg("local_id", 0, KW_GID, 1, 0, TI);
  op_reg("group_id", 0, KW_GID, 2, 0, TI);
  op_reg("barrier", 0, KW_BARRIER, 0, 0, 0);
  op_reg("check", 0, KW_CHECK, 0, 0, 0);
  op_reg("sg_size", 0, KW_SG, SG_SIZE, 0, TI32);
  op_reg("sg_lane", 0, KW_SG, SG_LANE, 0, TI32);
  op_reg("sg_id", 0, KW_SG, SG_ID, 0, TI32);
  op_reg("sg_elect", 0, KW_SG, SG_ELECT, 0, TB);
  op_reg("sg_any", 0, KW_SG, SG_ANY, TB, TB);
  op_reg("sg_all", 0, KW_SG, SG_ALL, TB, TB);
  op_reg("sg_ballot", "i64", KW_SG, SG_BALLOT, TB, TI);
  {
    static const char *const sgn[] = {"sg_bcast", "sg_shuffle", "sg_add", "sg_min", "sg_max", "sg_prefix"};
    for (int j = 0; j < 6; j++) { op_reg(sgn[j], "i32", KW_SG, (u8)(SG_BCAST + j), TI32, TI32); op_reg(sgn[j], "f32", KW_SG, (u8)(SG_BCAST + j), TF32, TF32); }
  }
  for (int j = 0; j < 6; j++) op_reg(tx_names[j], "f32x4", j < 4 ? KW_TEX : KW_TEXST, (u8)j, TV4, j < 4 ? TV4 : TV);
  {
    static const u8 lt4[] = {TI32, TF32, TV4};
    for (int j = 0; j < 3; j++) { op_reg("lds_load", tname[lt4[j]], KW_LDS, LD_LOAD, lt4[j], lt4[j]); op_reg("lds_store", tname[lt4[j]], KW_LDSST, LD_STORE, lt4[j], TV); }
    op_reg("lds_add", "i32", KW_LDS, LD_ADD, TI32, TI32);
    op_reg("lds_min", "i32", KW_LDS, LD_MIN, TI32, TI32);
    op_reg("lds_max", "i32", KW_LDS, LD_MAX, TI32, TI32);
  }
  op_reg("spirv_module", 0, KW_SPVMOD, 0, 0, TP);
  op_reg("loadu", "f32x8", KW_LOAD, 1, TV8, TV8);
  op_reg("storeu", "f32x8", KW_STORE, 1, TV8, TV);
  op_reg("ptradd", "ptr", KW_PTRADD, 0, TP, TP);
  for (int j = 0; j < 4; j++) op_reg("fma", tname[ft[j]], KW_FMA, 0, ft[j], ft[j]);
  op_reg("call", 0, KW_CALL, 0, 0, 0);
  op_reg("syscall", 0, KW_SYS, 0, 0, TI);
  op_reg("alloca", 0, KW_ALLOCA, 0, 0, TP);
  op_reg("sizeof", 0, KW_SIZEOF, 0, 0, TI);
  op_reg("field", 0, KW_FIELD, 0, 0, TP);
  op_reg("str", 0, KW_STR, 0, 0, TP);
  op_reg("data", 0, KW_DATA, 0, 0, TP);
  op_reg("br", 0, KW_BR, 0, 0, 0);
  op_reg("br.prob", 0, KW_BRP, 0, 0, 0);
  op_reg("ret", 0, KW_RET, 0, 0, 0);
}

#define S3(a, b, c) ((u64)(a) | (u64)(b) << 8 | (u64)(c) << 16)
INL int ptype(const u8 *p, u32 n) {
  if (UNLIKELY(n < 3 || n > 5)) return -1;
  u64 k = ld64(p) & (~0ull >> (64 - 8 * n));
  switch (k) {
  case S3('i', '6', '4'): return TI;
  case S3('f', '6', '4'): return TF;
  case S3('f', '3', '2'): return TF32;
  case S3('p', 't', 'r'): return TP;
  case S3('b', 'o', 'o') | (u64)'l' << 24: return TB;
  case S3('v', 'o', 'i') | (u64)'d' << 24: return TV;
  case S3('f', '3', '2') | (u64)'x' << 24 | (u64)'8' << 32: return TV8;
  case S3('u', '8', 'x') | (u64)'3' << 24 | (u64)'2' << 32: return TU8;
  case S3('i', '3', '2') | (u64)'x' << 24 | (u64)'8' << 32: return TI8;
  case S3('i', '3', '2'): return TI32;
  case S3('f', '3', '2') | (u64)'x' << 24 | (u64)'4' << 32: return TV4;
  case S3('i', '3', '2') | (u64)'x' << 24 | (u64)'4' << 32: return TI4;
  case S3('f', '6', '4') | (u64)'x' << 24 | (u64)'4' << 32: return TD4;
  }
  return -1;
}

INL u32 *flat(u32 *o, u32 base, u64 m) {
  u32 *r = o + 2 * (u32)_mm_popcnt_u64(m);
  while (m) {
    o[0] = base + (u32)_tzcnt_u64(m); m = _blsr_u64(m);
    o[2] = base + (u32)_tzcnt_u64(m); m = _blsr_u64(m);
    o[4] = base + (u32)_tzcnt_u64(m); m = _blsr_u64(m);
    o[6] = base + (u32)_tzcnt_u64(m); m = _blsr_u64(m);
    o += 8;
  }
  return r;
}

static u32 lex(u32 s, u32 e, u32 *tk) {
  const __m256i lo = _mm256_setr_epi8(0, 0, 1, 0, 0, 0, 0, 0, 1, 1, 0, 2, 0, 2, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 1, 0, 2, 0, 2, 0, 0);
  const __m256i hi = _mm256_setr_epi8(0, 0, 1, 0, 0, 2, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 2, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0);
  const __m256i sp = _mm256_set1_epi8(0x20), nib = _mm256_set1_epi8(0x0F), z = _mm256_setzero_si256();
  u32 *os = tk, *oe = tk + 1, i = s;
  u64 cw = 0, cq = 0;
  for (; i < e; i += 64) {
    __m256i a = _mm256_loadu_si256((const __m256i *)(src + i)), b = _mm256_loadu_si256((const __m256i *)(src + i + 32));
    u64 ws = (u32)_mm256_movemask_epi8(_mm256_cmpeq_epi8(_mm256_min_epu8(a, sp), a)) |
             (u64)(u32)_mm256_movemask_epi8(_mm256_cmpeq_epi8(_mm256_min_epu8(b, sp), b)) << 32;
    __m256i pa = _mm256_and_si256(_mm256_shuffle_epi8(lo, a), _mm256_shuffle_epi8(hi, _mm256_and_si256(_mm256_srli_epi16(a, 4), nib)));
    __m256i pb = _mm256_and_si256(_mm256_shuffle_epi8(lo, b), _mm256_shuffle_epi8(hi, _mm256_and_si256(_mm256_srli_epi16(b, 4), nib)));
    u64 pu = ~((u32)_mm256_movemask_epi8(_mm256_cmpeq_epi8(pa, z)) | (u64)(u32)_mm256_movemask_epi8(_mm256_cmpeq_epi8(pb, z)) << 32);
    if (e - i < 64) {
      u64 m = (1ull << (e - i)) - 1;
      pu &= m;
      ws |= ~m;
    }
    u64 wd = ~(ws | pu), wp = (wd << 1) | cw;
    u64 st = (wd & ~wp) | pu, en = (~wd & wp) | (pu << 1) | cq;
    cw = wd >> 63;
    cq = pu >> 63;
    os = flat(os, i, st);
    oe = flat(oe, i, en);
  }
  if (cw | cq) { *oe = i; oe += 2; }
  u32 n = (u32)(os - tk) / 2;
  ASSERT(oe == os + 1, "lex");
  for (u32 k = 0; k < 16; k++) tk[2 * n + k] = e;
  return n;
}

#define TKS (tp[0])
#define TKE (tp[1])
INL int tok_is(char c) { return TKE - TKS == 1 && src[TKS] == (u8)c; }
static void expect(char c) {
  if (UNLIKELY(!tok_is(c))) { char e[2] = {c, 0}; fail("syntax", TKS, TKE, e); }
  tp += 2;
}
static u64 tok_uint(const char *what) {
  u64 v;
  if (TKE == TKS || !pint(src + TKS, TKE - TKS, &v) || src[TKS] == '-') fail("bad_literal", TKS, TKE, what);
  tp += 2;
  return v;
}

static Soa *soa_find(const u8 *p, u32 n) {
  if (!g.nsoas) return 0;
  K16 k = keyn(p, n);
  u32 h = (u32)hk(k.a, k.b) & g.soa_mask;
  while (g.soa_ht[h]) {
    Soa *S = &g.soas[g.soa_ht[h] - 1];
    if (S->nn == n && !memcmp(src + S->ns, p, n)) return S;
    h = (h + 1) & g.soa_mask;
  }
  return 0;
}
static Soa *soa_need(u32 s, u32 n) {
  Soa *S = n ? soa_find(src + s, n) : 0;
  if (!S) fail("undef_soa", s, s + n, "declared soa");
  return S;
}

static void parse_soa(u32 s, u32 e) {
  w->toks = TA(u32, 2 * (u64)(e - s) + 160);
  w->ntok = lex(s, e, w->toks);
  tp = w->toks + 2;
  u32 ns = TKS, nn = TKE - TKS;
  if (!idok(src + ns, nn)) fail("syntax", ns, ns + nn, "soa name");
  if (soa_find(src + ns, nn)) fail("redefined_soa", ns, ns + nn, "unique soa name");
  tp += 2;
  Soa *S = &g.soas[g.nsoas];
  memset(S, 0, sizeof *S);
  S->ns = ns;
  S->nn = nn;
  expect('[');
  u64 cap = tok_uint("soa capacity 1..2^30");
  if (!cap || cap > (1u << 30)) fail("bad_literal", ns, TKS, "soa capacity 1..2^30");
  S->cap = (u32)cap;
  expect(']');
  expect('{');
  for (;;) {
    u32 fs = TKS, fe = TKE;
    if (fe - fs < 2 || src[fe - 1] != ':' || !idok(src + fs, fe - fs - 1)) fail("syntax", fs, fe, "field:");
    u32 fl = fe - fs - 1;
    for (u32 i = 0; i < S->nf; i++)
      if (S->fn[i] == fl && !memcmp(src + S->fs[i], src + fs, fl)) fail("redefined_field", fs, fs + fl, "unique field");
    if (S->nf == MAXP) fail("too_many_fields", fs, fe, "<=16 fields");
    tp += 2;
    u32 t0 = TKS, t1 = TKE;
    int cm = t1 > t0 && src[t1 - 1] == ',';
    int t = ptype(src + t0, t1 - t0 - (u32)cm);
    if (t != TI && t != TF && t != TF32) fail("bad_field_type", t0, t1, "i64|f64|f32");
    tp += 2;
    u64 bytes = ((u64)S->cap * (t == TF32 ? 4 : 8) + 63) & ~63ull;
    if (S->size + bytes > 0x7FFFFFFF) fail("soa_too_big", ns, t1, "soa size < 2 GiB");
    S->fs[S->nf] = fs;
    S->fn[S->nf] = fl;
    S->ft[S->nf] = (u8)t;
    S->foff[S->nf] = S->size;
    S->fbytes[S->nf++] = bytes;
    S->size += bytes;
    if (!cm) break;
  }
  expect('}');
  if (TKE != TKS) fail("syntax", TKS, TKE, "fn|soa at line start");
  K16 k = keyn(src + ns, nn);
  u32 h = (u32)hk(k.a, k.b) & g.soa_mask;
  while (g.soa_ht[h]) h = (h + 1) & g.soa_mask;
  g.soa_ht[h] = ++g.nsoas;
}

typedef struct { u32 id, s, e; u8 type, comma; } Opnd;

static u32 val_new(u8 t, u8 fl, u64 bits, u32 ns) {
  if (UNLIKELY(w->nvals == w->cvals)) {
    u32 c = w->cvals;
    w->vals = grow_(w->vals, &w->cvals, sizeof(Val));
    w->vns = grow_(w->vns, &c, 4);
  }
  u32 id = w->nvals++;
  w->vals[id] = (Val){.bits = bits, .def = NONE, .type = t, .fl = fl, .reg = -1, .hreg = 0xFF, .hpos = NONE};
  w->vns[id] = ns;
  return id;
}
INL Slot *nslot(K16 k, const u8 *p, u32 n) {
  u32 m = w->hmask, h = hc(k) & m, gen = w->gen;
  for (;;) {
    Slot *q = &w->ht[h];
    if (q->gen != gen) return q;
    if (q->a == k.a && q->b == k.b && q->n == n && (n <= 16 || !memcmp(src + q->s, p, n))) return q;
    h = (h + 1) & m;
  }
}
static void hpop_to(u8 *end) {
  if (end <= w->hpop) return;
  u8 *e = (u8 *)(((u64)end + 4095) & ~4095ull);
  sc(SYS_madvise, (long)w->hpop, (long)(e - w->hpop), 23, 0, 0, 0);
  w->hpop = e;
}
static __attribute__((noinline)) void ht_grow(void) {
  u32 on = w->hmask + 1, nn = on * 4, gen = w->gen;
  Slot *old = w->ht, *nt;
  u8 *after = (u8 *)(old + on);
  if ((u8 *)old >= w->hrg.p && after + (u64)nn * sizeof(Slot) <= w->hrg.end) { nt = (Slot *)after; hpop_to((u8 *)(nt + nn)); }
  else nt = tz((u64)nn * sizeof(Slot));
  w->ht = nt;
  w->hmask = nn - 1;
  for (u32 i = 0; i < on; i++)
    if (old[i].gen == gen) {
      u32 h = hc((K16){old[i].a, old[i].b}) & (nn - 1);
      while (nt[h].gen == gen) h = (h + 1) & (nn - 1);
      nt[h] = old[i];
    }
}
INL void slot_put(Slot *q, K16 k, u32 id, u32 s, u32 n) {
  *q = (Slot){k.a, k.b, id, w->gen, s, n};
  if (UNLIKELY(++w->hcount * 2 > w->hmask)) ht_grow();
}
static __attribute__((noreturn, noinline)) void redef_val_fail(u32 s, u32 e, const Slot *q) {
  char h[180];
  Bw b = {h, h + 170};
  bs(&b, "first defined on line ");
  bu(&b, line_of(q->s));
  bs(&b, " as ");
  u8 dt = q->id < w->nvals ? w->vals[q->id].type : TV;
  bs(&b, dt < NTYPES ? tname[dt] : "?");
  bs(&b, "; SSA values cannot be reassigned (use a fresh %name or a block param)");
  *b.p = 0;
  fail_ex("redefined_value", s, e, "unique SSA name", 0, h);
}
static u32 val_def(u32 s, u32 n, u8 t) {
  K16 k = keyn(src + s, n);
  Slot *q = nslot(k, src + s, n);
  if (UNLIKELY(q->gen == w->gen)) redef_val_fail(s, s + n, q);
  u32 id = val_new(t, 0, 0, s);
  slot_put(q, k, id, s, n);
  return id;
}
static u32 blk_new(u32 ns, u32 nn) {
  Blk *b = PUSH(w->blks, w->nblks, w->cblks);
  memset(b, 0, sizeof *b);
  b->ns = ns;
  b->nn = (u16)nn;
  b->hedge = NONE;
  b->cfor = NONE;
  return w->nblks - 1;
}
static u32 blk_get(u32 s, u32 n) {
  K16 k = keyn(src + s, n);
  Slot *q = nslot(k, src + s, n);
  if (q->gen == w->gen) return q->id;
  if (UNLIKELY(!idok(src + s, n) || n > 65535)) {
    const char *h = (n && (src[s] == '$' || src[s] == '%'))
      ? "expected a block label (names use [A-Za-z_][A-Za-z0-9_]*); for conditional br use 'br %cond, then_blk, else_blk'"
      : "block labels must match [A-Za-z_][A-Za-z0-9_]* (e.g. 'entry:' or 'loop(%i: i64):')";
    fail_ex("syntax", s, s + n, "block label", 0, h);
  }
  u32 id = blk_new(s, n);
  slot_put(q, k, id, s, n);
  return id;
}

static u32 anon_blk(void) {
  u32 b = blk_new(0, 0);
  w->blks[b].defined = 1;
  return b;
}

static Cst *cst_find(const u8 *p, u32 n);
static __attribute__((noreturn, noinline)) void lit_syntax_fail(u32 s, u32 e) {
  u32 n = e - s;
  u64 tmp = 0;
  char h[240];
  Bw b = {h, h + 230};
  u32 col = s;
  while (col < e && src[col] != ':') col++;
  if (n && pint(src + s, n, &tmp)) {
    bs(&b, "integer literals require a :type suffix, e.g. ");
    bsn(&b, src + s, n > 24 ? 24 : n);
    bs(&b, ":i64 or ");
    bsn(&b, src + s, n > 24 ? 24 : n);
    bs(&b, ":i32 (no space before ':')");
  } else if (n && pfloat(src + s, n, 0, &tmp)) {
    bs(&b, "float literals require a :type suffix, e.g. ");
    bsn(&b, src + s, n > 24 ? 24 : n);
    bs(&b, ":f64 or ");
    bsn(&b, src + s, n > 24 ? 24 : n);
    bs(&b, ":f32");
  } else if (eq_lit(src + s, n, "true") || eq_lit(src + s, n, "false")) {
    bs(&b, "bool literals are 1:bool and 0:bool (not true/false)");
  } else if (eq_lit(src + s, n, "null") || eq_lit(src + s, n, "nil")) {
    bs(&b, "null pointer literal is 0:ptr");
  } else if (n && src[s] == ':') {
    bs(&b, "attach :type directly to literal with no space, e.g. 1:i64");
  } else if (col < e) {
    const char *th = unknown_type_hint_str(src + col + 1, e - col - 1);
    if (th) bs(&b, th);
    else bs(&b, "use valid literal:type (e.g. 0:i64, 0:i32, 0.0:f64, 0.0:f32, 0:ptr, 0:bool)");
  } else if (n && idok(src + s, n)) {
    if (cst_find(src + s, n)) {
      bs(&b, "const needs '$' prefix: $");
      bsn(&b, src + s, n > 32 ? 32 : n);
    } else if (w && w->ht && n < 48) {
      u8 pn[50];
      pn[0] = '%';
      memcpy(pn + 1, src + s, n);
      Slot *q = nslot(keyn(pn, n + 1), pn, n + 1);
      if (q->gen == w->gen) {
        bs(&b, "SSA values require '%' prefix: %");
        bsn(&b, src + s, n > 32 ? 32 : n);
      } else bs(&b, "operands must be %value, literal:type (e.g. 0:i64), or $CONST");
    } else bs(&b, "operands must be %value, literal:type (e.g. 0:i64), or $CONST");
  } else {
    bs(&b, "operands must be %value, literal:type (e.g. 0:i64), or $CONST");
  }
  *b.p = 0;
  fail_ex("syntax", s, e, "operand: %value or literal:type", 0, h);
}
static __attribute__((noreturn, noinline)) void bad_lit_fail(u32 s, u32 ve, u8 t) {
  const char *h = 0;
  for (u32 i = s; i < ve; i++) if (src[i] == ',') { h = "put a space after comma between operands: '1:i64, 2:i64'"; break; }
  if (!h) {
    if (t == TV8 || t == TU8 || t == TI8 || t == TV4 || t == TI4 || t == TD4) h = "no vector literals; broadcast a scalar with splat.<vec_type>";
    else if (t == TB) h = "bool literals are only 0:bool or 1:bool";
    else if (t == TI32) h = "i32 literal must be in -2147483648..4294967295 (no leading zeros; use 0x... for hex)";
    else if (ve - s >= 2 && src[s] == '0' && src[s + 1] >= '0' && src[s + 1] <= '9') h = "no leading zeros on decimal integers (use 0x... for hex)";
  }
  fail_ex("bad_literal", s, ve, "valid i64|i32(-2^31..2^32-1)|f64|f32|ptr|bool(0/1) literal; f32x8 via splat", 0, h);
}
static __attribute__((noinline)) u8 lit_parse(u32 s, u32 e, u64 *out) {
  u32 n = e - s, tl;
  if (n >= 5 && src[e - 4] == ':') tl = 3;
  else if (n >= 6 && src[e - 5] == ':') tl = 4;
  else if (n >= 7 && src[e - 6] == ':') tl = 5;
  else lit_syntax_fail(s, e);
  int t = ptype(src + e - tl, tl);
  if (t < 0) unknown_type_fail(e - tl, e);
  u32 ln = n - tl - 1;
  u64 bits = 0;
  int ok = 0;
  if (ln < 64) {
    if (t == TI || t == TP) ok = pint(src + s, ln, &bits);
    else if (t == TI32) { ok = pint(src + s, ln, &bits) && (src[s] == '-' ? (i64)bits >= -2147483648ll && (i64)bits <= 0 : bits <= 0xFFFFFFFFull); bits &= 0xFFFFFFFFull; }
    else if (t == TB) { ok = ln == 1 && (src[s] == '0' || src[s] == '1'); bits = src[s] == '1'; }
    else if (t == TF) ok = pfloat(src + s, ln, 0, &bits);
    else if (t == TF32) ok = pfloat(src + s, ln, 1, &bits);
  }
  if (!ok) bad_lit_fail(s, e - tl - 1, (u8)t);
  *out = bits;
  return (u8)t;
}
static Opnd literal(u32 s, u32 e, u8 cm) {
  u64 b;
  u8 t = lit_parse(s, e, &b);
  return (Opnd){val_new(t, VF_CONST, b, NONE), s, e, t, cm};
}
static Cst *cst_find(const u8 *p, u32 n) {
  if (!g.ncst) return 0;
  K16 k = keyn(p, n);
  for (u32 h = (u32)hk(k.a, k.b) & g.cst_mask;; h = (h + 1) & g.cst_mask) {
    u32 i = g.cst_ht[h];
    if (!i) return 0;
    Cst *c = &g.csts[i - 1];
    if (c->nn == n && !memcmp(src + c->ns, p, n)) return c;
  }
}
static __attribute__((noreturn, noinline)) void undef_const_fail(u32 s, u32 e) {
  u32 qs = s + (s < e && src[s] == '$'), qn = e > qs ? e - qs : 0;
  u32 best_sc[3] = {999, 999, 999}, best_i[3] = {0, 0, 0}, nb = 0;
  for (u32 i = 0; i < g.ncst; i++) {
    u32 sc = fuzzy_score(src + qs, qn, src + g.csts[i].ns, g.csts[i].nn);
    if (sc >= 999) continue;
    u32 pos = nb < 3 ? nb++ : 3;
    while (pos > 0 && (sc < best_sc[pos - 1] || (sc == best_sc[pos - 1] && g.csts[i].ns < g.csts[best_i[pos - 1]].ns))) {
      if (pos < 3) { best_sc[pos] = best_sc[pos - 1]; best_i[pos] = best_i[pos - 1]; }
      pos--;
    }
    if (pos < 3) { best_sc[pos] = sc; best_i[pos] = i; }
  }
  char h[220];
  Bw b = {h, h + 210};
  if (nb) {
    bs(&b, "did you mean: ");
    for (u32 k = 0; k < nb && (!k || best_sc[k] <= best_sc[0] + 6); k++) {
      if (k) bs(&b, ", ");
      bs(&b, "$");
      bsn(&b, src + g.csts[best_i[k]].ns, g.csts[best_i[k]].nn > 32 ? 32 : g.csts[best_i[k]].nn);
      bs(&b, ":");
      bs(&b, tname[g.csts[best_i[k]].t]);
    }
  }
  *b.p = 0;
  fail_ex("undef_const", s, e, "const declared with const NAME: TYPE = ...", 0, h[0] ? h : 0);
}
static Dat *dat_find(const u8 *p, u32 n) {
  if (!g.ndat) return 0;
  K16 k = keyn(p, n);
  for (u32 h = (u32)hk(k.a, k.b) & g.dat_mask;; h = (h + 1) & g.dat_mask) {
    u32 i = g.dat_ht[h];
    if (!i) return 0;
    Dat *d = &g.dats[i - 1];
    if (d->nn == n && !memcmp(src + d->ns, p, n)) return d;
  }
}
enum { DU8 = 200 };
static u32 dat_tsize(u32 t) { return t == DU8 ? 1 : t == TI || t == TF ? 8 : 4; }
static void cst_resolve(Cst *c);
static u32 dat_esize(u32 s, u32 e, u32 dt) {
  if (src[s] == '$') {
    Cst *d = cst_find(src + s + 1, e - s - 1);
    if (!d) undef_const_fail(s, e);
    cst_resolve(d);
    if (d->t != TI && d->t != TI32 && d->t != TF && d->t != TF32) fail_ex("type_mismatch", s, e, "data element i64|i32|f64|f32|u8", tname[d->t], 0);
    return dat_tsize(d->t);
  }
  if (e - s >= 4 && src[e - 3] == ':' && src[e - 2] == 'u' && src[e - 1] == '8') return 1;
  u32 q = e - s >= 5 && src[e - 4] == ':' ? e - 4 : e - s >= 4 && src[e - 3] == ':' ? e - 3 : 0;
  if (!q)
    for (u32 c = s; c < e; c++) if (src[c] == ':') q = c;
  if (q) {
    int t = ptype(src + q + 1, e - q - 1);
    if (t != TI && t != TI32 && t != TF && t != TF32) fail("type_mismatch", q + 1, e, "data element i64|i32|f64|f32|u8");
    return dat_tsize((u32)t);
  }
  return dat_tsize(dt);
}
static u32 dat_put(u32 s, u32 e, u32 dt, u8 *out, int strict) {
  u64 bits = 0;
  u32 t = dt, ve = e;
  if (src[s] == '$') {
    Cst *d = cst_find(src + s + 1, e - s - 1);
    memcpy(out, &d->bits, dat_tsize(d->t));
    return dat_tsize(d->t);
  }
  if (e - s >= 4 && src[e - 3] == ':' && src[e - 2] == 'u' && src[e - 1] == '8') { t = DU8; ve = e - 3; }
  else if (e - s >= 5 && src[e - 4] == ':') { t = (u32)ptype(src + e - 3, 3); ve = e - 4; }
  u32 ln = ve - s;
  int ok = 0;
  if (ln && ln < 64) {
    if (t == TI) ok = pint(src + s, ln, &bits);
    else if (t == TI32) { ok = pint(src + s, ln, &bits) && (src[s] == '-' ? (i64)bits >= -2147483648ll && (i64)bits <= 0 : bits <= 0xFFFFFFFFull); bits &= 0xFFFFFFFFull; }
    else if (t == TF) ok = pfloat(src + s, ln, 0, &bits);
    else if (t == TF32) ok = pfloat(src + s, ln, 1, &bits);
    else ok = src[s] != '-' && pint(src + s, ln, &bits) && bits <= 255;
  }
  if (!ok) {
    if (strict) fail("bad_literal", s, ve, "data element: literal of the table type (u8 0..255), LIT:TYPE or $CONST");
    return 0;
  }
  memcpy(out, &bits, dat_tsize(t));
  return dat_tsize(t);
}
static u32 dsl_fill(DSl *S, int strict) {
  u8 *o = S->out;
  for (u32 *q = S->t0; q < S->t1; q += 2) {
    u32 es = q[0], ee = q[1] - (q + 2 < S->tend);
    u32 k = dat_put(es, ee, S->dt, o, strict);
    if (!k) return 1;
    o += k;
  }
  return 0;
}
static void data_help(void) {
  for (;;) {
    u32 k = __atomic_fetch_add(&g.dsl_next, 1, __ATOMIC_ACQ_REL);
    if (k >= g.ndsl) return;
    g.dsl[k].bad = dsl_fill(&g.dsl[k], 0);
    __atomic_add_fetch(&g.dsl_done, 1, __ATOMIC_RELEASE);
  }
}
static void dsl_push(u32 *t0, u32 *tend, u8 *out, u32 dt) {
  if (g.ndsl == g.dsl_cap) {
    u32 nc = g.dsl_cap ? 2 * g.dsl_cap : 64;
    DSl *n = ra(&w->meta, sizeof(DSl) * (u64)nc, 8);
    if (g.ndsl) memcpy(n, g.dsl, sizeof(DSl) * (u64)g.ndsl);
    g.dsl = n;
    g.dsl_cap = nc;
  }
  g.dsl[g.ndsl++] = (DSl){t0, tend, tend, out, dt, 0};
}
static u8 *map_anon(u64 n);
static void parse_data(u32 s, u32 e) {
  u64 tkn = 4 * (2 * (u64)(e - s) + 160);
  w->toks = (u32 *)map_anon(tkn);
  w->ntok = lex(s, e, w->toks);
  tp = w->toks + 2;
  u32 ns = TKS, ne = TKE;
  if (ne - ns < 2 || src[ne - 1] != ':' || !idok(src + ns, ne - ns - 1)) fail("syntax", ns, ne, "NAME:");
  if (dat_find(src + ns, ne - ns - 1) || soa_find(src + ns, ne - ns - 1)) fail("redefined_data", ns, ne - 1, "unique data name (not a soa name either)");
  Dat *d = &g.dats[g.ndat];
  memset(d, 0, sizeof *d);
  d->ns = ns;
  d->nn = ne - ns - 1;
  d->tk = w->toks;
  d->tkn = tkn;
  tp += 2;
  int t = TKE - TKS == 2 && src[TKS] == 'u' && src[TKS + 1] == '8' ? DU8 : ptype(src + TKS, TKE - TKS);
  if (t != TI && t != TI32 && t != TF && t != TF32 && t != DU8) fail("type_mismatch", TKS, TKE, "data type i64|i32|f64|f32|u8");
  d->t = (u8)t;
  tp += 2;
  if (!tok_is('[')) fail("syntax", TKS, TKE, "[");
  tp += 2;
  u32 *el = tp, first = g.ndsl, cnt = 0;
  u64 n = 0, *soff = 0;
  u32 nsl = 0;
  while (!tok_is(']')) {
    if (TKE <= TKS) fail("syntax", e, e, "]");
    u32 es = TKS, ee = TKE;
    if (!(cnt++ & 4095)) {
      dsl_push(tp, 0, 0, (u32)t);
      soff = soff ? soff : ra(&w->meta, 8 * ((u64)(e - s) / 8192 + 2), 8);
      soff[nsl++] = n;
    }
    tp += 2;
    if (TKE <= TKS) fail("syntax", e, e, "]");
    int last = tok_is(']');
    if (!last) {
      if (src[ee - 1] != ',') fail("syntax", es, ee, "ELEMENT, (comma between elements)");
      ee--;
    } else if (src[ee - 1] == ',') fail("syntax", es, ee, "no comma after the last element");
    if (ee == es) fail("syntax", es, ee + 1, "element");
    n += dat_esize(es, ee, (u32)t);
    if (n > (1ull << 30)) fail("limit_exceeded", es, ee, "data table <= 1 GiB");
  }
  u32 *tend = tp;
  tp += 2;
  if (TKE > TKS) fail("syntax", TKS, TKE, "end of data item after ]");
  d->n = n;
  d->p = (u8 *)map_anon(n + 64);
  for (u32 k = first; k < g.ndsl; k++) {
    g.dsl[k].t1 = k + 1 < g.ndsl ? g.dsl[k + 1].t0 : tend;
    g.dsl[k].tend = tend;
    g.dsl[k].out = d->p + soff[k - first];
  }
  (void)el;
  K16 k = keyn(src + ns, d->nn);
  u32 h = (u32)hk(k.a, k.b) & g.dat_mask;
  while (g.dat_ht[h]) h = (h + 1) & g.dat_mask;
  g.dat_ht[h] = ++g.ndat;
}
static void publish(u32 job);
static void data_fill_all(void) {
  if (!g.ndsl) return;
  g.dsl_next = 0;
  g.dsl_done = 0;
  if (g.nthreads > 1 && g.ndsl > 2) {
    publish(JOB_DATA);
    data_help();
    while (__atomic_load_n(&g.dsl_done, __ATOMIC_ACQUIRE) < g.ndsl) _mm_pause();
  } else data_help();
  for (u32 k = 0; k < g.ndsl; k++)
    if (g.dsl[k].bad) dsl_fill(&g.dsl[k], 1);
  for (u32 i = 0; i < g.ndat; i++) sc(SYS_munmap, (long)g.dats[i].tk, (long)g.dats[i].tkn, 0, 0, 0, 0);
  w->toks = 0;
}
static void parse_const(u32 s, u32 e) {
  w->toks = TA(u32, 2 * (u64)(e - s) + 160);
  w->ntok = lex(s, e, w->toks);
  tp = w->toks + 2;
  u32 ns = TKS, ne = TKE;
  if (ne - ns < 2 || src[ne - 1] != ':' || !idok(src + ns, ne - ns - 1)) fail("syntax", ns, ne, "NAME:");
  if (cst_find(src + ns, ne - ns - 1)) fail("redefined_const", ns, ne - 1, "unique const name");
  Cst *c = &g.csts[g.ncst];
  memset(c, 0, sizeof *c);
  c->ns = ns;
  c->nn = ne - ns - 1;
  tp += 2;
  int t = ptype(src + TKS, TKE - TKS);
  if (t != TI && t != TI32 && t != TF && t != TF32 && t != TB && t != TP) fail("type_mismatch", TKS, TKE, "const type i64|i32|f64|f32|bool|ptr");
  c->t = (u8)t;
  c->ts = TKS;
  c->te = TKE;
  tp += 2;
  if (!tok_is('=')) fail("syntax", TKS, TKE, "=");
  tp += 2;
  while (TKE > TKS) {
    if (c->nv == 3) fail("syntax", TKS, TKE, "end of const: OPERAND or OP.TYPE OPERAND, OPERAND");
    c->vs[c->nv] = TKS;
    c->ve[c->nv++] = TKE;
    tp += 2;
  }
  if (c->nv != 1 && c->nv != 3) fail("syntax", c->nv ? c->vs[0] : ne, c->nv ? c->ve[c->nv - 1] : ne, "OPERAND or OP.TYPE OPERAND, OPERAND");
  K16 k = keyn(src + ns, c->nn);
  u32 h = (u32)hk(k.a, k.b) & g.cst_mask;
  while (g.cst_ht[h]) h = (h + 1) & g.cst_mask;
  g.cst_ht[h] = ++g.ncst;
}
static void cst_resolve(Cst *c);
static u64 cst_opnd(u32 s, u32 e, u8 t) {
  u64 b;
  u8 ot;
  if (src[s] == '$') {
    Cst *d = cst_find(src + s + 1, e - s - 1);
    if (!d) undef_const_fail(s, e);
    cst_resolve(d);
    ot = d->t;
    b = d->bits;
  } else ot = lit_parse(s, e, &b);
  if (ot != t) need_fail(s, e, ot, t);
  return b;
}
static u32 cst_depth;
static void cst_resolve(Cst *c) {
  if (c->st == 2) return;
  if (c->st == 1) fail("const_cycle", c->ns, c->ns + c->nn, "const value that does not depend on itself");
  if (++cst_depth > 4096) fail("limit_exceeded", c->ns, c->ns + c->nn, "const reference chain <= 4096 deep");
  c->st = 1;
  if (c->nv == 1) { c->bits = cst_opnd(c->vs[0], c->ve[0], c->t); c->st = 2; cst_depth--; return; }
  u32 os = c->vs[0], oe = c->ve[0], d = os;
  while (d < oe && src[d] != '.') d++;
  static const char *const on[] = {"add", "sub", "mul", "shl", "div"};
  int op = -1;
  for (int k = 0; k < 5; k++) if (slen(on[k]) == d - os && !memcmp(src + os, on[k], d - os)) op = k;
  int ot = d < oe ? ptype(src + d + 1, oe - d - 1) : -1;
  int isint = ot == TI || ot == TI32, isflt = ot == TF || ot == TF32;
  if (op < 0 || !(isint || isflt) || (op == 3 && !isint) || (op == 4 && !isflt)) fail("bad_op_type", os, oe, "const op: add|sub|mul|shl.(i64|i32) or add|sub|mul|div.(f64|f32)");
  if (ot != c->t) fail_ex("type_mismatch", os, oe, tname[c->t], tname[ot], "const op type suffix must match the declared const type");
  if (c->ve[1] <= c->vs[1] || src[c->ve[1] - 1] != ',') fail("syntax", c->vs[1], c->ve[1], ",");
  u64 a = cst_opnd(c->vs[1], c->ve[1] - 1, (u8)ot), b = cst_opnd(c->vs[2], c->ve[2], (u8)ot);
  if (isint) {
    i64 x = ot == TI32 ? (i64)(i32)(u32)a : (i64)a, y = ot == TI32 ? (i64)(i32)(u32)b : (i64)b, r = 0;
    int ov = 0;
    if (op == 0) ov = __builtin_add_overflow(x, y, &r);
    else if (op == 1) ov = __builtin_sub_overflow(x, y, &r);
    else if (op == 2) ov = __builtin_mul_overflow(x, y, &r);
    else {
      ov = y < 0 || y >= (ot == TI32 ? 32 : 64);
      if (!ov) { r = (i64)((u64)x << y); ov = (r >> y) != x; }
    }
    if (ot == TI32 && !ov) ov = r != (i64)(i32)r;
    if (ov) fail("const_overflow", c->ns, c->ns + c->nn, ot == TI32 ? "result in -2^31..2^31-1 (no wrap)" : "result in -2^63..2^63-1 (no wrap)");
    c->bits = ot == TI32 ? (u64)(u32)r : (u64)r;
  } else if (ot == TF) {
    double x, y, r;
    memcpy(&x, &a, 8);
    memcpy(&y, &b, 8);
    r = op == 0 ? x + y : op == 1 ? x - y : op == 2 ? x * y : x / y;
    if (r - r != 0 && x - x == 0 && y - y == 0) fail("const_overflow", c->ns, c->ns + c->nn, "finite f64 result");
    memcpy(&c->bits, &r, 8);
  } else {
    float x, y, r;
    u32 xa = (u32)a, yb = (u32)b, rb;
    memcpy(&x, &xa, 4);
    memcpy(&y, &yb, 4);
    r = op == 0 ? x + y : op == 1 ? x - y : op == 2 ? x * y : x / y;
    if (r - r != 0 && x - x == 0 && y - y == 0) fail("const_overflow", c->ns, c->ns + c->nn, "finite f32 result");
    memcpy(&rb, &r, 4);
    c->bits = rb;
  }
  c->st = 2;
  cst_depth--;
}
static __attribute__((noreturn, noinline)) void undef_val_fail(u32 s, u32 e) {
  u32 n = e - s;
  char h[280];
  Bw b = {h, h + 270};
  if (n >= 2 && src[e - 1] == ':') {
    bs(&b, "do not annotate ': type' on uses/args; write '");
    bsn(&b, src + s, n - 1 > 32 ? 32 : n - 1);
    bs(&b, "' (types go only on defs and params)");
    *b.p = 0;
    fail_ex("undef_value", s, e, "%value defined earlier in this fn", 0, h);
  }
  if (n >= 2 && cst_find(src + s + 1, n - 1)) {
    bs(&b, "use '$");
    bsn(&b, src + s + 1, n - 1 > 32 ? 32 : n - 1);
    bs(&b, "' for const (not '%");
    bsn(&b, src + s + 1, n - 1 > 32 ? 32 : n - 1);
    bs(&b, "')");
    *b.p = 0;
    fail_ex("undef_value", s, e, "%value defined earlier in this fn", 0, h);
  }
  u32 fwd = NONE;
  if (n >= 2 && w->item_e > e) {
    for (u32 p = e; p + n < w->item_e; p++) {
      if (src[p] == '%' && (p == e || src[p - 1] <= 0x20 || src[p - 1] == '(') && !memcmp(src + p, src + s, n) && src[p + n] == ':') {
        fwd = p;
        break;
      }
    }
  }
  if (fwd != NONE) {
    bsn(&b, src + s, n > 32 ? 32 : n);
    bs(&b, " is defined later on line ");
    bu(&b, line_of(fwd));
    bs(&b, "; define before use or pass as a block param");
    *b.p = 0;
    fail_ex("undef_value", s, e, "%value defined earlier in this fn", 0, h);
  }
  const Slot *best_q[3] = {0, 0, 0}, *scope_q[4] = {0, 0, 0, 0};
  u32 best_sc[3] = {999, 999, 999}, nb = 0, ndef = 0, ns_keep = 0;
  if (w->ht) {
    u32 gen = w->gen, m = w->hmask;
    for (u32 i = 0; i <= m; i++) {
      const Slot *q = &w->ht[i];
      if (q->gen != gen || q->n < 2 || src[q->s] != '%') continue;
      ndef++;
      u32 sp = ns_keep < 4 ? ns_keep++ : 4;
      while (sp > 0 && q->s < scope_q[sp - 1]->s) { if (sp < 4) scope_q[sp] = scope_q[sp - 1]; sp--; }
      if (sp < 4) scope_q[sp] = q;
      u32 sc = n >= 2 ? fuzzy_score(src + s + 1, n - 1, src + q->s + 1, q->n - 1) : 999;
      if (sc >= 999) continue;
      u32 pos = nb < 3 ? nb++ : 3;
      while (pos > 0 && (sc < best_sc[pos - 1] || (sc == best_sc[pos - 1] && q->s < best_q[pos - 1]->s))) {
        if (pos < 3) { best_sc[pos] = best_sc[pos - 1]; best_q[pos] = best_q[pos - 1]; }
        pos--;
      }
      if (pos < 3) { best_sc[pos] = sc; best_q[pos] = q; }
    }
  }
  if (nb) {
    bs(&b, "did you mean: ");
    for (u32 k = 0; k < nb && (!k || best_sc[k] <= best_sc[0] + 6); k++) {
      if (k) bs(&b, ", ");
      const Slot *q = best_q[k];
      bsn(&b, src + q->s, q->n > 32 ? 32 : q->n);
      bs(&b, ":");
      bs(&b, q->id < w->nvals ? tname[w->vals[q->id].type] : "?");
    }
  } else if (ndef && ndef <= 4) {
    bs(&b, "in scope: ");
    for (u32 k = 0; k < ns_keep; k++) {
      if (k) bs(&b, ", ");
      const Slot *q = scope_q[k];
      bsn(&b, src + q->s, q->n > 32 ? 32 : q->n);
      bs(&b, ":");
      bs(&b, q->id < w->nvals ? tname[w->vals[q->id].type] : "?");
    }
  } else if (!ndef) {
    bs(&b, "no %values defined yet in this fn");
  }
  *b.p = 0;
  fail_ex("undef_value", s, e, "%value defined earlier in this fn", 0, h[0] ? h : 0);
}
static __attribute__((noreturn, noinline)) void comma_fail(u32 pos) {
  fail_ex("syntax", pos, pos, ",", 0, "attach ',' directly to the operand with a space after: 'a, b'");
}
static __attribute__((noreturn, noinline)) void nocomma_fail(u32 pos) {
  fail_ex("syntax", pos, pos + 1, "end of operands", 0, "no trailing comma after the last operand");
}
INL Opnd operand(void) {
  u32 s = TKS, e = TKE;
  tp += 2;
  u8 cm = 0;
  if (UNLIKELY(e == s)) fail("syntax", s, s, "operand: %value or literal:type");
  if (src[e - 1] == ',') { cm = 1; e--; }
  u32 n = e - s;
  if (UNLIKELY(src[s] == '$')) {
    Cst *c = cst_find(src + s + 1, n - 1);
    if (!c) undef_const_fail(s, e);
    return (Opnd){val_new(c->t, VF_CONST, c->bits, NONE), s, e, c->t, cm};
  }
  if (src[s] != '%') {
    if (LIKELY(n >= 5 && n <= 22 && ld32(src + e - 4) == 0x3436693Au)) {
      const u8 *p = src + s, *pe = src + e - 4;
      int neg = *p == '-';
      p += neg;
      if (p < pe && !(*p == '0' && pe - p > 1)) {
        u64 v = 0;
        for (; p < pe; p++) {
          u8 d = (u8)(*p - '0');
          if (UNLIKELY(d > 9)) break;
          v = v * 10 + d;
        }
        if (LIKELY(p == pe)) return (Opnd){val_new(TI, VF_CONST, neg ? (u64)0 - v : v, NONE), s, e, TI, cm};
      }
    }
    return literal(s, e, cm);
  }
  Slot *q = nslot(keyn(src + s, n), src + s, n);
  if (UNLIKELY(q->gen != w->gen)) undef_val_fail(s, e);
  Val *v = &w->vals[q->id];
  v->nuse++;
  return (Opnd){q->id, s, e, v->type, cm};
}
INL void need(Opnd o, u8 t) { if (UNLIKELY(o.type != t)) need_fail(o.s, o.e, o.type, t); }
INL void comma(Opnd o) { if (UNLIKELY(!o.comma)) comma_fail(o.e); }
INL void nocomma(Opnd o) { if (UNLIKELY(o.comma)) nocomma_fail(o.e); }
INL Ins mk(u8 op, u8 t) { return (Ins){.op = op, .t = t, .dst = NONE, .a = NONE, .b = NONE, .c = NONE, .aux = NONE, .aux2 = NONE, .scale = 1}; }
INL void ins_push(Ins x) { *PUSH(w->ins, w->nins, w->cins) = x; }
INL Ins *ins_slot(void) {
  if (UNLIKELY(w->nins == w->cins)) w->ins = grow_(w->ins, &w->cins, sizeof(Ins));
  Ins *x = &w->ins[w->nins];
  *x = (Ins){.dst = NONE, .a = NONE, .b = NONE, .c = NONE, .aux = NONE, .aux2 = NONE, .scale = 1};
  return x;
}
INL void xpush(u32 id) { *PUSH(w->xargs, w->nxargs, w->cxargs) = id; }
static u64 fn_hash(const u8 *p, u32 n) {
  K16 k = keyn(p, n);
  return hk(k.a ^ n, k.b);
}

static u32 parse_params(int fn_style, u32 *ids, u8 *pt) {
  u32 np = 0, ni = 0, nv = 0;
  if (tok_is(')')) { tp += 2; return 0; }
  for (;;) {
    u32 s = TKS, e = TKE;
    if (UNLIKELY(e - s < 3 || src[s] != '%' || src[e - 1] != ':')) fail_ex("syntax", s, e, "%param:", 0, "param syntax: '(%a: i64, %b: ptr)' (attach ':' to %name, ',' to type)");
    tp += 2;
    u32 t0 = TKS, t1 = TKE;
    int cm = t1 > t0 && src[t1 - 1] == ',';
    int t = ptype(src + t0, t1 - t0 - (u32)cm);
    if (UNLIKELY(t < 0)) unknown_type_fail(t0, t1 - (u32)cm);
    if (UNLIKELY(t == TV)) fail("type_mismatch", s, t1, "non-void param");
    tp += 2;
    u8 vfl = 0;
    if (!cm && TKE > TKS && src[TKS] == '@') {
      u32 hs = TKS, he = TKE;
      cm = src[he - 1] == ',';
      if (he - hs - (u32)cm != 7 || memcmp(src + hs, "@reduce", 7) || fn_style) fail("syntax", hs, he, "@reduce on a block param");
      vfl = VF_REDUCE;
      w->has_hint = 1;
      tp += 2;
    }
    if (np == MAXP) fail("too_many_params", s, t1, "<=16 params");
    if (fn_style && w->kernel != 1 && w->kernel != 3 && (isvec((u8)t) ? ++nv > 8 : ++ni > 6)) fail("too_many_params", s, t1, "<=6 int/ptr and <=8 float/vector params");
    u32 id = val_def(s, e - s - 1, (u8)t);
    w->vals[id].fl |= vfl;
    ids[np] = id;
    if (pt) pt[np] = (u8)t;
    np++;
    if (!cm) break;
  }
  expect(')');
  return np;
}

static u32 parse_edge(int *cm_out) {
  u32 s = TKS, e = TKE;
  tp += 2;
  if (UNLIKELY(e == s)) fail("syntax", s, s, "block label");
  int cm = src[e - 1] == ',';
  e -= (u32)cm;
  Edge E = {.blk = blk_get(s, e - s), .xa = w->nxargs, .s = s};
  if (!cm && tok_is('(')) {
    tp += 2;
    if (!tok_is(')')) for (;;) {
      Opnd o = operand();
      if (E.na == MAXP) fail("too_many_args", o.s, o.e, "<=16 args");
      xpush(o.id);
      E.na++;
      if (!o.comma) break;
    }
    expect(')');
    if (tok_is(',')) { tp += 2; cm = 1; }
  }
  E.e = tp[-1];
  *PUSH(w->edges, w->nedges, w->cedges) = E;
  *cm_out = cm;
  return w->nedges - 1;
}

static void parse_br(int prob) {
  u8 pr = 128;
  if (prob) {
    expect('(');
    u64 bits;
    if (TKE == TKS || !pfloat(src + TKS, TKE - TKS, 0, &bits)) fail("bad_literal", TKS, TKE, "probability 0.0..1.0");
    double d;
    __builtin_memcpy(&d, &bits, 8);
    if (!(d >= 0.0 && d <= 1.0)) fail("bad_literal", TKS, TKE, "probability 0.0..1.0");
    pr = (u8)(d * 255.0);
    tp += 2;
    expect(')');
  }
  u8 c0 = src[TKS];
  int cm;
  if (!prob && c0 != '%' && (u8)(c0 - '0') >= 10) {
    Ins x = mk(O_BR, TV);
    x.aux = parse_edge(&cm);
    if (cm) fail_ex("syntax", tp[-1], tp[-1], "end of br", 0, "unconditional 'br target(args)' takes 1 target; conditional 'br %cond, then_blk(args), else_blk(args)' starts with bool %val or 0:bool/1:bool");
    ins_push(x);
    return;
  }
  Opnd c = operand();
  need(c, TB);
  comma(c);
  Ins x = mk(O_BRC, TV);
  x.a = c.id;
  x.sub = pr;
  x.aux = parse_edge(&cm);
  if (!cm) fail_ex("syntax", tp[-1], tp[-1], ",", 0, "conditional br requires 2 targets: 'br %cond, true_blk(args), false_blk(args)'");
  x.aux2 = parse_edge(&cm);
  if (cm) fail_ex("syntax", tp[-1], tp[-1], "end of br", 0, "conditional br takes exactly 2 targets: 'br %cond, true_blk(args), false_blk(args)'");
  ins_push(x);
}

static u32 expand(const Tmpl *T, const u32 *args, u32 d, int top);
static const Tmpl *tmpl_find(u64 nh, const u8 *name, u32 nn) {
  u32 h = (u32)nh & g.tm_mask;
  while (g.tm_ht[h]) {
    const Tmpl *T = &g.tmpls[g.tm_ht[h] - 1];
    if (T->nh == nh && T->nn == nn && !memcmp(src + T->ns, name, nn)) return T;
    h = (h + 1) & g.tm_mask;
  }
  return 0;
}
static void suggest_fns_items(Bw *b, const u8 *q, u32 nq, int include_kernels) {
  u32 best_sc[3] = {999, 999, 999}, best_it[3] = {0, 0, 0}, nb = 0;
  for (u32 i = 0; i < g.nitems; i++) {
    u8 k = g.items[i].kind;
    if (k != 0 && !(include_kernels && k == 3)) continue;
    u32 nn, ns = item_name(i, &nn);
    u32 sc = fuzzy_score(q, nq, src + ns, nn);
    if (sc >= 999) continue;
    u32 pos = nb < 3 ? nb++ : 3;
    while (pos > 0 && (sc < best_sc[pos - 1] || (sc == best_sc[pos - 1] && ns < item_name(best_it[pos - 1], &nn)))) {
      if (pos < 3) { best_sc[pos] = best_sc[pos - 1]; best_it[pos] = best_it[pos - 1]; }
      pos--;
    }
    if (pos < 3) { best_sc[pos] = sc; best_it[pos] = i; }
  }
  if (!nb) return;
  bs(b, "did you mean: ");
  for (u32 k = 0; k < nb && (!k || best_sc[k] <= best_sc[0] + 6); k++) {
    if (k) bs(b, ", ");
    fmt_item_sig(b, best_it[k]);
  }
}
static __attribute__((noreturn, noinline)) void bad_fn_name_fail(u32 ns, u32 ne) {
  u32 nn = ne - ns;
  char h[320];
  Bw b = {h, h + 310};
  int has_dot = 0;
  for (u32 i = ns; i < ne; i++) if (src[i] == '.') { has_dot = 1; break; }
  if (nn && src[ns] == '%') {
    bs(&b, "for indirect calls through a ptr value use 'icall %ptr(args)'");
  } else if (has_dot) {
    bs(&b, "fn names use '_' not '.'; ");
    char *mark = b.p;
    suggest_fns_items(&b, src + ns, nn, 0);
    if (b.p == mark) bs(&b, "valid chars: [A-Za-z0-9_]");
  } else {
    bs(&b, "fn names must match [A-Za-z_][A-Za-z0-9_]*");
  }
  *b.p = 0;
  fail_ex("syntax", ns, ne, "fn name", 0, h);
}
static int parse_call(Ins *x, u8 ret, u32 s0, u32 *res) {
  u32 ns = TKS, nn = TKE - TKS;
  if (UNLIKELY(!idok(src + ns, nn))) bad_fn_name_fail(ns, TKE);
  tp += 2;
  expect('(');
  x->op = O_CALL;
  x->t = ret;
  w->eff |= E_CALL;
  u32 xa = w->nxargs;
  x->xa = xa;
  FCall fc = {.ns = ns, .nn = nn, .nh = fn_hash(src + ns, nn), .ret = ret, .s = s0};
  u32 ni = 0, nv = 0;
  if (!tok_is(')')) for (;;) {
    Opnd o = operand();
    if (isvec(o.type) ? ++nv > 8 : ++ni > 6) fail("too_many_args", o.s, o.e, "<=6 int/ptr and <=8 float/vector args");
    xpush(o.id);
    fc.sig |= (u64)o.type << (4 * fc.na++);
    if (!o.comma) break;
  }
  expect(')');
  fc.e = tp[-1];
  if (g.ntmpl) {
    const Tmpl *T = tmpl_find(fc.nh, src + ns, nn);
    if (T) {
      if (fc.na != T->np || fc.sig != T->sig || ret != T->ret) call_sig_fail(s0, fc.e, src + T->ns, T->nn, T->np, T->sig, T->ret, fc.na, fc.sig, ret, CK_CALL);
      u32 args[MAXP];
      for (u32 j = 0; j < fc.na; j++) {
        args[j] = w->xargs[xa + j];
        Val *v = &w->vals[args[j]];
        if (!(v->fl & VF_CONST)) v->nuse--;
      }
      w->nxargs = xa;
      w->eff |= T->eff;
      *res = expand(T, args, 0, 0);
      return 1;
    }
  }
  x = &w->ins[w->nins];
  x->nx = fc.na;
  x->aux = w->nfc;
  *PUSH(w->fcalls, w->nfc, w->cfc) = fc;
  return 0;
}

static void parse_icall(Ins *x, u8 ret) {
  Opnd f = operand();
  nocomma(f);
  need(f, TP);
  expect('(');
  x->op = O_ICALL;
  x->t = ret;
  w->eff |= E_SYS | E_ALLOC | E_WRITE | E_IND | E_CALL;
  u32 xa = w->nxargs, ni = 0, nv = 0, na = 0;
  if (!tok_is(')')) for (;;) {
    Opnd o = operand();
    if (isvec(o.type) ? ++nv > 8 : ++ni > 6) fail("too_many_args", o.s, o.e, "<=6 int/ptr and <=8 float/vector args");
    xpush(o.id);
    na++;
    if (!o.comma) break;
  }
  expect(')');
  x = &w->ins[w->nins];
  x->a = f.id;
  x->xa = xa;
  x->nx = (u8)na;
}
static u32 fcall_named(u32 ns, u32 nn, u8 kind) {
  if (UNLIKELY(!idok(src + ns, nn))) fail("syntax", ns, ns + nn, "fn name");
  FCall fc = {.ns = ns, .nn = nn, .nh = fn_hash(src + ns, nn), .ret = TV, .s = ns, .e = ns + nn, .kind = kind};
  if (kind == CK_SPAWN) { fc.na = 1; fc.sig = TP; }
  *PUSH(w->fcalls, w->nfc, w->cfc) = fc;
  return w->nfc - 1;
}
static const u8 nx_of[] = {0, 0, 1, 4, 2, 3, 8};
INL int hexd(u8 c) { return (u8)(c - '0') < 10 ? c - '0' : (u8)((c | 0x20) - 'a') < 6 ? (c | 0x20) - 'a' + 10 : -1; }
static u32 parse_str_lit(void) {
  u32 s = TKS;
  if (!tok_is('"')) fail("syntax", s, TKE, "\"string\"");
  u32 p = s + 1, end = w->item_e;
  while (p < end && src[p] != '"') {
    if (src[p] == '\n') fail("bad_literal", s, p, "string on one line");
    if (src[p] == '\\') {
      p++;
      u8 c = p < end ? src[p] : 0;
      if (c == 'x') {
        if (p + 2 >= end || hexd(src[p + 1]) < 0 || hexd(src[p + 2]) < 0) fail("bad_literal", p - 1, p + 3 < end ? p + 3 : end, "escape \\xHH");
        p += 2;
      } else if (c != 'n' && c != 't' && c != '0' && c != '\\' && c != '"') fail("bad_literal", p - 1, p + 1, "escape \\n \\t \\0 \\\\ \\\" \\xHH");
    }
    p++;
  }
  if (p >= end) fail("bad_literal", s, p, "closing \"");
  p++;
  while (tp[0] < p) tp += 2;
  *PUSH(w->fstrs, w->nfs, w->cfs) = (FStr){src + s + 1, p - s - 2, 0};
  return w->nfs - 1;
}

static int scmp(const char *a, const char *b) {
  while (*a && *a == *b) { a++; b++; }
  return (u8)*a - (u8)*b;
}
static u32 op_name(const OpE *o, char out[24]) {
  const char *nm = op_names[o - g.ops];
  u32 len = slen(nm);
  memcpy(out, nm, len + 1);
  return len;
}
static void fmt_cast_srcs(Bw *b, const OpE *o) {
  if (o->sub == K_ZEXT) bs(b, "bool|i32");
  else if (o->sub == K_SITOFP || o->sub == K_SITOFP32) bs(b, "i64|i32");
  else if (o->sub == K_FPTOSI) bs(b, "f64|f32");
  else if (o->sub == K_F32TOI32) bs(b, "f32|f64");
  else if (o->sub == K_BITF2I && o->rt == TI) bs(b, "f32|f64");
  else if (o->sub == K_BITI2F) bs(b, "i64|i32");
  else bs(b, tname[o->t]);
}
static void fmt_op_entry(Bw *b, const OpE *o, const char *nm) {
  bs(b, nm);
  if (o->kw == KW_CAST && o->t != o->rt) {
    bs(b, "(");
    fmt_cast_srcs(b, o);
    bs(b, ")");
  }
}
static u32 collect_op_family(const u8 *base, u32 bl, u16 idx[32]) {
  u32 nc = 0;
  char nma[24], nmb[24];
  for (u32 i = 0; i < 1024; i++) {
    if (!g.ops[i].kw) continue;
    u32 nl = op_name(&g.ops[i], nma);
    if ((nl == bl && !memcmp(nma, base, bl)) || (nl > bl && nma[bl] == '.' && !memcmp(nma, base, bl))) {
      if (nc < 32) idx[nc++] = (u16)i;
    }
  }
  for (u32 i = 1; i < nc; i++) {
    u16 cur = idx[i];
    op_name(&g.ops[cur], nma);
    u32 j = i;
    while (j > 0) {
      op_name(&g.ops[idx[j - 1]], nmb);
      if (scmp(nmb, nma) <= 0) break;
      idx[j] = idx[j - 1];
      j--;
    }
    idx[j] = cur;
  }
  return nc;
}
static void fmt_op_family(Bw *b, const u16 *idx, u32 nc) {
  char nm[24];
  for (u32 k = 0; k < nc; k++) {
    if (k) bs(b, ", ");
    op_name(&g.ops[idx[k]], nm);
    fmt_op_entry(b, &g.ops[idx[k]], nm);
  }
}
static const char *op_alias_hint(const u8 *base, u32 bl) {
  if (eq_lit(base, bl, "cmp") || eq_lit(base, bl, "icmp") || eq_lit(base, bl, "fcmp"))
    return "no cmp op; write eq/ne/lt/le/gt/ge.<type> (or ult/ule/ugt/uge.i64|i32 for unsigned)";
  if (eq_lit(base, bl, "sdiv") || eq_lit(base, bl, "idiv")) return "use div.<type> (signed) or udiv.<type> (unsigned)";
  if (eq_lit(base, bl, "srem") || eq_lit(base, bl, "mod")) return "use rem.<type> (signed) or urem.<type> (unsigned)";
  if (eq_lit(base, bl, "lshr")) return "use shr.<type> (logical right shift)";
  if (eq_lit(base, bl, "ashr")) return "use sar.<type> (arithmetic right shift)";
  if (eq_lit(base, bl, "neg") || eq_lit(base, bl, "fneg")) return "no neg op; use sub.<type> 0:<type>, %x";
  if (eq_lit(base, bl, "not")) return "no not op; use xor.bool %x, 1:bool or xor.i64 %x, -1:i64";
  if (eq_lit(base, bl, "mov") || eq_lit(base, bl, "copy")) return "no mov/copy op; use the SSA value directly (or add.i64 %x, 0:i64)";
  if (eq_lit(base, bl, "fadd") || eq_lit(base, bl, "fsub") || eq_lit(base, bl, "fmul") || eq_lit(base, bl, "fdiv"))
    return "use add/sub/mul/div.f64 or .f32";
  if (eq_lit(base, bl, "iadd") || eq_lit(base, bl, "isub") || eq_lit(base, bl, "imul"))
    return "use add/sub/mul.i64 or .i32";
  if (eq_lit(base, bl, "gep")) return "use elem_ptr.<type> %base, %idx_i64 (typed stride) or ptradd.ptr %base, %byte_offset_i64";
  if (eq_lit(base, bl, "smin") || eq_lit(base, bl, "smax"))
    return "use min/max.<type> (signed) or umin/umax.i64|i32 (unsigned)";
  if (eq_lit(base, bl, "sclamp") || eq_lit(base, bl, "fclamp"))
    return "use clamp.<type> (signed/float) or uclamp.i64|i32 (unsigned)";
  if (eq_lit(base, bl, "inc") || eq_lit(base, bl, "dec"))
    return "no inc/dec op; use add.<type> %x, 1:<type> or sub.<type> %x, 1:<type>";
  if (eq_lit(base, bl, "itofp") || eq_lit(base, bl, "uitofp")) return "use sitofp.f64 or sitofp.f32";
  if (eq_lit(base, bl, "fptoui")) return "use fptosi.i64 or fptosi.i32";
  if (eq_lit(base, bl, "br_if") || eq_lit(base, bl, "cbr") || eq_lit(base, bl, "cond_br"))
    return "no br_if; use 'br %cond, true_blk(args), false_blk(args)'";
  if (eq_lit(base, bl, "return")) return "use 'ret %val' (or 'ret' for void), not 'return'";
  if (eq_lit(base, bl, "jmp") || eq_lit(base, bl, "jump") || eq_lit(base, bl, "goto"))
    return "use 'br target' or 'br target(args)'";
  return 0;
}
static void op_fuzzy_hint(Bw *b, const u8 *qbase, u32 qbl, int suf_t) {
  char bnm[3][24], fnm[3][24];
  u32 bsc[3] = {999, 999, 999}, btpref[3] = {1, 1, 1}, nb = 0;
  char nm[24];
  for (u32 i = 0; i < 1024; i++) {
    if (!g.ops[i].kw) continue;
    u32 nl = op_name(&g.ops[i], nm);
    u32 bl = 0;
    while (bl < nl && nm[bl] != '.') bl++;
    u32 sc = fuzzy_score(qbase, qbl, (const u8 *)nm, bl);
    if (sc >= 999) continue;
    u32 tpref = (suf_t >= 0 && (g.ops[i].t == (u8)suf_t || g.ops[i].rt == (u8)suf_t)) ? 0u : 1u;
    int dup = -1;
    for (u32 k = 0; k < nb; k++)
      if (slen(bnm[k]) == bl && !memcmp(bnm[k], nm, bl)) { dup = (int)k; break; }
    if (dup >= 0) {
      if (tpref < btpref[dup] || (tpref == btpref[dup] && scmp(nm, fnm[dup]) < 0)) {
        btpref[dup] = tpref;
        memcpy(fnm[dup], nm, nl + 1);
      }
      continue;
    }
    u32 pos = nb < 3 ? nb++ : 3;
    while (pos > 0 && (sc < bsc[pos - 1] || (sc == bsc[pos - 1] && scmp(nm, fnm[pos - 1]) < 0))) {
      if (pos < 3) {
        bsc[pos] = bsc[pos - 1];
        btpref[pos] = btpref[pos - 1];
        memcpy(bnm[pos], bnm[pos - 1], 24);
        memcpy(fnm[pos], fnm[pos - 1], 24);
      }
      pos--;
    }
    if (pos < 3) {
      bsc[pos] = sc;
      btpref[pos] = tpref;
      memcpy(bnm[pos], nm, bl);
      bnm[pos][bl] = 0;
      memcpy(fnm[pos], nm, nl + 1);
    }
  }
  if (!nb) return;
  bs(b, "did you mean: ");
  for (u32 k = 0; k < nb && (!k || bsc[k] <= bsc[0] + 6); k++) {
    if (k) bs(b, ", ");
    bs(b, fnm[k]);
  }
}
static __attribute__((noreturn, noinline)) void op_err_t(u32 s, u32 e, int lhs_t) {
  u32 d = s;
  while (d < e && src[d] != '.') d++;
  char h[360];
  Bw b = {h, h + 350};
  OpE *found = op_find(keyn(src + s, e - s));
  if (found) {
    bsn(&b, src + s, e - s > 24 ? 24 : e - s);
    bs(&b, " is a statement/terminator (no '%dst: type ='); write it without assignment");
    *b.p = 0;
    fail_ex(d == e ? "syntax" : "bad_op_type", s, e, d == e ? "op.type" : "op defined for this type", 0, h);
  }
  u16 idx[32];
  if (d == e) {
    u32 nc = collect_op_family(src + s, e - s, idx);
    if (nc) {
      bs(&b, "missing .type suffix; valid: ");
      fmt_op_family(&b, idx, nc);
    } else {
      const char *ah = op_alias_hint(src + s, e - s);
      if (ah) bs(&b, ah);
      else op_fuzzy_hint(&b, src + s, e - s, lhs_t);
    }
    *b.p = 0;
    fail_ex("syntax", s, e, "op.type", 0, h[0] ? h : 0);
  }
  int suf_t = ptype(src + d + 1, e - d - 1);
  if (suf_t < 0) {
    u32 bl = d - s;
    if (eq_lit(src + s, bl, "cmp") || eq_lit(src + s, bl, "icmp") || eq_lit(src + s, bl, "fcmp")) {
      bs(&b, "no cmp.<pred>; write <pred>.<type>, e.g. ult.i64 %a, %b (ops: eq/ne/lt/le/gt/ge/ult/ule/ugt/uge)");
    } else {
      int has_dot2 = 0;
      for (u32 i = d + 1; i < e; i++) if (src[i] == '.') { has_dot2 = 1; break; }
      u32 nc = collect_op_family(src + s, bl, idx);
      if (has_dot2) {
        bs(&b, "ops take one .<type> suffix (casts name only result type)");
        if (nc) { bs(&b, "; valid: "); fmt_op_family(&b, idx, nc); }
      } else {
        const char *th = unknown_type_hint_str(src + d + 1, e - d - 1);
        if (th) bs(&b, th);
        if (nc) {
          if (th) bs(&b, "; ");
          bs(&b, "valid: ");
          fmt_op_family(&b, idx, nc);
        }
      }
    }
    *b.p = 0;
    fail_ex("unknown_type", d + 1, e, "i64|i32|f64|f32|f32x4|i32x4|f32x8|f64x4|u8x32|i32x8|ptr|bool|void", 0, h[0] ? h : 0);
  }
  u32 bl = d - s, nc = collect_op_family(src + s, bl, idx);
  if (nc) {
    bs(&b, "valid: ");
    fmt_op_family(&b, idx, nc);
    if ((eq_lit(src + s, bl, "umin") || eq_lit(src + s, bl, "umax")) && (suf_t == TF || suf_t == TF32)) {
      bs(&b, "; floats use min/max.");
      bs(&b, tname[suf_t]);
    } else if (eq_lit(src + s, bl, "uclamp") && (suf_t == TF || suf_t == TF32)) {
      bs(&b, "; floats use clamp.");
      bs(&b, tname[suf_t]);
    } else if ((eq_lit(src + s, bl, "loadu") || eq_lit(src + s, bl, "storeu")) && is_lit_type((u8)suf_t)) {
      bs(&b, "; scalars use ");
      bs(&b, eq_lit(src + s, bl, "loadu") ? "load." : "store.");
      bs(&b, tname[suf_t]);
    } else if ((eq_lit(src + s, bl, "ult") || eq_lit(src + s, bl, "ule") || eq_lit(src + s, bl, "ugt") || eq_lit(src + s, bl, "uge")) && (suf_t == TF || suf_t == TF32)) {
      bs(&b, "; floats use lt/le/gt/ge.");
      bs(&b, tname[suf_t]);
    } else if ((eq_lit(src + s, bl, "load8") || eq_lit(src + s, bl, "load16") || eq_lit(src + s, bl, "load32")) && suf_t == TI32) {
      bs(&b, "; returns zero-extended i64 (use trunc.i32 if i32 needed)");
    }
  } else {
    const char *ah = op_alias_hint(src + s, bl);
    if (ah) bs(&b, ah);
    else op_fuzzy_hint(&b, src + s, bl, suf_t);
  }
  *b.p = 0;
  fail_ex("bad_op_type", s, e, "op defined for this type", 0, h[0] ? h : 0);
}
static __attribute__((noreturn, noinline)) void cast_need_fail(const OpE *o, Opnd a) {
  char h[260], nm[24];
  Bw b = {h, h + 250};
  op_name(o, nm);
  if (a.type == o->rt) {
    bs(&b, "operand is already ");
    bs(&b, tname[a.type]);
    bs(&b, "; no ");
    bs(&b, nm);
    bs(&b, " needed");
  } else {
    bs(&b, nm);
    bs(&b, " accepts ");
    fmt_cast_srcs(&b, o);
    const char *ch = cast_hint(a.type, o->rt);
    if (ch) { bs(&b, "; to convert "); bs(&b, tname[a.type]); bs(&b, " -> "); bs(&b, tname[o->rt]); bs(&b, " use "); bs(&b, ch); }
  }
  *b.p = 0;
  fail_ex("type_mismatch", a.s, a.e, tname[o->t], tname[a.type], h);
}
static __attribute__((noreturn, noinline)) void lhs_type_fail(u32 s, u32 t1, u8 lhs_t, u8 op_rt) {
  char h[260];
  Bw b = {h, h + 250};
  bs(&b, "LHS declared ");
  bs(&b, tname[lhs_t]);
  bs(&b, " but op returns ");
  bs(&b, tname[op_rt]);
  bs(&b, "; declare ': ");
  bs(&b, tname[op_rt]);
  bs(&b, "'");
  const char *ch = cast_hint(op_rt, lhs_t);
  if (ch) { bs(&b, " or convert with "); bs(&b, ch); }
  *b.p = 0;
  fail_ex("type_mismatch", s, t1, tname[op_rt], tname[lhs_t], h);
}

static int kernel_ok(const Ins *x);
static void tex_parse(Ins *x, u8 sub, u32 os, u32 oe) {
  static const u8 ty[6][5] = {{TI32, TV4, TF32}, {TI32, TV4, TF32}, {TI32, TI32, TI32, TI32}, {TI32, TI32, TI32}, {TI32, TI32, TI32, TI32, TV4}, {TI32, TI32, TI32, TV4}};
  u32 na = tx_na[sub];
  x->op = O_TEX;
  x->sub = sub;
  x->xa = w->nxargs;
  x->nx = (u8)na;
  u64 sig = 0;
  for (u32 j = 0; j < na; j++) {
    Opnd o = operand();
    if (j + 1 < na) comma(o); else nocomma(o);
    need(o, ty[sub][j]);
    xpush(o.id);
    sig |= (u64)ty[sub][j] << (4 * j);
  }
  if (w->kernel == 1 || w->kernel == 2) return;
  if (!g.txfn_n[sub]) {
    char m[160];
    Bw b = {m, m + 150};
    bs(&b, "import \"std/tex.rig\" (on the CPU this op calls ");
    bs(&b, tx_names[sub]);
    bs(&b, "_f32x4)");
    *b.p = 0;
    fail("undef_fn", os, oe, m);
  }
  FCall fc = {.ns = g.txfn_s[sub], .nn = g.txfn_n[sub], .nh = fn_hash(src + g.txfn_s[sub], g.txfn_n[sub]), .ret = sub < TX_W3 ? TV4 : TV, .s = os, .e = oe, .na = (u8)na, .sig = sig};
  x->op = O_CALL;
  x->sub = 0;
  x->aux = w->nfc;
  *PUSH(w->fcalls, w->nfc, w->cfc) = fc;
  w->eff |= E_CALL;
}
static void call_named(Ins *x, u32 fs, u32 fnn, u8 ret, const u32 *args, u32 na, u64 sig, u32 os, u32 oe) {
  FCall fc = {.ns = fs, .nn = fnn, .nh = fn_hash(src + fs, fnn), .ret = ret, .s = os, .e = oe, .na = (u8)na, .sig = sig};
  x->op = O_CALL;
  x->t = ret;
  x->xa = w->nxargs;
  for (u32 j = 0; j < na; j++) xpush(args[j]);
  x->nx = (u8)na;
  x->a = x->b = x->c = NONE;
  x->sub = 0;
  x->aux = w->nfc;
  *PUSH(w->fcalls, w->nfc, w->cfc) = fc;
  w->eff |= E_CALL;
}
static u32 hid_ins(Ins **xp, Ins h) {
  u32 d = val_new(h.t, 0, 0, NONE);
  h.dst = d;
  **xp = h;
  w->vals[d].def = w->nins++;
  *xp = ins_slot();
  return d;
}
static Ins mkb(u8 op, u8 t, u8 sub, u32 a, u32 b) { Ins h = mk(op, t); h.sub = sub; h.a = a; h.b = b; return h; }
static u32 kcpu_addr(Ins **xp, u32 base, u32 off, int off_i32) {
  u32 o = off;
  if (off_i32) o = hid_ins(xp, mkb(O_CAST, TI, K_ZEXT32, off, NONE));
  else if (!(w->vals[off].fl & VF_CONST)) w->vals[off].nuse++;
  if (off_i32) w->vals[o].nuse++;
  w->vals[base].nuse++;
  return hid_ins(xp, mkb(O_PTRADD, TP, B_ADD, base, o));
}
static void kcpu_need(u32 n, u32 os, u32 oe, const char *fnm) {
  if (n) return;
  char m[160];
  Bw b = {m, m + 150};
  bs(&b, "import \"std/kcpu.rig\" (on the CPU this calls ");
  bs(&b, fnm);
  bs(&b, ")");
  *b.p = 0;
  fail("undef_fn", os, oe, m);
}
static void tr_call(Ins *x, u32 os, u32 oe) {
  u32 k = x->op == O_CAST ? (u32)(x->sub - K_SIN) : 10u + (x->sub - B_POW);
  if (!g.trfn_n[k]) {
    char m[160];
    Bw b = {m, m + 150};
    bs(&b, "import \"std/math.rig\" (on the CPU this op calls ");
    bs(&b, tr_names[k]);
    bs(&b, "_f32)");
    *b.p = 0;
    fail("undef_fn", os, oe, m);
  }
  FCall fc = {.ns = g.trfn_s[k], .nn = g.trfn_n[k], .nh = fn_hash(src + g.trfn_s[k], g.trfn_n[k]), .ret = TF32, .s = os, .e = oe, .na = (u8)(k < 10 ? 1 : 2)};
  fc.sig = k < 10 ? TF32 : TF32 | (u64)TF32 << 4;
  u32 a = x->a, bb = x->b;
  x->op = O_CALL;
  x->xa = w->nxargs;
  xpush(a);
  if (k >= 10) xpush(bb);
  x->nx = fc.na;
  x->a = x->b = NONE;
  x->sub = 0;
  x->aux = w->nfc;
  *PUSH(w->fcalls, w->nfc, w->cfc) = fc;
  w->eff |= E_CALL;
}
static __attribute__((noreturn, noinline)) void kop_fail(u32 s, u32 e) {
  char m[512];
  Bw b = {m, m + 500};
  bs(&b, w->kernel == 1 ? "kernel-legal op (kernel " : "kernel-legal op (fn ");
  for (u32 k = 0; k < w->fname_n && k < 64; k++) *b.p++ = (char)src[w->fname_s + k];
  bs(&b, w->kernel == 1 ? " runs on the GPU)" : " is called from a kernel, so it also runs on the GPU)");
  bs(&b, ": int/bool/f32/f64 ops, cmp, select, min/max/umin/umax/clamp/uclamp/abs, casts (no splat/movemask/popcnt/tzcnt/lzcnt/bswap), sqrt/floor/fma, load/store.{i64,i32,ptr,f32,f64}, load32/store32.i64, ptradd/elem_ptr, call, br, ret");
  *b.p = 0;
  fail("not_in_kernel", s, e, m);
}
static void parse_def(void) {
  u32 s = TKS, e = TKE;
  if (UNLIKELY(e - s < 3 || src[e - 1] != ':')) {
    const char *h = (e > s && src[s] == '%' && tp[3] - tp[2] == 1 && src[tp[2]] == ':')
      ? "attach ':' directly to %name with no space: '%name: type = op.type args'"
      : "SSA definitions require an explicit type: '%name: type = op.type args'";
    fail_ex("syntax", s, e, "%name:", 0, h);
  }
  tp += 2;
  u32 t0 = TKS, t1 = TKE;
  int t = ptype(src + t0, t1 - t0);
  if (UNLIKELY(t < 0)) unknown_type_fail(t0, t1);
  tp += 2;
  if (UNLIKELY(!tok_is('='))) fail_ex("syntax", TKS, TKE, "=", 0, "SSA definition syntax: '%name: type = op.type args'");
  tp += 2;
  u32 os = TKS, oe = TKE;
  OpE *o = op_find(keyn(src + os, oe - os));
  if (UNLIKELY(!o)) op_err_t(os, oe, t);
  tp += 2;
  Ins *x = ins_slot();
  u8 rt = o->rt;
  int is_const = 0;
  u64 cbits = 0;
  switch (o->kw) {
  case KW_BIN:
  case KW_CMP: {
    Opnd a = operand();
    comma(a);
    Opnd b = operand();
    nocomma(b);
    need(a, o->t);
    if ((o->t == TI8 || o->t == TI4) && o->sub >= B_SHL && o->sub <= B_SAR && b.type != o->t) {
      if (b.type != TI) fail_ex("type_mismatch", b.s, b.e, o->t == TI8 ? "i32x8 or i64 literal shift count" : "i32x4 or i64 literal shift count", tname[b.type], "vector shift count must be an i64 literal (e.g. 4:i64) or same vector type");
      if (!(w->vals[b.id].fl & VF_CONST)) fail("bad_literal", b.s, b.e, o->t == TI8 ? "i64 literal shift count (or an i32x8 per-lane count)" : "i64 literal shift count (or an i32x4 per-lane count)");
    } else need(b, o->t);
    x->op = o->kw == KW_BIN ? O_BIN : O_CMP;
    x->sub = o->sub & 0x7F;
    if (o->sub & 0x80) x->fl |= F_UNS;
    x->t = o->t;
    x->a = a.id;
    x->b = b.id;
    break;
  }
  case KW_CAST: {
    Opnd a = operand();
    nocomma(a);
    x->op = O_CAST;
    x->sub = o->sub;
    u8 at = a.type;
    if (o->sub == K_FPTOSI && at == TF32) x->sub = K_FPTOSI32;
    else if (o->sub == K_BITF2I && at == TF && o->rt == TI) x->sub = K_BITD2I;
    else if (o->sub == K_ZEXT && at == TI32) x->sub = K_ZEXT32;
    else if (o->sub == K_SITOFP32 && at == TI32) x->sub = K_I32TOF32;
    else if (o->sub == K_SITOFP && at == TI32) x->sub = K_I32TOF64;
    else if (o->sub == K_F32TOI32 && at == TF) x->sub = K_F64TOI32;
    else if (!(o->sub == K_BITI2F && at == TI32) && UNLIKELY(at != o->t)) cast_need_fail(o, a);
    x->a = a.id;
    break;
  }
  case KW_FMA: {
    Opnd a = operand();
    comma(a);
    Opnd b = operand();
    comma(b);
    Opnd c = operand();
    nocomma(c);
    need(a, o->t);
    need(b, o->t);
    need(c, o->t);
    x->op = O_FMA;
    x->a = a.id;
    x->b = b.id;
    x->c = c.id;
    break;
  }
  case KW_LOAD: {
    Opnd a = operand();
    nocomma(a);
    need(a, TP);
    x->op = O_LOAD;
    x->a = a.id;
    if (o->sub == 1) x->fl |= F_UNAL;
    else if (o->sub) x->nx = nx_of[o->sub];
    w->has_mem = 1;
    if (TKE - TKS == 9 && !memcmp(src + TKS, "@prefetch", 9)) {
      tp += 2;
      expect('(');
      u32 ls = TKS, le = TKE;
      if (le - ls != 3 || src[ls] != 'l' || src[ls + 1] < '1' || src[ls + 1] > '3' || src[ls + 2] != ',') fail("syntax", ls, le, "l1,|l2,|l3,");
      x->pf = (u8)(src[ls + 1] - '0');
      tp += 2;
      u64 d = tok_uint("prefetch distance in bytes < 2^30");
      if (d >= (1u << 30)) fail("bad_literal", tp[-2], tp[-1], "prefetch distance in bytes < 2^30");
      x->aux2 = (u32)d;
      expect(')');
    }
    break;
  }
  case KW_SEL: {
    Opnd a = operand();
    comma(a);
    Opnd b = operand();
    comma(b);
    Opnd c = operand();
    nocomma(c);
    need(a, is256(o->t) || is128(o->t) ? o->t : TB);
    need(b, o->t);
    need(c, o->t);
    x->op = O_SEL;
    x->a = a.id;
    x->b = b.id;
    x->c = c.id;
    break;
  }
  case KW_VLANE: {
    if (o->sub == VL_VEC4) {
      Opnd e4[4];
      u8 vt = o->rt;
      for (int k = 0; k < 4; k++) {
        e4[k] = operand();
        if (k < 3) comma(e4[k]);
        else nocomma(e4[k]);
        need(e4[k], o->t);
      }
      u32 cur = val_new(vt, 0, 0, NONE);
      *x = mk(O_CAST, vt);
      x->sub = vt == TI4 ? K_SPLATD : K_SPLAT;
      x->a = e4[0].id;
      x->dst = cur;
      w->vals[cur].def = w->nins++;
      for (u32 k = 1; k < 4; k++) {
        x = ins_slot();
        *x = mk(O_VLANE, vt);
        x->sub = VL_INSERT;
        x->a = cur;
        x->b = e4[k].id;
        x->aux = k;
        w->vals[cur].nuse++;
        if (k == 3) break;
        cur = val_new(vt, 0, 0, NONE);
        x->dst = cur;
        w->vals[cur].def = w->nins++;
      }
      break;
    }
    Opnd a = operand();
    int one = o->sub == VL_LEN3 || o->sub == VL_NORM3;
    if (one) nocomma(a);
    else comma(a);
    need(a, o->t);
    x->op = O_VLANE;
    x->sub = o->sub;
    x->a = a.id;
    if (one) break;
    if (o->sub == VL_SHUF || o->sub == VL_SWZ) {
      int two = o->sub == VL_SHUF;
      if (two) { Opnd b = operand(); comma(b); need(b, o->t); x->b = b.id; }
      x->sub = VL_SHUF;
      u32 ps = TKS, pe = TKE, pat = 0;
      int ok = pe - ps == 4;
      for (u32 k = 0; ok && k < 4; k++) {
        u8 c = src[ps + k], l = c == 'x' ? 0 : c == 'y' ? 1 : c == 'z' ? 2 : c == 'w' ? 3 : two && c == 'X' ? 4 : two && c == 'Y' ? 5 : two && c == 'Z' ? 6 : two && c == 'W' ? 7 : 8;
        if (l > 7) ok = 0;
        pat |= (u32)l << (3 * k);
      }
      if (!ok) fail("bad_literal", ps, pe, two ? "4 lanes: xyzw = first operand, XYZW = second" : "4 lanes of xyzw");
      tp += 2;
      x->aux = pat;
      break;
    }
    if (o->sub == VL_EXTRACT || o->sub == VL_INSERT) {
      if (o->sub == VL_INSERT) { Opnd v = operand(); comma(v); need(v, o->t == TI4 ? TI32 : o->t == TD4 ? TF : TF32); x->b = v.id; }
      Opnd l = operand();
      nocomma(l);
      need(l, TI);
      if (!(w->vals[l.id].fl & VF_CONST) || w->vals[l.id].bits > 3) fail("bad_literal", l.s, l.e, "lane 0:i64 .. 3:i64");
      x->aux = (u32)w->vals[l.id].bits;
    } else { Opnd b = operand(); nocomma(b); need(b, o->t); x->b = b.id; }
    break;
  }
  case KW_CLAMP: {
    Opnd a = operand();
    comma(a);
    Opnd lo = operand();
    comma(lo);
    Opnd hi = operand();
    nocomma(hi);
    need(a, o->t);
    need(lo, o->t);
    need(hi, o->t);
    u8 fl = (o->sub & 0x80) ? F_UNS : 0;
    Ins h = mkb(O_BIN, o->t, B_MAX, a.id, lo.id);
    h.fl = fl;
    u32 mid = hid_ins(&x, h);
    w->vals[mid].nuse++;
    *x = mkb(O_BIN, o->t, B_MIN, mid, hi.id);
    x->fl = fl;
    break;
  }
  case KW_ELEMPTR: {
    if (UNLIKELY(o->t == TD4 && (w->kernel == 1 || w->kernel == 2))) kop_fail(os, oe);
    Opnd base = operand();
    comma(base);
    Opnd idx = operand();
    nocomma(idx);
    need(base, TP);
    need(idx, TI);
    u8 sh = o->sub;
    u32 off_id;
    if (w->vals[idx.id].fl & VF_CONST) {
      off_id = val_new(TI, VF_CONST, w->vals[idx.id].bits << sh, NONE);
    } else {
      u32 scv = val_new(TI, VF_CONST, (u64)sh, NONE);
      off_id = hid_ins(&x, mkb(O_BIN, TI, B_SHL, idx.id, scv));
      w->vals[off_id].nuse++;
    }
    x->op = O_PTRADD;
    x->sub = B_ADD;
    x->a = base.id;
    x->b = off_id;
    break;
  }
  case KW_PTRADD: {
    Opnd a = operand();
    comma(a);
    Opnd b = operand();
    nocomma(b);
    need(a, TP);
    need(b, TI);
    x->op = O_PTRADD;
    x->sub = B_ADD;
    x->a = a.id;
    x->b = b.id;
    break;
  }
  case KW_CALL:
    if (t == TV) fail("type_mismatch", s, t1, "non-void result; use bare call for void");
    {
      u32 rid = NONE;
      if (parse_call(x, (u8)t, s, &rid)) {
        K16 k = keyn(src + s, e - s - 1);
        Slot *q = nslot(k, src + s, e - s - 1);
        if (UNLIKELY(q->gen == w->gen)) redef_val_fail(s, e - 1, q);
        slot_put(q, k, rid, s, e - s - 1);
        w->vns[rid] = s;
        return;
      }
    }
    rt = (u8)t;
    break;
  case KW_ATOM: {
    Opnd a = operand();
    need(a, TP);
    x->op = O_ATOM;
    x->sub = o->sub;
    x->a = a.id;
    if (o->sub == A_LOAD) { nocomma(a); break; }
    w->eff |= E_WRITE;
    comma(a);
    Opnd b = operand();
    need(b, o->t);
    x->b = b.id;
    if (o->sub == A_CAS) {
      comma(b);
      Opnd c = operand();
      nocomma(c);
      need(c, o->t);
      x->c = c.id;
    } else nocomma(b);
    break;
  }
  case KW_ICALL:
    if (t == TV) fail("type_mismatch", s, t1, "non-void result; use bare icall for void");
    parse_icall(x, (u8)t);
    x = &w->ins[w->nins];
    rt = (u8)t;
    break;
  case KW_SPAWN: {
    u32 fs = TKS, fe = TKE;
    tp += 2;
    if (fe == fs || src[fe - 1] != ',') fail("syntax", fs, fe, "fn name,");
    x->op = O_SPAWN;
    x->aux = fcall_named(fs, fe - fs - 1, CK_SPAWN);
    Opnd a = operand(), b, c;
    comma(a);
    b = operand();
    comma(b);
    c = operand();
    nocomma(c);
    need(a, TP);
    need(b, TP);
    need(c, TP);
    x->a = a.id;
    x->b = b.id;
    x->c = c.id;
    w->eff |= E_SYS;
    break;
  }
  case KW_FNADDR:
    x->op = O_FNADDR;
    x->aux = fcall_named(TKS, TKE - TKS, CK_ADDR);
    tp += 2;
    break;
  case KW_CPUD: {
    if (w->kernel) fail("not_in_kernel", os, oe, "cpu_dispatch runs on the CPU");
    u32 ks = TKS, ke = TKE;
    if (ke - ks < 2 || src[ke - 1] != ',') fail("syntax", ks, ke, "kernel name,");
    u32 kn = ke - ks - 1, ki = 0;
    while (ki < g.nkern && !(g.kfns[ki].nn == kn && !memcmp(src + g.kfns[ki].ns, src + ks, kn))) ki++;
    if (ki == g.nkern) {
      char h[260];
      Bw b = {h, h + 250};
      if (g.nkern) {
        bs(&b, "defined kernels: ");
        for (u32 j = 0; j < g.nkern && j < 6; j++) {
          if (j) bs(&b, ", ");
          bsn(&b, src + g.kfns[j].ns, g.kfns[j].nn > 32 ? 32 : g.kfns[j].nn);
        }
      } else bs(&b, "no kernel fn defined in this program");
      *b.p = 0;
      fail_ex("undef_fn", ks, ke - 1, "kernel fn", 0, h);
    }
    tp += 2;
    u32 args[6];
    Opnd p = operand();
    comma(p);
    need(p, TP);
    args[1] = p.id;
    for (int k = 0; k < 3; k++) {
      Opnd q = operand();
      if (k < 2) comma(q); else nocomma(q);
      need(q, TI);
      args[2 + k] = q.id;
    }
    kcpu_need(g.kdisp_n, os, oe, "kcpu_dispatch");
    Ins h = mk(O_FNADDR, TP);
    h.aux = fcall_named(ks, kn, CK_ADDR);
    args[0] = hid_ins(&x, h);
    w->vals[args[0]].nuse++;
    args[5] = val_new(TI, VF_CONST, g.kmeta[ki], NONE);
    call_named(x, g.kdisp_s, g.kdisp_n, TI, args, 6, TP | (u64)TP << 4 | (u64)TI << 8 | (u64)TI << 12 | (u64)TI << 16 | (u64)TI << 20, os, oe);
    break;
  }
  case KW_GID: {
    Opnd a = operand();
    nocomma(a);
    need(a, TI);
    if (!(w->vals[a.id].fl & VF_CONST) || w->vals[a.id].bits > 2) fail("bad_literal", a.s, a.e, "global_id 0:i64 | 1:i64 | 2:i64");
    if (w->kernel != 1 && w->kernel != 3) fail("kernel_only", s, a.e, "global_id/local_id/group_id only inside kernel fn (pass it to helper fns as a param)");
    if (w->kernel == 3) {
      u32 pv = kcpu_addr(&x, w->kctx, val_new(TI, VF_CONST, (o->sub * 3u + (u32)w->vals[a.id].bits) * 8u, NONE), 0);
      x->op = O_LOAD;
      x->a = pv;
      w->vals[pv].nuse++;
      w->has_mem = 1;
      break;
    }
    x->op = O_GID;
    x->sub = o->sub;
    x->aux = (u32)w->vals[a.id].bits;
    break;
  }
  case KW_SPEC: {
    Opnd a = operand();
    comma(a);
    need(a, TI);
    if (!(w->vals[a.id].fl & VF_CONST) || w->vals[a.id].bits > 15) fail("bad_literal", a.s, a.e, "spec id 0:i64 .. 15:i64");
    Opnd b = operand();
    nocomma(b);
    need(b, rt);
    if (!(w->vals[b.id].fl & VF_CONST)) fail("bad_literal", b.s, b.e, "spec default: a literal or $CONST");
    if (w->kernel != 1 && w->kernel != 3) fail("kernel_only", os, oe, "spec only inside a kernel fn (pass the value to helper fns as a param)");
    u32 id = (u32)w->vals[a.id].bits, db = (u32)w->vals[b.id].bits;
    if (w->kernel == 1) {
      if ((g.spec_set >> id) & 1) {
        if (g.spec_t[id] != rt || g.spec_def[id] != db) fail("bad_literal", os, b.e, "spec id used again with the same type and default");
      } else { g.spec_set |= 1u << id; g.spec_t[id] = rt; g.spec_def[id] = db; }
      w->spec_used |= 1u << id;
      x->op = O_SPEC;
      x->aux = id;
      break;
    }
    kcpu_need(g.kspec_n, os, oe, "kcpu_spec");
    u32 z = val_new(TI, VF_CONST, 0, NONE);
    u32 args[3] = {w->kpc, val_new(TI, VF_CONST, id, NONE), val_new(TI, VF_CONST, db, NONE)};
    w->vals[w->kpc].nuse++;
    u64 sig = TP | (u64)TI << 4 | (u64)TI << 8;
    Ins c = mk(O_NOP, TI);
    call_named(&c, g.kspec_s, g.kspec_n, TI, args, 3, sig, os, oe);
    u32 r = hid_ins(&x, c);
    w->vals[r].nuse++;
    if (rt == TB) *x = mkb(O_CMP, TI, C_NE, r, z);
    else *x = mkb(O_CAST, rt, rt == TF32 ? K_BITI2F : K_TRUNC32, r, NONE);
    break;
  }
  case KW_SG: {
    if (w->kernel != 1 && w->kernel != 3) fail("kernel_only", os, oe, "subgroup ops only inside a kernel fn (pass results to helper fns as params)");
    u8 sub = o->sub;
    u32 va = NONE, vl = NONE;
    if (o->t) {
      Opnd a = operand();
      if (sub == SG_SHUF) comma(a); else nocomma(a);
      need(a, o->t);
      va = a.id;
      if (sub == SG_SHUF) { Opnd l = operand(); nocomma(l); need(l, TI32); vl = l.id; }
    }
    w->has_bar = 1;
    if (w->kernel == 3) {
      kcpu_need(g.ksg_n, os, oe, "kcpu_sg");
      u32 z = val_new(TI, VF_CONST, 0, NONE), a64 = z, l64 = z;
      if (va != NONE) { a64 = hid_ins(&x, mkb(O_CAST, TI, o->t == TF32 ? K_BITF2I : o->t == TB ? K_ZEXT : K_ZEXT32, va, NONE)); w->vals[a64].nuse++; }
      if (vl != NONE) { l64 = hid_ins(&x, mkb(O_CAST, TI, K_ZEXT32, vl, NONE)); w->vals[l64].nuse++; }
      u32 args[4] = {w->kctx, val_new(TI, VF_CONST, sub | (o->t == TF32 ? 256u : 0u), NONE), a64, l64};
      w->vals[w->kctx].nuse++;
      u64 sig = TP | (u64)TI << 4 | (u64)TI << 8 | (u64)TI << 12;
      if (rt == TI) { call_named(x, g.ksg_s, g.ksg_n, TI, args, 4, sig, os, oe); break; }
      Ins c = mk(O_NOP, TI);
      call_named(&c, g.ksg_s, g.ksg_n, TI, args, 4, sig, os, oe);
      u32 r = hid_ins(&x, c);
      w->vals[r].nuse++;
      if (rt == TB) *x = mkb(O_CMP, TI, C_NE, r, z);
      else *x = mkb(O_CAST, rt, rt == TF32 ? K_BITI2F : K_TRUNC32, r, NONE);
      break;
    }
    x->op = O_SG;
    x->sub = sub;
    x->a = va;
    x->b = vl;
    break;
  }
  case KW_TEX:
    tex_parse(x, o->sub, os, oe);
    x = &w->ins[w->nins];
    break;
  case KW_LDS: {
    if ((w->kernel != 1 && w->kernel != 3) || !w->lds_bytes) fail("kernel_only", os, oe, "lds ops only inside a kernel fn with a shared [BYTES] clause");
    Opnd a = operand();
    need(a, TI32);
    x->op = O_LDS;
    x->sub = o->sub;
    x->a = a.id;
    if (o->sub == LD_LOAD) nocomma(a);
    else { comma(a); Opnd b = operand(); nocomma(b); need(b, TI32); x->b = b.id; }
    if (w->kernel == 3) {
      u32 bv = x->b, pv = kcpu_addr(&x, w->klds, a.id, 1);
      w->has_mem = 1;
      if (o->sub == LD_LOAD) { *x = mkb(O_LOAD, o->rt, 0, pv, NONE); if (o->rt == TV4) x->fl |= F_UNAL; }
      else { *x = mkb(O_ATOM, TI32, o->sub == LD_ADD ? A_ADD : o->sub == LD_MIN ? A_MIN : A_MAX, pv, bv); w->eff |= E_WRITE; }
      w->vals[pv].nuse++;
    }
    break;
  }
  case KW_MXGET:
    x->op = O_MXCSR;
    x->sub = 0;
    break;
  case KW_SPVMOD:
    if (!g.spv_blob) fail("no_kernels", s, TKS, "spirv_module needs at least one kernel fn");
    x->op = O_STR;
    *PUSH(w->fstrs, w->nfs, w->cfs) = (FStr){g.spv_blob, g.spv_blob_n, 1};
    x->aux = w->nfs - 1;
    break;
  case KW_SYS: {
    x->op = O_SYS;
    w->eff |= E_SYS;
    x->xa = w->nxargs;
    for (;;) {
      Opnd a = operand();
      if (a.type != TI && a.type != TP) {
        const char *ch = cast_hint(a.type, TI);
        char h[180];
        Bw b = {h, h + 170};
        if (ch) { bs(&b, "convert with "); bs(&b, ch); }
        else bs(&b, "syscall arguments must be i64 or ptr");
        *b.p = 0;
        fail_ex("type_mismatch", a.s, a.e, "i64|ptr", tname[a.type], h);
      }
      if (x->nx == 7) fail("too_many_args", a.s, a.e, "syscall nr + <=6 args");
      xpush(a.id);
      x->nx++;
      if (!a.comma) break;
    }
    break;
  }
  case KW_ALLOCA: {
    u64 bytes;
    u8 c0 = src[TKS];
    if ((u8)(c0 - '0') < 10 || c0 == '-' || c0 == '%' || c0 == '$') {
      Opnd a = operand();
      nocomma(a);
      need(a, TI);
      if (!(w->vals[a.id].fl & VF_CONST) || (i64)w->vals[a.id].bits <= 0) fail("bad_literal", a.s, a.e, "positive i64 literal");
      bytes = w->vals[a.id].bits;
    } else {
      bytes = soa_need(TKS, TKE - TKS)->size;
      tp += 2;
    }
    if (bytes + w->alloca_cur > (1u << 30)) fail("alloca_too_big", s, tp[-1], "<=1 GiB of alloca per fn; use mmap");
    x->op = O_ALLOCA;
    w->eff |= E_ALLOC;
    x->aux = w->alloca_cur;
    x->aux2 = (u32)bytes;
    x->disp = (i32)s;
    w->alloca_cur += (u32)bytes + 63 + (g.sguard ? SG_N : 0);
    break;
  }
  case KW_SIZEOF: {
    is_const = 1;
    Dat *dd = dat_find(src + TKS, TKE - TKS);
    cbits = dd ? dd->n : soa_need(TKS, TKE - TKS)->size;
    tp += 2;
    break;
  }
  case KW_DATA: {
    Dat *dd = dat_find(src + TKS, TKE - TKS);
    if (!dd) fail("undef_data", TKS, TKE, "data table declared with data NAME: TYPE [...]");
    x->op = O_STR;
    x->aux = w->nfs;
    *PUSH(w->fstrs, w->nfs, w->cfs) = (FStr){src + dd->ns, dd->nn, 2};
    tp += 2;
    break;
  }
  case KW_FIELD: {
    u32 fs = TKS, fe = TKE;
    tp += 2;
    if (fe == fs || src[fe - 1] != ',') fail("syntax", fs, fe, "Soa.field,");
    fe--;
    u32 d = fs;
    while (d < fe && src[d] != '.') d++;
    Soa *S = soa_need(fs, d - fs);
    if (d == fe) fail("syntax", fe, fe, ".");
    u32 k = 0, fl = fe - d - 1;
    while (k < S->nf && !(S->fn[k] == fl && !memcmp(src + S->fs[k], src + d + 1, fl))) k++;
    if (k == S->nf) {
      char h[260];
      Bw b = {h, h + 250};
      bs(&b, "fields of ");
      bsn(&b, src + S->ns, S->nn > 32 ? 32 : S->nn);
      bs(&b, ": ");
      for (u32 j = 0; j < S->nf; j++) {
        if (j) bs(&b, ", ");
        bsn(&b, src + S->fs[j], S->fn[j] > 24 ? 24 : S->fn[j]);
        bs(&b, ":");
        bs(&b, tname[S->ft[j]]);
      }
      *b.p = 0;
      fail_ex("undef_field", d + 1, fe, "field of this soa", 0, h);
    }
    Opnd p = operand();
    nocomma(p);
    need(p, TP);
    x->op = O_PTRADD;
    x->sub = B_ADD;
    x->a = p.id;
    x->b = val_new(TI, VF_CONST, S->foff[k], NONE);
    break;
  }
  case KW_STR:
    x->op = O_STR;
    x->aux = parse_str_lit();
    break;
  default:
    op_err_t(os, oe, t);
  }
  if (UNLIKELY(rt != t)) lhs_type_fail(s, t1, (u8)t, rt);
  u32 id = val_def(s, e - s - 1, (u8)t);
  if (is_const) {
    w->vals[id].fl |= VF_CONST;
    w->vals[id].bits = cbits;
    return;
  }
  x->dst = id;
  if (x->op != O_CMP && x->op != O_BIN) x->t = (u8)t;
  if (UNLIKELY((w->kernel == 0 || w->kernel == 3) && ((x->op == O_CAST && x->sub >= K_SIN && x->sub <= K_LOG2) || (x->op == O_BIN && x->sub >= B_POW)))) tr_call(x, os, oe);
  w->vals[id].def = w->nins++;
  if (UNLIKELY(w->kernel == 1 || w->kernel == 2) && !kernel_ok(x)) kop_fail(os, oe);
}

static void spv_init(void);
static void gc_string(u32 id, int kind, u32 idx, u32 va, u32 vb);
static void emit_check(Opnd c, u32 s, int kind, u32 idx) {
  u32 cont = anon_blk(), trap = anon_blk();
  Ins br = mk(O_BRC, TV);
  br.a = c.id;
  br.sub = 255;
  *PUSH(w->edges, w->nedges, w->cedges) = (Edge){.blk = cont, .xa = w->nxargs, .s = s, .e = c.e};
  br.aux = w->nedges - 1;
  *PUSH(w->edges, w->nedges, w->cedges) = (Edge){.blk = trap, .xa = w->nxargs, .s = s, .e = c.e};
  br.aux2 = w->nedges - 1;
  ins_push(br);
  w->blks[w->cur].last = w->nins;
  w->blks[trap].first = w->nins;
  if (w->kernel == 1 || w->kernel == 2) {
    u32 va = NONE, vb = NONE;
    Val *V = &w->vals[c.id];
    if (!(V->fl & VF_CONST) && V->def < w->nins) {
      Ins *d = &w->ins[V->def];
      if ((d->op == O_CMP || (d->op == O_BIN && d->t == TB)) && d->a != NONE && d->b != NONE) { va = d->a; vb = d->b; }
    }
    if (va != NONE) {
      u8 ta = w->vals[va].type, tb = w->vals[vb].type;
      if (!(ta == TI || ta == TI32 || ta == TF || ta == TF32 || ta == TB || ta == TP) || !(tb == TI || tb == TI32 || tb == TF || tb == TF32 || tb == TB || tb == TP)) va = vb = NONE;
    }
    gc_string(g.gc_n, kind, idx, va, vb);
    Ins r = mk(O_GREC, TV);
    r.a = va;
    r.b = vb;
    r.aux = g.gc_n++;
    if (va != NONE && !(w->vals[va].fl & VF_CONST)) w->vals[va].nuse++;
    if (vb != NONE && !(w->vals[vb].fl & VF_CONST)) w->vals[vb].nuse++;
    ins_push(r);
    *PUSH(w->edges, w->nedges, w->cedges) = (Edge){.blk = cont, .xa = w->nxargs, .s = s, .e = c.e};
    Ins j = mk(O_BR, TV);
    j.aux = w->nedges - 1;
    ins_push(j);
  } else {
    static const char *const kn[] = {"require", "ensure", "check"};
    char *msg = ra(&w->meta, (u64)w->fname_n + 64, 1);
    Bw bw = {msg, msg + w->fname_n + 64};
    bs(&bw, "{\"contract\":\"");
    bs(&bw, kn[kind]);
    bs(&bw, "\",\"fn\":\"");
    for (u32 k = 0; k < w->fname_n; k++) *bw.p++ = (char)src[w->fname_s + k];
    bs(&bw, "\",\"check\":");
    bu(&bw, idx);
    bs(&bw, "}\n");
    *PUSH(w->fstrs, w->nfs, w->cfs) = (FStr){(const u8 *)msg, (u32)(bw.p - msg), 1};
    Ins t = mk(O_TRAP, TV);
    t.aux = w->nfs - 1;
    ins_push(t);
  }
  w->blks[trap].last = w->nins;
  w->blks[cont].first = w->nins;
  w->cur = cont;
}

static void parse_contract(int ensure, u32 b) {
  u32 idx = 0, pv = NONE;
  w->cur = b;
  w->blks[b].first = w->nins;
  w->term = 0;
  if (ensure && w->ret != TV) {
    expect('(');
    u32 s = TKS, e = TKE;
    if (e - s < 2 || src[s] != '%') fail("syntax", s, e, "%name for return value");
    tp += 2;
    pv = val_def(s, e - s, w->ret);
    expect(')');
    w->blks[b].np = 1;
    w->blks[b].pa = w->nbpar;
    *PUSH(w->bpar, w->nbpar, w->cbpar) = pv;
  }
  expect('{');
  for (;;) {
    u32 s = TKS, e = TKE;
    if (e == s) fail("syntax", s, s, "}");
    if (src[s] == '}') { tp += 2; break; }
    if (src[s] == '%') { parse_def(); continue; }
    if (e - s == 4 && !memcmp(src + s, "call", 4)) {
      tp += 2;
      Ins *x = ins_slot();
      u32 rid;
      if (!parse_call(x, TV, s, &rid)) w->nins++;
      continue;
    }
    if (e - s != 5 || memcmp(src + s, "check", 5)) fail("syntax", s, e, "%def | check | call | }");
    tp += 2;
    Opnd c = operand();
    nocomma(c);
    need(c, TB);
    if (!g.contracts_on) {
      if (!(w->vals[c.id].fl & VF_CONST)) w->vals[c.id].nuse--;
      continue;
    }
    emit_check(c, s, ensure, idx++);
  }
  if (ensure) {
    Ins r = mk(O_RET, w->ret);
    if (pv != NONE) { r.a = pv; w->vals[pv].nuse++; }
    ins_push(r);
    w->nens++;
  } else {
    *PUSH(w->edges, w->nedges, w->cedges) = (Edge){.blk = 0, .xa = w->nxargs};
    w->pend_edge = w->nedges - 1;
    Ins j = mk(O_BR, TV);
    j.aux = w->pend_edge;
    ins_push(j);
    w->nreq++;
  }
  w->blks[w->cur].last = w->nins;
  w->term = 1;
}

static __attribute__((noreturn, noinline)) void missing_term_fail(u32 s, u32 e) {
  u32 n = e - s;
  char h[320];
  Bw b = {h, h + 310};
  const char *ah = op_alias_hint(src + s, n);
  if (ah) {
    bs(&b, ah);
  } else if (n && (src[s] == '#' || src[s] == ';' || (n >= 2 && src[s] == '/' && src[s + 1] == '/'))) {
    bs(&b, "Rig has no comment syntax (remove comments)");
  } else if (eq_lit(src + s, n, "let") || eq_lit(src + s, n, "var") || eq_lit(src + s, n, "if")) {
    bs(&b, "SSA defs use '%name: type = op.type ...'; branches use 'br %cond, then_blk, else_blk'");
  } else if (n && src[e - 1] == ':') {
    bs(&b, "end previous block with 'br target(args)' or 'ret' before starting block '");
    bsn(&b, src + s, n - 1 > 24 ? 24 : n - 1);
    bs(&b, ":'");
  } else {
    u32 d = s;
    while (d < e && src[d] != '.') d++;
    OpE *o = op_find(keyn(src + s, n));
    if (o) {
      bs(&b, "value-producing op '");
      bsn(&b, src + s, n > 24 ? 24 : n);
      bs(&b, "' requires '%dst: type = ...'");
    } else if (d < e) {
      u16 idx[32];
      u32 nc = collect_op_family(src + s, d - s, idx);
      if (nc) {
        bs(&b, "invalid op/type; valid: ");
        fmt_op_family(&b, idx, nc);
        int suf_t = ptype(src + d + 1, e - d - 1);
        if (eq_lit(src + s, d - s, "storeu") && suf_t >= 0 && is_lit_type((u8)suf_t)) {
          bs(&b, "; scalars use store.");
          bs(&b, tname[suf_t]);
        }
      } else {
        const char *ah2 = op_alias_hint(src + s, d - s);
        if (ah2) bs(&b, ah2);
        else bs(&b, "end block with 'br'/'ret', or check op/statement spelling (defs start with '%name: type =')");
      }
    } else {
      u16 idx[32];
      u32 nc = collect_op_family(src + s, n, idx);
      if (nc) {
        bs(&b, "missing .type suffix on op; valid: ");
        fmt_op_family(&b, idx, nc);
      } else bs(&b, "end previous block with 'br target' or 'ret' before next block label");
    }
  }
  *b.p = 0;
  fail_ex("missing_terminator", s, s, "br|ret before next block", 0, h);
}
static void parse_label(u32 s, u32 e) {
  int colon = src[e - 1] == ':';
  u32 n = e - s - (u32)colon;
  if (n == 2 && src[s] == 'f' && src[s + 1] == 'n') fail_ex("syntax", s, e, "fn at line start", 0, "top-level 'fn' must start at column 0 with no leading spaces");
  if (n == 3 && !memcmp(src + s, "soa", 3)) fail_ex("syntax", s, e, "soa at line start", 0, "top-level 'soa' must start at column 0 with no leading spaces");
  if (!w->term) missing_term_fail(s, e);
  if (w->cur != NONE) w->blks[w->cur].last = w->nins;
  if (UNLIKELY(n == 0)) fail("syntax", s, e, "block label");
  u32 b = blk_get(s, n);
  if (w->blks[b].defined) fail("redefined_block", s, s + n, "unique block label");
  w->cur = b;
  tp += 2;
  u32 ids[MAXP], np = 0;
  if (!colon) {
    if (tok_is('(')) { tp += 2; np = parse_params(0, ids, 0); }
    for (;;) {
      u32 hs = TKS, he = TKE;
      if (he - hs == 7 && !memcmp(src + hs, "@unroll", 7)) {
        tp += 2;
        expect('(');
        u64 v = tok_uint("unroll factor 2..16");
        if (v < 2 || v > 16) fail("bad_literal", tp[-2], tp[-1], "unroll factor 2..16");
        expect(')');
        w->blks[b].unroll = (u8)v;
        w->has_hint = 1;
      } else if (he - hs == 5 && !memcmp(src + hs, "align", 5)) {
        tp += 2;
        expect('(');
        u64 v = tok_uint("align 16|32|64");
        if (v != 16 && v != 32 && v != 64) fail("bad_literal", tp[-2], tp[-1], "align 16|32|64");
        expect(')');
        w->blks[b].align = (u8)v;
      } else break;
    }
    if (!tok_is(':')) fail_ex("syntax", TKS, TKE, ":", 0, "block labels must end with ':', e.g. 'entry:' or 'loop(%i: i64):'");
    tp += 2;
  }
  Blk *B = &w->blks[b];
  B->defined = 1;
  B->np = (u16)np;
  B->pa = w->nbpar;
  for (u32 i = 0; i < np; i++) *PUSH(w->bpar, w->nbpar, w->cbpar) = ids[i];
  if (w->first_user) {
    if (np) fail("entry_params", s, tp[-1], "entry block without params");
    if (w->pend_edge != NONE) w->edges[w->pend_edge].blk = b;
    w->first_user = 0;
  }
  w->blks[b].first = w->nins;
  w->term = 0;
}

static void parse_body(void) {
  for (;;) {
    u32 s = TKS, e = TKE;
    u8 c0 = src[s];
    if (c0 == '%') {
      if (UNLIKELY(w->term)) fail_ex("unreachable", s, s, "block label before instruction", 0, "instructions after br/ret need a block label (e.g. next:); pass block args in parens: 'br label(%arg)'");
      parse_def();
      continue;
    }
    if (UNLIKELY(e == s)) fail("syntax", s, s, "}");
    if (c0 == '}') { tp += 2; break; }
    OpE *o = op_find(keyn(src + s, e - s));
    if (o && o->kw == KW_CHECK && src[tp[2]] != '(') {
      if (UNLIKELY(w->term)) fail_ex("unreachable", s, s, "block label before instruction", 0, "instructions after br/ret need a block label (e.g. next:)");
      tp += 2;
      Opnd c = operand();
      nocomma(c);
      need(c, TB);
      if (!g.contracts_on) { if (!(w->vals[c.id].fl & VF_CONST)) w->vals[c.id].nuse--; continue; }
      emit_check(c, s, 2, w->nchk++);
      continue;
    }
    if (o && (o->kw == KW_BR || o->kw == KW_BRP || o->kw == KW_RET || o->kw == KW_CALL || o->kw == KW_STORE || o->kw == KW_ICALL || o->kw == KW_ASTORE || o->kw == KW_FENCE || o->kw == KW_LDSST || o->kw == KW_BARRIER || o->kw == KW_TEXST || o->kw == KW_MXSET)) {
      if (UNLIKELY(w->term)) fail_ex("unreachable", s, s, "block label before instruction", 0, "instructions after br/ret need a block label (e.g. next:)");
      if (UNLIKELY(w->kernel == 1 || w->kernel == 2) && (o->kw == KW_ICALL || (o->kw == KW_ASTORE && o->t != TI32) || o->kw == KW_FENCE || o->kw == KW_MXSET || (o->kw == KW_STORE && !kernel_ok(&(Ins){.op = O_STORE, .t = o->t, .fl = o->sub == 1 ? F_UNAL : 0, .nx = o->sub > 1 ? nx_of[o->sub] : 0}))))
        kop_fail(s, e);
      tp += 2;
      if (o->kw == KW_BR || o->kw == KW_BRP) { parse_br(o->kw == KW_BRP); w->term = 1; }
      else if (o->kw == KW_CALL) { Ins *x = ins_slot(); u32 rid; if (!parse_call(x, TV, s, &rid)) w->nins++; }
      else if (o->kw == KW_ICALL) { Ins *x = ins_slot(); parse_icall(x, TV); w->nins++; }
      else if (o->kw == KW_FENCE) { w->eff |= E_WRITE; ins_push(mk(O_FENCE, TV)); }
      else if (o->kw == KW_MXSET) {
        Opnd a = operand();
        nocomma(a);
        need(a, TI);
        if ((w->vals[a.id].fl & VF_CONST) && w->vals[a.id].bits >> 16) fail("bad_literal", a.s, a.e, "MXCSR value with bits 16-63 clear");
        Ins x = mk(O_MXCSR, TV);
        x.sub = 1;
        x.a = a.id;
        w->eff |= E_WRITE;
        ins_push(x);
      }
      else if (o->kw == KW_TEXST) { Ins *x = ins_slot(); *x = mk(O_TEX, TV); tex_parse(x, o->sub, s, e); w->nins++; }
      else if (o->kw == KW_BARRIER || o->kw == KW_LDSST) {
        if ((w->kernel != 1 && w->kernel != 3) || (o->kw == KW_LDSST && !w->lds_bytes)) fail("kernel_only", s, e, "barrier/lds_store only inside a kernel fn (lds_store needs a shared [BYTES] clause)");
        Ins x = mk(o->kw == KW_BARRIER ? O_BARRIER : O_LDS, o->kw == KW_BARRIER ? TV : o->t);
        if (o->kw == KW_BARRIER) w->has_bar = 1;
        if (o->kw == KW_LDSST) {
          Opnd a = operand(); comma(a); need(a, TI32);
          Opnd v = operand(); nocomma(v); need(v, o->t);
          x.sub = LD_STORE; x.a = a.id; x.b = v.id;
        }
        if (w->kernel == 3) {
          Ins *y = ins_slot();
          if (o->kw == KW_BARRIER) {
            kcpu_need(g.kbar_n, s, e, "kcpu_barrier");
            w->vals[w->kctx].nuse++;
            call_named(y, g.kbar_s, g.kbar_n, TV, &w->kctx, 1, TP, s, e);
          } else {
            u32 pv = kcpu_addr(&y, w->klds, x.a, 1);
            *y = mkb(O_STORE, o->t, 0, pv, x.b);
            if (o->t == TV4) y->fl |= F_UNAL;
            w->vals[pv].nuse++;
            w->has_mem = 1;
            w->eff |= E_WRITE;
          }
          w->nins++;
        } else ins_push(x);
      }
      else if (o->kw == KW_STORE || o->kw == KW_ASTORE) {
        Opnd p = operand();
        comma(p);
        need(p, TP);
        Opnd v = operand();
        nocomma(v);
        need(v, o->t);
        Ins x = mk(o->kw == KW_STORE ? O_STORE : O_ATOM, o->t);
        if (o->kw == KW_ASTORE) x.sub = A_STORE;
        else if (o->sub == 1) x.fl |= F_UNAL;
        else if (o->sub) x.nx = nx_of[o->sub];
        x.a = p.id;
        x.b = v.id;
        w->has_mem |= o->kw == KW_STORE;
        w->eff |= E_WRITE;
        ins_push(x);
      } else {
        Ins x = mk(O_RET, w->ret);
        int has = TKE > TKS && src[TKS] != '}';
        for (u32 q = e; has && q < TKS; q++) has = src[q] != '\n';
        if (w->ret != TV) {
          if (!has) fail_ex("type_mismatch", s, e, tname[w->ret], "void", "fn returns non-void; pass a return operand: 'ret %val'");
          Opnd a = operand();
          nocomma(a);
          need(a, w->ret);
          x.a = a.id;
        } else if (has && src[TKE - 1] != ':') fail_ex("type_mismatch", TKS, TKE, "void", 0, "void fn must end with bare 'ret' (no operand)");
        if (w->post_blk != NONE) {
          Edge E = {.blk = w->post_blk, .xa = w->nxargs, .s = s, .e = tp[-1]};
          if (x.a != NONE) { xpush(x.a); E.na = 1; }
          *PUSH(w->edges, w->nedges, w->cedges) = E;
          x = mk(O_BR, TV);
          x.aux = w->nedges - 1;
        }
        ins_push(x);
        w->term = 1;
      }
      continue;
    }
    parse_label(s, e);
  }
}

typedef struct { u32 t, mask, exv; } Clob;
#define HP_ALWAYS 0xFFFFFFFEu

INL u32 uses_of(const Ins *x, u32 *o) {
  u32 n = 0;
  switch (x->op) {
  case O_NOP: return 0;
  case O_ICALL: o[n++] = x->a;
  /* fallthrough */
  case O_CALL:
  case O_TEX:
  case O_SYS:
    for (u32 j = 0; j < x->nx; j++) o[n++] = w->xargs[x->xa + j];
    return n;
  case O_BRC:
    if (!(x->fl & F_FUSE)) o[n++] = x->a;
    { Edge *E = &w->edges[x->aux2]; for (u32 j = 0; j < E->na; j++) o[n++] = w->xargs[E->xa + j]; }
    /* fallthrough */
  case O_BR: {
    Edge *E = &w->edges[x->aux];
    for (u32 j = 0; j < E->na; j++) o[n++] = w->xargs[E->xa + j];
    return n;
  }
  default:
    if (x->a != NONE) o[n++] = x->a;
    if (x->b != NONE) o[n++] = x->b;
    if (x->c != NONE) o[n++] = x->c;
    if (x->fl & F_MEM) {
      o[n++] = x->aux;
      if (x->aux2 != NONE) o[n++] = x->aux2;
    }
    return n;
  }
}

static u32 succs(u32 b, u32 *o) {
  Ins *t = &w->ins[w->blks[b].last - 1];
  if (t->op == O_BR) { o[0] = w->edges[t->aux].blk; return 1; }
  if (t->op == O_BRC) {
    u32 a = w->edges[t->aux].blk, c = w->edges[t->aux2].blk;
    if (t->sub >= 128) { o[0] = a; o[1] = c; } else { o[0] = c; o[1] = a; }
    return 2;
  }
  return 0;
}

static void fold_addr(Ins *x, u32 *na, u32 *nb, u32 *ni) {
  Val *V = w->vals;
  Ins *I = w->ins;
  u32 base = x->a, idx = NONE;
  u8 sc = 1;
  i64 disp = 0;
  for (int depth = 0; depth < 3; depth++) {
    Val *B = &V[base];
    if ((B->fl & VF_CONST) || B->def == NONE) break;
    Ins *p = &I[B->def];
    if (p->op != O_PTRADD || p->dst != base) break;
    if (depth == 0 ? na[base] != B->nuse : nb[base] != B->nuse) break;
    Val *X = &V[p->b];
    if (X->fl & VF_CONST) {
      i64 nd = disp + (i64)X->bits;
      if (nd != (i32)nd) break;
      disp = nd;
      base = p->a;
      continue;
    }
    if (idx != NONE) break;
    u32 xi = p->b;
    u8 s2 = 1;
    if (X->def != NONE && ni[xi] == X->nuse) {
      Ins *m = &I[X->def];
      if (m->op == O_BIN && m->dst == xi && m->t == TI && !(m->fl & F_MEM)) {
        Val *ma = &V[m->a], *mb = &V[m->b];
        if (m->sub == B_MUL) {
          Val *c = (mb->fl & VF_CONST) ? mb : (ma->fl & VF_CONST) ? ma : 0;
          u32 o = (mb->fl & VF_CONST) ? m->a : m->b;
          if (c && !(V[o].fl & VF_CONST) && (c->bits == 2 || c->bits == 4 || c->bits == 8)) { xi = o; s2 = (u8)c->bits; }
        } else if (m->sub == B_SHL && (mb->fl & VF_CONST) && mb->bits >= 1 && mb->bits <= 3 && !(ma->fl & VF_CONST)) {
          xi = m->a;
          s2 = (u8)(1u << mb->bits);
        }
      }
    }
    idx = xi;
    sc = s2;
    base = p->a;
  }
  x->a = base;
  x->c = idx;
  x->scale = sc;
  x->disp = (i32)disp;
}

INL int fusable(u32 v, u32 ep, const u32 *lep) {
  Val *X = &w->vals[v];
  return !(X->fl & VF_CONST) && lep[v] == ep && X->def != NONE && w->ins[X->def].op == O_LOAD;
}
static void do_fuse(Ins *x, u32 v, u8 slot, u32 *lep) {
  Ins *L = &w->ins[w->vals[v].def];
  x->fl |= F_MEM;
  x->mslot = slot;
  x->aux = L->a;
  x->aux2 = L->c;
  x->scale = L->scale;
  x->disp = L->disp;
  L->op = O_NOP;
  L->dst = NONE;
  lep[v] = 0;
}

static void prep(void) {
  Val *V = w->vals;
  Ins *I = w->ins;
  u32 n = w->nins, nv = w->nvals, us[40];
  u32 *na = 0, *nb = 0, *ni = 0, *lep = 0;
  if (w->has_mem) { na = tz(4ull * nv); nb = tz(4ull * nv); ni = tz(4ull * nv); lep = tz(4ull * nv); }
  if (!na) {
    for (u32 b = 0; b < w->nblks; b++) {
      Blk *B = &w->blks[b];
      Ins *x = &I[B->last - 1];
      if (x->op == O_BRC && B->last - B->first >= 2) {
        Ins *c = x - 1;
        if (c->op == O_CMP && c->dst == x->a && V[x->a].nuse == 1 && !(isfs(c->t) && c->sub < 2)) { c->fl |= F_FUSE; x->fl |= F_FUSE; }
      }
    }
    return;
  }
  for (u32 i = 0; i < n; i++) {
    Ins *x = &I[i];
    if (x->op == O_LOAD || x->op == O_STORE) na[x->a]++;
  }
  for (u32 i = 0; i < n; i++) {
    Ins *x = &I[i];
    if (x->op == O_PTRADD && V[x->dst].nuse && na[x->dst] == V[x->dst].nuse) { nb[x->a]++; ni[x->b]++; }
  }
  u32 ep = 1;
  for (u32 b = 0; b < w->nblks; b++) {
    Blk *B = &w->blks[b];
    ep++;
    for (u32 i = B->first; i < B->last; i++) {
      Ins *x = &I[i];
      switch (x->op) {
      case O_LOAD:
        fold_addr(x, na, nb, ni);
        if (V[x->dst].nuse == 1 && !x->pf && !x->nx) lep[x->dst] = ep;
        break;
      case O_STORE: {
        fold_addr(x, na, nb, ni);
        Val *S = &V[x->b];
        if (!(S->fl & VF_CONST) && S->nuse == 1 && S->def != NONE && lep[x->b] == ep && !x->nx) {
          Ins *D = &I[S->def];
          if (D->op == O_BIN && D->dst == x->b && D->t == TI && (D->fl & F_MEM) && D->sub != B_SUB && D->sub != B_MUL && D->aux == x->a && D->aux2 == x->c &&
              D->scale == x->scale && D->disp == x->disp) {
            x->fl |= F_RMW;
            x->sub = D->sub;
            x->b = D->a;
            D->op = O_NOP;
            D->dst = NONE;
          }
        }
        ep++;
        break;
      }
      case O_ATOM:
        if (x->sub != A_LOAD) ep++;
        break;
      case O_CALL:
      case O_ICALL:
      case O_SPAWN:
      case O_FENCE:
      case O_SYS:
        ep++;
        break;
      case O_BIN:
        if (!na || x->a == x->b || x->t == TD4) break;
        if (!isvec(x->t) && (x->sub == B_DIV || x->sub == B_REM || x->sub > B_XOR)) break;
        if (isvec(x->t) && x->sub >= B_SHL && x->sub <= B_SAR && w->vals[x->b].type != TI8) break;
        if (fusable(x->b, ep, lep)) { do_fuse(x, x->b, 1, lep); x->b = NONE; }
        else if ((x->sub == B_ADD || x->sub == B_MUL || x->sub == B_AND || x->sub == B_OR || x->sub == B_XOR || x->sub == B_VEQ ||
                  (isivec(x->t) && (x->sub == B_MIN || x->sub == B_MAX))) && fusable(x->a, ep, lep)) { u32 a = x->a; x->a = x->b; do_fuse(x, a, 1, lep); x->b = NONE; }
        if ((x->fl & F_MEM) && x->t == TI) lep[x->dst] = ep;
        break;
      case O_FMA:
        if (!na || x->a == x->b || x->a == x->c || x->b == x->c || x->t == TD4) break;
        if (fusable(x->b, ep, lep)) { do_fuse(x, x->b, 1, lep); x->b = NONE; }
        else if (fusable(x->a, ep, lep)) { u32 a = x->a; x->a = x->b; do_fuse(x, a, 1, lep); x->b = NONE; }
        break;
      case O_CMP:
        if (!na || isfs(x->t) || x->a == x->b) break;
        if (fusable(x->b, ep, lep)) { do_fuse(x, x->b, 1, lep); x->b = NONE; }
        else if (fusable(x->a, ep, lep)) { do_fuse(x, x->a, 0, lep); x->a = NONE; }
        break;
      case O_CAST:
        if (x->sub == K_BSWAP && fusable(x->a, ep, lep)) { do_fuse(x, x->a, 0, lep); x->a = NONE; }
        break;
      case O_BRC:
        if (i > B->first) {
          Ins *c = x - 1;
          if (c->op == O_CMP && c->dst == x->a && V[x->a].nuse == 1 && !(isfs(c->t) && c->sub < 2)) { c->fl |= F_FUSE; x->fl |= F_FUSE; }
        }
        break;
      default: break;
      }
    }
  }
  if (na) {
    u32 *ru = tz(4ull * nv);
    for (u32 i = n; i-- > 0;) {
      Ins *x = &I[i];
      if (x->op == O_NOP) continue;
      if ((x->op == O_PTRADD || (x->op == O_BIN && x->t == TI && x->sub != B_DIV && x->sub != B_REM)) && !ru[x->dst] && V[x->dst].nuse) {
        x->op = O_NOP;
        x->dst = NONE;
        continue;
      }
      u32 k = uses_of(x, us);
      for (u32 j = 0; j < k; j++) ru[us[j]]++;
    }
  }
}

static void regalloc(u32 *order, u32 no, u32 *calls, u32 nc, Clob *oc, u32 noc, u32 *phv, u32 *eh) {
  Val *V = w->vals;
  Ins *I = w->ins;
  u32 until[2][16] __attribute__((aligned(32))) = {{0}};
  u32 owner[2][16];
  u32 ci = 0, oi = 0, spill = 0, csm = 0, vcsm = 0, pool[2] = {g.regs_gp, g.regs_vec};
  for (u32 q = 0; q < no; q++) {
    u32 v = order[q];
    Val *X = &V[v];
    u32 s = X->start, e = X->end;
    u32 cls = (u32)isvec(X->type);
    while (ci < nc && calls[ci] <= s) ci++;
    u32 allowed = pool[cls];
    if (ci < nc && calls[ci] < e) allowed &= cls ? VC_CALLEE : GP_CALLEE;
    if (!cls && noc) {
      while (oi < noc && oc[oi].t <= s) oi++;
      for (u32 j = oi; j < noc && oc[j].t < e; j++) {
        u32 m = oc[j].mask;
        if (oc[j].exv == v && e == oc[j].t + 1) m &= ~(1u << RAX);
        allowed &= ~m;
      }
    }
    __m256i sv = _mm256_set1_epi32((int)s);
    u32 live = (u32)_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpgt_epi32(_mm256_load_si256((const __m256i *)until[cls]), sv))) |
               (u32)_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpgt_epi32(_mm256_load_si256((const __m256i *)(until[cls] + 8)), sv))) << 8;
    u32 freem = allowed & ~live;
    int r = -1;
    if (LIKELY(freem)) {
      if (X->hreg != 0xFF && (X->hpos == e || X->hpos == HP_ALWAYS) && ((freem >> X->hreg) & 1)) r = X->hreg;
      for (u32 t = eh[v], k = 0; r < 0 && t && k < 3; k++) {
        Val *P = &V[t - 1];
        if (P->reg >= 0) { if (isvec(P->type) == (int)cls && ((freem >> P->reg) & 1)) r = P->reg; break; }
        if (P->hreg != 0xFF && P->hpos == P->end && isvec(P->type) == (int)cls && ((freem >> P->hreg) & 1)) { r = P->hreg; break; }
        t = eh[t - 1];
      }
      if (r < 0) {
        int fixed = -1;
        if (X->def != NONE) {
          Ins *x = &I[X->def];
          u32 c0 = NONE, c1 = NONE, c2 = NONE;
          switch (x->op) {
          case O_BIN:
            if (isvec(x->t)) { c0 = x->a; c1 = x->b; }
            else if (x->sub == B_DIV) fixed = RAX;
            else if (x->sub == B_REM) fixed = RDX;
            else { c0 = x->a; if (x->sub != B_SUB && (x->sub < B_SHL || x->sub == B_MIN || x->sub == B_MAX)) c1 = x->b; }
            break;
          case O_PTRADD: c0 = x->a; c1 = x->b; break;
          case O_CAST: if (x->sub == K_ZEXT || x->sub == K_INTTOPTR || x->sub == K_PTRTOINT || x->sub >= K_POPCNT) c0 = x->a; break;
          case O_SEL: c0 = x->c; c1 = x->b; break;
          case O_FMA: c0 = x->c; c1 = x->a; c2 = x->b; break;
          case O_CALL:
          case O_ICALL:
          case O_SPAWN:
          case O_SYS: fixed = cls ? 0 : RAX; break;
          case O_ATOM: if (x->sub == A_CAS || x->sub == A_MIN || x->sub == A_MAX) fixed = cls ? 0 : RAX; break;
          default: break;
          }
          if (c0 != NONE && V[c0].reg >= 0 && ((freem >> V[c0].reg) & 1)) r = V[c0].reg;
          else if (c1 != NONE && V[c1].reg >= 0 && ((freem >> V[c1].reg) & 1)) r = V[c1].reg;
          else if (c2 != NONE && V[c2].reg >= 0 && ((freem >> V[c2].reg) & 1)) r = V[c2].reg;
        } else if (phv[v]) {
          u32 u = phv[v] - 1;
          if (V[u].reg >= 0 && isvec(V[u].type) == (int)cls && ((freem >> V[u].reg) & 1)) r = V[u].reg;
        }
        if (r < 0 && fixed >= 0 && ((freem >> fixed) & 1)) r = fixed;
        if (r < 0) {
          if (cls) r = __builtin_ctz((freem & VC_CALLER) ? (freem & VC_CALLER) : freem);
          else if (freem & GP_CALLER) r = 31 - __builtin_clz(freem & GP_CALLER);
          else r = __builtin_ctz((freem & csm) ? (freem & csm) : freem);
        }
      }
    } else if (allowed) {
      u32 best = NONE, bw = X->wt;
      for (u32 m = allowed; m; m &= m - 1) {
        u32 rr = (u32)__builtin_ctz(m), o = owner[cls][rr];
        if (V[o].wt < bw) { bw = V[o].wt; best = rr; }
      }
      if (best != NONE) {
        Val *O = &V[owner[cls][best]];
        O->reg = -1;
        O->off = spill;
        spill += vslot(O->type);
        r = (int)best;
      }
    }
    if (LIKELY(r >= 0)) {
      X->reg = (i8)r;
      until[cls][r] = e + 1;
      owner[cls][r] = v;
      if (cls) vcsm |= (1u << r) & VC_CALLEE; else csm |= (1u << r) & GP_CALLEE;
    } else {
      X->reg = -1;
      X->off = spill;
      spill += vslot(X->type);
    }
  }
  w->spill = spill;
  w->csmask = csm;
  w->vcsmask = vcsm;
}

static __attribute__((noreturn, noinline)) void undom(u32 u, u32 use_blk, const u32 *rn) {
  u32 s = w->vns[u], e = s == NONE ? 0 : s + 1;
  if (s == NONE) s = w->fname_s, e = s + w->fname_n;
  else while (e < g.srclen && src[e] > 0x20 && src[e] != ',' && src[e] != ')' && src[e] != ':') e++;
  u32 db = NONE;
  Val *X = &w->vals[u];
  if (X->def != NONE) {
    for (u32 i = 0; i < w->nblks; i++)
      if (w->blks[i].first <= X->def && X->def < w->blks[i].last) { db = i; break; }
  } else {
    for (u32 i = 0; i < w->nblks && db == NONE; i++)
      for (u32 j = 0; j < w->blks[i].np; j++)
        if (w->bpar[w->blks[i].pa + j] == u) { db = i; break; }
  }
  char h[320];
  Bw b = {h, h + 310};
  if (db != NONE && w->blks[db].nn) {
    bs(&b, "defined in ");
    if (rn && rn[db] == NONE) bs(&b, "unreachable ");
    bs(&b, "block '");
    bsn(&b, src + w->blks[db].ns, w->blks[db].nn > 24 ? 24 : w->blks[db].nn);
    bs(&b, "'");
    if (use_blk < w->nblks && w->blks[use_blk].nn) {
      if (db == use_blk) bs(&b, " after its use");
      else {
        bs(&b, ", which does not dominate use in block '");
        bsn(&b, src + w->blks[use_blk].ns, w->blks[use_blk].nn > 24 ? 24 : w->blks[use_blk].nn);
        bs(&b, "'; pass as a block param to '");
        bsn(&b, src + w->blks[use_blk].ns, w->blks[use_blk].nn > 24 ? 24 : w->blks[use_blk].nn);
        bs(&b, "' (e.g. ");
        bsn(&b, src + w->blks[use_blk].ns, w->blks[use_blk].nn > 24 ? 24 : w->blks[use_blk].nn);
        bs(&b, "(");
        bsn(&b, src + s, e - s > 24 ? 24 : e - s);
        bs(&b, ": ");
        bs(&b, tname[X->type]);
        bs(&b, "):) or define in a dominating block");
      }
    } else {
      bs(&b, ", which does not dominate all uses; pass as a block param or define in a dominating block");
    }
  } else {
    bs(&b, "value does not dominate all uses; pass as a block param or define in a dominating block");
  }
  *b.p = 0;
  fail_ex("use_not_dominated", s, e, "def on every path from entry", 0, h);
}

static void analyze(void) {
  Val *V = w->vals;
  Ins *I = w->ins;
  Blk *B = w->blks;
  u32 nb = w->nblks, nv = w->nvals, s2[2];
  u32 *rpo = TA(u32, nb), *post = TA(u32, nb), *stk = TA(u32, nb), *rn = TA(u32, nb);
  u8 *it = tz(nb), *seen = tz(nb);
  u32 nr = 0, sp = 0;
  stk[sp++] = 0;
  seen[0] = 1;
  while (sp) {
    u32 b = stk[sp - 1], ns = succs(b, s2);
    if (it[b] < ns) {
      u32 nx = s2[ns - 1 - it[b]++];
      if (!seen[nx]) { seen[nx] = 1; stk[sp++] = nx; }
    } else { post[nr++] = b; sp--; }
  }
  for (u32 i = 0; i < nb; i++) rn[i] = NONE;
  for (u32 i = 0; i < nr; i++) { rpo[i] = post[nr - 1 - i]; rn[rpo[i]] = i; }
  w->rpo = rpo;
  w->rn = rn;
  w->nr = nr;

  u32 *hdr = TA(u32, nb), *bend = TA(u32, nb);
  u32 p = 0;
  for (u32 k = 0; k < nr; k++) {
    Blk *bb = &B[rpo[k]];
    hdr[rpo[k]] = p;
    p += 4 * (bb->last - bb->first) + 4;
    bend[rpo[k]] = p - 4;
  }

  u32 *pre = 0, *sz = 0;
  u32 *bh = TA(u32, nr + 1), *be = TA(u32, nr + 1), nbe = 0;
  i32 *dd = tz(4ull * (nr + 2));
  u8 *cold = 0;
  if (nr > 1) {
    u32 *pc = tz(4ull * (nr + 2)), *idom = TA(u32, nr), *nxt = TA(u32, nr);
    int anyprob = 0;
    for (u32 k = 0; k < nr; k++) {
      u32 ns = succs(rpo[k], s2);
      for (u32 j = 0; j < ns; j++) {
        u32 t = rn[s2[j]];
        pc[t + 1]++;
        if (t <= k) { bh[nbe] = hdr[s2[j]]; be[nbe++] = bend[rpo[k]]; dd[t]++; dd[k + 1]--; if (nbe > nr) die("internal", "be"); }
      }
      Ins *tm = &I[B[rpo[k]].last - 1];
      if (tm->op == O_BRC && tm->sub != 128) anyprob = 1;
    }
    for (u32 k = 0; k < nr; k++) pc[k + 1] += pc[k];
    u32 *pl = TA(u32, pc[nr] + 1), *fill = tz(4ull * nr);
    for (u32 k = 0; k < nr; k++) {
      u32 ns = succs(rpo[k], s2);
      for (u32 j = 0; j < ns; j++) { u32 t = rn[s2[j]]; pl[pc[t] + fill[t]++] = k; }
    }
    for (u32 k = 1; k < nr; k++) idom[k] = NONE;
    idom[0] = 0;
    for (int changed = 1; changed;) {
      changed = 0;
      for (u32 k = 1; k < nr; k++) {
        u32 nd = NONE;
        for (u32 j = pc[k]; j < pc[k + 1]; j++) {
          u32 q = pl[j];
          if (idom[q] == NONE) continue;
          if (nd == NONE) nd = q;
          else {
            u32 a = q, b = nd;
            while (a != b) { while (a > b) a = idom[a]; while (b > a) b = idom[b]; }
            nd = a;
          }
        }
        if (idom[k] != nd) { idom[k] = nd; changed = 1; }
      }
    }
    pre = TA(u32, nr);
    sz = TA(u32, nr);
    for (u32 k = 0; k < nr; k++) sz[k] = 1;
    for (u32 k = nr; k-- > 1;) sz[idom[k]] += sz[k];
    pre[0] = 0;
    nxt[0] = 1;
    for (u32 k = 1; k < nr; k++) { pre[k] = nxt[idom[k]]; nxt[idom[k]] += sz[k]; nxt[k] = pre[k] + 1; }
    if (anyprob) {
      cold = TA(u8, nr);
      memset(cold, 1, nr);
      cold[0] = 0;
      for (u32 k = 0; k < nr; k++) {
        if (cold[k]) continue;
        Ins *tm = &I[B[rpo[k]].last - 1];
        if (tm->op == O_BR) cold[rn[w->edges[tm->aux].blk]] = 0;
        else if (tm->op == O_BRC) {
          if (tm->sub > 25) cold[rn[w->edges[tm->aux].blk]] = 0;
          if (tm->sub < 230) cold[rn[w->edges[tm->aux2].blk]] = 0;
        }
      }
    }
  }
  u32 *lay = TA(u32, nr);
  if (cold) {
    u32 n = 0;
    for (u32 k = 0; k < nr; k++) if (!cold[k]) lay[n++] = rpo[k];
    for (u32 k = 0; k < nr; k++) if (cold[k]) lay[n++] = rpo[k];
  } else memcpy(lay, rpo, 4ull * nr);
  w->lay = lay;

  u32 *order = TA(u32, nv + 1), *calls = TA(u32, w->nins + 1), *phv = tz(8ull * nv), *eh = phv + nv;
  Clob *oc = TA(Clob, w->nins + 1);
  u32 no = 0, nc = 0, noc = 0;
  u32 ni = 0, nvv = 0;
  for (u32 i = 0; i < w->np; i++) {
    Val *X = &V[w->pids[i]];
    X->start = X->end = 2;
    X->off = 0;
    X->hreg = isvec(X->type) ? (u8)nvv++ : int_arg_regs[ni++];
    X->hpos = HP_ALWAYS;
    order[no++] = w->pids[i];
  }
#define USE(u_) do { \
    u32 uu = (u_); \
    Val *X = &V[uu]; \
    if (!(X->fl & VF_CONST)) { \
      if (UNLIKELY(X->start == 0 || (X->off == k ? X->start >= pos : !(pre[X->off] <= pre[k] && pre[k] < pre[X->off] + sz[X->off])))) undom(uu, b, rn); \
      X->end = pos; \
      X->wt += wgt; \
    } \
  } while (0)
  i32 depth = 0;
  for (u32 k = 0; k < nr; k++) {
    u32 b = rpo[k];
    Blk *bb = &B[b];
    depth += dd[k];
    u32 wgt = 1u << (depth > 4 ? 12 : 3 * depth);
    for (u32 j = 0; j < bb->np; j++) {
      u32 pv = w->bpar[bb->pa + j];
      Val *X = &V[pv];
      X->start = X->end = hdr[b] + 2;
      X->wt += wgt;
      X->off = k;
      order[no++] = pv;
      if (bb->hedge != NONE) {
        u32 a = w->xargs[w->edges[bb->hedge].xa + j];
        if (!(V[a].fl & VF_CONST)) phv[pv] = a + 1;
      }
    }
    u32 pos = hdr[b];
    for (u32 i = bb->first; i < bb->last; i++) {
      Ins *x = &I[i];
      pos += 4;
      switch (x->op) {
      case O_NOP: continue;
      case O_SPAWN:
        USE(x->a);
        USE(x->b);
        USE(x->c);
        V[x->a].hreg = RSI; V[x->a].hpos = pos;
        V[x->b].hreg = RAX; V[x->b].hpos = pos;
        V[x->c].hreg = R10; V[x->c].hpos = pos;
        oc[noc++] = (Clob){pos + 1, (1u << RAX) | (1u << RCX) | (1u << RDX) | (1u << RSI) | (1u << RDI) | (1u << R10), NONE};
        break;
      case O_ICALL:
        USE(x->a);
        V[x->a].hreg = RAX;
        V[x->a].hpos = pos;
      /* fallthrough */
      case O_CALL: {
        calls[nc++] = pos + 1;
        u32 gi = 0, vi = 0;
        for (u32 j = 0; j < x->nx; j++) {
          u32 a = w->xargs[x->xa + j];
          USE(a);
          Val *Y = &V[a];
          Y->hreg = isvec(Y->type) ? (u8)vi++ : int_arg_regs[gi++];
          Y->hpos = pos;
        }
        break;
      }
      case O_SYS: {
        u32 m = (1u << RAX) | (1u << RCX);
        for (u32 j = 0; j < x->nx; j++) {
          u32 a = w->xargs[x->xa + j];
          USE(a);
          V[a].hreg = sys_regs[j];
          V[a].hpos = pos;
          m |= 1u << sys_regs[j];
        }
        oc[noc++] = (Clob){pos + 1, m, NONE};
        break;
      }
      case O_BRC: {
        if (!(x->fl & F_FUSE)) USE(x->a);
        Edge *E = &w->edges[x->aux2];
        Blk *t = &B[E->blk];
        for (u32 j = 0; j < E->na; j++) { u32 a = w->xargs[E->xa + j]; USE(a); eh[a] = w->bpar[t->pa + j] + 1; }
        if (t->hedge == NONE) t->hedge = x->aux2;
      }
      /* fallthrough */
      case O_BR: {
        Edge *E = &w->edges[x->aux];
        Blk *t = &B[E->blk];
        for (u32 j = 0; j < E->na; j++) { u32 a = w->xargs[E->xa + j]; USE(a); eh[a] = w->bpar[t->pa + j] + 1; }
        if (t->hedge == NONE) t->hedge = x->aux;
        continue;
      }
      case O_RET:
        if (x->a != NONE) { USE(x->a); V[x->a].hreg = 0; V[x->a].hpos = pos; }
        continue;
      case O_ATOM:
        if (x->sub == A_CAS) oc[noc++] = (Clob){pos - 1, 1u << RAX, x->b};
        else if (x->sub == A_MIN || x->sub == A_MAX || (x->sub == A_ADD && x->t == TF32)) oc[noc++] = (Clob){pos - 1, 1u << RAX, NONE};
        goto plain;
      case O_BIN:
        if (!isvec(x->t) && (x->sub == B_DIV || x->sub == B_REM)) oc[noc++] = (Clob){pos - 1, (1u << RAX) | (1u << RDX), x->a == x->b ? NONE : x->a};
      /* fallthrough */
      default:
      plain:
        if (x->a != NONE) USE(x->a);
        if (x->b != NONE) USE(x->b);
        if (x->c != NONE) USE(x->c);
        if (x->fl & F_MEM) {
          USE(x->aux);
          if (x->aux2 != NONE) USE(x->aux2);
        }
        break;
      }
      if (x->dst != NONE && !(x->fl & F_FUSE)) {
        Val *X = &V[x->dst];
        X->start = X->end = pos + 2;
        X->wt += wgt;
        X->off = k;
        order[no++] = x->dst;
      }
    }
  }
#undef USE
  if (nbe) {
    for (u32 i = 1; i < nbe; i++) {
      u32 h = bh[i], e = be[i], j = i;
      while (j && bh[j - 1] > h) { bh[j] = bh[j - 1]; be[j] = be[j - 1]; j--; }
      bh[j] = h;
      be[j] = e;
    }
    for (u32 j = nbe; j-- > 0;)
      for (u32 k = j + 1; k < nbe && bh[k] <= be[j]; k++)
        if (be[k] > be[j]) be[j] = be[k];
    for (u32 q = 0; q < no; q++) {
      Val *X = &V[order[q]];
      if (X->start >= bh[nbe - 1]) continue;
      for (u32 j = 0; j < nbe && bh[j] <= X->end; j++)
        if (bh[j] > X->start && be[j] > X->end) X->end = be[j];
    }
  }
  regalloc(order, no, calls, nc, oc, noc, phv, eh);
}

INL u32 coff(void) { return (u32)(cp - w->fbuf); }
INL void e8(u8 v) { *cp++ = v; }
INL void e32(u32 v) { __builtin_memcpy(cp, &v, 4); cp += 4; }
INL void e64(u64 v) { __builtin_memcpy(cp, &v, 8); cp += 8; }
INL Rm RR(u8 r) { return (Rm){0, (i8)r, -1, 1, M_REG}; }
INL Rm MB(u8 base, i32 disp) { return (Rm){disp, (i8)base, -1, 1, M_MEM}; }
INL Rm SL(u32 off) { return MB(RSP, (i32)(off + w->spadj)); }

static void modrm(u8 reg, Rm m) {
  reg &= 7;
  if (m.k == M_REG) { e8((u8)(0xC0 | reg << 3 | (m.base & 7))); return; }
  if (m.k == M_RIP) {
    e8((u8)(reg << 3 | 5));
    if (m.base == -3) {
      static const u32 table[][8] = {{0,4,8,12,16,20,24,28}, {16,20,24,28}, {15,15,15,15,15,15,15,15}};
      *PUSH(w->fsr, w->nfsr, w->cfsr) = (StrRef){coff(), sizeof table[0], (const u8 *)table[m.disp], 1};
    } else if (m.base == -2) *PUSH(w->fsr, w->nfsr, w->cfsr) = (StrRef){coff(), w->fstrs[m.disp].n, w->fstrs[m.disp].p, w->fstrs[m.disp].raw};
    else *PUSH(w->pfix, w->npfix, w->cpfix) = (PoolFix){coff(), (u32)m.disp};
    e32(0);
    return;
  }
  u8 b = (u8)(m.base & 7);
  int mod = m.disp == 0 && b != 5 ? 0 : m.disp == (i8)m.disp ? 1 : 2;
  if (m.idx >= 0 || b == 4) {
    e8((u8)(mod << 6 | reg << 3 | 4));
    u8 sc = m.sc == 8 ? 3 : m.sc == 4 ? 2 : m.sc == 2 ? 1 : 0;
    e8((u8)(sc << 6 | ((m.idx >= 0 ? m.idx : 4) & 7) << 3 | b));
  } else e8((u8)(mod << 6 | reg << 3 | b));
  if (mod == 1) e8((u8)m.disp);
  else if (mod == 2) e32((u32)m.disp);
}
static void rx(int W, u32 opc, u8 reg, Rm m) {
  u8 rex = (u8)(0x40 | (W ? 8 : 0) | ((reg >> 3) & 1) << 2 | ((m.k == M_MEM && m.idx >= 8) ? 2 : 0) | ((m.k != M_RIP && m.base >= 8) ? 1 : 0));
  if (rex != 0x40) e8(rex);
  if (opc & 0x100) e8(0x0F);
  e8((u8)opc);
  modrm(reg, m);
}
static void rx8(u32 opc, u8 reg, Rm m) {
  e8((u8)(0x40 | ((reg >> 3) & 1) << 2 | ((m.k == M_MEM && m.idx >= 8) ? 2 : 0) | ((m.k != M_RIP && m.base >= 8) ? 1 : 0)));
  if (opc & 0x100) e8(0x0F);
  e8((u8)opc);
  modrm(reg, m);
}
static void vx(u8 pp, u8 map, u8 W, u8 L, u8 vvvv, u8 opc, u8 reg, Rm m) {
  u8 R = (reg >> 3) & 1, X = m.k == M_MEM && m.idx >= 8, B = m.k != M_RIP && m.base >= 8;
  if (map == 1 && !W && !X && !B) {
    e8(0xC5);
    e8((u8)((!R) << 7 | (~vvvv & 15) << 3 | L << 2 | pp));
  } else {
    e8(0xC4);
    e8((u8)((!R) << 7 | (!X) << 6 | (!B) << 5 | map));
    e8((u8)(W << 7 | (~vvvv & 15) << 3 | L << 2 | pp));
  }
  e8(opc);
  modrm(reg, m);
}
static void movimm(u8 r, u64 v) {
  if (v == 0) rx(0, 0x31, r, RR(r));
  else if (v <= 0xFFFFFFFFull) { if (r >= 8) e8(0x41); e8((u8)(0xB8 + (r & 7))); e32((u32)v); }
  else if ((i64)v == (i32)v) { rx(1, 0xC7, 0, RR(r)); e32((u32)v); }
  else { e8((u8)(0x48 | (r >> 3))); e8((u8)(0xB8 + (r & 7))); e64(v); }
}
static void alu_ri(u8 dg, Rm d, i32 imm) {
  if (imm == (i8)imm) { rx(1, 0x83, dg, d); e8((u8)imm); }
  else { rx(1, 0x81, dg, d); e32((u32)imm); }
}
INL void rr3(u8 opc, u8 reg, u8 rm) {
  u32 v = (0x48u | (u32)(reg >> 3) << 2 | (rm >> 3)) | (u32)opc << 8 | (0xC0u | (u32)(reg & 7) << 3 | (rm & 7)) << 16;
  __builtin_memcpy(cp, &v, 4);
  cp += 3;
}
INL void ri8(u8 dg, u8 rm, i8 imm) {
  u32 v = (0x48u | (rm >> 3)) | 0x8300u | (0xC0u | (u32)dg << 3 | (rm & 7)) << 16 | (u32)(u8)imm << 24;
  __builtin_memcpy(cp, &v, 4);
  cp += 4;
}
INL void push_r(u8 r) { if (r >= 8) e8(0x41); e8((u8)(0x50 + (r & 7))); }
INL void pop_r(u8 r) { if (r >= 8) e8(0x41); e8((u8)(0x58 + (r & 7))); }
static void vld(u8 r, Rm m, u8 t) {
  if (m.k == M_REG) { if (m.base != (i8)r) vx(0, 1, 0, is256(t), 0, 0x28, r, m); }
  else if (is256(t)) vx(0, 1, 0, 1, 0, 0x10, r, m);
  else vx(vpp(t), 1, 0, 0, 0, 0x10, r, m);
}
static void vst(Rm m, u8 r, u8 t) {
  if (is256(t)) vx(0, 1, 0, 1, 0, 0x11, r, m);
  else vx(vpp(t), 1, 0, 0, 0, 0x11, r, m);
}
static u32 pool_get(u64 bits) {
  for (u32 i = w->npool > 16 ? w->npool - 16 : 0; i < w->npool; i++)
    if (w->pool[i].bits == bits) return i;
  *PUSH(w->pool, w->npool, w->cpool) = (PoolE){bits, 0, 8};
  return w->npool - 1;
}

static u32 new_label(void) {
  if (UNLIKELY(w->nlabels == w->clabels)) {
    u32 c = w->clabels;
    w->labels = grow_(w->labels, &w->clabels, 4);
    w->lorder = grow_(w->lorder, &c, 4);
  }
  w->labels[w->nlabels] = NONE;
  return w->nlabels++;
}
INL void bind(u32 l) { w->labels[l] = coff(); w->lorder[w->nbound++] = l; }
static void jmp_l(u32 l) { *PUSH(w->brs, w->nbrs, w->cbrs) = (Br){coff(), l, 0xFF, 0}; e8(0xE9); e32(0); }
static void jcc_l(u8 cc, u32 l) { *PUSH(w->brs, w->nbrs, w->cbrs) = (Br){coff(), l, cc, 0}; e8(0x0F); e8((u8)(0x80 | cc)); e32(0); }

enum { OD_REG, OD_SLOT, OD_IMM, OD_MEM };
typedef struct { u8 k, r; u32 off; u64 imm; Rm m; } Od;

static u32 cur_opmask(int vec) {
  const Ins *x = &w->ins[w->cur];
  u32 us[40], m = 0, n = uses_of(x, us);
  if (x->fl & F_FUSE && x->op == O_BRC) n += uses_of(x - 1, us + n);
  for (u32 i = 0; i < n; i++) {
    Val *X = &w->vals[us[i]];
    if (!(X->fl & VF_CONST) && X->reg >= 0 && isvec(X->type) == vec) m |= 1u << X->reg;
  }
  if (x->dst != NONE && w->vals[x->dst].reg >= 0 && isvec(w->vals[x->dst].type) == vec) m |= 1u << w->vals[x->dst].reg;
  return m;
}
static u8 tmp_gp(void) {
  if (!(w->tmpmask & (1u << R11))) { w->tmpmask |= 1u << R11; return R11; }
  u32 busy = cur_opmask(0) | w->tmpmask | (1u << RSP);
  for (int i = 0; i < 14; i++) {
    u8 r = gp_order[i];
    if (!((busy >> r) & 1)) {
      push_r(r);
      w->spadj += 8;
      w->tmpregs[w->tmpn++] = r;
      w->tmpmask |= 1u << r;
      return r;
    }
  }
  die("internal", "tmp_gp");
}
static u8 tmp_vec2(void) {
  u32 busy = cur_opmask(1) | (1u << VTMP);
  for (u32 i = 0; i < w->tmpn; i++) if (w->tmpregs[i] & 0x80) busy |= 1u << (w->tmpregs[i] & 15);
  for (u8 r = 0; r < 15; r++)
    if (!((busy >> r) & 1)) {
      rx(1, 0x8D, RSP, MB(RSP, -32));
      vx(0, 1, 0, 1, 0, 0x11, r, MB(RSP, 0));
      w->spadj += 32;
      w->tmpregs[w->tmpn++] = (u32)r | 0x80;
      return r;
    }
  die("internal", "tmp_vec2");
}
static void tmp_end(void) {
  while (w->tmpn) {
    u32 r = w->tmpregs[--w->tmpn];
    if (r & 0x80) {
      vx(0, 1, 0, 1, 0, 0x10, (u8)(r & 15), MB(RSP, 0));
      rx(1, 0x8D, RSP, MB(RSP, 32));
      w->spadj -= 32;
    } else { pop_r((u8)r); w->spadj -= 8; }
  }
  w->tmpmask = 0;
}

static Od god(u32 v) {
  Val *X = &w->vals[v];
  Od o = {0};
  if (X->fl & VF_CONST) { o.k = OD_IMM; o.imm = X->bits; }
  else if (X->reg >= 0) { o.k = OD_REG; o.r = (u8)X->reg; }
  else { o.k = OD_SLOT; o.off = X->off; }
  return o;
}
INL Rm orm(Od o) { return o.k == OD_REG ? RR(o.r) : o.k == OD_SLOT ? SL(o.off) : o.m; }
static u8 greg(u32 v) {
  Val *X = &w->vals[v];
  if (!(X->fl & VF_CONST) && X->reg >= 0) return (u8)X->reg;
  u8 r = tmp_gp();
  if (X->fl & VF_CONST) movimm(r, X->bits); else rx(1, 0x8B, r, SL(X->off));
  return r;
}
static u32 f32_to_f16(u32 f) {
  u32 s = (f >> 16) & 0x8000, e = (f >> 23) & 0xff, m = f & 0x7fffff;
  if (e == 0xff) return s | 0x7c00 | (m ? 0x200 | (m >> 13) : 0);
  i32 ee = (i32)e - 112;
  if (ee >= 31) return s | 0x7c00;
  if (ee <= 0) {
    if (ee < -10) return s;
    m |= 0x800000;
    u32 sh = (u32)(14 - ee), r = m >> sh, rem = m & ((1u << sh) - 1), half = 1u << (sh - 1);
    return s | (r + (rem > half || (rem == half && (r & 1))));
  }
  u32 r = ((u32)ee << 10) | (m >> 13), rem = m & 0x1fff;
  return s | (r + (rem > 0x1000 || (rem == 0x1000 && (r & 1))));
}
static Rm mem_of(const Ins *x, u32 base, u32 idx) {
  u8 b = greg(base);
  i8 ix = idx != NONE ? (i8)greg(idx) : -1;
  return (Rm){x->disp, (i8)b, ix, x->scale, M_MEM};
}
static Od mem_od(const Ins *x) {
  Od o = {0};
  o.k = OD_MEM;
  o.m = mem_of(x, x->aux, x->aux2);
  return o;
}
INL u8 gdst(Val *D) { return D->reg >= 0 ? (u8)D->reg : tmp_gp(); }
INL void gdst_end(Val *D, u8 T) {
  if (D->reg < 0) rx(1, 0x89, T, SL(D->off));
  else if (D->reg != (i8)T) rx(1, 0x8B, (u8)D->reg, RR(T));
}
static Rm vrm(Od o) {
  if (o.k == OD_IMM) return (Rm){(i32)pool_get(o.imm), -1, -1, 1, M_RIP};
  return orm(o);
}
static void vload_od(u8 r, Od o, u8 t) {
  if (o.k == OD_IMM && o.imm == 0) vx(0, 1, 0, 0, r, 0x57, r, RR(r));
  else vld(r, vrm(o), t);
}
INL void vdst_end(Val *D, u8 T, u8 t) { if (D->reg < 0) vst(SL(D->off), T, t); }

static Loc vloc(u32 v) {
  Val *X = &w->vals[v];
  Loc l = {0};
  l.vec = (u8)isvec(X->type);
  l.t = X->type;
  if (X->fl & VF_CONST) { l.k = L_IMM; l.bits = X->bits; }
  else if (X->reg >= 0) { l.k = L_REG; l.r = X->reg; }
  else { l.k = L_MEM; l.off = (i32)X->off; }
  return l;
}
INL Loc rloc(u8 r, u8 t) { return (Loc){L_REG, (u8)isvec(t), t, (i8)r, 0, 0}; }
INL int same_loc(Loc a, Loc b) { return a.k == b.k && a.vec == b.vec && (a.k == L_REG ? a.r == b.r : a.k == L_MEM ? a.off == b.off : 0); }

static void imm_store(Rm m, u64 v, int bytes8) {
  if (!bytes8) { rx(0, 0xC7, 0, m); e32((u32)v); return; }
  if ((i64)v == (i32)v) { rx(1, 0xC7, 0, m); e32((u32)v); return; }
  rx(0, 0xC7, 0, m);
  e32((u32)v);
  m.disp += 4;
  rx(0, 0xC7, 0, m);
  e32((u32)(v >> 32));
}
static void move1(Loc d, Loc s) {
  if (!d.vec) {
    if (d.k == L_REG) {
      if (s.k == L_REG) rx(1, 0x8B, (u8)d.r, RR((u8)s.r));
      else if (s.k == L_MEM) rx(1, 0x8B, (u8)d.r, SL((u32)s.off));
      else movimm((u8)d.r, s.bits);
    } else if (s.k == L_REG) rx(1, 0x89, (u8)s.r, SL((u32)d.off));
    else if (s.k == L_IMM) imm_store(SL((u32)d.off), s.bits, 1);
    else { rx(0, 0xFF, 6, SL((u32)s.off)); rx(0, 0x8F, 0, SL((u32)d.off)); }
    return;
  }
  u8 t = d.t;
  if (d.k == L_REG) {
    if (s.k == L_REG) vld((u8)d.r, RR((u8)s.r), t);
    else if (s.k == L_MEM) vld((u8)d.r, SL((u32)s.off), t);
    else if (s.bits == 0) vx(0, 1, 0, 0, (u8)d.r, 0x57, (u8)d.r, RR((u8)d.r));
    else vld((u8)d.r, (Rm){(i32)pool_get(s.bits), -1, -1, 1, M_RIP}, t);
  } else if (s.k == L_REG) vst(SL((u32)d.off), (u8)s.r, t);
  else if (s.k == L_IMM && vslot(t) > 8) { for (u32 k = 0; k < vslot(t); k += 8) imm_store(SL((u32)d.off + k), s.bits, 1); }
  else if (s.k == L_IMM) imm_store(SL((u32)d.off), s.bits, t == TF);
  else
    for (u32 k = 0; k < vslot(t); k += 8) { rx(0, 0xFF, 6, SL((u32)s.off + k)); rx(0, 0x8F, 0, SL((u32)d.off + k)); }
}
static void par_move(Loc *d, Loc *s, u32 n) {
  while (n) {
    int prog = 0;
    for (u32 i = 0; i < n;) {
      int blocked = 0;
      for (u32 k = 0; k < n; k++) if (k != i && same_loc(s[k], d[i])) { blocked = 1; break; }
      if (blocked) { i++; continue; }
      move1(d[i], s[i]);
      d[i] = d[n - 1];
      s[i] = s[n - 1];
      n--;
      prog = 1;
    }
    if (prog) continue;
    Loc t = rloc(d[0].vec ? VTMP : R11, s[0].t), s0 = s[0];
    move1(t, s0);
    for (u32 k = 0; k < n; k++) if (same_loc(s[k], s0)) { u8 ty = s[k].t; s[k] = t; s[k].t = ty; }
  }
}
static u32 pm_add(Loc *d, Loc *s, u32 n, Loc dd, Loc ss) {
  if (same_loc(dd, ss)) return n;
  d[n] = dd;
  s[n] = ss;
  return n + 1;
}
static u32 edge_moves(const Edge *E, Loc *d, Loc *s) {
  const Blk *B = &w->blks[E->blk];
  u32 n = 0;
  for (u32 j = 0; j < E->na; j++) n = pm_add(d, s, n, vloc(w->bpar[B->pa + j]), vloc(w->xargs[E->xa + j]));
  return n;
}

static const u8 alu_rm[] = {[B_ADD] = 0x03, [B_SUB] = 0x2B, [B_AND] = 0x23, [B_OR] = 0x0B, [B_XOR] = 0x33};
static const u8 alu_dg[] = {[B_ADD] = 0, [B_SUB] = 5, [B_AND] = 4, [B_OR] = 1, [B_XOR] = 6};
static u64 fold_int(u8 sub, u64 a, u64 b) {
  switch (sub) {
  case B_ADD: return a + b;
  case B_SUB: return a - b;
  case B_MUL: return a * b;
  case B_AND: return a & b;
  case B_OR: return a | b;
  case B_XOR: return a ^ b;
  case B_SHL: return a << (b & 63);
  case B_SHR: return a >> (b & 63);
  default: return (u64)((i64)a >> (b & 63));
  }
}
static void alu_apply(u8 sub, u8 T, Od B) {
  if (B.k == OD_IMM) {
    i64 v = (i64)B.imm;
    if (v == (i32)v) {
      if (sub == B_MUL) {
        if (v == (i8)v) { rx(1, 0x6B, T, RR(T)); e8((u8)v); } else { rx(1, 0x69, T, RR(T)); e32((u32)v); }
      } else alu_ri(alu_dg[sub], RR(T), (i32)v);
      return;
    }
    u8 r = tmp_gp();
    movimm(r, B.imm);
    B.k = OD_REG;
    B.r = r;
  }
  if (sub == B_MUL) rx(1, 0x1AF, T, orm(B)); else rx(1, alu_rm[sub], T, orm(B));
}
INL void gload_od(u8 T, Od A) {
  if (A.k == OD_IMM) movimm(T, A.imm);
  else if (A.k != OD_REG) rx(1, 0x8B, T, orm(A));
  else if (A.r != T) rr3(0x8B, T, A.r);
}

static void bin_int(Ins *x) {
  Val *D = &w->vals[x->dst], *A0 = &w->vals[x->a];
  u8 sub = x->sub;
  if (LIKELY(!(x->fl & F_MEM) && D->reg >= 0 && A0->reg >= 0 && sub != B_MUL)) {
    Val *B0 = &w->vals[x->b];
    u8 T = (u8)D->reg, a = (u8)A0->reg;
    if (B0->fl & VF_CONST) {
      i64 bi = (i64)B0->bits;
      if (bi == (i8)bi && T == a) { ri8(alu_dg[sub], T, (i8)bi); return; }
    } else if (B0->reg >= 0) {
      u8 b = (u8)B0->reg;
      if (T == a) { rr3(alu_rm[sub], T, b); return; }
      if (T != b && sub != B_ADD) { rr3(0x8B, T, a); rr3(alu_rm[sub], T, b); return; }
      if (T == b && sub != B_SUB) { rr3(alu_rm[sub], T, a); return; }
    }
  }
  Od A = god(x->a), B = (x->fl & F_MEM) ? mem_od(x) : god(x->b);
  if (A.k == OD_IMM && B.k == OD_IMM) {
    u8 T = gdst(D);
    movimm(T, fold_int(sub, A.imm, B.imm));
    gdst_end(D, T);
    return;
  }
  if (A.k == OD_IMM && sub != B_SUB) { Od t = A; A = B; B = t; }
  if (sub == B_SUB && B.k == OD_IMM) { sub = B_ADD; B.imm = (u64)0 - B.imm; }
  if (A.k == OD_MEM) { u8 r = tmp_gp(); rx(1, 0x8B, r, A.m); A.k = OD_REG; A.r = r; }
  u8 T = gdst(D);
  int a_is_T = A.k == OD_REG && A.r == T;
  int b_uses_T = (B.k == OD_REG && B.r == T) || (B.k == OD_MEM && (B.m.base == (i8)T || B.m.idx == (i8)T));
  if (b_uses_T && !a_is_T) {
    if (B.k == OD_REG && sub != B_SUB) { Od t = A; A = B; B = t; a_is_T = 1; }
    else if (B.k == OD_REG) {
      rx(1, 0xF7, 3, RR(T));
      alu_apply(B_ADD, T, A);
      gdst_end(D, T);
      return;
    } else T = tmp_gp();
  }
  i64 bi = (i64)B.imm;
  int bfit = B.k == OD_IMM && bi == (i32)bi;
  if (sub == B_MUL && bfit) {
    if (A.k == OD_REG && (bi == 3 || bi == 5 || bi == 9)) rx(1, 0x8D, T, (Rm){0, (i8)A.r, (i8)A.r, (u8)(bi - 1), M_MEM});
    else if (bi > 0 && !(bi & (bi - 1))) {
      gload_od(T, A);
      if (bi > 1) { rx(1, 0xC1, 4, RR(T)); e8((u8)__builtin_ctzll((u64)bi)); }
    } else if (bi == (i8)bi) { rx(1, 0x6B, T, orm(A)); e8((u8)bi); }
    else { rx(1, 0x69, T, orm(A)); e32((u32)bi); }
    gdst_end(D, T);
    return;
  }
  if (!a_is_T) {
    if (sub == B_ADD && A.k == OD_REG && B.k == OD_REG) { rx(1, 0x8D, T, (Rm){0, (i8)A.r, (i8)B.r, 1, M_MEM}); gdst_end(D, T); return; }
    if (sub == B_ADD && A.k == OD_REG && bfit) { rx(1, 0x8D, T, MB(A.r, (i32)bi)); gdst_end(D, T); return; }
    gload_od(T, A);
  }
  alu_apply(sub, T, B);
  gdst_end(D, T);
}

static void bin_shift(Ins *x) {
  static const u8 dg[] = {[B_SHL] = 4, [B_SHR] = 5, [B_SAR] = 7}, pp[] = {[B_SHL] = 1, [B_SHR] = 3, [B_SAR] = 2};
  Val *D = &w->vals[x->dst];
  Od A = god(x->a), B = god(x->b);
  if (A.k == OD_IMM && B.k == OD_IMM) {
    u8 T = gdst(D);
    movimm(T, fold_int(x->sub, A.imm, B.imm));
    gdst_end(D, T);
    return;
  }
  if (B.k == OD_IMM) {
    u8 T = gdst(D), c = (u8)(B.imm & 63);
    gload_od(T, A);
    if (c) { rx(1, 0xC1, dg[x->sub], RR(T)); e8(c); }
    gdst_end(D, T);
    return;
  }
  u8 cnt = greg(x->b), T = gdst(D);
  if (A.k == OD_IMM) {
    u8 r = T != cnt ? T : tmp_gp();
    movimm(r, A.imm);
    A.k = OD_REG;
    A.r = r;
  }
  vx(pp[x->sub], 2, 1, 0, cnt, 0xF7, T, orm(A));
  gdst_end(D, T);
}

static void bin_div(Ins *x) {
  Val *D = &w->vals[x->dst];
  Od A = god(x->a), B = god(x->b);
  ASSERT(!(A.k == OD_REG && (A.r == RDX)) && !(B.k == OD_REG && (B.r == RAX || B.r == RDX)), "div regs");
  gload_od(RAX, A);
  u8 dg = x->fl & F_UNS ? 6 : 7;
  if (dg == 6) rx(0, 0x31, RDX, RR(RDX));
  else { e8(0x48); e8(0x99); }
  if (B.k == OD_IMM) { u8 r = tmp_gp(); movimm(r, B.imm); rx(1, 0xF7, dg, RR(r)); }
  else rx(1, 0xF7, dg, orm(B));
  gdst_end(D, x->sub == B_DIV ? RAX : RDX);
}

static u32 fold32(u8 sub, u32 a, u32 b) {
  switch (sub) {
  case B_ADD: return a + b;
  case B_SUB: return a - b;
  case B_MUL: return a * b;
  case B_AND: return a & b;
  case B_OR: return a | b;
  case B_XOR: return a ^ b;
  case B_SHL: return a << (b & 31);
  case B_SHR: return a >> (b & 31);
  default: return (u32)((i32)a >> (b & 31));
  }
}
static void gload32(u8 T, Od A) {
  if (A.k == OD_IMM) movimm(T, (u32)A.imm);
  else if (A.k != OD_REG || A.r != T) rx(0, 0x8B, T, orm(A));
}
static void alu32(u8 sub, u8 T, Od B) {
  if (B.k == OD_IMM) {
    i32 v = (i32)(u32)B.imm;
    if (sub == B_MUL) { if (v == (i8)v) { rx(0, 0x6B, T, RR(T)); e8((u8)v); } else { rx(0, 0x69, T, RR(T)); e32((u32)v); } }
    else if (v == (i8)v) { rx(0, 0x83, alu_dg[sub], RR(T)); e8((u8)v); }
    else { rx(0, 0x81, alu_dg[sub], RR(T)); e32((u32)v); }
  } else if (sub == B_MUL) rx(0, 0x1AF, T, orm(B));
  else rx(0, alu_rm[sub], T, orm(B));
}
static void bin_minmax(Ins *x) {
  Val *D = &w->vals[x->dst];
  int W = x->t == TI, uns = (x->fl & F_UNS) != 0, ismax = x->sub == B_MAX;
  Od A = god(x->a), B = god(x->b);
  if (A.k == OD_IMM && B.k == OD_IMM) {
    u8 T = gdst(D);
    u64 r;
    if (W) r = uns ? (ismax ? (A.imm > B.imm ? A.imm : B.imm) : (A.imm < B.imm ? A.imm : B.imm))
                   : (ismax ? ((i64)A.imm > (i64)B.imm ? A.imm : B.imm) : ((i64)A.imm < (i64)B.imm ? A.imm : B.imm));
    else {
      u32 a32 = (u32)A.imm, b32 = (u32)B.imm;
      r = uns ? (ismax ? (a32 > b32 ? a32 : b32) : (a32 < b32 ? a32 : b32))
              : (ismax ? ((i32)a32 > (i32)b32 ? a32 : b32) : ((i32)a32 < (i32)b32 ? a32 : b32));
    }
    movimm(T, r);
    gdst_end(D, T);
    return;
  }
  if (A.k == OD_IMM) { Od t = A; A = B; B = t; }
  u8 T = gdst(D);
  if (B.k == OD_REG && B.r == T && !(A.k == OD_REG && A.r == T)) { Od t = A; A = B; B = t; }
  if (W) gload_od(T, A); else gload32(T, A);
  if (x->a == x->b) { if (!W && A.k == OD_REG && A.r == T) rx(0, 0x8B, T, RR(T)); gdst_end(D, T); return; }
  if (B.k == OD_IMM) {
    u8 br = tmp_gp();
    movimm(br, W ? B.imm : (u32)B.imm);
    B.k = OD_REG;
    B.r = br;
  }
  u8 cc = uns ? (ismax ? 2 : 7) : (ismax ? 0xC : 0xF);
  rx(W, 0x3B, T, orm(B));
  rx(W, 0x140u | cc, T, orm(B));
  gdst_end(D, T);
}
static void bin_i32(Ins *x) {
  static const u8 dg[] = {[B_SHL] = 4, [B_SHR] = 5, [B_SAR] = 7}, pp[] = {[B_SHL] = 1, [B_SHR] = 3, [B_SAR] = 2};
  Val *D = &w->vals[x->dst];
  u8 sub = x->sub;
  Od A = god(x->a), B = (x->fl & F_MEM) ? mem_od(x) : god(x->b);
  if (A.k == OD_IMM && B.k == OD_IMM && sub != B_DIV && sub != B_REM) { u8 T = gdst(D); movimm(T, fold32(sub, (u32)A.imm, (u32)B.imm)); gdst_end(D, T); return; }
  if (sub == B_DIV || sub == B_REM) {
    ASSERT(!(A.k == OD_REG && (A.r == RDX)) && !(B.k == OD_REG && (B.r == RAX || B.r == RDX)), "div regs");
    gload32(RAX, A);
    u8 dg = x->fl & F_UNS ? 6 : 7;
    if (dg == 6) rx(0, 0x31, RDX, RR(RDX));
    else e8(0x99);
    if (B.k == OD_IMM) { u8 r = tmp_gp(); movimm(r, (u32)B.imm); rx(0, 0xF7, dg, RR(r)); }
    else rx(0, 0xF7, dg, orm(B));
    gdst_end(D, sub == B_DIV ? RAX : RDX);
    return;
  }
  if (sub >= B_SHL) {
    if (B.k == OD_IMM) {
      u8 T = gdst(D), c = (u8)(B.imm & 31);
      gload32(T, A);
      if (c) { rx(0, 0xC1, dg[sub], RR(T)); e8(c); }
      else if (A.k == OD_REG && A.r == T) rx(0, 0x8B, T, RR(T));
      gdst_end(D, T);
      return;
    }
    u8 cnt = greg(x->b), T = gdst(D);
    if (A.k == OD_IMM) { u8 r = T != cnt ? T : tmp_gp(); movimm(r, (u32)A.imm); A.k = OD_REG; A.r = r; }
    vx(pp[sub], 2, 0, 0, cnt, 0xF7, T, orm(A));
    gdst_end(D, T);
    return;
  }
  if (A.k == OD_IMM && sub != B_SUB) { Od t = A; A = B; B = t; }
  u8 T = gdst(D);
  if (B.k == OD_REG && B.r == T && !(A.k == OD_REG && A.r == T)) {
    if (sub != B_SUB) { Od t = A; A = B; B = t; }
    else { rx(0, 0xF7, 3, RR(T)); alu32(B_ADD, T, A); gdst_end(D, T); return; }
  }
  if (B.k == OD_MEM && (B.m.base == (i8)T || B.m.idx == (i8)T) && !(A.k == OD_REG && A.r == T)) T = tmp_gp();
  gload32(T, A);
  alu32(sub, T, B);
  gdst_end(D, T);
}

static void bin_vec(Ins *x) {
  static const u8 codes[] = {[B_ADD] = 0x58, [B_SUB] = 0x5C, [B_MUL] = 0x59, [B_DIV] = 0x5E, [B_AND] = 0x54, [B_OR] = 0x56, [B_XOR] = 0x57, [B_MIN] = 0x5D, [B_MAX] = 0x5F, [B_ANDN] = 0x55};
  static const u8 fpred[] = {[B_VEQ] = 0x00, [B_VLT] = 0x11, [B_VLE] = 0x12, [B_VGT] = 0x1E, [B_VGE] = 0x1D, [B_VNE] = 0x04};
  Val *D = &w->vals[x->dst];
  u8 t = x->t, T = D->reg >= 0 ? (u8)D->reg : VTMP, sub = x->sub;
  Od A = god(x->a), B = (x->fl & F_MEM) ? mem_od(x) : god(x->b);
  if ((t == TI8 || t == TI4) && sub >= B_SHL && sub <= B_SAR && B.k == OD_IMM) {
    static const u8 dg[] = {[B_SHL] = 6, [B_SHR] = 2, [B_SAR] = 4};
    u8 ar = A.k == OD_REG ? A.r : (vld(T, orm(A), t), T);
    vx(1, 1, 0, is256(t), T, 0x72, dg[sub], RR(ar));
    e8(B.imm > 255 ? 255 : (u8)B.imm);
    vdst_end(D, T, t);
    return;
  }
  u8 ar;
  if (A.k == OD_REG) ar = A.r;
  else { ar = (B.k == OD_REG && B.r == T) ? VTMP : T; vload_od(ar, A, t); }
  if (isivec(t)) {
    static const u8 ib[] = {[B_ADD] = 0xFC, [B_SUB] = 0xF8, [B_AND] = 0xDB, [B_OR] = 0xEB, [B_XOR] = 0xEF, [B_VEQ] = 0x74, [B_VGT] = 0x64, [B_MIN] = 0xDA, [B_MAX] = 0xDE, [B_ANDN] = 0xDF};
    static const u8 id[] = {[B_ADD] = 0xFE, [B_SUB] = 0xFA, [B_MUL] = 0x40, [B_AND] = 0xDB, [B_OR] = 0xEB, [B_XOR] = 0xEF, [B_VEQ] = 0x76, [B_VGT] = 0x66,
                            [B_MIN] = 0x39, [B_MAX] = 0x3D, [B_ANDN] = 0xDF, [B_SHL] = 0x47, [B_SHR] = 0x45, [B_SAR] = 0x46};
    int m2 = t != TU8 && (sub == B_MUL || sub == B_MIN || sub == B_MAX || (sub >= B_SHL && sub <= B_SAR));
    vx(1, m2 ? 2 : 1, 0, is256(t), ar, t == TU8 ? ib[sub] : id[sub], T, vrm(B));
  } else if (sub == B_VEQ || sub == B_VGT || sub >= B_VLT) {
    vx(0, 1, 0, t == TV8, ar, 0xC2, T, vrm(B));
    e8(fpred[sub]);
  } else vx(vpp(t), 1, 0, is256(t), ar, codes[sub], T, vrm(B));
  vdst_end(D, T, t);
}

static u8 vreg_tmp(Od o, u8 t, u8 T) {
  if (o.k == OD_REG) return o.r;
  u8 r = T != VTMP ? VTMP : tmp_vec2();
  vload_od(r, o, t);
  return r;
}
static void emit_fma(Ins *x) {
  Val *D = &w->vals[x->dst];
  u8 t = x->t, T = D->reg >= 0 ? (u8)D->reg : VTMP;
  Od a = god(x->a), b = (x->fl & F_MEM) ? mem_od(x) : god(x->b), c = god(x->c);
  if (a.k != OD_REG && b.k == OD_REG) { Od q = a; a = b; b = q; }
  u8 W = t == TF || t == TD4, L = is256(t), o231 = ispk(t) ? 0xB8 : 0xB9, o213 = ispk(t) ? 0xA8 : 0xA9;
  if (c.k == OD_REG && c.r == T) { u8 ar = vreg_tmp(a, t, T); vx(1, 2, W, L, ar, o231, T, vrm(b)); }
  else if (a.k == OD_REG && a.r == T) { u8 br = vreg_tmp(b, t, T); vx(1, 2, W, L, br, o213, T, vrm(c)); }
  else if (b.k == OD_REG && b.r == T) { u8 ar = vreg_tmp(a, t, T); vx(1, 2, W, L, ar, o213, T, vrm(c)); }
  else { vload_od(T, c, t); u8 ar = vreg_tmp(a, t, T); vx(1, 2, W, L, ar, o231, T, vrm(b)); }
  vdst_end(D, T, t);
}

static u8 cmp_flags(Ins *c) {
  static const u8 scc[] = {4, 5, 0xC, 0xE, 0xF, 0xD}, ssw[] = {4, 5, 0xF, 0xD, 0xC, 0xE}, ucc[] = {4, 5, 2, 6, 7, 3}, usw[] = {4, 5, 7, 3, 2, 6};
  const u8 *cc = c->fl & F_UNS ? ucc : scc, *sw = c->fl & F_UNS ? usw : ssw;
  if (c->t == TI32) {
    Od A = (c->fl & F_MEM) && c->mslot == 0 ? mem_od(c) : god(c->a);
    Od B = (c->fl & F_MEM) && c->mslot == 1 ? mem_od(c) : god(c->b);
    int swapped = 0;
    if (A.k == OD_IMM && B.k != OD_IMM) { Od t = A; A = B; B = t; swapped = 1; }
    if (A.k == OD_IMM) { u8 r = tmp_gp(); movimm(r, (u32)A.imm); A.k = OD_REG; A.r = r; }
    if (B.k == OD_IMM && !(u32)B.imm && A.k == OD_REG) rx(0, 0x85, A.r, RR(A.r));
    else if (B.k == OD_IMM) { i32 v = (i32)(u32)B.imm; if (v == (i8)v) { rx(0, 0x83, 7, orm(A)); e8((u8)v); } else { rx(0, 0x81, 7, orm(A)); e32((u32)v); } }
    else if (A.k == OD_REG) rx(0, 0x3B, A.r, orm(B));
    else if (B.k == OD_REG) rx(0, 0x39, B.r, orm(A));
    else { u8 r = tmp_gp(); rx(0, 0x8B, r, orm(A)); rx(0, 0x3B, r, orm(B)); }
    return swapped ? sw[c->sub] : cc[c->sub];
  }
  if (isfs(c->t)) {
    int swap = c->sub == C_LT || c->sub == C_LE;
    Od A = god(swap ? c->b : c->a), B = god(swap ? c->a : c->b);
    u8 ar = A.k == OD_REG ? A.r : (vload_od(VTMP, A, c->t), VTMP);
    vx(c->t == TF, 1, 0, 0, 0, 0x2E, ar, vrm(B));
    return c->sub == C_EQ ? 4 : c->sub == C_NE ? 5 : (c->sub == C_LT || c->sub == C_GT) ? 7 : 3;
  }
  Od A = (c->fl & F_MEM) && c->mslot == 0 ? mem_od(c) : god(c->a);
  Od B = (c->fl & F_MEM) && c->mslot == 1 ? mem_od(c) : god(c->b);
  int swapped = 0;
  if (A.k == OD_IMM && B.k != OD_IMM) { Od t = A; A = B; B = t; swapped = 1; }
  if (A.k == OD_IMM) { u8 r = tmp_gp(); movimm(r, A.imm); A.k = OD_REG; A.r = r; }
  if (B.k == OD_IMM && (i64)B.imm != (i32)(i64)B.imm) { u8 r = tmp_gp(); movimm(r, B.imm); B.k = OD_REG; B.r = r; }
  if (B.k == OD_IMM && !B.imm && A.k == OD_REG) rx(1, 0x85, A.r, RR(A.r));
  else if (B.k == OD_IMM) alu_ri(7, orm(A), (i32)B.imm);
  else if (A.k == OD_REG) rx(1, 0x3B, A.r, orm(B));
  else if (B.k == OD_REG) rx(1, 0x39, B.r, orm(A));
  else { u8 r = tmp_gp(); rx(1, 0x8B, r, orm(A)); rx(1, 0x3B, r, orm(B)); }
  return swapped ? sw[c->sub] : cc[c->sub];
}

static void emit_jump(u32 e, u32 next) {
  Edge *E = &w->edges[e];
  Loc d[MAXP], s[MAXP];
  par_move(d, s, edge_moves(E, d, s));
  if (E->blk != next) jmp_l(E->blk);
}

static void sg_addr(const Ins *x) {
  rx(1, 0x8D, R11, MB(RSP, (i32)(w->alloca_off + x->aux + 63 + w->spadj)));
  alu_ri(4, RR(R11), -64);
}
static void sg_fill(void) {
  for (u32 k = 0; k < w->nsg; k++) {
    const Ins *x = &w->ins[w->sgi[k]];
    sg_addr(x);
    for (u32 j = 0; j < SG_N; j += 4) { rx(0, 0xC7, 0, MB(R11, (i32)(x->aux2 + j))); e32(SG_PAT); }
  }
}
static void sg_check(void) {
  for (u32 k = 0; k < w->nsg; k++) {
    const Ins *x = &w->ins[w->sgi[k]];
    sg_addr(x);
    for (u32 j = 0; j < SG_N; j += 4) { rx(0, 0x81, 7, MB(R11, (i32)(x->aux2 + j))); e32(SG_PAT); jcc_l(5, w->sgl[k]); }
  }
}
static void sg_traps(void) {
  for (u32 k = 0; k < w->nsg; k++) {
    const Ins *x = &w->ins[w->sgi[k]];
    bind(w->sgl[k]);
    u32 name = (u32)x->disp, end = name;
    while (src[end] > 0x20) end++;
    u32 name_len = end - name - 1;
    u64 cap = 64 + 6ull * (w->fname_n + (u64)name_len);
    char *msg = ra(&w->meta, cap, 1);
    Bw b = {msg, msg + cap};
    bs(&b, "{\"err\":\"stack_smash\",\"fn\":");
    bj(&b, src + w->fname_s, w->fname_n);
    bs(&b, ",\"alloca\":");
    bj(&b, src + name, name_len);
    bs(&b, ",\"base_ptr\":\"0x");
    u32 n = (u32)(b.p - msg);
    e8(0x48); e8(0x8D); e8(0x3D);
    *PUSH(w->fsr, w->nfsr, w->cfsr) = (StrRef){coff(), n, (const u8 *)msg, 1};
    e32(0);
    movimm(RSI, n);
    rx(1, 0x89, R11, RR(RDX));
    movimm(RCX, x->aux2);
    e8(0xE9);
    w->fcr[w->nfcr++] = (CallRef){.at = coff(), .kind = CK_SGTRAP, .np = (const u8 *)""};
    e32(0);
  }
}
static void emit_epilogue(void) {
  if (w->noframe) { e8(0xC3); return; }
  if (w->nsg) sg_check();
  u32 k = 0;
  for (u32 m = w->vcsmask; m; m &= m - 1) vx(0, 1, 0, 1, 0, 0x10, (u8)__builtin_ctz(m), MB(RSP, (i32)(w->vsave_off + 32 * k++)));
  if (w->frame) alu_ri(0, RR(RSP), (i32)w->frame);
  for (int i = 5; i >= 0; i--) if (w->csmask & (1u << gp_callee_list[i])) pop_r(gp_callee_list[i]);
  e8(0xC3);
}

static void cref_here(u32 fi) {
  FCall *fc = &w->fcalls[fi];
  w->fcr[w->nfcr++] = (CallRef){.at = coff(), .ns = fc->ns, .nn = fc->nn, .nh = fc->nh, .sig = fc->sig, .s = fc->s, .e = fc->e, .na = fc->na, .ret = fc->ret,
                                .kind = fc->kind, .np = src + fc->ns};
}
static void lea_fn(u8 T, u32 fi) {
  e8((u8)(0x48 | (T >> 3) << 2));
  e8(0x8D);
  e8((u8)((T & 7) << 3 | 5));
  cref_here(fi);
  e32(0);
}
static void emit_sel(Ins *x) {
  Val *D = &w->vals[x->dst];
  Od C = god(x->a), H = god(x->b), L = god(x->c);
  if (C.k == OD_IMM || x->b == x->c) {
    Loc d = vloc(x->dst), s = vloc(C.k == OD_IMM && !C.imm ? x->c : x->b);
    if (!same_loc(d, s)) move1(d, s);
    return;
  }
  u8 cc = 5;
  int dr = D->reg;
  int hd = dr >= 0 && H.k == OD_REG && H.r == dr, ld = dr >= 0 && L.k == OD_REG && L.r == dr;
  if (hd || (H.k == OD_IMM && L.k != OD_IMM && !ld)) { Od t = H; H = L; L = t; cc = 4; }
  u8 T = dr >= 0 && !(H.k == OD_REG && H.r == dr) ? (u8)dr : tmp_gp();
  int cfirst = C.k == OD_REG && C.r == T;
  if (H.k == OD_IMM) { u8 r = tmp_gp(); movimm(r, H.imm); H.k = OD_REG; H.r = r; }
  if (!cfirst) gload_od(T, L);
  if (C.k == OD_REG) rx(1, 0x85, C.r, RR(C.r));
  else alu_ri(7, SL(C.off), 0);
  if (cfirst && L.k == OD_IMM && !L.imm) { if (T >= 8) e8(0x41); e8((u8)(0xB8 + (T & 7))); e32(0); }
  else if (cfirst) gload_od(T, L);
  rx(1, 0x140u | cc, T, orm(H));
  gdst_end(D, T);
}
static void emit_vsel(Ins *x) {
  Val *D = &w->vals[x->dst];
  u8 t = x->t, T = D->reg >= 0 ? (u8)D->reg : VTMP, vt = T == VTMP, br, mr;
  Od M = god(x->a), A = god(x->b), B = god(x->c);
  if (B.k == OD_REG) br = B.r;
  else { br = vt ? tmp_vec2() : VTMP; vt = 1; vld(br, orm(B), t); }
  if (x->a == x->c) mr = br;
  else if (M.k == OD_REG) mr = M.r;
  else { mr = vt ? tmp_vec2() : VTMP; vld(mr, orm(M), t); }
  vx(1, 3, 0, is256(t), br, 0x4A, T, orm(A));
  e8((u8)(mr << 4));
  vdst_end(D, T, t);
}
static void emit_fsel(Ins *x) {
  Val *D = &w->vals[x->dst];
  u8 t = x->t;
  Od C = god(x->a), H = god(x->b), L = god(x->c);
  if (C.k == OD_IMM || x->b == x->c) {
    Loc d = vloc(x->dst), s = vloc(C.k == OD_IMM && !C.imm ? x->c : x->b);
    if (!same_loc(d, s)) move1(d, s);
    return;
  }
  u8 r = tmp_gp();
  rx(1, 0x8B, r, orm(C));
  rx(1, 0xF7, 3, RR(r));
  vx(1, 1, 1, 0, 0, 0x6E, VTMP, RR(r));
  u8 T = D->reg >= 0 && !(H.k == OD_REG && H.r == D->reg) ? (u8)D->reg : tmp_vec2(), lr;
  if (L.k == OD_REG) lr = L.r;
  else { lr = T; vload_od(lr, L, t); }
  if (H.k != OD_REG) { u8 hr = tmp_vec2(); vload_od(hr, H, t); H.k = OD_REG; H.r = hr; }
  vx(1, 3, 0, 0, lr, t == TF ? 0x4B : 0x4A, T, orm(H));
  e8(VTMP << 4);
  if (D->reg < 0) vst(SL(D->off), T, t);
  else if (T != D->reg) vld((u8)D->reg, RR(T), t);
}
static void emit_vlane(Ins *x) {
  Val *D = &w->vals[x->dst];
  Od A = god(x->a);
  if (x->sub == VL_EXTRACT && D->type == TF) {
    u8 T = D->reg >= 0 ? (u8)D->reg : VTMP, k = (u8)x->aux;
    if (A.k == OD_SLOT) vld(T, SL(A.off + 8u * k), TF);
    else if (!k) vld(T, RR(A.r), TV4);
    else if (k == 1) { vx(1, 3, 0, 0, 0, 0x05, T, RR(A.r)); e8(1); }
    else {
      vx(1, 3, 0, 1, 0, 0x19, A.r, RR(T));
      e8(1);
      if (k == 3) { vx(1, 3, 0, 0, 0, 0x05, T, RR(T)); e8(1); }
    }
    vdst_end(D, T, TF);
    return;
  }
  if (x->sub == VL_INSERT && D->type == TD4) {
    vx(1, 2, 0, 1, 0, 0x19, VTMP, vrm(god(x->b)));
    u8 T = D->reg >= 0 ? (u8)D->reg : tmp_vec2();
    u8 ar = A.k == OD_REG ? A.r : (vld(T, SL(A.off), TD4), T);
    vx(1, 3, 0, 1, ar, 0x0D, T, RR(VTMP));
    e8((u8)(1u << x->aux));
    if (D->reg < 0) vst(SL(D->off), T, TD4);
    return;
  }
  if (x->sub == VL_EXTRACT && D->type == TI32) {
    u8 T = gdst(D), k = (u8)x->aux;
    if (A.k == OD_SLOT) rx(0, 0x8B, T, SL(A.off + 4u * k));
    else if (!k) vx(1, 1, 0, 0, 0, 0x7E, A.r, RR(T));
    else { vx(1, 3, 0, 0, 0, 0x16, A.r, RR(T)); e8(k); }
    gdst_end(D, T);
    return;
  }
  if (x->sub == VL_INSERT && D->type == TI4) {
    Od B = god(x->b);
    u8 T = D->reg >= 0 ? (u8)D->reg : tmp_vec2();
    if (B.k == OD_IMM) { u8 r = tmp_gp(); movimm(r, (u32)B.imm); B.k = OD_REG; B.r = r; }
    u8 ar = A.k == OD_REG ? A.r : (vld(T, SL(A.off), TI4), T);
    vx(1, 3, 0, 0, ar, 0x22, T, orm(B));
    e8((u8)x->aux);
    if (D->reg < 0) vst(SL(D->off), T, TI4);
    else if (T != D->reg) vld((u8)D->reg, RR(T), TI4);
    return;
  }
  if (x->sub == VL_EXTRACT) {
    u8 T = D->reg >= 0 ? (u8)D->reg : VTMP, k = (u8)x->aux;
    if (A.k == OD_SLOT) vld(T, SL(A.off + 4u * k), TF32);
    else if (!k) vld(T, RR(A.r), TV4);
    else { vx(1, 3, 0, 0, 0, 0x04, T, RR(A.r)); e8(k); }
    vdst_end(D, T, TF32);
    return;
  }
  if (x->sub == VL_SHUF) {
    Od B = x->b == NONE ? A : god(x->b);
    u8 ia = 0, ib = 0, mb = 0, T = D->reg >= 0 ? (u8)D->reg : VTMP;
    for (u32 k = 0; k < 4; k++) {
      u32 l = (x->aux >> (3 * k)) & 7;
      if (l & 4) { mb |= (u8)(1u << k); ib |= (u8)((l & 3) << (2 * k)); }
      else ia |= (u8)(l << (2 * k));
    }
    if (mb == 0 || mb == 15) {
      Od S = mb ? B : A;
      u8 im = mb ? ib : ia;
      if (im == 0xE4) vld(T, orm(S), TV4);
      else { vx(1, 3, 0, 0, 0, 0x04, T, orm(S)); e8(im); }
    } else if ((mb == 12 && A.k == OD_REG) || (mb == 3 && B.k == OD_REG)) {
      Od L = mb == 12 ? A : B, H = mb == 12 ? B : A;
      vx(0, 1, 0, 0, L.r, 0xC6, T, orm(H));
      e8(mb == 12 ? (u8)((ia & 0x0F) | (ib & 0xF0)) : (u8)((ib & 0x0F) | (ia & 0xF0)));
    } else {
      vx(1, 3, 0, 0, 0, 0x04, VTMP, orm(B));
      e8(ib);
      if (D->reg < 0) T = tmp_vec2();
      vx(1, 3, 0, 0, 0, 0x04, T, orm(A));
      e8(ia);
      vx(1, 3, 0, 0, T, 0x0C, T, RR(VTMP));
      e8(mb);
    }
    vdst_end(D, T, TV4);
    return;
  }
  if (x->sub == VL_CROSS) {
    Od B = god(x->b);
    u8 T = D->reg >= 0 && !(A.k == OD_REG && A.r == D->reg) && !(B.k == OD_REG && B.r == D->reg) ? (u8)D->reg : tmp_vec2();
    vx(1, 3, 0, 0, 0, 0x04, VTMP, orm(B));
    e8(0xC9);
    vx(1, 3, 0, 0, 0, 0x04, T, orm(A));
    e8(0xC9);
    vx(0, 1, 0, 0, T, 0x59, T, orm(B));
    vx(0, 1, 0, 0, VTMP, 0x59, VTMP, orm(A));
    vx(0, 1, 0, 0, VTMP, 0x5C, VTMP, RR(T));
    vx(1, 3, 0, 0, 0, 0x04, T, RR(VTMP));
    e8(0xC9);
    vx(1, 3, 0, 0, T, 0x21, T, RR(T));
    e8(0x08);
    if (D->reg < 0) vst(SL(D->off), T, TV4);
    else if (T != D->reg) vld((u8)D->reg, RR(T), TV4);
    return;
  }
  Od B = x->sub == VL_LEN3 || x->sub == VL_NORM3 ? A : god(x->b);
  if (x->sub == VL_INSERT) {
    u8 T = D->reg >= 0 && !(B.k == OD_REG && B.r == D->reg && !(A.k == OD_REG && A.r == D->reg)) ? (u8)D->reg : tmp_vec2();
    if (B.k == OD_IMM) { vload_od(VTMP, B, TF32); B.k = OD_REG; B.r = VTMP; }
    u8 ar = A.k == OD_REG ? A.r : (vld(T, SL(A.off), TV4), T);
    vx(1, 3, 0, 0, ar, 0x21, T, orm(B));
    e8((u8)(x->aux << 4));
    if (D->reg < 0) vst(SL(D->off), T, TV4);
    else if (T != D->reg) vld((u8)D->reg, RR(T), TV4);
    return;
  }
  u8 n = x->sub == VL_DOT4 ? 4 : 3, ta = tmp_vec2(), tb = tmp_vec2();
  u8 ar = A.k == OD_REG ? A.r : (vld(ta, SL(A.off), TV4), ta);
  if (B.k == OD_REG) vx(2, 1, 0, 0, ar, 0x59, VTMP, RR(B.r));
  else vx(2, 1, 0, 0, ar, 0x59, VTMP, SL(B.off));
  for (u8 k = 1; k < n; k++) {
    vx(1, 3, 0, 0, 0, 0x04, ta, RR(ar));
    e8(k);
    if (B.k == OD_REG && A.k == OD_REG && A.r == B.r) vx(1, 2, 0, 0, ta, 0xB9, VTMP, RR(ta));
    else if (B.k == OD_REG) { vx(1, 3, 0, 0, 0, 0x04, tb, RR(B.r)); e8(k); vx(1, 2, 0, 0, ta, 0xB9, VTMP, RR(tb)); }
    else vx(1, 2, 0, 0, ta, 0xB9, VTMP, SL(B.off + 4u * k));
    if (ar == ta && k + 1 < n) vld(ta, SL(A.off), TV4);
  }
  if (x->sub == VL_LEN3 || x->sub == VL_NORM3) vx(2, 1, 0, 0, VTMP, 0x51, VTMP, RR(VTMP));
  if (x->sub == VL_NORM3) {
    u8 T = D->reg >= 0 ? (u8)D->reg : tb;
    vx(1, 3, 0, 0, 0, 0x04, VTMP, RR(VTMP));
    e8(0);
    if (A.k == OD_REG) vx(0, 1, 0, 0, A.r, 0x5E, T, RR(VTMP));
    else { vld(T, SL(A.off), TV4); vx(0, 1, 0, 0, T, 0x5E, T, RR(VTMP)); }
    vx(0, 1, 0, 0, ta, 0x57, ta, RR(ta));
    vx(0, 1, 0, 0, VTMP, 0xC2, VTMP, RR(ta));
    e8(0x1E);
    vx(0, 1, 0, 0, T, 0x54, T, RR(VTMP));
    vx(1, 3, 0, 0, T, 0x21, T, RR(T));
    e8(0x08);
    vdst_end(D, T, TV4);
    return;
  }
  if (D->reg < 0) vst(SL(D->off), VTMP, TF32);
  else vld((u8)D->reg, RR(VTMP), TF32);
}
static void emit_ins(Ins *x, u32 next) {
  Val *V = w->vals;
  switch (x->op) {
  case O_BIN:
    if (isvec(x->t)) bin_vec(x);
    else if (x->sub == B_MIN || x->sub == B_MAX) bin_minmax(x);
    else if (x->t == TI32) bin_i32(x);
    else if (x->sub == B_DIV || x->sub == B_REM) bin_div(x);
    else if (x->sub >= B_SHL) bin_shift(x);
    else bin_int(x);
    break;
  case O_PTRADD: bin_int(x); break;
  case O_CMP: {
    if (x->fl & F_FUSE) break;
    Val *D = &V[x->dst];
    u8 cc = cmp_flags(x), T = gdst(D);
    rx8(0x190 | cc, 0, RR(T));
    if (isfs(x->t) && x->sub < 2) {
      u8 r2 = tmp_gp();
      rx8(0x190 | (x->sub == C_EQ ? 0xB : 0xA), 0, RR(r2));
      rx8(x->sub == C_EQ ? 0x20 : 0x08, r2, RR(T));
    }
    rx8(0x1B6, T, RR(T));
    gdst_end(D, T);
    break;
  }
  case O_CAST: {
    Val *D = &V[x->dst];
    switch (x->sub) {
    case K_ABS: {
      if (!isvec(x->t)) {
        int W = x->t == TI;
        Od A = god(x->a);
        u8 T = gdst(D);
        if (A.k == OD_IMM) {
          u64 v = W ? ((i64)A.imm < 0 ? (u64)0 - A.imm : A.imm)
                    : (u32)((i32)(u32)A.imm < 0 ? 0u - (u32)A.imm : (u32)A.imm);
          movimm(T, v);
        } else if (A.k == OD_REG && A.r == T) {
          u8 r = tmp_gp();
          rx(W, 0x8B, r, RR(T));
          rx(W, 0xF7, 3, RR(r));
          rx(W, 0x140u | 9, T, RR(r));
        } else {
          rx(W, 0x8B, T, orm(A));
          rx(W, 0xF7, 3, RR(T));
          rx(W, 0x140u | 8, T, orm(A));
        }
        gdst_end(D, T);
        break;
      }
      u8 t = x->t, T = D->reg >= 0 ? (u8)D->reg : VTMP, L = is256(t), op = t == TF || t == TD4 ? 0x73 : 0x72;
      Od A = god(x->a);
      u8 ar = A.k == OD_REG ? A.r : (vload_od(T, A, t), T);
      vx(1, 1, 0, L, T, op, 6, RR(ar));
      e8(1);
      vx(1, 1, 0, L, T, op, 2, RR(T));
      e8(1);
      vdst_end(D, T, t);
      break;
    }
    case K_SEXT:
    case K_TRUNC32: {
      u8 T = gdst(D);
      Od A = god(x->a);
      if (A.k == OD_IMM) movimm(T, x->sub == K_SEXT ? (u64)(i64)(i32)(u32)A.imm : (u32)A.imm);
      else rx(x->sub == K_SEXT, x->sub == K_SEXT ? 0x63 : 0x8B, T, orm(A));
      gdst_end(D, T);
      break;
    }
    case K_I32TOF32:
    case K_I32TOF64: {
      u8 T = D->reg >= 0 ? (u8)D->reg : VTMP;
      Od A = god(x->a);
      if (A.k == OD_IMM) { u8 r = tmp_gp(); movimm(r, (u32)A.imm); A.k = OD_REG; A.r = r; }
      vx(0, 1, 0, 0, T, 0x57, T, RR(T));
      vx(x->sub == K_I32TOF32 ? 2 : 3, 1, 0, 0, T, 0x2A, T, orm(A));
      vdst_end(D, T, x->t);
      break;
    }
    case K_F32TOI32:
    case K_F64TOI32: {
      u8 T = gdst(D);
      vx(x->sub == K_F32TOI32 ? 2 : 3, 1, 0, 0, 0, 0x2C, T, vrm(god(x->a)));
      gdst_end(D, T);
      break;
    }
    case K_RSQRT: {
      u8 T = D->reg >= 0 ? (u8)D->reg : tmp_vec2();
      Od A = god(x->a);
      if (A.k == OD_IMM) { vload_od(T, A, TF32); A.k = OD_REG; A.r = T; }
      u8 vv = A.k == OD_REG ? A.r : T;
      if (A.k != OD_REG) vx(0, 1, 0, 0, T, 0x57, T, RR(T));
      vx(2, 1, 0, 0, vv, 0x51, T, orm(A));
      vld(VTMP, (Rm){(i32)pool_get(0x3f800000), -1, -1, 1, M_RIP}, TF32);
      vx(2, 1, 0, 0, VTMP, 0x5E, T, RR(T));
      if (D->reg < 0) vst(SL(D->off), T, TF32);
      break;
    }
    case K_SITOFP32: {
      u8 T = D->reg >= 0 ? (u8)D->reg : VTMP;
      Od A = god(x->a);
      if (A.k == OD_IMM) { u8 r = tmp_gp(); movimm(r, A.imm); A.k = OD_REG; A.r = r; }
      vx(0, 1, 0, 0, T, 0x57, T, RR(T));
      vx(2, 1, 1, 0, T, 0x2A, T, orm(A));
      vdst_end(D, T, TF32);
      break;
    }
    case K_FPTOSI32: {
      u8 T = gdst(D);
      vx(2, 1, 1, 0, 0, 0x2C, T, vrm(god(x->a)));
      gdst_end(D, T);
      break;
    }
    case K_BITF2I:
    case K_BITD2I: {
      u8 T = gdst(D), W = x->sub == K_BITD2I;
      Od A = god(x->a);
      if (A.k == OD_IMM) movimm(T, W ? A.imm : (u32)A.imm);
      else if (A.k == OD_REG) vx(1, 1, W, 0, 0, 0x7E, A.r, RR(T));
      else rx(W, 0x8B, T, SL(A.off));
      gdst_end(D, T);
      break;
    }
    case K_BITI2F:
    case K_BITI2D: {
      u8 T = D->reg >= 0 ? (u8)D->reg : VTMP, W = x->sub == K_BITI2D;
      Od A = god(x->a);
      if (A.k == OD_IMM) vload_od(T, (Od){.k = OD_IMM, .imm = W ? A.imm : (u32)A.imm}, x->t);
      else vx(1, 1, W, 0, 0, 0x6E, T, orm(A));
      vdst_end(D, T, x->t);
      break;
    }
    case K_SQRT:
    case K_CEIL:
    case K_TRUNC:
    case K_ROUND:
    case K_FLOOR: {
      u8 t = x->t, T = D->reg >= 0 ? (u8)D->reg : VTMP, fl = x->sub != K_SQRT;
      Od A = god(x->a);
      if (A.k == OD_IMM) { vload_od(T, A, t); A.k = OD_REG; A.r = T; }
      if (ispk(t)) {
        if (fl) vx(1, 3, 0, t == TV8, 0, 0x08, T, orm(A));
        else vx(0, 1, 0, t == TV8, 0, 0x51, T, orm(A));
      } else {
        u8 vv = A.k == OD_REG ? A.r : T;
        if (A.k != OD_REG) vx(0, 1, 0, 0, T, 0x57, T, RR(T));
        if (fl) vx(1, 3, 0, 0, vv, t == TF ? 0x0B : 0x0A, T, orm(A));
        else vx(vpp(t), 1, 0, 0, vv, 0x51, T, orm(A));
      }
      if (fl) e8(x->sub == K_FLOOR ? 9 : x->sub == K_CEIL ? 10 : x->sub == K_TRUNC ? 11 : 8);
      vdst_end(D, T, t);
      break;
    }
    case K_CVTTPS:
    case K_CVTDQ: {
      u8 T = D->reg >= 0 ? (u8)D->reg : VTMP;
      vx(x->sub == K_CVTTPS ? 2 : 0, 1, 0, is256(x->t), 0, 0x5B, T, orm(god(x->a)));
      vdst_end(D, T, x->t);
      break;
    }
    case K_BITCAST:
    case K_ZEXT:
    case K_ZEXT32:
    case K_INTTOPTR:
    case K_PTRTOINT: {
      Loc d = vloc(x->dst), s = vloc(x->a);
      if (!same_loc(d, s)) move1(d, s);
      break;
    }
    case K_SITOFP: {
      u8 T = D->reg >= 0 ? (u8)D->reg : VTMP;
      Od A = god(x->a);
      if (A.k == OD_IMM) { u8 r = tmp_gp(); movimm(r, A.imm); A.k = OD_REG; A.r = r; }
      vx(0, 1, 0, 0, T, 0x57, T, RR(T));
      vx(3, 1, 1, 0, T, 0x2A, T, orm(A));
      vdst_end(D, T, TF);
      break;
    }
    case K_FPTOSI: {
      u8 T = gdst(D);
      vx(3, 1, 1, 0, 0, 0x2C, T, vrm(god(x->a)));
      gdst_end(D, T);
      break;
    }
    case K_FPEXT:
    case K_FPTRUNC: {
      u8 T = D->reg >= 0 ? (u8)D->reg : VTMP, pp = x->sub == K_FPEXT ? 2 : 3;
      Od A = god(x->a);
      if (A.k == OD_REG) vx(pp, 1, 0, 0, A.r, 0x5A, T, RR(A.r));
      else { vx(0, 1, 0, 0, T, 0x57, T, RR(T)); vx(pp, 1, 0, 0, T, 0x5A, T, vrm(A)); }
      vdst_end(D, T, x->sub == K_FPEXT ? TF : TF32);
      break;
    }
    case K_HSUM: {
      Od a = god(x->a);
      u8 t = V[x->a].type, integer = x->t == TI32;
      u8 r = VTMP;
      if (is256(t)) {
        if (a.k == OD_REG) {
          vx(1, 3, 0, 1, 0, integer ? 0x39 : 0x19, a.r, RR(r)); e8(1);
        } else vld(r, SL(a.off + 16), TV4);
        vx(integer, 1, 0, 0, r, integer ? 0xFE : 0x58, r, orm(a));
      } else if (a.k == OD_REG) r = a.r;
      else vload_od(r, a, t);
      for (int i = 0; i < 2; i++) {
        u8 out = (!integer && i == 1 && D->reg >= 0) ? (u8)D->reg : VTMP;
        vx(integer ? 1 : 3, integer ? 2 : 1, 0, 0, r, integer ? 0x02 : 0x7C, out, RR(r));
        r = out;
      }
      if (integer) {
        u8 dst = gdst(D);
        vx(1, 1, 0, 0, 0, 0x7E, r, RR(dst));
        gdst_end(D, dst);
      } else if (D->reg < 0) vst(SL(D->off), r, TF32);
      break;
    }
    case K_UNPACK_LO:
    case K_UNPACK_HI: {
      u8 r = D->reg >= 0 ? (u8)D->reg : VTMP, wide = is256(x->t);
      Od a = god(x->a);
      if (a.k == OD_REG) {
        vx(1, 1, 0, 0, 0, 0x6E, r, RR(a.r));
        vx(1, 2, 0, wide, 0, 0x58, r, RR(r));
      } else vx(1, 2, 0, wide, 0, 0x58, r, vrm(a));
      vx(1, 2, 0, wide, r, 0x45, r, (Rm){x->sub == K_UNPACK_HI, -3, -1, 1, M_RIP});
      vx(1, 1, 0, wide, r, 0xDB, r, (Rm){2, -3, -1, 1, M_RIP});
      vdst_end(D, r, x->t);
      break;
    }
    case K_SPLATB:
    case K_SPLATD: {
      u8 T = D->reg >= 0 ? (u8)D->reg : VTMP, op = x->sub == K_SPLATB ? 0x78 : 0x58;
      Od A = god(x->a);
      u8 L = is256(D->type);
      if (A.k == OD_REG) { vx(1, 1, 0, 0, 0, 0x6E, T, RR(A.r)); vx(1, 2, 0, L, 0, op, T, RR(T)); }
      else vx(1, 2, 0, L, 0, op, T, vrm(A));
      vdst_end(D, T, D->type);
      break;
    }
    case K_MOVEMASK: {
      u8 T = gdst(D);
      Od A = god(x->a);
      u8 ar = A.k == OD_REG ? A.r : (vld(VTMP, orm(A), TU8), VTMP);
      vx(1, 1, 0, 1, 0, 0xD7, T, RR(ar));
      gdst_end(D, T);
      break;
    }
    case K_POPCNT:
    case K_TZCNT:
    case K_LZCNT: {
      u8 T = gdst(D);
      Od A = god(x->a);
      if (A.k == OD_IMM) {
        u64 v = A.imm;
        movimm(T, x->sub == K_POPCNT ? (u64)__builtin_popcountll(v) : !v ? 64 : x->sub == K_TZCNT ? (u64)__builtin_ctzll(v) : (u64)__builtin_clzll(v));
      } else {
        e8(0xF3);
        rx(1, x->sub == K_POPCNT ? 0x1B8 : x->sub == K_TZCNT ? 0x1BC : 0x1BD, T, orm(A));
      }
      gdst_end(D, T);
      break;
    }
    case K_BSWAP: {
      u8 T = gdst(D);
      Od A = (x->fl & F_MEM) ? mem_od(x) : god(x->a);
      if (A.k == OD_IMM) movimm(T, __builtin_bswap64(A.imm));
      else if (A.k == OD_REG) {
        if (A.r != T) rx(1, 0x8B, T, RR(A.r));
        e8((u8)(0x48 | (T >> 3)));
        e8(0x0F);
        e8((u8)(0xC8 + (T & 7)));
      } else {
        Rm m = orm(A);
        e8((u8)(0x48 | ((T >> 3) & 1) << 2 | ((m.k == M_MEM && m.idx >= 8) ? 2 : 0) | ((m.k != M_RIP && m.base >= 8) ? 1 : 0)));
        e8(0x0F);
        e8(0x38);
        e8(0xF0);
        modrm(T, m);
      }
      gdst_end(D, T);
      break;
    }
    default: {
      u8 T = D->reg >= 0 ? (u8)D->reg : VTMP;
      vx(1, 2, 0, is256(x->t), 0, x->t == TD4 ? 0x19 : 0x18, T, vrm(god(x->a)));
      vdst_end(D, T, x->t);
      break;
    }
    }
    break;
  }
  case O_FMA: emit_fma(x); break;
  case O_VLANE: emit_vlane(x); break;
  case O_SEL: if (is256(x->t) || is128(x->t)) emit_vsel(x); else if (isfs(x->t)) emit_fsel(x); else emit_sel(x); break;
  case O_LOAD: {
    Val *D = &V[x->dst];
    Rm m = mem_of(x, x->a, x->c);
    if (x->pf) { Rm pm = m; pm.disp += (i32)x->aux2; rx(0, 0x118, x->pf, pm); }
    if (!isvec(x->t)) { u8 T = gdst(D); if (x->nx == 1) rx(0, 0x1B6, T, m); else if (x->nx == 2) rx(0, 0x1B7, T, m); else rx(x->nx != 4 && x->t != TI32, 0x8B, T, m); gdst_end(D, T); }
    else {
      u8 T = D->reg >= 0 ? (u8)D->reg : VTMP;
      if (x->nx == 2 && x->t == TF32) {
        vx(1, 1, 0, 0, T, 0xEF, T, RR(T));
        vx(1, 1, 0, 0, T, 0xC4, T, m);
        e8(0);
        vx(1, 2, 0, 0, 0, 0x13, T, RR(T));
      } else if (x->nx == 2) vx(1, 2, 0, x->t == TV8, 0, 0x13, T, m);
      else if (x->nx == 8) vx(1, 2, 0, 1, 0, 0x31, T, m);
      else if (x->nx == 3) {
        vld(T, m, TF);
        m.disp += 8;
        vx(1, 3, 0, 0, T, 0x21, T, m);
        e8(0x20);
      } else if (ispk(x->t)) vx(0, 1, 0, is256(x->t), 0, (x->fl & F_UNAL) ? 0x10 : 0x28, T, m);
      else if (isivec(x->t)) vx((x->fl & F_UNAL) ? 2 : 1, 1, 0, is256(x->t), 0, 0x6F, T, m);
      else vld(T, m, x->t);
      vdst_end(D, T, x->t);
    }
    break;
  }
  case O_STORE: {
    Rm m = mem_of(x, x->a, x->c);
    Val *S = &V[x->b];
    if (x->fl & F_RMW) {
      if ((S->fl & VF_CONST) && (i64)S->bits == (i32)(i64)S->bits) alu_ri(alu_dg[x->sub], m, (i32)S->bits);
      else rx(1, alu_rm[x->sub] - 2u, greg(x->b), m);
    } else if (x->nx == 3) {
      u8 r = S->reg >= 0 ? (u8)S->reg : (vld(VTMP, SL(S->off), TV4), VTMP);
      vst(m, r, TF);
      m.disp += 8;
      vx(1, 3, 0, 0, 0, 0x17, r, m);
      e8(2);
    } else if (x->nx == 2 && isvec(x->t)) {
      if ((S->fl & VF_CONST) && x->t == TF32) { u32 h = f32_to_f16((u32)S->bits); e8(0x66); rx(0, 0xC7, 0, m); e8((u8)h); e8((u8)(h >> 8)); }
      else {
        u8 r = S->reg >= 0 ? (u8)S->reg : (vld(VTMP, SL(S->off), x->t), VTMP);
        if (x->t == TV4 || x->t == TV8) { vx(1, 3, 0, x->t == TV8, 0, 0x1D, r, m); e8(0); }
        else {
          vx(1, 3, 0, 0, 0, 0x1D, r, RR(VTMP));
          e8(0);
          vx(1, 3, 0, 0, 0, 0x15, VTMP, m);
          e8(0);
        }
      }
    } else if (x->nx) {
      if (S->fl & VF_CONST) {
        if (x->nx == 1) { rx(0, 0xC6, 0, m); e8((u8)S->bits); }
        else if (x->nx == 2) { e8(0x66); rx(0, 0xC7, 0, m); e8((u8)S->bits); e8((u8)(S->bits >> 8)); }
        else { rx(0, 0xC7, 0, m); e32((u32)S->bits); }
      } else if (x->nx == 1) rx8(0x88, greg(x->b), m);
      else {
        u8 r = greg(x->b);
        if (x->nx == 2) e8(0x66);
        rx(0, 0x89, r, m);
      }
    } else if (S->fl & VF_CONST) imm_store(m, S->bits, x->t != TF32 && x->t != TI32);
    else if (!isvec(x->t)) rx(x->t != TI32, 0x89, greg(x->b), m);
    else {
      u8 r = S->reg >= 0 ? (u8)S->reg : (vld(VTMP, SL(S->off), x->t), VTMP);
      if (ispk(x->t)) vx(0, 1, 0, is256(x->t), 0, (x->fl & F_UNAL) ? 0x11 : 0x29, r, m);
      else if (isivec(x->t)) vx((x->fl & F_UNAL) ? 2 : 1, 1, 0, is256(x->t), 0, 0x7F, r, m);
      else vst(m, r, x->t);
    }
    break;
  }
  case O_FNADDR: {
    Val *D = &V[x->dst];
    u8 T = gdst(D);
    lea_fn(T, x->aux);
    gdst_end(D, T);
    break;
  }
  case O_SPAWN: {
    Loc d[3], s[3];
    u32 n = pm_add(d, s, 0, rloc(RSI, TP), vloc(x->a));
    n = pm_add(d, s, n, rloc(RAX, TP), vloc(x->b));
    n = pm_add(d, s, n, rloc(R10, TP), vloc(x->c));
    par_move(d, s, n);
    alu_ri(5, RR(RSI), 16);
    lea_fn(R11, x->aux);
    rx(1, 0x89, R11, MB(RSI, 0));
    rx(1, 0x89, RAX, MB(RSI, 8));
    rr3(0x8B, RDX, R10);
    movimm(RDI, 0x350F00);
    movimm(RAX, 56);
    static const u8 tail[] = {0x0F, 0x05, 0x48, 0x85, 0xC0, 0x75, 0x0F, 0x31, 0xED, 0x58, 0x5F, 0xFF, 0xD0, 0xB8, 0x3C, 0, 0, 0, 0x31, 0xFF, 0x0F, 0x05};
    static const u8 tail_sg[] = {0x0F, 0x05, 0x48, 0x85, 0xC0, 0x75, 0x73,
      0xB8, 0x09, 0x00, 0x00, 0x00, 0x31, 0xFF, 0xBE, 0x00, 0x00, 0x01, 0x00, 0xBA, 0x03, 0x00, 0x00, 0x00,
      0x41, 0xBA, 0x22, 0x40, 0x00, 0x00, 0x49, 0xC7, 0xC0, 0xFF, 0xFF, 0xFF, 0xFF, 0x45, 0x31, 0xC9, 0x0F, 0x05,
      0x48, 0x89, 0xC3, 0x48, 0x85, 0xC0, 0x78, 0x2A, 0x48, 0x83, 0xEC, 0x18,
      0x48, 0x89, 0x04, 0x24, 0x48, 0xC7, 0x44, 0x24, 0x08, 0x00, 0x00, 0x00, 0x00, 0x48, 0xC7, 0x44, 0x24, 0x10, 0x00, 0x00, 0x01, 0x00,
      0xB8, 0x83, 0x00, 0x00, 0x00, 0x48, 0x89, 0xE7, 0x31, 0xF6, 0x0F, 0x05, 0x48, 0x83, 0xC4, 0x18,
      0x31, 0xED, 0x58, 0x5F, 0xFF, 0xD0,
      0x48, 0x89, 0xDF, 0xBE, 0x00, 0x00, 0x01, 0x00, 0xB8, 0x0B, 0x00, 0x00, 0x00, 0x0F, 0x05,
      0xB8, 0x3C, 0, 0, 0, 0x31, 0xFF, 0x0F, 0x05};
    _Static_assert(sizeof tail_sg == 7 + 0x73, "spawn child length");
    memcpy(cp, g.sguard ? tail_sg : tail, g.sguard ? sizeof tail_sg : sizeof tail);
    cp += g.sguard ? sizeof tail_sg : sizeof tail;
    Loc dl = vloc(x->dst), sl = rloc(RAX, TI);
    if (!same_loc(dl, sl)) move1(dl, sl);
    break;
  }
  case O_ATOM: {
    u8 W = x->t == TI, f32 = x->t == TF32;
    if (x->sub == A_CAS || x->sub == A_MIN || x->sub == A_MAX || f32) w->tmpmask |= 1u << RAX;
    u8 pr = greg(x->a);
    if (x->sub == A_LOAD) {
      Val *D = &V[x->dst];
      u8 T = gdst(D);
      rx(W, 0x8B, T, MB(pr, 0));
      gdst_end(D, T);
    } else if (x->sub == A_ADD && f32) {
      Val *D = &V[x->dst];
      u8 r = tmp_gp(), T = D->reg >= 0 ? (u8)D->reg : VTMP;
      Od B = god(x->b);
      rx(0, 0x8B, RAX, MB(pr, 0));
      u32 L = new_label();
      bind(L);
      vx(1, 1, 0, 0, 0, 0x6E, VTMP, RR(RAX));
      vx(2, 1, 0, 0, VTMP, 0x58, VTMP, vrm(B));
      vx(1, 1, 0, 0, 0, 0x7E, VTMP, RR(r));
      e8(0xF0);
      rx(0, 0x1B1, r, MB(pr, 0));
      jcc_l(5, L);
      vx(1, 1, 0, 0, 0, 0x6E, T, RR(RAX));
      vdst_end(D, T, TF32);
    } else if (x->sub == A_MIN || x->sub == A_MAX) {
      Od B = god(x->b);
      u8 r = tmp_gp(), vr;
      if (B.k == OD_REG) vr = B.r; else { vr = tmp_gp(); gload32(vr, B); }
      rx(0, 0x8B, RAX, MB(pr, 0));
      u32 L = new_label();
      bind(L);
      rx(0, 0x8B, r, RR(RAX));
      rx(0, 0x3B, RAX, RR(vr));
      rx(0, x->sub == A_MAX ? 0x14C : 0x14F, r, RR(vr));
      e8(0xF0);
      rx(0, 0x1B1, r, MB(pr, 0));
      jcc_l(5, L);
      gdst_end(&V[x->dst], RAX);
    } else if (x->sub == A_ADD || x->sub == A_XCHG) {
      Val *D = &V[x->dst];
      u8 T = gdst(D);
      if (T == pr) T = tmp_gp();
      gload_od(T, god(x->b));
      if (x->sub == A_ADD) { e8(0xF0); rx(W, 0x1C1, T, MB(pr, 0)); }
      else rx(W, 0x87, T, MB(pr, 0));
      gdst_end(D, T);
    } else if (x->sub == A_CAS) {
      u8 nr = greg(x->c);
      gload_od(RAX, god(x->b));
      e8(0xF0);
      rx(W, 0x1B1, nr, MB(pr, 0));
      gdst_end(&V[x->dst], RAX);
    } else {
      u8 r = tmp_gp();
      gload_od(r, god(x->b));
      rx(W, 0x87, r, MB(pr, 0));
    }
    break;
  }
  case O_FENCE:
    e8(0x0F);
    e8(0xAE);
    e8(0xF0);
    break;
  case O_MXCSR: {
    static const u8 st[6] = {0xC5, 0xF8, 0xAE, 0x5C, 0x24, 0xF8}, ld[6] = {0xC5, 0xF8, 0xAE, 0x54, 0x24, 0xF8};
    if (x->sub == 0) {
      Val *D = &V[x->dst];
      u8 T = gdst(D);
      for (int k = 0; k < 6; k++) e8(st[k]);
      rx(0, 0x8B, T, MB(RSP, -8));
      gdst_end(D, T);
    } else {
      Od A = god(x->a);
      u8 r = R11;
      if (A.k == OD_IMM) movimm(R11, A.imm);
      else if (A.k == OD_REG) r = A.r;
      else rx(1, 0x8B, R11, orm(A));
      rx(0, 0x89, r, MB(RSP, -8));
      for (int k = 0; k < 6; k++) e8(ld[k]);
    }
    break;
  }
  case O_TRAP:
    movimm(RAX, 1);
    movimm(RDI, 2);
    rx(1, 0x8D, RSI, (Rm){(i32)x->aux, -2, -1, 1, M_RIP});
    movimm(RDX, w->fstrs[x->aux].n);
    e8(0x0F);
    e8(0x05);
    movimm(RAX, 231);
    movimm(RDI, 134);
    e8(0x0F);
    e8(0x05);
    break;
  case O_ICALL:
  case O_CALL: {
    Loc d[MAXP + 1], s[MAXP + 1];
    u32 n = 0, gi = 0, vi = 0;
    for (u32 j = 0; j < x->nx; j++) {
      u32 v = w->xargs[x->xa + j];
      u8 t = V[v].type;
      n = pm_add(d, s, n, rloc(isvec(t) ? (u8)vi++ : int_arg_regs[gi++], t), vloc(v));
    }
    if (x->op == O_ICALL) {
      n = pm_add(d, s, n, rloc(RAX, TP), vloc(x->a));
      par_move(d, s, n);
      e8(0xFF);
      e8(0xD0);
    } else {
      par_move(d, s, n);
      e8(0xE8);
      cref_here(x->aux);
      e32(0);
    }
    if (x->dst != NONE) {
      Loc dl = vloc(x->dst), sl = rloc(0, V[x->dst].type);
      if (!same_loc(dl, sl)) move1(dl, sl);
    }
    break;
  }
  case O_SYS: {
    Loc d[MAXP], s[MAXP];
    u32 n = 0;
    for (u32 j = 0; j < x->nx; j++) n = pm_add(d, s, n, rloc(sys_regs[j], TI), vloc(w->xargs[x->xa + j]));
    par_move(d, s, n);
    e8(0x0F);
    e8(0x05);
    Loc dl = vloc(x->dst), sl = rloc(RAX, TI);
    if (!same_loc(dl, sl)) move1(dl, sl);
    break;
  }
  case O_ALLOCA: {
    Val *D = &V[x->dst];
    u8 T = gdst(D);
    rx(1, 0x8D, T, MB(RSP, (i32)(w->alloca_off + x->aux + 63 + w->spadj)));
    alu_ri(4, RR(T), -64);
    gdst_end(D, T);
    break;
  }
  case O_STR: {
    Val *D = &V[x->dst];
    u8 T = gdst(D);
    rx(1, 0x8D, T, (Rm){(i32)x->aux, -2, -1, 1, M_RIP});
    gdst_end(D, T);
    break;
  }
  case O_BR: emit_jump(x->aux, next); break;
  case O_BRC: {
    Edge *A = &w->edges[x->aux], *B = &w->edges[x->aux2];
    u8 cc = 5;
    int konst = -1;
    if (x->fl & F_FUSE) cc = cmp_flags(x - 1);
    else {
      Od c = god(x->a);
      if (c.k == OD_IMM) konst = c.imm != 0;
      else if (c.k == OD_REG) rx(1, 0x85, c.r, RR(c.r));
      else alu_ri(7, SL(c.off), 0);
    }
    tmp_end();
    if (konst >= 0) { emit_jump(konst ? x->aux : x->aux2, next); break; }
    Loc da[MAXP], sa[MAXP], db[MAXP], sb[MAXP];
    u32 na = edge_moves(A, da, sa), nb = edge_moves(B, db, sb);
    if (!na && !nb) {
      if (A->blk == next) jcc_l(cc ^ 1, B->blk);
      else { jcc_l(cc, A->blk); if (B->blk != next) jmp_l(B->blk); }
    } else if (!na) {
      jcc_l(cc, A->blk);
      par_move(db, sb, nb);
      if (B->blk != next) jmp_l(B->blk);
    } else if (!nb) {
      jcc_l(cc ^ 1, B->blk);
      par_move(da, sa, na);
      if (A->blk != next) jmp_l(A->blk);
    } else {
      u32 lf = new_label();
      jcc_l(cc ^ 1, lf);
      par_move(da, sa, na);
      jmp_l(A->blk);
      bind(lf);
      par_move(db, sb, nb);
      if (B->blk != next) jmp_l(B->blk);
    }
    break;
  }
  case O_RET:
    if (x->a != NONE) {
      Loc dl = rloc(0, V[x->a].type), sl = vloc(x->a);
      if (!same_loc(dl, sl)) move1(dl, sl);
    }
    emit_epilogue();
    break;
  default: break;
  }
  tmp_end();
}

static void emit_prologue(void) {
  for (int i = 0; i < 6; i++) if (w->csmask & (1u << gp_callee_list[i])) push_r(gp_callee_list[i]);
  if (w->frame) alu_ri(5, RR(RSP), (i32)w->frame);
  u32 k = 0;
  for (u32 m = w->vcsmask; m; m &= m - 1) vx(0, 1, 0, 1, 0, 0x11, (u8)__builtin_ctz(m), MB(RSP, (i32)(w->vsave_off + 32 * k++)));
  if (w->nsg) sg_fill();
  Loc d[MAXP], s[MAXP];
  u32 n = 0, gi = 0, vi = 0;
  for (u32 i = 0; i < w->np; i++) {
    u8 t = w->pt[i];
    n = pm_add(d, s, n, vloc(w->pids[i]), rloc(isvec(t) ? (u8)vi++ : int_arg_regs[gi++], t));
  }
  par_move(d, s, n);
}
static u32 sw_check(u32 *yb) {
  if (!(w->csmask | w->vcsmask | w->frame) || w->nr < 3) return NONE;
  Blk *B = w->blks;
  Ins *I = w->ins;
  Val *V = w->vals;
  Ins *t = &I[B[0].last - 1];
  if (t->op != O_BRC) return NONE;
  Edge *e1 = &w->edges[t->aux], *e2 = &w->edges[t->aux2];
  if (e1->na || e2->na || e1->blk == e2->blk || !e1->blk || !e2->blk) return NONE;
  u32 X, Y, s2[2];
  if (I[B[e1->blk].last - 1].op == O_RET) { X = e1->blk; Y = e2->blk; }
  else if (I[B[e2->blk].last - 1].op == O_RET) { X = e2->blk; Y = e1->blk; }
  else return NONE;
  for (u32 k = 1; k < w->nr; k++) {
    u32 ns = succs(w->rpo[k], s2);
    for (u32 j = 0; j < ns; j++) if (s2[j] == 0 || s2[j] == X || s2[j] == Y) return NONE;
  }
  u32 ovg = 0, ovv = 0, gi = 0, vi = 0;
  for (u32 i = 0; i < w->np; i++) {
    Val *P = &V[w->pids[i]];
    if (isvec(P->type)) { u32 r = vi++; if (P->reg != (i8)r) ovv |= 1u << r; }
    else { u32 r = int_arg_regs[gi++]; if (P->reg != (i8)r) ovg |= 1u << r; }
  }
  for (int pass = 0; pass < 2; pass++) {
    Blk *bb = &B[pass ? X : 0];
    for (u32 i = bb->first; i < bb->last; i++) {
      Ins *x = &I[i];
      if (x->op == O_NOP) continue;
      if (x->op == O_CALL || x->op == O_SYS || x->op == O_ALLOCA || x->op == O_ICALL || x->op == O_SPAWN || x->op == O_ATOM || (x->op == O_BIN && !isvec(x->t) && (x->sub == B_DIV || x->sub == B_REM))) return NONE;
      if (x->dst != NONE && !(x->fl & F_FUSE)) {
        Val *D = &V[x->dst];
        if (D->reg < 0) return NONE;
        if (((isvec(D->type) ? VC_CALLEE | ovv : GP_CALLEE | ovg) >> D->reg) & 1) return NONE;
      }
    }
  }
  *yb = Y;
  return X;
}
static void emit_fn(void) {
  Blk *B = w->blks;
  u32 nvs = (u32)__builtin_popcount(w->vcsmask);
  w->vsave_off = w->spill;
  w->alloca_off = w->spill + 32 * nvs;
  w->frame = (w->alloca_off + w->alloca_cur + 7) & ~7u;
  u64 cap = (u64)w->nins * 128 + (u64)(w->nxargs + w->nbpar + w->np) * 72 + 1024;
  w->nsg = 0;
  if (g.sguard) {
    u32 na = 0, nret = 0;
    for (u32 i = 0; i < w->nins; i++) { na += w->ins[i].op == O_ALLOCA; nret += w->ins[i].op == O_RET; }
    w->sgi = TA(u32, na + 1);
    for (u32 i = 0; i < w->nins; i++) if (w->ins[i].op == O_ALLOCA) w->sgi[w->nsg++] = i;
    cap += (u64)na * ((u64)nret * 224 + 512);
  }
  w->fbuf = ra(&w->tmp, cap, 64);
  cp = w->fbuf;
  w->clabels = w->nblks + 16;
  w->labels = TA(u32, w->clabels);
  w->lorder = TA(u32, w->clabels);
  w->nlabels = w->nblks;
  w->nbound = 0;
  for (u32 i = 0; i < w->nblks; i++) w->labels[i] = NONE;
  w->cbrs = 2 * w->nedges + 16;
  if (w->nsg) {
    w->sgl = TA(u32, w->nsg);
    for (u32 k = 0; k < w->nsg; k++) w->sgl[k] = new_label();
  }
  w->brs = TA(Br, w->cbrs);
  w->nbrs = 0;
  w->cpool = w->cpfix = 8;
  w->pool = TA(PoolE, 8);
  w->pfix = TA(PoolFix, 8);
  w->npool = w->npfix = 0;
  w->fcr = TA(CallRef, w->nfc + w->nsg + 1);
  w->cfsr = w->nfs + 1;
  w->fsr = TA(StrRef, w->cfsr);
  w->nfcr = w->nfsr = 0;
  w->tmpn = w->tmpmask = w->spadj = 0;
  w->noframe = 0;
  u32 swy = NONE, swx = g.shrink ? sw_check(&swy) : NONE;
  i8 home[MAXP], areg[MAXP];
  u32 gi = 0, vi = 0;
  for (u32 i = 0; i < w->np; i++) {
    home[i] = w->vals[w->pids[i]].reg;
    areg[i] = (i8)(isvec(w->pt[i]) ? vi++ : int_arg_regs[gi++]);
  }
  if (swx == NONE) emit_prologue();
  for (u32 q = 0; q < w->nr; q++) {
    u32 b = w->lay[q], next = q + 1 < w->nr ? w->lay[q + 1] : NONE;
    if (swx != NONE) {
      u8 pre = b == 0 || b == swx;
      if (pre != w->noframe) {
        for (u32 i = 0; i < w->np; i++) w->vals[w->pids[i]].reg = pre ? areg[i] : home[i];
        w->noframe = pre;
      }
    }
    bind(b);
    if (b == swy) emit_prologue();
    for (u32 i = B[b].first; i < B[b].last; i++) {
      Ins *x = &w->ins[i];
      if (x->op == O_NOP) continue;
      w->cur = i;
      emit_ins(x, next);
    }
  }
  if (w->nsg) sg_traps();
  ASSERT((u64)(cp - w->fbuf) <= cap, "fbuf");
}

typedef struct { u32 off; i32 cum; } Cut;
INL u32 shift_at(u32 at, const Cut *cut, u32 ncut, u32 *ci) {
  while (*ci < ncut && cut[*ci].off <= at) (*ci)++;
  return *ci ? (u32)((i32)at - cut[*ci - 1].cum) : at;
}
INL u8 *copy_seg(u8 *o, const u8 *p, u32 n) {
  for (u32 k = 0; k < n; k += 32) _mm256_storeu_si256((__m256i *)(o + k), _mm256_loadu_si256((const __m256i *)(p + k)));
  return o + n;
}
static u8 *nops(u8 *o, u32 n) {
  static const u8 nop[10][9] = {{0}, {0x90}, {0x66, 0x90}, {0x0F, 0x1F, 0x00}, {0x0F, 0x1F, 0x40, 0x00}, {0x0F, 0x1F, 0x44, 0x00, 0x00},
                                {0x66, 0x0F, 0x1F, 0x44, 0x00, 0x00}, {0x0F, 0x1F, 0x80, 0, 0, 0, 0}, {0x0F, 0x1F, 0x84, 0, 0, 0, 0, 0},
                                {0x66, 0x0F, 0x1F, 0x84, 0, 0, 0, 0, 0}};
  while (n) {
    u32 k = n > 9 ? 9 : n;
    memcpy(o, nop[k], k);
    o += k;
    n -= k;
  }
  return o;
}

static void finish_fn(void) {
  Blk *B = w->blks;
  Br *br = w->brs;
  u32 len = coff(), nbr = w->nbrs, padmax = 0, falign = 1;
  for (u32 q = 0; q < w->nr; q++) {
    u32 a = B[w->lay[q]].align;
    if (a) { padmax += a - 1; if (a > falign) falign = a; }
  }
  u32 *nl = TA(u32, w->nlabels + 1), *nat = TA(u32, nbr + 1);
  Cut *cut = TA(Cut, nbr + w->nbound + 1);
  u32 ncut = 0, bi = 0;
  i32 rem = 0;
  for (u32 i = 0; i < nbr; i++) {
    i64 dd = (i64)w->labels[br[i].label] - (i64)(br[i].at + (br[i].cc == 0xFF ? 5 : 6));
    br[i].shrt = g.relax && dd >= -128 + (i64)padmax && dd <= 127 - (i64)padmax;
  }
  for (u32 li = 0; li <= w->nbound; li++) {
    u32 l = li < w->nbound ? w->lorder[li] : NONE, off = l == NONE ? 0xFFFFFFFFu : w->labels[l];
    while (bi < nbr && br[bi].at < off) {
      nat[bi] = (u32)((i32)br[bi].at - rem);
      if (br[bi].shrt) { rem += br[bi].cc == 0xFF ? 3 : 4; cut[ncut++] = (Cut){br[bi].at + 1, rem}; }
      bi++;
    }
    if (l == NONE) break;
    u32 no = (u32)((i32)off - rem);
    if (l < w->nblks && B[l].align) {
      u32 pad = (0u - no) & (B[l].align - 1u);
      if (pad) { rem -= (i32)pad; no += pad; cut[ncut++] = (Cut){off, rem}; }
    }
    nl[l] = no;
  }
  u32 nlen = (u32)((i32)len - rem), pb = w->npool ? (nlen + 7) & ~7u : nlen, total = pb + 8 * w->npool;
  Chunk *C = w->ch;
  if (falign > 1) {
    u32 cur = (u32)(w->code.p - C->code), pad = (0u - cur) & (falign - 1);
    u8 *q = ra(&w->code, pad, 1);
    memset(q, 0xCC, pad);
  }
  u8 *dst = ra(&w->code, (u64)total + 96, 1), *o = dst;
  w->code.p = dst + total;
  u32 prev = 0, li = 0;
  bi = 0;
  for (;;) {
    u32 lo = 0xFFFFFFFFu, ll = NONE;
    if (padmax)
      for (; li < w->nbound; li++) {
        u32 l = w->lorder[li];
        if (l < w->nblks && B[l].align) { lo = w->labels[l]; ll = l; break; }
      }
    u32 bo = bi < nbr ? br[bi].at : 0xFFFFFFFFu;
    if (lo == 0xFFFFFFFFu && bo == 0xFFFFFFFFu) break;
    if (lo <= bo) {
      o = copy_seg(o, w->fbuf + prev, lo - prev);
      o = nops(o, nl[ll] - (u32)(o - dst));
      prev = lo;
      li++;
      continue;
    }
    o = copy_seg(o, w->fbuf + prev, bo - prev);
    u32 here = (u32)(o - dst), tgt = nl[br[bi].label];
    ASSERT(here == nat[bi], "relax");
    if (br[bi].shrt) {
      *o++ = br[bi].cc == 0xFF ? 0xEB : (u8)(0x70 | br[bi].cc);
      *o++ = (u8)(i8)((i32)tgt - (i32)(here + 2));
      prev = bo + (br[bi].cc == 0xFF ? 5 : 6);
    } else if (br[bi].cc == 0xFF) {
      *o++ = 0xE9;
      u32 r = tgt - (here + 5);
      memcpy(o, &r, 4);
      o += 4;
      prev = bo + 5;
    } else {
      *o++ = 0x0F;
      *o++ = (u8)(0x80 | br[bi].cc);
      u32 r = tgt - (here + 6);
      memcpy(o, &r, 4);
      o += 4;
      prev = bo + 6;
    }
    bi++;
  }
  o = copy_seg(o, w->fbuf + prev, len - prev);
  ASSERT((u32)(o - dst) == nlen, "relax len");
  while ((u32)(o - dst) < pb) *o++ = 0xCC;
  for (u32 i = 0; i < w->npool; i++) { memcpy(o, &w->pool[i].bits, 8); o += 8; }
  u32 ci = 0, foff = (u32)(dst - C->code);
  for (u32 i = 0; i < w->npfix; i++) {
    u32 at = shift_at(w->pfix[i].at, cut, ncut, &ci), r = pb + 8 * w->pfix[i].idx - (at + 4);
    memcpy(dst + at, &r, 4);
  }
  FnRec *F = &C->fns[C->nfns++];
  *F = (FnRec){.ns = w->fname_s, .nn = w->fname_n, .nh = fn_hash(src + w->fname_s, w->fname_n), .off = foff, .size = total, .cr0 = C->ncr, .ncr = w->nfcr,
               .sr0 = C->nsr, .nsr = w->nfsr, .chunk = (u32)(C - g.chunks), .is = w->item_s, .ie = w->item_e, .nins = w->nins, .np = w->np, .ret = w->ret,
               .falign = (u8)falign, .key = w->key, .eff_s = w->eff_s, .eff_e = w->eff_e, .nreq = w->nreq, .nens = w->nens, .eff_decl = w->eff_decl,
               .eff_local = w->eff};
  for (u32 i = 0; i < w->np; i++) F->sig |= (u64)w->pt[i] << (4 * i);
  ci = 0;
  CallRef *cr = ra(&w->crg, sizeof(CallRef) * (u64)w->nfcr, 8);
  for (u32 i = 0; i < w->nfcr; i++) { cr[i] = w->fcr[i]; cr[i].at = foff + shift_at(cr[i].at, cut, ncut, &ci); }
  C->ncr += w->nfcr;
  ci = 0;
  StrRef *sr = ra(&w->srg, sizeof(StrRef) * (u64)w->nfsr, 8);
  for (u32 i = 0; i < w->nfsr; i++) { sr[i] = w->fsr[i]; sr[i].at = foff + shift_at(sr[i].at, cut, ncut, &ci); }
  C->nsr += w->nfsr;
}

static void fn_arrays(u32 nt) {
  w->ht = (Slot *)w->hrg.p;
  u64 hs = 128;
  while (hs * 5 < 2ull * nt && (u8 *)(w->ht + 2 * hs) <= w->hrg.end) hs *= 2;
  w->hmask = (u32)hs - 1;
  hpop_to((u8 *)(w->ht + hs));
  w->hcount = 0;
  w->cvals = nt + 8;
  w->vals = TA(Val, w->cvals);
  w->vns = TA(u32, w->cvals);
  w->cins = nt / 2 + 8;
  w->ins = TA(Ins, w->cins);
  w->cblks = nt / 4 + 8;
  w->blks = TA(Blk, w->cblks);
  w->cedges = nt / 4 + 8;
  w->edges = TA(Edge, w->cedges);
  w->cxargs = nt + 8;
  w->xargs = TA(u32, w->cxargs);
  w->cbpar = nt / 2 + 8;
  w->bpar = TA(u32, w->cbpar);
  w->cfc = nt / 4 + 4;
  w->fcalls = TA(FCall, w->cfc);
  w->cfs = 4;
  w->fstrs = TA(FStr, w->cfs);
  w->nvals = w->nins = w->nblks = w->nedges = w->nxargs = w->nbpar = w->nfc = w->nfs = 0;
  w->alloca_cur = 0;
  w->has_mem = w->has_hint = 0;
  w->cur = NONE;
  w->term = 1;
}

static void parse_item(u32 s, u32 e) {
  u64 t0 = __rdtsc();
  w->tmp.p = w->tmp0;
  w->gen++;
  w->item_s = s;
  w->item_e = e;
  w->toks = TA(u32, 2 * (u64)(e - s) + 160);
  u32 nt = w->ntok = lex(s, e, w->toks);
  u64 t1 = __rdtsc();
  fn_arrays(nt);
  tp = w->toks + 2;
  w->has_bar = 0;
  if (w->kernel == 1 || w->kernel == 3) {
    if (TKE - TKS != 2 || src[TKS] != 'f' || src[TKS + 1] != 'n') fail("syntax", TKS, TKE, "kernel fn");
    tp += 2;
  }
  u32 ns = TKS, nn = TKE - TKS;
  if (UNLIKELY(!idok(src + ns, nn))) fail("syntax", ns, TKE, "fn name");
  w->fname_s = ns;
  w->fname_n = nn;
  tp += 2;
  expect('(');
  w->np = (u8)parse_params(1, w->pids, w->pt);
  if (UNLIKELY(TKE - TKS != 2 || src[TKS] != '-' || src[TKS + 1] != '>')) fail("syntax", TKS, TKE, "->");
  tp += 2;
  int rt = ptype(src + TKS, TKE - TKS);
  if (UNLIKELY(rt < 0)) unknown_type_fail(TKS, TKE);
  w->ret = (u8)rt;
  tp += 2;
  w->inl = w->inl_depth = 0;
  if (TKE - TKS == 7 && !memcmp(src + TKS, "@inline", 7)) {
    tp += 2;
    w->inl = 1;
    if (tok_is('(')) {
      tp += 2;
      u64 v = tok_uint("inline depth 0..6");
      if (v > 6) fail("bad_literal", tp[-2], tp[-1], "inline depth 0..6");
      w->inl_depth = (u8)v;
      expect(')');
    }
  }
  w->noinl = 0;
  if (TKE - TKS == 9 && !memcmp(src + TKS, "@noinline", 9)) {
    if (w->inl) fail("syntax", TKS, TKE, "@inline or @noinline, not both");
    tp += 2;
    w->noinl = 1;
  }
  if (UNLIKELY(TKE - TKS == 7 && !memcmp(src + TKS, "@inline", 7))) fail("syntax", TKS, TKE, "@inline or @noinline, not both");
  w->eff = w->eff_decl = 0;
  w->eff_s = w->eff_e = 0;
  w->nreq = w->nens = w->nchk = 0;
  w->post_blk = w->pend_edge = NONE;
  w->first_user = 1;
  w->wg[0] = 64;
  w->lds_bytes = 0;
  w->spec_used = 0;
  w->wg[1] = w->wg[2] = 1;
  if (w->kernel == 2) {
    int bad = is256(w->ret);
    for (u32 i = 0; i < w->np; i++) bad |= is256(w->pt[i]);
    if (bad) fail("not_in_kernel", ns, tp[-1], "fn called from a kernel: params and result i64|ptr|bool|f32|f64|void");
  } else if (w->kernel) {
    if (w->ret != TV) fail("kernel_sig", ns, tp[-1], "kernel fn returns void");
    for (u32 i = 0; i < w->np; i++)
      if (w->pt[i] == TB || is256(w->pt[i]) || is128(w->pt[i])) fail("kernel_sig", ns, tp[-1], "kernel params are i64|i32|ptr|f32|f64 (pass vectors through memory)");
    if (w->inl) fail("not_in_kernel", ns, tp[-1], "no @inline on kernels");
    if (w->noinl) fail("not_in_kernel", ns, tp[-1], "no @noinline on kernels");
  }
  int have_req = 0;
  u32 *kreq = 0;
  while (UNLIKELY(!tok_is('{'))) {
    u32 hs = TKS, hn = TKE - TKS;
    if (hn == 7 && !memcmp(src + hs, "effects", 7)) {
      if (w->eff_e) fail("duplicate_clause", hs, TKE, "one effects clause");
      tp += 2;
      w->eff_s = TKS;
      expect('[');
      for (;;) {
        u32 es = TKS, ee = TKE, cm = ee > es && src[ee - 1] == ',', k = 0;
        while (decl_names[k] && !(slen(decl_names[k]) == ee - es - cm && !memcmp(src + es, decl_names[k], ee - es - cm))) k++;
        if (!decl_names[k]) fail("unknown_effect", es, ee - cm, "pure|no_syscall|no_alloc|leaf");
        w->eff_decl |= (u8)(1u << k);
        tp += 2;
        if (!cm) break;
      }
      expect(']');
      w->eff_e = tp[-1];
    } else if (hn == 6 && !memcmp(src + hs, "shared", 6) && (w->kernel == 1 || w->kernel == 3)) {
      tp += 2;
      expect('[');
      u64 v;
      if (!pint(src + TKS, TKE - TKS, &v) || !v || v > 49152 || (v & 3)) fail("bad_literal", TKS, TKE, "shared bytes 4..49152, multiple of 4");
      w->lds_bytes = (u32)v;
      tp += 2;
      expect(']');
    } else if (hn == 9 && !memcmp(src + hs, "workgroup", 9) && w->kernel) {
      tp += 2;
      expect('[');
      u32 wgs = TKS;
      for (int k = 0; k < 3; k++) {
        u32 vs = TKS, ve = TKE - (k < 2);
        u64 v;
        if (ve <= vs || (k < 2 && src[ve] != ',') || !pint(src + vs, ve - vs, &v) || !v || v > 1024) fail("bad_literal", vs, TKE, "workgroup size 1..1024");
        w->wg[k] = (u32)v;
        tp += 2;
      }
      if ((u64)w->wg[0] * w->wg[1] * w->wg[2] > 1024) fail("bad_literal", wgs, TKS, "workgroup total x*y*z <= 1024");
      expect(']');
    } else if ((hn == 7 && !memcmp(src + hs, "require", 7)) || (hn == 6 && !memcmp(src + hs, "ensure", 6))) {
      int ens = hn == 6;
      if (ens ? w->post_blk != NONE : have_req) fail("duplicate_clause", hs, TKE, ens ? "one ensure clause" : "one require clause");
      tp += 2;
      if ((w->kernel == 1 || w->kernel == 2) && !g.contracts_on) {
        while (!tok_is('}')) { if (TKE == TKS) fail("syntax", TKS, TKE, "}"); tp += 2; }
        tp += 2;
        continue;
      }
      if (w->kernel == 3 && !ens) {
        have_req = 1;
        kreq = tp;
        while (!tok_is('}')) { if (TKE == TKS) fail("syntax", TKS, TKE, "}"); tp += 2; }
        tp += 2;
        continue;
      }
      if (!w->nblks) anon_blk();
      if (ens) { w->post_blk = anon_blk(); parse_contract(1, w->post_blk); }
      else { have_req = 1; parse_contract(0, 0); }
    } else fail("syntax", hs, TKE, "effects | require | ensure | {");
  }
  if (w->kernel == 3) {
    u32 b0 = w->nblks ? 0 : anon_blk(), pcv = val_new(TP, 0, 0, NONE), ctx = val_new(TP, 0, 0, NONE);
    w->cur = b0;
    w->blks[b0].first = w->nins;
    Ins *y = ins_slot();
    for (u32 i = 0; i < w->np; i++) {
      u32 pv = pcv;
      if (i) pv = kcpu_addr(&y, pcv, val_new(TI, VF_CONST, 8ull * i, NONE), 0);
      else w->vals[pcv].nuse++;
      *y = mkb(O_LOAD, w->pt[i], 0, pv, NONE);
      y->dst = w->pids[i];
      w->vals[w->pids[i]].def = w->nins++;
      y = ins_slot();
    }
    if (w->lds_bytes) {
      u32 pv = kcpu_addr(&y, ctx, val_new(TI, VF_CONST, 72, NONE), 0);
      w->vals[pv].nuse++;
      w->klds = hid_ins(&y, mkb(O_LOAD, TP, 0, pv, NONE));
    }
    w->kctx = ctx;
    w->kpc = pcv;
    w->pids[0] = pcv;
    w->pids[1] = ctx;
    w->pt[0] = w->pt[1] = TP;
    w->np = 2;
    w->has_mem = 1;
    if (kreq) {
      u32 rb = anon_blk();
      *PUSH(w->edges, w->nedges, w->cedges) = (Edge){.blk = rb, .xa = w->nxargs};
      Ins j = mk(O_BR, TV);
      j.aux = w->nedges - 1;
      ins_push(j);
      w->blks[b0].last = w->nins;
      u32 *sv = tp;
      tp = kreq;
      parse_contract(0, rb);
      tp = sv;
    } else {
      *PUSH(w->edges, w->nedges, w->cedges) = (Edge){.blk = 0, .xa = w->nxargs};
      w->pend_edge = w->nedges - 1;
      Ins j = mk(O_BR, TV);
      j.aux = w->pend_edge;
      ins_push(j);
      w->blks[b0].last = w->nins;
    }
    have_req = 1;
  }
  if (w->nblks && !have_req) {
    w->blks[0].first = w->nins;
    *PUSH(w->edges, w->nedges, w->cedges) = (Edge){.blk = 0, .xa = w->nxargs};
    w->pend_edge = w->nedges - 1;
    Ins j = mk(O_BR, TV);
    j.aux = w->pend_edge;
    ins_push(j);
    w->blks[0].last = w->nins;
  }
  w->cur = NONE;
  w->term = 1;
  expect('{');
  parse_body();
  if (UNLIKELY(TKE != TKS)) {
    const char *h = (src[TKS] == '#' || src[TKS] == ';' || (TKE - TKS >= 2 && src[TKS] == '/' && src[TKS + 1] == '/'))
      ? "Rig has no comment syntax (remove comments)"
      : "top-level items (fn, kernel fn, soa, const, data, import) must start at column 0 with no leading spaces";
    fail_ex("syntax", TKS, TKE, "fn|soa at line start", 0, h);
  }
  if (UNLIKELY(w->first_user)) fail("empty_fn", ns, ns + nn, "at least one block");
  if (UNLIKELY(!w->term)) fail_ex("missing_terminator", tp[-2], tp[-1], "br|ret before }", 0, "every block must end with 'br target(args)' or 'ret' before '}'");
  w->blks[w->cur].last = w->nins;
  for (u32 i = 0; i < w->nblks; i++)
    if (UNLIKELY(!w->blks[i].defined)) {
      u32 best_sc[3] = {999, 999, 999}, best_b[3] = {0, 0, 0}, nb = 0;
      for (u32 j = 0; j < w->nblks; j++) {
        if (!w->blks[j].defined || !w->blks[j].nn) continue;
        u32 sc = fuzzy_score(src + w->blks[i].ns, w->blks[i].nn, src + w->blks[j].ns, w->blks[j].nn);
        if (sc >= 999) continue;
        u32 pos = nb < 3 ? nb++ : 3;
        while (pos > 0 && (sc < best_sc[pos - 1] || (sc == best_sc[pos - 1] && w->blks[j].ns < w->blks[best_b[pos - 1]].ns))) {
          if (pos < 3) { best_sc[pos] = best_sc[pos - 1]; best_b[pos] = best_b[pos - 1]; }
          pos--;
        }
        if (pos < 3) { best_sc[pos] = sc; best_b[pos] = j; }
      }
      char h[220];
      Bw b = {h, h + 210};
      if (nb) {
        bs(&b, "did you mean: ");
        for (u32 k = 0; k < nb && (!k || best_sc[k] <= best_sc[0] + 6); k++) {
          if (k) bs(&b, ", ");
          bsn(&b, src + w->blks[best_b[k]].ns, w->blks[best_b[k]].nn > 24 ? 24 : w->blks[best_b[k]].nn);
        }
      }
      *b.p = 0;
      fail_ex("undef_block", w->blks[i].ns, w->blks[i].ns + w->blks[i].nn, "defined block label", 0, h[0] ? h : 0);
    }
  for (u32 i = 0; i < w->nedges; i++) {
    Edge *E = &w->edges[i];
    Blk *B = &w->blks[E->blk];
    int ok = E->na == B->np;
    for (u32 j = 0; ok && j < E->na; j++) ok = w->vals[w->xargs[E->xa + j]].type == w->vals[w->bpar[B->pa + j]].type;
    if (UNLIKELY(!ok)) {
      char h[280];
      Bw b = {h, h + 270};
      bs(&b, "block '");
      bsn(&b, src + B->ns, B->nn > 24 ? 24 : B->nn);
      bs(&b, "' expects (");
      for (u32 j = 0; j < B->np; j++) { if (j) bs(&b, ", "); bs(&b, tname[w->vals[w->bpar[B->pa + j]].type]); }
      bs(&b, "), got (");
      for (u32 j = 0; j < E->na; j++) { if (j) bs(&b, ", "); bs(&b, tname[w->vals[w->xargs[E->xa + j]].type]); }
      bs(&b, ")");
      *b.p = 0;
      fail_ex("block_args", E->s, E->e, "args matching block params", 0, h);
    }
  }
  w->ph[PH_LEX] += t1 - t0;
  w->ph[PH_PARSE] += __rdtsc() - t1;
}

INL void use1(u32 v) { if (!(w->vals[v].fl & VF_CONST)) w->vals[v].nuse++; }
static u32 copy_edge(const Tmpl *T, u32 e, const u32 *vmap, const u32 *bmap) {
  const Edge *te = &T->edges[e];
  Edge E = {.blk = bmap[te->blk], .xa = w->nxargs, .na = te->na, .s = te->s, .e = te->e};
  for (u32 j = 0; j < te->na; j++) { u32 a = vmap[T->xargs[te->xa + j]]; xpush(a); use1(a); }
  *PUSH(w->edges, w->nedges, w->cedges) = E;
  return w->nedges - 1;
}
static u32 expand(const Tmpl *T, const u32 *args, u32 d, int top) {
  u32 *vmap = TA(u32, T->nvals + 1), *bmap = TA(u32, T->nblks + 1);
  for (u32 i = 0; i < T->nvals; i++) vmap[i] = val_new(T->vals[i].type, T->vals[i].fl & (VF_CONST | VF_REDUCE), T->vals[i].bits, NONE);
  for (u32 j = 0; j < T->np; j++) vmap[T->pids[j]] = args[j];
  int splice = !top && T->nblks == 1 && T->ins[T->blks[0].last - 1].op == O_RET;
  for (u32 b = 0; b < T->nblks && !splice; b++) bmap[b] = anon_blk();
  u32 cont = NONE, res = NONE;
  if (!top && !splice) {
    cont = anon_blk();
    if (T->ret != TV) res = val_new(T->ret, 0, 0, NONE);
    Ins x = mk(O_BR, TV);
    *PUSH(w->edges, w->nedges, w->cedges) = (Edge){.blk = bmap[0], .xa = w->nxargs};
    x.aux = w->nedges - 1;
    ins_push(x);
    w->blks[w->cur].last = w->nins;
  }
  u32 abase = w->alloca_cur;
  w->alloca_cur += T->alloca_cur;
  w->has_mem |= T->has_mem;
  w->has_hint |= T->has_hint;
  for (u32 b = 0; b < T->nblks; b++) {
    const Blk *tb = &T->blks[b];
    if (!splice) {
      u32 nb = bmap[b];
      w->cur = nb;
      w->blks[nb].first = w->nins;
      w->blks[nb].np = tb->np;
      w->blks[nb].pa = w->nbpar;
      w->blks[nb].align = tb->align;
      w->blks[nb].unroll = tb->unroll;
      for (u32 j = 0; j < tb->np; j++) *PUSH(w->bpar, w->nbpar, w->cbpar) = vmap[T->bpar[tb->pa + j]];
    }
    for (u32 i = tb->first; i < tb->last; i++) {
      Ins x = T->ins[i];
      switch (x.op) {
      case O_RET:
        if (splice) { if (x.a != NONE) res = vmap[x.a]; continue; }
        if (top) { if (x.a != NONE) { x.a = vmap[x.a]; use1(x.a); } break; }
        {
          Edge E = {.blk = cont, .xa = w->nxargs};
          if (x.a != NONE) { u32 a = vmap[x.a]; xpush(a); use1(a); E.na = 1; }
          *PUSH(w->edges, w->nedges, w->cedges) = E;
          x = mk(O_BR, TV);
          x.aux = w->nedges - 1;
        }
        break;
      case O_BR: x.aux = copy_edge(T, x.aux, vmap, bmap); break;
      case O_BRC:
        x.a = vmap[x.a];
        use1(x.a);
        x.aux = copy_edge(T, x.aux, vmap, bmap);
        x.aux2 = copy_edge(T, x.aux2, vmap, bmap);
        break;
      case O_CALL: {
        const FCall *fc = &T->fcalls[x.aux];
        u32 a2[MAXP];
        for (u32 j = 0; j < x.nx; j++) a2[j] = vmap[T->xargs[x.xa + j]];
        if (d < T->depth && fc->nh == T->nh && fc->nn == T->nn && !memcmp(src + fc->ns, src + T->ns, T->nn)) {
          u32 r = expand(T, a2, d + 1, 0);
          if (x.dst != NONE) vmap[x.dst] = r;
          continue;
        }
        x.xa = w->nxargs;
        for (u32 j = 0; j < x.nx; j++) { xpush(a2[j]); use1(a2[j]); }
        x.aux = w->nfc;
        *PUSH(w->fcalls, w->nfc, w->cfc) = *fc;
        break;
      }
      case O_ICALL:
        x.a = vmap[x.a];
        use1(x.a);
      /* fallthrough */
      case O_SYS: {
        u32 xa = w->nxargs;
        for (u32 j = 0; j < x.nx; j++) { u32 a = vmap[T->xargs[x.xa + j]]; xpush(a); use1(a); }
        x.xa = xa;
        break;
      }
      case O_ALLOCA: x.aux += abase; break;
      case O_TRAP:
      case O_STR:
        *PUSH(w->fstrs, w->nfs, w->cfs) = T->fstrs[x.aux];
        x.aux = w->nfs - 1;
        break;
      case O_SPAWN:
      case O_FNADDR:
        *PUSH(w->fcalls, w->nfc, w->cfc) = T->fcalls[x.aux];
        x.aux = w->nfc - 1;
        if (x.a != NONE) { x.a = vmap[x.a]; use1(x.a); }
        if (x.b != NONE) { x.b = vmap[x.b]; use1(x.b); }
        if (x.c != NONE) { x.c = vmap[x.c]; use1(x.c); }
        break;
      default:
        if (x.a != NONE) { x.a = vmap[x.a]; use1(x.a); }
        if (x.b != NONE) { x.b = vmap[x.b]; use1(x.b); }
        if (x.c != NONE) { x.c = vmap[x.c]; use1(x.c); }
        break;
      }
      if (x.dst != NONE) { x.dst = vmap[x.dst]; w->vals[x.dst].def = w->nins; }
      ins_push(x);
    }
    if (!splice) w->blks[w->cur].last = w->nins;
  }
  if (splice) return res;
  if (top) { w->term = 1; return NONE; }
  w->cur = cont;
  w->blks[cont].first = w->nins;
  w->blks[cont].pa = w->nbpar;
  if (res != NONE) { w->blks[cont].np = 1; *PUSH(w->bpar, w->nbpar, w->cbpar) = res; }
  w->term = 0;
  return res;
}

static void *keep(const void *p, u64 n) {
  void *q = ra(&w->meta, n + 8, 8);
  memcpy(q, p, n);
  return q;
}
static void tmpl_save(Item *it) {
  Tmpl *T = &g.tmpls[g.ntmpl];
  memset(T, 0, sizeof *T);
  T->ns = w->fname_s;
  T->nn = w->fname_n;
  T->nh = fn_hash(src + T->ns, T->nn);
  if (tmpl_find(T->nh, src + T->ns, T->nn)) fail("redefined_fn", T->ns, T->ns + T->nn, "unique fn name");
  T->np = w->np;
  T->ret = w->ret;
  T->depth = w->inl_depth;
  T->has_mem = w->has_mem;
  T->has_hint = w->has_hint;
  T->eff = w->eff;
  T->eff_decl = w->eff_decl;
  T->eff_s = w->eff_s;
  T->eff_e = w->eff_e;
  T->nreq = w->nreq;
  T->nens = w->nens;
  for (u32 i = 0; i < w->np; i++) { T->pt[i] = w->pt[i]; T->pids[i] = w->pids[i]; T->sig |= (u64)w->pt[i] << (4 * i); }
  T->nvals = w->nvals; T->nins = w->nins; T->nblks = w->nblks; T->nedges = w->nedges;
  T->nxargs = w->nxargs; T->nbpar = w->nbpar; T->nfc = w->nfc; T->nfs = w->nfs; T->alloca_cur = w->alloca_cur;
  T->vals = keep(w->vals, sizeof(Val) * (u64)w->nvals);
  T->ins = keep(w->ins, sizeof(Ins) * (u64)w->nins);
  T->blks = keep(w->blks, sizeof(Blk) * (u64)w->nblks);
  T->edges = keep(w->edges, sizeof(Edge) * (u64)w->nedges);
  T->xargs = keep(w->xargs, 4ull * w->nxargs);
  T->bpar = keep(w->bpar, 4ull * w->nbpar);
  T->fcalls = keep(w->fcalls, sizeof(FCall) * (u64)w->nfc);
  T->fstrs = keep(w->fstrs, sizeof(FStr) * (u64)w->nfs);
  u32 h = (u32)T->nh & g.tm_mask;
  while (g.tm_ht[h]) h = (h + 1) & g.tm_mask;
  it->t = g.ntmpl;
  g.tm_ht[h] = ++g.ntmpl;
}

static u8 *map_anon(u64 n);
INL u64 mum(u64 a, u64 b) {
  __uint128_t m = (__uint128_t)a * b;
  return (u64)m ^ (u64)(m >> 64);
}
static K16 hash_text(const u8 *p, u32 n, K16 seed) {
  u64 a = 0x9E3779B97F4A7C15ull ^ n ^ seed.a, b = 0xD6E8FEB86659FD93ull ^ seed.b;
  u32 i = 0;
  for (; i + 16 <= n; i += 16) {
    u64 x = ld64(p + i), y = ld64(p + i + 8);
    a = mum(a ^ x, 0xA0761D6478BD642Full ^ y) + b;
    b = mum(b ^ y, 0xE7037ED1A0B428DBull ^ x) + a;
  }
  if (i < n) {
    K16 k = key16(p + i, n - i);
    a = mum(a ^ k.a, 0x8EBC6AF09C88C6E3ull ^ k.b) + b;
    b = mum(b ^ k.b, 0x589965CC75374CC3ull ^ k.a) + a;
  }
  return (K16){mum(a, b ^ 0x1D8E4E27C47D124Full), mum(b, a ^ 0xEB44ACCAB455D165ull)};
}
#define CACHE_MAGIC 0x45434752u
static const CHdr *cache_find(K16 k, u32 text_len) {
  u32 h = (u32)k.a & g.cmask;
  while (g.cht[h]) {
    const CHdr *e = g.cht[h];
    if (e->ka == k.a && e->kb == k.b && e->text_len == text_len) return e;
    h = (h + 1) & g.cmask;
  }
  return 0;
}
static void cache_load(void) {
  long fd = sc(SYS_open, (long)g.cache_path, 0, 0, 0, 0, 0);
  g.cmask = 15;
  u32 n = 0;
  if (fd >= 0) {
    u64 st[18];
    if (sc(SYS_fstat, fd, (long)st, 0, 0, 0, 0) == 0 && st[6] >= 16 && st[6] < (1ull << 40)) {
      long r = sc(SYS_mmap, 0, (long)st[6], 1, 0x8002, fd, 0);
      if (!(r < 0 && r > -4096)) {
        const u8 *b = (const u8 *)r;
        if (!memcmp(b, "RIGCACHE", 8) && ld32(b + 8) == RIGC_VERSION) {
          g.cache = b;
          u64 off = 16;
          while (off + sizeof(CHdr) <= st[6]) {
            const CHdr *e = (const CHdr *)(b + off);
            if (e->magic != CACHE_MAGIC || e->len < sizeof(CHdr) || (e->len & 7) || off + e->len > st[6]) break;
            n++;
            off += e->len;
          }
          g.cache_len = off;
        }
      }
    }
    sc(SYS_close, fd, 0, 0, 0, 0, 0);
  }
  while (g.cmask < 2 * n + 2) g.cmask = g.cmask * 2 + 1;
  g.cht = (const CHdr **)map_anon(8ull * (g.cmask + 1));
  for (u64 off = 16; off < g.cache_len;) {
    const CHdr *e = (const CHdr *)(g.cache + off);
    u32 h = (u32)e->ka & g.cmask;
    while (g.cht[h] && !(g.cht[h]->ka == e->ka && g.cht[h]->kb == e->kb && g.cht[h]->text_len == e->text_len)) h = (h + 1) & g.cmask;
    g.cht[h] = e;
    off += e->len;
  }
  g.cache_on = 1;
}
static void fn_from_cache(const Item *it, const CHdr *h) {
  Chunk *C = w->ch;
  if (h->falign > 1) {
    u32 cur = (u32)(w->code.p - C->code), pad = (0u - cur) & (h->falign - 1u);
    u8 *q = ra(&w->code, pad, 1);
    memset(q, 0xCC, pad);
  }
  const CCr *cc = (const CCr *)(h + 1);
  const CSr *cs = (const CSr *)(cc + h->ncr);
  const u8 *blob = (const u8 *)(cs + h->nsr), *code = (const u8 *)h + h->len - ((h->code_len + 7) & ~7u);
  u8 *dst = ra(&w->code, (u64)h->code_len + 64, 1);
  w->code.p = dst + h->code_len;
  memcpy(dst, code, h->code_len);
  u32 foff = (u32)(dst - C->code);
  FnRec *F = &C->fns[C->nfns++];
  *F = (FnRec){.ns = it->s + h->name_off, .nn = h->name_len, .sig = h->sig, .off = foff, .size = h->code_len, .cr0 = C->ncr, .ncr = h->ncr, .sr0 = C->nsr,
               .nsr = h->nsr, .chunk = (u32)(C - g.chunks), .is = it->s, .ie = it->e, .nins = h->nins, .np = h->np, .ret = h->ret, .falign = h->falign,
               .key = (K16){h->ka, h->kb}, .ce = h, .eff_s = it->s + h->eff_s, .eff_e = it->s + h->eff_e, .nreq = h->nreq, .nens = h->nens,
               .eff_decl = h->eff_decl, .eff_local = h->eff_local};
  F->nh = fn_hash(src + F->ns, F->nn);
  CallRef *cr = ra(&w->crg, sizeof(CallRef) * (u64)h->ncr, 8);
  for (u32 i = 0; i < h->ncr; i++) {
    int out = cc[i].flags & 1;
    cr[i] = (CallRef){.at = foff + cc[i].at, .ns = out ? F->ns : it->s + cc[i].s_rel, .nn = cc[i].nn, .nh = cc[i].nh, .sig = cc[i].sig,
                      .s = out ? F->ns : it->s + cc[i].s_rel, .e = out ? F->ns + F->nn : it->s + cc[i].e_rel, .na = cc[i].na, .ret = cc[i].ret,
                      .kind = (u8)(cc[i].flags >> 1), .np = blob + cc[i].pos};
  }
  C->ncr += h->ncr;
  StrRef *sr = ra(&w->srg, sizeof(StrRef) * (u64)h->nsr, 8);
  for (u32 i = 0; i < h->nsr; i++) sr[i] = (StrRef){foff + cs[i].at, cs[i].n, blob + cs[i].pos, (u8)cs[i].raw};
  C->nsr += h->nsr;
  w->st_ins += h->nins;
  w->st_fns++;
}
static u64 ent_size(const Chunk *C, const FnRec *F) {
  u64 blob = 0;
  for (u32 i = 0; i < F->ncr; i++) blob += C->crefs[F->cr0 + i].nn;
  for (u32 i = 0; i < F->nsr; i++) blob += C->srefs[F->sr0 + i].n;
  return sizeof(CHdr) + sizeof(CCr) * (u64)F->ncr + sizeof(CSr) * (u64)F->nsr + ((blob + 7) & ~7ull) + ((F->size + 7) & ~7ull);
}
static u8 *ent_write(u8 *o, const Chunk *C, const FnRec *F) {
  u64 len = ent_size(C, F);
  memset(o, 0, len);
  CHdr *h = (CHdr *)o;
  *h = (CHdr){CACHE_MAGIC, (u32)len, F->key.a, F->key.b, F->ie - F->is, F->size, F->ncr, F->nsr, F->ns - F->is, F->nn, F->sig, F->nins, F->np, F->ret, F->falign, 0,
              F->eff_e ? F->eff_s - F->is : 0, F->eff_e ? F->eff_e - F->is : 0, F->nreq, F->nens, F->eff_decl, F->eff_local, {0}};
  CCr *cc = (CCr *)(h + 1);
  CSr *cs = (CSr *)(cc + F->ncr);
  u8 *blob = (u8 *)(cs + F->nsr);
  u32 pos = 0;
  for (u32 i = 0; i < F->ncr; i++) {
    const CallRef *r = &C->crefs[F->cr0 + i];
    int out = r->s < F->is || r->e > F->ie;
    cc[i] = (CCr){r->at - F->off, pos, r->nn, out ? 0 : r->s - F->is, out ? 0 : r->e - F->is, (u32)out | (u32)r->kind << 1, r->nh, r->sig, r->na, r->ret, {0}};
    memcpy(blob + pos, r->np, r->nn);
    pos += r->nn;
  }
  for (u32 i = 0; i < F->nsr; i++) {
    const StrRef *r = &C->srefs[F->sr0 + i];
    cs[i] = (CSr){r->at - F->off, pos, r->n, r->raw};
    memcpy(blob + pos, r->p, r->n);
    pos += r->n;
  }
  memcpy(o + len - ((F->size + 7) & ~7u), C->code + F->off, F->size);
  return o + len;
}
static void cache_save(void) {
  u64 newb = 0, liveb = 0;
  for (u32 c = 0; c < g.nchunks; c++)
    for (u32 i = 0; i < g.chunks[c].nfns; i++) {
      const FnRec *F = &g.chunks[c].fns[i];
      if (F->ce) liveb += F->ce->len; else newb += ent_size(&g.chunks[c], F);
    }
  int rewrite = !g.cache || g.cache_len > 4 * (liveb + newb) + (1u << 20);
  if (!newb && !rewrite) return;
  u64 cap = 16 + newb + (rewrite ? liveb : 0);
  u8 *buf = map_anon(cap + 4096), *o = buf;
  if (rewrite) {
    memcpy(o, "RIGCACHE", 8);
    u32 v = RIGC_VERSION;
    memcpy(o + 8, &v, 4);
    o += 16;
  }
  for (u32 c = 0; c < g.nchunks; c++)
    for (u32 i = 0; i < g.chunks[c].nfns; i++) {
      const FnRec *F = &g.chunks[c].fns[i];
      if (!F->ce) o = ent_write(o, &g.chunks[c], F);
      else if (rewrite) { memcpy(o, F->ce, F->ce->len); o += F->ce->len; }
    }
  char tmp[4200];
  const char *path = g.cache_path;
  if (rewrite) {
    u32 n = slen(g.cache_path);
    if (n > 4000) return;
    memcpy(tmp, g.cache_path, n);
    memcpy(tmp + n, ".tmp", 5);
    path = tmp;
  }
  long fd = sc(SYS_open, (long)path, rewrite ? 0x241 : 0x401, 0644, 0, 0, 0);
  if (fd < 0) return;
  wr((int)fd, (const char *)buf, (u64)(o - buf));
  sc(SYS_close, fd, 0, 0, 0, 0, 0);
  if (rewrite) sc(82, (long)tmp, (long)g.cache_path, 0, 0, 0, 0);
}

static u32 push_edge(u32 blk) {
  *PUSH(w->edges, w->nedges, w->cedges) = (Edge){.blk = blk, .xa = w->nxargs};
  return w->nedges - 1;
}
INL void edge_arg(u32 e, u32 v) { xpush(v); use1(v); w->edges[e].na++; }
static u32 emit_bin(u8 op, u8 sub, u8 t, u8 rt, u32 a, u32 b) {
  u32 d = val_new(rt, 0, 0, NONE);
  Ins x = mk(op, t);
  x.sub = sub;
  x.a = a;
  x.b = b;
  x.dst = d;
  use1(a);
  use1(b);
  w->vals[d].def = w->nins;
  ins_push(x);
  return d;
}
static void emit_brc(u32 c, u32 e1, u32 e2) {
  Ins x = mk(O_BRC, TV);
  x.a = c;
  x.sub = 128;
  x.aux = e1;
  x.aux2 = e2;
  use1(c);
  ins_push(x);
}
static __attribute__((noreturn)) void bad_unroll(u32 l, const char *why) {
  Blk *L = &w->blks[l];
  if (L->nn) fail("bad_unroll", L->ns, L->ns + L->nn, why);
  fail("bad_unroll", w->fname_s, w->fname_s + w->fname_n, why);
}
static void unroll_block(u32 l) {
  u32 n = w->blks[l].unroll, f0 = w->blks[l].first, l0 = w->blks[l].last, np = w->blks[l].np, pa0 = w->blks[l].pa, nv0 = w->nvals;
  u8 al = w->blks[l].align;
  Ins T = w->ins[l0 - 1];
  if (T.op != O_BRC) bad_unroll(l, "block ending in br %more, self(...), exit(...)");
  u32 e1 = T.aux, e2 = T.aux2, exitb = w->edges[e2].blk;
  if (w->edges[e1].blk != l || exitb == l) bad_unroll(l, "block ending in br %more, self(...), exit(...)");
  Val *V = w->vals;
  u32 c = T.a, ci = V[c].def;
  if ((V[c].fl & VF_CONST) || ci == NONE || ci < f0 || ci >= l0 || w->ins[ci].op != O_CMP || w->ins[ci].t != TI || w->ins[ci].sub != C_LT || (w->ins[ci].fl & F_UNS) || V[c].nuse != 1)
    bad_unroll(l, "%more: bool = lt.i64 %next, %bound used only by the br");
  u32 i2 = w->ins[ci].a, bound = w->ins[ci].b, di = V[i2].def;
  if ((V[i2].fl & VF_CONST) || di == NONE || di < f0 || di >= l0 || w->ins[di].op != O_BIN || w->ins[di].t != TI || w->ins[di].sub != B_ADD)
    bad_unroll(l, "%next: i64 = add.i64 %i, STEP:i64 with %i a block param");
  u32 iv = w->ins[di].a, stepv = w->ins[di].b, kind = NONE;
  for (u32 j = 0; j < np; j++) if (w->bpar[pa0 + j] == iv) kind = j;
  if (kind == NONE || !(V[stepv].fl & VF_CONST) || (i64)V[stepv].bits <= 0 || (i64)V[stepv].bits > (1 << 24) || w->xargs[w->edges[e1].xa + kind] != i2)
    bad_unroll(l, "%next: i64 = add.i64 %i, STEP:i64 with %i a block param passed back as %next");
  u64 step = V[stepv].bits;
  u32 *cnt = tz(4ull * nv0), *vm = TA(u32, nv0), us[40];
  for (u32 i = f0; i < l0; i++) {
    u32 k = uses_of(&w->ins[i], us);
    for (u32 j = 0; j < k; j++) cnt[us[j]]++;
  }
  u8 *inl = tz(nv0);
  for (u32 j = 0; j < np; j++) inl[w->bpar[pa0 + j]] = 1;
  for (u32 i = f0; i < l0; i++) if (w->ins[i].dst != NONE) inl[w->ins[i].dst] = 1;
  for (u32 v = 0; v < nv0; v++)
    if (inl[v] && !(V[v].fl & VF_CONST) && cnt[v] != V[v].nuse) bad_unroll(l, "values of an @unroll block leaving only through br args");
  if (!(V[bound].fl & VF_CONST) && inl[bound]) bad_unroll(l, "loop bound defined outside the block");
  u8 *red = tz(np);
  u32 nred = 0;
  for (u32 j = 0; j < np; j++) {
    u32 pv = w->bpar[pa0 + j];
    if (!(V[pv].fl & VF_REDUCE)) continue;
    u32 a2 = w->xargs[w->edges[e1].xa + j], d2 = V[a2].def;
    int ok = !(V[a2].fl & VF_CONST) && d2 != NONE && d2 >= f0 && d2 < l0 && V[pv].nuse == 1 && j != kind;
    if (ok) {
      Ins *A = &w->ins[d2];
      ok = (A->op == O_BIN && A->sub == B_ADD && (A->a == pv || A->b == pv)) || (A->op == O_FMA && A->c == pv);
      u32 ne = 0;
      for (u32 q = 0; q < w->edges[e1].na; q++) ne += w->xargs[w->edges[e1].xa + q] == a2;
      for (u32 q = 0; q < w->edges[e2].na; q++) ne += w->xargs[w->edges[e2].xa + q] == a2;
      ok = ok && cnt[a2] == ne;
    }
    if (!ok) bad_unroll(l, "@reduce param updated once by add or fma(x, y, acc) and passed back");
    red[j] = 1;
    nred++;
  }
  if (np + nred * (n - 1) > MAXP) bad_unroll(l, "at most 16 block params after unrolling");
  u32 u = anon_blk(), x2 = anon_blk(), r = anon_blk();
  V = w->vals;
  w->blks[r].first = f0;
  w->blks[r].last = l0;
  w->blks[r].pa = pa0;
  w->blks[r].np = (u16)np;
  w->edges[e1].blk = r;
  u32 *P = TA(u32, np), *newp = TA(u32, np), *Q = TA(u32, np), *cur = TA(u32, np), *fin = TA(u32, np);
  u32 *acc = TA(u32, (u64)np * n + 1), *acc2 = TA(u32, (u64)np * n + 1);
  for (u32 j = 0; j < np; j++) P[j] = w->bpar[pa0 + j];
  w->blks[l].pa = w->nbpar;
  for (u32 j = 0; j < np; j++) { newp[j] = val_new(w->vals[P[j]].type, 0, 0, NONE); *PUSH(w->bpar, w->nbpar, w->cbpar) = newp[j]; }
  u32 kstep = val_new(TI, VF_CONST, (u64)(n - 1) * step, NONE), boundv = bound;
  w->blks[l].first = w->nins;
  w->blks[l].unroll = 0;
  w->blks[l].align = 0;
  u32 t = emit_bin(O_BIN, B_ADD, TI, TI, newp[kind], kstep), gd = emit_bin(O_CMP, C_LT, TI, TB, t, boundv);
  u32 eU = push_edge(u);
  for (u32 j = 0; j < np; j++) edge_arg(eU, newp[j]);
  for (u32 j = 0; j < np; j++)
    if (red[j]) for (u32 k = 1; k < n; k++) edge_arg(eU, val_new(w->vals[P[j]].type, VF_CONST, 0, NONE));
  u32 eR = push_edge(r);
  for (u32 j = 0; j < np; j++) edge_arg(eR, newp[j]);
  emit_brc(gd, eU, eR);
  w->blks[l].last = w->nins;
  w->blks[u].pa = w->nbpar;
  w->blks[u].align = al;
  for (u32 j = 0; j < np; j++) { Q[j] = val_new(w->vals[P[j]].type, 0, 0, NONE); *PUSH(w->bpar, w->nbpar, w->cbpar) = Q[j]; acc[j * n] = Q[j]; cur[j] = Q[j]; }
  for (u32 j = 0; j < np; j++)
    if (red[j]) for (u32 k = 1; k < n; k++) { acc[j * n + k] = val_new(w->vals[P[j]].type, 0, 0, NONE); *PUSH(w->bpar, w->nbpar, w->cbpar) = acc[j * n + k]; }
  w->blks[u].np = (u16)(np + nred * (n - 1));
  w->blks[u].first = w->nins;
  for (u32 v = 0; v < nv0; v++) vm[v] = v;
  for (u32 k = 0; k < n; k++) {
    for (u32 j = 0; j < np; j++) vm[P[j]] = red[j] ? acc[j * n + k] : cur[j];
    for (u32 i = f0; i + 1 < l0; i++) {
      Ins x = w->ins[i];
      if (i == ci) continue;
      if (x.op == O_CALL || x.op == O_SYS || x.op == O_ICALL) {
        u32 xa = w->nxargs;
        for (u32 j = 0; j < x.nx; j++) { u32 a = vm[w->xargs[x.xa + j]]; xpush(a); use1(a); }
        x.xa = xa;
        if (x.op == O_CALL) { FCall fc = w->fcalls[x.aux]; x.aux = w->nfc; *PUSH(w->fcalls, w->nfc, w->cfc) = fc; }
        if (x.op == O_ICALL) { x.a = vm[x.a]; use1(x.a); }
      } else {
        if (x.op == O_STR || x.op == O_TRAP) { FStr fs = w->fstrs[x.aux]; x.aux = w->nfs; *PUSH(w->fstrs, w->nfs, w->cfs) = fs; }
        if (x.op == O_SPAWN || x.op == O_FNADDR) { FCall fc = w->fcalls[x.aux]; x.aux = w->nfc; *PUSH(w->fcalls, w->nfc, w->cfc) = fc; }
        if (x.a != NONE) { x.a = vm[x.a]; use1(x.a); }
        if (x.b != NONE) { x.b = vm[x.b]; use1(x.b); }
        if (x.c != NONE) { x.c = vm[x.c]; use1(x.c); }
      }
      if (x.dst != NONE) {
        u32 nd = val_new(w->vals[x.dst].type, 0, 0, NONE);
        vm[x.dst] = nd;
        x.dst = nd;
        w->vals[nd].def = w->nins;
      }
      ins_push(x);
    }
    for (u32 j = 0; j < np; j++) {
      u32 a = vm[w->xargs[w->edges[e1].xa + j]];
      if (red[j]) acc2[j * n + k] = a; else fin[j] = a;
    }
    if (k + 1 < n) for (u32 j = 0; j < np; j++) if (!red[j]) cur[j] = fin[j];
  }
  u32 t2 = emit_bin(O_BIN, B_ADD, TI, TI, fin[kind], kstep), g2 = emit_bin(O_CMP, C_LT, TI, TB, t2, boundv);
  u32 eUU = push_edge(u);
  for (u32 j = 0; j < np; j++) edge_arg(eUU, red[j] ? acc2[j * n] : fin[j]);
  for (u32 j = 0; j < np; j++)
    if (red[j]) for (u32 k = 1; k < n; k++) edge_arg(eUU, acc2[j * n + k]);
  u32 eX = push_edge(x2);
  emit_brc(g2, eUU, eX);
  w->blks[u].last = w->nins;
  w->blks[x2].first = w->nins;
  w->blks[x2].pa = w->nbpar;
  for (u32 j = 0; j < np; j++) {
    if (!red[j]) continue;
    u8 ty = w->vals[P[j]].type;
    u32 sv = acc2[j * n];
    for (u32 k = 1; k < n; k++) sv = emit_bin(O_BIN, B_ADD, ty, ty, sv, acc2[j * n + k]);
    vm[w->xargs[w->edges[e1].xa + j]] = sv;
    fin[j] = sv;
  }
  u32 mn = emit_bin(O_CMP, C_LT, TI, TB, fin[kind], boundv);
  u32 eR2 = push_edge(r);
  for (u32 j = 0; j < np; j++) edge_arg(eR2, fin[j]);
  u32 eE = push_edge(exitb), nea = w->edges[e2].na;
  for (u32 j = 0; j < nea; j++) edge_arg(eE, vm[w->xargs[w->edges[e2].xa + j]]);
  emit_brc(mn, eR2, eE);
  w->blks[x2].last = w->nins;
}
static void unroll_pass(void) {
  u32 nb = w->nblks;
  for (u32 l = 0; l < nb; l++)
    if (w->blks[l].unroll >= 2) unroll_block(l);
}

enum { SB_CAP, SB_XTN, SB_EXT, SB_MEM, SB_ENTRY, SB_EXEC, SB_DBG, SB_DEC, SB_TYPES, SB_FNS, NSB };
#define SPV_WORDS (1u << 22)
typedef struct { u32 *w; u32 n; } SBuf;
typedef struct { u32 type, lo, hi, id; } SConst;
static SBuf sb[NSB];
static u32 spv_next = 1;
static u32 st_void, st_fn, st_bool, st_u64, st_u32, st_f32, st_f64, st_v3, st_pin, st_gid, st_glsl, st_true, st_false, st_v4, st_bv4, st_uv4, sc_v4z, sc_v4m, sc_uv4z, sc_uv4m, st_lid, st_wid, st_wgu32;
static u32 st_psb[NTYPES], st_pcp[NTYPES], st_psb32;
static SConst *sconsts;
static u32 nsconsts;

static void spw(int b, u32 v) {
  if (sb[b].n >= SPV_WORDS) die("limit_exceeded", "spirv words");
  sb[b].w[sb[b].n++] = v;
}
static void sop(int b, u32 op, u32 nwords) { spw(b, (nwords << 16) | op); }
static u32 sid(void) { return spv_next++; }
static void sstr(int b, const u8 *str, u32 len) {
  for (u32 i = 0; i < len / 4 + 1; i++) {
    u32 v = 0;
    for (u32 k = 0; k < 4; k++) if (i * 4 + k < len) v |= (u32)str[i * 4 + k] << (8 * k);
    spw(b, v);
  }
}
static u32 spv_flags;
static void spv_need(u32 bit, u32 cap, const char *ext) {
  if (spv_flags & bit) return;
  spv_flags |= bit;
  sop(SB_CAP, 17, 2); spw(SB_CAP, cap);
  if (ext) { u32 n = slen(ext); sop(SB_XTN, 10, 1 + n / 4 + 1); sstr(SB_XTN, (const u8 *)ext, n); }
}
static u32 psb32(void) {
  if (!st_psb32) { st_psb32 = sid(); sop(SB_TYPES, 32, 4); spw(SB_TYPES, st_psb32); spw(SB_TYPES, 5349); spw(SB_TYPES, st_u32); }
  return st_psb32;
}
static u32 st_f16, st_u16, st_v4h, st_pf16, st_pu16, st_pv4h;
static void s16init(void) {
  if (st_f16) return;
  spv_need(1024, 4433, 0);
  st_f16 = sid(); sop(SB_TYPES, 22, 3); spw(SB_TYPES, st_f16); spw(SB_TYPES, 16);
  st_u16 = sid(); sop(SB_TYPES, 21, 4); spw(SB_TYPES, st_u16); spw(SB_TYPES, 16); spw(SB_TYPES, 0);
  st_v4h = sid(); sop(SB_TYPES, 23, 4); spw(SB_TYPES, st_v4h); spw(SB_TYPES, st_f16); spw(SB_TYPES, 4);
  st_pf16 = sid(); sop(SB_TYPES, 32, 4); spw(SB_TYPES, st_pf16); spw(SB_TYPES, 5349); spw(SB_TYPES, st_f16);
  st_pu16 = sid(); sop(SB_TYPES, 32, 4); spw(SB_TYPES, st_pu16); spw(SB_TYPES, 5349); spw(SB_TYPES, st_u16);
  st_pv4h = sid(); sop(SB_TYPES, 32, 4); spw(SB_TYPES, st_pv4h); spw(SB_TYPES, 5349); spw(SB_TYPES, st_v4h);
}
INL int is16st(const Ins *x) { return (x->op == O_LOAD || x->op == O_STORE) && x->nx == 2 && (x->t != TI || x->op == O_STORE); }
static u32 st_spec[16];
static u32 spec_sid(u32 id, u8 t) {
  if (st_spec[id]) return st_spec[id];
  u32 v = st_spec[id] = sid();
  if (t == TB) { sop(SB_TYPES, g.spec_def[id] ? 48 : 49, 3); spw(SB_TYPES, st_bool); spw(SB_TYPES, v); }
  else { sop(SB_TYPES, 50, 4); spw(SB_TYPES, t == TF32 ? st_f32 : st_u32); spw(SB_TYPES, v); spw(SB_TYPES, g.spec_def[id]); }
  sop(SB_DEC, 71, 4); spw(SB_DEC, v); spw(SB_DEC, 1); spw(SB_DEC, id);
  return v;
}
static u32 sty(u8 t) { return t == TB ? st_bool : t == TF ? st_f64 : t == TF32 ? st_f32 : t == TI32 ? st_u32 : t == TV4 ? st_v4 : t == TI4 ? st_uv4 : st_u64; }
static u32 sundef(u8 t) {
  static u32 ids[32], gen[32];
  if (gen[t] != (u32)st_void || !ids[t]) {
    ids[t] = sid();
    gen[t] = (u32)st_void;
    sop(SB_TYPES, 1, 3); spw(SB_TYPES, sty(t)); spw(SB_TYPES, ids[t]);
  }
  return ids[t];
}
static u32 sconst_raw(u32 type, u32 lo, u32 hi, int two) {
  for (u32 i = 0; i < nsconsts; i++) if (sconsts[i].type == type && sconsts[i].lo == lo && sconsts[i].hi == hi) return sconsts[i].id;
  if (nsconsts >= (1u << 16)) die("limit_exceeded", "spirv constants");
  u32 id = sid();
  sop(SB_TYPES, 43, two ? 5 : 4); spw(SB_TYPES, type); spw(SB_TYPES, id); spw(SB_TYPES, lo); if (two) spw(SB_TYPES, hi);
  sconsts[nsconsts++] = (SConst){type, lo, hi, id};
  return id;
}
static u32 sconst(u8 t, u64 bits) {
  if (t == TB) return bits ? st_true : st_false;
  return sconst_raw(sty(t), (u32)bits, (u32)(bits >> 32), t != TF32 && t != TI32);
}
static u32 svconst(u32 *cache, u32 vt, u32 sc) {
  if (*cache) return *cache;
  u32 id = sid();
  sop(SB_TYPES, 44, 7); spw(SB_TYPES, vt); spw(SB_TYPES, id); for (int k = 0; k < 4; k++) spw(SB_TYPES, sc);
  return *cache = id;
}
static u32 st_sgvar[3], st_pin32;
static u32 sg_var(u32 k) {
  if (st_sgvar[k]) return st_sgvar[k];
  static const u32 bi[3] = {36, 41, 40};
  spv_need(32, 61, 0);
  if (!st_pin32) { st_pin32 = sid(); sop(SB_TYPES, 32, 4); spw(SB_TYPES, st_pin32); spw(SB_TYPES, 1); spw(SB_TYPES, st_u32); }
  u32 v = sid();
  sop(SB_TYPES, 59, 4); spw(SB_TYPES, st_pin32); spw(SB_TYPES, v); spw(SB_TYPES, 1);
  sop(SB_DEC, 71, 4); spw(SB_DEC, v); spw(SB_DEC, 11); spw(SB_DEC, bi[k]);
  return st_sgvar[k] = v;
}
static u32 st_gcvar;
static u32 gc_var(void) {
  if (st_gcvar) return st_gcvar;
  u32 pt = sid();
  sop(SB_TYPES, 32, 4); spw(SB_TYPES, pt); spw(SB_TYPES, 6); spw(SB_TYPES, st_u64);
  st_gcvar = sid();
  sop(SB_TYPES, 59, 4); spw(SB_TYPES, pt); spw(SB_TYPES, st_gcvar); spw(SB_TYPES, 6);
  return st_gcvar;
}
static void gc_string(u32 id, int kind, u32 idx, u32 va, u32 vb) {
  if (!st_void) spv_init();
  char buf[320];
  Bw bw = {buf, buf + 300};
  bs(&bw, "rigc_contract ");
  bu(&bw, id);
  bs(&bw, " ");
  bu(&bw, (u64)kind);
  bs(&bw, " ");
  bu(&bw, idx);
  bs(&bw, " ");
  bs(&bw, va == NONE ? "-" : tname[w->vals[va].type]);
  bs(&bw, " ");
  bs(&bw, vb == NONE ? "-" : tname[w->vals[vb].type]);
  bs(&bw, " ");
  for (u32 k = 0; k < w->fname_n && bw.p < bw.e; k++) *bw.p++ = (char)src[w->fname_s + k];
  u32 n = (u32)(bw.p - buf);
  sop(SB_DBG, 7, 2 + n / 4 + 1); spw(SB_DBG, sid()); sstr(SB_DBG, (const u8 *)buf, n);
}
static u32 gc_u64(u32 v, u32 *vid) {
  if (v == NONE) return sconst(TI, 0);
  Val *V = &w->vals[v];
  u32 x = (V->fl & VF_CONST) ? sconst(V->type, V->bits) : vid[v];
  if (V->type == TI || V->type == TP) return x;
  u32 r = sid();
  if (V->type == TF) { sop(SB_FNS, 124, 4); spw(SB_FNS, st_u64); spw(SB_FNS, r); spw(SB_FNS, x); return r; }
  if (V->type == TB) { sop(SB_FNS, 169, 6); spw(SB_FNS, st_u64); spw(SB_FNS, r); spw(SB_FNS, x); spw(SB_FNS, sconst(TI, 1)); spw(SB_FNS, sconst(TI, 0)); return r; }
  if (V->type == TF32) { u32 t = sid(); sop(SB_FNS, 124, 4); spw(SB_FNS, st_u32); spw(SB_FNS, t); spw(SB_FNS, x); x = t; }
  sop(SB_FNS, 113, 4); spw(SB_FNS, st_u64); spw(SB_FNS, r); spw(SB_FNS, x);
  return r;
}
static u32 st_gcfn, st_gcft;
static u32 spv_ftype(u8 ret, u32 np, const u8 *pt);
static u32 gc_fn(void) {
  if (!st_gcfn) {
    static const u8 pt[3] = {TI32, TI, TI};
    st_gcft = spv_ftype(TV, 3, pt);
    st_gcfn = sid();
  }
  return st_gcfn;
}
static void gc_emit_fn(void);
typedef struct { u32 fnid, ns, nn, pcvar, ldsvar; } KEnt;
static KEnt *kents;
static u32 nkents, tx_var[4], tx_eptr[4], tx_ty[4], st_f3, st_f2, st_uv2;
static void tex_types(void) {
  if (tx_var[0]) return;
  static const u32 dims[4] = {2, 2, 1, 1}, cnt[4] = {128, 128, 32, 32};
  spv_need(2, 55, 0);
  spv_need(4, 56, 0);
  spv_need(8, 29, 0);
  spv_need(16, 31, 0);
  for (int b = 0; b < 4; b++) {
    u32 img = sid(), el = img;
    sop(SB_TYPES, 25, 9); spw(SB_TYPES, img); spw(SB_TYPES, st_f32); spw(SB_TYPES, dims[b]); spw(SB_TYPES, 0); spw(SB_TYPES, 0); spw(SB_TYPES, 0); spw(SB_TYPES, (b & 1) ? 2 : 1); spw(SB_TYPES, 0);
    if (!(b & 1)) { el = sid(); sop(SB_TYPES, 27, 3); spw(SB_TYPES, el); spw(SB_TYPES, img); }
    u32 len = sconst_raw(st_u32, cnt[b], 0, 0), arr = sid(), pa = sid(), pe = sid(), var = sid();
    sop(SB_TYPES, 28, 4); spw(SB_TYPES, arr); spw(SB_TYPES, el); spw(SB_TYPES, len);
    sop(SB_TYPES, 32, 4); spw(SB_TYPES, pa); spw(SB_TYPES, 0); spw(SB_TYPES, arr);
    sop(SB_TYPES, 32, 4); spw(SB_TYPES, pe); spw(SB_TYPES, 0); spw(SB_TYPES, el);
    sop(SB_TYPES, 59, 4); spw(SB_TYPES, pa); spw(SB_TYPES, var); spw(SB_TYPES, 0);
    sop(SB_DEC, 71, 4); spw(SB_DEC, var); spw(SB_DEC, 34); spw(SB_DEC, 0);
    sop(SB_DEC, 71, 4); spw(SB_DEC, var); spw(SB_DEC, 33); spw(SB_DEC, (u32)b);
    tx_var[b] = var; tx_eptr[b] = pe; tx_ty[b] = el;
  }
  st_f3 = sid(); sop(SB_TYPES, 23, 4); spw(SB_TYPES, st_f3); spw(SB_TYPES, st_f32); spw(SB_TYPES, 3);
  st_f2 = sid(); sop(SB_TYPES, 23, 4); spw(SB_TYPES, st_f2); spw(SB_TYPES, st_f32); spw(SB_TYPES, 2);
  st_uv2 = sid(); sop(SB_TYPES, 23, 4); spw(SB_TYPES, st_uv2); spw(SB_TYPES, st_u32); spw(SB_TYPES, 2);
}
static void spv_finish(void) {
  if (st_gcfn) gc_emit_fn();
  for (u32 k = 0; k < nkents; k++) {
    KEnt *E = &kents[k];
    u32 nw = E->nn / 4 + 1, nt = tx_var[0] ? 4 : 0;
    u32 nsg = (st_sgvar[0] != 0) + (st_sgvar[1] != 0) + (st_sgvar[2] != 0);
    sop(SB_ENTRY, 15, 3 + nw + 3 + (E->pcvar != 0) + (E->ldsvar != 0) + nt + (st_gcvar != 0) + nsg); spw(SB_ENTRY, 5); spw(SB_ENTRY, E->fnid); sstr(SB_ENTRY, src + E->ns, E->nn);
    spw(SB_ENTRY, st_gid); spw(SB_ENTRY, st_lid); spw(SB_ENTRY, st_wid);
    if (st_gcvar) spw(SB_ENTRY, st_gcvar);
    for (u32 k = 0; k < 3; k++) if (st_sgvar[k]) spw(SB_ENTRY, st_sgvar[k]);
    if (E->pcvar) spw(SB_ENTRY, E->pcvar);
    if (E->ldsvar) spw(SB_ENTRY, E->ldsvar);
    for (u32 b = 0; b < nt; b++) spw(SB_ENTRY, tx_var[b]);
  }
  nkents = 0;
}
static u32 sptr(u32 *cache, u32 scl, u8 t) {
  if (t == TP) t = TI;
  if (cache[t]) return cache[t];
  u32 id = sid();
  sop(SB_TYPES, 32, 4); spw(SB_TYPES, id); spw(SB_TYPES, scl); spw(SB_TYPES, sty(t));
  return cache[t] = id;
}
static void gc_emit_fn(void) {
  const int F = SB_FNS;
  u32 pid = sid(), pa = sid(), pb = sid();
  sop(F, 54, 5); spw(F, st_void); spw(F, st_gcfn); spw(F, 0); spw(F, st_gcft);
  sop(F, 55, 3); spw(F, st_u32); spw(F, pid);
  sop(F, 55, 3); spw(F, st_u64); spw(F, pa);
  sop(F, 55, 3); spw(F, st_u64); spw(F, pb);
  sop(F, 248, 2); spw(F, sid());
  u32 ring = sid(), cp = sid(), old = sid(), ix = sid(), i64v = sid(), off = sid(), base = sid(), gv = sid(), one = sconst_raw(st_u32, 1, 0, 0);
  sop(F, 61, 4); spw(F, st_u64); spw(F, ring); spw(F, gc_var());
  sop(F, 120, 4); spw(F, psb32()); spw(F, cp); spw(F, ring);
  sop(F, 234, 7); spw(F, st_u32); spw(F, old); spw(F, cp); spw(F, one); spw(F, sconst_raw(st_u32, 0, 0, 0)); spw(F, one);
  sop(F, 12, 7); spw(F, st_u32); spw(F, ix); spw(F, st_glsl); spw(F, 38); spw(F, old); spw(F, sconst_raw(st_u32, 256, 0, 0));
  sop(F, 113, 4); spw(F, st_u64); spw(F, i64v); spw(F, ix);
  sop(F, 196, 5); spw(F, st_u64); spw(F, off); spw(F, i64v); spw(F, sconst(TI, 5));
  sop(F, 128, 5); spw(F, st_u64); spw(F, base); spw(F, ring); spw(F, off);
  sop(F, 61, 4); spw(F, st_v3); spw(F, gv); spw(F, st_gid);
  u32 wv[6] = {pid, 0, 0, 0, pa, pb};
  for (u32 k = 1; k < 4; k++) { wv[k] = sid(); sop(F, 81, 5); spw(F, st_u32); spw(F, wv[k]); spw(F, gv); spw(F, k - 1); }
  for (u32 k = 0; k < 6; k++) {
    u32 ad = sid(), pk = sid();
    sop(F, 128, 5); spw(F, st_u64); spw(F, ad); spw(F, base); spw(F, sconst(TI, k < 4 ? 64 + 4 * k : 80 + 8 * (k - 4)));
    sop(F, 120, 4); spw(F, k < 4 ? psb32() : sptr(st_psb, 5349, TI)); spw(F, pk); spw(F, ad);
    sop(F, 62, 5); spw(F, pk); spw(F, wv[k]); spw(F, 2); spw(F, k < 4 ? 4 : 8);
  }
  sop(F, 253, 1);
  sop(F, 56, 1);
}
static void spv_init(void) {
  for (int i = 0; i < NSB; i++) sb[i].w = (u32 *)map_anon(4ull * SPV_WORDS);
  sconsts = (SConst *)map_anon(sizeof(SConst) << 16);
  static const u32 caps[] = {1, 11, 10, 5347};
  for (int i = 0; i < 4; i++) { sop(SB_CAP, 17, 2); spw(SB_CAP, caps[i]); }
  st_glsl = sid();
  sop(SB_EXT, 11, 2 + 4); spw(SB_EXT, st_glsl); sstr(SB_EXT, (const u8 *)"GLSL.std.450", 12);
  sop(SB_MEM, 14, 3); spw(SB_MEM, 5348); spw(SB_MEM, 1);
  st_void = sid(); sop(SB_TYPES, 19, 2); spw(SB_TYPES, st_void);
  st_fn = sid(); sop(SB_TYPES, 33, 3); spw(SB_TYPES, st_fn); spw(SB_TYPES, st_void);
  st_bool = sid(); sop(SB_TYPES, 20, 2); spw(SB_TYPES, st_bool);
  st_u64 = sid(); sop(SB_TYPES, 21, 4); spw(SB_TYPES, st_u64); spw(SB_TYPES, 64); spw(SB_TYPES, 0);
  st_u32 = sid(); sop(SB_TYPES, 21, 4); spw(SB_TYPES, st_u32); spw(SB_TYPES, 32); spw(SB_TYPES, 0);
  st_f32 = sid(); sop(SB_TYPES, 22, 3); spw(SB_TYPES, st_f32); spw(SB_TYPES, 32);
  st_f64 = sid(); sop(SB_TYPES, 22, 3); spw(SB_TYPES, st_f64); spw(SB_TYPES, 64);
  st_v3 = sid(); sop(SB_TYPES, 23, 4); spw(SB_TYPES, st_v3); spw(SB_TYPES, st_u32); spw(SB_TYPES, 3);
  st_v4 = sid(); sop(SB_TYPES, 23, 4); spw(SB_TYPES, st_v4); spw(SB_TYPES, st_f32); spw(SB_TYPES, 4);
  st_bv4 = sid(); sop(SB_TYPES, 23, 4); spw(SB_TYPES, st_bv4); spw(SB_TYPES, st_bool); spw(SB_TYPES, 4);
  st_uv4 = sid(); sop(SB_TYPES, 23, 4); spw(SB_TYPES, st_uv4); spw(SB_TYPES, st_u32); spw(SB_TYPES, 4);
  st_pin = sid(); sop(SB_TYPES, 32, 4); spw(SB_TYPES, st_pin); spw(SB_TYPES, 1); spw(SB_TYPES, st_v3);
  st_gid = sid(); sop(SB_TYPES, 59, 4); spw(SB_TYPES, st_pin); spw(SB_TYPES, st_gid); spw(SB_TYPES, 1);
  st_lid = sid(); sop(SB_TYPES, 59, 4); spw(SB_TYPES, st_pin); spw(SB_TYPES, st_lid); spw(SB_TYPES, 1);
  st_wid = sid(); sop(SB_TYPES, 59, 4); spw(SB_TYPES, st_pin); spw(SB_TYPES, st_wid); spw(SB_TYPES, 1);
  st_wgu32 = sid(); sop(SB_TYPES, 32, 4); spw(SB_TYPES, st_wgu32); spw(SB_TYPES, 4); spw(SB_TYPES, st_u32);
  st_true = sid(); sop(SB_TYPES, 41, 3); spw(SB_TYPES, st_bool); spw(SB_TYPES, st_true);
  st_false = sid(); sop(SB_TYPES, 42, 3); spw(SB_TYPES, st_bool); spw(SB_TYPES, st_false);
  sop(SB_DEC, 71, 4); spw(SB_DEC, st_gid); spw(SB_DEC, 11); spw(SB_DEC, 28);
  sop(SB_DEC, 71, 4); spw(SB_DEC, st_lid); spw(SB_DEC, 11); spw(SB_DEC, 27);
  sop(SB_DEC, 71, 4); spw(SB_DEC, st_wid); spw(SB_DEC, 11); spw(SB_DEC, 26);
}

static u32 *dom_tree(u32 n, u32 root, u32 *soff, u32 *sadj, u32 *poff, u32 *padj, u32 *rnum) {
  u32 *idom = TA(u32, n), *order = TA(u32, n), *stk = TA(u32, n);
  u32 *it = tz(4ull * n), no = 0, sp = 0;
  for (u32 i = 0; i < n; i++) { idom[i] = NONE; rnum[i] = NONE; }
  u8 *seen = tz(n);
  stk[sp++] = root;
  seen[root] = 1;
  while (sp) {
    u32 b = stk[sp - 1];
    if (it[b] < soff[b + 1] - soff[b]) {
      u32 nx = sadj[soff[b] + it[b]++];
      if (!seen[nx]) { seen[nx] = 1; stk[sp++] = nx; }
    } else { order[no++] = b; sp--; }
  }
  for (u32 i = 0; i < no; i++) rnum[order[no - 1 - i]] = i;
  for (u32 i = 0; i < no / 2; i++) { u32 t = order[i]; order[i] = order[no - 1 - i]; order[no - 1 - i] = t; }
  idom[root] = root;
  for (int changed = 1; changed;) {
    changed = 0;
    for (u32 i = 1; i < no; i++) {
      u32 b = order[i], nd = NONE;
      for (u32 j = poff[b]; j < poff[b + 1]; j++) {
        u32 q = padj[j];
        if (idom[q] == NONE) continue;
        if (nd == NONE) { nd = q; continue; }
        u32 x = q, y = nd;
        while (x != y) { while (rnum[x] > rnum[y]) x = idom[x]; while (rnum[y] > rnum[x]) y = idom[y]; }
        nd = x;
      }
      if (nd != idom[b]) { idom[b] = nd; changed = 1; }
    }
  }
  return idom;
}
static int dominates(u32 *idom, u32 root, u32 a, u32 b) {
  for (;;) { if (b == a) return 1; if (b == root || idom[b] == NONE) return 0; b = idom[b]; }
}
static __attribute__((noreturn)) void kfail(const char *why) { fail("kernel_cfg", w->fname_s, w->fname_s + w->fname_n, why); }
static int kernel_ok(const Ins *x) {
  switch (x->op) {
  case O_BIN: case O_CMP: case O_FMA: return !is256(x->t);
  case O_CAST: return (x->sub == K_HSUM && is128(w->vals[x->a].type)) || ((x->sub == K_UNPACK_LO || x->sub == K_UNPACK_HI) && x->t == TI4) || (x->sub < K_SPLATB && x->sub != K_SPLAT) || (x->sub == K_SPLAT && x->t == TV4) || ((x->sub == K_SPLATD || x->sub == K_CVTTPS || x->sub == K_CVTDQ || x->sub == K_BITCAST) && is128(x->t)) || ((x->sub == K_SQRT || isround(x->sub) || x->sub == K_ABS) && !is256(x->t)) || x->sub >= K_SITOFP32;
  case O_LOAD: case O_STORE: return (!(x->fl & F_UNAL) || is128(x->t)) && !x->pf && ((!x->nx && (x->t == TI || x->t == TP || x->t == TF || x->t == TF32 || x->t == TI32 || is128(x->t))) || (x->nx == 4 && x->t == TI) || (x->nx == 3 && x->t == TV4) || (x->nx == 2 && (x->t == TF32 || x->t == TV4 || x->t == TI)) || (x->op == O_LOAD && x->nx && x->t == TI));
  case O_SEL: return !is256(x->t);
  case O_PTRADD: case O_BR: case O_BRC: case O_RET: case O_GID: case O_SPEC: case O_CALL: case O_LDS: case O_BARRIER: case O_TEX: case O_SG: return 1;
  case O_VLANE: return x->t != TD4 && (x->a == NONE || w->vals[x->a].type != TD4);
  case O_ATOM: return x->t == TI32 || (x->t == TF32 && x->sub == A_ADD);
  default: return 0;
  }
}

typedef struct { u32 item, id, ftype; u64 sig; u8 np, ret, noinl; } GFn;
typedef struct { u32 from, to, s, e; u64 sig; u8 na, ret; u32 kk; } GCall;
static GFn *gfns;
static GCall *gcalls;
static u32 ngfn, ngc, cgc, *gfn_of_item, *fitem_ht, fitem_mask;
static void fitem_init(void) {
  u32 n = 0;
  for (u32 i = 0; i < g.nitems; i++) n += g.items[i].kind == 0 || g.items[i].kind == 3;
  fitem_mask = 15;
  while (fitem_mask < 2 * n + 2) fitem_mask = fitem_mask * 2 + 1;
  fitem_ht = (u32 *)map_anon(4ull * (fitem_mask + 1));
  gfn_of_item = (u32 *)map_anon(4ull * g.nitems + 4);
  gfns = (GFn *)map_anon(sizeof(GFn) * ((u64)n + 1));
  cgc = g.srclen / 8 + 16;
  gcalls = (GCall *)map_anon(sizeof(GCall) * (u64)cgc);
  for (u32 i = 0; i < g.nitems; i++) {
    gfn_of_item[i] = NONE;
    if (g.items[i].kind != 0 && g.items[i].kind != 3) continue;
    u32 nn, s = item_name(i, &nn), h = (u32)fn_hash(src + s, nn) & fitem_mask;
    while (fitem_ht[h]) h = (h + 1) & fitem_mask;
    fitem_ht[h] = i + 1;
  }
}
static u32 gfn_ref(const FCall *fc, u32 from) {
  if (!fitem_ht) fitem_init();
  u32 h = (u32)fc->nh & fitem_mask, it = NONE, nn;
  for (; fitem_ht[h]; h = (h + 1) & fitem_mask) {
    u32 s = item_name(fitem_ht[h] - 1, &nn);
    if (nn == fc->nn && !memcmp(src + s, src + fc->ns, nn)) { it = fitem_ht[h] - 1; break; }
  }
  if (it == NONE) {
    char h[320];
    Bw b = {h, h + 310};
    suggest_fns_items(&b, src + fc->ns, fc->nn, 0);
    if (b.p == h) bs(&b, "no matching fn in scope; check spelling or add import \"std/...\"");
    *b.p = 0;
    fail_ex("undef_fn", fc->ns, fc->ns + fc->nn, "defined fn", 0, h);
  }
  if (g.items[it].kind == 3) fail("call_sig", fc->s, fc->e, "kernels run on the GPU via std/gpu.rig, not called");
  if (gfn_of_item[it] == NONE) { gfn_of_item[it] = ngfn; gfns[ngfn++] = (GFn){.item = it, .id = sid()}; }
  if (ngc == cgc) die("limit_exceeded", "kernel calls");
  gcalls[ngc++] = (GCall){from, gfn_of_item[it], fc->s, fc->e, fc->sig, fc->na, fc->ret, from == NONE ? g.nkern : NONE};
  return gfns[gfn_of_item[it]].id;
}
static u32 fitem_find(u32 ns, u32 nn) {
  if (!fitem_ht) fitem_init();
  for (u32 h = (u32)fn_hash(src + ns, nn) & fitem_mask; fitem_ht[h]; h = (h + 1) & fitem_mask) {
    u32 n2, s2 = item_name(fitem_ht[h] - 1, &n2);
    if (n2 == nn && !memcmp(src + s2, src + ns, nn)) return fitem_ht[h] - 1;
  }
  return NONE;
}
static u8 gc_reach(u32 i, u8 *col) {
  if (col[i]) return col[i] == 3;
  col[i] = 1;
  u32 e = g.items[i].e;
  u8 r = 0;
  for (u32 q = g.items[i].s + 1; q + 6 < e && !r; q++) {
    u8 pc = src[q - 1];
    if (pc > 0x20 && pc != '{') continue;
    if (!memcmp(src + q, "check", 5) && src[q + 5] <= 0x20) r = 1;
    else if (!memcmp(src + q, "call", 4) && src[q + 4] <= 0x20) {
      u32 a = q + 4;
      while (a < e && src[a] <= 0x20) a++;
      u32 b = a;
      while (b < e && src[b] > 0x20 && src[b] != '(') b++;
      u32 j = b > a ? fitem_find(a, b - a) : NONE;
      if (j != NONE && g.items[j].kind == 0 && gc_reach(j, col)) r = 1;
    }
  }
  col[i] = r ? 3 : 2;
  return r;
}
static void gc_scan(void) {
  u8 *col = (u8 *)map_anon((u64)g.nitems + 1);
  for (u32 i = 0; i < g.nitems; i++) if (g.items[i].kind == 3) g.items[i].gcr = gc_reach(i, col);
}
static void kernel_calls_check(void) {
  for (u32 i = 0; i < ngc; i++) {
    GCall *c = &gcalls[i];
    GFn *F = &gfns[c->to];
    if (c->na != F->np || c->sig != F->sig || c->ret != F->ret) {
      u32 fnn, fns = item_name(F->item, &fnn);
      call_sig_fail(c->s, c->e, src + fns, fnn, F->np, F->sig, F->ret, c->na, c->sig, c->ret, CK_CALL);
    }
  }
  u32 *off = tz(4ull * (ngfn + 2)), *adj = TA(u32, ngc + 1), *fill = tz(4ull * (ngfn + 1));
  u32 *stk = TA(u32, ngfn + 1), *it = tz(4ull * (ngfn + 1));
  u8 *col = tz(ngfn + 1);
  for (u32 i = 0; i < ngc; i++) if (gcalls[i].from != NONE) off[gcalls[i].from + 1]++;
  for (u32 i = 0; i < ngfn; i++) off[i + 1] += off[i];
  for (u32 i = 0; i < ngc; i++) if (gcalls[i].from != NONE) adj[off[gcalls[i].from] + fill[gcalls[i].from]++] = i;
  for (u32 r = 0; r < ngfn; r++) {
    if (col[r]) continue;
    u32 sp = 0;
    stk[sp++] = r;
    col[r] = 1;
    while (sp) {
      u32 f = stk[sp - 1];
      if (off[f] + it[f] < off[f + 1]) {
        GCall *c = &gcalls[adj[off[f] + it[f]++]];
        if (col[c->to] == 1) fail("kernel_recursion", c->s, c->e, "no recursion in fns called from kernels (the GPU has no call stack)");
        if (!col[c->to]) { col[c->to] = 1; stk[sp++] = c->to; }
      } else { col[f] = 2; sp--; }
    }
  }
}
static u32 spv_ftype(u8 ret, u32 np, const u8 *pt) {
  static u32 fts[256], ftk[256][MAXP + 2], ftn;
  u32 key[MAXP + 2];
  key[0] = ret == TV ? st_void : sty(ret);
  key[1] = np;
  for (u32 i = 0; i < np; i++) key[2 + i] = sty(pt[i]);
  if (ret == TV && !np) return st_fn;
  for (u32 i = 0; i < ftn; i++) if (!memcmp(ftk[i], key, 4 * (np + 2))) return fts[i];
  u32 id = sid();
  sop(SB_TYPES, 33, 3 + np); spw(SB_TYPES, id); spw(SB_TYPES, key[0]);
  for (u32 i = 0; i < np; i++) spw(SB_TYPES, key[2 + i]);
  if (ftn < 256) { memcpy(ftk[ftn], key, 4 * (np + 2)); fts[ftn++] = id; }
  else die("limit_exceeded", "spirv function types");
  return id;
}

static u32 kblk_fwd(u32 to, u32 np, u32 pa) {
  u32 j = anon_blk();
  Blk *J = &w->blks[j];
  J->np = (u16)np;
  J->pa = w->nbpar;
  Edge E = {.blk = to, .xa = w->nxargs, .na = np};
  for (u32 k = 0; k < np; k++) {
    u32 v = val_new(w->vals[w->bpar[pa + k]].type, 0, 0, NONE);
    *PUSH(w->bpar, w->nbpar, w->cbpar) = v;
    xpush(v);
  }
  *PUSH(w->edges, w->nedges, w->cedges) = E;
  w->blks[j].first = w->nins;
  Ins x = mk(O_BR, TV);
  x.aux = w->nedges - 1;
  ins_push(x);
  w->blks[j].last = w->nins;
  return j;
}
static int kblk_is_fwd(u32 q, u32 h) {
  Blk *Q = &w->blks[q];
  if (Q->last != Q->first + 1) return 0;
  Ins *t = &w->ins[Q->first];
  if (t->op != O_BR) return 0;
  Edge *E = &w->edges[t->aux];
  if (E->blk != h || E->na != Q->np) return 0;
  for (u32 k = 0; k < Q->np; k++) if (w->xargs[E->xa + k] != w->bpar[Q->pa + k]) return 0;
  return 1;
}
static u32 kfwd_end(u32 t) {
  for (u32 n = 0; n < 64; n++) {
    Blk *T = &w->blks[t];
    if (T->last != T->first + 1 || w->ins[T->first].op != O_BR) return t;
    u32 to = w->edges[w->ins[T->first].aux].blk;
    if (!kblk_is_fwd(t, to)) return t;
    t = to;
  }
  return t;
}
typedef struct { u32 *soff, *sadj, *poff, *padj, *rnum, *idom; } KG;
static KG kg_build(void) {
  u32 nb = w->nblks, s2[2];
  KG k;
  k.soff = tz(4ull * (nb + 1)); k.poff = tz(4ull * (nb + 1)); k.sadj = TA(u32, 2 * nb + 1); k.padj = TA(u32, 2 * nb + 1);
  u32 *fill = tz(4ull * (nb + 1));
  for (u32 b = 0; b < nb; b++) {
    u32 ns = succs(b, s2);
    k.soff[b + 1] = ns;
    for (u32 j = 0; j < ns; j++) k.poff[s2[j] + 1]++;
  }
  for (u32 i = 0; i < nb; i++) { k.soff[i + 1] += k.soff[i]; k.poff[i + 1] += k.poff[i]; }
  for (u32 b = 0; b < nb; b++) {
    u32 ns = succs(b, s2);
    for (u32 j = 0; j < ns; j++) { k.sadj[k.soff[b] + j] = s2[j]; k.padj[k.poff[s2[j]] + fill[s2[j]]++] = b; }
  }
  k.rnum = TA(u32, nb);
  k.idom = dom_tree(nb, 0, k.soff, k.sadj, k.poff, k.padj, k.rnum);
  return k;
}
static void ins_subst(Ins *x, u32 from, u32 to) {
  u32 *xa = w->xargs;
  switch (x->op) {
  case O_NOP: return;
  case O_ICALL: if (x->a == from) x->a = to;
  /* fallthrough */
  case O_CALL: case O_TEX: case O_SYS:
    for (u32 j = 0; j < x->nx; j++) if (xa[x->xa + j] == from) xa[x->xa + j] = to;
    return;
  case O_BRC:
    if (!(x->fl & F_FUSE) && x->a == from) x->a = to;
    { Edge *E = &w->edges[x->aux2]; for (u32 j = 0; j < E->na; j++) if (xa[E->xa + j] == from) xa[E->xa + j] = to; }
  /* fallthrough */
  case O_BR: {
    Edge *E = &w->edges[x->aux];
    for (u32 j = 0; j < E->na; j++) if (xa[E->xa + j] == from) xa[E->xa + j] = to;
    return;
  }
  default:
    if (x->a == from) x->a = to;
    if (x->b == from) x->b = to;
    if (x->c == from) x->c = to;
    if (x->fl & F_MEM) { if (x->aux == from) x->aux = to; if (x->aux2 == from) x->aux2 = to; }
  }
}
enum { KX_MAXP = 64 };
static void kloop_one_exit(const u8 *in, KG *k) {
  u32 nb = w->nblks, nv = w->nvals, ne = 0, ntg = 0, nsl = 0, nlv = 0, us[2 * KX_MAXP + 8];
  u32 *eb = TA(u32, 2 * nb + 2), *ee = TA(u32, 2 * nb + 2), *tg = TA(u32, 2 * nb + 2), *ek = TA(u32, 2 * nb + 2);
  for (u32 b = 0; b < nb; b++) {
    if (!in[b]) continue;
    Ins *t = &w->ins[w->blks[b].last - 1];
    u32 es[2], n2 = 0;
    if (t->op == O_BR) es[n2++] = t->aux;
    else if (t->op == O_BRC) { es[n2++] = t->aux; es[n2++] = t->aux2; }
    for (u32 j = 0; j < n2; j++) {
      u32 to = w->edges[es[j]].blk;
      if (in[to]) continue;
      u32 q = 0;
      while (q < ntg && tg[q] != to) q++;
      if (q == ntg) tg[ntg++] = to;
      eb[ne] = b; ee[ne] = es[j]; ek[ne++] = q;
    }
  }
  u8 slty[KX_MAXP];
  u32 *sof = TA(u32, (u64)ntg * MAXP + 1);
  for (u32 q = 0; q < ntg; q++) {
    Blk *T = &w->blks[tg[q]];
    u8 used[KX_MAXP] = {0};
    for (u32 j = 0; j < T->np; j++) {
      u8 ty = w->vals[w->bpar[T->pa + j]].type;
      u32 s = 0;
      while (s < nsl && (slty[s] != ty || used[s])) s++;
      if (s == nsl) { if (nsl + 2 > KX_MAXP) kfail("too many values cross the exits of one loop (max 64)"); slty[nsl++] = ty; }
      used[s] = 1;
      sof[q * MAXP + j] = s;
    }
  }
  u32 *dblk = TA(u32, nv + 1), *lv = TA(u32, nv + 1);
  u8 *islv = tz(nv + 1);
  for (u32 v = 0; v < nv; v++) dblk[v] = NONE;
  for (u32 b = 0; b < nb; b++) {
    for (u32 j = 0; j < w->blks[b].np; j++) dblk[w->bpar[w->blks[b].pa + j]] = b;
    for (u32 i = w->blks[b].first; i < w->blks[b].last; i++) if (w->ins[i].dst != NONE) dblk[w->ins[i].dst] = b;
  }
  for (u32 i = 0; i < w->np; i++) dblk[w->pids[i]] = NONE;
  for (u32 b = 0; b < nb; b++) {
    if (in[b]) continue;
    for (u32 i = w->blks[b].first; i < w->blks[b].last; i++) {
      u32 nu = uses_of(&w->ins[i], us);
      for (u32 j = 0; j < nu; j++) {
        u32 u = us[j];
        if ((w->vals[u].fl & VF_CONST) || dblk[u] == NONE || !in[dblk[u]] || islv[u]) continue;
        if (1 + nsl + nlv + 1 > KX_MAXP) kfail("too many values cross the exits of one loop (max 64)");
        islv[u] = 1;
        lv[nlv++] = u;
      }
    }
  }
  u32 X = anon_blk(), npx = 1 + nsl + nlv, pa = w->nbpar;
  w->blks[X].np = (u16)npx;
  w->blks[X].pa = pa;
  *PUSH(w->bpar, w->nbpar, w->cbpar) = val_new(TI32, 0, 0, NONE);
  for (u32 s = 0; s < nsl; s++) *PUSH(w->bpar, w->nbpar, w->cbpar) = val_new(slty[s], 0, 0, NONE);
  for (u32 i = 0; i < nlv; i++) *PUSH(w->bpar, w->nbpar, w->cbpar) = val_new(w->vals[lv[i]].type, 0, 0, NONE);
  u32 undef[32] = {0};
  u32 *chain = TA(u32, ntg + 1);
  chain[0] = X;
  for (u32 q = 1; q + 1 < ntg; q++) chain[q] = anon_blk();
  for (u32 q = 0; q + 1 < ntg; q++) {
    u32 cb = chain[q], tq = tg[q];
    w->blks[cb].first = w->nins;
    u32 c = val_new(TB, 0, 0, NONE);
    Ins cm = mkb(O_CMP, TI32, C_EQ, w->bpar[pa], val_new(TI32, VF_CONST, q, NONE));
    cm.dst = c;
    w->vals[c].def = w->nins;
    ins_push(cm);
    Ins br = mk(O_BRC, TV);
    br.a = c;
    br.sub = 128;
    Blk *T = &w->blks[tq];
    u32 tnp = T->np;
    *PUSH(w->edges, w->nedges, w->cedges) = (Edge){.blk = tq, .xa = w->nxargs, .na = tnp};
    br.aux = w->nedges - 1;
    for (u32 j = 0; j < tnp; j++) xpush(w->bpar[pa + 1 + sof[q * MAXP + j]]);
    u32 nx = q + 2 == ntg ? tg[q + 1] : chain[q + 1];
    *PUSH(w->edges, w->nedges, w->cedges) = (Edge){.blk = nx, .xa = w->nxargs};
    br.aux2 = w->nedges - 1;
    if (q + 2 == ntg) {
      u32 lnp = w->blks[nx].np;
      w->edges[br.aux2].na = lnp;
      for (u32 j = 0; j < lnp; j++) xpush(w->bpar[pa + 1 + sof[(q + 1) * MAXP + j]]);
    }
    ins_push(br);
    w->blks[cb].last = w->nins;
  }
  if (ntg == 1) {
    w->blks[X].first = w->nins;
    Ins br = mk(O_BR, TV);
    u32 tnp = w->blks[tg[0]].np;
    *PUSH(w->edges, w->nedges, w->cedges) = (Edge){.blk = tg[0], .xa = w->nxargs, .na = tnp};
    br.aux = w->nedges - 1;
    for (u32 j = 0; j < tnp; j++) xpush(w->bpar[pa + 1 + sof[j]]);
    ins_push(br);
    w->blks[X].last = w->nins;
  }
  u32 tmp[KX_MAXP];
  for (u32 i = 0; i < ne; i++) {
    Edge *E = &w->edges[ee[i]];
    u32 q = ek[i], oxa = E->xa, on = E->na;
    for (u32 j = 0; j < on && j < KX_MAXP; j++) tmp[j] = w->xargs[oxa + j];
    u32 nxa = w->nxargs;
    xpush(val_new(TI32, VF_CONST, q, NONE));
    for (u32 s = 0; s < nsl; s++) {
      u32 v = NONE;
      for (u32 j = 0; j < on; j++) if (sof[q * MAXP + j] == s) v = tmp[j];
      if (v == NONE) { if (!undef[slty[s]]) undef[slty[s]] = val_new(slty[s], VF_CONST | VF_UNDEF, 0, NONE); v = undef[slty[s]]; }
      xpush(v);
    }
    for (u32 l = 0; l < nlv; l++) {
      u32 v = lv[l];
      if (!dominates(k->idom, 0, dblk[v], eb[i])) {
        u8 ty = w->vals[v].type;
        if (!undef[ty]) undef[ty] = val_new(ty, VF_CONST | VF_UNDEF, 0, NONE);
        v = undef[ty];
      }
      xpush(v);
    }
    E = &w->edges[ee[i]];
    E->blk = X;
    E->xa = nxa;
    E->na = npx;
  }
  for (u32 b = 0; b < nb; b++) {
    if (in[b]) continue;
    for (u32 i = w->blks[b].first; i < w->blks[b].last; i++)
      for (u32 l = 0; l < nlv; l++) ins_subst(&w->ins[i], lv[l], w->bpar[pa + 1 + nsl + l]);
  }
}
static void ksplit_same(void) {
  for (u32 p = 0, nb = w->nblks; p < nb; p++) {
    if (w->blks[p].last == w->blks[p].first) continue;
    Ins *t = &w->ins[w->blks[p].last - 1];
    if (t->op != O_BRC || w->edges[t->aux].blk != w->edges[t->aux2].blk) continue;
    u32 to = w->edges[t->aux].blk, e2 = t->aux2, f = kblk_fwd(to, w->blks[to].np, w->blks[to].pa);
    w->edges[e2].blk = f;
  }
}
static void kedge_append(u32 e, u32 v) {
  Edge *E = &w->edges[e];
  u32 on = E->na, oxa = E->xa, nxa = w->nxargs;
  for (u32 j = 0; j < on; j++) xpush(w->xargs[oxa + j]);
  xpush(v);
  E = &w->edges[e];
  E->xa = nxa;
  E->na = on + 1;
}
static u32 kundef(u32 *cache, u8 ty) {
  if (!cache[ty]) cache[ty] = val_new(ty, VF_CONST | VF_UNDEF, 0, NONE);
  return cache[ty];
}
static u32 kedge_new(u32 to, const u32 *args, u32 n) {
  *PUSH(w->edges, w->nedges, w->cedges) = (Edge){.blk = to, .xa = w->nxargs, .na = n};
  u32 e = w->nedges - 1;
  for (u32 j = 0; j < n; j++) xpush(args[j]);
  return e;
}
static void kselector_latch(u32 h, KG *k) {
  u32 nb = w->nblks, nq = 0, us[2 * KX_MAXP + 8];
  u32 *Q = TA(u32, nb + 1), *stk = TA(u32, nb + 1), sp = 0, undef[32] = {0};
  u8 *in = tz(nb + 1), *mov = tz(nb + 1);
  for (u32 j = k->poff[h]; j < k->poff[h + 1]; j++) {
    u32 q = k->padj[j];
    if (k->rnum[q] == NONE || !dominates(k->idom, 0, h, q)) continue;
    u32 d = 0;
    for (u32 i = 0; i < nq; i++) d |= Q[i] == q;
    if (!d) Q[nq++] = q;
  }
  in[h] = 1;
  for (u32 i = 0; i < nq; i++) if (!in[Q[i]]) { in[Q[i]] = 1; stk[sp++] = Q[i]; }
  while (sp) {
    u32 b = stk[--sp];
    for (u32 j = k->poff[b]; j < k->poff[b + 1]; j++) { u32 q = k->padj[j]; if (k->rnum[q] != NONE && !in[q]) { in[q] = 1; stk[sp++] = q; } }
  }
  u32 nmov = 0, T = NONE;
  for (u32 i = 0; i < nq; i++) {
    u32 q = Q[i];
    Ins *t = &w->ins[w->blks[q].last - 1];
    if (q == h) continue;
    if (t->op == O_BR) mov[q] = 1;
    else if (t->op == O_BRC) {
      u32 o = w->edges[t->aux].blk == h ? w->edges[t->aux2].blk : w->edges[t->aux].blk;
      if (o != h && !in[o] && (T == NONE || T == o)) { mov[q] = 2; T = o; }
    }
    nmov += mov[q] != 0;
  }
  if (!nmov) {
    u32 L = kblk_fwd(h, w->blks[h].np, w->blks[h].pa);
    w->blks[L].fl |= BF_CONT;
    w->blks[L].cfor = h;
    for (u32 i = 0; i < nq; i++) {
      Ins *t = &w->ins[w->blks[Q[i]].last - 1];
      if (w->edges[t->aux].blk == h) w->edges[t->aux].blk = L;
      if (t->op == O_BRC && w->edges[t->aux2].blk == h) w->edges[t->aux2].blk = L;
    }
    return;
  }
  u32 *dblk = TA(u32, w->nvals + 1);
  for (u32 v = 0; v < w->nvals; v++) dblk[v] = NONE;
  for (u32 b = 0; b < nb; b++) {
    for (u32 j = 0; j < w->blks[b].np; j++) dblk[w->bpar[w->blks[b].pa + j]] = b;
    for (u32 i = w->blks[b].first; i < w->blks[b].last; i++) if (w->ins[i].dst != NONE) dblk[w->ins[i].dst] = b;
  }
  for (u32 i = 0; i < w->np; i++) dblk[w->pids[i]] = NONE;
  for (u32 i = 0; i < nq; i++) {
    u32 q = Q[i];
    if (!mov[q]) continue;
    u32 fv[KX_MAXP], nf = 0;
    for (u32 x = w->blks[q].first; x < w->blks[q].last; x++) {
      u32 nu = uses_of(&w->ins[x], us);
      for (u32 j = 0; j < nu; j++) {
        u32 v = us[j], db = dblk[v];
        if ((w->vals[v].fl & VF_CONST) || db == NONE || db == q || db == h || !in[db]) continue;
        u32 d = 0;
        for (u32 f = 0; f < nf; f++) d |= fv[f] == v;
        if (d) continue;
        if (nf == KX_MAXP) kfail("too many values flow into one loop latch (max 64)");
        fv[nf++] = v;
      }
    }
    if (!nf) continue;
    u32 onp = w->blks[q].np, opa = w->blks[q].pa, npa = w->nbpar, pv[KX_MAXP];
    for (u32 j = 0; j < onp; j++) { u32 ov = w->bpar[opa + j]; *PUSH(w->bpar, w->nbpar, w->cbpar) = ov; }
    for (u32 f = 0; f < nf; f++) { pv[f] = val_new(w->vals[fv[f]].type, 0, 0, NONE); *PUSH(w->bpar, w->nbpar, w->cbpar) = pv[f]; }
    w->blks[q].pa = npa;
    w->blks[q].np = (u16)(onp + nf);
    for (u32 x = w->blks[q].first; x < w->blks[q].last; x++) for (u32 f = 0; f < nf; f++) ins_subst(&w->ins[x], fv[f], pv[f]);
    for (u32 p = 0; p < nb; p++) {
      if (w->blks[p].last == w->blks[p].first) continue;
      Ins *t = &w->ins[w->blks[p].last - 1];
      u32 es[2], n2 = 0;
      if (t->op == O_BR) es[n2++] = t->aux;
      else if (t->op == O_BRC) { es[n2++] = t->aux; es[n2++] = t->aux2; }
      for (u32 e = 0; e < n2; e++) if (w->edges[es[e]].blk == q) for (u32 f = 0; f < nf; f++) kedge_append(es[e], fv[f]);
    }
  }
  u32 hnp = w->blks[h].np, hpa = w->blks[h].pa, tnp = T == NONE ? 0 : w->blks[T].np, tpa = T == NONE ? 0 : w->blks[T].pa;
  u32 B = anon_blk(), bpa = w->nbpar, bnp = hnp + (T == NONE ? 0 : 2 + tnp);
  if (bnp > KX_MAXP) kfail("too many values flow into one loop latch (max 64)");
  w->blks[B].np = (u16)bnp;
  w->blks[B].pa = bpa;
  for (u32 j = 0; j < hnp; j++) { u8 ty = w->vals[w->bpar[hpa + j]].type; *PUSH(w->bpar, w->nbpar, w->cbpar) = val_new(ty, 0, 0, NONE); }
  if (T != NONE) {
    *PUSH(w->bpar, w->nbpar, w->cbpar) = val_new(TB, 0, 0, NONE);
    *PUSH(w->bpar, w->nbpar, w->cbpar) = val_new(TB, 0, 0, NONE);
    for (u32 j = 0; j < tnp; j++) { u8 ty = w->vals[w->bpar[tpa + j]].type; *PUSH(w->bpar, w->nbpar, w->cbpar) = val_new(ty, 0, 0, NONE); }
  }
  u32 G = 0, gtg[KX_MAXP], ndirect = 0, args[KX_MAXP + 4];
  for (u32 i = 0; i < nq; i++) if (mov[Q[i]]) { if (G == KX_MAXP - 1) kfail("too many back edges into one loop header"); gtg[G++] = Q[i]; } else ndirect++;
  if (ndirect) gtg[G++] = B;
  u8 slty[KX_MAXP];
  u32 nsl = 0, *sof = TA(u32, (u64)G * KX_MAXP + 1);
  for (u32 g = 0; g < G; g++) {
    Blk *Tb = &w->blks[gtg[g]];
    u8 used[KX_MAXP] = {0};
    for (u32 j = 0; j < Tb->np; j++) {
      u8 ty = w->vals[w->bpar[Tb->pa + j]].type;
      u32 s = 0;
      while (s < nsl && (slty[s] != ty || used[s])) s++;
      if (s == nsl) { if (nsl + 2 > KX_MAXP) kfail("too many values flow into one loop latch (max 64)"); slty[nsl++] = ty; }
      used[s] = 1;
      sof[g * KX_MAXP + j] = s;
    }
  }
  u32 Ls = anon_blk(), pa = w->nbpar, tmp[KX_MAXP + MAXP + 4];
  w->blks[Ls].fl |= BF_CONT;
  w->blks[Ls].cfor = h;
  w->blks[Ls].np = (u16)(1 + nsl);
  w->blks[Ls].pa = pa;
  *PUSH(w->bpar, w->nbpar, w->cbpar) = val_new(TI32, 0, 0, NONE);
  for (u32 s = 0; s < nsl; s++) *PUSH(w->bpar, w->nbpar, w->cbpar) = val_new(slty[s], 0, 0, NONE);
  u32 vt = val_new(TB, VF_CONST, 1, NONE), vf = val_new(TB, VF_CONST, 0, NONE);
  for (u32 p = 0; p < nb; p++) {
    if (w->blks[p].last == w->blks[p].first) continue;
    Ins *t = &w->ins[w->blks[p].last - 1];
    u32 es[2], n2 = 0;
    if (t->op == O_BR) es[n2++] = t->aux;
    else if (t->op == O_BRC) { es[n2++] = t->aux; es[n2++] = t->aux2; }
    int is_src = in[p] && k->rnum[p] != NONE && dominates(k->idom, 0, h, p);
    if (is_src && mov[p] == 2) {
      u32 eh = w->edges[t->aux].blk == h ? t->aux : t->aux2, ex = eh == t->aux ? t->aux2 : t->aux, n = 0;
      for (u32 j = 0; j < w->edges[eh].na; j++) args[n++] = w->xargs[w->edges[eh].xa + j];
      args[n++] = t->a;
      args[n++] = eh == t->aux ? vf : vt;
      for (u32 j = 0; j < w->edges[ex].na; j++) args[n++] = w->xargs[w->edges[ex].xa + j];
      u32 e = kedge_new(B, args, n);
      t = &w->ins[w->blks[p].last - 1];
      t->op = O_BR;
      t->a = NONE;
      t->aux = e;
      t->aux2 = NONE;
      continue;
    }
    for (u32 e = 0; e < n2; e++) {
      Edge *E = &w->edges[es[e]];
      u32 to = E->blk, g = NONE, on = E->na, oxa = E->xa;
      for (u32 j = 0; j < on; j++) tmp[j] = w->xargs[oxa + j];
      if (to == h && is_src) {
        if (T != NONE) { tmp[on++] = vt; tmp[on++] = vf; for (u32 j = 0; j < tnp; j++) tmp[on++] = kundef(undef, w->vals[w->bpar[tpa + j]].type); }
        if (mov[p]) {
          u32 ne = kedge_new(B, tmp, on);
          w->edges[es[e]] = w->edges[ne];
          w->nedges--;
          continue;
        }
        g = G - 1;
      } else if (to < nb && mov[to]) {
        for (u32 x = 0; x < G; x++) if (gtg[x] == to) g = x;
      }
      if (g == NONE) continue;
      u32 nxa = w->nxargs;
      xpush(val_new(TI32, VF_CONST, g, NONE));
      for (u32 s = 0; s < nsl; s++) {
        u32 v = NONE;
        for (u32 j = 0; j < on; j++) if (sof[g * KX_MAXP + j] == s) v = tmp[j];
        xpush(v == NONE ? kundef(undef, slty[s]) : v);
      }
      E = &w->edges[es[e]];
      E->blk = Ls; E->xa = nxa; E->na = 1 + nsl;
    }
  }
  w->blks[B].first = w->nins;
  for (u32 j = 0; j < hnp; j++) args[j] = w->bpar[bpa + j];
  if (T == NONE) {
    Ins br = mk(O_BR, TV);
    br.aux = kedge_new(h, args, hnp);
    ins_push(br);
  } else {
    u32 g2 = val_new(TB, 0, 0, NONE);
    Ins xo = mkb(O_BIN, TB, B_XOR, w->bpar[bpa + hnp], w->bpar[bpa + hnp + 1]);
    xo.dst = g2;
    w->vals[g2].def = w->nins;
    ins_push(xo);
    Ins br = mk(O_BRC, TV);
    br.a = g2;
    br.sub = 128;
    br.aux = kedge_new(h, args, hnp);
    for (u32 j = 0; j < tnp; j++) args[j] = w->bpar[bpa + hnp + 2 + j];
    br.aux2 = kedge_new(T, args, tnp);
    ins_push(br);
  }
  w->blks[B].last = w->nins;
  u32 *chain = TA(u32, G + 1);
  chain[0] = Ls;
  for (u32 g = 1; g + 1 < G; g++) chain[g] = anon_blk();
  if (G == 1) {
    w->blks[Ls].first = w->nins;
    Ins br = mk(O_BR, TV);
    u32 n = w->blks[gtg[0]].np;
    for (u32 j = 0; j < n; j++) args[j] = w->bpar[pa + 1 + sof[j]];
    br.aux = kedge_new(gtg[0], args, n);
    ins_push(br);
    w->blks[Ls].last = w->nins;
  }
  for (u32 g = 0; g + 1 < G; g++) {
    u32 cb = chain[g];
    w->blks[cb].first = w->nins;
    u32 cv = val_new(TB, 0, 0, NONE);
    Ins cm = mkb(O_CMP, TI32, C_EQ, w->bpar[pa], val_new(TI32, VF_CONST, g, NONE));
    cm.dst = cv;
    w->vals[cv].def = w->nins;
    ins_push(cm);
    Ins br = mk(O_BRC, TV);
    br.a = cv;
    br.sub = 128;
    u32 n = w->blks[gtg[g]].np;
    for (u32 j = 0; j < n; j++) args[j] = w->bpar[pa + 1 + sof[g * KX_MAXP + j]];
    br.aux = kedge_new(gtg[g], args, n);
    u32 last = g + 2 == G, nx = last ? gtg[g + 1] : chain[g + 1], ln = last ? w->blks[nx].np : 0;
    for (u32 j = 0; j < ln; j++) args[j] = w->bpar[pa + 1 + sof[(g + 1) * KX_MAXP + j]];
    br.aux2 = kedge_new(nx, args, ln);
    ins_push(br);
    w->blks[cb].last = w->nins;
  }
  ksplit_same();
}
static void kloop_body(u32 h, KG *k, u8 *in) {
  u32 nb = w->nblks, *stk = TA(u32, nb + 1), sp = 0;
  in[h] = 1;
  for (u32 j = k->poff[h]; j < k->poff[h + 1]; j++) {
    u32 q = k->padj[j];
    if (k->rnum[q] != NONE && dominates(k->idom, 0, h, q) && !in[q]) { in[q] = 1; stk[sp++] = q; }
  }
  while (sp) {
    u32 b = stk[--sp];
    for (u32 j = k->poff[b]; j < k->poff[b + 1]; j++) { u32 q = k->padj[j]; if (k->rnum[q] != NONE && !in[q]) { in[q] = 1; stk[sp++] = q; } }
  }
}
static int kloop_liveout(const u8 *in) {
  u32 nb = w->nblks, us[2 * KX_MAXP + 8];
  u8 *din = tz(w->nvals + 1);
  for (u32 b = 0; b < nb; b++) {
    if (!in[b]) continue;
    for (u32 j = 0; j < w->blks[b].np; j++) din[w->bpar[w->blks[b].pa + j]] = 1;
    for (u32 i = w->blks[b].first; i < w->blks[b].last; i++) if (w->ins[i].dst != NONE) din[w->ins[i].dst] = 1;
  }
  for (u32 b = 0; b < nb; b++) {
    if (in[b]) continue;
    for (u32 i = w->blks[b].first; i < w->blks[b].last; i++) {
      u32 nu = uses_of(&w->ins[i], us);
      for (u32 j = 0; j < nu; j++) if (din[us[j]] && !(w->vals[us[j]].fl & VF_CONST)) return 1;
    }
  }
  return 0;
}
static void kernel_single_exits(void) {
  for (u32 iter = 0, lim = 64 + 8 * w->nblks; iter < lim; iter++) {
    u32 nb = w->nblks, best = NONE, bsize = 0;
    KG k = kg_build();
    u8 *in = tz(nb + 1);
    for (u32 h = 0; h < nb; h++) {
      if (k.rnum[h] == NONE) continue;
      u32 nl = 0;
      for (u32 j = k.poff[h]; j < k.poff[h + 1]; j++) { u32 q = k.padj[j]; if (k.rnum[q] != NONE && dominates(k.idom, 0, h, q)) nl++; }
      if (!nl) continue;
      memset(in, 0, nb + 1);
      kloop_body(h, &k, in);
      u32 size = 0, t0 = NONE, multi = 0;
      for (u32 b = 0; b < nb; b++) {
        if (!in[b]) continue;
        size++;
        for (u32 j = k.soff[b]; j < k.soff[b + 1] && !multi; j++) {
          u32 s = k.sadj[j];
          if (in[s]) continue;
          if (t0 == NONE) t0 = s;
          else if (s != t0) multi = 1;
        }
      }
      if (!multi && nl >= 2 && t0 != NONE && kloop_liveout(in)) multi = 1;
      if (multi && (best == NONE || size < bsize)) { best = h; bsize = size; }
    }
    if (best != NONE) {
      memset(in, 0, nb + 1);
      kloop_body(best, &k, in);
      kloop_one_exit(in, &k);
      continue;
    }
    int changed = 0;
    for (u32 h = 0; h < nb && !changed; h++) {
      if (k.rnum[h] == NONE) continue;
      u32 nl = 0;
      for (u32 j = k.poff[h]; j < k.poff[h + 1]; j++) { u32 q = k.padj[j]; if (k.rnum[q] != NONE && dominates(k.idom, 0, h, q)) nl++; }
      if (nl < 2) continue;
      kselector_latch(h, &k);
      changed = 1;
    }
    if (!changed) return;
  }
  kfail("loop exits did not converge");
}
static void kernel_prep_cfg(void) {
  kernel_single_exits();
  u32 nb = w->nblks, s2[2];
  u32 *soff = tz(4ull * (nb + 1)), *poff = tz(4ull * (nb + 1)), *sadj = TA(u32, 2 * nb + 1), *padj = TA(u32, 2 * nb + 1), *fill = tz(4ull * (nb + 1));
  for (u32 b = 0; b < nb; b++) {
    u32 ns = succs(b, s2);
    soff[b + 1] = ns;
    for (u32 j = 0; j < ns; j++) poff[s2[j] + 1]++;
  }
  for (u32 i = 0; i < nb; i++) { soff[i + 1] += soff[i]; poff[i + 1] += poff[i]; }
  for (u32 b = 0; b < nb; b++) {
    u32 ns = succs(b, s2);
    for (u32 j = 0; j < ns; j++) { sadj[soff[b] + j] = s2[j]; padj[poff[s2[j]] + fill[s2[j]]++] = b; }
  }
  u32 *rnum = TA(u32, nb), *idom = dom_tree(nb, 0, soff, sadj, poff, padj, rnum);
  u32 *latch = TA(u32, nb), *mark = tz(4ull * nb), *stk = TA(u32, nb);
  for (u32 h = 0; h < nb; h++) {
    latch[h] = NONE;
    if (rnum[h] == NONE) continue;
    u32 nl = 0;
    for (u32 j = poff[h]; j < poff[h + 1]; j++) {
      u32 q = padj[j];
      if (rnum[q] != NONE && rnum[q] >= rnum[h] && dominates(idom, 0, h, q)) { latch[h] = q; nl++; }
    }
    if (nl != 1) latch[h] = NONE;
  }
  for (u32 h = 0; h < nb; h++) {
    u32 q = latch[h];
    if (q == NONE) continue;
    Ins *t = &w->ins[w->blks[h].last - 1];
    if (t->op == O_BRC) {
      u32 sp = 0, stamp = h + 1, A = w->edges[t->aux].blk, B = w->edges[t->aux2].blk;
      mark[h] = stamp;
      if (mark[q] != stamp) { mark[q] = stamp; stk[sp++] = q; }
      while (sp) {
        u32 b = stk[--sp];
        for (u32 j = poff[b]; j < poff[b + 1]; j++)
          if (rnum[padj[j]] != NONE && mark[padj[j]] != stamp) { mark[padj[j]] = stamp; stk[sp++] = padj[j]; }
      }
      if (A != h && B != h && mark[A] == stamp && mark[B] == stamp) {
        u32 h2 = anon_blk();
        Blk *H = &w->blks[h], *H2 = &w->blks[h2];
        H2->first = H->first;
        H2->last = H->last;
        *PUSH(w->edges, w->nedges, w->cedges) = (Edge){.blk = h2, .xa = w->nxargs};
        H = &w->blks[h];
        H->first = w->nins;
        Ins x = mk(O_BR, TV);
        x.aux = w->nedges - 1;
        ins_push(x);
        w->blks[h].last = w->nins;
        if (q == h) q = h2;
      }
    }
    if (q == h) continue;
    if (kblk_is_fwd(q, h)) {
      u32 t = idom[q];
      while (t != h && t != NONE && !((w->blks[t].fl & BF_CONT) && w->blks[t].cfor == h)) t = idom[t];
      if (t == h || t == NONE) { w->blks[q].fl |= BF_CONT; w->blks[q].cfor = h; }
      continue;
    }
    int qhdr = 0;
    for (u32 k = poff[q]; k < poff[q + 1]; k++) if (rnum[padj[k]] != NONE && dominates(idom, 0, q, padj[k])) qhdr = 1;
    if (qhdr) {
      u32 c = kblk_fwd(h, w->blks[h].np, w->blks[h].pa);
      w->blks[c].fl |= BF_CONT;
      w->blks[c].cfor = h;
      Ins *t = &w->ins[w->blks[q].last - 1];
      if (w->edges[t->aux].blk == h) w->edges[t->aux].blk = c;
      if (t->op == O_BRC && w->edges[t->aux2].blk == h) w->edges[t->aux2].blk = c;
      continue;
    }
    u32 ne = w->nedges, j = kblk_fwd(q, w->blks[q].np, w->blks[q].pa);
    w->blks[j].fl |= BF_CONT;
    w->blks[j].cfor = h;
    for (u32 e = 0; e < ne; e++) if (w->edges[e].blk == q) w->edges[e].blk = j;
  }
}
static void kfix_merge(u32 z, u32 m, u32 *idom) {
  u32 nb = w->nblks, j = kblk_fwd(m, w->blks[m].np, w->blks[m].pa);
  for (u32 p = 0; p < nb; p++) {
    if (!dominates(idom, 0, z, p)) continue;
    Ins *t = &w->ins[w->blks[p].last - 1];
    if (t->op != O_BR && t->op != O_BRC) continue;
    if (w->edges[t->aux].blk == m) w->edges[t->aux].blk = j;
    if (t->op == O_BRC && w->edges[t->aux2].blk == m) w->edges[t->aux2].blk = j;
  }
}
static int kin_loop(u32 L, u32 x, const u32 *inner, const u32 *inner2) {
  u32 y = inner[x];
  while (y != NONE && y != L) y = inner2[y];
  return y == L;
}
static int kreach(u32 x0, u32 y, u32 L, u32 *lmerge, u32 *lcont) {
  u32 nb = w->nblks, *stk = TA(u32, nb + 1), sp = 0, s2[2];
  u8 *seen = tz(nb + 1);
  stk[sp++] = x0;
  seen[x0] = 1;
  while (sp) {
    u32 x = stk[--sp], ns = succs(x, s2);
    for (u32 j = 0; j < ns; j++) {
      u32 z = s2[j];
      if (z == y) return 1;
      if (L != NONE && (z == lmerge[L] || z == lcont[L] || z == L || kfwd_end(z) == lmerge[L])) continue;
      if (!seen[z]) { seen[z] = 1; stk[sp++] = z; }
    }
  }
  return 0;
}
static void kjoin(u32 a, u32 c, const u32 *D, u32 nd, const u32 *loc, u32 *idom, u32 *rnum) {
  u32 tg[2] = {a, c}, nsl = 0, sof[2][KX_MAXP];
  u8 slty[2 * KX_MAXP];
  for (u32 q = 0; q < 2; q++) {
    Blk *T = &w->blks[tg[q]];
    u8 used[2 * KX_MAXP] = {0};
    if (T->np > KX_MAXP) kfail("too many values cross one branch join (max 64)");
    for (u32 j = 0; j < T->np; j++) {
      u8 ty = w->vals[w->bpar[T->pa + j]].type;
      u32 s = 0;
      while (s < nsl && (slty[s] != ty || used[s])) s++;
      if (s == nsl) { if (nsl + 2 > KX_MAXP) kfail("too many values cross one branch join (max 64)"); slty[nsl++] = ty; }
      used[s] = 1;
      sof[q][j] = s;
    }
  }
  u32 nb0 = w->nblks, us[2 * KX_MAXP + 8], *dblk = TA(u32, w->nvals + 1), *lv = TA(u32, w->nvals + 1), nlv = 0, *preds = TA(u32, 2 * nb0 + 2), npr = 0;
  u8 *reg = tz(nb0 + 1), *islv = tz(w->nvals + 1);
  for (u32 v = 0; v < w->nvals; v++) dblk[v] = NONE;
  for (u32 b = 0; b < nb0; b++) {
    for (u32 j = 0; j < w->blks[b].np; j++) dblk[w->bpar[w->blks[b].pa + j]] = b;
    for (u32 i = w->blks[b].first; i < w->blks[b].last; i++) if (w->ins[i].dst != NONE) dblk[w->ins[i].dst] = b;
  }
  for (u32 i = 0; i < w->np; i++) dblk[w->pids[i]] = NONE;
  for (u32 b = 0; b < nb0; b++) if (rnum[b] != NONE && (dominates(idom, 0, a, b) || dominates(idom, 0, c, b))) reg[b] = 1;
  for (u32 p = 0; p < nb0; p++) {
    if (w->blks[p].last == w->blks[p].first || rnum[p] == NONE) continue;
    Ins *t = &w->ins[w->blks[p].last - 1];
    u32 ta = t->op == O_BR || t->op == O_BRC ? w->edges[t->aux].blk : NONE, tb = t->op == O_BRC ? w->edges[t->aux2].blk : NONE;
    int inD = loc[p] != NONE && loc[p] < nd && D[loc[p]] == p;
    int back = dominates(idom, 0, a, p);
    if (((ta == a || tb == a) && !back) || (inD && (ta == c || tb == c))) preds[npr++] = p;
  }
  for (u32 b = 0; b < nb0; b++) {
    if (!reg[b]) continue;
    for (u32 i = w->blks[b].first; i < w->blks[b].last; i++) {
      u32 nu = uses_of(&w->ins[i], us);
      for (u32 j = 0; j < nu; j++) {
        u32 v = us[j], dv = dblk[v];
        if ((w->vals[v].fl & VF_CONST) || dv == NONE || reg[dv] || islv[v]) continue;
        int all = 1;
        for (u32 q = 0; q < npr && all; q++) all = dominates(idom, 0, dv, preds[q]);
        if (all) continue;
        if (1 + nsl + nlv + 1 > KX_MAXP) kfail("too many values cross one branch join (max 64)");
        islv[v] = 1;
        lv[nlv++] = v;
      }
    }
  }
  u32 J = anon_blk(), pa = w->nbpar, undef[32] = {0}, tmp[KX_MAXP + 1];
  w->blks[J].fl |= BF_JOIN;
  w->blks[J].np = (u16)(1 + nsl + nlv);
  w->blks[J].pa = pa;
  *PUSH(w->bpar, w->nbpar, w->cbpar) = val_new(TI32, 0, 0, NONE);
  for (u32 s = 0; s < nsl; s++) *PUSH(w->bpar, w->nbpar, w->cbpar) = val_new(slty[s], 0, 0, NONE);
  for (u32 l = 0; l < nlv; l++) *PUSH(w->bpar, w->nbpar, w->cbpar) = val_new(w->vals[lv[l]].type, 0, 0, NONE);
  u32 nb = nb0;
  for (u32 p = 0; p < nb; p++) {
    if (p == J || w->blks[p].last == w->blks[p].first) continue;
    Ins *t = &w->ins[w->blks[p].last - 1];
    u32 es[2], n2 = 0;
    if (t->op == O_BR) es[n2++] = t->aux;
    else if (t->op == O_BRC) { es[n2++] = t->aux; es[n2++] = t->aux2; }
    for (u32 k = 0; k < n2; k++) {
      Edge *E = &w->edges[es[k]];
      u32 q = (E->blk == a && !(p < nb0 && rnum[p] != NONE && dominates(idom, 0, a, p))) ? 0 : (E->blk == c && loc[p] != NONE && loc[p] < nd && D[loc[p]] == p) ? 1 : 2;
      if (q == 2) continue;
      u32 on = E->na, oxa = E->xa;
      for (u32 j = 0; j < on; j++) tmp[j] = w->xargs[oxa + j];
      u32 nxa = w->nxargs;
      xpush(val_new(TI32, VF_CONST, q, NONE));
      for (u32 s = 0; s < nsl; s++) {
        u32 v = NONE;
        for (u32 j = 0; j < on; j++) if (sof[q][j] == s) v = tmp[j];
        if (v == NONE) { if (!undef[slty[s]]) undef[slty[s]] = val_new(slty[s], VF_CONST | VF_UNDEF, 0, NONE); v = undef[slty[s]]; }
        xpush(v);
      }
      for (u32 l = 0; l < nlv; l++) {
        u32 v = lv[l];
        if (rnum[p] == NONE || !dominates(idom, 0, dblk[v], p)) { u8 ty = w->vals[v].type; if (!undef[ty]) undef[ty] = val_new(ty, VF_CONST | VF_UNDEF, 0, NONE); v = undef[ty]; }
        xpush(v);
      }
      E = &w->edges[es[k]];
      E->blk = J; E->xa = nxa; E->na = 1 + nsl + nlv;
    }
  }
  w->blks[J].first = w->nins;
  u32 cv = val_new(TB, 0, 0, NONE);
  Ins cm = mkb(O_CMP, TI32, C_EQ, w->bpar[pa], val_new(TI32, VF_CONST, 0, NONE));
  cm.dst = cv;
  w->vals[cv].def = w->nins;
  ins_push(cm);
  Ins br = mk(O_BRC, TV);
  br.a = cv;
  br.sub = 128;
  for (u32 q = 0; q < 2; q++) {
    u32 tnp = w->blks[tg[q]].np;
    *PUSH(w->edges, w->nedges, w->cedges) = (Edge){.blk = tg[q], .xa = w->nxargs, .na = tnp};
    if (q == 0) br.aux = w->nedges - 1; else br.aux2 = w->nedges - 1;
    for (u32 j = 0; j < tnp; j++) xpush(w->bpar[pa + 1 + sof[q][j]]);
  }
  ins_push(br);
  w->blks[J].last = w->nins;
  for (u32 b = 0; b < nb0; b++) {
    if (!reg[b]) continue;
    for (u32 i = w->blks[b].first; i < w->blks[b].last; i++) for (u32 l = 0; l < nlv; l++) ins_subst(&w->ins[i], lv[l], w->bpar[pa + 1 + nsl + l]);
  }
  ksplit_same();
}
static void kclone_ret(u32 y, const u32 *D, u32 nd, const u32 *loc) {
  u32 C = anon_blk(), np = w->blks[y].np, pa = w->nbpar, n = w->blks[y].last - w->blks[y].first;
  u32 *from = TA(u32, n + np + 1), *to = TA(u32, n + np + 1), nm = 0;
  w->blks[C].np = (u16)np;
  w->blks[C].pa = pa;
  for (u32 j = 0; j < np; j++) {
    u32 ov = w->bpar[w->blks[y].pa + j], nv = val_new(w->vals[ov].type, 0, 0, NONE);
    *PUSH(w->bpar, w->nbpar, w->cbpar) = nv;
    from[nm] = ov; to[nm++] = nv;
  }
  w->blks[C].first = w->nins;
  for (u32 k = 0; k < n; k++) {
    Ins x = w->ins[w->blks[y].first + k];
    if (x.op == O_CALL || x.op == O_ICALL || x.op == O_TEX || x.op == O_SYS) {
      u32 nxa = w->nxargs;
      for (u32 j = 0; j < x.nx; j++) { u32 a = w->xargs[x.xa + j]; xpush(a); }
      x.xa = nxa;
    }
    for (u32 m = 0; m < nm; m++) ins_subst(&x, from[m], to[m]);
    if (x.dst != NONE) {
      u32 nv = val_new(w->vals[x.dst].type, w->vals[x.dst].fl & ~VF_CONST, w->vals[x.dst].bits, NONE);
      from[nm] = x.dst; to[nm++] = nv;
      x.dst = nv;
      w->vals[nv].def = w->nins;
    }
    ins_push(x);
  }
  w->blks[C].last = w->nins;
  for (u32 i = 0; i < nd; i++) {
    u32 p = D[i];
    Ins *t = &w->ins[w->blks[p].last - 1];
    if (t->op != O_BR && t->op != O_BRC) continue;
    if (w->edges[t->aux].blk == y) w->edges[t->aux].blk = C;
    if (t->op == O_BRC && w->edges[t->aux2].blk == y) w->edges[t->aux2].blk = C;
  }
  (void)loc;
}
static u32 ksel_merge(u32 b, u32 L, u32 *idom, u32 *rnum, u32 *dch_off, u32 *dch, u32 *inner, u32 *inner2, u32 *lmerge, u32 *lcont, u32 *fix) {
  u32 nb = w->nblks, *D = TA(u32, nb + 1), nd = 0, sp = 0, *stk = TA(u32, nb + 1), *loc = TA(u32, nb + 1), s2[2], F[8], nf = 0;
  for (u32 i = 0; i < nb; i++) loc[i] = NONE;
  stk[sp++] = b;
  while (sp) {
    u32 x = stk[--sp];
    if (rnum[x] == NONE || (L != NONE && !kin_loop(L, x, inner, inner2))) continue;
    loc[x] = nd;
    D[nd++] = x;
    for (u32 j = dch_off[x]; j < dch_off[x + 1]; j++) stk[sp++] = dch[j];
  }
  u32 n = nd + 1, sink = nd;
  u32 *prn = 0, *ipd = 0;
  for (int retflow = 0; retflow < 2; retflow++) {
  nf = 0;
  int incont = L != NONE && lcont[L] != L && dominates(idom, 0, lcont[L], b);
  u32 *fo = tz(4ull * (n + 1)), *ro = tz(4ull * (n + 1)), *fa = TA(u32, 2 * n + 1), *rad = TA(u32, 2 * n + 1), *ff = tz(4ull * (n + 1));
  u32 *es = TA(u32, 2 * n + 1), *ed = TA(u32, 2 * n + 1), ne = 0;
  for (u32 i = 0; i < nd; i++) {
    u32 x = D[i], ns = succs(x, s2), sk = 0;
    if (!ns && retflow) { es[ne] = i; ed[ne++] = sink; continue; }
    for (u32 j = 0; j < ns; j++) {
      u32 y = s2[j];
      if (loc[y] != NONE) { es[ne] = i; ed[ne++] = loc[y]; continue; }
      if (L != NONE && (y == lmerge[L] || y == lcont[L] || y == L || kfwd_end(y) == lmerge[L])) {
        if (incont && y != lcont[L] && !sk) { es[ne] = i; ed[ne++] = sink; sk = 1; }
        continue;
      }
      if (!sk) { es[ne] = i; ed[ne++] = sink; sk = 1; }
      { u32 dup = 0; for (u32 f = 0; f < nf; f++) dup |= F[f] == y; if (!dup) { if (nf == 8) kfail("a branch whose paths leave its region to more than 8 different blocks"); F[nf++] = y; } }
    }
  }
  for (u32 e = 0; e < ne; e++) { fo[ed[e] + 1]++; ro[es[e] + 1]++; }
  for (u32 i = 0; i < n; i++) { fo[i + 1] += fo[i]; ro[i + 1] += ro[i]; }
  for (u32 e = 0; e < ne; e++) fa[fo[ed[e]] + ff[ed[e]]++] = es[e];
  memset(ff, 0, 4ull * (n + 1));
  for (u32 e = 0; e < ne; e++) rad[ro[es[e]] + ff[es[e]]++] = ed[e];
  prn = TA(u32, n);
  ipd = dom_tree(n, sink, fo, fa, ro, rad, prn);
  if (prn[0] != NONE) break;
  if (retflow) return NONE;
  }
  if (prn[0] == NONE) return NONE;
  u32 ip = ipd[0];
  if (ip != sink) return D[ip];
  if (nf == 1) { *fix = F[0]; return NONE; }
  for (u32 f = 0; f < nf; f++) {
    u32 s3[2];
    if (!succs(F[f], s3) && nf + (prn[0] == NONE || ipd[0] == sink ? 0 : 1) > 1) { kclone_ret(F[f], D, nd, loc); *fix = (u32)-2; return NONE; }
  }
  if (nf >= 2) {
    u32 a = F[0], c = F[1];
    int ca = kreach(c, a, L, lmerge, lcont), ac = kreach(a, c, L, lmerge, lcont);
    if (ca && ac) kfail("a branch whose paths leave to two blocks that reach each other");
    if (ca || (!ac && (w->blks[c].fl & BF_JOIN) && !(w->blks[a].fl & BF_JOIN))) { a = F[1]; c = F[0]; }
    kjoin(a, c, D, nd, loc, idom, rnum);
    *fix = (u32)-2;
  }
  return NONE;
}
static int emit_spirv_try(u32 gi);
static void emit_spirv_fn(u32 gi) {
  if (!st_void) spv_init();
  kernel_prep_cfg();
  for (u32 k = 0, lim = 4 * w->nblks + 8; k < lim; k++) if (emit_spirv_try(gi)) return;
  kfail("block is the merge of two constructs and no forwarding block resolves it");
}
static int emit_spirv_try(u32 gi) {
  Val *vals = w->vals;
  Ins *ins = w->ins;
  Blk *blks = w->blks;
  Edge *edges = w->edges;
  u32 *xargs = w->xargs;
  u32 nb = w->nblks, n = nb + 1, VX = nb, s2[2], np_ = w->np, nvals = w->nvals, helper = gi != NONE;
  u32 *soff = tz(4ull * (n + 1)), *poff = tz(4ull * (n + 1));
  u32 *sadj = TA(u32, 2 * n + 1), *padj = TA(u32, 2 * n + 1);
  u32 *rsoff = tz(4ull * (n + 1)), *rpoff = tz(4ull * (n + 1));
  u32 *rsadj = TA(u32, 3 * n + 1), *rpadj = TA(u32, 3 * n + 1);
  u32 *fill = tz(4ull * (n + 1));
  for (u32 b = 0; b < nb; b++) {
    u32 ns = succs(b, s2);
    if (ns == 2 && s2[0] == s2[1]) kfail("both targets of a conditional branch are the same block");
    soff[b + 1] = ns;
    for (u32 j = 0; j < ns; j++) poff[s2[j] + 1]++;
  }
  for (u32 i = 0; i < n; i++) { soff[i + 1] += soff[i]; poff[i + 1] += poff[i]; }
  for (u32 b = 0; b < nb; b++) {
    u32 ns = succs(b, s2);
    for (u32 j = 0; j < ns; j++) { sadj[soff[b] + j] = s2[j]; padj[poff[s2[j]] + fill[s2[j]]++] = b; }
  }
  for (u32 b = 0; b < nb; b++) {
    rsoff[b + 1] = poff[b + 1] - poff[b];
    rpoff[b + 1] = soff[b + 1] - soff[b] + (soff[b + 1] == soff[b]);
    if (soff[b + 1] == soff[b]) rsoff[VX + 1]++;
  }
  for (u32 i = 0; i < n; i++) { rsoff[i + 1] += rsoff[i]; rpoff[i + 1] += rpoff[i]; }
  memset(fill, 0, 4ull * (n + 1));
  for (u32 b = 0; b < nb; b++) {
    for (u32 j = poff[b]; j < poff[b + 1]; j++) rsadj[rsoff[b] + fill[b]++] = padj[j];
    u32 k = rpoff[b];
    for (u32 j = soff[b]; j < soff[b + 1]; j++) rpadj[k++] = sadj[j];
    if (soff[b + 1] == soff[b]) { rpadj[k] = VX; rsadj[rsoff[VX] + fill[VX]++] = b; }
  }
  u32 *rnum = TA(u32, n), *prnum = TA(u32, n);
  u32 *idom = dom_tree(nb, 0, soff, sadj, poff, padj, rnum);
  (void)rsoff; (void)rsadj; (void)rpoff; (void)rpadj; (void)prnum;
  u32 nr = 0, *rpo = TA(u32, nb);
  for (u32 b = 0; b < nb; b++) if (rnum[b] != NONE) nr++;
  for (u32 b = 0; b < nb; b++) if (rnum[b] != NONE) rpo[rnum[b]] = b;
  u32 *dblk = TA(u32, nvals + 1), us[2 * KX_MAXP + 8];
  for (u32 v = 0; v < nvals; v++) dblk[v] = NONE;
  for (u32 i = 0; i < np_; i++) dblk[w->pids[i]] = 0;
  for (u32 b = 0; b < nb; b++) {
    for (u32 j = 0; j < blks[b].np; j++) dblk[w->bpar[blks[b].pa + j]] = b;
    for (u32 i = blks[b].first; i < blks[b].last; i++) if (ins[i].dst != NONE) dblk[ins[i].dst] = b;
  }
  for (u32 k = 0; k < nr; k++) {
    u32 b = rpo[k];
    for (u32 i = blks[b].first; i < blks[b].last; i++) {
      u32 nu = uses_of(&ins[i], us);
      for (u32 j = 0; j < nu; j++) {
        if (vals[us[j]].fl & VF_CONST) continue;
        u32 db = dblk[us[j]];
        if (db == NONE || rnum[db] == NONE || !dominates(idom, 0, db, b)) undom(us[j], b, rnum);
      }
    }
  }
  u32 *lmerge = TA(u32, nb), *lcont = TA(u32, nb), *inner = TA(u32, nb), *inner2 = TA(u32, nb);
  u32 *lsize = tz(4ull * nb), *mark2 = tz(4ull * nb), *stk = TA(u32, nb);
  u32 *smerge = TA(u32, nb), *mused = tz(4ull * (nb + 1));
  for (u32 b = 0; b < nb; b++) { lmerge[b] = lcont[b] = inner[b] = inner2[b] = smerge[b] = NONE; }
  for (u32 k = 0; k < nr; k++) {
    u32 h = rpo[k], latch = NONE, nl = 0;
    for (u32 j = poff[h]; j < poff[h + 1]; j++) {
      u32 q = padj[j];
      if (rnum[q] == NONE || rnum[q] < rnum[h]) continue;
      if (!dominates(idom, 0, h, q)) kfail("irreducible control flow");
      latch = q;
      nl++;
    }
    if (!nl) continue;
    if (nl > 1) kfail("loop header with more than one back edge; use one latch block");
    u32 sp = 0, stamp = h + 1, size = 1;
    mark2[h] = stamp;
    if (mark2[latch] != stamp) { mark2[latch] = stamp; stk[sp++] = latch; size++; }
    while (sp) {
      u32 b = stk[--sp];
      for (u32 j = poff[b]; j < poff[b + 1]; j++) {
        u32 q = padj[j];
        if (rnum[q] != NONE && mark2[q] != stamp) { mark2[q] = stamp; stk[sp++] = q; size++; }
      }
    }
    u32 exitb = NONE, rawb = NONE, mixed = 0;
    for (u32 b = 0; b < nb; b++) {
      if (mark2[b] != stamp) continue;
      for (u32 j = soff[b]; j < soff[b + 1]; j++)
        if (mark2[sadj[j]] != stamp) {
          u32 t = kfwd_end(sadj[j]);
          if (exitb != NONE && exitb != t) kfail("loop with more than one exit block; route exits through one block");
          if (rawb != NONE && rawb != sadj[j]) mixed = 1;
          exitb = t;
          rawb = sadj[j];
        }
    }
    if (!mixed) exitb = rawb;
    if (exitb != NONE && !dominates(idom, 0, h, exitb)) { kfix_merge(h, exitb, idom); return 0; }
    if (exitb == NONE) kfail("loop without an exit");
    lmerge[h] = exitb;
    {
      u32 t = latch;
      while (t != h && t != NONE && !((blks[t].fl & BF_CONT) && blks[t].cfor == h)) t = idom[t];
      lcont[h] = (t != h && t != NONE) ? t : latch;
    }
    lsize[h] = size;
    if (mused[exitb]) { u32 o = mused[exitb] - 1; kfix_merge(dominates(idom, 0, o, h) ? h : o, exitb, idom); return 0; }
    mused[exitb] = h + 1;
    if (lcont[h] != h && !mused[lcont[h]]) mused[lcont[h]] = h + 1;
    for (u32 b = 0; b < nb; b++) {
      if (mark2[b] != stamp) continue;
      if (inner[b] == NONE || lsize[inner[b]] > size) { inner2[b] = inner[b]; inner[b] = h; }
      else if (inner2[b] == NONE || lsize[inner2[b]] > size) inner2[b] = h;
    }
  }
  u32 nunr = 0, *dch_off = tz(4ull * (nb + 2)), *dch = TA(u32, nb + 1), *dfill = tz(4ull * (nb + 1));
  for (u32 b = 1; b < nb; b++) if (rnum[b] != NONE && idom[b] != NONE) dch_off[idom[b] + 1]++;
  for (u32 b = 0; b < nb; b++) dch_off[b + 1] += dch_off[b];
  for (u32 b = 1; b < nb; b++) if (rnum[b] != NONE && idom[b] != NONE) dch[dch_off[idom[b]] + dfill[idom[b]]++] = b;
  for (u32 k = 0; k < nr; k++) {
    u32 b = rpo[k];
    Ins *t = &ins[blks[b].last - 1];
    if (t->op != O_BRC || lmerge[b] != NONE) continue;
    u32 A = edges[t->aux].blk, B = edges[t->aux2].blk, L = inner[b];
    if (L != NONE && (A == lmerge[L] || B == lmerge[L] || A == lcont[L] || B == lcont[L] || A == L || B == L)) continue;
    u32 fix = NONE, m = ksel_merge(b, L, idom, rnum, dch_off, dch, inner, inner2, lmerge, lcont, &fix);
    if (fix == (u32)-2) return 0;
    if (fix != NONE) { kfix_merge(b, fix, idom); return 0; }
    if (m == NONE) m = nb + nunr++;
    else if (mused[m]) { u32 o = mused[m] - 1; kfix_merge(dominates(idom, 0, o, b) ? b : o, m, idom); return 0; }
    else mused[m] = b + 1;
    smerge[b] = m;
  }
  u32 *vid = TA(u32, nvals + 1), *lbl = TA(u32, nb + nunr + 1);
  for (u32 v = 0; v < nvals; v++) vid[v] = (vals[v].fl & VF_CONST) ? NONE : sid();
  u8 *nuni = TA(u8, nvals + 1);
  for (u32 v = 0; v < nvals; v++) nuni[v] = !(vals[v].fl & VF_CONST);
  if (!helper) for (u32 i = 0; i < np_; i++) nuni[w->pids[i]] = 0;
  for (u32 k = 0; k < nr; k++)
    for (u32 i = blks[rpo[k]].first; i < blks[rpo[k]].last; i++) {
      Ins *x = &ins[i];
      if (x->dst == NONE) continue;
      if (x->op == O_SPEC) { nuni[x->dst] = 0; continue; }
      if (x->op != O_BIN && x->op != O_CMP && x->op != O_CAST && x->op != O_FMA && x->op != O_SEL && x->op != O_PTRADD) continue;
      u32 nu = uses_of(x, us), any = 0;
      for (u32 j = 0; j < nu; j++) any |= nuni[us[j]];
      nuni[x->dst] = (u8)any;
    }
  for (u32 b = 0; b < nb + nunr; b++) lbl[b] = sid();
  u32 pcvar = 0, fnid = helper ? gfns[gi].id : sid(), ftype = st_fn;
  if (helper) {
    ftype = spv_ftype(w->ret, np_, w->pt);
    gfns[gi].np = (u8)np_;
    gfns[gi].ret = w->ret;
    for (u32 i = 0; i < np_; i++) gfns[gi].sig |= (u64)w->pt[i] << (4 * i);
  } else if (np_ || w->gcr) {
    u32 st = sid();
    sop(SB_TYPES, 30, 2 + np_ + w->gcr); spw(SB_TYPES, st);
    for (u32 i = 0; i < np_; i++) spw(SB_TYPES, sty(w->pt[i]));
    if (w->gcr) spw(SB_TYPES, st_u64);
    for (u32 i = 0; i < np_; i++) { sop(SB_DEC, 72, 5); spw(SB_DEC, st); spw(SB_DEC, i); spw(SB_DEC, 35); spw(SB_DEC, 8 * i); }
    if (w->gcr) { sop(SB_DEC, 72, 5); spw(SB_DEC, st); spw(SB_DEC, np_); spw(SB_DEC, 35); spw(SB_DEC, 128); }
    sop(SB_DEC, 71, 3); spw(SB_DEC, st); spw(SB_DEC, 2);
    u32 pt = sid();
    sop(SB_TYPES, 32, 4); spw(SB_TYPES, pt); spw(SB_TYPES, 9); spw(SB_TYPES, st);
    pcvar = sid();
    sop(SB_TYPES, 59, 4); spw(SB_TYPES, pt); spw(SB_TYPES, pcvar); spw(SB_TYPES, 9);
  }
  u32 ldsvar = 0;
  if (!helper && w->lds_bytes) {
    u32 len = sconst_raw(st_u32, w->lds_bytes / 4, 0, 0), at = sid(), pt = sid();
    sop(SB_TYPES, 28, 4); spw(SB_TYPES, at); spw(SB_TYPES, st_u32); spw(SB_TYPES, len);
    sop(SB_TYPES, 32, 4); spw(SB_TYPES, pt); spw(SB_TYPES, 4); spw(SB_TYPES, at);
    ldsvar = sid();
    sop(SB_TYPES, 59, 4); spw(SB_TYPES, pt); spw(SB_TYPES, ldsvar); spw(SB_TYPES, 4);
  }
  if (!helper) {
    if (!kents) kents = (KEnt *)map_anon(sizeof(KEnt) * ((u64)g.nitems + 1));
    kents[nkents++] = (KEnt){fnid, w->fname_s, w->fname_n, pcvar, ldsvar};
  }
  u32 smask_live = 0;
  for (u32 k = 0; k < nr; k++)
    for (u32 i = blks[rpo[k]].first; i < blks[rpo[k]].last; i++) if (ins[i].op == O_SPEC) smask_live |= 1u << ins[i].aux;
  if (!helper) {
    if (smask_live) {
      char sb[320];
      Bw b = {sb, sb + sizeof sb};
      bs(&b, "rigc_spec ");
      for (u32 k = 0; k < w->fname_n && k < 255; k++) *b.p++ = (char)src[w->fname_s + k];
      bs(&b, " ");
      bu(&b, smask_live);
      u32 n = (u32)(b.p - sb);
      sop(SB_DBG, 7, 2 + n / 4 + 1); spw(SB_DBG, sid()); sstr(SB_DBG, (const u8 *)sb, n);
    }
    sop(SB_EXEC, 16, 6); spw(SB_EXEC, fnid); spw(SB_EXEC, 17); spw(SB_EXEC, w->wg[0]); spw(SB_EXEC, w->wg[1]); spw(SB_EXEC, w->wg[2]);
    for (u32 i = 0; i < np_; i++) sptr(st_pcp, 9, w->pt[i]);
    if (w->gcr) { sptr(st_pcp, 9, TI); sconst_raw(st_u32, np_, 0, 0); gc_var(); }
  }
  for (u32 k = 0; k < nr; k++) {
    Blk *B = &blks[rpo[k]];
    for (u32 i = B->first; i < B->last; i++) {
      Ins *x = &ins[i];
      if (is16st(x)) s16init();
      else if ((x->op == O_LOAD || x->op == O_STORE) && x->nx == 3) sptr(st_psb, 5349, TF32);
      else if ((x->op == O_LOAD || x->op == O_STORE) && (x->nx == 4 || (x->op == O_LOAD && x->nx))) {
        if (!st_psb32) { st_psb32 = sid(); sop(SB_TYPES, 32, 4); spw(SB_TYPES, st_psb32); spw(SB_TYPES, 5349); spw(SB_TYPES, st_u32); }
      } else if ((x->op == O_LOAD || x->op == O_STORE) && x->t == TI32) {
        if (!st_psb32) { st_psb32 = sid(); sop(SB_TYPES, 32, 4); spw(SB_TYPES, st_psb32); spw(SB_TYPES, 5349); spw(SB_TYPES, st_u32); }
        st_psb[TI32] = st_psb32;
      } else if (x->op == O_LOAD || x->op == O_STORE) sptr(st_psb, 5349, x->t);
      u32 nu = uses_of(x, us);
      for (u32 j = 0; j < nu; j++) if ((vals[us[j]].fl & (VF_CONST | VF_UNDEF)) == VF_CONST) sconst(vals[us[j]].type, vals[us[j]].bits);
      if (x->op == O_CAST && x->sub == K_ZEXT) { sconst(TI, 0); sconst(TI, 1); }
      if (x->op == O_GID) sconst_raw(st_u32, 0, 0, 0);
      if (x->op == O_SPEC) spec_sid(x->aux, x->t);
    }
  }
  if (!helper) for (u32 i = 0; i < np_; i++) sconst_raw(st_u32, i, 0, 0);
#define VOP(v) ((vals[v].fl & VF_UNDEF) ? sundef(vals[v].type) : (vals[v].fl & VF_CONST) ? sconst(vals[v].type, vals[v].bits) : vid[v])
#define F0 SB_FNS
  sop(F0, 54, 5); spw(F0, w->ret == TV ? st_void : sty(w->ret)); spw(F0, fnid); spw(F0, helper && w->noinl ? 2 : 0); spw(F0, ftype);
  if (helper) for (u32 i = 0; i < np_; i++) { sop(F0, 55, 3); spw(F0, sty(w->pt[i])); spw(F0, vid[w->pids[i]]); }
  for (u32 k = 0; k < nr; k++) {
    u32 b = rpo[k];
    Blk *B = &blks[b];
    sop(F0, 248, 2); spw(F0, lbl[b]);
    for (u32 j = 0; j < B->np; j++) {
      u32 npred = 0, pv = w->bpar[B->pa + j];
      for (u32 q = poff[b]; q < poff[b + 1]; q++) npred += rnum[padj[q]] != NONE;
      sop(F0, 245, 3 + 2 * npred); spw(F0, sty(vals[pv].type)); spw(F0, vid[pv]);
      for (u32 q = poff[b]; q < poff[b + 1]; q++) {
        u32 pb = padj[q];
        if (rnum[pb] == NONE) continue;
        Ins *t = &ins[blks[pb].last - 1];
        u32 e = edges[t->aux].blk == b ? t->aux : t->aux2;
        spw(F0, VOP(xargs[edges[e].xa + j]));
        spw(F0, lbl[pb]);
      }
    }
    if (b == 0 && !helper)
      for (u32 i = 0; i < np_; i++) {
        u32 ac = sid();
        sop(F0, 65, 5); spw(F0, sptr(st_pcp, 9, w->pt[i])); spw(F0, ac); spw(F0, pcvar); spw(F0, sconst_raw(st_u32, i, 0, 0));
        sop(F0, 61, 4); spw(F0, sty(w->pt[i])); spw(F0, vid[w->pids[i]]); spw(F0, ac);
      }
    if (b == 0 && !helper && w->gcr) {
      u32 ac = sid(), rv = sid();
      sop(F0, 65, 5); spw(F0, sptr(st_pcp, 9, TI)); spw(F0, ac); spw(F0, pcvar); spw(F0, sconst_raw(st_u32, np_, 0, 0));
      sop(F0, 61, 4); spw(F0, st_u64); spw(F0, rv); spw(F0, ac);
      sop(F0, 62, 3); spw(F0, gc_var()); spw(F0, rv);
    }
    for (u32 i = B->first; i < B->last; i++) {
      Ins *x = &ins[i];
      u32 d = x->dst != NONE ? vid[x->dst] : 0;
      switch (x->op) {
      case O_BIN: {
        static const u32 iop[] = {128, 130, 132, 135, 138, 199, 197, 198, 196, 194, 195};
        static const u32 bop[] = {0, 0, 0, 0, 0, 167, 166, 165};
        static const u32 fop[] = {129, 131, 133, 136};
        if (x->t == TI4) {
          u8 sb = x->sub;
          if (sb == B_VEQ || sb == B_VGT) {
            u32 cb = sid(), m = svconst(&sc_uv4m, st_uv4, sconst_raw(st_u32, 0xFFFFFFFFu, 0, 0)), z = svconst(&sc_uv4z, st_uv4, sconst_raw(st_u32, 0, 0, 0));
            sop(F0, sb == B_VEQ ? 170 : 173, 5); spw(F0, st_bv4); spw(F0, cb); spw(F0, VOP(x->a)); spw(F0, VOP(x->b));
            sop(F0, 169, 6); spw(F0, st_uv4); spw(F0, d); spw(F0, cb); spw(F0, m); spw(F0, z);
          } else if (sb == B_MIN || sb == B_MAX) {
            sop(F0, 12, 7); spw(F0, st_uv4); spw(F0, d); spw(F0, st_glsl); spw(F0, sb == B_MIN ? 39 : 42); spw(F0, VOP(x->a)); spw(F0, VOP(x->b));
          } else if (sb == B_ANDN) {
            u32 na = sid();
            sop(F0, 200, 4); spw(F0, st_uv4); spw(F0, na); spw(F0, VOP(x->a));
            sop(F0, 199, 5); spw(F0, st_uv4); spw(F0, d); spw(F0, na); spw(F0, VOP(x->b));
          } else if (sb >= B_SHL && sb <= B_SAR && vals[x->b].type == TI) {
            u64 c = vals[x->b].bits;
            if (c >= 32 && sb != B_SAR) { sop(F0, 199, 5); spw(F0, st_uv4); spw(F0, d); spw(F0, VOP(x->a)); spw(F0, svconst(&sc_uv4z, st_uv4, sconst_raw(st_u32, 0, 0, 0))); }
            else {
              u32 cs = sconst_raw(st_u32, c >= 32 ? 31 : (u32)c, 0, 0), cv = sid();
              sop(SB_TYPES, 44, 7); spw(SB_TYPES, st_uv4); spw(SB_TYPES, cv); for (int k = 0; k < 4; k++) spw(SB_TYPES, cs);
              sop(F0, iop[sb], 5); spw(F0, st_uv4); spw(F0, d); spw(F0, VOP(x->a)); spw(F0, cv);
            }
          } else { sop(F0, iop[sb], 5); spw(F0, st_uv4); spw(F0, d); spw(F0, VOP(x->a)); spw(F0, VOP(x->b)); }
          break;
        }
        if (x->t == TV4 && x->sub >= B_AND && x->sub != B_MIN && x->sub != B_MAX) {
          if (x->sub == B_AND || x->sub == B_OR || x->sub == B_XOR || x->sub == B_ANDN) {
            u32 ua = sid(), ub = sid(), ur = sid();
            sop(F0, 124, 4); spw(F0, st_uv4); spw(F0, ua); spw(F0, VOP(x->a));
            sop(F0, 124, 4); spw(F0, st_uv4); spw(F0, ub); spw(F0, VOP(x->b));
            if (x->sub == B_ANDN) { u32 na = sid(); sop(F0, 200, 4); spw(F0, st_uv4); spw(F0, na); spw(F0, ua); ua = na; }
            sop(F0, x->sub == B_OR ? 197 : x->sub == B_XOR ? 198 : 199, 5); spw(F0, st_uv4); spw(F0, ur); spw(F0, ua); spw(F0, ub);
            sop(F0, 124, 4); spw(F0, st_v4); spw(F0, d); spw(F0, ur);
          } else {
            u32 cb = sid(), op = x->sub == B_VEQ ? 180 : x->sub == B_VNE ? 183 : x->sub == B_VLT ? 184 : x->sub == B_VLE ? 188 : x->sub == B_VGT ? 186 : 190;
            sop(F0, op, 5); spw(F0, st_bv4); spw(F0, cb); spw(F0, VOP(x->a)); spw(F0, VOP(x->b));
            u32 m = svconst(&sc_v4m, st_v4, sconst_raw(st_f32, 0xFFFFFFFFu, 0, 0)), z = svconst(&sc_v4z, st_v4, sconst_raw(st_f32, 0, 0, 0));
            sop(F0, 169, 6); spw(F0, st_v4); spw(F0, d); spw(F0, cb); spw(F0, m); spw(F0, z);
          }
          break;
        }
        if (x->sub >= B_POW) {
          sop(F0, 12, 7); spw(F0, st_f32); spw(F0, d); spw(F0, st_glsl); spw(F0, tr_glsl[10 + x->sub - B_POW]); spw(F0, VOP(x->a)); spw(F0, VOP(x->b));
          break;
        }
        if (x->sub == B_MIN || x->sub == B_MAX) {
          u32 gl = isvec(x->t) ? (x->sub == B_MIN ? 37 : 40) : (x->fl & F_UNS) ? (x->sub == B_MIN ? 38 : 41) : (x->sub == B_MIN ? 39 : 42);
          sop(F0, 12, 7); spw(F0, sty(x->t)); spw(F0, d); spw(F0, st_glsl); spw(F0, gl); spw(F0, VOP(x->a)); spw(F0, VOP(x->b));
          break;
        }
        if ((x->fl & F_UNS) && (x->sub == B_DIV || x->sub == B_REM)) {
          sop(F0, x->sub == B_DIV ? 134 : 137, 5); spw(F0, sty(x->t)); spw(F0, d); spw(F0, VOP(x->a)); spw(F0, VOP(x->b));
          break;
        }
        if ((x->sub == B_DIV || x->sub == B_REM) && (x->t == TI || x->t == TI32) && (vals[x->b].fl & (VF_CONST | VF_UNDEF)) == VF_CONST) {
          u32 W = x->t == TI ? 64 : 32;
          u64 c = W == 64 ? vals[x->b].bits : (u32)vals[x->b].bits;
          if (c >= 2 && !(c & (c - 1)) && !(c >> (W - 1))) {
            u32 k = (u32)__builtin_ctzll(c), ty = sty(x->t), s = sid(), t = sid(), u = sid(), q = x->sub == B_DIV ? d : sid();
            sop(F0, 195, 5); spw(F0, ty); spw(F0, s); spw(F0, VOP(x->a)); spw(F0, sconst(x->t, W - 1));
            sop(F0, 194, 5); spw(F0, ty); spw(F0, t); spw(F0, s); spw(F0, sconst(x->t, W - k));
            sop(F0, 128, 5); spw(F0, ty); spw(F0, u); spw(F0, VOP(x->a)); spw(F0, t);
            sop(F0, 195, 5); spw(F0, ty); spw(F0, q); spw(F0, u); spw(F0, sconst(x->t, k));
            if (x->sub == B_REM) {
              u32 m = sid();
              sop(F0, 196, 5); spw(F0, ty); spw(F0, m); spw(F0, q); spw(F0, sconst(x->t, k));
              sop(F0, 130, 5); spw(F0, ty); spw(F0, d); spw(F0, VOP(x->a)); spw(F0, m);
            }
            break;
          }
        }
        if (x->sub == B_REM && !isvec(x->t)) {
          u32 q = sid(), m = sid();
          sop(F0, 135, 5); spw(F0, sty(x->t)); spw(F0, q); spw(F0, VOP(x->a)); spw(F0, VOP(x->b));
          sop(F0, 132, 5); spw(F0, sty(x->t)); spw(F0, m); spw(F0, q); spw(F0, VOP(x->b));
          sop(F0, 130, 5); spw(F0, sty(x->t)); spw(F0, d); spw(F0, VOP(x->a)); spw(F0, m);
          break;
        }
        u32 op = x->t == TB ? bop[x->sub] : isvec(x->t) ? fop[x->sub] : iop[x->sub];
        sop(F0, op, 5); spw(F0, sty(x->t)); spw(F0, d); spw(F0, VOP(x->a)); spw(F0, VOP(x->b));
        if (isvec(x->t)) { sop(SB_DEC, 71, 3); spw(SB_DEC, d); spw(SB_DEC, 42); }
        break;
      }
      case O_CMP: {
        static const u32 iop[] = {170, 171, 177, 179, 173, 175}, uop[] = {170, 171, 176, 178, 172, 174}, fop[] = {180, 183, 184, 188, 186, 190}, bop[] = {164, 165};
        u32 op = x->t == TB ? bop[x->sub] : isvec(x->t) ? fop[x->sub] : (x->fl & F_UNS) ? uop[x->sub] : iop[x->sub];
        sop(F0, op, 5); spw(F0, st_bool); spw(F0, d); spw(F0, VOP(x->a)); spw(F0, VOP(x->b));
        break;
      }
      case O_CAST:
        if (x->sub == K_ZEXT) { sop(F0, 169, 6); spw(F0, st_u64); spw(F0, d); spw(F0, VOP(x->a)); spw(F0, sconst(TI, 1)); spw(F0, sconst(TI, 0)); break; }
        if (x->sub == K_HSUM) {
          u32 lane[4], type = sty(x->t), v = VOP(x->a), add = x->t == TI32 ? 128 : 129;
          for (int i = 0; i < 4; i++) {
            lane[i] = sid();
            sop(F0, 81, 5); spw(F0, type); spw(F0, lane[i]); spw(F0, v); spw(F0, i);
          }
          for (int i = 0; i < 3; i++) {
            u32 sum = i == 2 ? d : sid();
            sop(F0, add, 5); spw(F0, type); spw(F0, sum); spw(F0, lane[i*2%4]); spw(F0, lane[i == 2 ? 2 : i*2+1]);
            lane[i*2%4] = sum;
          }
          break;
        }
        if (x->sub == K_UNPACK_LO || x->sub == K_UNPACK_HI) {
          u32 shift[4], counts = sid(), mask = sid(), word = sid(), shifted = sid(), v = VOP(x->a);
          for (int i = 0; i < 4; i++) shift[i] = sconst(TI32, 4*i + (x->sub == K_UNPACK_HI ? 16 : 0));
          u32 nibble = sconst(TI32, 15);
          sop(SB_TYPES, 44, 7); spw(SB_TYPES, st_uv4); spw(SB_TYPES, counts); for (int i = 0; i < 4; i++) spw(SB_TYPES, shift[i]);
          sop(SB_TYPES, 44, 7); spw(SB_TYPES, st_uv4); spw(SB_TYPES, mask); for (int i = 0; i < 4; i++) spw(SB_TYPES, nibble);
          sop(F0, 80, 7); spw(F0, st_uv4); spw(F0, word); for (int i = 0; i < 4; i++) spw(F0, v);
          sop(F0, 194, 5); spw(F0, st_uv4); spw(F0, shifted); spw(F0, word); spw(F0, counts);
          sop(F0, 199, 5); spw(F0, st_uv4); spw(F0, d); spw(F0, shifted); spw(F0, mask);
          break;
        }
        if (x->sub == K_SPLAT || x->sub == K_SPLATD) {
          u32 v = VOP(x->a);
          sop(F0, 80, 7); spw(F0, sty(x->t)); spw(F0, d); spw(F0, v); spw(F0, v); spw(F0, v); spw(F0, v);
          break;
        }
        if (x->sub == K_CVTDQ || x->sub == K_CVTTPS || x->sub == K_BITCAST) {
          sop(F0, x->sub == K_CVTDQ ? 111 : x->sub == K_CVTTPS ? 110 : 124, 4); spw(F0, sty(x->t)); spw(F0, d); spw(F0, VOP(x->a));
          break;
        }
        if (x->sub >= K_SIN) {
          sop(F0, 12, 6); spw(F0, st_f32); spw(F0, d); spw(F0, st_glsl); spw(F0, x->sub == K_RSQRT ? 32 : tr_glsl[x->sub - K_SIN]); spw(F0, VOP(x->a));
          break;
        }
        if (x->sub == K_SQRT || isround(x->sub) || x->sub == K_ABS) {
          u32 gl = x->sub == K_SQRT ? 31 : x->sub == K_FLOOR ? 8 : x->sub == K_CEIL ? 9 : x->sub == K_TRUNC ? 3 : x->sub == K_ROUND ? 2 : isvec(x->t) ? 4 : 5;
          sop(F0, 12, 6); spw(F0, sty(x->t)); spw(F0, d); spw(F0, st_glsl); spw(F0, gl); spw(F0, VOP(x->a));
          break;
        }
        if ((x->sub == K_BITF2I && x->t == TI32) || (x->sub == K_BITI2F && vals[x->a].type == TI32)) {
          sop(F0, 124, 4); spw(F0, sty(x->t)); spw(F0, d); spw(F0, VOP(x->a));
          break;
        }
        if (x->sub == K_SEXT || x->sub == K_ZEXT32 || x->sub == K_TRUNC32) {
          sop(F0, x->sub == K_SEXT ? 114 : 113, 4); spw(F0, sty(x->t)); spw(F0, d); spw(F0, VOP(x->a));
          break;
        }
        if (x->sub == K_BITF2I || x->sub == K_BITI2F) {
          u32 t32 = sid(), f2i = x->sub == K_BITF2I;
          sop(F0, f2i ? 124 : 113, 4); spw(F0, st_u32); spw(F0, t32); spw(F0, VOP(x->a));
          sop(F0, f2i ? 113 : 124, 4); spw(F0, sty(x->t)); spw(F0, d); spw(F0, t32);
          break;
        }
        sop(F0, x->sub == K_SITOFP || x->sub == K_SITOFP32 || x->sub == K_I32TOF32 || x->sub == K_I32TOF64 ? 111 : x->sub == K_FPTOSI || x->sub == K_FPTOSI32 || x->sub == K_F32TOI32 || x->sub == K_F64TOI32 ? 110 : x->sub == K_FPEXT || x->sub == K_FPTRUNC ? 115 : x->sub == K_BITD2I || x->sub == K_BITI2D ? 124 : 83, 4);
        spw(F0, sty(x->t)); spw(F0, d); spw(F0, VOP(x->a));
        break;
      case O_FMA:
        sop(F0, 12, 8); spw(F0, sty(x->t)); spw(F0, d); spw(F0, st_glsl); spw(F0, 50); spw(F0, VOP(x->a)); spw(F0, VOP(x->b)); spw(F0, VOP(x->c));
        break;
      case O_SEL:
        if (is128(x->t)) {
          u32 um = x->t == TI4 ? VOP(x->a) : sid(), cb = sid(), z = svconst(&sc_uv4z, st_uv4, sconst_raw(st_u32, 0, 0, 0));
          if (x->t == TV4) { sop(F0, 124, 4); spw(F0, st_uv4); spw(F0, um); spw(F0, VOP(x->a)); }
          sop(F0, 177, 5); spw(F0, st_bv4); spw(F0, cb); spw(F0, um); spw(F0, z);
          sop(F0, 169, 6); spw(F0, sty(x->t)); spw(F0, d); spw(F0, cb); spw(F0, VOP(x->b)); spw(F0, VOP(x->c));
          break;
        }
        sop(F0, 169, 6); spw(F0, sty(x->t)); spw(F0, d); spw(F0, VOP(x->a)); spw(F0, VOP(x->b)); spw(F0, VOP(x->c));
        break;
      case O_ATOM: {
        u32 pid = sid(), ty = sty(x->t), sc = sconst_raw(st_u32, 1, 0, 0), sm = sconst_raw(st_u32, 0, 0, 0);
        sop(F0, 120, 4); spw(F0, x->t == TF32 ? sptr(st_psb, 5349, TF32) : psb32()); spw(F0, pid); spw(F0, VOP(x->a));
        if (x->sub == A_STORE) { sop(F0, 228, 5); spw(F0, pid); spw(F0, sc); spw(F0, sm); spw(F0, VOP(x->b)); break; }
        if (x->sub == A_LOAD) { sop(F0, 227, 6); spw(F0, ty); spw(F0, d); spw(F0, pid); spw(F0, sc); spw(F0, sm); break; }
        if (x->sub == A_CAS) { sop(F0, 230, 9); spw(F0, ty); spw(F0, d); spw(F0, pid); spw(F0, sc); spw(F0, sm); spw(F0, sm); spw(F0, VOP(x->c)); spw(F0, VOP(x->b)); break; }
        if (x->t == TF32) spv_need(1, 6033, "SPV_EXT_shader_atomic_float_add");
        u32 op = x->t == TF32 ? 6035 : x->sub == A_ADD ? 234 : x->sub == A_MIN ? 236 : x->sub == A_MAX ? 238 : 229;
        sop(F0, op, 7); spw(F0, ty); spw(F0, d); spw(F0, pid); spw(F0, sc); spw(F0, sm); spw(F0, VOP(x->b));
        break;
      }
      case O_TEX: {
        tex_types();
        u32 sub = x->sub, d3 = sub == TX_S3 || sub == TX_L3 || sub == TX_W3, samp = sub <= TX_S2, b = (d3 ? 0 : 2) + !samp;
        u32 pe = sid(), im = sid(), co = sid(), *xa = &xargs[x->xa];
        if (nuni[xa[0]]) {
          spv_need(2048, 5301, 0);
          spv_need(samp ? 4096 : 8192, samp ? 5307 : 5309, 0);
          sop(SB_DEC, 71, 3); spw(SB_DEC, pe); spw(SB_DEC, 5300);
          sop(SB_DEC, 71, 3); spw(SB_DEC, im); spw(SB_DEC, 5300);
        }
        sop(F0, 65, 5); spw(F0, tx_eptr[b]); spw(F0, pe); spw(F0, tx_var[b]); spw(F0, VOP(xa[0]));
        sop(F0, 61, 4); spw(F0, tx_ty[b]); spw(F0, im); spw(F0, pe);
        if (samp) {
          u32 v = VOP(xa[1]);
          sop(F0, 79, 5 + 2 + d3); spw(F0, d3 ? st_f3 : st_f2); spw(F0, co); spw(F0, v); spw(F0, v); spw(F0, 0); spw(F0, 1); if (d3) spw(F0, 2);
          sop(F0, 88, 7); spw(F0, st_v4); spw(F0, d); spw(F0, im); spw(F0, co); spw(F0, 2); spw(F0, VOP(xa[2]));
          break;
        }
        sop(F0, 80, 3 + 2 + d3); spw(F0, d3 ? st_v3 : st_uv2); spw(F0, co); spw(F0, VOP(xa[1])); spw(F0, VOP(xa[2])); if (d3) spw(F0, VOP(xa[3]));
        if (sub == TX_L3 || sub == TX_L2) { sop(F0, 98, 5); spw(F0, st_v4); spw(F0, d); spw(F0, im); spw(F0, co); }
        else { sop(F0, 99, 4); spw(F0, im); spw(F0, co); spw(F0, VOP(xa[d3 ? 4 : 3])); }
        break;
      }
      case O_SG: {
        u32 sc = sconst_raw(st_u32, 3, 0, 0), sub = x->sub, at = x->a != NONE ? vals[x->a].type : 0, ty = sty(x->t);
        if (sub <= SG_ID) { sop(F0, 61, 4); spw(F0, st_u32); spw(F0, d); spw(F0, sg_var(sub)); break; }
        if (sub == SG_ELECT) { spv_need(32, 61, 0); sop(F0, 333, 4); spw(F0, st_bool); spw(F0, d); spw(F0, sc); break; }
        if (sub == SG_ANY || sub == SG_ALL) { spv_need(64, 62, 0); sop(F0, sub == SG_ANY ? 335 : 334, 5); spw(F0, st_bool); spw(F0, d); spw(F0, sc); spw(F0, VOP(x->a)); break; }
        if (sub == SG_BALLOT) {
          spv_need(128, 64, 0);
          u32 bv = sid(), bx = sid(), by = sid(), ux = sid(), uy = sid(), sh = sid();
          sop(F0, 339, 5); spw(F0, st_uv4); spw(F0, bv); spw(F0, sc); spw(F0, VOP(x->a));
          sop(F0, 81, 5); spw(F0, st_u32); spw(F0, bx); spw(F0, bv); spw(F0, 0);
          sop(F0, 81, 5); spw(F0, st_u32); spw(F0, by); spw(F0, bv); spw(F0, 1);
          sop(F0, 113, 4); spw(F0, st_u64); spw(F0, ux); spw(F0, bx);
          sop(F0, 113, 4); spw(F0, st_u64); spw(F0, uy); spw(F0, by);
          sop(F0, 196, 5); spw(F0, st_u64); spw(F0, sh); spw(F0, uy); spw(F0, sconst(TI, 32));
          sop(F0, 197, 5); spw(F0, st_u64); spw(F0, d); spw(F0, ux); spw(F0, sh);
          break;
        }
        if (sub == SG_BCAST) { spv_need(128, 64, 0); sop(F0, 338, 5); spw(F0, ty); spw(F0, d); spw(F0, sc); spw(F0, VOP(x->a)); break; }
        if (sub == SG_SHUF) { spv_need(256, 65, 0); sop(F0, 345, 6); spw(F0, ty); spw(F0, d); spw(F0, sc); spw(F0, VOP(x->a)); spw(F0, VOP(x->b)); break; }
        spv_need(512, 63, 0);
        u32 fl = at == TF32, op = sub == SG_MIN ? (fl ? 355 : 353) : sub == SG_MAX ? (fl ? 358 : 356) : (fl ? 350 : 349);
        sop(F0, op, 6); spw(F0, ty); spw(F0, d); spw(F0, sc); spw(F0, sub == SG_PREFIX ? 2 : 0); spw(F0, VOP(x->a));
        break;
      }
      case O_GREC: {
        u32 a = gc_u64(x->a, vid), bb = gc_u64(x->b, vid);
        sop(F0, 57, 7); spw(F0, st_void); spw(F0, sid()); spw(F0, gc_fn()); spw(F0, sconst_raw(st_u32, x->aux, 0, 0)); spw(F0, a); spw(F0, bb);
        break;
      }
      case O_BARRIER: {
        u32 c2 = sconst_raw(st_u32, 2, 0, 0);
        sop(F0, 224, 4); spw(F0, c2); spw(F0, c2); spw(F0, sconst_raw(st_u32, 0x108, 0, 0));
        break;
      }
      case O_LDS: {
        u32 n = x->t == TV4 ? 4 : 1, idx = sid(), pv[4], ws[4];
        sop(F0, 194, 5); spw(F0, st_u32); spw(F0, idx); spw(F0, VOP(x->a)); spw(F0, sconst_raw(st_u32, 2, 0, 0));
        for (u32 k = 0; k < n; k++) {
          u32 ik = idx;
          if (k) { ik = sid(); sop(F0, 128, 5); spw(F0, st_u32); spw(F0, ik); spw(F0, idx); spw(F0, sconst_raw(st_u32, k, 0, 0)); }
          pv[k] = sid();
          sop(F0, 65, 5); spw(F0, st_wgu32); spw(F0, pv[k]); spw(F0, ldsvar); spw(F0, ik);
        }
        if (x->sub == LD_LOAD) {
          for (u32 k = 0; k < n; k++) {
            u32 raw = x->t == TI32 ? d : sid();
            sop(F0, 61, 4); spw(F0, st_u32); spw(F0, raw); spw(F0, pv[k]);
            if (x->t != TI32) { ws[k] = x->t == TF32 ? d : sid(); sop(F0, 124, 4); spw(F0, st_f32); spw(F0, ws[k]); spw(F0, raw); }
          }
          if (x->t == TV4) { sop(F0, 80, 7); spw(F0, st_v4); spw(F0, d); for (u32 k = 0; k < 4; k++) spw(F0, ws[k]); }
        } else if (x->sub == LD_STORE) {
          for (u32 k = 0; k < n; k++) {
            u32 v = VOP(x->b);
            if (x->t == TV4) { u32 e = sid(); sop(F0, 81, 5); spw(F0, st_f32); spw(F0, e); spw(F0, v); spw(F0, k); v = e; }
            if (x->t != TI32) { u32 u = sid(); sop(F0, 124, 4); spw(F0, st_u32); spw(F0, u); spw(F0, v); v = u; }
            sop(F0, 62, 3); spw(F0, pv[k]); spw(F0, v);
          }
        } else {
          sop(F0, x->sub == LD_ADD ? 234 : x->sub == LD_MIN ? 236 : 238, 7); spw(F0, st_u32); spw(F0, d); spw(F0, pv[0]);
          spw(F0, sconst_raw(st_u32, 2, 0, 0)); spw(F0, sconst_raw(st_u32, 0, 0, 0)); spw(F0, VOP(x->b));
        }
        break;
      }
      case O_VLANE:
        if (x->sub == VL_EXTRACT) { sop(F0, 81, 5); spw(F0, sty(x->t)); spw(F0, d); spw(F0, VOP(x->a)); spw(F0, x->aux); }
        else if (x->sub == VL_INSERT) { sop(F0, 82, 6); spw(F0, sty(x->t)); spw(F0, d); spw(F0, VOP(x->b)); spw(F0, VOP(x->a)); spw(F0, x->aux); }
        else if (x->sub == VL_SHUF) {
          sop(F0, 79, 9); spw(F0, sty(x->t)); spw(F0, d); spw(F0, VOP(x->a)); spw(F0, x->b == NONE ? VOP(x->a) : VOP(x->b));
          for (u32 k = 0; k < 4; k++) spw(F0, (x->aux >> (3 * k)) & 7);
        } else if (x->sub == VL_CROSS) {
          u32 sa = sid(), sb2 = sid(), t1 = sid(), t2 = sid(), c = sid(), z = svconst(&sc_v4z, st_v4, sconst_raw(st_f32, 0, 0, 0));
          sop(F0, 79, 9); spw(F0, st_v4); spw(F0, sa); spw(F0, VOP(x->a)); spw(F0, VOP(x->a)); spw(F0, 1); spw(F0, 2); spw(F0, 0); spw(F0, 3);
          sop(F0, 79, 9); spw(F0, st_v4); spw(F0, sb2); spw(F0, VOP(x->b)); spw(F0, VOP(x->b)); spw(F0, 1); spw(F0, 2); spw(F0, 0); spw(F0, 3);
          sop(F0, 133, 5); spw(F0, st_v4); spw(F0, t1); spw(F0, VOP(x->a)); spw(F0, sb2);
          sop(F0, 133, 5); spw(F0, st_v4); spw(F0, t2); spw(F0, sa); spw(F0, VOP(x->b));
          sop(F0, 131, 5); spw(F0, st_v4); spw(F0, c); spw(F0, t1); spw(F0, t2);
          sop(SB_DEC, 71, 3); spw(SB_DEC, t1); spw(SB_DEC, 42);
          sop(SB_DEC, 71, 3); spw(SB_DEC, t2); spw(SB_DEC, 42);
          sop(SB_DEC, 71, 3); spw(SB_DEC, c); spw(SB_DEC, 42);
          sop(F0, 79, 9); spw(F0, st_v4); spw(F0, d); spw(F0, c); spw(F0, z); spw(F0, 1); spw(F0, 2); spw(F0, 0); spw(F0, 4);
        } else {
          u32 n = x->sub == VL_DOT4 ? 4 : 3, ea[4], eb[4], acc = sid(), dot = x->sub == VL_DOT3 || x->sub == VL_DOT4 ? d : sid();
          u32 bv = x->sub == VL_DOT3 || x->sub == VL_DOT4 ? VOP(x->b) : VOP(x->a);
          for (u32 k = 0; k < n; k++) {
            ea[k] = sid(); eb[k] = sid();
            sop(F0, 81, 5); spw(F0, st_f32); spw(F0, ea[k]); spw(F0, VOP(x->a)); spw(F0, k);
            sop(F0, 81, 5); spw(F0, st_f32); spw(F0, eb[k]); spw(F0, bv); spw(F0, k);
          }
          sop(F0, 133, 5); spw(F0, st_f32); spw(F0, acc); spw(F0, ea[0]); spw(F0, eb[0]);
          sop(SB_DEC, 71, 3); spw(SB_DEC, acc); spw(SB_DEC, 42);
          for (u32 k = 1; k < n; k++) {
            u32 nx = k + 1 == n ? dot : sid();
            sop(F0, 12, 8); spw(F0, st_f32); spw(F0, nx); spw(F0, st_glsl); spw(F0, 50); spw(F0, ea[k]); spw(F0, eb[k]); spw(F0, acc);
            acc = nx;
          }
          if (x->sub == VL_LEN3 || x->sub == VL_NORM3) {
            u32 l = x->sub == VL_LEN3 ? d : sid();
            sop(F0, 12, 6); spw(F0, st_f32); spw(F0, l); spw(F0, st_glsl); spw(F0, 31); spw(F0, dot);
            if (x->sub == VL_NORM3) {
              u32 lv = sid(), q = sid(), cnd = sid(), sl = sid(), z = svconst(&sc_v4z, st_v4, sconst_raw(st_f32, 0, 0, 0)), zf = sconst_raw(st_f32, 0, 0, 0);
              sop(F0, 80, 7); spw(F0, st_v4); spw(F0, lv); spw(F0, l); spw(F0, l); spw(F0, l); spw(F0, l);
              sop(F0, 136, 5); spw(F0, st_v4); spw(F0, q); spw(F0, VOP(x->a)); spw(F0, lv);
              sop(SB_DEC, 71, 3); spw(SB_DEC, q); spw(SB_DEC, 42);
              sop(F0, 186, 5); spw(F0, st_bool); spw(F0, cnd); spw(F0, l); spw(F0, zf);
              sop(F0, 169, 6); spw(F0, st_v4); spw(F0, sl); spw(F0, cnd); spw(F0, q); spw(F0, z);
              sop(F0, 79, 9); spw(F0, st_v4); spw(F0, d); spw(F0, sl); spw(F0, z); spw(F0, 0); spw(F0, 1); spw(F0, 2); spw(F0, 4);
            }
          }
        }
        break;
      case O_LOAD:
      case O_STORE: {
        u32 pid = sid();
        if (is16st(x)) {
          u32 vt = x->t == TI ? st_u16 : x->t == TV4 ? st_v4h : st_f16, h = sid();
          sop(F0, 120, 4); spw(F0, x->t == TI ? st_pu16 : x->t == TV4 ? st_pv4h : st_pf16); spw(F0, pid); spw(F0, VOP(x->a));
          if (x->op == O_LOAD) {
            sop(F0, 61, 6); spw(F0, vt); spw(F0, h); spw(F0, pid); spw(F0, 2); spw(F0, 2);
            sop(F0, 115, 4); spw(F0, sty(x->t)); spw(F0, d); spw(F0, h);
          } else {
            sop(F0, x->t == TI ? 113 : 115, 4); spw(F0, vt); spw(F0, h); spw(F0, VOP(x->b));
            if (x->t != TI) { sop(SB_DEC, 71, 4); spw(SB_DEC, h); spw(SB_DEC, 39); spw(SB_DEC, 0); }
            sop(F0, 62, 5); spw(F0, pid); spw(F0, h); spw(F0, 2); spw(F0, 2);
          }
          break;
        }
        if (x->op == O_LOAD && (x->nx == 1 || x->nx == 2)) {
          u32 ab = sid(), lo = sid(), sh = sid(), t32 = sid(), t64 = sid(), sv = sid();
          sop(F0, 199, 5); spw(F0, st_u64); spw(F0, ab); spw(F0, VOP(x->a)); spw(F0, sconst(TI, ~3ull));
          sop(F0, 199, 5); spw(F0, st_u64); spw(F0, lo); spw(F0, VOP(x->a)); spw(F0, sconst(TI, 3));
          sop(F0, 196, 5); spw(F0, st_u64); spw(F0, sh); spw(F0, lo); spw(F0, sconst(TI, 3));
          sop(F0, 120, 4); spw(F0, st_psb32); spw(F0, pid); spw(F0, ab);
          sop(F0, 61, 6); spw(F0, st_u32); spw(F0, t32); spw(F0, pid); spw(F0, 2); spw(F0, 4);
          sop(F0, 113, 4); spw(F0, st_u64); spw(F0, t64); spw(F0, t32);
          sop(F0, 194, 5); spw(F0, st_u64); spw(F0, sv); spw(F0, t64); spw(F0, sh);
          sop(F0, 199, 5); spw(F0, st_u64); spw(F0, d); spw(F0, sv); spw(F0, sconst(TI, x->nx == 1 ? 0xff : 0xffff));
          break;
        }
        if (x->nx == 3) {
          u32 pt = sptr(st_psb, 5349, TF32), e3[3];
          for (u32 k = 0; k < 3; k++) {
            u32 ad = VOP(x->a), pk = k ? sid() : pid;
            if (k) { ad = sid(); sop(F0, 128, 5); spw(F0, st_u64); spw(F0, ad); spw(F0, VOP(x->a)); spw(F0, sconst(TI, 4 * k)); }
            sop(F0, 120, 4); spw(F0, pt); spw(F0, pk); spw(F0, ad);
            e3[k] = sid();
            if (x->op == O_LOAD) { sop(F0, 61, 6); spw(F0, st_f32); spw(F0, e3[k]); spw(F0, pk); spw(F0, 2); spw(F0, 4); }
            else {
              sop(F0, 81, 5); spw(F0, st_f32); spw(F0, e3[k]); spw(F0, VOP(x->b)); spw(F0, k);
              sop(F0, 62, 5); spw(F0, pk); spw(F0, e3[k]); spw(F0, 2); spw(F0, 4);
            }
          }
          if (x->op == O_LOAD) { sop(F0, 80, 7); spw(F0, st_v4); spw(F0, d); spw(F0, e3[0]); spw(F0, e3[1]); spw(F0, e3[2]); spw(F0, sconst_raw(st_f32, 0, 0, 0)); }
          break;
        }
        if (x->nx == 4) {
          u32 t32 = sid();
          sop(F0, 120, 4); spw(F0, st_psb32); spw(F0, pid); spw(F0, VOP(x->a));
          if (x->op == O_LOAD) {
            sop(F0, 61, 6); spw(F0, st_u32); spw(F0, t32); spw(F0, pid); spw(F0, 2); spw(F0, 4);
            sop(F0, 113, 4); spw(F0, st_u64); spw(F0, d); spw(F0, t32);
          } else {
            sop(F0, 113, 4); spw(F0, st_u32); spw(F0, t32); spw(F0, VOP(x->b));
            sop(F0, 62, 5); spw(F0, pid); spw(F0, t32); spw(F0, 2); spw(F0, 4);
          }
          break;
        }
        sop(F0, 120, 4); spw(F0, sptr(st_psb, 5349, x->t)); spw(F0, pid); spw(F0, VOP(x->a));
        u32 al = x->t == TF32 || x->t == TI32 || (is128(x->t) && (x->fl & F_UNAL)) ? 4 : is128(x->t) ? 16 : 8;
        if (x->op == O_LOAD) { sop(F0, 61, 6); spw(F0, sty(x->t)); spw(F0, d); spw(F0, pid); spw(F0, 2); spw(F0, al); }
        else { sop(F0, 62, 5); spw(F0, pid); spw(F0, VOP(x->b)); spw(F0, 2); spw(F0, al); }
        break;
      }
      case O_PTRADD:
        sop(F0, 128, 5); spw(F0, st_u64); spw(F0, d); spw(F0, VOP(x->a)); spw(F0, VOP(x->b));
        break;
      case O_SPEC:
        sop(F0, 83, 4); spw(F0, sty(x->t)); spw(F0, d); spw(F0, st_spec[x->aux]);
        break;
      case O_GID: {
        u32 v3 = sid(), c = sid();
        sop(F0, 61, 4); spw(F0, st_v3); spw(F0, v3); spw(F0, x->sub == 1 ? st_lid : x->sub == 2 ? st_wid : st_gid);
        if (x->t == TI32) { sop(F0, 81, 5); spw(F0, st_u32); spw(F0, d); spw(F0, v3); spw(F0, x->aux); break; }
        sop(F0, 81, 5); spw(F0, st_u32); spw(F0, c); spw(F0, v3); spw(F0, x->aux);
        sop(F0, 113, 4); spw(F0, st_u64); spw(F0, d); spw(F0, c);
        break;
      }
      case O_BR:
        if (lmerge[b] != NONE) { sop(F0, 246, 4); spw(F0, lbl[lmerge[b]]); spw(F0, lbl[lcont[b]]); spw(F0, 0); }
        sop(F0, 249, 2); spw(F0, lbl[edges[x->aux].blk]);
        break;
      case O_BRC:
        if (lmerge[b] != NONE) { sop(F0, 246, 4); spw(F0, lbl[lmerge[b]]); spw(F0, lbl[lcont[b]]); spw(F0, 0); }
        else if (smerge[b] != NONE) { sop(F0, 247, 3); spw(F0, lbl[smerge[b]]); spw(F0, 0); }
        sop(F0, 250, 4); spw(F0, VOP(x->a)); spw(F0, lbl[edges[x->aux].blk]); spw(F0, lbl[edges[x->aux2].blk]);
        break;
      case O_RET:
        if (x->a != NONE) { sop(F0, 254, 2); spw(F0, VOP(x->a)); }
        else sop(F0, 253, 1);
        break;
      case O_CALL: {
        u32 fid = gfn_ref(&w->fcalls[x->aux], gi);
        if (!d) d = sid();
        sop(F0, 57, 4 + x->nx); spw(F0, x->t == TV ? st_void : sty(x->t)); spw(F0, d); spw(F0, fid);
        for (u32 j = 0; j < x->nx; j++) spw(F0, VOP(xargs[x->xa + j]));
        break;
      }
      default: break;
      }
    }
  }
  for (u32 u = 0; u < nunr; u++) { sop(F0, 248, 2); spw(F0, lbl[nb + u]); sop(F0, 255, 1); }
  sop(F0, 56, 1);
#undef VOP
#undef F0
  if (helper) { gfns[gi].noinl = w->noinl; return 1; }
  g.kmeta[g.nkern] = (u64)w->wg[0] | (u64)w->wg[1] << 11 | (u64)w->wg[2] << 22 | (u64)w->lds_bytes << 33 | (u64)w->has_bar << 49;
  FnRec *K = &g.kfns[g.nkern++];
  memset(K, 0, sizeof *K);
  K->ns = w->fname_s;
  K->nn = w->fname_n;
  K->nh = fn_hash(src + K->ns, K->nn);
  K->np = w->np;
  K->ret = TV;
  K->kernel = 1;
  K->eff_decl = w->eff_decl;
  K->eff_s = w->eff_s;
  K->eff_e = w->eff_e;
  for (u32 i = 0; i < w->np; i++) K->sig |= (u64)w->pt[i] << (4 * i);
  return 1;
}
static u32 spv_module_words(u32 *dst) {
  if (dst) { dst[0] = 0x07230203; dst[1] = 0x00010500; dst[2] = 0; dst[3] = spv_next; dst[4] = 0; }
  u32 n = 5;
  for (int i = 0; i < NSB; i++) {
    if (dst) memcpy(dst + n, sb[i].w, 4ull * sb[i].n);
    n += sb[i].n;
  }
  return n;
}

static void compile_item(Item *it) {
  if (g.cache_on) {
    u64 t0 = __rdtsc();
    w->key = hash_text(src + it->s, it->e - it->s, g.env);
    const CHdr *h = cache_find(w->key, it->e - it->s);
    if (h) fn_from_cache(it, h);
    w->ph[PH_LEX] += __rdtsc() - t0;
    if (h) return;
  }
  if (it->inl) {
    const Tmpl *T = &g.tmpls[it->t];
    u64 t1 = __rdtsc();
    w->tmp.p = w->tmp0;
    w->gen++;
    w->item_s = it->s;
    w->item_e = it->e;
    fn_arrays(2 * T->nins + 64);
    w->fname_s = T->ns;
    w->fname_n = T->nn;
    w->np = T->np;
    w->ret = T->ret;
    w->eff = T->eff;
    w->eff_decl = T->eff_decl;
    w->eff_s = T->eff_s;
    w->eff_e = T->eff_e;
    w->nreq = T->nreq;
    w->nens = T->nens;
    for (u32 j = 0; j < T->np; j++) { w->pt[j] = T->pt[j]; w->pids[j] = val_new(T->pt[j], 0, 0, NONE); }
    expand(T, w->pids, 0, 1);
    w->ph[PH_PARSE] += __rdtsc() - t1;
  } else parse_item(it->s, it->e);
  u64 t2 = __rdtsc();
  if (UNLIKELY(w->has_hint)) unroll_pass();
  prep();
  analyze();
  u64 t3 = __rdtsc();
  emit_fn();
  finish_fn();
  u64 t4 = __rdtsc();
  w->ph[PH_ANALYZE] += t3 - t2;
  w->ph[PH_CODEGEN] += t4 - t3;
  w->st_ins += w->nins;
  w->st_fns++;
}

static void run_chunk(Chunk *C) {
  w->ch = C;
  u8 *p = (u8 *)(((u64)w->code.p + 63) & ~63ull);
  w->code.p = p;
  C->code = p;
  u32 nf = 0;
  for (u32 i = C->i0; i < C->i1; i++) nf += g.items[i].kind == 0 || g.items[i].cpu;
  C->fns = ra(&w->meta, sizeof(FnRec) * (u64)(nf + 1), 8);
  C->crefs = (CallRef *)(((u64)w->crg.p + 7) & ~7ull);
  w->crg.p = (u8 *)C->crefs;
  C->srefs = (StrRef *)(((u64)w->srg.p + 7) & ~7ull);
  w->srg.p = (u8 *)C->srefs;
  for (u32 i = C->i0; i < C->i1; i++)
    if (g.items[i].kind == 0) compile_item(&g.items[i]);
    else if (g.items[i].cpu) {
      w->kernel = 3;
      compile_item(&g.items[i]);
      w->kernel = 0;
      C->fns[C->nfns - 1].kernel = 2;
    }
  u32 len = (u32)(w->code.p - C->code), pl = (len + 63) & ~63u;
  u8 *q = ra(&w->code, pl - len, 1);
  memset(q, 0xCC, pl - len);
  C->len = pl;
}

static W wk[MAXT];
static void data_help(void);
static void scan_help(void);
static void spawn_child(u32 c);
static void w_fresh(void) {
  u8 iw = w->is_worker;
  u32 gen = w->gen;
  memset((u8 *)w + __builtin_offsetof(W, toks), 0, __builtin_offsetof(W, ph) - __builtin_offsetof(W, toks));
  w->is_worker = iw;
  w->gen = gen;
  w->tmp.p = w->tmp0;
  cp = 0;
}
static __attribute__((noinline)) void work_loop(void) {
  if (__builtin_setjmp(w->jb)) w_fresh();
  for (;;) {
    u32 i = __atomic_fetch_add(&g.next_chunk, 1, __ATOMIC_RELAXED);
    if (i >= g.nchunks) break;
    u32 c = g.corder[i], em = __atomic_load_n(&g.err_min1, __ATOMIC_RELAXED);
    if (em && c + 1 > em) continue;
    run_chunk(&g.chunks[c]);
  }
}
static void worker_main(void *arg) {
  w = arg;
  cp = 0;
  u32 t = (u32)(w - wk), seen = 0;
  spawn_child(2 * t);
  spawn_child(2 * t + 1);
  for (;;) {
    u32 s;
    while ((s = __atomic_load_n(&g.seq, __ATOMIC_ACQUIRE)) == seen) sc(SYS_futex, (long)&g.seq, 128, s, 0, 0, 0);
    seen = s;
    u32 job = __atomic_load_n(&g.job, __ATOMIC_ACQUIRE);
    if (job == JOB_COMPILE) { work_loop(); return; }
    if (job == JOB_DATA) data_help();
    else scan_help();
  }
}
static void spawn_fail(u32 c) {
  if (c >= g.nthreads) return;
  __atomic_store_n(&wk[c].ctid, 0, __ATOMIC_RELEASE);
  sc(SYS_futex, (long)&wk[c].ctid, 1, 0x7fffffff, 0, 0, 0);
  spawn_fail(2 * c);
  spawn_fail(2 * c + 1);
}
static void spawn_child(u32 c) {
  if (c >= g.nthreads) return;
  if (thr_spawn(g.stk + ((u64)(c + 1) << 18), worker_main, &wk[c], &wk[c].ctid) < 0) spawn_fail(c);
}
static void publish(u32 job) {
  __atomic_store_n(&g.job, job, __ATOMIC_RELEASE);
  __atomic_store_n(&g.seq, g.seq + 1, __ATOMIC_RELEASE);
  sc(SYS_futex, (long)&g.seq, 129, 0x7fffffff, 0, 0, 0);
}
static void join_report(void) {
  for (u32 t = 1; t < g.nthreads; t++) {
    int v;
    while ((v = __atomic_load_n(&g.ws[t].ctid, __ATOMIC_ACQUIRE)) != 0) sc(SYS_futex, (long)&g.ws[t].ctid, 0, v, 0, 0, 0);
  }
  for (u32 i = 0; i < g.nchunks; i++)
    if (g.chunks[i].errlen) { wr(2, g.chunks[i].em, g.chunks[i].errlen); sc(SYS_exit_group, 1, 0, 0, 0, 0, 0); }
}

static void scan_add(Item *it, u32 *n, u32 q) {
  if (src[q] == 'f' && src[q + 1] == 'n' && src[q + 2] == ' ') it[(*n)++] = (Item){q, 0, 0, 0, 0, 0, 0};
  else if (src[q] == 's' && src[q + 1] == 'o' && src[q + 2] == 'a' && src[q + 3] == ' ') it[(*n)++] = (Item){q, 0, 0, 1, 0, 0, 0};
  else if (!memcmp(src + q, "import ", 7)) it[(*n)++] = (Item){q, 0, 0, 2, 0, 0, 0};
  else if (!memcmp(src + q, "kernel fn ", 10)) it[(*n)++] = (Item){q, 0, 0, 3, 0, 0, 0};
  else if (!memcmp(src + q, "const ", 6)) it[(*n)++] = (Item){q, 0, 0, 4, 0, 0, 0};
  else if (!memcmp(src + q, "data ", 5)) it[(*n)++] = (Item){q, 0, 0, 5, 0, 0, 0};
}
static u32 scan_block(u32 lo, u32 hi, Item *it, u32 *lines_out) {
  u32 L = g.srclen, n = 0, lines = 0;
  const __m256i nlv = _mm256_set1_epi8('\n'), fv = _mm256_set1_epi8('f'), sv = _mm256_set1_epi8('s'), iv = _mm256_set1_epi8('i'), kv = _mm256_set1_epi8('k'), cv = _mm256_set1_epi8('c'), dv = _mm256_set1_epi8('d');
  if (!lo && L) scan_add(it, &n, 0);
  for (u32 i = lo; i < hi; i += 32) {
    __m256i v = _mm256_loadu_si256((const __m256i *)(src + i)), v1 = _mm256_loadu_si256((const __m256i *)(src + i + 1));
    u32 nl = (u32)_mm256_movemask_epi8(_mm256_cmpeq_epi8(v, nlv));
    if (L - i < 32) nl &= (1u << (L - i)) - 1;
    lines += (u32)__builtin_popcount(nl);
    u32 c = nl & (u32)_mm256_movemask_epi8(_mm256_or_si256(_mm256_or_si256(_mm256_or_si256(_mm256_cmpeq_epi8(v1, fv), _mm256_cmpeq_epi8(v1, sv)), _mm256_or_si256(_mm256_cmpeq_epi8(v1, iv), _mm256_cmpeq_epi8(v1, kv))), _mm256_or_si256(_mm256_cmpeq_epi8(v1, cv), _mm256_cmpeq_epi8(v1, dv))));
    for (; c; c &= c - 1) scan_add(it, &n, i + (u32)__builtin_ctz(c) + 1);
  }
  *lines_out = lines;
  return n;
}
static void scan_finish(Item *it, u32 n, u32 lines) {
  u32 L = g.srclen;
  u32 first = n ? it[0].s : L;
  for (u32 i = 0; i < first; i++)
    if (src[i] > 0x20) {
      const char *h = (src[i] == '#' || src[i] == ';' || (i + 1 < L && src[i] == '/' && src[i + 1] == '/'))
        ? "Rig has no comment syntax (remove comments)"
        : "top-level items (fn, kernel fn, soa, const, data, import) must start at column 0 with no leading spaces";
      fail_ex("syntax", i, i, "fn|soa at line start", 0, h);
    }
  const __m256i nlv = _mm256_set1_epi8('\n'), atv = _mm256_set1_epi8('@');
  for (u32 i = 0; i < n; i++) {
    it[i].e = i + 1 < n ? it[i + 1].s : L;
    if (it[i].kind) continue;
    for (u32 q = it[i].s; q < it[i].e; q += 32) {
      __m256i v = _mm256_loadu_si256((const __m256i *)(src + q));
      u32 nl = (u32)_mm256_movemask_epi8(_mm256_cmpeq_epi8(v, nlv)), at = (u32)_mm256_movemask_epi8(_mm256_cmpeq_epi8(v, atv));
      if (nl) at &= (nl & (0u - nl)) - 1;
      for (; at; at &= at - 1) {
        const u8 *p = (const u8 *)src + q + (u32)__builtin_ctz(at);
        if (!memcmp(p, "@inline", 7) && (p[7] <= 0x20 || p[7] == '(')) { it[i].inl = 1; break; }
      }
      if (nl | it[i].inl) break;
    }
  }
  g.nitems = n;
  g.lines = lines;
}
#define SCAN_B 65536u
#define SCAN_SB (SCAN_B / 4 + 2)
static void scan_help(void) {
  for (;;) {
    u64 v = __atomic_load_n(&g.sc_next, __ATOMIC_ACQUIRE);
    u32 k = (u32)v;
    if (k >= __atomic_load_n(&g.sc_n, __ATOMIC_ACQUIRE)) return;
    if (!__atomic_compare_exchange_n(&g.sc_next, &v, v + 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) continue;
    u32 lo = k * SCAN_B, hi = g.srclen - lo > SCAN_B ? lo + SCAN_B : g.srclen, ln;
    g.scnt[k] = scan_block(lo, hi, g.items + (u64)k * SCAN_SB, &ln);
    g.slines[k] = ln;
    __atomic_add_fetch(&g.sc_done, 1, __ATOMIC_RELEASE);
  }
}
static void scan_any(void) {
  u32 L = g.srclen;
  if (g.nthreads <= 1 || L < 4 * SCAN_B) {
    g.items = (Item *)map_anon(((u64)L / 4 + 8) * sizeof(Item));
    u32 lines, n = scan_block(0, L, g.items, &lines);
    scan_finish(g.items, n, lines);
    return;
  }
  u32 nb = (L + SCAN_B - 1) / SCAN_B;
  __atomic_store_n(&g.sc_next, ((u64)(g.sc_gen + 1) << 32) | 0xFFFFFFFFu, __ATOMIC_SEQ_CST);
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  g.items = (Item *)map_anon(((u64)nb * SCAN_SB + 8) * sizeof(Item));
  g.scnt = ra(&w->meta, 4ull * nb, 4);
  g.slines = ra(&w->meta, 4ull * nb, 4);
  __atomic_store_n(&g.sc_n, nb, __ATOMIC_RELEASE);
  g.sc_done = 0;
  g.sc_gen++;
  __atomic_store_n(&g.sc_next, (u64)g.sc_gen << 32, __ATOMIC_RELEASE);
  publish(JOB_SCAN);
  scan_help();
  while (__atomic_load_n(&g.sc_done, __ATOMIC_ACQUIRE) < nb) _mm_pause();
  u32 n = 0, lines = 0;
  for (u32 k = 0; k < nb; k++) {
    const Item *s = g.items + (u64)k * SCAN_SB;
    for (u32 j = 0; j < g.scnt[k]; j++) g.items[n++] = s[j];
    lines += g.slines[k];
  }
  scan_finish(g.items, n, lines);
}

static u64 now_ns(void) {
  u64 ts[2];
  sc(SYS_clock_gettime, 1, (long)ts, 0, 0, 0, 0);
  return ts[0] * 1000000000ull + ts[1];
}
static int streq(const char *a, const char *b) {
  while (*a && *a == *b) { a++; b++; }
  return *a == *b;
}
static u8 *map_anon_thp(u64 n, int thp) {
  long p = sc(SYS_mmap, 0, (long)n, 3, 0x4022, -1, 0);
  if (p < 0 && p > -4096) die("mmap_failed", "");
  if (!thp) sc(SYS_madvise, p, (long)n, 15, 0, 0, 0);
  return (u8 *)p;
}
static u8 *map_anon(u64 n) { return map_anon_thp(n, 0); }
static void w_init(W *x, u8 *base) {
  x->tmp = (Rg){base, base + (512ull << 20)};
  x->tmp0 = base;
  x->code = (Rg){base + (512ull << 20), base + (768ull << 20)};
  x->meta = (Rg){base + (768ull << 20), base + (832ull << 20)};
  x->crg = (Rg){base + (832ull << 20), base + (928ull << 20)};
  x->srg = (Rg){base + (928ull << 20), base + (960ull << 20)};
  x->hrg = (Rg){base + (960ull << 20), base + (1024ull << 20)};
  x->hpop = x->hrg.p;
}
static void start_workers(u32 nt) {
  u8 *ab = map_anon((u64)(nt - 1) << 30);
  g.stk = map_anon((u64)nt << 18);
  g.ws = wk;
  for (u32 t = 1; t < nt; t++) {
    w_init(&wk[t], ab + ((u64)(t - 1) << 30));
    wk[t].is_worker = 1;
    wk[t].ctid = 1;
  }
  g.nthreads = nt;
  spawn_child(1);
}
static u32 nt_max(u32 threads) {
  if (threads) return threads > MAXT ? MAXT : threads;
  u8 aff[128];
  long an = sc(SYS_sched_getaffinity, 0, 128, (long)aff, 0, 0, 0);
  u32 n = 0;
  for (long i = 0; i < an; i++) n += (u32)__builtin_popcount(aff[i]);
  long fd = sc(SYS_open, (long)"/sys/devices/system/cpu/smt/active", 0, 0, 0, 0, 0);
  if (fd >= 0) {
    char c = 0;
    sc(SYS_read, fd, (long)&c, 1, 0, 0, 0);
    sc(SYS_close, fd, 0, 0, 0, 0, 0);
    if (c == '1') n = (n + 1) / 2;
  }
  if (!n) n = 1;
  return n > MAXT ? MAXT : n;
}

static void read_src(const char *path) {
  long fd = sc(SYS_open, (long)path, 0, 0, 0, 0, 0);
  if (fd < 0) die("open_failed", path);
  u64 st[18];
  if (sc(SYS_fstat, fd, (long)st, 0, 0, 0, 0) < 0) die("read_failed", path);
  u64 len = st[6];
  if (len >= 0xFFF00000ull) die("too_big", path);
  u64 total = (len + 4096 + 4095) & ~4095ull;
  u8 *b = map_anon(total);
  if (len) {
    long r = sc(SYS_mmap, (long)b, (long)len, 1, 0x8012, fd, 0);
    if (r < 0 && r > -4096) die("read_failed", path);
  }
  sc(SYS_close, fd, 0, 0, 0, 0, 0);
  g.srcp = b;
  g.srclen = (u32)len;
}

typedef struct { void *base; u64 len; } Iov;
static void write_out(const char *path, Iov *iov, u32 n) {
  sc(SYS_unlink, (long)path, 0, 0, 0, 0, 0);
  long fd = sc(SYS_open, (long)path, 0x241, 0755, 0, 0, 0);
  if (fd < 0) die("open_failed", path);
  u32 i = 0;
  while (i < n) {
    u32 k = n - i > 1024 ? 1024 : n - i;
    long r = sc(SYS_writev, fd, (long)(iov + i), k, 0, 0, 0);
    if (r <= 0) die("write_failed", path);
    u64 left = (u64)r;
    while (left && i < n) {
      if (left >= iov[i].len) { left -= iov[i].len; i++; }
      else { iov[i].base = (u8 *)iov[i].base + left; iov[i].len -= left; left = 0; }
    }
    while (i < n && !iov[i].len) i++;
  }
  sc(SYS_fchmod, fd, 0755, 0, 0, 0, 0);
  sc(SYS_close, fd, 0, 0, 0, 0, 0);
}

static void map_eff(Bw *b, const FnRec *F) {
  bs(b, ",\"effects\":[");
  for (u32 j = 0, c = 0; decl_names[j]; j++)
    if (F->eff_decl & (1u << j)) { bs(b, c++ ? ",\"" : "\""); bs(b, decl_names[j]); bs(b, "\""); }
  bs(b, "],\"does\":[");
  for (u32 j = 0, c = 0; does_names[j]; j++)
    if ((F->eff | (F->eff_local & E_CALL)) & (1u << j)) { bs(b, c++ ? ",\"" : "\""); bs(b, does_names[j]); bs(b, "\""); }
  bs(b, "],\"require\":");
  bu(b, F->nreq);
  bs(b, ",\"ensure\":");
  bu(b, F->nens);
  bs(b, "}");
}
static void map_dontinline(Bw *b, u32 k, u32 *par, u32 *q) {
  bs(b, ",\"dontinline\":[");
  for (u32 f = 0; f < ngfn; f++) par[f] = NONE;
  u32 qh = 0, qt = 0, nout = 0;
  for (u32 i = 0; i < ngc; i++)
    if (gcalls[i].from == NONE && gcalls[i].kk == k && par[gcalls[i].to] == NONE) { par[gcalls[i].to] = NONE - 1; q[qt++] = gcalls[i].to; }
  while (qh < qt) {
    u32 f = q[qh++];
    if (gfns[f].noinl) {
      bs(b, nout++ ? ",{\"fn\":" : "{\"fn\":");
      u32 nn, s = item_name(gfns[f].item, &nn);
      bj(b, src + s, nn);
      bs(b, ",\"path\":[");
      u32 d = 0;
      for (u32 x = f; x < NONE - 1; x = par[x]) q[ngfn + d++] = x;
      bj(b, src + g.kfns[k].ns, g.kfns[k].nn);
      while (d) { s = item_name(gfns[q[ngfn + --d]].item, &nn); bs(b, ","); bj(b, src + s, nn); }
      bs(b, "]}");
    }
    for (u32 i = 0; i < ngc; i++)
      if (gcalls[i].from == f && par[gcalls[i].to] == NONE) { par[gcalls[i].to] = f; q[qt++] = gcalls[i].to; }
  }
  bs(b, "]");
}
static void print_map(void) {
  u64 cap = 4096 + (u64)g.nkern * 600;
  u64 nni = 0, ln = 0;
  for (u32 f = 0; f < ngfn; f++) { u32 nn; item_name(gfns[f].item, &nn); nni += gfns[f].noinl; if (nn > ln) ln = nn; }
  for (u32 i = 0; i < g.nkern; i++) if (g.kfns[i].nn > ln) ln = g.kfns[i].nn;
  cap += (u64)g.nkern * (16 + nni * ((ngfn + 1) * (ln + 3) + ln + 24));
  u32 *par = ngfn ? ra(&w->tmp, 4ull * ngfn, 4) : 0, *q = ngfn ? ra(&w->tmp, 8ull * ngfn, 4) : 0;
  for (u32 c = 0; c < g.nchunks; c++) cap += (u64)g.chunks[c].nfns * 600;
  cap += (u64)g.nsoas * 2400;
  char *buf = (char *)map_anon(cap);
  Bw b = {buf, buf + cap};
  bs(&b, "{\"fns\":[");
  int first = 1;
  for (u32 c = 0; c < g.nchunks; c++)
    for (u32 i = 0; i < g.chunks[c].nfns; i++) {
      FnRec *F = &g.chunks[c].fns[i];
      bs(&b, first ? "{\"name\":" : ",{\"name\":");
      first = 0;
      bj(&b, src + F->ns, F->nn);
      bs(&b, ",\"params\":[");
      for (u32 j = 0; j < F->np; j++) { bs(&b, j ? ",\"" : "\""); bs(&b, tname[(F->sig >> (4 * j)) & 15]); bs(&b, "\""); }
      bs(&b, "],\"ret\":\"");
      bs(&b, tname[F->ret]);
      bs(&b, "\",\"addr\":");
      bu(&b, BASE_VADDR + g.chunks[c].base + F->off);
      bs(&b, ",\"size\":");
      bu(&b, F->size);
      map_eff(&b, F);
    }
  for (u32 i = 0; i < g.nkern; i++) {
    FnRec *F = &g.kfns[i];
    bs(&b, first ? "{\"name\":" : ",{\"name\":");
    first = 0;
    bj(&b, src + F->ns, F->nn);
    bs(&b, ",\"params\":[");
    for (u32 j = 0; j < F->np; j++) { bs(&b, j ? ",\"" : "\""); bs(&b, tname[(F->sig >> (4 * j)) & 15]); bs(&b, "\""); }
    bs(&b, "],\"ret\":\"void\",\"kernel\":true,\"addr\":0,\"size\":0");
    map_dontinline(&b, i, par, q);
    map_eff(&b, F);
  }
  bs(&b, "],\"soa\":[");
  for (u32 i = 0; i < g.nsoas; i++) {
    Soa *S = &g.soas[i];
    bs(&b, i ? ",{\"name\":" : "{\"name\":");
    bj(&b, src + S->ns, S->nn);
    bs(&b, ",\"cap\":");
    bu(&b, S->cap);
    bs(&b, ",\"size\":");
    bu(&b, S->size);
    bs(&b, ",\"fields\":[");
    for (u32 j = 0; j < S->nf; j++) {
      bs(&b, j ? ",{\"name\":" : "{\"name\":");
      bj(&b, src + S->fs[j], S->fn[j]);
      bs(&b, ",\"type\":\"");
      bs(&b, tname[S->ft[j]]);
      bs(&b, "\",\"off\":");
      bu(&b, S->foff[j]);
      bs(&b, ",\"bytes\":");
      bu(&b, S->fbytes[j]);
      bs(&b, "}");
    }
    bs(&b, "]}");
  }
  bs(&b, "]}\n");
  wr(1, buf, (u64)(b.p - buf));
}

static void lits_mode(void) {
  char *buf = ra(&w->tmp, (u64)g.srclen * 3 + 64, 1);
  Bw b = {buf, buf + (u64)g.srclen * 3 + 64};
  static const char hx[] = "0123456789abcdef";
  u32 i = 0, L = g.srclen;
  while (i < L) {
    u32 s = i;
    while (i < L && src[i] != '\n') i++;
    u32 e = i++, c = e;
    while (c > s && src[c - 1] != ':') c--;
    u64 bits = 0;
    int t = c > s ? ptype(src + c, e - c) : -1, ok = 0;
    if (t == TI) ok = pint(src + s, c - 1 - s, &bits);
    else if (t == TF) ok = pfloat(src + s, c - 1 - s, 0, &bits);
    else if (t == TF32) ok = pfloat(src + s, c - 1 - s, 1, &bits);
    if (!ok) { bs(&b, "bad\n"); continue; }
    char h[18];
    for (int k = 0; k < 16; k++) h[k] = hx[(bits >> (60 - 4 * k)) & 15];
    h[16] = '\n';
    h[17] = 0;
    bs(&b, h);
  }
  wr(1, buf, (u64)(b.p - buf));
}

static FnRec *fn_lookup(FnRec **ht, u32 mask, u64 nh, const u8 *name, u32 nn) {
  u32 h = (u32)nh & mask;
  while (ht[h]) {
    if (ht[h]->nh == nh && ht[h]->nn == nn && !memcmp(src + ht[h]->ns, name, nn)) return ht[h];
    h = (h + 1) & mask;
  }
  return 0;
}

#define MAX_FILES 1024u
static u32 path_norm(char *out, const char *dir, u32 dn, const char *rel, u32 rn) {
  char tmp[8200];
  u32 n = 0;
  if (!(rn && rel[0] == '/')) { for (u32 i = 0; i < dn && n < 4096; i++) tmp[n++] = dir[i]; tmp[n++] = '/'; }
  for (u32 i = 0; i < rn && n < 8190; i++) tmp[n++] = rel[i];
  u32 o = 0, i = 0;
  while (i < n) {
    while (i < n && tmp[i] == '/') i++;
    u32 st = i;
    while (i < n && tmp[i] != '/') i++;
    u32 len = i - st;
    if (!len || (len == 1 && tmp[st] == '.')) continue;
    if (len == 2 && tmp[st] == '.' && tmp[st + 1] == '.') {
      while (o && out[o - 1] != '/') o--;
      if (o) o--;
      continue;
    }
    if (o + len + 2 > 4090) break;
    out[o++] = '/';
    memcpy(out + o, tmp + st, len);
    o += len;
  }
  if (!o) out[o++] = '/';
  out[o] = 0;
  return o;
}
static u8 *mbuf;
static u32 mtotal;
static int add_file(const char *path, u32 pn) {
  for (u32 i = 0; i < g.nfiles; i++) if (slen(g.files[i].path) == pn && !memcmp(g.files[i].path, path, pn)) return 1;
  if (g.nfiles >= MAX_FILES) die("limit_exceeded", "files");
  long fd = sc(SYS_open, (long)path, 0, 0, 0, 0, 0);
  if (fd < 0) return 0;
  u64 st[18];
  if (sc(SYS_fstat, fd, (long)st, 0, 0, 0, 0) < 0 || st[6] + mtotal >= 0xFFE00000ull) die("read_failed", path);
  u64 got = 0;
  while (got < st[6]) {
    long r = sc(SYS_read, fd, (long)(mbuf + mtotal + got), (long)(st[6] - got), 0, 0, 0);
    if (r <= 0) die("read_failed", path);
    got += (u64)r;
  }
  sc(SYS_close, fd, 0, 0, 0, 0, 0);
  char *keep_ = ra(&w->meta, pn + 1, 1);
  memcpy(keep_, path, pn + 1);
  mbuf[mtotal + st[6]] = '\n';
  g.files[g.nfiles++] = (SrcFile){keep_, mtotal, mtotal + (u32)st[6]};
  mtotal += (u32)st[6] + 1;
  g.srclen = mtotal;
  return 1;
}
static void load_multi(const char *path) {
  char cwd[4200], exe[4200], stdd[4200], full[4200];
  long cn = sc(79, (long)cwd, 4096, 0, 0, 0, 0);
  u32 cl = cn > 0 ? (u32)cn - 1 : 0;
  long en = sc(89, (long)"/proc/self/exe", (long)exe, 4096, 0, 0, 0);
  u32 el = en > 0 ? (u32)en : 0;
  while (el && exe[el - 1] != '/') el--;
  u32 sl = path_norm(stdd, exe, el, "../std", 6);
  mbuf = map_anon(1ull << 32);
  mtotal = 0;
  g.files = ra(&w->meta, sizeof(SrcFile) * MAX_FILES, 8);
  g.nfiles = 0;
  g.srcp = mbuf;
  g.srclen = 0;
  u32 fl = path_norm(full, cwd, cl, path, slen(path));
  if (!add_file(full, fl)) die("open_failed", path);
  for (u32 fi = 0; fi < g.nfiles; fi++) {
    const char *fp = g.files[fi].path;
    u32 dl = slen(fp), q = g.files[fi].start, end = g.files[fi].end;
    while (dl && fp[dl - 1] != '/') dl--;
    while (q < end) {
      if (q + 8 < end && !memcmp(mbuf + q, "import ", 7)) {
        u32 a = q + 7;
        while (a < end && (mbuf[a] == ' ' || mbuf[a] == '\t')) a++;
        if (a >= end || mbuf[a] != '"') fail("syntax", a, a, "\"path\"");
        u32 b = ++a;
        while (b < end && mbuf[b] != '"' && mbuf[b] != '\n') b++;
        if (b >= end || mbuf[b] != '"') fail("syntax", a, b, "closing \"");
        u32 nl = b - a >= 4 && !memcmp(mbuf + a, "std/", 4) ? path_norm(full, stdd, sl, (const char *)mbuf + a + 4, b - a - 4)
                                                             : path_norm(full, fp, dl, (const char *)mbuf + a, b - a);
        if (!add_file(full, nl)) fail("import_not_found", a, b, "existing .rig file (std/... or relative path)");
        for (u32 c = b + 1; c < end && mbuf[c] != '\n'; c++)
          if (mbuf[c] > 0x20) fail("syntax", c, c, "end of line after import");
      }
      while (q < end && mbuf[q] != '\n') q++;
      q++;
    }
  }
}

typedef struct { const char *name; u32 type; u64 config; } PEv;
#define HWC(c, op, res) ((u64)(c) | ((u64)(op) << 8) | ((u64)(res) << 16))
static const PEv pevs[] = {{"cycles", 0, 0}, {"instructions", 0, 1}, {"branches", 0, 4}, {"branch_misses", 0, 5}, {"cache_refs", 0, 2}, {"cache_misses", 0, 3},
                           {"l1d_read_access", 3, HWC(0, 0, 0)}, {"l1d_read_miss", 3, HWC(0, 0, 1)}, {"llc_read_miss", 3, HWC(2, 0, 1)},
                           {"task_clock_ns", 1, 1}, {"page_faults", 1, 2}, {"context_switches", 1, 3}, {"cpu_migrations", 1, 4}};
#define NPEV 13
enum { PE_CYC, PE_INS, PE_BR, PE_BRM, PE_CR, PE_CM, PE_L1A, PE_L1M };
static const char *errname(long e) {
  return e == 2 ? "ENOENT: event not supported by this CPU or VM" : e == 13 || e == 1 ? "EACCES: blocked by perf_event_paranoid" : e == 95 ? "EOPNOTSUPP"
       : e == 22 ? "EINVAL" : e == 38 ? "ENOSYS: perf_event_open blocked (seccomp)" : "error";
}
static void bratio(Bw *b, const char *sep, const char *name, int ok, double nu, double de) {
  bs(b, sep);
  bs(b, "\"");
  bs(b, name);
  bs(b, "\":");
  if (!ok || !(de > 0)) { bs(b, "null"); return; }
  u64 v = (u64)(nu / de * 10000.0 + 0.5);
  bu(b, v / 10000);
  bs(b, ".");
  char f[5] = {(char)('0' + v / 1000 % 10), (char)('0' + v / 100 % 10), (char)('0' + v / 10 % 10), (char)('0' + v % 10), 0};
  bs(b, f);
}
static void profile_run(const char *path, char **envp) {
  int pp[2];
  if (sc(22, (long)pp, 0, 0, 0, 0, 0) < 0) die("pipe_failed", "");
  long pid = sc(57, 0, 0, 0, 0, 0, 0);
  if (pid < 0) die("fork_failed", "");
  if (!pid) {
    char c, full[4200];
    const char *argv[2] = {path, 0};
    sc(SYS_close, pp[1], 0, 0, 0, 0, 0);
    if (sc(SYS_read, pp[0], (long)&c, 1, 0, 0, 0) != 1) sc(SYS_exit_group, 126, 0, 0, 0, 0, 0);
    u32 n = slen(path), has = 0;
    for (u32 i = 0; i < n; i++) has |= path[i] == '/';
    if (!has && n < 4000) { full[0] = '.'; full[1] = '/'; memcpy(full + 2, path, n + 1); argv[0] = full; }
    sc(59, (long)argv[0], (long)argv, (long)envp, 0, 0, 0);
    sc(SYS_exit_group, 127, 0, 0, 0, 0, 0);
  }
  sc(SYS_close, pp[0], 0, 0, 0, 0, 0);
  long fds[NPEV], errs[NPEV];
  for (u32 i = 0; i < NPEV; i++) {
    u64 a[16];
    memset(a, 0, sizeof a);
    a[0] = pevs[i].type | 128ull << 32;
    a[1] = pevs[i].config;
    a[4] = 3;
    a[5] = 1 | 1 << 1 | 1 << 12 | (pevs[i].type != 1 ? 1 << 5 | 1 << 6 : 0);
    fds[i] = sc(298, (long)a, pid, -1, -1, 8, 0);
    if ((fds[i] == -13 || fds[i] == -1) && pevs[i].type == 1 && pevs[i].config <= 2) { a[5] |= 1 << 5 | 1 << 6; fds[i] = sc(298, (long)a, pid, -1, -1, 8, 0); }
    errs[i] = fds[i] < 0 ? -fds[i] : 0;
  }
  u64 t0 = now_ns();
  if (sc(SYS_write, pp[1], (long)"x", 1, 0, 0, 0) != 1) die("pipe_failed", "");
  sc(SYS_close, pp[1], 0, 0, 0, 0, 0);
  int st = 0;
  sc(61, pid, (long)&st, 0, 0, 0, 0);
  u64 wall = now_ns() - t0;
  double v[NPEV];
  int have[NPEV], mux = 0;
  for (u32 i = 0; i < NPEV; i++) {
    u64 r[3] = {0, 0, 0};
    have[i] = fds[i] >= 0 && sc(SYS_read, fds[i], (long)r, 24, 0, 0, 0) == 24;
    v[i] = have[i] && r[2] ? (double)r[0] * ((double)r[1] / (double)r[2]) : 0;
    if (have[i] && r[2] && r[2] < r[1]) mux = 1;
    if (fds[i] >= 0) sc(SYS_close, fds[i], 0, 0, 0, 0, 0);
  }
  long paranoid = -99;
  long pf = sc(SYS_open, (long)"/proc/sys/kernel/perf_event_paranoid", 0, 0, 0, 0, 0);
  if (pf >= 0) {
    char t[32];
    long n = sc(SYS_read, pf, (long)t, 31, 0, 0, 0);
    u64 pv;
    while (n > 0 && (u8)t[n - 1] <= 0x20) n--;
    if (n > 0 && pint((const u8 *)t, (u32)n, &pv)) paranoid = (long)pv;
    sc(SYS_close, pf, 0, 0, 0, 0, 0);
  }
  char buf[4096];
  Bw b = {buf, buf + 4000};
  int exited = (st & 0x7f) == 0;
  bs(&b, "{\"exit\":");
  if (exited) bu(&b, (u64)((st >> 8) & 0xff)); else bs(&b, "-1");
  if (!exited) { bs(&b, ",\"signal\":"); bu(&b, (u64)(st & 0x7f)); }
  bs(&b, ",\"wall_ns\":");
  bu(&b, wall);
  bs(&b, ",\"counters\":{");
  for (u32 i = 0; i < NPEV; i++) {
    bs(&b, i ? ",\"" : "\"");
    bs(&b, pevs[i].name);
    bs(&b, "\":");
    if (have[i]) bu(&b, (u64)(v[i] + 0.5)); else bs(&b, "null");
  }
  bs(&b, "},\"derived\":{");
  bratio(&b, "", "ipc", have[PE_INS] && have[PE_CYC], v[PE_INS], v[PE_CYC]);
  bratio(&b, ",", "branch_miss_rate", have[PE_BRM] && have[PE_BR], v[PE_BRM], v[PE_BR]);
  bratio(&b, ",", "cache_miss_rate", have[PE_CM] && have[PE_CR], v[PE_CM], v[PE_CR]);
  bratio(&b, ",", "l1d_miss_rate", have[PE_L1M] && have[PE_L1A], v[PE_L1M], v[PE_L1A]);
  bs(&b, mux ? "},\"multiplexed\":true,\"perf_event_paranoid\":" : "},\"multiplexed\":false,\"perf_event_paranoid\":");
  if (paranoid < 0) { bs(&b, "-"); bu(&b, (u64)-paranoid); } else bu(&b, (u64)paranoid);
  bs(&b, ",\"unavailable\":{");
  for (u32 i = 0, first = 1; i < NPEV; i++)
    if (!have[i]) { bs(&b, first ? "\"" : ",\""); bs(&b, pevs[i].name); bs(&b, "\":\""); bs(&b, errname(errs[i])); bs(&b, "\""); first = 0; }
  bs(&b, "}}\n");
  wr(1, buf, (u64)(b.p - buf));
}

static u32 emit_sg_runtime(u8 *buf, u32 *out_sg_trap, u32 *out_start, int main_args, u32 *out_main_call) {
  static const char *const lits[6] = {
    "\",\"buf_size\":", ",\"smash_offset\":", ",\"wrote_u32\":\"0x",
    "{\"err\":\"segfault\",\"fault_addr\":\"0x", "\",\"rip\":\"0x", "\"}\n"
  };
  static const u32 llens[6] = {13, 16, 16, 34, 11, 3};
  u8 *p = buf;
#define B(...) do { static const u8 _b[] = {__VA_ARGS__}; memcpy(p, _b, sizeof _b); p += sizeof _b; } while (0)
#define OFF() ((u32)(p - buf))
#define PATCH8(at, tgt) do { buf[at] = (u8)(i8)((i32)(tgt) - (i32)((at) + 1)); } while (0)
#define PATCH32(at, tgt) do { u32 _d = (u32)((tgt) - ((at) + 4)); memcpy(buf + (at), &_d, 4); } while (0)
#define CALL_AT(tgt) do { B(0xE8, 0, 0, 0, 0); PATCH32(OFF() - 4, tgt); } while (0)
#define COPY_LIT(idx) do { B(0x48, 0x8D, 0x35, 0, 0, 0, 0); lit_ref[nref] = OFF() - 4; lit_id[nref++] = (idx); B(0xB9); u32 _n = llens[idx]; memcpy(p, &_n, 4); p += 4; B(0xF3, 0xA4); } while (0)
  u32 lit_ref[12], lit_id[12], nref = 0;

  u32 fmt_hex = OFF();
  B(0x48, 0x83, 0xEC, 0x20);
  B(0x4C, 0x8D, 0x44, 0x24, 0x20);
  u32 h_lp = OFF();
  B(0x89, 0xC1, 0x83, 0xE1, 0x0F, 0x83, 0xF9, 0x0A, 0x7C, 0x03, 0x83, 0xC1, 0x27, 0x83, 0xC1, 0x30);
  B(0x49, 0xFF, 0xC8, 0x41, 0x88, 0x08, 0x48, 0xC1, 0xE8, 0x04);
  B(0x75, 0x00); PATCH8(OFF() - 1, h_lp);
  B(0x48, 0x8D, 0x4C, 0x24, 0x20);
  u32 h_cp = OFF();
  B(0x41, 0x8A, 0x00, 0x88, 0x07, 0x49, 0xFF, 0xC0, 0x48, 0xFF, 0xC7, 0x49, 0x39, 0xC8);
  B(0x72, 0x00); PATCH8(OFF() - 1, h_cp);
  B(0x48, 0x83, 0xC4, 0x20, 0xC3);

  u32 fmt_dec = OFF();
  B(0x48, 0x83, 0xEC, 0x20);
  B(0x4C, 0x8D, 0x44, 0x24, 0x20);
  B(0xB9, 0x0A, 0x00, 0x00, 0x00);
  u32 d_lp = OFF();
  B(0x31, 0xD2, 0x48, 0xF7, 0xF1, 0x83, 0xC2, 0x30, 0x49, 0xFF, 0xC8, 0x41, 0x88, 0x10, 0x48, 0x85, 0xC0);
  B(0x75, 0x00); PATCH8(OFF() - 1, d_lp);
  B(0x48, 0x8D, 0x4C, 0x24, 0x20);
  u32 d_cp = OFF();
  B(0x41, 0x8A, 0x00, 0x88, 0x07, 0x49, 0xFF, 0xC0, 0x48, 0xFF, 0xC7, 0x49, 0x39, 0xC8);
  B(0x72, 0x00); PATCH8(OFF() - 1, d_cp);
  B(0x48, 0x83, 0xC4, 0x20, 0xC3);

  *out_sg_trap = OFF();
  B(0xFC, 0x49, 0x89, 0xFC, 0x49, 0x89, 0xF5, 0x49, 0x89, 0xD6, 0x49, 0x89, 0xCF, 0x31, 0xDB, 0x4B, 0x8D, 0x04, 0x3E);
  u32 s_lp = OFF();
  B(0x8B, 0x2C, 0x18, 0x81, 0xFD, 0xA5, 0xA5, 0xA5, 0xA5);
  B(0x75, 0x00); u32 s_j = OFF() - 1;
  B(0x83, 0xC3, 0x04, 0x83, 0xFB, SG_N);
  B(0x72, 0x00); PATCH8(OFF() - 1, s_lp);
  PATCH8(s_j, OFF());
  B(0x4C, 0x01, 0xFB, 0x48, 0x83, 0xE4, 0xF0, 0x48, 0x81, 0xEC, 0x00, 0x02, 0x00, 0x00);
  B(0x48, 0x89, 0xE7);
  B(0x4C, 0x89, 0xF0); CALL_AT(fmt_hex);
  COPY_LIT(0);
  B(0x4C, 0x89, 0xF8); CALL_AT(fmt_dec);
  COPY_LIT(1);
  B(0x48, 0x89, 0xD8); CALL_AT(fmt_dec);
  COPY_LIT(2);
  B(0x89, 0xE8); CALL_AT(fmt_hex);
  COPY_LIT(5);
  B(0x48, 0x89, 0xFA, 0x48, 0x29, 0xE2, 0x48, 0x89, 0xE6);
  B(0x52, 0x56, 0x41, 0x55, 0x41, 0x54, 0x48, 0x89, 0xE6);
  B(0xBA, 2, 0, 0, 0, 0xBF, 2, 0, 0, 0, 0xB8, 20, 0, 0, 0, 0x0F, 0x05);
  B(0xBF, 0x86, 0x00, 0x00, 0x00, 0xB8, 0xE7, 0x00, 0x00, 0x00, 0x0F, 0x05);

  u32 sig_rest = OFF();
  B(0xB8, 0x0F, 0x00, 0x00, 0x00, 0x0F, 0x05);

  u32 sig_hdl = OFF();
  B(0xFC, 0x4C, 0x8B, 0x66, 0x10, 0x4C, 0x8B, 0xAA, 0xA8, 0x00, 0x00, 0x00);
  B(0x48, 0x83, 0xE4, 0xF0, 0x48, 0x81, 0xEC, 0x00, 0x01, 0x00, 0x00, 0x48, 0x89, 0xE7);
  COPY_LIT(3);
  B(0x4C, 0x89, 0xE0); CALL_AT(fmt_hex);
  COPY_LIT(4);
  B(0x4C, 0x89, 0xE8); CALL_AT(fmt_hex);
  COPY_LIT(5);
  B(0x48, 0x89, 0xFA, 0x48, 0x29, 0xE2, 0x48, 0x89, 0xE6);
  B(0xBF, 0x02, 0x00, 0x00, 0x00, 0xB8, 0x01, 0x00, 0x00, 0x00, 0x0F, 0x05);
  B(0xBF, 0x8B, 0x00, 0x00, 0x00, 0xB8, 0xE7, 0x00, 0x00, 0x00, 0x0F, 0x05);

  *out_start = OFF();
  B(0x48, 0x83, 0xEC, 0x20);
  B(0xB8, 0x09, 0x00, 0x00, 0x00, 0x31, 0xFF, 0xBE, 0x00, 0x00, 0x01, 0x00, 0xBA, 0x03, 0x00, 0x00, 0x00);
  B(0x41, 0xBA, 0x22, 0x40, 0x00, 0x00, 0x49, 0xC7, 0xC0, 0xFF, 0xFF, 0xFF, 0xFF, 0x45, 0x31, 0xC9, 0x0F, 0x05);
  B(0x48, 0x85, 0xC0, 0x78, 0x22);
  B(0x48, 0x89, 0x04, 0x24, 0x48, 0xC7, 0x44, 0x24, 0x08, 0x00, 0x00, 0x00, 0x00, 0x48, 0xC7, 0x44, 0x24, 0x10, 0x00, 0x00, 0x01, 0x00);
  B(0xB8, 0x83, 0x00, 0x00, 0x00, 0x48, 0x89, 0xE7, 0x31, 0xF6, 0x0F, 0x05);
  B(0x48, 0x8D, 0x05, 0, 0, 0, 0); PATCH32(OFF() - 4, sig_hdl);
  B(0x48, 0x89, 0x04, 0x24);
  B(0xB8, 0x04, 0x00, 0x00, 0x0C, 0x48, 0x89, 0x44, 0x24, 0x08);
  B(0x48, 0x8D, 0x05, 0, 0, 0, 0); PATCH32(OFF() - 4, sig_rest);
  B(0x48, 0x89, 0x44, 0x24, 0x10, 0x31, 0xC0, 0x48, 0x89, 0x44, 0x24, 0x18);
  B(0xB8, 0x0D, 0x00, 0x00, 0x00, 0xBF, 0x0B, 0x00, 0x00, 0x00, 0x48, 0x89, 0xE6, 0x31, 0xD2, 0x41, 0xBA, 0x08, 0x00, 0x00, 0x00, 0x0F, 0x05);
  B(0x48, 0x83, 0xC4, 0x20);
  if (main_args) B(0x48, 0x8B, 0x3C, 0x24, 0x48, 0x8D, 0x74, 0x24, 0x08, 0x48, 0x8D, 0x54, 0xFE, 0x08);
  B(0xE8, 0, 0, 0, 0); *out_main_call = OFF() - 4;
  B(0x48, 0x89, 0xC7, 0xB8, 0xE7, 0x00, 0x00, 0x00, 0x0F, 0x05);

  u32 loff[6];
  for (u32 i = 0; i < 6; i++) { loff[i] = OFF(); memcpy(p, lits[i], llens[i]); p += llens[i]; }
  for (u32 i = 0; i < nref; i++) PATCH32(lit_ref[i], loff[lit_id[i]]);
#undef B
#undef OFF
#undef PATCH8
#undef PATCH32
#undef CALL_AT
#undef COPY_LIT
  return (u32)(p - buf);
}

int rigc_main(long *sp) {
  static W w0;
  w = &w0;
  cp = 0;
  u64 t_start = now_ns(), c0 = __rdtsc();
  int argc = (int)sp[0];
  char **argv = (char **)(sp + 1);
  const char *outpath = "a.out", *inpath = 0;
  int map = 0, timing = 0, lits = 0;
  u32 threads = 0, regs = 99;
  g.chunk_bytes = 32768;
  g.relax = 1;
  g.shrink = 1;
  g.contracts_on = 1;
  for (int i = 1; i < argc; i++) {
    u64 v;
    if (streq(argv[i], "-o") && i + 1 < argc) outpath = argv[++i];
    else if (streq(argv[i], "--map")) map = 1;
    else if (streq(argv[i], "--time")) timing = 1;
    else if (streq(argv[i], "--lits")) lits = 1;
    else if (streq(argv[i], "--no-relax")) g.relax = 0;
    else if (streq(argv[i], "--no-shrink")) g.shrink = 0;
    else if (streq(argv[i], "--stack-guard")) g.sguard = 1;
    else if (streq(argv[i], "--profile-json")) g.profile = 1;
    else if (streq(argv[i], "--no-contracts")) g.contracts_on = 0;
    else if (streq(argv[i], "--spirv") && i + 1 < argc) g.spirv_path = argv[++i];
    else if (streq(argv[i], "--cache") && i + 1 < argc) g.cache_path = argv[++i];
    else if ((streq(argv[i], "--threads") || streq(argv[i], "--regs") || streq(argv[i], "--chunk")) && i + 1 < argc) {
      const char *o = argv[i++];
      if (!pint((const u8 *)argv[i], slen(argv[i]), &v) || v > 0x7FFFFFFF) die("bad_arg", argv[i]);
      if (o[2] == 't') threads = (u32)v; else if (o[2] == 'r') regs = (u32)v; else g.chunk_bytes = (u32)v;
    } else if (argv[i][0] != '-' && !inpath) inpath = argv[i];
    else die("bad_arg", argv[i]);
  }
  if (!inpath) die("no_input", "usage: rigc file.rig [-o out] [--map] [--time] [--threads N] [--cache FILE] [--profile-json] [--no-contracts] [--spirv out.spv]");
  g.inpath = inpath;
  for (u32 i = 0; i < 14 && i < regs; i++) g.regs_gp |= 1u << gp_order[i];
  g.regs_vec = regs >= 15 ? 0x7FFFu : (1u << regs) - 1;
  op_init();
  read_src(inpath);
  u64 est = (u64)g.srclen / (g.chunk_bytes ? g.chunk_bytes : 1) + 1;
  u32 ntm = est > 1 ? nt_max(threads) : 0;
  w_init(&w0, map_anon_thp(1ull << 30, g.srclen >= (1u << 20) && ntm <= 1));
  if (lits) { lits_mode(); return 0; }
  u64 c1 = __rdtsc();
  if (ntm > 1 && g.srclen >= 4 * SCAN_B) start_workers(ntm < est ? ntm : (u32)est);
  scan_any();
  u32 nsoa = 0, nimp = 0, nker = 0;
  for (u32 i = 0; i < g.nitems; i++) nimp += g.items[i].kind == 2;
  if (nimp) {
    load_multi(inpath);
    u64 est2 = (u64)g.srclen / (g.chunk_bytes ? g.chunk_bytes : 1) + 1;
    if (!g.nthreads && g.srclen >= 4 * SCAN_B && est2 > 1) {
      if (!ntm) ntm = nt_max(threads);
      if (ntm > 1) start_workers(ntm < est2 ? ntm : (u32)est2);
    }
    scan_any();
  }
  u32 ncst = 0;
  for (u32 i = 0; i < g.nitems; i++) { nsoa += g.items[i].kind == 1; nker += g.items[i].kind == 3; ncst += g.items[i].kind == 4; }
  if (ncst) {
    g.cst_mask = 15;
    while (g.cst_mask < 2 * ncst + 2) g.cst_mask = g.cst_mask * 2 + 1;
    g.csts = ra(&w0.meta, sizeof(Cst) * (u64)ncst, 8);
    g.cst_ht = ra(&w0.meta, 4ull * (g.cst_mask + 1), 8);
    for (u32 i = 0; i < g.nitems; i++)
      if (g.items[i].kind == 4) { w0.tmp.p = w0.tmp0; parse_const(g.items[i].s, g.items[i].e); }
    for (u32 i = 0; i < g.ncst; i++) cst_resolve(&g.csts[i]);
  }
  for (u32 i = 0; i < g.nitems; i++) {
    if (g.items[i].kind != 0) continue;
    u32 nn, ns = item_name(i, &nn);
    if (nn < 7 || nn > 9 || memcmp(src + ns + nn - 4, "_f32", 4)) continue;
    for (u32 k = 0; k < 12; k++)
      if (slen(tr_names[k]) == nn - 4 && !memcmp(src + ns, tr_names[k], nn - 4)) { g.trfn_s[k] = ns; g.trfn_n[k] = nn; }
  }
  for (u32 i = 0; i < g.nitems; i++) {
    if (g.items[i].kind != 0) continue;
    u32 nn, ns = item_name(i, &nn);
    if (nn < 11 || nn > 16 || memcmp(src + ns + nn - 6, "_f32x4", 6)) continue;
    for (u32 k = 0; k < 6; k++)
      if (slen(tx_names[k]) == nn - 6 && !memcmp(src + ns, tx_names[k], nn - 6)) { g.txfn_s[k] = ns; g.txfn_n[k] = nn; }
  }
  if (nker)
    for (u32 i = 0; i < g.nitems; i++) {
      if (g.items[i].kind != 0) continue;
      u32 nn, ns = item_name(i, &nn);
      if (nn == 13 && !memcmp(src + ns, "kcpu_dispatch", 13)) { g.kdisp_s = ns; g.kdisp_n = nn; }
      if (nn == 12 && !memcmp(src + ns, "kcpu_barrier", 12)) { g.kbar_s = ns; g.kbar_n = nn; }
      if (nn == 7 && !memcmp(src + ns, "kcpu_sg", 7)) { g.ksg_s = ns; g.ksg_n = nn; }
      if (nn == 9 && !memcmp(src + ns, "kcpu_spec", 9)) { g.kspec_s = ns; g.kspec_n = nn; }
    }
  g.soa_mask = 15;
  while (g.soa_mask < 2 * nsoa + 2) g.soa_mask = g.soa_mask * 2 + 1;
  g.soas = ra(&w0.meta, sizeof(Soa) * (u64)(nsoa + 1), 8);
  g.soa_ht = ra(&w0.meta, 4ull * (g.soa_mask + 1), 8);
  for (u32 i = 0; i < g.nitems; i++)
    if (g.items[i].kind == 1) { w0.tmp.p = w0.tmp0; parse_soa(g.items[i].s, g.items[i].e); }
  u32 ndat = 0;
  for (u32 i = 0; i < g.nitems; i++) ndat += g.items[i].kind == 5;
  if (ndat) {
    g.dat_mask = 15;
    while (g.dat_mask < 2 * ndat + 2) g.dat_mask = g.dat_mask * 2 + 1;
    g.dats = ra(&w0.meta, sizeof(Dat) * (u64)ndat, 8);
    g.dat_ht = ra(&w0.meta, 4ull * (g.dat_mask + 1), 8);
    for (u32 i = 0; i < g.nitems; i++)
      if (g.items[i].kind == 5) parse_data(g.items[i].s, g.items[i].e);
    data_fill_all();
  }
  if (nker) {
    g.kfns = ra(&w0.meta, sizeof(FnRec) * (u64)nker, 8);
    g.kmeta = ra(&w0.meta, 8ull * nker, 8);
    if (g.contracts_on) gc_scan();
    w0.kernel = 1;
    for (u32 i = 0; i < g.nitems; i++)
      if (g.items[i].kind == 3) { w0.gcr = g.items[i].gcr; parse_item(g.items[i].s, g.items[i].e); emit_spirv_fn(NONE); }
    w0.gcr = 0;
    w0.kernel = 2;
    for (u32 k = 0; k < ngfn; k++) { Item *it = &g.items[gfns[k].item]; parse_item(it->s, it->e); emit_spirv_fn(k); }
    w0.kernel = 0;
    if (ngc) { w0.tmp.p = w0.tmp0; kernel_calls_check(); }
    for (u32 q = 0; q + 13 < g.srclen; q++) {
      if (src[q] != 'c' || memcmp(src + q, "cpu_dispatch ", 13) || (q && src[q - 1] > 0x20)) continue;
      u32 a = q + 13;
      while (a < g.srclen && src[a] == ' ') a++;
      u32 b = a;
      while (b < g.srclen && src[b] > 0x20 && src[b] != ',') b++;
      for (u32 k = 0; k < g.nkern; k++)
        if (g.kfns[k].nn == b - a && !memcmp(src + g.kfns[k].ns, src + a, b - a)) g.kfns[k].kernel = 3;
      for (u32 i = 0; i < g.nitems; i++) {
        if (g.items[i].kind != 3) continue;
        u32 nn, ns = item_name(i, &nn);
        if (nn == b - a && !memcmp(src + ns, src + a, nn)) g.items[i].cpu = 1;
      }
    }
    spv_finish();
    u32 nw = spv_module_words(0);
    u8 *blob = map_anon(8ull + 4ull * nw);
    u64 nbytes = 4ull * nw;
    memcpy(blob, &nbytes, 8);
    spv_module_words((u32 *)(blob + 8));
    g.spv_blob = blob;
    g.spv_blob_n = (u32)(8 + nbytes);
  }
  u32 ninl = 0;
  for (u32 i = 0; i < g.nitems; i++) ninl += g.items[i].inl;
  if (ninl) {
    g.tm_mask = 15;
    while (g.tm_mask < 2 * ninl + 2) g.tm_mask = g.tm_mask * 2 + 1;
    g.tmpls = ra(&w0.meta, sizeof(Tmpl) * (u64)ninl, 8);
    g.tm_ht = ra(&w0.meta, 4ull * (g.tm_mask + 1), 8);
    for (u32 i = 0; i < g.nitems; i++)
      if (g.items[i].inl) {
        parse_item(g.items[i].s, g.items[i].e);
        if (w0.inl) tmpl_save(&g.items[i]); else g.items[i].inl = 0;
      }
  }
  if (g.cache_path) {
    g.env = (K16){RIGC_VERSION ^ (u64)g.regs_gp << 32, g.regs_vec | (u64)g.relax << 32 | (u64)g.shrink << 33 | (u64)g.contracts_on << 34 | (u64)g.sguard << 35};
    for (u32 i = 0; i < g.nitems; i++)
      if (g.items[i].kind == 1 || g.items[i].kind == 3 || g.items[i].kind == 4 || g.items[i].inl) g.env = hash_text(src + g.items[i].s, g.items[i].e - g.items[i].s, g.env);
    if (g.spv_blob) g.env = hash_text(g.spv_blob, g.spv_blob_n, g.env);
    for (u32 i = 0; i < g.ndat; i++) { g.env = hash_text(src + g.dats[i].ns, g.dats[i].nn, g.env); g.env = hash_text((const u8 *)&g.dats[i].n, 8, g.env); }
    g.env = hash_text((const u8 *)g.trfn_n, sizeof g.trfn_n, g.env);
    g.env = hash_text((const u8 *)g.txfn_n, sizeof g.txfn_n, g.env);
    cache_load();
  }
  u64 maxch = (u64)g.srclen / (g.chunk_bytes ? g.chunk_bytes : 1) + 2;
  if (maxch > (u64)g.nitems + 1) maxch = (u64)g.nitems + 1;
  g.chunks = ra(&w0.meta, sizeof(Chunk) * maxch, 8);
  u32 acc = 0, open = 0;
  for (u32 i = 0; i < g.nitems; i++) {
    if (!open) { g.chunks[g.nchunks].i0 = i; open = 1; acc = 0; }
    acc += g.items[i].e - g.items[i].s;
    if (acc >= g.chunk_bytes || i + 1 == g.nitems) { g.chunks[g.nchunks++].i1 = i + 1; open = 0; }
  }
  u64 c2 = __rdtsc();
  if (!g.nthreads && g.nchunks > 1) {
    if (!ntm) ntm = nt_max(threads);
    u32 nt = ntm < g.nchunks ? ntm : g.nchunks;
    if (nt > 1) start_workers(nt);
  }
  if (g.nthreads <= 1) {
    for (u32 i = 0; i < g.nchunks; i++) run_chunk(&g.chunks[i]);
  } else {
    u64 *ka = ra(&w0.meta, 16ull * g.nchunks, 8), *kb = ka + g.nchunks;
    for (u32 c = 0; c < g.nchunks; c++) ka[c] = ((u64)(0xFFFFFFFFu - (g.items[g.chunks[c].i1 - 1].e - g.items[g.chunks[c].i0].s)) << 32) | c;
    for (u32 wd = 1; wd < g.nchunks; wd *= 2) {
      for (u32 lo = 0; lo < g.nchunks; lo += 2 * wd) {
        u32 mid = lo + wd < g.nchunks ? lo + wd : g.nchunks, hi = lo + 2 * wd < g.nchunks ? lo + 2 * wd : g.nchunks, a = lo, b = mid, o = lo;
        while (a < mid && b < hi) kb[o++] = ka[a] <= ka[b] ? ka[a++] : ka[b++];
        while (a < mid) kb[o++] = ka[a++];
        while (b < hi) kb[o++] = ka[b++];
      }
      u64 *t = ka; ka = kb; kb = t;
    }
    g.corder = ra(&w0.meta, 4ull * g.nchunks, 4);
    for (u32 c = 0; c < g.nchunks; c++) g.corder[c] = (u32)ka[c];
    publish(JOB_COMPILE);
    w0.is_worker = 2;
    work_loop();
    join_report();
    w0.is_worker = 0;
    for (u32 t = 1; t < g.nthreads; t++) {
      for (int k = 0; k < NPH; k++) w0.ph[k] += wk[t].ph[k];
      w0.st_ins += wk[t].st_ins;
      w0.st_fns += wk[t].st_fns;
    }
  }
  u64 c3 = __rdtsc();
  w0.tmp.p = w0.tmp0;
  u32 nfns = 0, off = CODE_OFF;
  for (u32 c = 0; c < g.nchunks; c++) { g.chunks[c].base = off; off += g.chunks[c].len; nfns += g.chunks[c].nfns; }
  u32 fmask = 15;
  while (fmask < 2 * (nfns + g.nkern) + 2) fmask = fmask * 2 + 1;
  FnRec **fht = tz(8ull * (fmask + 1));
  for (u32 c = 0; c < g.nchunks; c++)
    for (u32 i = 0; i < g.chunks[c].nfns; i++) {
      FnRec *F = &g.chunks[c].fns[i];
      u32 h = (u32)F->nh & fmask;
      while (fht[h]) {
        if (fht[h]->nh == F->nh && fht[h]->nn == F->nn && !memcmp(src + fht[h]->ns, src + F->ns, F->nn)) fail("redefined_fn", F->ns, F->ns + F->nn, "unique fn name");
        h = (h + 1) & fmask;
      }
      fht[h] = F;
    }
  for (u32 i = 0; i < g.nkern; i++) {
    FnRec *F = &g.kfns[i];
    if (F->kernel == 3) continue;
    u32 h = (u32)F->nh & fmask;
    while (fht[h]) {
      if (fht[h]->nh == F->nh && fht[h]->nn == F->nn && !memcmp(src + fht[h]->ns, src + F->ns, F->nn)) fail("redefined_fn", F->ns, F->ns + F->nn, "unique fn name");
      h = (h + 1) & fmask;
    }
    fht[h] = F;
  }
  int need_eff = map;
  for (u32 c = 0; c < g.nchunks; c++) {
    Chunk *C = &g.chunks[c];
    for (u32 i = 0; i < C->nfns; i++) need_eff |= C->fns[i].eff_decl;
    for (u32 i = 0; i < C->ncr; i++) {
      CallRef *r = &C->crefs[i];
      if (r->kind == CK_SGTRAP) continue;
      FnRec *F = fn_lookup(fht, fmask, r->nh, r->np, r->nn);
      if (UNLIKELY(!F)) {
        FnRec *best_f[3] = {0, 0, 0};
        u32 best_sc[3] = {999, 999, 999}, nb = 0;
        for (u32 cc = 0; cc < g.nchunks; cc++)
          for (u32 j = 0; j < g.chunks[cc].nfns; j++) {
            FnRec *cand = &g.chunks[cc].fns[j];
            if (cand->kernel && r->kind != CK_ADDR) continue;
            u32 sc = fuzzy_score(r->np, r->nn, src + cand->ns, cand->nn);
            if (sc >= 999) continue;
            u32 pos = nb < 3 ? nb++ : 3;
            while (pos > 0 && (sc < best_sc[pos - 1] || (sc == best_sc[pos - 1] && cand->ns < best_f[pos - 1]->ns))) {
              if (pos < 3) { best_sc[pos] = best_sc[pos - 1]; best_f[pos] = best_f[pos - 1]; }
              pos--;
            }
            if (pos < 3) { best_sc[pos] = sc; best_f[pos] = cand; }
          }
        char h[320];
        Bw b = {h, h + 310};
        if (nb) {
          bs(&b, "did you mean: ");
          for (u32 k = 0; k < nb && (!k || best_sc[k] <= best_sc[0] + 6); k++) {
            if (k) bs(&b, ", ");
            bsn(&b, src + best_f[k]->ns, best_f[k]->nn > 32 ? 32 : best_f[k]->nn);
            fmt_sig(&b, best_f[k]->np, best_f[k]->sig, best_f[k]->ret);
          }
        } else {
          bs(&b, "no matching fn in scope; check spelling or add import \"std/...\"");
        }
        *b.p = 0;
        fail_ex("undef_fn", r->ns, r->ns + r->nn, "defined fn", 0, h);
      }
      if (UNLIKELY(r->kind != CK_ADDR && (r->na != F->np || r->sig != F->sig || r->ret != F->ret)))
        call_sig_fail(r->s, r->e, src + F->ns, F->nn, F->np, F->sig, F->ret, r->na, r->sig, r->ret, r->kind);
      if (UNLIKELY(F->kernel == 1 || (F->kernel && r->kind != CK_ADDR))) fail("call_sig", r->s, r->e, "kernels run via gpu_dispatch (std/gpu.rig) or cpu_dispatch (std/kcpu.rig), not called");
      r->tgt = F;
      u32 rel = (g.chunks[F->chunk].base + F->off) - (C->base + r->at + 4);
      memcpy(C->code + r->at, &rel, 4);
    }
  }
  if (need_eff) {
    for (u32 c = 0; c < g.nchunks; c++)
      for (u32 i = 0; i < g.chunks[c].nfns; i++) g.chunks[c].fns[i].eff = g.chunks[c].fns[i].eff_local;
    for (int changed = 1; changed;) {
      changed = 0;
      for (u32 c = 0; c < g.nchunks; c++)
        for (u32 i = 0; i < g.chunks[c].nfns; i++) {
          FnRec *F = &g.chunks[c].fns[i];
          for (u32 k = 0; k < F->ncr; k++) {
            CallRef *r = &g.chunks[c].crefs[F->cr0 + k];
            if (r->kind == CK_ADDR || r->kind == CK_SGTRAP) continue;
            u8 e = F->eff | (((FnRec *)r->tgt)->eff & (E_SYS | E_ALLOC | E_WRITE | E_IND));
            if (e != F->eff) { F->eff = e; changed = 1; }
          }
        }
    }
    for (u32 c = 0; c < g.nchunks; c++)
      for (u32 i = 0; i < g.chunks[c].nfns; i++) {
        FnRec *F = &g.chunks[c].fns[i];
        u8 bad_mask = 0;
        const char *why = 0;
        if ((F->eff_decl & D_PURE) && (F->eff & (E_WRITE | E_SYS | E_IND))) { bad_mask = E_WRITE | E_SYS | E_IND; why = "pure: fn or a callee writes memory, does a syscall or an indirect call"; }
        else if ((F->eff_decl & D_NOSYS) && (F->eff & E_SYS)) { bad_mask = E_SYS; why = "no_syscall: fn or a callee does a syscall/spawn/icall"; }
        else if ((F->eff_decl & D_NOALLOC) && (F->eff & E_ALLOC)) { bad_mask = E_ALLOC; why = "no_alloc: fn or a callee does alloca/icall"; }
        else if ((F->eff_decl & D_LEAF) && (F->eff_local & E_CALL)) { bad_mask = E_CALL; why = "leaf: fn makes a call"; }
        if (why) {
          char h[260];
          Bw b = {h, h + 250};
          FnRec *culprit = 0;
          if (!(F->eff_local & bad_mask)) {
            for (u32 k = 0; k < F->ncr; k++) {
              CallRef *r = &g.chunks[c].crefs[F->cr0 + k];
              if (r->kind == CK_ADDR || r->kind == CK_SGTRAP) continue;
              FnRec *T = (FnRec *)r->tgt;
              if (T->eff & bad_mask) { culprit = T; break; }
            }
          }
          if (culprit) {
            bs(&b, "caused by call to ");
            bsn(&b, src + culprit->ns, culprit->nn > 32 ? 32 : culprit->nn);
            bs(&b, " (does: ");
            int any = 0;
            for (u32 m = 0; does_names[m]; m++) if (culprit->eff & (1u << m)) { if (any++) bs(&b, ","); bs(&b, does_names[m]); }
            bs(&b, "); remove call or relax effects [...]");
          } else {
            bs(&b, "fn ");
            bsn(&b, src + F->ns, F->nn > 32 ? 32 : F->nn);
            bs(&b, " itself does: ");
            int any = 0;
            for (u32 m = 0; does_names[m]; m++) if (F->eff_local & (1u << m)) { if (any++) bs(&b, ","); bs(&b, does_names[m]); }
            bs(&b, "; remove offending op or relax effects [...]");
          }
          *b.p = 0;
          fail_ex("effect_violation", F->eff_s, F->eff_e, why, 0, h);
        }
      }
  }
  if (g.spirv_path) {
    if (!g.nkern) die("no_kernels", g.spirv_path);
    long fd = sc(SYS_open, (long)g.spirv_path, 0x241, 0644, 0, 0, 0);
    if (fd < 0) die("write_failed", g.spirv_path);
    wr((int)fd, (const char *)g.spv_blob + 8, g.spv_blob_n - 8);
    sc(SYS_close, fd, 0, 0, 0, 0, 0);
  }
  FnRec *M = fn_lookup(fht, fmask, fn_hash((const u8 *)"main", 4), (const u8 *)"main", 4);
  if (!M && g.spirv_path) return 0;
  if (!M) fail("no_main", g.srclen, g.srclen, "fn main() -> i64");
  int main_args = M->np == 3 && M->sig == ((u64)TI | (u64)TP << 4 | (u64)TP << 8);
  if ((M->np && !main_args) || M->ret != TI || M->kernel) fail("main_sig", M->ns, M->ns + 4, "fn main() -> i64 | fn main(%argc: i64, %argv: ptr, %envp: ptr) -> i64");
  static u8 hdr[CODE_OFF] = {0x7F, 'E', 'L', 'F', 2, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0x3E, 0, 1, 0, 0, 0};
  static u8 stub[32] = {0x48, 0x8B, 0x3C, 0x24, 0x48, 0x8D, 0x74, 0x24, 0x08, 0x48, 0x8D, 0x54, 0xFE, 0x08};
  u8 *stub_ptr = stub;
  u32 slen_, stub_off;
  if (g.sguard) {
    u8 *rtbuf = ra(&w0.tmp, 1024, 16);
    u32 rt_sg_trap = 0, rt_start = 0, rt_main_call = 0;
    slen_ = emit_sg_runtime(rtbuf, &rt_sg_trap, &rt_start, main_args, &rt_main_call);
    u32 mrel = (g.chunks[M->chunk].base + M->off) - (off + rt_main_call + 4);
    memcpy(rtbuf + rt_main_call, &mrel, 4);
    u32 sg_trap_off = off + rt_sg_trap;
    for (u32 c = 0; c < g.nchunks; c++) {
      Chunk *C = &g.chunks[c];
      for (u32 i = 0; i < C->ncr; i++) {
        CallRef *r = &C->crefs[i];
        if (r->kind != CK_SGTRAP) continue;
        u32 trel = sg_trap_off - (C->base + r->at + 4);
        memcpy(C->code + r->at, &trel, 4);
      }
    }
    stub_ptr = rtbuf;
    stub_off = off + rt_start;
  } else {
    u32 sargs = main_args ? 14 : 0;
    slen_ = main_args ? 32 : 16;
    static const u8 stail[] = {0xE8, 0, 0, 0, 0, 0x48, 0x89, 0xC7, 0xB8, 0xE7, 0, 0, 0, 0x0F, 0x05};
    memcpy(stub + sargs, stail, sizeof stail);
    memset(stub + sargs + sizeof stail, 0xCC, slen_ - sargs - sizeof stail);
    stub_off = off;
    u32 rel = (g.chunks[M->chunk].base + M->off) - (stub_off + sargs + 5);
    memcpy(stub + sargs + 1, &rel, 4);
  }
  off += slen_;
  u64 sbytes = 0;
  for (u32 c = 0; c < g.nchunks; c++)
    for (u32 i = 0; i < g.chunks[c].nsr; i++) sbytes += g.chunks[c].srefs[i].raw == 2 ? 0 : g.chunks[c].srefs[i].n;
  u8 *sbuf = ra(&w0.tmp, sbytes + 8, 1), *so = sbuf;
  for (u32 c = 0; c < g.nchunks; c++) {
    Chunk *C = &g.chunks[c];
    for (u32 i = 0; i < C->nsr; i++) {
      StrRef *r = &C->srefs[i];
      if (r->raw == 2) continue;
      u32 rel2 = (off + (u32)(so - sbuf)) - (C->base + r->at + 4);
      memcpy(C->code + r->at, &rel2, 4);
      if (r->raw) { memcpy(so, r->p, r->n); so += r->n; continue; }
      for (u32 p = 0; p < r->n; p++) {
        u8 ch = r->p[p];
        if (ch == '\\') {
          ch = r->p[++p];
          if (ch == 'x') { ch = (u8)(hexd(r->p[p + 1]) << 4 | hexd(r->p[p + 2])); p += 2; }
          else ch = ch == 'n' ? '\n' : ch == 't' ? '\t' : ch == '0' ? 0 : ch;
        }
        *so++ = ch;
      }
    }
  }
  u64 dbase = ((u64)off + (u64)(so - sbuf) + 63) & ~63ull, dend = dbase;
  for (u32 i = 0; i < g.ndat; i++) { g.dats[i].off = dend; dend = (dend + g.dats[i].n + 63) & ~63ull; }
  if (dend >= 0x7FF00000ull) die("limit_exceeded", "output bytes");
  for (u32 c = 0; c < g.nchunks; c++) {
    Chunk *C = &g.chunks[c];
    for (u32 i = 0; i < C->nsr; i++) {
      StrRef *r = &C->srefs[i];
      if (r->raw != 2) continue;
      Dat *d = dat_find(r->p, r->n);
      u32 rel2 = (u32)d->off - (C->base + r->at + 4);
      memcpy(C->code + r->at, &rel2, 4);
    }
  }
  static u8 zpad[64];
  u64 total = g.ndat ? dend : (u64)off + (u64)(so - sbuf);
  if (total >= 0x7FF00000ull) die("limit_exceeded", "output bytes");
  u64 e_entry = BASE_VADDR + stub_off, v64;
  u16 v16;
  u32 v32;
  memcpy(hdr + 24, &e_entry, 8);
  v64 = 64; memcpy(hdr + 32, &v64, 8);
  v16 = 64; memcpy(hdr + 52, &v16, 2);
  v16 = 56; memcpy(hdr + 54, &v16, 2);
  v16 = 1; memcpy(hdr + 56, &v16, 2);
  v32 = 1; memcpy(hdr + 64, &v32, 4);
  v32 = 5; memcpy(hdr + 68, &v32, 4);
  v64 = BASE_VADDR; memcpy(hdr + 80, &v64, 8); memcpy(hdr + 88, &v64, 8);
  memcpy(hdr + 96, &total, 8);
  memcpy(hdr + 104, &total, 8);
  v64 = 0x1000; memcpy(hdr + 112, &v64, 8);
  u64 c4 = __rdtsc();
  if (map) print_map();
  else {
    Iov *iov = ra(&w0.tmp, sizeof(Iov) * (u64)(g.nchunks + 4 + 2 * (u64)g.ndat), 8);
    u32 n = 0;
    iov[n++] = (Iov){hdr, CODE_OFF};
    for (u32 c = 0; c < g.nchunks; c++) iov[n++] = (Iov){g.chunks[c].code, g.chunks[c].len};
    iov[n++] = (Iov){stub_ptr, slen_};
    iov[n++] = (Iov){sbuf, (u64)(so - sbuf)};
    u64 at = (u64)off + (u64)(so - sbuf);
    for (u32 i = 0; i < g.ndat; i++) {
      if (g.dats[i].off > at) iov[n++] = (Iov){zpad, g.dats[i].off - at};
      iov[n++] = (Iov){g.dats[i].p, g.dats[i].n};
      at = g.dats[i].off + g.dats[i].n;
    }
    if (total > at) iov[n++] = (Iov){zpad, total - at};
    write_out(outpath, iov, n);
    if (g.cache_on) cache_save();
  }
  if (g.profile && !map) profile_run(outpath, argv + argc + 1);
  u64 c5 = __rdtsc(), t_end = now_ns();
  if (timing) {
    w0.ph[PH_READ] = c1 - c0;
    w0.ph[PH_SCAN] = c2 - c1;
    w0.ph[PH_LINK] = c4 - c3;
    w0.ph[PH_WRITE] = c5 - c4;
    char buf[700];
    Bw b = {buf, buf + 690};
    double nspt = (double)(t_end - t_start) / (double)(c5 - c0);
    bs(&b, "{\"us\":{");
    for (int i = 0; i < NPH; i++) { bs(&b, "\""); bs(&b, phname[i]); bs(&b, "\":"); bu(&b, (u64)((double)w0.ph[i] * nspt / 1000.0)); bs(&b, ","); }
    bs(&b, "\"total\":");
    bu(&b, (t_end - t_start) / 1000);
    bs(&b, "},\"lines\":");
    bu(&b, g.lines);
    bs(&b, ",\"fns\":");
    bu(&b, nfns);
    bs(&b, ",\"ins\":");
    bu(&b, w0.st_ins);
    bs(&b, ",\"bytes\":");
    bu(&b, total);
    bs(&b, ",\"threads\":");
    bu(&b, g.nthreads ? g.nthreads : 1);
    bs(&b, ",\"par_us\":");
    bu(&b, (u64)((double)(c3 - c2) * nspt / 1000.0));
    bs(&b, ",\"pre_us\":");
    bu(&b, (u64)((double)(c2 - c0) * nspt / 1000.0));
    bs(&b, "}\n");
    wr(2, buf, (u64)(b.p - buf));
  }
  return 0;
}
