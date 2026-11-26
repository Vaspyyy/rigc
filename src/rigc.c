#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>
#include <linux/perf_event.h>
#include <sys/syscall.h>
#include <sys/wait.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t i32;
typedef int64_t i64;

#define ARENA_RESERVE (4ull << 30)
#define BASE_VADDR 0x400000ull
#define EHDR_SIZE 64u
#define PHDR_SIZE 56u
#define MAXP 16
#define NONE 0xFFFFFFFFu
#define MAX_OUT (1u << 28)
#define MAX_FIXUPS (1u << 22)
#define MAX_LABELS (1u << 22)
#define MAX_VALS (1u << 20)
#define MAX_BLKS (1u << 18)
#define MAX_INS (1u << 20)
#define MAX_XARGS (1u << 21)
#define MAX_EDGES (1u << 19)
#define MAX_FNS (1u << 17)
#define MAX_CREFS (1u << 20)
#define MAX_SOAS (1u << 14)
#define MAX_PSTRS (1u << 18)
#define FN_HT (1u << 18)
#define VAL_HT (1u << 17)

enum { TV, TB, TI, TF, TP, TF32, TV8, NTYPES };
static const char *tname[] = {"void", "bool", "i64", "f64", "ptr", "f32", "f32x8"};
static int isvec(u8 t) { return t == TF || t == TF32 || t == TV8; }
static u8 vpp(u8 t) { return t == TF ? 3 : t == TF32 ? 2 : 0; }
static u32 elem_size(u8 t) { return t == TF32 ? 4 : 8; }

enum { RAX, RCX, RDX, RBX, RSP, RBP, RSI, RDI, R8, R9, R10, R11, R12, R13, R14, R15 };
static const u8 int_arg_regs[6] = {RDI, RSI, RDX, RCX, R8, R9};
static const u8 sys_regs[7] = {RAX, RDI, RSI, RDX, R10, R8, R9};
static const u8 pool_callee[5] = {RBX, R12, R13, R14, R15};
static const u8 pool_caller[5] = {RSI, RDI, R8, R9, R10};

enum { O_BIN, O_CMP, O_CAST, O_FMA, O_LOAD, O_STORE, O_PTRADD, O_CALL, O_SYS, O_ALLOCA, O_STR, O_BR, O_BRC, O_RET,
       O_ICALL, O_SPAWN, O_FNADDR, O_ATOM, O_FENCE, O_TRAP, O_GID };
enum { E_SYS = 1, E_ALLOC = 2, E_WRITE = 4, E_IND = 8, E_CALL = 16 };
enum { D_PURE = 1, D_NOSYS = 2, D_NOALLOC = 4, D_LEAF = 8 };
static const char *const decl_names[] = {"pure", "no_syscall", "no_alloc", "leaf", 0};
static const char *const does_names[] = {"syscall", "alloc", "write", "indirect", "call", 0};
enum { A_ADD, A_CAS, A_LOAD, A_STORE };
static int is_call(u8 op) { return op == O_CALL || op == O_SYS || op == O_ICALL || op == O_SPAWN; }
#define MAX_FILES 1024u
typedef struct { char path[4096]; u32 start, end; } SrcFile;
static SrcFile *files;
static u32 nfiles;

#include <time.h>
enum { PH_READ, PH_PARSE, PH_ANALYZE, PH_CODEGEN, PH_ELF, PH_WRITE, NPH };
static const char *phname[] = {"read", "parse", "analyze", "codegen", "elf", "write"};
static u64 ph[NPH];
static u64 total_ins;
static u64 now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (u64)t.tv_sec * 1000000000ull + (u64)t.tv_nsec; }

static u8 *arena;
static u64 arena_top;

static void die(const char *code, const char *got) {
  fprintf(stderr, "{\"err\":\"%s\",\"got\":\"%s\"}\n", code, got);
  exit(1);
}

static void *arena_alloc(u64 n, u64 align) {
  arena_top = (arena_top + align - 1) & ~(align - 1);
  void *p = arena + arena_top;
  arena_top += n;
  if (arena_top > ARENA_RESERVE) die("arena_full", "");
  return p;
}
static void limit(u32 n, u32 max, const char *what) { if (n >= max) die("limit_exceeded", what); }
static void *arena_zalloc(u64 n) { void *p = arena_alloc(n, 64); memset(p, 0, n); return p; }

static const char *src;
static u32 srclen, pos;

enum { CL_ID0 = 1, CL_ID = 2, CL_WS = 4 };
static u8 cls[256];
static void init_cls(void) {
  for (int c = 0; c < 256; c++) {
    int a = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
    cls[c] = (u8)((a ? CL_ID0 | CL_ID : 0) | (c >= '0' && c <= '9' ? CL_ID : 0) | (c == ' ' || c == '\t' || c == '\n' || c == '\r' ? CL_WS : 0));
  }
}
static int isid0(char c) { return cls[(u8)c] & CL_ID0; }
static int isid(char c) { return cls[(u8)c] & CL_ID; }

static void jstr(FILE *f, const char *s, u32 n) {
  fputc('"', f);
  for (u32 i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if (c == '"' || c == '\\') { fputc('\\', f); fputc(c, f); }
    else if (c < 0x20) fprintf(f, "\\u%04x", c);
    else fputc(c, f);
  }
  fputc('"', f);
}

static void fail(const char *code, u32 s, u32 e, const char *expected) {
  if (s > srclen) s = srclen;
  if (e < s) e = s;
  if (e == s) while (e < srclen && e - s < 40 && src[e] != ' ' && src[e] != '\n' && src[e] != '\t') e++;
  if (e > srclen) e = srclen;
  u32 fi = 0, line = 1;
  while (fi + 1 < nfiles && files[fi + 1].start <= s) fi++;
  for (u32 i = nfiles ? files[fi].start : 0; i < s; i++) line += src[i] == '\n';
  fprintf(stderr, "{\"err\":\"%s\",\"file\":", code);
  if (nfiles) jstr(stderr, files[fi].path, (u32)strlen(files[fi].path)); else fputs("\"\"", stderr);
  fprintf(stderr, ",\"span\":[%u,%u],\"line\":%u,\"expected\":", s, e, line);
  jstr(stderr, expected, (u32)strlen(expected));
  fputs(",\"got\":", stderr);
  jstr(stderr, src + s, e - s > 40 ? 40 : e - s);
  fputs("}\n", stderr);
  exit(1);
}

typedef struct { u8 *b; u32 len; } Buf;
static Buf out;

static void emit8(u8 v) { out.b[out.len++] = v; }
static void emit16(u16 v) { emit8((u8)v); emit8((u8)(v >> 8)); }
static void emit32(u32 v) { emit16((u16)v); emit16((u16)(v >> 16)); }
static void emit64(u64 v) { emit32((u32)v); emit32((u32)(v >> 32)); }
static void emitn(const char *b, u32 n) { for (u32 i = 0; i < n; i++) emit8((u8)b[i]); }
static void put32(u32 at, u32 v) { memcpy(out.b + at, &v, 4); }
static void put64(u32 at, u64 v) { memcpy(out.b + at, &v, 8); }

typedef struct { u32 at; u32 label; } Fixup;
static Fixup *fixups;
static u32 nfixups;
static u32 *labels;
static u32 nlabels;

static u32 new_label(void) { limit(nlabels, MAX_LABELS, "labels"); labels[nlabels] = NONE; return nlabels++; }
static void bind(u32 l) { labels[l] = out.len; }
static void rel32(u32 l) { limit(nfixups, MAX_FIXUPS, "fixups"); fixups[nfixups++] = (Fixup){out.len, l}; emit32(0); }
static void jmp(u32 l) { emit8(0xE9); rel32(l); }
static void jcc(u8 cc, u32 l) { emit8(0x0F); emit8((u8)(0x80 | cc)); rel32(l); }
static void call_l(u32 l) { emit8(0xE8); rel32(l); }

typedef struct { u32 s, n; } Str;
typedef struct { u8 type; u32 id, s, e; } Opnd;
typedef struct { Str name; u8 type, isconst, live; i32 reg; u64 bits; u32 off, start, end; } Val;
typedef struct { Str name; u32 label; u8 np, pt[MAXP], defined; u32 params[MAXP], first, last; } Blk;
typedef struct { Str name; u32 label; u8 np, pt[MAXP], ret, defined, eff_decl, eff_local, eff, kernel; u32 off, size, eff_s, eff_e, nreq, nens, wg[3]; } Fn;
typedef struct { u32 target, caller; u8 na, at[MAXP], ret; u32 s, e; } Ref;
typedef struct { u32 blk, xa, s, e; u8 na, at[MAXP]; } Edge;
typedef struct { u8 op, t, sub, fuse; u32 dst, a, b, c, aux, aux2, xa, nx; } Ins;
typedef struct { Str name; u32 cap; u8 nf, ft[MAXP]; Str fname[MAXP]; u64 foff[MAXP], fbytes[MAXP], size; } Soa;
typedef struct { u32 label, s, e; const char *bytes; } Pstr;

static Val *vals;
static u32 nvals, alloca_cur, cur_csave, cur_csmask;
static Blk *blks;
static u32 nblks;
static Ins *ins;
static u32 nins;
static u32 *xargs;
static u32 nxargs;
static Edge *edges;
static u32 nedges;
static Fn *fns;
static u32 nfns;
static Ref *crefs;
static u32 ncrefs;
static Soa *soas;
static u32 nsoas;
static Pstr *pstrs;
static u32 npstrs;

static void modrm_rbp(u8 reg, u32 v) {
  emit8((u8)(0x80 | ((reg & 7) << 3) | 5));
  emit32((u32)-(i32)(cur_csave + vals[v].off));
}
static void ld(u8 reg, u32 v) { emit8((u8)(0x48 | ((reg >> 3) << 2))); emit8(0x8B); modrm_rbp(reg, v); }
static void st(u32 v, u8 reg) { emit8((u8)(0x48 | ((reg >> 3) << 2))); emit8(0x89); modrm_rbp(reg, v); }
static void movimm(u8 reg, u64 v) {
  emit8((u8)(0x48 | (reg >> 3)));
  if ((i64)v == (i64)(i32)v) { emit8(0xC7); emit8((u8)(0xC0 | (reg & 7))); emit32((u32)v); }
  else { emit8((u8)(0xB8 + (reg & 7))); emit64(v); }
}
static void mov_rr(u8 d, u8 s) {
  if (d == s) return;
  emit8((u8)(0x48 | ((s >> 3) << 2) | (d >> 3)));
  emit8(0x89);
  emit8((u8)(0xC0 | ((s & 7) << 3) | (d & 7)));
}
static void push_r(u8 r) { if (r >= 8) emit8(0x41); emit8((u8)(0x50 + (r & 7))); }
static void pop_r(u8 r) { if (r >= 8) emit8(0x41); emit8((u8)(0x58 + (r & 7))); }
static void vex(u8 w, u8 vvvv, u8 l, u8 pp, u8 map, u8 r, u8 b) {
  emit8(0xC4);
  emit8((u8)((!r << 7) | 0x40 | (!b << 5) | map));
  emit8((u8)((w << 7) | ((~vvvv & 15) << 3) | (l << 2) | pp));
}
static void vmem(u8 op, u8 t, u8 x, int via_rcx, u32 v) {
  vex(0, 0, t == TV8, vpp(t), 1, x >> 3, 0);
  emit8(op);
  if (via_rcx) emit8((u8)(((x & 7) << 3) | 1)); else modrm_rbp(x, v);
}
static void vmov_rr(u8 d, u8 s, u8 l) {
  if (d == s) return;
  vex(0, 0, l, 0, 1, d >> 3, s >> 3);
  emit8(0x28);
  emit8((u8)(0xC0 | ((d & 7) << 3) | (s & 7)));
}
static void vmovq_x_r(u8 x, u8 r) { vex(1, 0, 0, 1, 1, x >> 3, r >> 3); emit8(0x6E); emit8((u8)(0xC0 | ((x & 7) << 3) | (r & 7))); }
static void setcc(u8 cc) { emit8(0x0F); emit8(cc); emit8(0xC0); }
static void movzx_eax_al(void) { emit8(0x0F); emit8(0xB6); emit8(0xC0); }

static void gload(u8 r, u32 v) {
  Val *V = &vals[v];
  if (V->isconst) movimm(r, V->bits);
  else if (V->reg >= 0) mov_rr(r, (u8)V->reg);
  else ld(r, v);
}
static void gstore(u32 v, u8 r) { if (vals[v].reg >= 0) mov_rr((u8)vals[v].reg, r); else st(v, r); }
static void vload(u8 x, u32 v) {
  Val *V = &vals[v];
  if (V->isconst) { movimm(R11, V->bits); vmovq_x_r(x, R11); }
  else if (V->reg >= 0) vmov_rr(x, (u8)V->reg, V->type == TV8);
  else vmem(0x10, V->type, x, 0, v);
}
static void vstore(u32 v, u8 x) {
  Val *V = &vals[v];
  if (V->reg >= 0) vmov_rr((u8)V->reg, x, V->type == TV8);
  else vmem(0x11, V->type, x, 0, v);
}
static void valload(u32 v) { if (isvec(vals[v].type)) vload(0, v); else gload(RAX, v); }
static void valstore(u32 v) { if (isvec(vals[v].type)) vstore(v, 0); else gstore(v, RAX); }

static u32 tmpg, tmpv;

static int same_loc(u32 a, u32 b) {
  Val *A = &vals[a], *B = &vals[b];
  if (A->isconst || B->isconst || isvec(A->type) != isvec(B->type)) return 0;
  if (A->reg >= 0 || B->reg >= 0) return A->reg == B->reg;
  return A->off == B->off;
}

static void move_val(u32 d, u32 s) {
  Val *D = &vals[d];
  if (isvec(D->type)) {
    if (D->reg >= 0) vload((u8)D->reg, s);
    else { vload(1, s); vmem(0x11, D->type, 1, 0, d); }
  } else {
    if (D->reg >= 0) gload((u8)D->reg, s);
    else { gload(R11, s); st(d, R11); }
  }
}

