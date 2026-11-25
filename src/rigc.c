#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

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
#define CODE_OFF (EHDR_SIZE + PHDR_SIZE)
#define MAXP 16
#define NOLABEL 0xFFFFFFFFu

enum { TV, TB, TI, TF };
static const char *tname[] = {"void", "bool", "i64", "f64"};

enum { RAX, RCX, RDX, RBX, RSP, RBP, RSI, RDI, R8, R9, R10 };
static const u8 int_arg_regs[6] = {RDI, RSI, RDX, RCX, R8, R9};
static const u8 sys_regs[7] = {RAX, RDI, RSI, RDX, R10, R8, R9};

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

static const char *src;
static u32 srclen, pos;

static int isid0(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
static int isid(char c) { return isid0(c) || (c >= '0' && c <= '9'); }

static void jstr(const char *s, u32 n) {
  fputc('"', stderr);
  for (u32 i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if (c == '"' || c == '\\') { fputc('\\', stderr); fputc(c, stderr); }
    else if (c < 0x20) fprintf(stderr, "\\u%04x", c);
    else fputc(c, stderr);
  }
  fputc('"', stderr);
}

static void fail(const char *code, u32 s, u32 e, const char *expected) {
  if (s > srclen) s = srclen;
  if (e < s) e = s;
  if (e == s) while (e < srclen && e - s < 40 && src[e] != ' ' && src[e] != '\n' && src[e] != '\t') e++;
  if (e > srclen) e = srclen;
  u32 line = 1;
  for (u32 i = 0; i < s; i++) line += src[i] == '\n';
  fprintf(stderr, "{\"err\":\"%s\",\"span\":[%u,%u],\"line\":%u,\"expected\":", code, s, e, line);
  jstr(expected, (u32)strlen(expected));
  fputs(",\"got\":", stderr);
  jstr(src + s, e - s > 40 ? 40 : e - s);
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

static u32 new_label(void) { labels[nlabels] = NOLABEL; return nlabels++; }
static void bind(u32 l) { labels[l] = out.len; }
static void rel32(u32 l) { fixups[nfixups++] = (Fixup){out.len, l}; emit32(0); }
static void jmp(u32 l) { emit8(0xE9); rel32(l); }
static void jz(u32 l) { emit8(0x0F); emit8(0x84); rel32(l); }
static void call_l(u32 l) { emit8(0xE8); rel32(l); }

static i32 slot_disp(u32 slot) { return -8 * (i32)(slot + 1); }
static void modrm_rbp(u8 reg, u32 slot) { emit8((u8)(0x80 | ((reg & 7) << 3) | 5)); emit32((u32)slot_disp(slot)); }
static void ld(u8 reg, u32 slot) { emit8((u8)(0x48 | ((reg >> 3) << 2))); emit8(0x8B); modrm_rbp(reg, slot); }
static void st(u32 slot, u8 reg) { emit8((u8)(0x48 | ((reg >> 3) << 2))); emit8(0x89); modrm_rbp(reg, slot); }
static void movimm(u8 reg, u64 v) {
  emit8((u8)(0x48 | (reg >> 3)));
  if ((i64)v == (i64)(i32)v) { emit8(0xC7); emit8((u8)(0xC0 | (reg & 7))); emit32((u32)v); }
  else { emit8((u8)(0xB8 + (reg & 7))); emit64(v); }
}
static void vex3(u8 w, u8 vvvv, u8 pp) {
  emit8(0xC4);
  emit8(0xE1);
  emit8((u8)((w << 7) | ((~vvvv & 15) << 3) | pp));
}
static void vld_slot(u8 x, u32 slot) { vex3(0, 0, 3); emit8(0x10); modrm_rbp(x, slot); }
static void vst(u32 slot, u8 x) { vex3(0, 0, 3); emit8(0x11); modrm_rbp(x, slot); }
static void vmovq_x_rax(u8 x) { vex3(1, 0, 1); emit8(0x6E); emit8((u8)(0xC0 | (x << 3))); }
static void setcc(u8 cc) { emit8(0x0F); emit8(cc); emit8(0xC0); }
static void movzx_eax_al(void) { emit8(0x0F); emit8(0xB6); emit8(0xC0); }

typedef struct { u32 s, n; } Str;
typedef struct { u8 type, isconst; u32 slot; u64 bits; u32 s, e; } Opnd;
typedef struct { Str name; u8 type; } Val;
typedef struct { Str name; u32 label; u8 np, pt[MAXP], defined; } Blk;
typedef struct { Str name; u32 label; u8 np, pt[MAXP], ret, defined; u32 off, size; } Fn;
typedef struct { u32 target; u8 na, at[MAXP], ret; u32 s, e; } Ref;

static Val *vals;
static u32 nvals;
static Blk *blks;
static u32 nblks;
static Ref *brefs;
static u32 nbrefs;
static Fn *fns;
static u32 nfns;
static Ref *crefs;
static u32 ncrefs;

static char peek(void) { return pos < srclen ? src[pos] : 0; }
static void ws(void) {
  while (pos < srclen && (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\n' || src[pos] == '\r')) pos++;
}
static int accept(char c) { ws(); if (peek() == c) { pos++; return 1; } return 0; }
static void expect(char c) { if (!accept(c)) { char e[2] = {c, 0}; fail("syntax", pos, pos, e); } }
static Str ident(const char *what) {
  ws();
  u32 s = pos;
  if (!isid0(peek())) fail("syntax", s, s, what);
  while (isid(peek())) pos++;
  return (Str){s, pos - s};
}
static int str_is(Str a, const char *b) { return strlen(b) == a.n && !memcmp(src + a.s, b, a.n); }
static int str_eq(Str a, Str b) { return a.n == b.n && !memcmp(src + a.s, src + b.s, a.n); }
static int str_in(Str a, const char *const *set) { for (; *set; set++) if (str_is(a, *set)) return 1; return 0; }

static u8 parse_type(void) {
  Str t = ident("type");
  for (u8 i = 0; i < 4; i++) if (str_is(t, tname[i])) return i;
  fail("unknown_type", t.s, t.s + t.n, "i64|f64|bool|void");
  return 0;
}

static Val *val_find(Str n) {
  for (u32 i = nvals; i-- > 0;) if (str_eq(vals[i].name, n)) return &vals[i];
  return 0;
}
static u32 val_def(Str n, u8 t) {
  if (val_find(n)) fail("redefined_value", n.s - 1, n.s + n.n, "unique SSA name");
  vals[nvals] = (Val){n, t};
  return nvals++;
}
static u32 blk_get(Str n) {
  for (u32 i = 0; i < nblks; i++) if (str_eq(blks[i].name, n)) return i;
  blks[nblks] = (Blk){.name = n, .label = new_label()};
  return nblks++;
}
static u32 fn_get(Str n) {
  for (u32 i = 0; i < nfns; i++) if (str_eq(fns[i].name, n)) return i;
  fns[nfns] = (Fn){.name = n, .label = new_label()};
  return nfns++;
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
    o.slot = (u32)(v - vals);
  } else {
    while (pos < srclen && (isid(src[pos]) || src[pos] == '-' || src[pos] == '+' || src[pos] == '.')) pos++;
    u32 e = pos;
    if (e == o.s) fail("syntax", o.s, o.s, "operand: %value or literal:type");
    if (peek() != ':') fail("syntax", pos, pos, ":type after literal");
    pos++;
    o.type = parse_type();
    o.isconst = 1;
    char buf[64];
    if (e - o.s >= sizeof buf) fail("bad_literal", o.s, e, "literal under 64 chars");
    memcpy(buf, src + o.s, e - o.s);
    buf[e - o.s] = 0;
    char *end = buf;
    if (o.type == TF) { double d = strtod(buf, &end); memcpy(&o.bits, &d, 8); }
    else if (o.type == TI) o.bits = buf[0] == '-' ? (u64)strtoll(buf, &end, 0) : strtoull(buf, &end, 0);
    else if (o.type == TB) { o.bits = strtoull(buf, &end, 10); if (o.bits > 1) end = buf; }
    if (o.type == TV || *end || end == buf) fail("bad_literal", o.s, e, "valid i64|f64|bool(0/1) literal");
  }
  o.e = pos;
  return o;
}

static void need(Opnd o, u8 t) { if (o.type != t) fail("type_mismatch", o.s, o.e, tname[t]); }
static void raw64(u8 reg, Opnd o) { if (o.isconst) movimm(reg, o.bits); else ld(reg, o.slot); }
static void vld(u8 x, Opnd o) { if (o.isconst) { movimm(RAX, o.bits); vmovq_x_rax(x); } else vld_slot(x, o.slot); }

static u8 parse_params(u8 *pt, u32 *slots, int fn_style) {
  u8 np = 0, ni = 0, nf = 0;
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
    if (fn_style && (t == TF ? ++nf > 8 : ++ni > 6)) fail("too_many_params", s, pos, "<=6 int and <=8 f64 params");
    pt[np] = t;
    slots[np++] = val_def(n, t);
  } while (accept(','));
  expect(')');
  return np;
}

static void parse_branch_target(void) {
  Str n = ident("block label");
  u32 b = blk_get(n);
  Ref r = {.target = b, .s = n.s};
  if (accept('(') && !accept(')')) {
    do {
      Opnd o = operand();
      if (r.na == MAXP) fail("too_many_args", o.s, o.e, "<=16 args");
      raw64(RAX, o);
      emit8(0x50);
      r.at[r.na++] = o.type;
    } while (accept(','));
    expect(')');
  }
  r.e = pos;
  brefs[nbrefs++] = r;
  jmp(blks[b].label);
}

static void parse_br(void) {
  ws();
  if (peek() != '%' && !(peek() >= '0' && peek() <= '9')) { parse_branch_target(); return; }
  Opnd c = operand();
  need(c, TB);
  expect(',');
  raw64(RAX, c);
  emit8(0x48); emit8(0x85); emit8(0xC0);
  u32 lf = new_label();
  jz(lf);
  parse_branch_target();
  expect(',');
  bind(lf);
  parse_branch_target();
}

static u8 parse_call(u8 declret, u32 s) {
  Str n = ident("fn name");
  u32 f = fn_get(n);
  Ref r = {.target = f, .ret = declret, .s = s};
  u8 ni = 0, nf = 0;
  expect('(');
  if (!accept(')')) {
    do {
      Opnd o = operand();
      if (o.type == TF) { if (nf == 8) fail("too_many_args", o.s, o.e, "<=8 f64 args"); vld(nf++, o); }
      else { if (ni == 6) fail("too_many_args", o.s, o.e, "<=6 int args"); raw64(int_arg_regs[ni++], o); }
      r.at[r.na++] = o.type;
    } while (accept(','));
    expect(')');
  }
  r.e = pos;
  crefs[ncrefs++] = r;
  call_l(fns[f].label);
  return declret;
}

static const char *const int_bin[] = {"add", "sub", "mul", "div", "rem", "and", "or", "xor", "shl", "shr", "sar", 0};
static const char *const bool_bin[] = {"and", "or", "xor", 0};
static const char *const f_bin[] = {"add", "sub", "mul", "div", 0};
static const char *const cmp_ops[] = {"eq", "ne", "lt", "le", "gt", "ge", 0};
static const char *const eq_ops[] = {"eq", "ne", 0};

static void emit_int_bin(Str op) {
  static const char *const names[] = {"add", "sub", "and", "or", "xor", 0};
  static const u8 codes[] = {0x01, 0x29, 0x21, 0x09, 0x31};
  for (u32 i = 0; names[i]; i++)
    if (str_is(op, names[i])) { emit8(0x48); emit8(codes[i]); emit8(0xC8); return; }
  if (str_is(op, "mul")) { emitn("\x48\x0F\xAF\xC1", 4); return; }
  if (str_is(op, "div") || str_is(op, "rem")) {
    emitn("\x48\x99\x48\xF7\xF9", 5);
    if (str_is(op, "rem")) emitn("\x48\x89\xD0", 3);
    return;
  }
  emit8(0x48); emit8(0xD3);
  emit8(str_is(op, "shl") ? 0xE0 : str_is(op, "shr") ? 0xE8 : 0xF8);
}

static void emit_int_cmp(Str op) {
  static const char *const names[] = {"eq", "ne", "lt", "le", "gt", "ge", 0};
  static const u8 cc[] = {0x94, 0x95, 0x9C, 0x9E, 0x9F, 0x9D};
  emitn("\x48\x39\xC8", 3);
  for (u32 i = 0; names[i]; i++) if (str_is(op, names[i])) setcc(cc[i]);
  movzx_eax_al();
}

static void emit_f_cmp(Str op, Opnd a, Opnd b) {
  int swap = str_is(op, "lt") || str_is(op, "le");
  vld(swap ? 1 : 0, a);
  vld(swap ? 0 : 1, b);
  vex3(0, 0, 1); emit8(0x2E); emit8(0xC1);
  if (str_is(op, "eq")) emitn("\x0F\x94\xC0\x0F\x9B\xC1\x20\xC8", 8);
  else if (str_is(op, "ne")) emitn("\x0F\x95\xC0\x0F\x9A\xC1\x08\xC8", 8);
  else setcc(str_is(op, "lt") || str_is(op, "gt") ? 0x97 : 0x93);
  movzx_eax_al();
}

static void parse_def(void) {
  u32 s = pos;
  pos++;
  Str n = ident("value name");
  expect(':');
  u8 t = parse_type();
  u32 te = pos;
  expect('=');
  Str op = ident("op");
  u8 rt;
  if (str_is(op, "call")) {
    rt = parse_call(t, s);
    if (t == TV) fail("type_mismatch", s, te, "non-void result; use bare call for void");
  } else if (str_is(op, "syscall")) {
    u32 na = 0;
    do {
      Opnd o = operand();
      need(o, TI);
      if (na == 7) fail("too_many_args", o.s, o.e, "syscall nr + <=6 args");
      raw64(sys_regs[na++], o);
    } while (accept(','));
    emit8(0x0F); emit8(0x05);
    rt = TI;
  } else {
    expect('.');
    u8 sfx = parse_type();
    Opnd a = operand();
    if (str_is(op, "sitofp") || str_is(op, "fptosi") || str_is(op, "zext")) {
      u8 from = str_is(op, "sitofp") ? TI : str_is(op, "fptosi") ? TF : TB;
      u8 to = str_is(op, "sitofp") ? TF : TI;
      if (sfx != to) fail("bad_op_type", op.s, op.s + op.n, to == TF ? "sitofp.f64" : "fptosi.i64|zext.i64");
      need(a, from);
      if (from == TF) { vld(0, a); vex3(1, 0, 3); emit8(0x2C); emit8(0xC0); }
      else { raw64(RAX, a); if (to == TF) { vex3(1, 0, 3); emit8(0x2A); emit8(0xC0); } }
      rt = to;
    } else {
      expect(',');
      Opnd b = operand();
      need(a, sfx);
      need(b, sfx);
      int is_cmp = str_in(op, cmp_ops);
      int ok = is_cmp ? (sfx == TI || sfx == TF || (sfx == TB && str_in(op, eq_ops)))
                      : (sfx == TI && str_in(op, int_bin)) || (sfx == TB && str_in(op, bool_bin)) ||
                            (sfx == TF && str_in(op, f_bin));
      if (!ok) fail("bad_op_type", op.s, pos, "add|sub|mul|div|rem|and|or|xor|shl|shr|sar|eq|ne|lt|le|gt|ge with legal type");
      if (sfx == TF && is_cmp) { emit_f_cmp(op, a, b); rt = TB; }
      else if (sfx == TF) {
        static const char *const names[] = {"add", "sub", "mul", "div", 0};
        static const u8 codes[] = {0x58, 0x5C, 0x59, 0x5E};
        vld(0, a);
        vld(1, b);
        vex3(0, 0, 3);
        for (u32 i = 0; names[i]; i++) if (str_is(op, names[i])) emit8(codes[i]);
        emit8(0xC1);
        rt = TF;
      } else {
        raw64(RAX, a);
        raw64(RCX, b);
        if (is_cmp) { emit_int_cmp(op); rt = TB; }
        else { emit_int_bin(op); rt = sfx; }
      }
    }
  }
  if (rt != t) fail("type_mismatch", s, te, tname[rt]);
  u32 slot = val_def(n, t);
  if (t == TF) vst(slot, 0); else st(slot, RAX);
}

static void parse_fn(void) {
  Str n = ident("fn name");
  u32 f = fn_get(n);
  Fn *F = &fns[f];
  if (F->defined) fail("redefined_fn", n.s, n.s + n.n, "unique fn name");
  F->defined = 1;
  nvals = nblks = nbrefs = 0;
  u32 pslots[MAXP];
  F->np = parse_params(F->pt, pslots, 1);
  ws();
  if (pos + 1 >= srclen || src[pos] != '-' || src[pos + 1] != '>') fail("syntax", pos, pos, "->");
  pos += 2;
  F->ret = parse_type();
  expect('{');
  F->off = out.len;
  bind(F->label);
  emitn("\x55\x48\x89\xE5\x48\x81\xEC", 7);
  u32 frame_at = out.len;
  emit32(0);
  for (u8 i = 0, ni = 0, nf = 0; i < F->np; i++) {
    if (F->pt[i] == TF) vst(pslots[i], nf++);
    else st(pslots[i], int_arg_regs[ni++]);
  }
  int term = 1, first = 1;
  for (;;) {
    if (accept('}')) break;
    ws();
    u32 s = pos;
    if (pos >= srclen) fail("syntax", s, s, "}");
    if (peek() == '%') {
      if (term) fail("unreachable", s, s, "block label before instruction");
      parse_def();
      continue;
    }
    Str w = ident("instruction or block label");
    if (str_is(w, "br") || str_is(w, "ret") || str_is(w, "call")) {
      if (term) fail("unreachable", s, s, "block label before instruction");
      if (str_is(w, "br")) { parse_br(); term = 1; }
      else if (str_is(w, "call")) parse_call(TV, s);
      else {
        ws();
        if (peek() == '%' || peek() == '-' || (peek() >= '0' && peek() <= '9')) {
          Opnd o = operand();
          need(o, F->ret);
          if (o.type == TF) vld(0, o); else raw64(RAX, o);
        } else if (F->ret != TV) fail("type_mismatch", s, pos, tname[F->ret]);
        emit8(0xC9); emit8(0xC3);
        term = 1;
      }
      continue;
    }
    if (!term) fail("missing_terminator", s, s, "br|ret before next block");
    u32 b = blk_get(w);
    Blk *B = &blks[b];
    if (B->defined) fail("redefined_block", w.s, w.s + w.n, "unique block label");
    B->defined = 1;
    bind(B->label);
    u32 bslots[MAXP];
    B->np = peek() == '(' ? parse_params(B->pt, bslots, 0) : 0;
    if (first && B->np) fail("entry_params", w.s, pos, "entry block without params");
    expect(':');
    for (u32 i = B->np; i-- > 0;) { emit8(0x58); st(bslots[i], RAX); }
    first = 0;
    term = 0;
  }
  if (first) fail("empty_fn", n.s, n.s + n.n, "at least one block");
  if (!term) fail("missing_terminator", pos - 1, pos, "br|ret before }");
  put32(frame_at, (nvals * 8 + 15) & ~15u);
  for (u32 i = 0; i < nblks; i++)
    if (!blks[i].defined) fail("undef_block", blks[i].name.s, blks[i].name.s + blks[i].name.n, "defined block label");
  for (u32 i = 0; i < nbrefs; i++) {
    Ref r = brefs[i];
    Blk *B = &blks[r.target];
    if (r.na != B->np || memcmp(r.at, B->pt, r.na)) fail("block_args", r.s, r.e, "args matching block params");
  }
  F->size = out.len - F->off;
}

static void elf_header(void) {
  static const u8 ident_[16] = {0x7F, 'E', 'L', 'F', 2, 1, 1, 0};
  memcpy(out.b, ident_, 16);
  out.len = 16;
  emit16(2); emit16(0x3E); emit32(1);
  emit64(BASE_VADDR + CODE_OFF);
  emit64(EHDR_SIZE); emit64(0); emit32(0);
  emit16(EHDR_SIZE); emit16(PHDR_SIZE); emit16(1); emit16(0); emit16(0); emit16(0);
  emit32(1); emit32(5);
  emit64(0); emit64(BASE_VADDR); emit64(BASE_VADDR);
  emit64(0); emit64(0); emit64(0x1000);
}

static void finish_elf(void) {
  for (u32 i = 0; i < nfixups; i++) {
    Fixup f = fixups[i];
    if (labels[f.label] == NOLABEL) die("internal_unbound_label", "");
    put32(f.at, (u32)((i32)labels[f.label] - (i32)(f.at + 4)));
  }
  put64(EHDR_SIZE + 32, out.len);
  put64(EHDR_SIZE + 40, out.len);
}

static void compile(void) {
  for (;;) {
    ws();
    if (pos >= srclen) break;
    Str w = ident("fn");
    if (!str_is(w, "fn")) fail("syntax", w.s, w.s + w.n, "fn");
    parse_fn();
  }
  for (u32 i = 0; i < nfns; i++)
    if (!fns[i].defined) fail("undef_fn", fns[i].name.s, fns[i].name.s + fns[i].name.n, "defined fn");
  for (u32 i = 0; i < ncrefs; i++) {
    Ref r = crefs[i];
    Fn *F = &fns[r.target];
    if (r.na != F->np || memcmp(r.at, F->pt, r.na) || r.ret != F->ret) fail("call_sig", r.s, r.e, "args/result matching fn signature");
  }
  Fn *M = 0;
  for (u32 i = 0; i < nfns; i++) if (str_is(fns[i].name, "main")) M = &fns[i];
  if (!M) fail("no_main", srclen, srclen, "fn main() -> i64");
  if (M->np || M->ret != TI) fail("main_sig", M->name.s, M->name.s + 4, "fn main() -> i64");
  put64(24, BASE_VADDR + out.len);
  call_l(M->label);
  emitn("\x48\x89\xC7\xB8\x3C\x00\x00\x00\x0F\x05", 10);
}

static void print_map(void) {
  printf("{\"fns\":[");
  for (u32 i = 0; i < nfns; i++) {
    Fn *F = &fns[i];
    printf("%s{\"name\":\"%.*s\",\"params\":[", i ? "," : "", (int)F->name.n, src + F->name.s);
    for (u32 j = 0; j < F->np; j++) printf("%s\"%s\"", j ? "," : "", tname[F->pt[j]]);
    printf("],\"ret\":\"%s\",\"addr\":%llu,\"size\":%u}", tname[F->ret], (unsigned long long)(BASE_VADDR + F->off), F->size);
  }
  printf("]}\n");
}

static void read_file(const char *path) {
  int fd = open(path, O_RDONLY);
  if (fd < 0) die("open_failed", path);
  struct stat sb;
  fstat(fd, &sb);
  char *b = arena_alloc((u64)sb.st_size + 1, 64);
  ssize_t got = 0;
  while (got < sb.st_size) {
    ssize_t r = read(fd, b + got, (size_t)(sb.st_size - got));
    if (r <= 0) die("read_failed", path);
    got += r;
  }
  close(fd);
  src = b;
  srclen = (u32)sb.st_size;
}

static void write_file(const char *path) {
  int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0755);
  if (fd < 0) die("open_failed", path);
  if (write(fd, out.b, out.len) != (ssize_t)out.len) die("write_failed", path);
  close(fd);
  chmod(path, 0755);
}

int main(int argc, char **argv) {
  const char *outpath = "a.out", *inpath = 0;
  int map = 0;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "-o") && i + 1 < argc) outpath = argv[++i];
    else if (!strcmp(argv[i], "--map")) map = 1;
    else if (argv[i][0] != '-' && !inpath) inpath = argv[i];
    else die("bad_arg", argv[i]);
  }
  if (!inpath) die("no_input", "usage: rigc file.rig [-o out] [--map]");
  arena = mmap(0, ARENA_RESERVE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (arena == MAP_FAILED) die("mmap_failed", "");
  read_file(inpath);
  out.b = arena_alloc(1u << 28, 64);
  fixups = arena_alloc(sizeof(Fixup) * (1u << 22), 64);
  labels = arena_alloc(sizeof(u32) * (1u << 22), 64);
  vals = arena_alloc(sizeof(Val) * (1u << 20), 64);
  blks = arena_alloc(sizeof(Blk) * (1u << 18), 64);
  brefs = arena_alloc(sizeof(Ref) * (1u << 18), 64);
  fns = arena_alloc(sizeof(Fn) * (1u << 18), 64);
  crefs = arena_alloc(sizeof(Ref) * (1u << 20), 64);
  elf_header();
  compile();
  finish_elf();
  if (map) print_map();
  else write_file(outpath);
  return 0;
}
