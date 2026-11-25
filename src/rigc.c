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

#define ARENA_RESERVE (4ull << 30)
#define BASE_VADDR 0x400000ull
#define EHDR_SIZE 64u
#define PHDR_SIZE 56u
#define CODE_OFF (EHDR_SIZE + PHDR_SIZE)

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

typedef struct { u8 *b; u32 len; } Buf;

static Buf out;

static void emit8(u8 v) { out.b[out.len++] = v; }
static void emit16(u16 v) { emit8(v); emit8(v >> 8); }
static void emit32(u32 v) { emit16(v); emit16(v >> 16); }
static void emit64(u64 v) { emit32(v); emit32(v >> 32); }
static void put32(u32 at, u32 v) { memcpy(out.b + at, &v, 4); }
static void put64(u32 at, u64 v) { memcpy(out.b + at, &v, 8); }

typedef struct { u32 at; u32 label; } Fixup;

static Fixup *fixups;
static u32 nfixups;
static u32 *labels;

static void mov_r32_imm(u8 reg, u32 imm) { emit8(0xB8 + reg); emit32(imm); }
static void syscall_op(void) { emit8(0x0F); emit8(0x05); }
static void lea_rip(u8 reg, u32 label) {
  emit8(0x48); emit8(0x8D); emit8(0x05 | (reg << 3));
  fixups[nfixups++] = (Fixup){out.len, label};
  emit32(0);
}

enum { RAX = 0, RCX = 1, RDX = 2, RBX = 3, RSP = 4, RBP = 5, RSI = 6, RDI = 7 };
enum { SYS_WRITE = 1, SYS_EXIT = 60 };
enum { L_MSG = 0, NLABELS };

static void elf_header(void) {
  static const u8 ident[16] = {0x7F, 'E', 'L', 'F', 2, 1, 1, 0};
  memcpy(out.b, ident, 16);
  out.len = 16;
  emit16(2);
  emit16(0x3E);
  emit32(1);
  emit64(BASE_VADDR + CODE_OFF);
  emit64(EHDR_SIZE);
  emit64(0);
  emit32(0);
  emit16(EHDR_SIZE);
  emit16(PHDR_SIZE);
  emit16(1);
  emit16(0);
  emit16(0);
  emit16(0);
  emit32(1);
  emit32(5);
  emit64(0);
  emit64(BASE_VADDR);
  emit64(BASE_VADDR);
  emit64(0);
  emit64(0);
  emit64(0x1000);
}

static void patch_and_finish(void) {
  for (u32 i = 0; i < nfixups; i++) {
    Fixup f = fixups[i];
    put32(f.at, (u32)((i32)labels[f.label] - (i32)(f.at + 4)));
  }
  put64(EHDR_SIZE + 32, out.len);
  put64(EHDR_SIZE + 40, out.len);
}

static void emit_hello(void) {
  static const char msg[] = "hello\n";
  mov_r32_imm(RAX, SYS_WRITE);
  mov_r32_imm(RDI, 1);
  lea_rip(RSI, L_MSG);
  mov_r32_imm(RDX, sizeof msg - 1);
  syscall_op();
  mov_r32_imm(RAX, SYS_EXIT);
  mov_r32_imm(RDI, 42);
  syscall_op();
  labels[L_MSG] = out.len;
  for (u32 i = 0; i < sizeof msg - 1; i++) emit8((u8)msg[i]);
}

static void write_file(const char *path) {
  int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0755);
  if (fd < 0) die("open_failed", path);
  if (write(fd, out.b, out.len) != (ssize_t)out.len) die("write_failed", path);
  close(fd);
  chmod(path, 0755);
}

int main(int argc, char **argv) {
  const char *outpath = "a.out";
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "-o") && i + 1 < argc) outpath = argv[++i];
    else die("bad_arg", argv[i]);
  }
  arena = mmap(0, ARENA_RESERVE, PROT_READ | PROT_WRITE,
               MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (arena == MAP_FAILED) die("mmap_failed", "");
  out.b = arena_alloc(1u << 26, 64);
  fixups = arena_alloc(sizeof(Fixup) * (1u << 20), 64);
  labels = arena_alloc(sizeof(u32) * NLABELS, 64);
  elf_header();
  emit_hello();
  patch_and_finish();
  write_file(outpath);
  return 0;
}