static void par_move(u32 *dst, u32 *srcv, u32 n0) {
  u32 n = 0;
  for (u32 j = 0; j < n0; j++) if (!same_loc(dst[j], srcv[j])) { dst[n] = dst[j]; srcv[n++] = srcv[j]; }
  while (n) {
    int done = 0;
    for (u32 i = 0; i < n && !done; i++) {
      int blocked = 0;
      for (u32 k = 0; k < n; k++) if (k != i && same_loc(srcv[k], dst[i])) blocked = 1;
      if (blocked) continue;
      move_val(dst[i], srcv[i]);
      dst[i] = dst[n - 1];
      srcv[i] = srcv[n - 1];
      n--;
      done = 1;
    }
    if (done) continue;
    u32 s = srcv[0], tmp = isvec(vals[s].type) ? tmpv : tmpg;
    vals[tmp].type = vals[s].type;
    move_val(tmp, s);
    for (u32 k = 0; k < n; k++) if (same_loc(srcv[k], s)) srcv[k] = tmp;
  }
}

static void alu(u8 opc, u8 digit, int imul, u8 d, u32 b) {
  Val *B = &vals[b];
  if (B->isconst && (i64)B->bits == (i64)(i32)B->bits) {
    if (imul) { emit8((u8)(0x48 | ((d >> 3) << 2) | (d >> 3))); emit8(0x69); emit8((u8)(0xC0 | ((d & 7) << 3) | (d & 7))); }
    else { emit8((u8)(0x48 | (d >> 3))); emit8(0x81); emit8((u8)(0xC0 | (digit << 3) | (d & 7))); }
    emit32((u32)B->bits);
    return;
  }
  u8 r = RCX;
  if (!B->isconst && B->reg >= 0) r = (u8)B->reg; else gload(RCX, b);
  if (imul) { emit8((u8)(0x48 | ((d >> 3) << 2) | (r >> 3))); emit8(0x0F); emit8(0xAF); emit8((u8)(0xC0 | ((d & 7) << 3) | (r & 7))); }
  else { emit8((u8)(0x48 | ((r >> 3) << 2) | (d >> 3))); emit8(opc); emit8((u8)(0xC0 | ((r & 7) << 3) | (d & 7))); }
}

static char peek(void) { return pos < srclen ? src[pos] : 0; }
static void ws(void) { while (cls[(u8)src[pos]] & CL_WS) pos++; }
static int accept(char c) { ws(); if (peek() == c) { pos++; return 1; } return 0; }
static void expect(char c) { if (!accept(c)) { char e[2] = {c, 0}; fail("syntax", pos, pos, e); } }
static Str ident(const char *what) {
  ws();
  u32 s = pos;
  if (!isid0(src[pos])) fail("syntax", s, s, what);
  while (isid(src[pos])) pos++;
  return (Str){s, pos - s};
}
static int str_is(Str a, const char *b) {
  const char *p = src + a.s;
  for (u32 i = 0; i < a.n; i++) if (p[i] != b[i]) return 0;
  return b[a.n] == 0;
}
static int str_eq(Str a, Str b) {
  if (a.n != b.n) return 0;
  for (u32 i = 0; i < a.n; i++) if (src[a.s + i] != src[b.s + i]) return 0;
  return 1;
}
static int str_idx(Str a, const char *const *set) { for (int i = 0; set[i]; i++) if (str_is(a, set[i])) return i; return -1; }

static u8 parse_type(void) {
  Str t = ident("type");
  for (u8 i = 0; i < NTYPES; i++) if (str_is(t, tname[i])) return i;
  fail("unknown_type", t.s, t.s + t.n, "i64|f64|f32|f32x8|ptr|bool|void");
  return 0;
}

static u64 parse_uint_lit(void) {
  ws();
  u32 s = pos;
  while (isid(peek())) pos++;
  char buf[32];
  if (pos == s || pos - s >= sizeof buf) fail("bad_literal", s, pos, "unsigned integer");
  memcpy(buf, src + s, pos - s);
  buf[pos - s] = 0;
  char *end;
  u64 v = strtoull(buf, &end, 0);
  if (*end) fail("bad_literal", s, pos, "unsigned integer");
  return v;
}

typedef struct { u32 id, gen; } Slot;
static Slot *val_ht;
static u32 *fn_ht;
static u32 val_gen, nnamed;

static u32 hstr(Str a) {
  u32 h = 2166136261u;
  for (u32 i = 0; i < a.n; i++) h = (h ^ (u8)src[a.s + i]) * 16777619u;
  return h;
}
static u32 val_slot(Str n) {
  u32 h = hstr(n) & (VAL_HT - 1);
  while (val_ht[h].gen == val_gen && !str_eq(vals[val_ht[h].id].name, n)) h = (h + 1) & (VAL_HT - 1);
  return h;
}
static Val *val_find(Str n) {
  u32 h = val_slot(n);
  return val_ht[h].gen == val_gen ? &vals[val_ht[h].id] : 0;
}
static u32 val_def(Str n, u8 t) {
  u32 h = val_slot(n);
  if (val_ht[h].gen == val_gen) fail("redefined_value", n.s - 1, n.s + n.n, "unique SSA name");
  limit(nvals + 2, MAX_VALS, "values per fn");
  limit(++nnamed, VAL_HT / 2, "named values per fn");
  val_ht[h] = (Slot){nvals, val_gen};
  vals[nvals] = (Val){.name = n, .type = t, .reg = -1};
  return nvals++;
}
static u32 const_val(u8 t, u64 bits) {
  limit(nvals + 2, MAX_VALS, "values per fn");
  vals[nvals] = (Val){.type = t, .isconst = 1, .bits = bits, .reg = -1};
  return nvals++;
}
static u32 blk_get(Str n) {
  for (u32 i = 0; i < nblks; i++) if (str_eq(blks[i].name, n)) return i;
  limit(nblks, MAX_BLKS, "blocks per fn");
  blks[nblks] = (Blk){.name = n, .label = new_label()};
  return nblks++;
}
static u32 fn_get(Str n) {
  u32 h = hstr(n) & (FN_HT - 1);
  while (fn_ht[h] && !str_eq(fns[fn_ht[h] - 1].name, n)) h = (h + 1) & (FN_HT - 1);
  if (fn_ht[h]) return fn_ht[h] - 1;
  limit(nfns, MAX_FNS, "fns");
  fn_ht[h] = nfns + 1;
  fns[nfns] = (Fn){.name = n, .label = new_label()};
  return nfns++;
}
static Soa *soa_find(Str n) {
  for (u32 i = 0; i < nsoas; i++) if (str_eq(soas[i].name, n)) return &soas[i];
  return 0;
}
static Soa *soa_need(void) {
  Str n = ident("soa name");
  Soa *S = soa_find(n);
  if (!S) fail("undef_soa", n.s, n.s + n.n, "soa declared earlier");
  return S;
}

static Opnd operand(void) {
  ws();
  Opnd o = {0};
  o.s = pos;
  if (peek() == '%') {
    pos++;
    Str n = ident("value name");
    Val *v = val_find(n);
    if (!v) fail("undef_value", o.s, pos, "%value defined earlier in this fn");
    o.type = v->type;
    o.id = (u32)(v - vals);
  } else {
    while (pos < srclen && (isid(src[pos]) || src[pos] == '-' || src[pos] == '+' || src[pos] == '.')) pos++;
    u32 e = pos;
    if (e == o.s) fail("syntax", o.s, o.s, "operand: %value or literal:type");
    if (peek() != ':') fail("syntax", pos, pos, ":type after literal");
    pos++;
    o.type = parse_type();
    char buf[64];
    if (e - o.s >= sizeof buf) fail("bad_literal", o.s, e, "literal under 64 chars");
    memcpy(buf, src + o.s, e - o.s);
    buf[e - o.s] = 0;
    char *end = buf;
    u64 bits = 0;
    if (o.type == TF) { double d = strtod(buf, &end); memcpy(&bits, &d, 8); }
    else if (o.type == TF32) { float f = strtof(buf, &end); u32 b; memcpy(&b, &f, 4); bits = b; }
    else if (o.type == TI || o.type == TP) bits = buf[0] == '-' ? (u64)strtoll(buf, &end, 0) : strtoull(buf, &end, 0);
    else if (o.type == TB) { bits = strtoull(buf, &end, 10); if (bits > 1) end = buf; }
    if (o.type == TV || o.type == TV8 || *end || end == buf)
      fail("bad_literal", o.s, e, "valid i64|f64|f32|ptr|bool(0/1) literal; f32x8 via splat");
    o.id = const_val(o.type, bits);
  }
  o.e = pos;
  return o;
}

static void need(Opnd o, u8 t) { if (o.type != t) fail("type_mismatch", o.s, o.e, tname[t]); }
static Ins mk(u8 op, u8 t) { return (Ins){.op = op, .t = t, .dst = NONE, .a = NONE, .b = NONE, .c = NONE}; }
static u32 cur_fn, stmt_s;
static u8 contracts_on = 1;
static int kernel_ok(Ins *x) {
  switch (x->op) {
  case O_BIN: case O_CMP: case O_FMA: return x->t != TV8;
  case O_CAST: return x->sub != 5;
  case O_LOAD: case O_STORE: return x->sub == 0 && (x->t == TI || x->t == TP || x->t == TF || x->t == TF32);
  case O_PTRADD: case O_BR: case O_BRC: case O_RET: case O_GID: return 1;
  default: return 0;
  }
}
static void push_ins(Ins x) {
  limit(nins, MAX_INS, "instructions per fn");
  if (fns[cur_fn].kernel && !kernel_ok(&x))
    fail("not_in_kernel", stmt_s, pos, "kernel subset: int/bool/f32/f64 ops, cmp, casts (no splat), fma, load/store.{i64,ptr,f32,f64}, ptradd, global_id, br, ret");
  if (!fns[cur_fn].kernel && x.op == O_GID) fail("kernel_only", stmt_s, pos, "global_id only inside kernel fn");
  u8 e = x.op == O_SYS || x.op == O_SPAWN ? E_SYS : x.op == O_ALLOCA ? E_ALLOC : x.op == O_CALL ? E_CALL
       : x.op == O_ICALL ? E_SYS | E_ALLOC | E_WRITE | E_IND | E_CALL
       : x.op == O_STORE || x.op == O_FENCE || (x.op == O_ATOM && x.sub != A_LOAD) ? E_WRITE : 0;
  fns[cur_fn].eff_local |= e;
  ins[nins++] = x;
}
static void xpush(u32 id) { limit(nxargs, MAX_XARGS, "args per fn"); xargs[nxargs++] = id; }

static u8 parse_params(u8 *pt, u32 *ids, int fn_style) {
  u8 np = 0, ni = 0, nv = 0;
  expect('(');
  if (accept(')')) return 0;
  do {
    ws();
    u32 s = pos;
    if (peek() != '%') fail("syntax", s, s, "%param");
    pos++;
    Str n = ident("param name");
    expect(':');
    u8 t = parse_type();
    if (t == TV) fail("type_mismatch", s, pos, "non-void param");
    if (np == MAXP) fail("too_many_params", s, pos, "<=16 params");
    if (fn_style && (isvec(t) ? ++nv > 8 : ++ni > 6)) fail("too_many_params", s, pos, "<=6 int/ptr and <=8 float/vector params");
    pt[np] = t;
    ids[np++] = val_def(n, t);
  } while (accept(','));
  expect(')');
  return np;
}

static u32 parse_edge(void) {
  Str n = ident("block label");
  Edge E = {.blk = blk_get(n), .xa = nxargs, .s = n.s};
  if (accept('(') && !accept(')')) {
    do {
      Opnd o = operand();
      if (E.na == MAXP) fail("too_many_args", o.s, o.e, "<=16 args");
      xpush(o.id);
      E.at[E.na++] = o.type;
    } while (accept(','));
    expect(')');
  }
  E.e = pos;
  limit(nedges, MAX_EDGES, "edges per fn");
  edges[nedges] = E;
  return nedges++;
}

static void parse_br(void) {
  ws();
  if (peek() != '%' && !(peek() >= '0' && peek() <= '9')) { Ins x = mk(O_BR, TV); x.aux = parse_edge(); push_ins(x); return; }
  Opnd c = operand();
  need(c, TB);
  expect(',');
  Ins x = mk(O_BRC, TV);
  x.a = c.id;
  x.aux = parse_edge();
  expect(',');
  x.aux2 = parse_edge();
  push_ins(x);
}

static Ins parse_call(u8 declret, u32 s, int indirect) {
  Ins x = mk(O_CALL, declret);
  if (indirect) {
    Opnd f = operand();
    need(f, TP);
    x.op = O_ICALL;
    x.a = f.id;
  } else x.aux = fn_get(ident("fn name"));
  x.xa = nxargs;
  Ref r = {.target = x.aux, .ret = declret, .s = s};
  u8 ni = 0, nv = 0;
  expect('(');
  if (!accept(')')) {
    do {
      Opnd o = operand();
      if (r.na == MAXP) fail("too_many_args", o.s, o.e, "<=16 args");
      if (isvec(o.type) ? ++nv > 8 : ++ni > 6) fail("too_many_args", o.s, o.e, "<=6 int/ptr and <=8 float/vector args");
      xpush(o.id);
      r.at[r.na++] = o.type;
    } while (accept(','));
    expect(')');
  }
  x.nx = r.na;
  r.e = pos;
  if (!indirect) {
    limit(ncrefs, MAX_CREFS, "call sites");
    r.caller = cur_fn;
    crefs[ncrefs++] = r;
  }
  return x;
}

enum { M_NORMAL, M_UNALIGNED, M_W8, M_W32 };
static u8 mem_mode(Str w, int is_load) {
  const char *const *n = is_load ? (const char *const[]){"load", "loadu", "load8", "load32"} : (const char *const[]){"store", "storeu", "store8", "store32"};
  for (u8 i = 0; i < 4; i++) if (str_is(w, n[i])) return i;
  return 0xFF;
}

static void parse_store(Str w) {
  u8 mode = mem_mode(w, 0);
  int unaligned = mode == M_UNALIGNED;
  expect('.');
  u8 t = parse_type();
  Opnd p = operand();
  need(p, TP);
  expect(',');
  Opnd v = operand();
  need(v, t);
  if (t == TV || (unaligned && t != TV8) || (mode >= M_W8 && t != TI))
    fail("bad_op_type", w.s, pos, "store.{i64|f64|f32|ptr|bool|f32x8} | storeu.f32x8 | store8.i64 | store32.i64");
  Ins x = mk(O_STORE, t);
  x.sub = mode;
  x.a = p.id;
  x.b = v.id;
  push_ins(x);
}

static const char *const int_bin[] = {"add", "sub", "mul", "div", "rem", "and", "or", "xor", "shl", "shr", "sar", 0};
static const char *const cmp_ops[] = {"eq", "ne", "lt", "le", "gt", "ge", 0};

typedef struct { const char *name; u8 from, to; } Cast;
enum { C_SITOFP, C_FPTOSI, C_ZEXT, C_FPEXT, C_FPTRUNC, C_SPLAT, C_INTTOPTR, C_PTRTOINT };
static const Cast casts[] = {
    {"sitofp", TI, TF}, {"fptosi", TF, TI}, {"zext", TB, TI}, {"fpext", TF32, TF}, {"fptrunc", TF, TF32},
    {"splat", TF32, TV8}, {"inttoptr", TI, TP}, {"ptrtoint", TP, TI}, {0, 0, 0}};

static u32 parse_str_lit(void) {
  ws();
  u32 s = pos;
  if (peek() != '"') fail("syntax", s, s, "\"string\"");
  pos++;
  while (pos < srclen && src[pos] != '"') {
    if (src[pos] == '\n') fail("bad_literal", s, pos, "string on one line");
    if (src[pos] == '\\') {
      pos++;
      if (pos >= srclen || !strchr("nt0\\\"", src[pos])) fail("bad_literal", pos - 1, pos + 1, "escape \\n \\t \\0 \\\\ \\\"");
    }
    pos++;
  }
  if (pos >= srclen) fail("bad_literal", s, pos, "closing \"");
  pos++;
  u32 l = new_label();
  limit(npstrs, MAX_PSTRS, "strings");
  pstrs[npstrs++] = (Pstr){.label = l, .s = s + 1, .e = pos - 1};
  return l;
}

static u32 spv_blob_label = NONE;
static void parse_def(void) {
  u32 s = pos;
  pos++;
  Str n = ident("value name");
  expect(':');
  u8 t = parse_type();
  u32 te = pos;
  expect('=');
  Str op = ident("op");
  Ins x = mk(O_BIN, t);
  u8 rt;
  int is_const = 0;
  u64 const_bits = 0;
  if (str_is(op, "call") || str_is(op, "icall")) {
    x = parse_call(t, s, str_is(op, "icall"));
    rt = t;
    if (t == TV) fail("type_mismatch", s, te, "non-void result; use bare call for void");
  } else if (str_is(op, "spawn")) {
    Str fnm = ident("fn name");
    x = mk(O_SPAWN, TI);
    x.aux = fn_get(fnm);
    Opnd o[3];
    for (int k = 0; k < 3; k++) { expect(','); o[k] = operand(); need(o[k], TP); }
    x.a = o[0].id;
    x.b = o[1].id;
    x.c = o[2].id;
    limit(ncrefs, MAX_CREFS, "call sites");
    crefs[ncrefs++] = (Ref){.target = x.aux, .caller = cur_fn, .na = 1, .at = {TP}, .ret = TV, .s = fnm.s, .e = fnm.s + fnm.n};
    rt = TI;
  } else if (str_is(op, "fnaddr")) {
    x = mk(O_FNADDR, TP);
    x.aux = fn_get(ident("fn name"));
    rt = TP;
  } else if (str_is(op, "syscall")) {
    x = mk(O_SYS, TI);
    x.xa = nxargs;
    do {
      Opnd o = operand();
      if (o.type != TI && o.type != TP) fail("type_mismatch", o.s, o.e, "i64|ptr");
      if (x.nx == 7) fail("too_many_args", o.s, o.e, "syscall nr + <=6 args");
      xpush(o.id);
      x.nx++;
    } while (accept(','));
    rt = TI;
  } else if (str_is(op, "alloca")) {
    ws();
    u64 bytes;
    if (isid0(peek())) bytes = soa_need()->size;
    else {
      Opnd o = operand();
      need(o, TI);
      bytes = vals[o.id].bits;
      if ((i64)bytes <= 0) fail("bad_literal", o.s, o.e, "positive i64 literal");
    }
    if (bytes + alloca_cur > (1u << 30)) fail("alloca_too_big", s, pos, "<=1 GiB of alloca per fn; use mmap");
    x = mk(O_ALLOCA, TP);
    x.aux = alloca_cur;
    alloca_cur += (u32)bytes + 63;
    rt = TP;
  } else if (str_is(op, "sizeof")) {
    is_const = 1;
    const_bits = soa_need()->size;
    rt = TI;
  } else if (str_is(op, "field")) {
    Soa *S = soa_need();
    expect('.');
    Str f = ident("field name");
    u32 k = 0;
    while (k < S->nf && !str_eq(S->fname[k], f)) k++;
    if (k == S->nf) fail("undef_field", f.s, f.s + f.n, "field of this soa");
    expect(',');
    Opnd p = operand();
    need(p, TP);
    x = mk(O_PTRADD, TP);
    x.a = p.id;
    x.b = const_val(TI, S->foff[k]);
    rt = TP;
  } else if (str_is(op, "global_id")) {
    Opnd d = operand();
    need(d, TI);
    if (!vals[d.id].isconst || vals[d.id].bits > 2) fail("bad_literal", d.s, d.e, "global_id 0:i64 | 1:i64 | 2:i64");
    x = mk(O_GID, TI);
    x.aux = (u32)vals[d.id].bits;
    rt = TI;
  } else if (str_is(op, "spirv_module")) {
    x = mk(O_STR, TP);
    if (spv_blob_label == NONE) spv_blob_label = new_label();
    x.aux = spv_blob_label;
    rt = TP;
  } else if (str_is(op, "str")) {
    x = mk(O_STR, TP);
    x.aux = parse_str_lit();
    rt = TP;
  } else {
    expect('.');
    u8 sfx = parse_type();
    Opnd a = operand();
    int ci = 0;
    while (casts[ci].name && !str_is(op, casts[ci].name)) ci++;
    x.t = sfx;
    x.a = a.id;
    int ai = str_is(op, "atomic_add") ? A_ADD : str_is(op, "atomic_cas") ? A_CAS : str_is(op, "atomic_load") ? A_LOAD : -1;
    if (ai >= 0) {
      if (sfx != TI) fail("bad_op_type", op.s, pos, "atomic ops are i64 only");
      need(a, TP);
      x.op = O_ATOM;
      x.sub = (u8)ai;
      if (ai != A_LOAD) { expect(','); Opnd b = operand(); need(b, TI); x.b = b.id; }
      if (ai == A_CAS) { expect(','); Opnd c = operand(); need(c, TI); x.c = c.id; }
      rt = TI;
    } else if (casts[ci].name) {
      if (sfx != casts[ci].to) fail("bad_op_type", op.s, pos, tname[casts[ci].to]);
      need(a, casts[ci].from);
      x.op = O_CAST;
      x.sub = (u8)ci;
      rt = sfx;
    } else if (mem_mode(op, 1) != 0xFF) {
      x.op = O_LOAD;
      x.sub = mem_mode(op, 1);
      need(a, TP);
      if (sfx == TV || (x.sub == M_UNALIGNED && sfx != TV8) || (x.sub >= M_W8 && sfx != TI))
        fail("bad_op_type", op.s, pos, "load.{i64|f64|f32|ptr|bool|f32x8} | loadu.f32x8 | load8.i64 | load32.i64");
      rt = sfx;
    } else if (str_is(op, "ptradd")) {
      if (sfx != TP) fail("bad_op_type", op.s, pos, "ptradd.ptr");
      need(a, TP);
      expect(',');
      Opnd b = operand();
      need(b, TI);
      x.op = O_PTRADD;
      x.b = b.id;
      rt = TP;
    } else if (str_is(op, "fma")) {
      if (!isvec(sfx)) fail("bad_op_type", op.s, pos, "fma.{f64|f32|f32x8}");
      expect(',');
      Opnd b = operand();
      expect(',');
      Opnd c = operand();
      need(a, sfx);
      need(b, sfx);
      need(c, sfx);
      x.op = O_FMA;
      x.b = b.id;
      x.c = c.id;
      rt = sfx;
    } else {
      expect(',');
      Opnd b = operand();
      need(a, sfx);
      need(b, sfx);
      x.b = b.id;
      int ci2 = str_idx(op, cmp_ops), bi = str_idx(op, int_bin);
      int ok = ci2 >= 0 ? (sfx == TI || sfx == TF || ((sfx == TB || sfx == TP) && ci2 < 2))
                        : bi >= 0 && ((sfx == TI) || (sfx == TB && bi >= 5 && bi <= 7) || (isvec(sfx) && bi < 4));
      if (!ok) fail("bad_op_type", op.s, pos, "op not defined for this type");
      if (ci2 >= 0) { x.op = O_CMP; x.sub = (u8)ci2; rt = TB; }
      else { x.op = O_BIN; x.sub = (u8)bi; rt = sfx; }
    }
  }
  if (rt != t) fail("type_mismatch", s, te, tname[rt]);
  u32 id = val_def(n, t);
  if (is_const) { vals[id].isconst = 1; vals[id].bits = const_bits; return; }
  x.dst = id;
  push_ins(x);
}

static u32 succs(u32 b, u32 *o) {
  Ins *t = &ins[blks[b].last - 1];
  if (t->op == O_BR) { o[0] = edges[t->aux].blk; return 1; }
  if (t->op == O_BRC) { o[0] = edges[t->aux].blk; o[1] = edges[t->aux2].blk; return 2; }
  return 0;
}

static u32 uses_of(Ins *x, u32 *o) {
  u32 n = 0;
  if (x->a != NONE) o[n++] = x->a;
  if (x->b != NONE) o[n++] = x->b;
  if (x->c != NONE) o[n++] = x->c;
  if (x->op == O_CALL || x->op == O_SYS || x->op == O_ICALL) for (u32 j = 0; j < x->nx; j++) o[n++] = xargs[x->xa + j];
  if (x->op == O_BR || x->op == O_BRC) {
    Edge *E = &edges[x->aux];
    for (u32 j = 0; j < E->na; j++) o[n++] = xargs[E->xa + j];
  }
  if (x->op == O_BRC) {
    Edge *E = &edges[x->aux2];
    for (u32 j = 0; j < E->na; j++) o[n++] = xargs[E->xa + j];
  }
  return n;
}

static void emit_int_bin(u8 op) {
  static const u8 codes[] = {0x01, 0x29, 0, 0, 0, 0x21, 0x09, 0x31};
  if (op == 2) { emitn("\x48\x0F\xAF\xC1", 4); return; }
  if (op == 3 || op == 4) { emitn("\x48\x99\x48\xF7\xF9", 5); if (op == 4) emitn("\x48\x89\xD0", 3); return; }
  if (op < 8) { emit8(0x48); emit8(codes[op]); emit8(0xC8); return; }
  emit8(0x48); emit8(0xD3);
  emit8(op == 8 ? 0xE0 : op == 9 ? 0xE8 : 0xF8);
}

static void emit_jump(u32 e, u32 next) {
  Edge *E = &edges[e];
  u32 d[MAXP], sv[MAXP];
  for (u32 j = 0; j < E->na; j++) { d[j] = blks[E->blk].params[j]; sv[j] = xargs[E->xa + j]; }
  par_move(d, sv, E->na);
  if (E->blk != next) jmp(blks[E->blk].label);
}

static void emit_epilogue(void) {
  if (!cur_csave) { emit8(0xC9); emit8(0xC3); return; }
  emitn("\x48\x8D\xA5", 3);
  emit32((u32)-(i32)cur_csave);
  for (int i = 4; i >= 0; i--) if (cur_csmask & (1u << i)) pop_r(pool_callee[i]);
  emit8(0x5D);
  emit8(0xC3);
}

static u8 cmp_flags(Ins *x) {
  if (x->t == TF) {
    int swap = x->sub == 2 || x->sub == 3;
    vload(swap ? 1 : 0, x->a);
    vload(swap ? 0 : 1, x->b);
    vex(0, 0, 0, 1, 1, 0, 0); emit8(0x2E); emit8(0xC1);
    return x->sub == 2 || x->sub == 4 ? 0x7 : 0x3;
  }
  static const u8 cc[] = {0x4, 0x5, 0xC, 0xE, 0xF, 0xD};
  u8 ra = RAX;
  if (!vals[x->a].isconst && vals[x->a].reg >= 0) ra = (u8)vals[x->a].reg; else gload(RAX, x->a);
  alu(0x39, 7, 0, ra, x->b);
  return cc[x->sub];
}

static void emit_ins(Ins *x, u32 next, Fn *F, Ins *prev) {
  limit(out.len + 4096, MAX_OUT, "output bytes");
  switch (x->op) {
  case O_BIN:
    if (isvec(x->t)) {
      static const u8 codes[] = {0x58, 0x5C, 0x59, 0x5E};
      vload(0, x->a);
      vload(1, x->b);
      vex(0, 0, x->t == TV8, vpp(x->t), 1, 0, 0);
      emit8(codes[x->sub]);
      emit8(0xC1);
      vstore(x->dst, 0);
    } else if (x->sub <= 2 || (x->sub >= 5 && x->sub <= 7)) {
      static const u8 opc[] = {0x01, 0x29, 0, 0, 0, 0x21, 0x09, 0x31}, dig[] = {0, 5, 0, 0, 0, 4, 1, 6};
      u32 a = x->a, b = x->b;
      Val *Dv = &vals[x->dst];
      u8 d = Dv->reg >= 0 ? (u8)Dv->reg : RAX;
      if (!vals[b].isconst && vals[b].reg == d) {
        if (x->sub != 1) { u32 t = a; a = b; b = t; } else d = RAX;
      }
      gload(d, a);
      alu(opc[x->sub], dig[x->sub], x->sub == 2, d, b);
      if (Dv->reg != d) gstore(x->dst, d);
    } else {
      gload(RAX, x->a);
      gload(RCX, x->b);
      emit_int_bin(x->sub);
      gstore(x->dst, RAX);
    }
    break;
  case O_CMP:
    if (x->fuse) break;
    if (x->t == TF && x->sub < 2) {
      vload(0, x->a);
      vload(1, x->b);
      vex(0, 0, 0, 1, 1, 0, 0); emit8(0x2E); emit8(0xC1);
      if (x->sub == 0) emitn("\x0F\x94\xC0\x0F\x9B\xC1\x20\xC8", 8);
      else emitn("\x0F\x95\xC0\x0F\x9A\xC1\x08\xC8", 8);
    } else setcc((u8)(0x90 | cmp_flags(x)));
    movzx_eax_al();
    gstore(x->dst, RAX);
    break;
  case O_CAST:
    switch (x->sub) {
    case C_SITOFP: gload(RAX, x->a); vex(1, 0, 0, 3, 1, 0, 0); emitn("\x2A\xC0", 2); break;
    case C_FPTOSI: vload(0, x->a); vex(1, 0, 0, 3, 1, 0, 0); emitn("\x2C\xC0", 2); break;
    case C_FPEXT: vload(0, x->a); vex(0, 0, 0, 2, 1, 0, 0); emitn("\x5A\xC0", 2); break;
    case C_FPTRUNC: vload(0, x->a); vex(0, 0, 0, 3, 1, 0, 0); emitn("\x5A\xC0", 2); break;
    case C_SPLAT: vload(0, x->a); vex(0, 0, 1, 1, 2, 0, 0); emitn("\x18\xC0", 2); break;
    default: gload(RAX, x->a); break;
    }
    valstore(x->dst);
    break;
  case O_FMA:
    vload(1, x->a);
    vload(2, x->b);
    vload(0, x->c);
    vex(x->t == TF, 1, x->t == TV8, 1, 2, 0, 0);
    emit8(x->t == TV8 ? 0xB8 : 0xB9);
    emit8(0xC2);
    vstore(x->dst, 0);
    break;
  case O_LOAD:
    gload(RCX, x->a);
    if (x->t == TV8) vmem(x->sub ? 0x10 : 0x28, x->t, 0, 1, 0);
    else if (isvec(x->t)) vmem(0x10, x->t, 0, 1, 0);
    else if (x->sub == M_W8) emitn("\x0F\xB6\x01", 3);
    else if (x->sub == M_W32) emitn("\x8B\x01", 2);
    else emitn("\x48\x8B\x01", 3);
    valstore(x->dst);
    break;
  case O_STORE:
    gload(RCX, x->a);
    valload(x->b);
    if (x->t == TV8) vmem(x->sub ? 0x11 : 0x29, x->t, 0, 1, 0);
    else if (isvec(x->t)) vmem(0x11, x->t, 0, 1, 0);
    else if (x->sub == M_W8) emitn("\x88\x01", 2);
    else if (x->sub == M_W32) emitn("\x89\x01", 2);
    else emitn("\x48\x89\x01", 3);
    break;
  case O_PTRADD:
    gload(RAX, x->a);
    if (vals[x->b].isconst && (i64)vals[x->b].bits == (i64)(i32)vals[x->b].bits) {
      if (vals[x->b].bits) { emitn("\x48\x05", 2); emit32((u32)vals[x->b].bits); }
    } else {
      gload(RCX, x->b);
      emitn("\x48\x01\xC8", 3);
    }
    gstore(x->dst, RAX);
    break;
  case O_CALL: {
    u8 ni = 0, nv = 0;
    for (u32 j = 0; j < x->nx; j++) {
      u32 v = xargs[x->xa + j];
      if (isvec(vals[v].type)) vload(nv++, v); else gload(int_arg_regs[ni++], v);
    }
    call_l(fns[x->aux].label);
    if (x->dst != NONE) valstore(x->dst);
    break;
  }
  case O_ICALL: {
    u8 ni = 0, nv = 0;
    for (u32 j = 0; j < x->nx; j++) {
      u32 v = xargs[x->xa + j];
      if (isvec(vals[v].type)) vload(nv++, v); else gload(int_arg_regs[ni++], v);
    }
    gload(R11, x->a);
    emitn("\x41\xFF\xD3", 3);
    if (x->dst != NONE) valstore(x->dst);
    break;
  }
  case O_SPAWN:
    gload(RSI, x->a);
    emitn("\x48\x83\xEE\x10\x48\x8D\x05", 7);
    rel32(fns[x->aux].label);
    emitn("\x48\x89\x06", 3);
    gload(RAX, x->b);
    emitn("\x48\x89\x46\x08", 4);
    gload(R10, x->c);
    mov_rr(RDX, R10);
    movimm(RDI, 0x350F00);
    movimm(RAX, 56);
    emitn("\x0F\x05\x48\x85\xC0\x75\x0F", 7);
    emitn("\x31\xED\x58\x5F\xFF\xD0\xB8\x3C\x00\x00\x00\x31\xFF\x0F\x05", 15);
    gstore(x->dst, RAX);
    break;
  case O_FNADDR:
    emitn("\x48\x8D\x05", 3);
    rel32(fns[x->aux].label);
    gstore(x->dst, RAX);
    break;
  case O_ATOM:
    gload(RCX, x->a);
    if (x->sub == A_ADD) { gload(RAX, x->b); emitn("\xF0\x48\x0F\xC1\x01", 5); }
    else if (x->sub == A_CAS) { gload(RDX, x->c); gload(RAX, x->b); emitn("\xF0\x48\x0F\xB1\x11", 5); }
    else if (x->sub == A_LOAD) emitn("\x48\x8B\x01", 3);
    else { gload(RAX, x->b); emitn("\x48\x87\x01", 3); break; }
    gstore(x->dst, RAX);
    break;
  case O_FENCE:
    emitn("\x0F\xAE\xF0", 3);
    break;
  case O_TRAP:
    movimm(RAX, 1);
    movimm(RDI, 2);
    emitn("\x48\x8D\x35", 3);
    rel32(x->aux);
    movimm(RDX, x->aux2);
    emitn("\x0F\x05", 2);
    movimm(RAX, 231);
    movimm(RDI, 134);
    emitn("\x0F\x05", 2);
    break;
  case O_SYS:
    for (u32 j = 0; j < x->nx; j++) gload(sys_regs[j], xargs[x->xa + j]);
    emit8(0x0F); emit8(0x05);
    gstore(x->dst, RAX);
    break;
  case O_ALLOCA:
    emitn("\x48\x8D\x84\x24", 4);
    emit32(x->aux + 63);
    emitn("\x48\x83\xE0\xC0", 4);
    gstore(x->dst, RAX);
    break;
  case O_STR:
    emitn("\x48\x8D\x05", 3);
    rel32(x->aux);
    gstore(x->dst, RAX);
    break;
  case O_BR:
    emit_jump(x->aux, next);
    break;
  case O_BRC: {
    Edge *A = &edges[x->aux], *B = &edges[x->aux2];
    u8 c = 0x5;
    if (prev && prev->fuse) c = cmp_flags(prev);
    else { gload(RAX, x->a); emitn("\x48\x85\xC0", 3); }
    if (!A->na && !B->na) {
      if (A->blk == next) jcc(c ^ 1, blks[B->blk].label);
      else { jcc(c, blks[A->blk].label); if (B->blk != next) jmp(blks[B->blk].label); }
    } else {
      u32 lf = new_label();
      jcc(c ^ 1, lf);
      emit_jump(x->aux, NONE);
      bind(lf);
      emit_jump(x->aux2, next);
    }
    break;
  }
  case O_RET:
    if (x->a != NONE) valload(x->a);
    (void)F;
    emit_epilogue();
    break;
  }
}

#define BIT(set, v) ((set)[(v) >> 6] >> ((v) & 63) & 1)
#define SETBIT(set, v) ((set)[(v) >> 6] |= 1ull << ((v) & 63))

static u32 entry_blk;

static void emit_fn(Fn *F, u32 *pids) {
  u64 t_start = now_ns();
  total_ins += nins;
  u64 mark = arena_top;
  u32 nb = nblks, s2[2];
  u32 *rpo = arena_zalloc(4ull * nb), *post = arena_zalloc(4ull * nb), *stk = arena_zalloc(4ull * nb);
  u8 *seen = arena_zalloc(nb), *it = arena_zalloc(nb);
  u32 nr = 0, sp = 0;
  stk[sp++] = entry_blk;
  seen[entry_blk] = 1;
  while (sp) {
    u32 b = stk[sp - 1], ns = succs(b, s2);
    if (it[b] < ns) {
      u32 nx = s2[ns - 1 - it[b]++];
      if (!seen[nx]) { seen[nx] = 1; stk[sp++] = nx; }
    } else { post[nr++] = b; sp--; }
  }
  for (u32 i = 0; i < nr; i++) rpo[i] = post[nr - 1 - i];

  u32 *hdr = arena_zalloc(4ull * nb), *bend = arena_zalloc(4ull * nb);
  u32 *ipos = arena_zalloc(4ull * nins + 4), *calls = arena_zalloc(4ull * nins + 4);
  u32 ncalls = 0, p = 0, us[64];
  for (u32 k = 0; k < nr; k++) {
    Blk *B = &blks[rpo[k]];
    hdr[rpo[k]] = p;
    p += 2;
    for (u32 i = B->first; i < B->last; i++) {
      ipos[i] = p;
      if (is_call(ins[i].op)) calls[ncalls++] = p;
      p += 2;
    }
    bend[rpo[k]] = p - 2;
  }

  u32 W = (nvals + 63) / 64;
  u32 *nuse = arena_zalloc(4ull * nvals + 4);
  u64 *lin = arena_zalloc(8ull * nb * W), *lout = arena_zalloc(8ull * nb * W);
  u64 *use = arena_zalloc(8ull * nb * W), *def = arena_zalloc(8ull * nb * W);
  for (u32 i = 0; i < F->np; i++) { SETBIT(def + (u64)entry_blk * W, pids[i]); vals[pids[i]].live = 1; vals[pids[i]].start = vals[pids[i]].end = 0; }
  for (u32 k = 0; k < nr; k++) {
    u32 b = rpo[k];
    Blk *B = &blks[b];
    u64 *U = use + (u64)b * W, *D = def + (u64)b * W;
    for (u32 j = 0; j < B->np; j++) {
      Val *V = &vals[B->params[j]];
      SETBIT(D, B->params[j]);
      V->live = 1;
      V->start = V->end = hdr[b];
    }
    for (u32 i = B->first; i < B->last; i++) {
      u32 n = uses_of(&ins[i], us);
      for (u32 j = 0; j < n; j++) {
        Val *V = &vals[us[j]];
        if (V->isconst) continue;
        if (!BIT(D, us[j])) SETBIT(U, us[j]);
        if (ipos[i] > V->end) V->end = ipos[i];
        nuse[us[j]]++;
      }
      if (ins[i].dst != NONE) {
        Val *V = &vals[ins[i].dst];
        SETBIT(D, ins[i].dst);
        V->live = 1;
        V->start = V->end = ipos[i] + is_call(ins[i].op);
      }
    }
  }
  for (int changed = 1; changed;) {
    changed = 0;
    for (u32 k = nr; k-- > 0;) {
      u32 b = rpo[k], ns = succs(b, s2);
      for (u32 w = 0; w < W; w++) {
        u64 o = 0;
        for (u32 j = 0; j < ns; j++) o |= lin[(u64)s2[j] * W + w];
        u64 nv = use[(u64)b * W + w] | (o & ~def[(u64)b * W + w]);
        if (nv != lin[(u64)b * W + w]) changed = 1;
        lin[(u64)b * W + w] = nv;
        lout[(u64)b * W + w] = o;
      }
    }
  }
  for (u32 w = 0; w < W; w++)
    if (lin[(u64)entry_blk * W + w]) {
      Val *V = &vals[w * 64 + (u32)__builtin_ctzll(lin[(u64)entry_blk * W + w])];
      fail("use_not_dominated", V->name.s - 1, V->name.s + V->name.n, "def on every path from entry");
    }
  for (u32 k = 0; k < nr; k++) {
    u32 b = rpo[k];
    for (u32 w = 0; w < W; w++) {
      for (u64 m = lout[(u64)b * W + w]; m; m &= m - 1) { Val *V = &vals[w * 64 + (u32)__builtin_ctzll(m)]; if (bend[b] > V->end) V->end = bend[b]; }
      for (u64 m = lin[(u64)b * W + w]; m; m &= m - 1) { Val *V = &vals[w * 64 + (u32)__builtin_ctzll(m)]; if (hdr[b] > V->end) V->end = hdr[b]; }
    }
  }

  for (u32 k = 0; k < nr; k++) {
    Blk *B = &blks[rpo[k]];
    for (u32 i = B->first; i + 1 < B->last; i++) {
      Ins *c = &ins[i], *br = &ins[i + 1];
      c->fuse = c->op == O_CMP && br->op == O_BRC && br->a == c->dst && nuse[c->dst] == 1 && !(c->t == TF && c->sub < 2);
    }
  }
  i64 until[16], vuntil[16];
  for (int r = 0; r < 16; r++) until[r] = vuntil[r] = -1;
  u32 spill = 0, csmask = 0, ci = 0;
  u32 *order = arena_zalloc(4ull * nvals + 4), no = 0;
  for (u32 i = 0; i < F->np; i++) order[no++] = pids[i];
  for (u32 k = 0; k < nr; k++) {
    Blk *B = &blks[rpo[k]];
    for (u32 j = 0; j < B->np; j++) order[no++] = B->params[j];
    for (u32 i = B->first; i < B->last; i++) if (ins[i].dst != NONE && !ins[i].fuse) order[no++] = ins[i].dst;
  }
  for (u32 q = 0; q < no; q++) {
    Val *V = &vals[order[q]];
    while (ci < ncalls && calls[ci] < V->start) ci++;
    int touch = ci < ncalls && calls[ci] <= V->end;
    V->reg = -1;
    if (isvec(V->type)) {
      if (!touch) for (int r = 8; r < 16; r++) if (vuntil[r] < (i64)V->start) { V->reg = r; vuntil[r] = V->end; break; }
    } else {
      if (!touch) for (int i = 0; i < 5 && V->reg < 0; i++) if (until[pool_caller[i]] < (i64)V->start) V->reg = pool_caller[i];
      for (int i = 0; i < 5 && V->reg < 0; i++)
        if (until[pool_callee[i]] < (i64)V->start) { V->reg = pool_callee[i]; csmask |= 1u << i; }
      if (V->reg >= 0) until[V->reg] = V->end;
    }
    if (V->reg < 0) { spill += V->type == TV8 ? 32 : 8; V->off = spill; }
  }
  u64 t_alloc = now_ns();
  ph[PH_ANALYZE] += t_alloc - t_start;
  tmpg = nvals;
  tmpv = nvals + 1;
  vals[tmpg] = (Val){.type = TI, .reg = RAX};
  vals[tmpv] = (Val){.type = TV8, .reg = 0};
  u32 ncs = (u32)__builtin_popcount(csmask);
  cur_csave = 8 * ncs;
  cur_csmask = csmask;

  F->off = out.len;
  bind(F->label);
  emitn("\x55\x48\x89\xE5", 4);
  for (int i = 0; i < 5; i++) if (csmask & (1u << i)) push_r(pool_callee[i]);
  u32 cs = 8 * ncs;
  u32 frame = ((cs + spill + alloca_cur + 15) & ~15u) - cs;
  if (frame) { emitn("\x48\x81\xEC", 3); emit32(frame); }
  u8 ni = 0, nv = 0;
  for (u32 i = 0; i < F->np; i++) if (!isvec(F->pt[i])) push_r(int_arg_regs[ni++]);
  for (u32 i = F->np; i-- > 0;) if (!isvec(F->pt[i])) { emit8(0x58); gstore(pids[i], RAX); }
  for (u32 i = 0; i < F->np; i++) if (isvec(F->pt[i])) vstore(pids[i], nv++);
  for (u32 k = 0; k < nr; k++) {
    Blk *B = &blks[rpo[k]];
    bind(B->label);
    u32 next = k + 1 < nr ? rpo[k + 1] : NONE;
    for (u32 i = B->first; i < B->last; i++) emit_ins(&ins[i], next, F, i > B->first ? &ins[i - 1] : 0);
  }
  F->size = out.len - F->off;
  arena_top = mark;
  ph[PH_CODEGEN] += now_ns() - t_alloc;
}

enum { SB_CAP, SB_EXT, SB_MEM, SB_ENTRY, SB_EXEC, SB_DEC, SB_TYPES, SB_FNS, NSB };
#define SPV_WORDS (1u << 22)
typedef struct { u32 *w; u32 n; } SBuf;
static SBuf sb[NSB];
static u32 spv_next = 1, nkernels;
static u32 st_void, st_fn, st_bool, st_u64, st_u32, st_f32, st_f64, st_v3, st_pin, st_gid, st_glsl, st_true, st_false;
static u32 st_psb[NTYPES], st_pcp[NTYPES];
typedef struct { u32 type, lo, hi, id; } SConst;
static SConst *sconsts;
static u32 nsconsts;

static void sw(int b, u32 w) { limit(sb[b].n, SPV_WORDS, "spirv words"); sb[b].w[sb[b].n++] = w; }
static void sop(int b, u32 op, u32 nwords) { sw(b, (nwords << 16) | op); }
static u32 sid(void) { return spv_next++; }
static void sstr(int b, const char *str, u32 len) {
  for (u32 i = 0; i < len / 4 + 1; i++) {
    u32 w = 0;
    for (u32 k = 0; k < 4; k++) if (i * 4 + k < len) w |= (u32)(u8)str[i * 4 + k] << (8 * k);
    sw(b, w);
  }
}
static u32 sty(u8 t) { return t == TB ? st_bool : t == TF ? st_f64 : t == TF32 ? st_f32 : st_u64; }
static u32 sconst_raw(u32 type, u32 lo, u32 hi, int two) {
  for (u32 i = 0; i < nsconsts; i++) if (sconsts[i].type == type && sconsts[i].lo == lo && sconsts[i].hi == hi) return sconsts[i].id;
  limit(nsconsts, 1u << 16, "spirv constants");
  u32 id = sid();
  sop(SB_TYPES, 43, two ? 5 : 4); sw(SB_TYPES, type); sw(SB_TYPES, id); sw(SB_TYPES, lo); if (two) sw(SB_TYPES, hi);
  sconsts[nsconsts++] = (SConst){type, lo, hi, id};
  return id;
}
static u32 sconst(u8 t, u64 bits) {
  if (t == TB) return bits ? st_true : st_false;
  return sconst_raw(sty(t), (u32)bits, (u32)(bits >> 32), t != TF32);
}
static u32 sptr(u32 *cache, u32 sc, u8 t) {
  if (cache[t]) return cache[t];
  u32 id = sid();
  sop(SB_TYPES, 32, 4); sw(SB_TYPES, id); sw(SB_TYPES, sc); sw(SB_TYPES, sty(t));
  return cache[t] = id;
}
static void spv_init(void) {
  for (int i = 0; i < NSB; i++) sb[i].w = arena_alloc(4ull * SPV_WORDS, 64);
  sconsts = arena_alloc(sizeof(SConst) << 16, 64);
  static const u32 caps[] = {1, 11, 10, 5347};
  for (int i = 0; i < 4; i++) { sop(SB_CAP, 17, 2); sw(SB_CAP, caps[i]); }
  st_glsl = sid();
  sop(SB_EXT, 11, 2 + 4); sw(SB_EXT, st_glsl); sstr(SB_EXT, "GLSL.std.450", 12);
  sop(SB_MEM, 14, 3); sw(SB_MEM, 5348); sw(SB_MEM, 1);
  st_void = sid(); sop(SB_TYPES, 19, 2); sw(SB_TYPES, st_void);
  st_fn = sid(); sop(SB_TYPES, 33, 3); sw(SB_TYPES, st_fn); sw(SB_TYPES, st_void);
  st_bool = sid(); sop(SB_TYPES, 20, 2); sw(SB_TYPES, st_bool);
  st_u64 = sid(); sop(SB_TYPES, 21, 4); sw(SB_TYPES, st_u64); sw(SB_TYPES, 64); sw(SB_TYPES, 0);
  st_u32 = sid(); sop(SB_TYPES, 21, 4); sw(SB_TYPES, st_u32); sw(SB_TYPES, 32); sw(SB_TYPES, 0);
  st_f32 = sid(); sop(SB_TYPES, 22, 3); sw(SB_TYPES, st_f32); sw(SB_TYPES, 32);
  st_f64 = sid(); sop(SB_TYPES, 22, 3); sw(SB_TYPES, st_f64); sw(SB_TYPES, 64);
  st_v3 = sid(); sop(SB_TYPES, 23, 4); sw(SB_TYPES, st_v3); sw(SB_TYPES, st_u32); sw(SB_TYPES, 3);
  st_pin = sid(); sop(SB_TYPES, 32, 4); sw(SB_TYPES, st_pin); sw(SB_TYPES, 1); sw(SB_TYPES, st_v3);
  st_gid = sid(); sop(SB_TYPES, 59, 4); sw(SB_TYPES, st_pin); sw(SB_TYPES, st_gid); sw(SB_TYPES, 1);
  st_true = sid(); sop(SB_TYPES, 41, 3); sw(SB_TYPES, st_bool); sw(SB_TYPES, st_true);
  st_false = sid(); sop(SB_TYPES, 42, 3); sw(SB_TYPES, st_bool); sw(SB_TYPES, st_false);
  sop(SB_DEC, 71, 4); sw(SB_DEC, st_gid); sw(SB_DEC, 11); sw(SB_DEC, 28);
}

static u32 *dom_tree(u32 n, u32 root, u32 *soff, u32 *sadj, u32 *poff, u32 *padj, u32 *rnum) {
  u32 *idom = arena_alloc(4ull * n, 64), *order = arena_alloc(4ull * n, 64), *stk = arena_alloc(4ull * n, 64);
  u32 *it = arena_zalloc(4ull * n), no = 0, sp = 0;
  for (u32 i = 0; i < n; i++) { idom[i] = NONE; rnum[i] = NONE; }
  u8 *seen = arena_zalloc(n);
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
        u32 p = padj[j];
        if (idom[p] == NONE) continue;
        if (nd == NONE) { nd = p; continue; }
        u32 x = p, y = nd;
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

static void kfail(Fn *F, const char *why) { fail("kernel_cfg", F->name.s, F->name.s + F->name.n, why); }

static void emit_spirv_fn(Fn *F, u32 *pids) {
  if (!st_void) spv_init();
  u64 mark = arena_top;
  u32 nb = nblks, n = nb + 1, VX = nb, s2[2];
  u32 *soff = arena_zalloc(4ull * (n + 1)), *poff = arena_zalloc(4ull * (n + 1));
  u32 *sadj = arena_alloc(8ull * n + 4, 64), *padj = arena_alloc(8ull * n + 4, 64);
  u32 *rsoff = arena_zalloc(4ull * (n + 1)), *rpoff = arena_zalloc(4ull * (n + 1));
  u32 *rsadj = arena_alloc(12ull * n + 4, 64), *rpadj = arena_alloc(12ull * n + 4, 64);
  u32 *fill = arena_zalloc(4ull * (n + 1));
  for (u32 b = 0; b < nb; b++) {
    u32 ns = succs(b, s2);
    if (ns == 2 && s2[0] == s2[1]) kfail(F, "both targets of a conditional branch are the same block");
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
  u32 *rnum = arena_alloc(4ull * n, 64), *prnum = arena_alloc(4ull * n, 64);
  u32 *idom = dom_tree(nb, entry_blk, soff, sadj, poff, padj, rnum);
  u32 *ipdom = dom_tree(n, VX, rsoff, rsadj, rpoff, rpadj, prnum);
  u32 nr = 0, *rpo = arena_alloc(4ull * nb, 64);
  for (u32 b = 0; b < nb; b++) if (rnum[b] != NONE) nr++;
  for (u32 b = 0; b < nb; b++) if (rnum[b] != NONE) rpo[rnum[b]] = b;
  u32 *dblk = arena_alloc(4ull * nvals + 4, 64);
  for (u32 v = 0; v < nvals; v++) dblk[v] = NONE;
  for (u32 i = 0; i < F->np; i++) dblk[pids[i]] = entry_blk;
  for (u32 b = 0; b < nb; b++) {
    for (u32 j = 0; j < blks[b].np; j++) dblk[blks[b].params[j]] = b;
    for (u32 i = blks[b].first; i < blks[b].last; i++) if (ins[i].dst != NONE) dblk[ins[i].dst] = b;
  }
  for (u32 k = 0; k < nr; k++) {
    u32 b = rpo[k];
    for (u32 i = blks[b].first; i < blks[b].last; i++) {
      u32 us[64], nu = uses_of(&ins[i], us);
      for (u32 j = 0; j < nu; j++) {
        Val *V = &vals[us[j]];
        if (V->isconst) continue;
        u32 db = dblk[us[j]];
        if (db == NONE || rnum[db] == NONE || !dominates(idom, entry_blk, db, b))
          fail("use_not_dominated", V->name.s - 1, V->name.s + V->name.n, "def on every path from entry");
      }
    }
  }

  u32 *lmerge = arena_alloc(4ull * nb, 64), *lcont = arena_alloc(4ull * nb, 64), *inner = arena_alloc(4ull * nb, 64);
  u32 *lsize = arena_zalloc(4ull * nb), *mark2 = arena_zalloc(4ull * nb), *stk = arena_alloc(4ull * nb, 64);
  u32 *smerge = arena_alloc(4ull * nb, 64), *mused = arena_zalloc(4ull * (nb + 1));
  for (u32 b = 0; b < nb; b++) { lmerge[b] = lcont[b] = inner[b] = smerge[b] = NONE; }
  for (u32 k = 0; k < nr; k++) {
    u32 h = rpo[k], latch = NONE, nl = 0;
    for (u32 j = poff[h]; j < poff[h + 1]; j++) {
      u32 p = padj[j];
      if (rnum[p] == NONE || rnum[p] < rnum[h]) continue;
      if (!dominates(idom, entry_blk, h, p)) kfail(F, "irreducible control flow");
      latch = p;
      nl++;
    }
    if (!nl) continue;
    if (nl > 1) kfail(F, "loop header with more than one back edge; use one latch block");
    u32 sp = 0, stamp = h + 1, size = 1;
    mark2[h] = stamp;
    if (mark2[latch] != stamp) { mark2[latch] = stamp; stk[sp++] = latch; size++; }
    while (sp) {
      u32 b = stk[--sp];
      for (u32 j = poff[b]; j < poff[b + 1]; j++) {
        u32 p = padj[j];
        if (rnum[p] != NONE && mark2[p] != stamp) { mark2[p] = stamp; stk[sp++] = p; size++; }
      }
    }
    u32 exitb = NONE;
    for (u32 b = 0; b < nb; b++) {
      if (mark2[b] != stamp) continue;
      for (u32 j = soff[b]; j < soff[b + 1]; j++)
        if (mark2[sadj[j]] != stamp) {
          if (exitb != NONE && exitb != sadj[j]) kfail(F, "loop with more than one exit block; route exits through one block");
          exitb = sadj[j];
        }
    }
    if (exitb == NONE) kfail(F, "loop without an exit");
    lmerge[h] = exitb;
    lcont[h] = latch;
    lsize[h] = size;
    if (mused[exitb]++) kfail(F, "block is the merge of two constructs; add a separate join block");
    for (u32 b = 0; b < nb; b++)
      if (mark2[b] == stamp && (inner[b] == NONE || lsize[inner[b]] > size)) inner[b] = h;
  }
  u32 unr = NONE;
  for (u32 k = 0; k < nr; k++) {
    u32 b = rpo[k];
    Ins *t = &ins[blks[b].last - 1];
    if (t->op != O_BRC || lmerge[b] != NONE) continue;
    u32 A = edges[t->aux].blk, B = edges[t->aux2].blk, L = inner[b];
    if (L != NONE && (A == lmerge[L] || B == lmerge[L] || A == lcont[L] || B == lcont[L] || A == L || B == L)) continue;
    u32 m = ipdom[b];
    if (m == VX || m == NONE) { unr = nb; m = nb; }
    else if (mused[m]++) kfail(F, "block is the merge of two constructs; add a separate join block");
    smerge[b] = m;
  }

  u32 *vid = arena_alloc(4ull * nvals + 4, 64), *lbl = arena_alloc(4ull * (nb + 1), 64);
  for (u32 v = 0; v < nvals; v++) vid[v] = vals[v].isconst ? NONE : sid();
  for (u32 b = 0; b <= nb; b++) lbl[b] = sid();
  u32 pcvar = 0, fnid = sid();
  if (F->np) {
    u32 st = sid();
    sop(SB_TYPES, 30, 2 + F->np); sw(SB_TYPES, st);
    for (u32 i = 0; i < F->np; i++) sw(SB_TYPES, sty(F->pt[i]));
    for (u32 i = 0; i < F->np; i++) { sop(SB_DEC, 72, 5); sw(SB_DEC, st); sw(SB_DEC, i); sw(SB_DEC, 35); sw(SB_DEC, 8 * i); }
    sop(SB_DEC, 71, 3); sw(SB_DEC, st); sw(SB_DEC, 2);
    u32 pt = sid();
    sop(SB_TYPES, 32, 4); sw(SB_TYPES, pt); sw(SB_TYPES, 9); sw(SB_TYPES, st);
    pcvar = sid();
    sop(SB_TYPES, 59, 4); sw(SB_TYPES, pt); sw(SB_TYPES, pcvar); sw(SB_TYPES, 9);
  }
  u32 nl = F->name.n, nw = nl / 4 + 1;
  sop(SB_ENTRY, 15, 3 + nw + 1 + (pcvar != 0)); sw(SB_ENTRY, 5); sw(SB_ENTRY, fnid); sstr(SB_ENTRY, src + F->name.s, nl); sw(SB_ENTRY, st_gid);
  if (pcvar) sw(SB_ENTRY, pcvar);
  sop(SB_EXEC, 16, 6); sw(SB_EXEC, fnid); sw(SB_EXEC, 17); sw(SB_EXEC, F->wg[0]); sw(SB_EXEC, F->wg[1]); sw(SB_EXEC, F->wg[2]);
  for (u32 i = 0; i < F->np; i++) sptr(st_pcp, 9, F->pt[i]);
  for (u32 k = 0; k < nr; k++) {
    Blk *B = &blks[rpo[k]];
    for (u32 i = B->first; i < B->last; i++) {
      Ins *x = &ins[i];
      if (x->op == O_LOAD || x->op == O_STORE) sptr(st_psb, 5349, x->t);
      u32 us[64], nu = uses_of(x, us);
      for (u32 j = 0; j < nu; j++) if (vals[us[j]].isconst) sconst(vals[us[j]].type, vals[us[j]].bits);
      if (x->op == O_CAST && x->sub == C_ZEXT) { sconst(TI, 0); sconst(TI, 1); }
      if (x->op == O_GID) sconst_raw(st_u32, 0, 0, 0);
    }
  }
  for (u32 i = 0; i < F->np; i++) sconst_raw(st_u32, i, 0, 0);
#define VOP(v) (vals[v].isconst ? sconst(vals[v].type, vals[v].bits) : vid[v])
#define F0 SB_FNS
  sop(F0, 54, 5); sw(F0, st_void); sw(F0, fnid); sw(F0, 0); sw(F0, st_fn);
  for (u32 k = 0; k < nr; k++) {
    u32 b = rpo[k];
    Blk *B = &blks[b];
    sop(F0, 248, 2); sw(F0, lbl[b]);
    for (u32 j = 0; j < B->np; j++) {
      u32 np = 0;
      for (u32 q = poff[b]; q < poff[b + 1]; q++) np += rnum[padj[q]] != NONE;
      sop(F0, 245, 3 + 2 * np); sw(F0, sty(B->pt[j])); sw(F0, vid[B->params[j]]);
      for (u32 q = poff[b]; q < poff[b + 1]; q++) {
        u32 p = padj[q];
        if (rnum[p] == NONE) continue;
        Ins *t = &ins[blks[p].last - 1];
        u32 e = edges[t->aux].blk == b ? t->aux : t->aux2;
        sw(F0, VOP(xargs[edges[e].xa + j]));
        sw(F0, lbl[p]);
      }
    }
    if (b == entry_blk)
      for (u32 i = 0; i < F->np; i++) {
        u32 ac = sid();
        sop(F0, 65, 5); sw(F0, st_pcp[F->pt[i]]); sw(F0, ac); sw(F0, pcvar); sw(F0, sconst_raw(st_u32, i, 0, 0));
        sop(F0, 61, 4); sw(F0, sty(F->pt[i])); sw(F0, vid[pids[i]]); sw(F0, ac);
      }
    for (u32 i = B->first; i < B->last; i++) {
      Ins *x = &ins[i];
      u32 d = x->dst != NONE ? vid[x->dst] : 0;
      switch (x->op) {
      case O_BIN: {
        static const u32 iop[] = {128, 130, 132, 135, 138, 199, 197, 198, 196, 194, 195};
        static const u32 bop[] = {0, 0, 0, 0, 0, 167, 166, 165};
        static const u32 fop[] = {129, 131, 133, 136};
        u32 op = x->t == TB ? bop[x->sub] : isvec(x->t) ? fop[x->sub] : iop[x->sub];
        sop(F0, op, 5); sw(F0, sty(x->t)); sw(F0, d); sw(F0, VOP(x->a)); sw(F0, VOP(x->b));
        break;
      }
      case O_CMP: {
        static const u32 iop[] = {170, 171, 177, 179, 173, 175}, fop[] = {180, 183, 184, 188, 186, 190}, bop[] = {164, 165};
        u32 op = x->t == TB ? bop[x->sub] : isvec(x->t) ? fop[x->sub] : iop[x->sub];
        sop(F0, op, 5); sw(F0, st_bool); sw(F0, d); sw(F0, VOP(x->a)); sw(F0, VOP(x->b));
        break;
      }
      case O_CAST:
        if (x->sub == C_ZEXT) { sop(F0, 169, 6); sw(F0, st_u64); sw(F0, d); sw(F0, VOP(x->a)); sw(F0, sconst(TI, 1)); sw(F0, sconst(TI, 0)); break; }
        sop(F0, x->sub == C_SITOFP ? 111 : x->sub == C_FPTOSI ? 110 : x->sub == C_FPEXT || x->sub == C_FPTRUNC ? 115 : 83, 4);
        sw(F0, sty(casts[x->sub].to)); sw(F0, d); sw(F0, VOP(x->a));
        break;
      case O_FMA:
        sop(F0, 12, 8); sw(F0, sty(x->t)); sw(F0, d); sw(F0, st_glsl); sw(F0, 50); sw(F0, VOP(x->a)); sw(F0, VOP(x->b)); sw(F0, VOP(x->c));
        break;
      case O_LOAD: case O_STORE: {
        u32 pid = sid();
        sop(F0, 120, 4); sw(F0, st_psb[x->t]); sw(F0, pid); sw(F0, VOP(x->a));
        u32 al = x->t == TF32 ? 4 : 8;
        if (x->op == O_LOAD) { sop(F0, 61, 6); sw(F0, sty(x->t)); sw(F0, d); sw(F0, pid); sw(F0, 2); sw(F0, al); }
        else { sop(F0, 62, 5); sw(F0, pid); sw(F0, VOP(x->b)); sw(F0, 2); sw(F0, al); }
        break;
      }
      case O_PTRADD:
        sop(F0, 128, 5); sw(F0, st_u64); sw(F0, d); sw(F0, VOP(x->a)); sw(F0, VOP(x->b));
        break;
      case O_GID: {
        u32 v3 = sid(), c = sid();
        sop(F0, 61, 4); sw(F0, st_v3); sw(F0, v3); sw(F0, st_gid);
        sop(F0, 81, 5); sw(F0, st_u32); sw(F0, c); sw(F0, v3); sw(F0, x->aux);
        sop(F0, 113, 4); sw(F0, st_u64); sw(F0, d); sw(F0, c);
        break;
      }
      case O_BR:
        if (lmerge[b] != NONE) { sop(F0, 246, 4); sw(F0, lbl[lmerge[b]]); sw(F0, lbl[lcont[b]]); sw(F0, 0); }
        sop(F0, 249, 2); sw(F0, lbl[edges[x->aux].blk]);
        break;
      case O_BRC:
        if (lmerge[b] != NONE) { sop(F0, 246, 4); sw(F0, lbl[lmerge[b]]); sw(F0, lbl[lcont[b]]); sw(F0, 0); }
        else if (smerge[b] != NONE) { sop(F0, 247, 3); sw(F0, lbl[smerge[b]]); sw(F0, 0); }
        sop(F0, 250, 4); sw(F0, VOP(x->a)); sw(F0, lbl[edges[x->aux].blk]); sw(F0, lbl[edges[x->aux2].blk]);
        break;
      case O_RET:
        sop(F0, 253, 1);
        break;
      }
    }
  }
  if (unr != NONE) { sop(F0, 248, 2); sw(F0, lbl[nb]); sop(F0, 255, 1); }
  sop(F0, 56, 1);
#undef VOP
#undef F0
  nkernels++;
  arena_top = mark;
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

static void parse_workgroup(Fn *F) {
  expect('[');
  for (int k = 0; k < 3; k++) {
    if (k) expect(',');
    u64 v = parse_uint_lit();
    if (!v || v > 1024) fail("bad_literal", pos, pos, "workgroup size 1..1024");
    F->wg[k] = (u32)v;
  }
  expect(']');
}

static u32 synth_blk(void) {
  limit(nblks, MAX_BLKS, "blocks per fn");
  blks[nblks] = (Blk){.label = new_label(), .defined = 1};
  return nblks++;
}
static u32 mk_edge(u32 b, u8 na, u32 *args, u8 *types) {
  Edge E = {.blk = b, .xa = nxargs, .na = na, .s = pos, .e = pos};
  for (u8 i = 0; i < na; i++) { xpush(args[i]); E.at[i] = types[i]; }
  limit(nedges, MAX_EDGES, "edges per fn");
  edges[nedges] = E;
  return nedges++;
}

static void parse_effects(Fn *F) {
  ws();
  F->eff_s = pos;
  expect('[');
  do {
    Str e = ident("effect");
    int k = str_idx(e, decl_names);
    if (k < 0) fail("unknown_effect", e.s, e.s + e.n, "pure|no_syscall|no_alloc|leaf");
    F->eff_decl |= (u8)(1 << k);
  } while (accept(','));
  expect(']');
  F->eff_e = pos;
}

static u32 parse_contract(Fn *F, int ensure, u32 *pend_edge) {
  u32 b = synth_blk(), cur = b, idx = 0;
  blks[b].first = nins;
  if (ensure && F->ret != TV) {
    expect('(');
    ws();
    if (peek() != '%') fail("syntax", pos, pos, "%name for return value");
    pos++;
    Str rn = ident("return value name");
    blks[b].np = 1;
    blks[b].pt[0] = F->ret;
    blks[b].params[0] = val_def(rn, F->ret);
    expect(')');
  }
  expect('{');
  for (;;) {
    if (accept('}')) break;
    ws();
    if (peek() == '%') { parse_def(); continue; }
    u32 s = pos;
    Str w = ident("%def | check | call | }");
    if (str_is(w, "call")) { push_ins(parse_call(TV, s, 0)); continue; }
    if (!str_is(w, "check")) fail("syntax", w.s, w.s + w.n, "%def | check | call | }");
    Opnd c = operand();
    need(c, TB);
    if (!contracts_on) continue;
    u32 cont = synth_blk(), trap = synth_blk();
    Ins br = mk(O_BRC, TV);
    br.a = c.id;
    br.aux = mk_edge(cont, 0, 0, 0);
    br.aux2 = mk_edge(trap, 0, 0, 0);
    push_ins(br);
    blks[cur].last = nins;
    char msg[512];
    int len = snprintf(msg, sizeof msg, "{\"contract\":\"%s\",\"fn\":\"%.*s\",\"check\":%u}\n", ensure ? "ensure" : "require",
                       (int)(F->name.n > 400 ? 400 : F->name.n), src + F->name.s, idx++);
    char *bytes = arena_alloc((u64)len, 1);
    memcpy(bytes, msg, (size_t)len);
    limit(npstrs, MAX_PSTRS, "strings");
    u32 l = new_label();
    pstrs[npstrs++] = (Pstr){.label = l, .e = (u32)len, .bytes = bytes};
    blks[trap].first = nins;
    Ins t = mk(O_TRAP, TV);
    t.aux = l;
    t.aux2 = (u32)len;
    push_ins(t);
    blks[trap].last = nins;
    blks[cont].first = nins;
    cur = cont;
  }
  if (ensure) {
    Ins r = mk(O_RET, F->ret);
    if (F->ret != TV) r.a = blks[b].params[0];
    push_ins(r);
    F->nens++;
  } else {
    Ins j = mk(O_BR, TV);
    j.aux = mk_edge(0, 0, 0, 0);
    *pend_edge = j.aux;
    push_ins(j);
    F->nreq++;
  }
  blks[cur].last = nins;
  return b;
}

static void parse_fn(int kernel) {
  Str n = ident("fn name");
  u32 f = fn_get(n);
  Fn *F = &fns[f];
  if (F->defined) fail("redefined_fn", n.s, n.s + n.n, "unique fn name");
  F->defined = 1;
  nvals = nblks = nins = nxargs = nedges = alloca_cur = 0;
  val_gen++;
  nnamed = 0;
  u32 pids[MAXP];
  F->np = parse_params(F->pt, pids, 1);
  ws();
  if (pos + 1 >= srclen || src[pos] != '-' || src[pos + 1] != '>') fail("syntax", pos, pos, "->");
  pos += 2;
  F->ret = parse_type();
  F->kernel = (u8)kernel;
  F->wg[0] = 64; F->wg[1] = 1; F->wg[2] = 1;
  if (kernel && F->ret != TV) fail("kernel_sig", n.s, pos, "kernel fn returns void");
  for (u32 i = 0; kernel && i < F->np; i++)
    if (F->pt[i] == TB || F->pt[i] == TV8) fail("kernel_sig", n.s, pos, "kernel params are i64|ptr|f32|f64");
  cur_fn = f;
  entry_blk = NONE;
  u32 post_blk = NONE, pend_edge = NONE;
  for (;;) {
    ws();
    u32 hs = pos;
    if (peek() == '{') break;
    Str h = ident("effects | require | ensure | workgroup | {");
    if (str_is(h, "workgroup") && kernel) parse_workgroup(F);
    else if ((str_is(h, "require") || str_is(h, "ensure")) && kernel) fail("not_in_kernel", h.s, h.s + h.n, "no contracts in kernels");
    else if (str_is(h, "effects")) { if (F->eff_e) fail("duplicate_clause", hs, pos, "one effects clause"); parse_effects(F); }
    else if (str_is(h, "require")) {
      if (entry_blk != NONE) fail("duplicate_clause", hs, pos, "one require clause");
      entry_blk = parse_contract(F, 0, &pend_edge);
    } else if (str_is(h, "ensure")) {
      if (post_blk != NONE) fail("duplicate_clause", hs, pos, "one ensure clause");
      post_blk = parse_contract(F, 1, 0);
    } else fail("syntax", h.s, h.s + h.n, "effects | require | ensure | {");
  }
  expect('{');
  int term = 1;
  u32 cur = NONE, first_user = 1;
  for (;;) {
    if (accept('}')) break;
    ws();
    u32 s = pos;
    stmt_s = s;
    if (pos >= srclen) fail("syntax", s, s, "}");
    if (peek() == '%') {
      if (term) fail("unreachable", s, s, "block label before instruction");
      parse_def();
      continue;
    }
    Str w = ident("instruction or block label");
    if (str_is(w, "br") || str_is(w, "ret") || str_is(w, "call") || str_is(w, "icall") || str_is(w, "store") ||
        str_is(w, "storeu") || str_is(w, "store8") || str_is(w, "store32") || str_is(w, "atomic_store") || str_is(w, "fence")) {
      if (term) fail("unreachable", s, s, "block label before instruction");
      if (str_is(w, "br")) { parse_br(); term = 1; }
      else if (str_is(w, "call") || str_is(w, "icall")) push_ins(parse_call(TV, s, str_is(w, "icall")));
      else if (str_is(w, "fence")) push_ins(mk(O_FENCE, TV));
      else if (str_is(w, "atomic_store")) {
        expect('.');
        if (parse_type() != TI) fail("bad_op_type", w.s, pos, "atomic_store.i64");
        Opnd p = operand();
        need(p, TP);
        expect(',');
        Opnd v = operand();
        need(v, TI);
        Ins x = mk(O_ATOM, TI);
        x.sub = A_STORE;
        x.a = p.id;
        x.b = v.id;
        push_ins(x);
      }
      else if (w.n >= 5 && !memcmp(src + w.s, "store", 5)) parse_store(w);
      else {
        Ins x = mk(O_RET, F->ret);
        ws();
        if (peek() == '%' || peek() == '-' || (peek() >= '0' && peek() <= '9')) {
          Opnd o = operand();
          need(o, F->ret);
          x.a = o.id;
        } else if (F->ret != TV) fail("type_mismatch", s, pos, tname[F->ret]);
        if (post_blk != NONE) {
          u32 a1 = x.a;
          u8 t1 = F->ret;
          x = mk(O_BR, TV);
          x.aux = mk_edge(post_blk, F->ret != TV, &a1, &t1);
        }
        push_ins(x);
        term = 1;
      }
      continue;
    }
    if (!term) fail("missing_terminator", s, s, "br|ret before next block");
    if (cur != NONE) blks[cur].last = nins;
    cur = blk_get(w);
    Blk *B = &blks[cur];
    if (B->defined) fail("redefined_block", w.s, w.s + w.n, "unique block label");
    B->defined = 1;
    B->np = peek() == '(' ? parse_params(B->pt, B->params, 0) : 0;
    if (first_user && B->np) fail("entry_params", w.s, pos, "entry block without params");
    if (first_user) {
      if (entry_blk == NONE) entry_blk = cur;
      else edges[pend_edge].blk = cur;
      first_user = 0;
    }
    expect(':');
    B->first = nins;
    term = 0;
  }
  if (cur == NONE) fail("empty_fn", n.s, n.s + n.n, "at least one block");
  if (!term) fail("missing_terminator", pos - 1, pos, "br|ret before }");
  blks[cur].last = nins;
  for (u32 i = 0; i < nblks; i++)
    if (!blks[i].defined) fail("undef_block", blks[i].name.s, blks[i].name.s + blks[i].name.n, "defined block label");
  for (u32 i = 0; i < nedges; i++) {
    Edge *E = &edges[i];
    Blk *B = &blks[E->blk];
    if (E->na != B->np || memcmp(E->at, B->pt, E->na)) fail("block_args", E->s, E->e, "args matching block params");
  }
  if (kernel) emit_spirv_fn(F, pids);
  else emit_fn(F, pids);
}

static void parse_soa(void) {
  Str n = ident("soa name");
  if (soa_find(n)) fail("redefined_soa", n.s, n.s + n.n, "unique soa name");
  limit(nsoas, MAX_SOAS, "soas");
  Soa *S = &soas[nsoas++];
  *S = (Soa){.name = n};
  expect('[');
  u64 cap = parse_uint_lit();
  if (!cap || cap > (1u << 30)) fail("bad_literal", n.s, pos, "soa capacity 1..2^30");
  S->cap = (u32)cap;
  expect(']');
  expect('{');
  do {
    Str f = ident("field name");
    for (u32 i = 0; i < S->nf; i++) if (str_eq(S->fname[i], f)) fail("redefined_field", f.s, f.s + f.n, "unique field");
    if (S->nf == MAXP) fail("too_many_fields", f.s, f.s + f.n, "<=16 fields");
    expect(':');
    u32 ts = pos;
    u8 t = parse_type();
    if (t != TI && t != TF && t != TF32) fail("bad_field_type", ts, pos, "i64|f64|f32");
    u64 bytes = ((u64)S->cap * elem_size(t) + 63) & ~63ull;
    if (S->size + bytes > 0x7FFFFFFF) fail("soa_too_big", n.s, pos, "soa size < 2 GiB");
    S->fname[S->nf] = f;
    S->ft[S->nf] = t;
    S->foff[S->nf] = S->size;
    S->fbytes[S->nf++] = bytes;
    S->size += bytes;
  } while (accept(','));
  expect('}');
}

static void elf_header(void) {
  static const u8 ident_[16] = {0x7F, 'E', 'L', 'F', 2, 1, 1, 0};
  memcpy(out.b, ident_, 16);
  out.len = 16;
  emit16(2); emit16(0x3E); emit32(1);
  emit64(0);
  emit64(EHDR_SIZE); emit64(0); emit32(0);
  emit16(EHDR_SIZE); emit16(PHDR_SIZE); emit16(1); emit16(0); emit16(0); emit16(0);
  emit32(1); emit32(5);
  emit64(0); emit64(BASE_VADDR); emit64(BASE_VADDR);
  emit64(0); emit64(0); emit64(0x1000);
}

static void emit_strings(void) {
  for (u32 i = 0; i < npstrs; i++) {
    bind(pstrs[i].label);
    if (pstrs[i].bytes) {
      for (u32 p = 0; p < pstrs[i].e; p++) { limit(out.len, MAX_OUT, "output bytes"); emit8((u8)pstrs[i].bytes[p]); }
      continue;
    }
    for (u32 p = pstrs[i].s; p < pstrs[i].e; p++) {
      char c = src[p];
      if (c == '\\') {
        c = src[++p];
        c = c == 'n' ? '\n' : c == 't' ? '\t' : c == '0' ? 0 : c;
      }
      limit(out.len, MAX_OUT, "output bytes");
      emit8((u8)c);
    }
  }
}

static void finish_elf(void) {
  for (u32 i = 0; i < nfixups; i++) {
    Fixup f = fixups[i];
    if (labels[f.label] == NONE) die("internal_unbound_label", "");
    put32(f.at, (u32)((i32)labels[f.label] - (i32)(f.at + 4)));
  }
  put64(EHDR_SIZE + 32, out.len);
  put64(EHDR_SIZE + 40, out.len);
}

static const char *spirv_path;
static int no_elf;
static void compile(void) {
  for (;;) {
    ws();
    if (pos >= srclen) break;
    Str w = ident("fn|kernel|soa|import");
    if (str_is(w, "fn")) parse_fn(0);
    else if (str_is(w, "kernel")) {
      Str f = ident("fn");
      if (!str_is(f, "fn")) fail("syntax", f.s, f.s + f.n, "kernel fn");
      parse_fn(1);
    }
    else if (str_is(w, "import")) {
      ws();
      if (peek() != '"') fail("syntax", pos, pos, "\"path\"");
      pos++;
      while (pos < srclen && src[pos] != '"' && src[pos] != '\n') pos++;
      expect('"');
    }
    else if (str_is(w, "soa")) parse_soa();
    else fail("syntax", w.s, w.s + w.n, "fn|kernel|soa|import");
  }
  for (u32 i = 0; i < nfns; i++)
    if (!fns[i].defined) fail("undef_fn", fns[i].name.s, fns[i].name.s + fns[i].name.n, "defined fn");
  for (u32 i = 0; i < ncrefs; i++) {
    Ref r = crefs[i];
    Fn *F = &fns[r.target];
    if (r.na != F->np || memcmp(r.at, F->pt, r.na) || r.ret != F->ret) fail("call_sig", r.s, r.e, "args/result matching fn signature");
    if (F->kernel) fail("call_sig", r.s, r.e, "kernels run on the GPU via std/gpu.rig, not called");
  }
  for (u32 i = 0; i < nfns; i++) fns[i].eff = fns[i].eff_local;
  for (int changed = 1; changed;) {
    changed = 0;
    for (u32 i = 0; i < ncrefs; i++) {
      Fn *C = &fns[crefs[i].caller], *T = &fns[crefs[i].target];
      u8 e = C->eff | (T->eff & (E_SYS | E_ALLOC | E_WRITE | E_IND));
      if (e != C->eff) { C->eff = e; changed = 1; }
    }
  }
  for (u32 i = 0; i < nfns; i++) {
    Fn *F = &fns[i];
    const char *why = (F->eff_decl & D_PURE) && (F->eff & (E_WRITE | E_SYS | E_IND)) ? "pure: fn or a callee writes memory, does a syscall or an indirect call"
                    : (F->eff_decl & D_NOSYS) && (F->eff & E_SYS) ? "no_syscall: fn or a callee does a syscall/spawn/icall"
                    : (F->eff_decl & D_NOALLOC) && (F->eff & E_ALLOC) ? "no_alloc: fn or a callee does alloca/icall"
                    : (F->eff_decl & D_LEAF) && (F->eff_local & E_CALL) ? "leaf: fn makes a call" : 0;
    if (why) fail("effect_violation", F->eff_s, F->eff_e, why);
  }
  Fn *M = 0;
  for (u32 i = 0; i < nfns; i++) if (str_is(fns[i].name, "main")) M = &fns[i];
  if (spv_blob_label != NONE) {
    if (!nkernels) fail("no_kernels", srclen, srclen, "spirv_module needs at least one kernel fn");
    u32 nw = spv_module_words(0);
    char *blob = arena_alloc(8ull + 4ull * nw, 64);
    u64 nbytes = 4ull * nw;
    memcpy(blob, &nbytes, 8);
    spv_module_words((u32 *)(blob + 8));
    limit(npstrs, MAX_PSTRS, "strings");
    pstrs[npstrs++] = (Pstr){.label = spv_blob_label, .e = (u32)(8 + nbytes), .bytes = blob};
  }
  if (!M && spirv_path) { no_elf = 1; return; }
  if (!M) fail("no_main", srclen, srclen, "fn main() -> i64");
  if (M->np || M->ret != TI) fail("main_sig", M->name.s, M->name.s + 4, "fn main() -> i64");
  put64(24, BASE_VADDR + out.len);
  call_l(M->label);
  emitn("\x48\x89\xC7\xB8\xE7\x00\x00\x00\x0F\x05", 10);
  emit_strings();
}

static void print_map(void) {
  printf("{\"fns\":[");
  for (u32 i = 0; i < nfns; i++) {
    Fn *F = &fns[i];
    printf("%s{\"name\":", i ? "," : "");
    jstr(stdout, src + F->name.s, F->name.n);
    printf(",\"params\":[");
    for (u32 j = 0; j < F->np; j++) printf("%s\"%s\"", j ? "," : "", tname[F->pt[j]]);
    printf("],\"ret\":\"%s\",\"addr\":%llu,\"size\":%u,\"effects\":[", tname[F->ret], (unsigned long long)(BASE_VADDR + F->off), F->size);
    for (u32 j = 0, c = 0; decl_names[j]; j++) if (F->eff_decl & (1 << j)) printf("%s\"%s\"", c++ ? "," : "", decl_names[j]);
    printf("],\"does\":[");
    for (u32 j = 0, c = 0; does_names[j]; j++) if ((F->eff | (F->eff_local & E_CALL)) & (1 << j)) printf("%s\"%s\"", c++ ? "," : "", does_names[j]);
    printf("],\"require\":%u,\"ensure\":%u}", F->nreq, F->nens);
  }
  printf("],\"soa\":[");
  for (u32 i = 0; i < nsoas; i++) {
    Soa *S = &soas[i];
    printf("%s{\"name\":\"%.*s\",\"cap\":%u,\"size\":%llu,\"fields\":[", i ? "," : "", (int)S->name.n, src + S->name.s, S->cap,
           (unsigned long long)S->size);
    for (u32 j = 0; j < S->nf; j++)
      printf("%s{\"name\":\"%.*s\",\"type\":\"%s\",\"off\":%llu,\"bytes\":%llu}", j ? "," : "", (int)S->fname[j].n,
             src + S->fname[j].s, tname[S->ft[j]], (unsigned long long)S->foff[j], (unsigned long long)S->fbytes[j]);
    printf("]}");
  }
  printf("]}\n");
}

static char std_dir[8192];

static void load_file(const char *path) {
  for (u32 i = 0; i < nfiles; i++) if (!strcmp(files[i].path, path)) return;
  limit(nfiles, MAX_FILES, "files");
  int fd = open(path, O_RDONLY);
  if (fd < 0) die("open_failed", path);
  struct stat sb;
  fstat(fd, &sb);
  char *b = arena_alloc((u64)sb.st_size + 1, 1);
  if (!nfiles) src = b;
  if (b != src + srclen) die("internal_src_not_contiguous", path);
  ssize_t got = 0;
  while (got < sb.st_size) {
    ssize_t r = read(fd, b + got, (size_t)(sb.st_size - got));
    if (r <= 0) die("read_failed", path);
    got += r;
  }
  close(fd);
  b[sb.st_size] = '\n';
  SrcFile *F = &files[nfiles++];
  snprintf(F->path, sizeof F->path, "%s", path);
  F->start = srclen;
  F->end = srclen + (u32)sb.st_size;
  srclen = F->end + 1;
}

static void scan_imports(u32 fi) {
  char dir[4096], rel[4096], full[16384], real[4096];
  snprintf(dir, sizeof dir, "%s", files[fi].path);
  char *slash = strrchr(dir, '/');
  if (slash) *slash = 0;
  u32 p = files[fi].start, end = files[fi].end;
  while (p < end) {
    while (p < end && (src[p] == ' ' || src[p] == '\t')) p++;
    if (p + 7 < end && !memcmp(src + p, "import", 6) && (src[p + 6] == ' ' || src[p + 6] == '\t')) {
      p += 6;
      while (p < end && (src[p] == ' ' || src[p] == '\t')) p++;
      if (p < end && src[p] == '"') {
        u32 q = ++p, n = 0;
        while (p < end && src[p] != '"' && src[p] != '\n' && n + 1 < sizeof rel) rel[n++] = src[p++];
        rel[n] = 0;
        if (!strncmp(rel, "std/", 4)) snprintf(full, sizeof full, "%s/%s", std_dir, rel + 4);
        else snprintf(full, sizeof full, "%s/%s", dir, rel);
        if (!realpath(full, real)) fail("import_not_found", q, p, "existing .rig file (std/... or relative path)");
        load_file(real);
      }
    }
    while (p < end && src[p] != '\n') p++;
    p++;
  }
}

static void load_sources(const char *path) {
  char real[4096], exe[4096];
  ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
  if (n > 0) {
    exe[n] = 0;
    char *slash = strrchr(exe, '/');
    if (slash) *slash = 0;
    snprintf(std_dir, sizeof std_dir, "%s/../std", exe);
  }
  if (!realpath(path, real)) die("open_failed", path);
  load_file(real);
  for (u32 i = 0; i < nfiles; i++) scan_imports(i);
  char *z = arena_alloc(1, 1);
  *z = 0;
}

static void write_file(const char *path) {
  int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0755);
  if (fd < 0) die("open_failed", path);
  if (write(fd, out.b, out.len) != (ssize_t)out.len) die("write_failed", path);
  close(fd);
  chmod(path, 0755);
}

typedef struct { const char *name; u32 type; u64 config; } PEv;
#define HWC(c, op, res) ((u64)(c) | ((u64)(op) << 8) | ((u64)(res) << 16))
static const PEv pevs[] = {
    {"cycles", PERF_TYPE_HARDWARE, PERF_COUNT_HW_CPU_CYCLES},
    {"instructions", PERF_TYPE_HARDWARE, PERF_COUNT_HW_INSTRUCTIONS},
    {"branches", PERF_TYPE_HARDWARE, PERF_COUNT_HW_BRANCH_INSTRUCTIONS},
    {"branch_misses", PERF_TYPE_HARDWARE, PERF_COUNT_HW_BRANCH_MISSES},
    {"cache_refs", PERF_TYPE_HARDWARE, PERF_COUNT_HW_CACHE_REFERENCES},
    {"cache_misses", PERF_TYPE_HARDWARE, PERF_COUNT_HW_CACHE_MISSES},
    {"l1d_read_access", PERF_TYPE_HW_CACHE, HWC(PERF_COUNT_HW_CACHE_L1D, PERF_COUNT_HW_CACHE_OP_READ, PERF_COUNT_HW_CACHE_RESULT_ACCESS)},
    {"l1d_read_miss", PERF_TYPE_HW_CACHE, HWC(PERF_COUNT_HW_CACHE_L1D, PERF_COUNT_HW_CACHE_OP_READ, PERF_COUNT_HW_CACHE_RESULT_MISS)},
    {"llc_read_miss", PERF_TYPE_HW_CACHE, HWC(PERF_COUNT_HW_CACHE_LL, PERF_COUNT_HW_CACHE_OP_READ, PERF_COUNT_HW_CACHE_RESULT_MISS)},
    {"task_clock_ns", PERF_TYPE_SOFTWARE, PERF_COUNT_SW_TASK_CLOCK},
    {"page_faults", PERF_TYPE_SOFTWARE, PERF_COUNT_SW_PAGE_FAULTS},
    {"context_switches", PERF_TYPE_SOFTWARE, PERF_COUNT_SW_CONTEXT_SWITCHES},
    {"cpu_migrations", PERF_TYPE_SOFTWARE, PERF_COUNT_SW_CPU_MIGRATIONS},
};
#define NPEV (sizeof pevs / sizeof pevs[0])
enum { PE_CYC, PE_INS, PE_BR, PE_BRM, PE_CR, PE_CM, PE_L1A, PE_L1M };

static const char *errname(int e) {
  return e == ENOENT ? "ENOENT: event not supported (no PMU, e.g. VM)" : e == EACCES || e == EPERM ? "EACCES: blocked by perf_event_paranoid"
       : e == EOPNOTSUPP ? "EOPNOTSUPP" : e == EINVAL ? "EINVAL" : e == ENOSYS ? "ENOSYS: perf_event_open blocked (seccomp)" : "error";
}

static int profile_run(const char *path) {
  int pp[2];
  if (pipe(pp)) die("pipe_failed", "");
  pid_t pid = fork();
  if (pid < 0) die("fork_failed", "");
  if (!pid) {
    char c;
    close(pp[1]);
    if (read(pp[0], &c, 1) != 1) _exit(126);
    execl(path, path, (char *)0);
    _exit(127);
  }
  close(pp[0]);
  int fds[NPEV], errs[NPEV];
  for (u32 i = 0; i < NPEV; i++) {
    struct perf_event_attr a;
    memset(&a, 0, sizeof a);
    a.size = sizeof a;
    a.type = pevs[i].type;
    a.config = pevs[i].config;
    a.disabled = 1;
    a.enable_on_exec = 1;
    a.inherit = 1;
    a.exclude_kernel = pevs[i].type != PERF_TYPE_SOFTWARE;
    a.exclude_hv = pevs[i].type != PERF_TYPE_SOFTWARE;
    a.read_format = PERF_FORMAT_TOTAL_TIME_ENABLED | PERF_FORMAT_TOTAL_TIME_RUNNING;
    fds[i] = (int)syscall(SYS_perf_event_open, &a, pid, -1, -1, PERF_FLAG_FD_CLOEXEC);
    errs[i] = fds[i] < 0 ? errno : 0;
  }
  u64 t0 = now_ns();
  if (write(pp[1], "x", 1) != 1) die("pipe_failed", "");
  close(pp[1]);
  int st;
  waitpid(pid, &st, 0);
  u64 wall = now_ns() - t0;
  double v[NPEV];
  int have[NPEV], mux = 0;
  for (u32 i = 0; i < NPEV; i++) {
    u64 r[3] = {0, 0, 0};
    have[i] = fds[i] >= 0 && read(fds[i], r, sizeof r) == sizeof r;
    v[i] = have[i] && r[2] ? (double)r[0] * ((double)r[1] / (double)r[2]) : 0;
    if (have[i] && r[2] && r[2] < r[1]) mux = 1;
    if (fds[i] >= 0) close(fds[i]);
  }
  int paranoid = -99;
  FILE *pf = fopen("/proc/sys/kernel/perf_event_paranoid", "r");
  if (pf) { if (fscanf(pf, "%d", &paranoid) != 1) paranoid = -99; fclose(pf); }
  printf("{\"exit\":%d,", WIFEXITED(st) ? WEXITSTATUS(st) : -1);
  if (WIFSIGNALED(st)) printf("\"signal\":%d,", WTERMSIG(st));
  printf("\"wall_ns\":%llu,\"counters\":{", (unsigned long long)wall);
  for (u32 i = 0; i < NPEV; i++) {
    printf("%s\"%s\":", i ? "," : "", pevs[i].name);
    if (have[i]) printf("%.0f", v[i]); else printf("null");
  }
  printf("},\"derived\":{");
#define RATIO(name, n, d, sep) do { printf("%s\"%s\":", sep, name); if (have[n] && have[d] && v[d] > 0) printf("%.4f", v[n] / v[d]); else printf("null"); } while (0)
  RATIO("ipc", PE_INS, PE_CYC, "");
  RATIO("branch_miss_rate", PE_BRM, PE_BR, ",");
  RATIO("cache_miss_rate", PE_CM, PE_CR, ",");
  RATIO("l1d_miss_rate", PE_L1M, PE_L1A, ",");
#undef RATIO
  printf("},\"multiplexed\":%s,\"perf_event_paranoid\":%d,\"unavailable\":{", mux ? "true" : "false", paranoid);
  for (u32 i = 0, first = 1; i < NPEV; i++)
    if (!have[i]) { printf("%s\"%s\":\"%s\"", first ? "" : ",", pevs[i].name, errname(errs[i])); first = 0; }
  printf("}}\n");
  return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
}

int main(int argc, char **argv) {
  const char *outpath = "a.out", *inpath = 0;
  int map = 0, timing = 0, profile = 0;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "-o") && i + 1 < argc) outpath = argv[++i];
    else if (!strcmp(argv[i], "--map")) map = 1;
    else if (!strcmp(argv[i], "--time")) timing = 1;
    else if (!strcmp(argv[i], "--profile-json")) profile = 1;
    else if (!strcmp(argv[i], "--no-contracts")) contracts_on = 0;
    else if (!strcmp(argv[i], "--spirv") && i + 1 < argc) spirv_path = argv[++i];
    else if (argv[i][0] != '-' && !inpath) inpath = argv[i];
    else die("bad_arg", argv[i]);
  }
  if (!inpath) die("no_input", "usage: rigc file.rig [-o out] [--map] [--time] [--profile-json] [--no-contracts] [--spirv out.spv]");
  init_cls();
  arena = mmap(0, ARENA_RESERVE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (arena == MAP_FAILED) die("mmap_failed", "");
  files = arena_alloc(sizeof(SrcFile) * MAX_FILES, 64);
  u64 t0 = now_ns();
  load_sources(inpath);
  ph[PH_READ] = now_ns() - t0;
  out.b = arena_alloc(MAX_OUT, 64);
  fixups = arena_alloc(sizeof(Fixup) * MAX_FIXUPS, 64);
  labels = arena_alloc(sizeof(u32) * MAX_LABELS, 64);
  vals = arena_alloc(sizeof(Val) * MAX_VALS, 64);
  val_ht = arena_alloc(sizeof(Slot) * VAL_HT, 64);
  fn_ht = arena_alloc(sizeof(u32) * FN_HT, 64);
  blks = arena_alloc(sizeof(Blk) * MAX_BLKS, 64);
  ins = arena_alloc(sizeof(Ins) * MAX_INS, 64);
  xargs = arena_alloc(sizeof(u32) * MAX_XARGS, 64);
  edges = arena_alloc(sizeof(Edge) * MAX_EDGES, 64);
  fns = arena_alloc(sizeof(Fn) * MAX_FNS, 64);
  crefs = arena_alloc(sizeof(Ref) * MAX_CREFS, 64);
  soas = arena_alloc(sizeof(Soa) * MAX_SOAS, 64);
  pstrs = arena_alloc(sizeof(Pstr) * MAX_PSTRS, 64);
  elf_header();
  u64 t1 = now_ns();
  compile();
  u64 t2 = now_ns();
  ph[PH_PARSE] = t2 - t1 - ph[PH_ANALYZE] - ph[PH_CODEGEN];
  finish_elf();
  u64 t3 = now_ns();
  ph[PH_ELF] = t3 - t2;
  if (spirv_path) {
    if (!nkernels) die("no_kernels", spirv_path);
    u32 nw = spv_module_words(0);
    u32 *words = arena_alloc(4ull * nw, 64);
    spv_module_words(words);
    int fd = open(spirv_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0 || write(fd, words, 4ull * nw) != (ssize_t)(4ull * nw)) die("write_failed", spirv_path);
    close(fd);
  }
  if (map) print_map();
  else if (!no_elf) write_file(outpath);
  ph[PH_WRITE] = now_ns() - t3;
  if (timing) {
    u32 lines = 0;
    for (u32 i = 0; i < srclen; i++) lines += src[i] == '\n';
    fprintf(stderr, "{\"us\":{");
    u64 tot = 0;
    for (int i = 0; i < NPH; i++) { fprintf(stderr, "\"%s\":%llu,", phname[i], (unsigned long long)(ph[i] / 1000)); tot += ph[i]; }
    fprintf(stderr, "\"total\":%llu},\"lines\":%u,\"fns\":%u,\"ins\":%llu,\"bytes\":%u}\n", (unsigned long long)(tot / 1000), lines,
            nfns, (unsigned long long)total_ins, out.len);
  }
  if (profile && !map) {
    char abs[4096];
    if (!realpath(outpath, abs)) die("open_failed", outpath);
    profile_run(abs);
  }
  return 0;
}
