#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/futex.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <limits.h>
#include <sys/wait.h>
#include <signal.h>
#include <sys/prctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <drm/drm.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include <vulkan/vulkan.h>

enum {
  C_REQ = 0, C_DONE = 8, C_CMD = 16, C_STATUS = 24, C_SPV_OFF = 32, C_GX = 40, C_GY = 48, C_GZ = 56,
  C_DEV_BASE = 64, C_HEAP_OFF = 72, C_READY = 80, C_MODE = 88, C_FORCE_COPY = 96, C_PC = 128, C_NAME = 256, PC_BYTES = 128
};
enum { CMD_DISPATCH = 1, CMD_QUIT = 2, CMD_SUBMIT, CMD_PREPARE, CMD_TEX_CREATE, CMD_TEX_DESTROY, CMD_TEX_EXPORT, CMD_TEX_INFO };
enum { C_SUBGROUP = 848, C_STORAGE16 = 856, C_SPEC = 864, C_NONUNIFORM = 936, C_SPV_GEN = 944, STEP_INDIRECT = 11, STEP_INDIRECT_REUSE = 12, MAX_PUBLISHED = 16 };
enum { CMD_CHAIN = 13, CMD_CHAIN_POLL = 14, CMD_CHAIN_WAIT = 15, CMD_CHAIN_STEPS = 16, NCHAIN = 4 };
enum { C_GC_COUNT = 816, C_GC_ON = 824, C_GC_REC = 2048, GC_MAX = 256, GC_REC = 32, GC_COPY = 16, GC_PRINT = 8, PC_RING = 128 };
enum { CMD_TIMELINE = 9, C_SIGNAL = 792, C_TL_FD = 800, C_TL_MODE = 808, TL_SYNC_FILE = 1, TL_CPU = 2 };
enum { C_PCACHE = 776, C_PCACHE_BYTES = 784, PC_OFF = 0, PC_LOADED = 1, PC_EMPTY = 2, PC_REJECTED = 3, PC_MAX_FILE = 256 << 20 };
enum { C_EXPORTS = 720, C_EXPORT_SKIP = 728, C_EXPORT_MODS = 1024, C_EXPORT_INFO = 1600, MAX_EXPORT_MODS = 64 };

enum { C_VRAM_SIZE = 104, C_VRAM = 112, C_COUNT = 120, C_PARENT = 536, C_NS = 544, C_FAULT = 552,
       LIST_OFF = 1052672, STEP_SIZE = 512, MAX_STEPS = 2048, C_TEX_BYTES = 560, C_ATOMIC_ADD = 568, C_TEXTURES = 584, C_TEX_ARGS = 736 };
typedef struct {
  uint64_t kind, a, b, c;
  uint8_t pc[PC_BYTES];
  char name[256];
  uint64_t ns, smask;
  uint32_t sval[16];
  uint64_t reserved[2];
} Step;
_Static_assert(sizeof(Step) == STEP_SIZE, "wire size");
static VkBuffer vbuf;
static VkDeviceMemory vmem;
static VkQueryPool queries;
static uint32_t timestamp_bits;
static VkPhysicalDeviceProperties props;
static uint32_t active_seq;
static uint8_t *shm;
static uint64_t shm_size, heap_off, heap_size;
static VkInstance inst;
static VkPhysicalDevice pd;
static VkDevice dev;
static VkQueue queue;
static VkCommandPool cpool;
static VkCommandBuffer cmd;
static VkFence fence;
static VkPipelineLayout layout;
static VkBuffer buf;
static VkDeviceMemory mem;
static void *devmap;
static int copy_mode;

typedef struct { uint64_t hash; char name[256]; VkShaderModule sm; VkPipeline pipe; uint32_t smask, sval[16]; } Pipe;
static Pipe *pipes;
static size_t capacity;
static size_t npipes;

static VkBuffer gcbuf;
static VkDeviceMemory gcmem;
static uint8_t *gcmap;
static uint64_t gc_addr;
static int gc_ok, nu_sampled, nu_storage;
static int trace_time;
static uint64_t now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000 + (uint64_t)t.tv_nsec / 1000; }
static void trace(const char *what, const char *name, uint64_t t0) { if (trace_time) fprintf(stderr, "{\"rigvk_time\":\"%s\",\"name\":\"%s\",\"us\":%llu}\n", what, name, (unsigned long long)(now_us() - t0)); }
static volatile uint64_t *ctl(uint32_t off) { return (volatile uint64_t *)(shm + off); }

static void import_env(uint64_t parent) {
  char path[64];
  snprintf(path, sizeof path, "/proc/%llu/environ", (unsigned long long)parent);
  FILE *f = fopen(path, "rbe");
  if (!f) return;
  size_t cap = 1 << 20, n = 0;
  char *b = malloc(cap + 1);
  if (b) n = fread(b, 1, cap, f);
  fclose(f);
  if (!b) return;
  if (n == cap) while (n && b[n - 1]) --n;
  b[n] = 0;
  for (size_t i = 0; i < n; i += strlen(b + i) + 1)
    if (strchr(b + i, '=')) putenv(b + i);
}
static __thread const char *building;
static const char *active_build[64];
static uint64_t active_t0[64];
static char active_nm[64][256];
static void fault_wake(uint64_t status) {
  if (!shm) return;
  __atomic_store_n((uint64_t *)(shm + C_STATUS), status, __ATOMIC_RELEASE);
  __atomic_store_n((uint64_t *)(shm + C_FAULT), status, __ATOMIC_RELEASE);
  if (active_seq) { __atomic_store_n((uint64_t *)(shm + C_DONE), (uint64_t)active_seq, __ATOMIC_RELEASE); syscall(SYS_futex, shm + C_DONE, FUTEX_WAKE, 0x7fffffff, 0, 0, 0); }
  __atomic_store_n((uint64_t *)(shm + C_READY), (uint64_t)-1, __ATOMIC_RELEASE);
  syscall(SYS_futex, shm + C_READY, FUTEX_WAKE, 0x7fffffff, 0, 0, 0);
}
static void put_s(char *b, size_t *n, size_t cap, const char *t) { while (*t && *n + 1 < cap) b[(*n)++] = *t++; }
static void crash_handler(int sig) {
  static int crashing;
  if (__atomic_exchange_n(&crashing, 1, __ATOMIC_ACQ_REL)) for (;;) pause();
  char b[512];
  size_t n = 0;
  char d[4] = {(char)('0' + sig / 10 % 10), (char)('0' + sig % 10), 0, 0};
  put_s(b, &n, sizeof b, "{\"err\":\"rigvk_driver_crash\",\"signal\":");
  put_s(b, &n, sizeof b, sig >= 10 ? d : d + 1);
  put_s(b, &n, sizeof b, ",\"entry\":");
  const char *e = building;
  unsigned na = 0;
  if (!e)
    for (unsigned i = 0; i < 64; i++) {
      const char *a = __atomic_load_n(&active_build[i], __ATOMIC_ACQUIRE);
      if (a) { e = a; na++; }
    }
  if (na > 1) e = NULL;
  if (e) { put_s(b, &n, sizeof b, "\""); for (const char *p = e; *p && n + 40 < sizeof b; p++) if (*p != '"' && *p != '\\') b[n++] = *p; put_s(b, &n, sizeof b, "\""); }
  else put_s(b, &n, sizeof b, "null");
  if (na > 1) { char c[4] = {(char)('0' + na / 10 % 10), (char)('0' + na % 10), 0, 0}; put_s(b, &n, sizeof b, ",\"active\":"); put_s(b, &n, sizeof b, na >= 10 ? c : c + 1); }
  put_s(b, &n, sizeof b, "}\n");
  if (write(2, b, n) < 0) {}
  fault_wake((uint64_t)-8);
  signal(sig, SIG_DFL);
  raise(sig);
}
static void *alt_stack(void) {
  stack_t cur;
  if (!sigaltstack(NULL, &cur) && !(cur.ss_flags & SS_DISABLE)) return NULL;
  void *p = malloc(65536);
  stack_t ss = {.ss_sp = p, .ss_size = 65536};
  if (p && sigaltstack(&ss, NULL)) { free(p); p = NULL; }
  return p;
}
static void alt_stack_free(void *p) {
  if (!p) return;
  stack_t ss = {.ss_flags = SS_DISABLE};
  sigaltstack(&ss, NULL);
  free(p);
}
static void crash_guard(void) {
  alt_stack();
  struct sigaction sa = {.sa_handler = crash_handler, .sa_flags = SA_ONSTACK};
  sigemptyset(&sa.sa_mask);
  int sigs[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT};
  for (unsigned i = 0; i < sizeof sigs / sizeof sigs[0]; i++) sigaction(sigs[i], &sa, NULL);
}
static uint64_t guard_mb, guard_ms;
static uint64_t rss_anon_mb(void) {
  char b[4096];
  int fd = open("/proc/self/status", O_RDONLY | O_CLOEXEC);
  if (fd < 0) return 0;
  ssize_t n = read(fd, b, sizeof b - 1);
  close(fd);
  if (n <= 0) return 0;
  b[n] = 0;
  char *p = strstr(b, "RssAnon:");
  return p ? strtoull(p + 8, NULL, 10) / 1024 : 0;
}
static void *guard_loop(void *arg) {
  (void)arg;
  for (;;) {
    struct timespec ts = {0, 10000000L};
    nanosleep(&ts, NULL);
    unsigned na = 0, one = 64, old = 64;
    uint64_t now = now_us(), worst = 0, t0s[64];
    for (unsigned i = 0; i < 64; i++) {
      t0s[i] = __atomic_load_n(&active_t0[i], __ATOMIC_ACQUIRE);
      if (!t0s[i]) continue;
      na++; one = i;
      if (now > t0s[i] && now - t0s[i] >= worst) { worst = now - t0s[i]; old = i; }
    }
    if (!na) continue;
    char b[640];
    int n = 0;
    unsigned slot = 64;
    if (guard_ms && old < 64 && worst / 1000 >= guard_ms) {
      slot = old;
      n = snprintf(b, sizeof b, "{\"err\":\"rigvk_compile_limit\",\"limit\":\"time\",\"max_s\":%llu,\"elapsed_ms\":%llu,\"entry\":\"%s\"}\n",
                   (unsigned long long)(guard_ms / 1000), (unsigned long long)(worst / 1000), active_nm[old]);
    } else if (guard_mb) {
      uint64_t mb = rss_anon_mb();
      if (mb > guard_mb) {
        n = snprintf(b, sizeof b, "{\"err\":\"rigvk_compile_limit\",\"limit\":\"memory\",\"max_mb\":%llu,\"rss_anon_mb\":%llu,\"entry\":", (unsigned long long)guard_mb, (unsigned long long)mb);
        if (na == 1) { slot = one; n += snprintf(b + n, sizeof b - n, "\"%s\"}\n", active_nm[one]); }
        else n += snprintf(b + n, sizeof b - n, "null,\"active\":%u}\n", na);
      }
    }
    if (n <= 0) continue;
    if (slot < 64 ? __atomic_load_n(&active_t0[slot], __ATOMIC_ACQUIRE) != t0s[slot] : 0) continue;
    if (write(2, b, (size_t)n) < 0) {}
    fault_wake((uint64_t)-9);
    _exit(1);
  }
  return NULL;
}
static void compile_guard(void) {
  const char *m = getenv("RIGVK_COMPILE_MAX_MB"), *s = getenv("RIGVK_COMPILE_MAX_S");
  long long mb = m ? strtoll(m, NULL, 10) : 0, sec = s ? strtoll(s, NULL, 10) : 0;
  guard_mb = mb > 0 ? (uint64_t)mb : 0;
  guard_ms = sec > 0 ? (uint64_t)(sec > 86400 ? 86400 : sec) * 1000 : 0;
  if (!guard_mb && !guard_ms) return;
  pthread_t t;
  if (!pthread_create(&t, NULL, guard_loop, NULL)) pthread_detach(t);
}
static void wake(uint32_t off) { syscall(SYS_futex, shm + off, FUTEX_WAKE, 0x7fffffff, 0, 0, 0); }
static void wait_change(uint32_t off, uint32_t seen) { syscall(SYS_futex, shm + off, FUTEX_WAIT, seen, 0, 0, 0); }

static int drm_fd = -1, tl_mode, sem_fd_ok;
static uint32_t tl_handle, tl_tmp;
static uint64_t pending_point;
static VkSemaphore tl_sem;
static PFN_vkGetSemaphoreFdKHR get_semaphore_fd;
static char render_node[64] = "/dev/dri/renderD128";
static int tl_settle(void);
static char vk_extra[256];
static void vkfail(const char *call, VkResult r) {
  fprintf(stderr, "{\"err\":\"vk\",\"call\":\"%s\",\"result\":%d%s}\n", call, (int)r, vk_extra);
  tl_settle();
  int status = r == VK_ERROR_DEVICE_LOST ? -4 :
               (r == VK_ERROR_OUT_OF_DEVICE_MEMORY || r == VK_ERROR_OUT_OF_HOST_MEMORY || vk_extra[0]) ? -3 : -1;
  *ctl(C_STATUS) = status;
  __atomic_store_n(ctl(C_FAULT), status, __ATOMIC_RELEASE);
  if (active_seq) {
    __atomic_store_n(ctl(C_DONE), active_seq, __ATOMIC_RELEASE);
    wake(C_DONE);
  }
  __atomic_store_n(ctl(C_READY), (uint64_t)-1, __ATOMIC_RELEASE);
  wake(C_READY);
  _exit(1);
}
#define VK(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) vkfail(#call, r_); } while (0)

static uint32_t find_mem(uint32_t bits, VkMemoryPropertyFlags want) {
  VkPhysicalDeviceMemoryProperties mp;
  vkGetPhysicalDeviceMemoryProperties(pd, &mp);
  for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
    if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) return i;
  return UINT32_MAX;
}

static int has_ext(const char *name) {
  uint32_t n = 0;
  VK(vkEnumerateDeviceExtensionProperties(pd, 0, &n, 0));
  VkExtensionProperties *e = calloc(n, sizeof *e);
  if (n && !e) vkfail("extensions", VK_ERROR_OUT_OF_HOST_MEMORY);
  VK(vkEnumerateDeviceExtensionProperties(pd, 0, &n, e));
  int found = 0;
  for (uint32_t i = 0; i < n; i++) if (!strcmp(e[i].extensionName, name)) found = 1;
  free(e);
  return found;
}

enum { TEX3_COUNT = 128, TEX2_COUNT = 32, TEX_COUNT = TEX3_COUNT + TEX2_COUNT };
static const VkFormat formats[] = {
  VK_FORMAT_R16_SFLOAT, VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT,
  VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT, VK_FORMAT_R8_UNORM, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_A2B10G10R10_UNORM_PACK32
};
static const uint32_t texel_bytes[] = {2, 4, 8, 4, 16, 1, 4, 4};
typedef struct {
  VkImage image;
  VkImageView sampled, storage;
  VkDeviceMemory memory;
  VkExtent3D extent;
  VkDeviceSize bytes;
  uint32_t format, levels, sampler;
  int initialized, export_fd, foreign;
  uint64_t fourcc, modifier, stride, offset, plane_size;
} Texture;
static int export_support;
static uint32_t qfam;
static PFN_vkGetMemoryFdKHR get_memory_fd;
static PFN_vkGetImageDrmFormatModifierPropertiesEXT get_image_modifier;
static Texture textures[TEX_COUNT], dummy[2];
static VkSampler samplers[4];
static VkDescriptorSetLayout set_layout;
static VkDescriptorPool descriptor_pool;
static VkDescriptorSet descriptors;
static int memory_budget;

static void free_texture(Texture *t) {
  if (t->export_fd > 0) close(t->export_fd);
  vkDestroyImageView(dev, t->sampled, NULL);
  vkDestroyImageView(dev, t->storage, NULL);
  vkDestroyImage(dev, t->image, NULL);
  vkFreeMemory(dev, t->memory, NULL);
  *t = (Texture){0};
}

static int fits_budget_n(uint32_t mt, VkDeviceSize bytes, VkDeviceSize *nums) {
  VkPhysicalDeviceMemoryBudgetPropertiesEXT budget = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
  VkPhysicalDeviceMemoryProperties2 mp = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, .pNext = memory_budget ? &budget : NULL};
  vkGetPhysicalDeviceMemoryProperties2(pd, &mp);
  uint32_t heap = UINT32_MAX;
  if (mt < mp.memoryProperties.memoryTypeCount) heap = mp.memoryProperties.memoryTypes[mt].heapIndex;
  else
    for (uint32_t i = 0; i < mp.memoryProperties.memoryHeapCount; ++i)
      if ((mp.memoryProperties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) && (heap == UINT32_MAX || mp.memoryProperties.memoryHeaps[i].size > mp.memoryProperties.memoryHeaps[heap].size)) heap = i;
  if (heap == UINT32_MAX) heap = 0;
  if (nums) { nums[0] = budget.heapBudget[heap]; nums[1] = budget.heapUsage[heap]; nums[2] = mp.memoryProperties.memoryHeaps[heap].size; }
  if (!memory_budget) return 1;
  return budget.heapUsage[heap] <= budget.heapBudget[heap] && bytes <= budget.heapBudget[heap] - budget.heapUsage[heap];
}
static int fits_budget(uint32_t mt, VkDeviceSize bytes) { return fits_budget_n(mt, bytes, NULL); }
typedef struct { uint64_t t0, delay, limit, waited, ddelay; int slept, mem, tries; } VWait;
enum { DEV_MAX_RETRIES = 40, DEV_DELAY0_MS = 250, DEV_DELAY_MAX_MS = 5000 };
static void vw_init(VWait *v) {
  const char *e = getenv("RIGVK_VRAM_WAIT_MS");
  long long lim = e ? strtoll(e, NULL, 10) : 0;
  *v = (VWait){.t0 = now_us(), .delay = 10, .limit = lim < 0 ? 0 : lim > 3600000 ? 3600000 : (uint64_t)lim};
}
static int vw_again(VWait *v) {
  if (v->waited >= v->limit) return 0;
  uint64_t d = v->delay < v->limit - v->waited ? v->delay : v->limit - v->waited;
  struct timespec ts = {(time_t)(d / 1000), (long)(d % 1000) * 1000000L};
  nanosleep(&ts, NULL);
  v->waited += d;
  v->delay = v->delay * 2 > 500 ? 500 : v->delay * 2;
  if (!v->slept) v->t0 = now_us() - d * 1000;
  v->slept = 1;
  return 1;
}
static void vw_done(VWait *v, const char *what) { if (v->slept) trace("vram_wait", what, v->t0); v->slept = 0; }
static VWait *open_wait;
static void oom_numbers(char *b, size_t n, uint32_t mt, VkDeviceSize asked, uint64_t waited) {
  VkDeviceSize nums[3] = {0, 0, 0};
  fits_budget_n(mt, asked, nums);
  snprintf(b, n, ",\"asked\":%llu,\"budget\":%llu,\"in_use\":%llu,\"heap\":%llu,\"waited_ms\":%llu",
           (unsigned long long)asked, (unsigned long long)nums[0], (unsigned long long)nums[1], (unsigned long long)nums[2], (unsigned long long)waited);
}
static int dev_again(VWait *v) {
  static uint64_t rng;
  static int maxr = -1;
  if (maxr < 0) {
    const char *e = getenv("RIGVK_DEVICE_RETRIES");
    char *end = NULL;
    long m = e && *e ? strtol(e, &end, 10) : DEV_MAX_RETRIES;
    if (end && *end) m = DEV_MAX_RETRIES;
    maxr = m < 0 ? 0 : m > DEV_MAX_RETRIES ? DEV_MAX_RETRIES : (int)m;
  }
  if (v->tries >= maxr || v->waited >= v->limit) return 0;
  if (!rng) rng = now_us() ^ ((uint64_t)getpid() << 32) ^ 0x9E3779B97F4A7C15ull;
  rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
  uint64_t base = v->ddelay ? v->ddelay : DEV_DELAY0_MS;
  uint64_t d = base * 3 / 4 + rng % (base / 2 + 1);
  if (d > v->limit - v->waited) d = v->limit - v->waited;
  struct timespec ts = {(time_t)(d / 1000), (long)(d % 1000) * 1000000L};
  nanosleep(&ts, NULL);
  v->waited += d;
  v->tries++;
  v->ddelay = base * 2 > DEV_DELAY_MAX_MS ? DEV_DELAY_MAX_MS : base * 2;
  if (!v->slept) v->t0 = now_us() - d * 1000;
  v->slept = 1;
  return 1;
}
static int vram_retry(VWait *v, VkResult r, int device, uint32_t mt, VkDeviceSize asked) {
  v->mem = r == VK_ERROR_OUT_OF_DEVICE_MEMORY || (device && (r == VK_ERROR_INITIALIZATION_FAILED || r == VK_ERROR_OUT_OF_HOST_MEMORY));
  if (!v->mem) return 0;
  if (device) return dev_again(v);
  VkDeviceSize nums[3] = {0, 0, 0};
  fits_budget_n(mt, asked, nums);
  if (asked > nums[2]) return 0;
  return vw_again(v);
}
static const char *dev_why(VkResult r) {
  VkDeviceSize nums[3] = {0, 0, 0};
  fits_budget_n(UINT32_MAX, 0, nums);
  return r == VK_ERROR_OUT_OF_HOST_MEMORY ? "host_memory" : r == VK_ERROR_OUT_OF_DEVICE_MEMORY ? "vram" :
         !memory_budget ? "unknown" : nums[0] > nums[1] && nums[0] - nums[1] >= ((VkDeviceSize)512 << 20) ? "contexts" : "vram";
}
static void dev_reason(char *b, size_t n, VkResult r, int tries) {
  size_t l = strlen(b);
  snprintf(b + l, n - l, ",\"reason\":\"%s\",\"attempts\":%d", dev_why(r), tries + 1);
}
#define VKMW(v, call, mt, asked, device) do { VkResult r_; \
  while (vram_retry(&(v), r_ = (call), (device), (mt), (asked))) {} \
  if (r_ != VK_SUCCESS && (v).mem) oom_numbers(vk_extra, sizeof vk_extra, (mt), (asked), (v).waited); \
  if (r_ != VK_SUCCESS && (v).mem && (device)) dev_reason(vk_extra, sizeof vk_extra, r_, (v).tries); \
  if (r_ != VK_SUCCESS) { vkfail(#call, r_); } \
  vw_done(&(v), #call); } while (0)
#define VKM(call, mt, asked, device) do { VWait vv_, *vp_ = open_wait; if (!vp_) { vw_init(&vv_); vp_ = &vv_; } VKMW(*vp_, call, mt, asked, device); } while (0)
static void wait_budget(VWait *v, uint32_t mt, VkDeviceSize bytes) {
  while (!fits_budget(mt, bytes))
    if (!vw_again(v)) {
      oom_numbers(vk_extra, sizeof vk_extra, mt, bytes, v->waited);
      vkfail("vram_budget", VK_ERROR_OUT_OF_DEVICE_MEMORY);
    }
}
static uint32_t oom_mt = UINT32_MAX;
static VkDeviceSize oom_ask;

static VkResult make_texture(Texture *t, int is2d, uint64_t w, uint64_t h, uint64_t d, uint64_t options) {
  uint32_t fmt = options & 255, levels = (options >> 8) & 255;
  if (options >> 18 || fmt >= sizeof(formats)/sizeof(formats[0]) || !levels || !w || !h || !d || (is2d && d != 1))
    return VK_ERROR_FORMAT_NOT_SUPPORTED;
  VkImageCreateInfo im = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = is2d ? VK_IMAGE_TYPE_2D : VK_IMAGE_TYPE_3D,
    .format = formats[fmt], .mipLevels = levels, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
    .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT};
  VkImageFormatProperties caps;
  VkResult r = vkGetPhysicalDeviceImageFormatProperties(pd, im.format, im.imageType, im.tiling, im.usage, 0, &caps);
  if (r != VK_SUCCESS) return r;
  if (w > caps.maxExtent.width || h > caps.maxExtent.height || d > caps.maxExtent.depth || levels > caps.maxMipLevels ||
      (w | h | d) >> (levels-1) == 0) return VK_ERROR_FORMAT_NOT_SUPPORTED;
  VkFormatProperties fp;
  vkGetPhysicalDeviceFormatProperties(pd, im.format, &fp);
  VkFormatFeatureFlags need = VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
  if (levels > 1) need |= VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT;
  if ((fp.optimalTilingFeatures & need) != need) return VK_ERROR_FORMAT_NOT_SUPPORTED;
  im.extent = (VkExtent3D){w,h,d};
  *t = (Texture){.extent = im.extent, .format = fmt, .levels = levels, .sampler = options >> 16};
  r = vkCreateImage(dev, &im, NULL, &t->image);
  if (r != VK_SUCCESS) return r;
  VkMemoryRequirements req;
  vkGetImageMemoryRequirements(dev, t->image, &req);
  uint32_t mt = find_mem(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  oom_mt = mt; oom_ask = req.size;
  if (mt == UINT32_MAX) return VK_ERROR_FORMAT_NOT_SUPPORTED;
  if (!fits_budget(mt, req.size)) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
  VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = mt};
  r = vkAllocateMemory(dev, &ai, NULL, &t->memory);
  if (r != VK_SUCCESS) return r;
  t->bytes = req.size;
  r = vkBindImageMemory(dev, t->image, t->memory, 0);
  if (r != VK_SUCCESS) return r;
  VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = t->image,
    .viewType = is2d ? VK_IMAGE_VIEW_TYPE_2D : VK_IMAGE_VIEW_TYPE_3D, .format = im.format,
    .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1}};
  r = vkCreateImageView(dev, &vi, NULL, &t->sampled);
  if (r != VK_SUCCESS) return r;
  vi.subresourceRange.levelCount = 1;
  return vkCreateImageView(dev, &vi, NULL, &t->storage);
}

static int fourcc_format(uint64_t fourcc) {
  switch (fourcc) {
  case 0x34324241: case 0x34324258: return 6;
  case 0x30334241: case 0x30334258: return 7;
  case 0x48344241: case 0x48344258: return 2;
  default: return -1;
  }
}

static VkResult make_export(Texture *t, uint64_t w, uint64_t h, uint64_t fourcc, const volatile uint64_t *mods, uint64_t nmods) {
  int fmt = fourcc_format(fourcc);
  if (!export_support || fmt < 0 || !w || !h || !nmods || nmods > MAX_EXPORT_MODS) return VK_ERROR_FORMAT_NOT_SUPPORTED;
  VkFormat vf = formats[fmt];
  VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  VkFormatFeatureFlags need = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
  VkDrmFormatModifierPropertiesEXT mp[MAX_EXPORT_MODS * 2];
  VkDrmFormatModifierPropertiesListEXT ml = {.sType = VK_STRUCTURE_TYPE_DRM_FORMAT_MODIFIER_PROPERTIES_LIST_EXT};
  VkFormatProperties2 fp = {.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2, .pNext = &ml};
  vkGetPhysicalDeviceFormatProperties2(pd, vf, &fp);
  if (ml.drmFormatModifierCount > MAX_EXPORT_MODS * 2) ml.drmFormatModifierCount = MAX_EXPORT_MODS * 2;
  ml.pDrmFormatModifierProperties = mp;
  vkGetPhysicalDeviceFormatProperties2(pd, vf, &fp);
  uint64_t cand[MAX_EXPORT_MODS];
  uint32_t nc = 0;
  for (uint64_t i = 0; i < nmods; ++i)
    for (uint32_t k = 0; k < ml.drmFormatModifierCount; ++k) {
      if (mp[k].drmFormatModifier != mods[i] || mp[k].drmFormatModifierPlaneCount != 1 || (mp[k].drmFormatModifierTilingFeatures & need) != need) continue;
      VkPhysicalDeviceImageDrmFormatModifierInfoEXT mi = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_DRM_FORMAT_MODIFIER_INFO_EXT,
        .drmFormatModifier = mods[i], .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
      VkPhysicalDeviceExternalImageFormatInfo ei = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO, .pNext = &mi,
        .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
      VkPhysicalDeviceImageFormatInfo2 ii = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2, .pNext = &ei, .format = vf,
        .type = VK_IMAGE_TYPE_2D, .tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT, .usage = usage};
      VkExternalImageFormatProperties ep = {.sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
      VkImageFormatProperties2 ip = {.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2, .pNext = &ep};
      if (vkGetPhysicalDeviceImageFormatProperties2(pd, &ii, &ip) != VK_SUCCESS) continue;
      if (!(ep.externalMemoryProperties.externalMemoryFeatures & VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT)) continue;
      if (w > ip.imageFormatProperties.maxExtent.width || h > ip.imageFormatProperties.maxExtent.height) continue;
      int dup = 0;
      for (uint32_t q = 0; q < nc; ++q) dup |= cand[q] == mods[i];
      if (!dup) cand[nc++] = mods[i];
    }
  if (!nc) return VK_ERROR_FORMAT_NOT_SUPPORTED;
  VkImageDrmFormatModifierListCreateInfoEXT ml2 = {.sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_LIST_CREATE_INFO_EXT, .drmFormatModifierCount = nc, .pDrmFormatModifiers = cand};
  VkExternalMemoryImageCreateInfo emi = {.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, .pNext = &ml2, .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
  VkImageCreateInfo im = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .pNext = &emi, .imageType = VK_IMAGE_TYPE_2D, .format = vf,
    .extent = {w, h, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT, .usage = usage};
  *t = (Texture){.extent = im.extent, .format = (uint32_t)fmt, .levels = 1, .fourcc = fourcc};
  VkResult r = vkCreateImage(dev, &im, NULL, &t->image);
  if (r != VK_SUCCESS) return r;
  VkMemoryRequirements req;
  vkGetImageMemoryRequirements(dev, t->image, &req);
  uint32_t mt = find_mem(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  oom_mt = mt; oom_ask = req.size;
  if (mt == UINT32_MAX) return VK_ERROR_FORMAT_NOT_SUPPORTED;
  if (!fits_budget(mt, req.size)) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
  VkMemoryDedicatedAllocateInfo ded = {.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, .image = t->image};
  VkExportMemoryAllocateInfo ex = {.sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO, .pNext = &ded, .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
  VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &ex, .allocationSize = req.size, .memoryTypeIndex = mt};
  r = vkAllocateMemory(dev, &ai, NULL, &t->memory);
  if (r != VK_SUCCESS) return r;
  t->bytes = req.size;
  r = vkBindImageMemory(dev, t->image, t->memory, 0);
  if (r != VK_SUCCESS) return r;
  VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = t->image, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = vf,
    .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
  r = vkCreateImageView(dev, &vi, NULL, &t->sampled);
  if (r != VK_SUCCESS) return r;
  r = vkCreateImageView(dev, &vi, NULL, &t->storage);
  if (r != VK_SUCCESS) return r;
  VkImageDrmFormatModifierPropertiesEXT ip = {.sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_PROPERTIES_EXT};
  r = get_image_modifier(dev, t->image, &ip);
  if (r != VK_SUCCESS) return r;
  t->modifier = ip.drmFormatModifier;
  VkImageSubresource sub = {VK_IMAGE_ASPECT_MEMORY_PLANE_0_BIT_EXT, 0, 0};
  VkSubresourceLayout lay;
  vkGetImageSubresourceLayout(dev, t->image, &sub, &lay);
  t->stride = lay.rowPitch;
  t->offset = lay.offset;
  t->plane_size = lay.size;
  VkMemoryGetFdInfoKHR gi = {.sType = VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR, .memory = t->memory, .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
  int fd = -1;
  r = get_memory_fd(dev, &gi, &fd);
  if (r != VK_SUCCESS) return r;
  t->export_fd = fd;
  return VK_SUCCESS;
}

static void export_info(uint64_t id, const Texture *t) {
  volatile uint64_t *o = ctl(C_EXPORT_INFO);
  o[0] = (uint64_t)t->export_fd; o[1] = t->fourcc; o[2] = t->modifier; o[3] = t->stride; o[4] = t->offset;
  o[5] = t->extent.width; o[6] = t->extent.height; o[7] = t->plane_size; o[8] = id;
}

static void bind_texture(uint32_t id, const Texture *t) {
  uint32_t binding = id < TEX3_COUNT ? 0 : 2, slot = id < TEX3_COUNT ? id : id - TEX3_COUNT;
  VkDescriptorImageInfo infos[] = {{samplers[t->sampler], t->sampled, VK_IMAGE_LAYOUT_GENERAL}, {0, t->storage, VK_IMAGE_LAYOUT_GENERAL}};
  VkWriteDescriptorSet writes[2];
  for (uint32_t i = 0; i < 2; ++i)
    writes[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = descriptors,
      .dstBinding = binding+i, .dstArrayElement = slot, .descriptorCount = 1,
      .descriptorType = i ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = infos+i};
  vkUpdateDescriptorSets(dev, 2, writes, 0, NULL);
}

static void init_textures(void) {
  VkDescriptorSetLayoutBinding bindings[4];
  for (uint32_t i = 0; i < 4; ++i) {
    bindings[i] = (VkDescriptorSetLayoutBinding){.binding = i, .descriptorType = (i & 1) ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
      .descriptorCount = i < 2 ? TEX3_COUNT : TEX2_COUNT, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT};
    VkFilter filter = (i & 1) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    VkSamplerAddressMode address = (i & 2) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkSamplerCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = filter, .minFilter = filter,
      .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR, .addressModeU = address, .addressModeV = address, .addressModeW = address,
      .maxLod = VK_LOD_CLAMP_NONE, .borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK};
    VK(vkCreateSampler(dev, &si, NULL, &samplers[i]));
  }
  VkDescriptorSetLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 4, .pBindings = bindings};
  VK(vkCreateDescriptorSetLayout(dev, &li, NULL, &set_layout));
  VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,TEX_COUNT},{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,TEX_COUNT}};
  VkDescriptorPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 2, .pPoolSizes = sizes};
  VK(vkCreateDescriptorPool(dev, &pi, NULL, &descriptor_pool));
  VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = descriptor_pool, .descriptorSetCount = 1, .pSetLayouts = &set_layout};
  VK(vkAllocateDescriptorSets(dev, &ai, &descriptors));
  for (int i = 0; i < 2; ++i) VKM((free_texture(&dummy[i]), make_texture(&dummy[i], i, 1, 1, 1, 0x103)), oom_mt, oom_ask, 0);
  for (uint32_t i = 0; i < TEX_COUNT; ++i) bind_texture(i, &dummy[i >= TEX3_COUNT]);
}

static int texture_request(int create) {
  uint64_t id = *ctl(C_TEX_ARGS);
  if (!descriptors || id >= TEX_COUNT || (!create && !textures[id].image) || (create == 2 && id < TEX3_COUNT)) return -1;
  Texture t = {0};
  if (create) {
    VkResult r;
    VWait v;
    vw_init(&v);
    for (;;) {
      oom_mt = UINT32_MAX; oom_ask = 0;
      if (create == 2) {
        uint64_t n = *ctl(C_EXPORT_MODS);
        r = n > MAX_EXPORT_MODS ? VK_ERROR_FORMAT_NOT_SUPPORTED : make_export(&t, *ctl(C_TEX_ARGS+8), *ctl(C_TEX_ARGS+16), *ctl(C_TEX_ARGS+24), ctl(C_EXPORT_MODS+8), n);
      } else r = make_texture(&t, id >= TEX3_COUNT, *ctl(C_TEX_ARGS+8), *ctl(C_TEX_ARGS+16), *ctl(C_TEX_ARGS+24), *ctl(C_TEX_ARGS+32));
      if (r != VK_ERROR_OUT_OF_DEVICE_MEMORY) break;
      free_texture(&t);
      if (!vram_retry(&v, r, 0, oom_mt, oom_ask)) break;
    }
    if (r == VK_SUCCESS) vw_done(&v, "texture");
    if (r != VK_SUCCESS) {
      if (r == VK_ERROR_DEVICE_LOST) vkfail("texture", r);
      free_texture(&t);
      char nums[256] = "";
      if (r == VK_ERROR_OUT_OF_DEVICE_MEMORY) oom_numbers(nums, sizeof nums, oom_mt, oom_ask, v.waited);
      if (create != 2 || r != VK_ERROR_FORMAT_NOT_SUPPORTED) fprintf(stderr, "{\"err\":\"rigvk_texture\",\"result\":%d%s}\n", r, nums);
      return r == VK_ERROR_OUT_OF_DEVICE_MEMORY || r == VK_ERROR_OUT_OF_HOST_MEMORY ? -3 : -1;
    }
  }
  bind_texture(id, create ? &t : &dummy[id >= TEX3_COUNT]);
  *ctl(C_TEX_BYTES) = *ctl(C_TEX_BYTES) - textures[id].bytes + t.bytes;
  free_texture(&textures[id]);
  textures[id] = t;
  if (create == 2) export_info(id, &t);
  return 0;
}

static int texture_info(void) {
  uint64_t id = *ctl(C_TEX_ARGS);
  if (id >= TEX_COUNT || !textures[id].image || textures[id].export_fd <= 0) return -1;
  export_info(id, &textures[id]);
  return 0;
}

static int export_moves(int i, uint64_t skip) {
  const Texture *t = &textures[i];
  return t->image && t->export_fd > 0 && i >= TEX3_COUNT && !(skip >> (i - TEX3_COUNT) & 1);
}

static void foreign_barriers(int acquire, uint64_t skip) {
  VkImageMemoryBarrier b[TEX_COUNT];
  uint32_t n = 0;
  for (int i = 0; i < TEX_COUNT; ++i) {
    Texture *t = &textures[i];
    if (!export_moves(i, skip) || (acquire && !t->foreign)) continue;
    b[n++] = (VkImageMemoryBarrier){.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .image = t->image,
      .srcAccessMask = acquire ? 0 : VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = acquire ? VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT : 0,
      .oldLayout = VK_IMAGE_LAYOUT_GENERAL, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
      .srcQueueFamilyIndex = acquire ? VK_QUEUE_FAMILY_FOREIGN_EXT : qfam, .dstQueueFamilyIndex = acquire ? qfam : VK_QUEUE_FAMILY_FOREIGN_EXT,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
  }
  if (n) vkCmdPipelineBarrier(cmd, acquire ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                              acquire ? VK_PIPELINE_STAGE_ALL_COMMANDS_BIT : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, NULL, 0, NULL, n, b);
}

static void start_texture(const Texture *t) {
  if (!t->image || t->initialized) return;
  VkImageMemoryBarrier barrier = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .image = t->image,
    .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
    .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT,0,t->levels,0,1}};
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0,NULL,0,NULL,1,&barrier);
}

enum { C_VIDEO = 832, C_OPEN_FLAGS = 840, OPEN_VIDEO = 1, C_VID_ARGS = 2560, C_VID_OUT = 2688, C_ONE = 3072, CMD_VIDEO_CAPS = 10, CMD_VIDEO_SESSION = 11, CMD_ONE = 12,
       STEP_DECODE = 9, STEP_VCOPY = 10, VS_MAX = 8, VS_SLOTS = 32, VS_REFS = 16, VDR_HEAD = 256, VDR_MAX = 65536, SEG_MAX = 64,
       VC_H264 = 1, VC_H265 = 2, VC_AV1 = 3, VS_BS_MAX = 256 << 20, REL_ARENA = 1 << 20, VID_UNSUPPORTED = -10 };
static uint32_t video_ops, vqfam = UINT32_MAX;
static VkQueue vqueue;
static VkCommandPool vpool;
static VkCommandBuffer ccmds[SEG_MAX], vcmds[SEG_MAX];
static VkSemaphore segsem[SEG_MAX];
static PFN_vkGetPhysicalDeviceVideoCapabilitiesKHR vk_vcaps;
static PFN_vkGetPhysicalDeviceVideoFormatPropertiesKHR vk_vfmts;
static PFN_vkCreateVideoSessionKHR vk_vcreate;
static PFN_vkDestroyVideoSessionKHR vk_vdestroy;
static PFN_vkGetVideoSessionMemoryRequirementsKHR vk_vmemreq;
static PFN_vkBindVideoSessionMemoryKHR vk_vbind;
static PFN_vkCreateVideoSessionParametersKHR vk_pcreate;
static PFN_vkDestroyVideoSessionParametersKHR vk_pdestroy;
static PFN_vkCmdBeginVideoCodingKHR vk_vbegin;
static PFN_vkCmdEndVideoCodingKHR vk_vend;
static PFN_vkCmdControlVideoCodingKHR vk_vcontrol;
static PFN_vkCmdDecodeVideoKHR vk_vdecode;
static PFN_vkCmdPipelineBarrier2KHR vk_barrier2;

typedef struct {
  VkVideoProfileInfoKHR p;
  VkVideoDecodeH264ProfileInfoKHR h264;
  VkVideoDecodeH265ProfileInfoKHR h265;
  VkVideoDecodeAV1ProfileInfoKHR av1;
  VkVideoProfileListInfoKHR list;
} VProfile;
typedef struct {
  VkVideoDecodeH264CapabilitiesKHR h264;
  VkVideoDecodeH265CapabilitiesKHR h265;
  VkVideoDecodeAV1CapabilitiesKHR av1;
  VkVideoDecodeCapabilitiesKHR dec;
  VkVideoCapabilitiesKHR caps;
} VCaps;
typedef struct {
  VkImageLayout lay[VS_SLOTS], olay[VS_SLOTS];
  uint8_t active[VS_SLOTS], decoded[VS_SLOTS];
  uint32_t ew[VS_SLOTS], eh[VS_SLOTS];
  int fresh;
} VState;
typedef struct {
  int live, coincide;
  uint32_t codec, depth, slots, refs, w, h, minw, minh;
  VProfile vp;
  VkVideoSessionKHR session;
  VkDeviceMemory smem[16];
  uint32_t nsmem;
  VkImage dpb, out;
  VkDeviceMemory dpb_mem, out_mem;
  VkImageView dpb_view, out_view;
  VkBuffer bs;
  VkDeviceMemory bs_mem;
  uint8_t *bs_map;
  VkDeviceSize bs_cap, bs_align, bs_size_align, bs_used, bytes;
  VkFormat fmt;
  VkVideoSessionParametersKHR params, pend;
  uint8_t *key, *pkey;
  size_t klen, pklen;
  VState st;
} VSession;
static VSession vs[VS_MAX];
static VState vsaved[VS_MAX];
static VkVideoSessionParametersKHR vmade[MAX_STEPS];
static uint32_t vmade_s[MAX_STEPS], nvmade;
static _Alignas(64) uint8_t vzero[65536];
static _Alignas(64) uint8_t vblk[VDR_MAX];
static _Alignas(64) uint8_t rel_arena[REL_ARENA];
static uint8_t rel_key[VDR_MAX * 2];

typedef struct {
  uint64_t bs_addr, bs_bytes;
  uint32_t session, flags, setup_slot, nref, width, height, pic, setup_ref, ps[3], nslice, slices, tile_sizes, frame_header, reserved0;
  int32_t av1_ref_slot[7];
  uint32_t reserved1;
  struct { uint32_t slot, info; } ref[VS_REFS];
  uint8_t reserved2[16];
} VdrHead;
_Static_assert(sizeof(VdrHead) == VDR_HEAD && offsetof(VdrHead, pic) == 40 && offsetof(VdrHead, nslice) == 60 && offsetof(VdrHead, av1_ref_slot) == 80 && offsetof(VdrHead, ref) == 112, "decode request layout");


static int slot_fd, slot_in_res;
static void slot_capacity(VkResult r);
static void init_vulkan(void) {
  VWait ow;
  vw_init(&ow);
  open_wait = &ow;
  VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = "rigvk", .apiVersion = VK_API_VERSION_1_2};
  VkInstanceCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app};
  VK(vkCreateInstance(&ici, 0, &inst));
  uint32_t n = 0;
  VK(vkEnumeratePhysicalDevices(inst, &n, 0));
  if (!n) vkfail("no_vulkan_device", VK_ERROR_INITIALIZATION_FAILED);
  VkPhysicalDevice *pds = calloc(n, sizeof *pds);
  if (!pds) vkfail("pds", VK_ERROR_OUT_OF_HOST_MEMORY);
  VK(vkEnumeratePhysicalDevices(inst, &n, pds));
  pd = pds[0];
  for (uint32_t i = 0; i < n; i++) {
    VkPhysicalDeviceProperties p;
    vkGetPhysicalDeviceProperties(pds[i], &p);
    if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) { pd = pds[i]; break; }
  }
  free(pds);
  uint32_t nq = 0, qf = UINT32_MAX;
  vkGetPhysicalDeviceQueueFamilyProperties(pd, &nq, 0);
  VkQueueFamilyProperties *qp = calloc(nq, sizeof *qp);
  if (!qp) vkfail("qp", VK_ERROR_OUT_OF_HOST_MEMORY);
  vkGetPhysicalDeviceQueueFamilyProperties(pd, &nq, qp);
  for (uint32_t i = 0; i < nq && qf == UINT32_MAX; i++) if (qp[i].queueFlags & VK_QUEUE_COMPUTE_BIT) qf = i;
  if (qf != UINT32_MAX) timestamp_bits = qp[qf].timestampValidBits;
  free(qp);
  vkGetPhysicalDeviceProperties(pd, &props);
  {
    VkPhysicalDeviceSubgroupProperties sg = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES};
    VkPhysicalDeviceProperties2 p2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &sg};
    vkGetPhysicalDeviceProperties2(pd, &p2);
    VkSubgroupFeatureFlags need = VK_SUBGROUP_FEATURE_BASIC_BIT | VK_SUBGROUP_FEATURE_VOTE_BIT | VK_SUBGROUP_FEATURE_ARITHMETIC_BIT | VK_SUBGROUP_FEATURE_BALLOT_BIT | VK_SUBGROUP_FEATURE_SHUFFLE_BIT;
    *ctl(C_SUBGROUP) = (sg.supportedStages & VK_SHADER_STAGE_COMPUTE_BIT) && (sg.supportedOperations & need) == need ? sg.subgroupSize : 0;
  }
  if (qf == UINT32_MAX) vkfail("no_compute_queue", VK_ERROR_INITIALIZATION_FAILED);

  int host_import = has_ext(VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME) && !*ctl(C_FORCE_COPY);
  float prio = 1.0f;
  VkDeviceQueueCreateInfo qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = qf, .queueCount = 1, .pQueuePriorities = &prio};
  VkPhysicalDeviceVulkan12Features f12 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, .bufferDeviceAddress = VK_TRUE};
  VkPhysicalDeviceVulkan11Features f11 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, .pNext = &f12};
  VkPhysicalDeviceFeatures2 f2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f11};
  f2.features.shaderInt64 = VK_TRUE;
  f2.features.shaderFloat64 = VK_TRUE;
  VkPhysicalDeviceShaderAtomicFloatFeaturesEXT atomic = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_FLOAT_FEATURES_EXT};
  int atomic_ext = has_ext(VK_EXT_SHADER_ATOMIC_FLOAT_EXTENSION_NAME);
  VkPhysicalDeviceVulkan12Features q12 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, .pNext = atomic_ext ? &atomic : NULL};
  VkPhysicalDeviceVulkan11Features q11 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, .pNext = &q12};
  VkPhysicalDeviceFeatures2 supported = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &q11};
  vkGetPhysicalDeviceFeatures2(pd, &supported);
  const char *no16 = getenv("RIGVK_NO_STORAGE16");
  f11.storageBuffer16BitAccess = q11.storageBuffer16BitAccess && !(no16 && *no16 && strcmp(no16, "0"));
  *ctl(C_STORAGE16) = f11.storageBuffer16BitAccess ? 1 : 0;
  VkPhysicalDeviceLimits *lim = &props.limits;
  int texture_support = supported.features.shaderStorageImageReadWithoutFormat && supported.features.shaderStorageImageWriteWithoutFormat &&
    supported.features.shaderSampledImageArrayDynamicIndexing && supported.features.shaderStorageImageArrayDynamicIndexing &&
    lim->maxPerStageDescriptorSamplers >= TEX_COUNT && lim->maxDescriptorSetSamplers >= TEX_COUNT &&
    lim->maxPerStageDescriptorSampledImages >= TEX_COUNT && lim->maxDescriptorSetSampledImages >= TEX_COUNT &&
    lim->maxPerStageDescriptorStorageImages >= TEX_COUNT && lim->maxDescriptorSetStorageImages >= TEX_COUNT && lim->maxPerStageResources >= 2*TEX_COUNT;
  f2.features.shaderStorageImageReadWithoutFormat = f2.features.shaderStorageImageWriteWithoutFormat = texture_support;
  f2.features.shaderSampledImageArrayDynamicIndexing = f2.features.shaderStorageImageArrayDynamicIndexing = texture_support;
  const char *nonu = getenv("RIGVK_NO_NONUNIFORM");
  int nonu_off = nonu && *nonu && strcmp(nonu, "0");
  nu_sampled = texture_support && !nonu_off && q12.shaderSampledImageArrayNonUniformIndexing;
  nu_storage = texture_support && !nonu_off && q12.shaderStorageImageArrayNonUniformIndexing;
  f12.shaderSampledImageArrayNonUniformIndexing = (VkBool32)nu_sampled;
  f12.shaderStorageImageArrayNonUniformIndexing = (VkBool32)nu_storage;
  *ctl(C_NONUNIFORM) = (uint64_t)(nu_sampled | nu_storage << 1);
  const char *exts[24];
  uint32_t next = 0;
  if (host_import) exts[next++] = VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME;
  export_support = texture_support && has_ext(VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME) && has_ext(VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME) &&
                   has_ext(VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME) && has_ext(VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME);
  if (export_support) {
    exts[next++] = VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME;
    exts[next++] = VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME;
    exts[next++] = VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME;
    exts[next++] = VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME;
  }
  if (atomic.shaderBufferFloat32AtomicAdd) {
    exts[next++] = VK_EXT_SHADER_ATOMIC_FLOAT_EXTENSION_NAME;
    atomic = (VkPhysicalDeviceShaderAtomicFloatFeaturesEXT){.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_FLOAT_FEATURES_EXT, .shaderBufferFloat32AtomicAdd = VK_TRUE};
    f12.pNext = &atomic;
    *ctl(C_ATOMIC_ADD) = 1;
  }
  if (has_ext(VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME)) {
    VkPhysicalDeviceExternalSemaphoreInfo si = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_SEMAPHORE_INFO, .handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT};
    VkExternalSemaphoreProperties sp = {.sType = VK_STRUCTURE_TYPE_EXTERNAL_SEMAPHORE_PROPERTIES};
    vkGetPhysicalDeviceExternalSemaphoreProperties(pd, &si, &sp);
    if (sp.externalSemaphoreFeatures & VK_EXTERNAL_SEMAPHORE_FEATURE_EXPORTABLE_BIT) { exts[next++] = VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME; sem_fd_ok = 1; }
  }
  if (has_ext(VK_EXT_PHYSICAL_DEVICE_DRM_EXTENSION_NAME)) {
    VkPhysicalDeviceDrmPropertiesEXT dp = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRM_PROPERTIES_EXT};
    VkPhysicalDeviceProperties2 p2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &dp};
    vkGetPhysicalDeviceProperties2(pd, &p2);
    if (dp.hasRender) snprintf(render_node, sizeof render_node, "/dev/dri/renderD%lld", (long long)dp.renderMinor);
  }
  memory_budget = has_ext(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
  VkDeviceQueueCreateInfo qcis[2] = {qci, qci};
  uint32_t nqci = 1;
  VkPhysicalDeviceSynchronization2FeaturesKHR s2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES_KHR};
  const char *novideo = getenv("RIGVK_NO_VIDEO");
  if ((*ctl(C_OPEN_FLAGS) & OPEN_VIDEO) && !(novideo && *novideo && strcmp(novideo, "0")) && has_ext(VK_KHR_VIDEO_QUEUE_EXTENSION_NAME) && has_ext(VK_KHR_VIDEO_DECODE_QUEUE_EXTENSION_NAME) &&
      has_ext(VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME)) {
    VkPhysicalDeviceFeatures2 sf = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &s2};
    vkGetPhysicalDeviceFeatures2(pd, &sf);
    uint32_t want = (has_ext(VK_KHR_VIDEO_DECODE_H264_EXTENSION_NAME) ? VK_VIDEO_CODEC_OPERATION_DECODE_H264_BIT_KHR : 0) |
                    (has_ext(VK_KHR_VIDEO_DECODE_H265_EXTENSION_NAME) ? VK_VIDEO_CODEC_OPERATION_DECODE_H265_BIT_KHR : 0) |
                    (has_ext(VK_KHR_VIDEO_DECODE_AV1_EXTENSION_NAME) ? VK_VIDEO_CODEC_OPERATION_DECODE_AV1_BIT_KHR : 0);
    VkQueueFamilyVideoPropertiesKHR vprops[32];
    VkQueueFamilyProperties2 qp2[32];
    uint32_t nq2 = 0;
    vkGetPhysicalDeviceQueueFamilyProperties2(pd, &nq2, NULL);
    if (nq2 > 32) nq2 = 32;
    for (uint32_t i = 0; i < nq2; ++i) {
      vprops[i] = (VkQueueFamilyVideoPropertiesKHR){.sType = VK_STRUCTURE_TYPE_QUEUE_FAMILY_VIDEO_PROPERTIES_KHR};
      qp2[i] = (VkQueueFamilyProperties2){.sType = VK_STRUCTURE_TYPE_QUEUE_FAMILY_PROPERTIES_2, .pNext = &vprops[i]};
    }
    vkGetPhysicalDeviceQueueFamilyProperties2(pd, &nq2, qp2);
    for (uint32_t i = 0; i < nq2 && !video_ops; ++i)
      if ((qp2[i].queueFamilyProperties.queueFlags & VK_QUEUE_VIDEO_DECODE_BIT_KHR) && (vprops[i].videoCodecOperations & want)) {
        vqfam = i;
        video_ops = vprops[i].videoCodecOperations & want;
      }
    vk_vcaps = (PFN_vkGetPhysicalDeviceVideoCapabilitiesKHR)vkGetInstanceProcAddr(inst, "vkGetPhysicalDeviceVideoCapabilitiesKHR");
    vk_vfmts = (PFN_vkGetPhysicalDeviceVideoFormatPropertiesKHR)vkGetInstanceProcAddr(inst, "vkGetPhysicalDeviceVideoFormatPropertiesKHR");
    if (!s2.synchronization2 || !vk_vcaps || !vk_vfmts) video_ops = 0;
    if (video_ops) {
      exts[next++] = VK_KHR_VIDEO_QUEUE_EXTENSION_NAME;
      exts[next++] = VK_KHR_VIDEO_DECODE_QUEUE_EXTENSION_NAME;
      exts[next++] = VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME;
      if (video_ops & VK_VIDEO_CODEC_OPERATION_DECODE_H264_BIT_KHR) exts[next++] = VK_KHR_VIDEO_DECODE_H264_EXTENSION_NAME;
      if (video_ops & VK_VIDEO_CODEC_OPERATION_DECODE_H265_BIT_KHR) exts[next++] = VK_KHR_VIDEO_DECODE_H265_EXTENSION_NAME;
      if (video_ops & VK_VIDEO_CODEC_OPERATION_DECODE_AV1_BIT_KHR) exts[next++] = VK_KHR_VIDEO_DECODE_AV1_EXTENSION_NAME;
      s2 = (VkPhysicalDeviceSynchronization2FeaturesKHR){.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES_KHR, .synchronization2 = VK_TRUE};
      VkBaseOutStructure *tail = (VkBaseOutStructure *)&f12;
      while (tail->pNext) tail = tail->pNext;
      tail->pNext = (VkBaseOutStructure *)&s2;
      if (vqfam != qf) qcis[nqci++].queueFamilyIndex = vqfam;
    } else vqfam = UINT32_MAX;
  }
  VkDeviceCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &f2, .queueCreateInfoCount = nqci, .pQueueCreateInfos = qcis,
                            .enabledExtensionCount = next, .ppEnabledExtensionNames = exts};
  VWait dw, *dwp = open_wait;
  if (!dwp) { vw_init(&dw); dwp = &dw; }
  for (;;) {
    VkResult r = vkCreateDevice(pd, &dci, 0, &dev);
    if (r == VK_SUCCESS) break;
    if (slot_fd >= 0 && r == VK_ERROR_INITIALIZATION_FAILED && !strcmp(dev_why(r), "contexts")) { slot_capacity(r); continue; }
    if (!(slot_in_res && !getenv("RIGVK_DEVICE_RETRIES")) && vram_retry(dwp, r, 1, UINT32_MAX, 0)) continue;
    dwp->mem = r == VK_ERROR_OUT_OF_DEVICE_MEMORY || r == VK_ERROR_INITIALIZATION_FAILED || r == VK_ERROR_OUT_OF_HOST_MEMORY;
    if (dwp->mem) { oom_numbers(vk_extra, sizeof vk_extra, UINT32_MAX, 0, dwp->waited); dev_reason(vk_extra, sizeof vk_extra, r, dwp->tries); }
    vkfail("vkCreateDevice(pd, &dci, 0, &dev)", r);
  }
  vw_done(dwp, "vkCreateDevice(pd, &dci, 0, &dev)");
  vkGetDeviceQueue(dev, qf, 0, &queue);
  qfam = qf;
  if (video_ops) {
    vkGetDeviceQueue(dev, vqfam, 0, &vqueue);
#define VPROC(v, T, n) (v = (T)vkGetDeviceProcAddr(dev, n))
    if (!VPROC(vk_vcreate, PFN_vkCreateVideoSessionKHR, "vkCreateVideoSessionKHR") || !VPROC(vk_vdestroy, PFN_vkDestroyVideoSessionKHR, "vkDestroyVideoSessionKHR") ||
        !VPROC(vk_vmemreq, PFN_vkGetVideoSessionMemoryRequirementsKHR, "vkGetVideoSessionMemoryRequirementsKHR") ||
        !VPROC(vk_vbind, PFN_vkBindVideoSessionMemoryKHR, "vkBindVideoSessionMemoryKHR") ||
        !VPROC(vk_pcreate, PFN_vkCreateVideoSessionParametersKHR, "vkCreateVideoSessionParametersKHR") ||
        !VPROC(vk_pdestroy, PFN_vkDestroyVideoSessionParametersKHR, "vkDestroyVideoSessionParametersKHR") ||
        !VPROC(vk_vbegin, PFN_vkCmdBeginVideoCodingKHR, "vkCmdBeginVideoCodingKHR") || !VPROC(vk_vend, PFN_vkCmdEndVideoCodingKHR, "vkCmdEndVideoCodingKHR") ||
        !VPROC(vk_vcontrol, PFN_vkCmdControlVideoCodingKHR, "vkCmdControlVideoCodingKHR") || !VPROC(vk_vdecode, PFN_vkCmdDecodeVideoKHR, "vkCmdDecodeVideoKHR") ||
        !VPROC(vk_barrier2, PFN_vkCmdPipelineBarrier2KHR, "vkCmdPipelineBarrier2KHR")) video_ops = 0;
#undef VPROC
    *ctl(C_VIDEO) = video_ops & 7;
  }
  if (sem_fd_ok) sem_fd_ok = !!(get_semaphore_fd = (PFN_vkGetSemaphoreFdKHR)vkGetDeviceProcAddr(dev, "vkGetSemaphoreFdKHR"));
  if (export_support) {
    get_memory_fd = (PFN_vkGetMemoryFdKHR)vkGetDeviceProcAddr(dev, "vkGetMemoryFdKHR");
    get_image_modifier = (PFN_vkGetImageDrmFormatModifierPropertiesEXT)vkGetDeviceProcAddr(dev, "vkGetImageDrmFormatModifierPropertiesEXT");
    export_support = get_memory_fd && get_image_modifier;
    *ctl(C_EXPORTS) = (uint64_t)export_support;
  }

  VkExternalMemoryBufferCreateInfo ext_buf = {.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO,
                                              .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT};
  VkBufferCreateInfo bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .pNext = host_import ? &ext_buf : 0, .size = heap_size,
                            .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                            .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
  VK(vkCreateBuffer(dev, &bci, 0, &buf));
  VkMemoryRequirements req;
  vkGetBufferMemoryRequirements(dev, buf, &req);
  VkMemoryAllocateFlagsInfo flags = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
  VkResult ar = VK_ERROR_FEATURE_NOT_PRESENT;
  if (host_import) {
    PFN_vkGetMemoryHostPointerPropertiesEXT getp = (PFN_vkGetMemoryHostPointerPropertiesEXT)vkGetDeviceProcAddr(dev, "vkGetMemoryHostPointerPropertiesEXT");
    VkMemoryHostPointerPropertiesEXT hp = {.sType = VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT};
    if (getp && getp(dev, VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT, shm + heap_off, &hp) == VK_SUCCESS) {
      uint32_t mt = find_mem(req.memoryTypeBits & hp.memoryTypeBits, 0);
      VkImportMemoryHostPointerInfoEXT imp = {.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT, .pNext = &flags,
                                              .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT, .pHostPointer = shm + heap_off};
      VkMemoryAllocateInfo mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &imp, .allocationSize = heap_size, .memoryTypeIndex = mt};
      if (mt != UINT32_MAX) ar = vkAllocateMemory(dev, &mai, 0, &mem);
    }
  }
  if (ar != VK_SUCCESS) {
    copy_mode = 1;
    if (host_import) {
      vkDestroyBuffer(dev, buf, 0);
      bci.pNext = 0;
      VK(vkCreateBuffer(dev, &bci, 0, &buf));
      vkGetBufferMemoryRequirements(dev, buf, &req);
    }
    uint32_t mt = find_mem(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (mt == UINT32_MAX) vkfail("no_host_visible_memory", VK_ERROR_OUT_OF_DEVICE_MEMORY);
    VkMemoryAllocateInfo mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &flags, .allocationSize = req.size, .memoryTypeIndex = mt};
    VKM(vkAllocateMemory(dev, &mai, 0, &mem), mt, req.size, 0);
  }
  VK(vkBindBufferMemory(dev, buf, mem, 0));
  if (copy_mode) VK(vkMapMemory(dev, mem, 0, heap_size, 0, &devmap));
  VkBufferDeviceAddressInfo bai = {.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = buf};
  *ctl(C_DEV_BASE) = vkGetBufferDeviceAddress(dev, &bai);
  *ctl(C_MODE) = copy_mode ? 2 : 1;

  if (*ctl(C_VRAM_SIZE)) {
    bci.pNext = NULL;
    bci.size = *ctl(C_VRAM_SIZE);
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    VkDeviceSize largest = 0;
    for (uint32_t i = 0; i < mp.memoryHeapCount; ++i)
      if ((mp.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) && mp.memoryHeaps[i].size > largest)
        largest = mp.memoryHeaps[i].size;
    if (bci.size > largest) vkfail("vram_size", VK_ERROR_OUT_OF_DEVICE_MEMORY);
    VK(vkCreateBuffer(dev, &bci, NULL, &vbuf));
    vkGetBufferMemoryRequirements(dev, vbuf, &req);
    uint32_t mt = find_mem(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mt == UINT32_MAX) vkfail("no_vram", VK_ERROR_OUT_OF_DEVICE_MEMORY);
    wait_budget(open_wait, mt, req.size);
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &flags, .allocationSize = req.size, .memoryTypeIndex = mt};
    VKMW(*open_wait, vkAllocateMemory(dev, &ai, NULL, &vmem), mt, req.size, 0);
    VK(vkBindBufferMemory(dev, vbuf, vmem, 0));
    bai.buffer = vbuf;
    *ctl(C_VRAM) = vkGetBufferDeviceAddress(dev, &bai);
  }
  if (timestamp_bits) {
    VkQueryPoolCreateInfo qi = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = MAX_STEPS+1};
    VK(vkCreateQueryPool(dev, &qi, NULL, &queries));
  }
  if (texture_support) {
    init_textures();
    *ctl(C_TEXTURES) = 1;
  }
  if (props.limits.maxPushConstantsSize >= PC_BYTES + 8) {
    VkBufferCreateInfo gci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = (1 + NCHAIN) * (64 + (GC_MAX + 1) * GC_REC),
                              .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT};
    VK(vkCreateBuffer(dev, &gci, NULL, &gcbuf));
    VkMemoryRequirements greq;
    vkGetBufferMemoryRequirements(dev, gcbuf, &greq);
    uint32_t gmt = find_mem(greq.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (gmt != UINT32_MAX) {
      VkMemoryAllocateInfo gai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &flags, .allocationSize = greq.size, .memoryTypeIndex = gmt};
      VKM(vkAllocateMemory(dev, &gai, NULL, &gcmem), gmt, greq.size, 0);
      VK(vkBindBufferMemory(dev, gcbuf, gcmem, 0));
      VK(vkMapMemory(dev, gcmem, 0, VK_WHOLE_SIZE, 0, (void **)&gcmap));
      VkBufferDeviceAddressInfo gba = {.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = gcbuf};
      gc_addr = vkGetBufferDeviceAddress(dev, &gba);
      gc_ok = 1;
    }
  }
  *ctl(C_GC_ON) = (uint64_t)gc_ok;
  VkPushConstantRange pcr = {.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT, .offset = 0, .size = PC_BYTES + (gc_ok ? 8 : 0)};
  VkPipelineLayoutCreateInfo plci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = texture_support, .pSetLayouts = &set_layout, .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr};
  VK(vkCreatePipelineLayout(dev, &plci, 0, &layout));
  VkCommandPoolCreateInfo cpci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = qf};
  VK(vkCreateCommandPool(dev, &cpci, 0, &cpool));
  VkCommandBufferAllocateInfo cbai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = cpool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
  VK(vkAllocateCommandBuffers(dev, &cbai, &cmd));
  ccmds[0] = cmd;
  if (video_ops && vqfam != qf) {
    VkCommandPoolCreateInfo vpci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = vqfam};
    VK(vkCreateCommandPool(dev, &vpci, 0, &vpool));
  } else if (video_ops) vpool = cpool;
  VkFenceCreateInfo fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  VK(vkCreateFence(dev, &fci, 0, &fence));
  open_wait = NULL;
}

#define SPV_AREA 4096u
#define SPV_FIXED (1048576u - 8u)
#define SPV_MAX ((256ull << 20) - 8u)
static const uint8_t *spv_ext;
static uint64_t spv_ext_off, spv_ext_len;
static pthread_mutex_t spv_mu = PTHREAD_MUTEX_INITIALIZER;
static const uint32_t *spv_get(uint64_t *nbytes) {
  uint64_t off = *ctl(C_SPV_OFF), n;
  *nbytes = 0;
  if (off == SPV_AREA) {
    memcpy(&n, shm + off, 8);
    if (!n || n % 4 || n > SPV_FIXED) return NULL;
    *nbytes = n;
    return (const uint32_t *)(shm + off + 8);
  }
  if (off < shm_size || off % 4096) return NULL;
  struct stat sb;
  if (fstat(3, &sb) || (uint64_t)sb.st_size < off + 8) return NULL;
  uint64_t avail = (uint64_t)sb.st_size - off;
  pthread_mutex_lock(&spv_mu);
  if (!spv_ext || spv_ext_off != off || spv_ext_len != avail) {
    void *m = mmap(0, avail, PROT_READ, MAP_SHARED | MAP_NORESERVE, 3, (off_t)off);
    if (m == MAP_FAILED) { pthread_mutex_unlock(&spv_mu); return NULL; }
    if (spv_ext) munmap((void *)spv_ext, spv_ext_len);
    spv_ext = m; spv_ext_off = off; spv_ext_len = avail;
  }
  const uint8_t *b = spv_ext;
  pthread_mutex_unlock(&spv_mu);
  memcpy(&n, b, 8);
  if (!n || n % 4 || n > SPV_MAX || n + 8 > avail) return NULL;
  *nbytes = n;
  return (const uint32_t *)(b + 8);
}

static uint64_t mh_gen, mh_hash;
static uint64_t module_hash(void) {
  uint64_t gen = *ctl(C_SPV_GEN);
  if (gen && gen == mh_gen) return mh_hash;
  uint64_t nbytes;
  const uint8_t *p = (const uint8_t *)spv_get(&nbytes);
  if (!p) vkfail("module_size", VK_ERROR_INITIALIZATION_FAILED);
  uint64_t h = 1469598103934665603ull;
  for (uint64_t i = 0; i < nbytes; i++) h = (h ^ p[i]) * 1099511628211ull;
  mh_gen = gen, mh_hash = h;
  return h;
}

static int invalid(void);
static void cache_prune(void);
static VkPipelineCache pcache;
static int pcache_dirty;
static char pcache_dir[3072], pcache_file[4096];
static uint64_t pcache_key, pcache_sum;
static size_t pcache_size;

typedef struct { char magic[8]; uint64_t key, bytes, sum; } CacheHead;

static uint64_t fnv(uint64_t h, const void *p, size_t n) {
  const uint8_t *b = p;
  for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 1099511628211ull;
  return h;
}

static uint64_t exe_hash(void) {
  FILE *f = fopen("/proc/self/exe", "rbe");
  uint64_t h = 1469598103934665603ull;
  if (!f) return h;
  uint8_t b[65536];
  size_t n;
  while ((n = fread(b, 1, sizeof b, f))) h = fnv(h, b, n);
  fclose(f);
  return h;
}

static int mkdirs(char *path) {
  for (char *p = path + 1; *p; ++p)
    if (*p == '/') { *p = 0; int r = mkdir(path, 0700); *p = '/'; if (r && errno != EEXIST) return -1; }
  return mkdir(path, 0700) && errno != EEXIST ? -1 : 0;
}

static uint8_t *cache_read(size_t *len) {
  int fd = open(pcache_file, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
  if (fd < 0) return NULL;
  struct stat st;
  uint8_t *b = NULL;
  if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size >= (off_t)sizeof(CacheHead) && st.st_size <= PC_MAX_FILE && (b = malloc(st.st_size))) {
    size_t got = 0;
    ssize_t r;
    while (got < (size_t)st.st_size && (r = read(fd, b + got, st.st_size - got)) > 0) got += r;
    if (got != (size_t)st.st_size) { free(b); b = NULL; }
    *len = got;
  } else *len = 1;
  close(fd);
  return b;
}

static const uint8_t *cache_payload(const uint8_t *b, size_t len, size_t *n) {
  CacheHead h;
  if (!b || len < sizeof h + 32) return NULL;
  memcpy(&h, b, sizeof h);
  const uint8_t *p = b + sizeof h;
  uint32_t vh[4];
  memcpy(vh, p, sizeof vh);
  if (memcmp(h.magic, "RIGVKPC1", 8) || h.key != pcache_key || h.bytes != len - sizeof h || h.sum != fnv(1469598103934665603ull, p, h.bytes) ||
      vh[0] < 32 || vh[0] > h.bytes || vh[1] != VK_PIPELINE_CACHE_HEADER_VERSION_ONE || vh[2] != props.vendorID || vh[3] != props.deviceID ||
      memcmp(p + 16, props.pipelineCacheUUID, VK_UUID_SIZE)) return NULL;
  *n = h.bytes;
  return p;
}

static void cache_open(void) {
  const char *env = getenv("RIGVK_PIPELINE_CACHE"), *base;
  *ctl(C_PCACHE) = PC_OFF;
  if (env && (!*env || !strcmp(env, "0") || !strcmp(env, "off"))) return;
  int len_dir;
  if (env) len_dir = snprintf(pcache_dir, sizeof pcache_dir, "%s", env);
  else if ((base = getenv("XDG_CACHE_HOME")) && *base == '/') len_dir = snprintf(pcache_dir, sizeof pcache_dir, "%s/rigvk", base);
  else if ((base = getenv("HOME")) && *base == '/') len_dir = snprintf(pcache_dir, sizeof pcache_dir, "%s/.cache/rigvk", base);
  else return;
  if (len_dir <= 0 || (size_t)len_dir >= sizeof pcache_dir) return;
  uint64_t k = fnv(1469598103934665603ull, &props.vendorID, 4);
  k = fnv(k, &props.deviceID, 4);
  k = fnv(k, &props.driverVersion, 4);
  k = fnv(k, props.pipelineCacheUUID, VK_UUID_SIZE);
  uint64_t cfg[6] = {exe_hash(), *ctl(C_TEXTURES), *ctl(C_ATOMIC_ADD), (uint64_t)export_support, *ctl(C_STORAGE16), *ctl(C_NONUNIFORM)};
  pcache_key = fnv(k, cfg, sizeof cfg);
  snprintf(pcache_file, sizeof pcache_file, "%s/rigvk-%016llx.pc", pcache_dir, (unsigned long long)pcache_key);
  size_t len = 0, n = 0;
  uint8_t *b = cache_read(&len);
  const uint8_t *p = cache_payload(b, len, &n);
  VkPipelineCacheCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO, .initialDataSize = p ? n : 0, .pInitialData = p};
  if (vkCreatePipelineCache(dev, &ci, NULL, &pcache) != VK_SUCCESS) {
    p = NULL;
    ci.initialDataSize = 0, ci.pInitialData = NULL;
    if (vkCreatePipelineCache(dev, &ci, NULL, &pcache) != VK_SUCCESS) { pcache = VK_NULL_HANDLE; free(b); return; }
  }
  *ctl(C_PCACHE) = p ? PC_LOADED : len ? PC_REJECTED : PC_EMPTY;
  *ctl(C_PCACHE_BYTES) = p ? n : 0;
  if (p) memcpy(&pcache_sum, b + offsetof(CacheHead, sum), 8);
  if (p) utimensat(AT_FDCWD, pcache_file, NULL, AT_SYMLINK_NOFOLLOW);
  vkGetPipelineCacheData(dev, pcache, &pcache_size, NULL);
  pcache_dirty = !p && len;
  free(b);
}

static void cache_save(void) {
  if (!pcache || !pcache_dirty) return;
  pcache_dirty = 0;
  size_t cur = 0;
  if (vkGetPipelineCacheData(dev, pcache, &cur, NULL) != VK_SUCCESS || (cur == pcache_size && pcache_sum)) return;
  uint64_t t0 = now_us();
  char lockp[4200];
  snprintf(lockp, sizeof lockp, "%s.lock", pcache_file);
  int lock = mkdirs(pcache_dir) ? -1 : open(lockp, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
  if (lock >= 0 && flock(lock, LOCK_EX | LOCK_NB)) { close(lock); pcache_dirty = 1; return; }
  size_t len = 0, n = 0;
  uint8_t *b = cache_read(&len);
  const uint8_t *p = cache_payload(b, len, &n);
  if (p) {
    VkPipelineCacheCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO, .initialDataSize = n, .pInitialData = p};
    VkPipelineCache other;
    if (vkCreatePipelineCache(dev, &ci, NULL, &other) == VK_SUCCESS) {
      vkMergePipelineCaches(dev, pcache, 1, &other);
      vkDestroyPipelineCache(dev, other, NULL);
    }
  }
  free(b);
  size_t size = 0;
  uint8_t *out = NULL;
  if (vkGetPipelineCacheData(dev, pcache, &size, NULL) != VK_SUCCESS || !size || size > PC_MAX_FILE - sizeof(CacheHead) || !(out = malloc(sizeof(CacheHead) + size)) ||
      vkGetPipelineCacheData(dev, pcache, &size, out + sizeof(CacheHead)) != VK_SUCCESS) { free(out); if (lock >= 0) close(lock); return; }
  pcache_size = size;
  CacheHead h = {.key = pcache_key, .bytes = size, .sum = fnv(1469598103934665603ull, out + sizeof(CacheHead), size)};
  if (h.sum == pcache_sum) { free(out); if (lock >= 0) close(lock); return; }
  pcache_sum = h.sum;
  memcpy(h.magic, "RIGVKPC1", 8);
  memcpy(out, &h, sizeof h);
  char tmp[4200];
  snprintf(tmp, sizeof tmp, "%s.%d.%llx.tmp", pcache_file, (int)getpid(), (unsigned long long)now_us());
  int fd = mkdirs(pcache_dir) ? -1 : open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
  if (fd >= 0) {
    size_t done = 0, total = sizeof h + size;
    ssize_t r;
    while (done < total && (r = write(fd, out + done, total - done)) > 0) done += r;
    if (close(fd) || done != total || rename(tmp, pcache_file)) unlink(tmp);
  }
  free(out);
  if (lock >= 0) close(lock);
  cache_prune();
  trace("cache_save", "", t0);
}

static void cache_prune(void) {
  DIR *d = opendir(pcache_dir);
  if (!d) return;
  time_t now = time(NULL);
  struct dirent *e;
  char path[4400], own_lock[4200];
  snprintf(own_lock, sizeof own_lock, "%s.lock", pcache_file);
  while ((e = readdir(d))) {
    size_t n = strlen(e->d_name);
    int tmp = n > 4 && !strcmp(e->d_name + n - 4, ".tmp"), pc = n > 3 && !strcmp(e->d_name + n - 3, ".pc"), lk = n > 5 && !strcmp(e->d_name + n - 5, ".lock");
    if (strncmp(e->d_name, "rigvk-", 6) || !(tmp || pc || lk)) continue;
    snprintf(path, sizeof path, "%s/%s", pcache_dir, e->d_name);
    struct stat st;
    if (strcmp(path, pcache_file) && strcmp(path, own_lock) && !lstat(path, &st) && S_ISREG(st.st_mode) && now - st.st_mtime > (tmp ? 3600 : 7 * 86400)) unlink(path);
  }
  closedir(d);
}


static int tl_settle(void) {
  if (!pending_point || drm_fd < 0) return 0;
  uint64_t point = pending_point;
  pending_point = 0;
  struct drm_syncobj_timeline_array a = {.handles = (uint64_t)(uintptr_t)&tl_handle, .points = (uint64_t)(uintptr_t)&point, .count_handles = 1};
  return ioctl(drm_fd, DRM_IOCTL_SYNCOBJ_TIMELINE_SIGNAL, &a) ? -1 : 0;
}

static void tl_attach(void) {
  if (!pending_point || tl_mode != TL_SYNC_FILE || copy_mode) return;
  VkSemaphoreGetFdInfoKHR gi = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR, .semaphore = tl_sem, .handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT};
  int fd = -1;
  if (get_semaphore_fd(dev, &gi, &fd) != VK_SUCCESS) { tl_mode = TL_CPU; *ctl(C_TL_MODE) = TL_CPU; return; }
  if (fd < 0) return;
  struct drm_syncobj_handle imp = {.handle = tl_tmp, .flags = DRM_SYNCOBJ_FD_TO_HANDLE_FLAGS_IMPORT_SYNC_FILE, .fd = fd};
  struct drm_syncobj_transfer tr = {.src_handle = tl_tmp, .dst_handle = tl_handle, .dst_point = pending_point};
  if (!ioctl(drm_fd, DRM_IOCTL_SYNCOBJ_FD_TO_HANDLE, &imp) && !ioctl(drm_fd, DRM_IOCTL_SYNCOBJ_TRANSFER, &tr)) pending_point = 0;
  close(fd);
}

static int timeline_request(void) {
  if (drm_fd >= 0) return 0;
  int fd = open(render_node, O_RDWR | O_CLOEXEC);
  if (fd < 0) return -1;
  struct drm_get_cap cap = {.capability = DRM_CAP_SYNCOBJ_TIMELINE};
  if (ioctl(fd, DRM_IOCTL_GET_CAP, &cap) || !cap.value) { close(fd); return -1; }
  struct drm_syncobj_create c = {0}, t = {0};
  if (ioctl(fd, DRM_IOCTL_SYNCOBJ_CREATE, &c) || ioctl(fd, DRM_IOCTL_SYNCOBJ_CREATE, &t)) { close(fd); return -1; }
  struct drm_syncobj_handle ex = {.handle = c.handle, .fd = -1};
  if (ioctl(fd, DRM_IOCTL_SYNCOBJ_HANDLE_TO_FD, &ex) || ex.fd < 0) { close(fd); return -1; }
  drm_fd = fd, tl_handle = c.handle, tl_tmp = t.handle;
  *ctl(C_TL_FD) = (uint64_t)ex.fd;
  tl_mode = TL_CPU;
  const char *force = getenv("RIGVK_SYNC_CPU");
  if (sem_fd_ok && !copy_mode && !(force && *force && strcmp(force, "0"))) {
    VkExportSemaphoreCreateInfo es = {.sType = VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO, .handleTypes = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT};
    VkSemaphoreCreateInfo sci = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &es};
    if (vkCreateSemaphore(dev, &sci, NULL, &tl_sem) == VK_SUCCESS) tl_mode = TL_SYNC_FILE;
  }
  *ctl(C_TL_MODE) = (uint64_t)tl_mode;
  return 0;
}

static Pipe *new_pipe(const char *name, uint64_t h, uint32_t smask, const uint32_t *sval) {
  if (npipes == capacity) {
    capacity = capacity ? 2 * capacity : 64;
    pipes = reallocarray(pipes, capacity, sizeof *pipes);
    if (!pipes) vkfail("pipeline_cache", VK_ERROR_OUT_OF_HOST_MEMORY);
  }
  Pipe *P = &pipes[npipes++];
  *P = (Pipe){.hash = h, .smask = smask};
  for (int i = 0; i < 16; ++i) if ((smask >> i) & 1) P->sval[i] = sval[i];
  snprintf(P->name, sizeof P->name, "%s", name);
  return P;
}

static void build_pipe(Pipe *P) {
  uint64_t t0 = now_us(), nbytes;
  const uint32_t *code = spv_get(&nbytes);
  if (!code) vkfail("module_size", VK_ERROR_INITIALIZATION_FAILED);
  VkShaderModuleCreateInfo smci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = nbytes, .pCode = code};
  VK(vkCreateShaderModule(dev, &smci, 0, &P->sm));
  VkSpecializationMapEntry me[16];
  uint32_t nme = 0;
  for (uint32_t i = 0; i < 16; ++i) if ((P->smask >> i) & 1) me[nme++] = (VkSpecializationMapEntry){.constantID = i, .offset = 4 * i, .size = 4};
  VkSpecializationInfo si = {.mapEntryCount = nme, .pMapEntries = me, .dataSize = sizeof P->sval, .pData = P->sval};
  VkComputePipelineCreateInfo cpi = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = layout,
                                     .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                                               .module = P->sm, .pName = P->name, .pSpecializationInfo = nme ? &si : NULL}};
  unsigned slot = 64;
  for (unsigned i = 0; i < 64 && slot == 64; i++) {
    const char *z = NULL;
    if (__atomic_compare_exchange_n(&active_build[i], &z, P->name, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) slot = i;
  }
  if (slot < 64) {
    size_t k = 0;
    for (const char *p = P->name; *p && k + 1 < sizeof active_nm[slot]; p++) if (*p != '"' && *p != '\\' && (unsigned char)*p >= 0x20) active_nm[slot][k++] = *p;
    active_nm[slot][k] = 0;
    __atomic_store_n(&active_t0[slot], now_us() | 1, __ATOMIC_RELEASE);
  }
  building = P->name;
  VK(vkCreateComputePipelines(dev, pcache, 1, &cpi, 0, &P->pipe));
  building = NULL;
  if (slot < 64) { __atomic_store_n(&active_t0[slot], 0, __ATOMIC_RELEASE); __atomic_store_n(&active_build[slot], NULL, __ATOMIC_RELEASE); }
  trace("pipeline", P->name, t0);
}

static Pipe *find_pipe(const char *name, uint64_t h, uint32_t smask, const uint32_t *sval) {
  for (size_t i = 0; i < npipes; i++) {
    Pipe *P = &pipes[i];
    if (P->hash != h || P->smask != smask || strcmp(P->name, name)) continue;
    int same = 1;
    for (int k = 0; k < 16 && same; ++k) same = !((smask >> k) & 1) || P->sval[k] == sval[k];
    if (same) return P;
  }
  return NULL;
}

static uint64_t spec_h;
static size_t spec_n;
static struct { char name[256]; uint32_t mask; } *spec_tab;
static uint32_t spec_mask_for(const char *name, uint64_t h) {
  if (spec_h != h) {
    spec_h = h;
    spec_n = 0;
    uint64_t nwords;
    const uint32_t *w = spv_get(&nwords);
    nwords /= 4;
    for (uint64_t i = 5; w && i < nwords;) {
      uint32_t wc = w[i] >> 16, op = w[i] & 0xffff;
      if (!wc || i + wc > nwords) break;
      if (op == 7 && wc > 2) {
        const char *str = (const char *)&w[i + 2];
        size_t len = strnlen(str, (wc - 2) * 4);
        if (len < (wc - 2) * 4 && !strncmp(str, "rigc_spec ", 10)) {
          const char *sp = strrchr(str, ' ');
          size_t nl = (size_t)(sp - (str + 10));
          if (sp > str + 10 && nl < 256) {
            if (!(spec_n & 63)) spec_tab = reallocarray(spec_tab, spec_n + 64, sizeof *spec_tab);
            if (!spec_tab) vkfail("spec_table", VK_ERROR_OUT_OF_HOST_MEMORY);
            memcpy(spec_tab[spec_n].name, str + 10, nl);
            spec_tab[spec_n].name[nl] = 0;
            spec_tab[spec_n].mask = (uint32_t)strtoul(sp + 1, NULL, 10) & 0xffff;
            spec_n++;
          }
        }
      }
      i += wc;
    }
  }
  for (size_t i = 0; i < spec_n; ++i) if (!strcmp(spec_tab[i].name, name)) return spec_tab[i].mask;
  return 0;
}

static VkPipeline get_pipeline(const char *name, uint64_t h, uint64_t bmask, const uint32_t *sval, int prepare) {
  uint32_t smask = spec_mask_for(name, h) & (uint32_t)bmask & 0xffff;
  Pipe *P = find_pipe(name, h, smask, sval);
  if (P) return P->pipe;
  P = new_pipe(name, h, smask, sval);
  if (smask && !prepare) {
    char b[1024];
    int l = snprintf(b, sizeof b, "{\"rigvk_unprepared_spec\":\"");
    for (const char *c = name; *c && l < 300; ++c) if (*c != '"' && *c != '\\' && (unsigned char)*c >= 0x20) b[l++] = *c;
    l += snprintf(b + l, sizeof b - (size_t)l, "\",\"spec\":{");
    for (int k = 0, first = 1; k < 16; ++k) if ((smask >> k) & 1) { l += snprintf(b + l, sizeof b - (size_t)l, "%s\"%d\":%u", first ? "" : ",", k, P->sval[k]); first = 0; }
    fprintf(stderr, "%s}}\n", b);
  }
  build_pipe(P);
  pcache_dirty = 1;
  return P->pipe;
}

typedef struct { size_t first, count, step; } BuildJob;

static void *build_job(void *arg) {
  BuildJob *j = arg;
  void *alt = alt_stack();
  for (size_t i = j->first; i < j->count; i += j->step) build_pipe(&pipes[i]);
  alt_stack_free(alt);
  return NULL;
}

static int prepare_all(void) {
  uint64_t h = module_hash(), nwords;
  const uint32_t *w = spv_get(&nwords);
  nwords /= 4;
  size_t first = npipes;
  for (int pass = 0; pass < 2; ++pass)
    for (uint64_t i = 5; i < nwords;) {
      uint32_t wc = w[i] >> 16, op = w[i] & 0xffff;
      if (!wc || i + wc > nwords) return invalid();
      if (op == 15 && wc > 3) {
        const char *name = (const char *)&w[i + 3];
        size_t len = strnlen(name, (wc - 3) * 4);
        if (len == (wc - 3) * 4 || len >= sizeof pipes->name) return invalid();
        if (pass && w[i + 1] == 5) {
          const uint32_t *sv = (const uint32_t *)(shm + C_SPEC + 8);
          uint32_t sm = spec_mask_for(name, h) & (uint32_t)*ctl(C_SPEC) & 0xffff;
          if (!find_pipe(name, h, sm, sv)) new_pipe(name, h, sm, sv);
        }
      }
      i += wc;
    }
  size_t todo = npipes - first, nt = todo < 16 ? todo : 16;
  if (!todo) return 0;
  pthread_t th[16];
  BuildJob jobs[16];
  size_t started = 0;
  for (size_t t = 1; t < nt; ++t) {
    jobs[t] = (BuildJob){first + t, npipes, nt};
    if (pthread_create(&th[t], NULL, build_job, &jobs[t])) break;
    started = t;
  }
  jobs[0] = (BuildJob){first, npipes, nt};
  build_job(&jobs[0]);
  for (size_t t = 1; t <= started; ++t) pthread_join(th[t], NULL);
  for (size_t t = started + 1; t < nt; ++t) { jobs[t] = (BuildJob){first + t, npipes, nt}; build_job(&jobs[t]); }
  pcache_dirty = 1;
  return 0;
}

typedef struct { VkBuffer buffer; VkDeviceSize offset; } Region;

static Region region(uint64_t address, uint64_t size) {
  uint64_t offset = address - *ctl(C_DEV_BASE);
  if (offset < heap_size && size <= heap_size-offset) return (Region){buf, offset};
  offset = address - *ctl(C_VRAM);
  if (vbuf && offset < *ctl(C_VRAM_SIZE) && size <= *ctl(C_VRAM_SIZE)-offset) return (Region){vbuf, offset};
  return (Region){0};
}

static int invalid(void) {
  fprintf(stderr, "{\"err\":\"rigvk_invalid_step\"}\n");
  return -1;
}

static VkExtent3D mip_extent(const Texture *t, uint32_t mip) {
  uint32_t w = t->extent.width >> mip, h = t->extent.height >> mip, d = t->extent.depth >> mip;
  return (VkExtent3D){w ? w : 1, h ? h : 1, d ? d : 1};
}

static int texture_step(const Step *s) {
  if (s->a >= TEX_COUNT) return invalid();
  Texture *t = &textures[s->a];
  if (s->b >= t->levels) return invalid();
  VkExtent3D e = mip_extent(t, s->b);
  VkImageSubresourceLayers layer = {VK_IMAGE_ASPECT_COLOR_BIT,s->b,0,1};
  VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT,s->b,1,0,1};
  switch (s->kind) {
  case 4: case 5: {
    uint64_t bytes = (uint64_t)e.width*e.height*e.depth*texel_bytes[t->format];
    Region r = region(s->c, bytes);
    if (!r.buffer || r.offset % texel_bytes[t->format] || (r.offset & 3)) return invalid();
    VkBufferImageCopy copy = {.bufferOffset = r.offset, .imageSubresource = layer, .imageExtent = e};
    if (s->kind == 4) vkCmdCopyBufferToImage(cmd,r.buffer,t->image,VK_IMAGE_LAYOUT_GENERAL,1,&copy);
    else vkCmdCopyImageToBuffer(cmd,t->image,VK_IMAGE_LAYOUT_GENERAL,r.buffer,1,&copy);
    return 0;
  }
  case 6: {
    VkClearColorValue color;
    memcpy(&color, s->pc, sizeof color);
    vkCmdClearColorImage(cmd,t->image,VK_IMAGE_LAYOUT_GENERAL,&color,1,&range);
    return 0;
  }
  case 7:
    for (uint32_t m = 1; m < t->levels; ++m) {
      VkExtent3D src = mip_extent(t,m-1), dst = mip_extent(t,m);
      VkImageBlit blit = {.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT,m-1,0,1}, .srcOffsets = {{0,0,0},{src.width,src.height,src.depth}},
        .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT,m,0,1}, .dstOffsets = {{0,0,0},{dst.width,dst.height,dst.depth}}};
      vkCmdBlitImage(cmd,t->image,VK_IMAGE_LAYOUT_GENERAL,t->image,VK_IMAGE_LAYOUT_GENERAL,1,&blit,VK_FILTER_LINEAR);
      if (m+1 < t->levels) {
        VkMemoryBarrier mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT};
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&mb,0,NULL,0,NULL);
      }
    }
    return 0;
  case 8: {
    uint64_t source_mip;
    memcpy(&source_mip, s->pc, sizeof source_mip);
    if (s->c >= TEX_COUNT) return invalid();
    Texture *src = &textures[s->c];
    if (source_mip >= src->levels || t->format != src->format || (s->a < TEX3_COUNT) != (s->c < TEX3_COUNT) ||
        (t == src && source_mip == s->b)) return invalid();
    VkExtent3D se = mip_extent(src,source_mip);
    if (se.width != e.width || se.height != e.height || se.depth != e.depth) return invalid();
    VkImageCopy copy = {.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT,source_mip,0,1}, .dstSubresource = layer, .extent = e};
    vkCmdCopyImage(cmd,src->image,VK_IMAGE_LAYOUT_GENERAL,t->image,VK_IMAGE_LAYOUT_GENERAL,1,&copy);
    return 0;
  }
  default: return invalid();
  }
}

static int vprofile(VProfile *v, uint64_t codec, uint64_t profile, uint64_t depth, uint64_t flags) {
  static const VkVideoCodecOperationFlagBitsKHR ops[4] = {0, VK_VIDEO_CODEC_OPERATION_DECODE_H264_BIT_KHR, VK_VIDEO_CODEC_OPERATION_DECODE_H265_BIT_KHR, VK_VIDEO_CODEC_OPERATION_DECODE_AV1_BIT_KHR};
  if (!video_ops) return VID_UNSUPPORTED;
  if (codec < 1 || codec > 3 || (depth != 8 && depth != 10) || profile > 255 || flags > 1 || (flags && codec != VC_AV1)) return -1;
  if (!(video_ops & ops[codec])) return VID_UNSUPPORTED;
  *v = (VProfile){0};
  v->h264 = (VkVideoDecodeH264ProfileInfoKHR){.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_PROFILE_INFO_KHR, .stdProfileIdc = (StdVideoH264ProfileIdc)profile,
    .pictureLayout = VK_VIDEO_DECODE_H264_PICTURE_LAYOUT_PROGRESSIVE_KHR};
  v->h265 = (VkVideoDecodeH265ProfileInfoKHR){.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_PROFILE_INFO_KHR, .stdProfileIdc = (StdVideoH265ProfileIdc)profile};
  v->av1 = (VkVideoDecodeAV1ProfileInfoKHR){.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_AV1_PROFILE_INFO_KHR, .stdProfile = (StdVideoAV1Profile)profile, .filmGrainSupport = (VkBool32)(flags & 1)};
  VkVideoComponentBitDepthFlagsKHR bd = depth == 8 ? VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR : VK_VIDEO_COMPONENT_BIT_DEPTH_10_BIT_KHR;
  v->p = (VkVideoProfileInfoKHR){.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_INFO_KHR,
    .pNext = codec == VC_H264 ? (void *)&v->h264 : codec == VC_H265 ? (void *)&v->h265 : (void *)&v->av1,
    .videoCodecOperation = ops[codec], .chromaSubsampling = VK_VIDEO_CHROMA_SUBSAMPLING_420_BIT_KHR, .lumaBitDepth = bd, .chromaBitDepth = bd};
  v->list = (VkVideoProfileListInfoKHR){.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_LIST_INFO_KHR, .profileCount = 1, .pProfiles = &v->p};
  return 0;
}

static VkResult vcaps(const VProfile *v, uint64_t codec, VCaps *c) {
  *c = (VCaps){.h264 = {.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_CAPABILITIES_KHR}, .h265 = {.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_CAPABILITIES_KHR},
    .av1 = {.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_AV1_CAPABILITIES_KHR}, .dec = {.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_CAPABILITIES_KHR},
    .caps = {.sType = VK_STRUCTURE_TYPE_VIDEO_CAPABILITIES_KHR}};
  c->dec.pNext = codec == VC_H264 ? (void *)&c->h264 : codec == VC_H265 ? (void *)&c->h265 : (void *)&c->av1;
  c->caps.pNext = &c->dec;
  return vk_vcaps(pd, &v->p, &c->caps);
}

static VkFormat vformat(const VProfile *v, VkImageUsageFlags usage) {
  VkPhysicalDeviceVideoFormatInfoKHR fi = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VIDEO_FORMAT_INFO_KHR, .pNext = &v->list, .imageUsage = usage};
  VkVideoFormatPropertiesKHR f[16];
  uint32_t n = 0;
  if (vk_vfmts(pd, &fi, &n, NULL) != VK_SUCCESS || !n) return VK_FORMAT_UNDEFINED;
  if (n > 16) n = 16;
  for (uint32_t i = 0; i < n; ++i) f[i] = (VkVideoFormatPropertiesKHR){.sType = VK_STRUCTURE_TYPE_VIDEO_FORMAT_PROPERTIES_KHR};
  VkResult r = vk_vfmts(pd, &fi, &n, f);
  if (r != VK_SUCCESS && r != VK_INCOMPLETE) return VK_FORMAT_UNDEFINED;
  for (uint32_t i = 0; i < n; ++i)
    if ((f[i].imageUsageFlags & (usage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT)) == (usage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT) && f[i].imageTiling == VK_IMAGE_TILING_OPTIMAL &&
        (f[i].format == VK_FORMAT_G8_B8R8_2PLANE_420_UNORM || f[i].format == VK_FORMAT_G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16)) return f[i].format;
  return VK_FORMAT_UNDEFINED;
}

static int video_caps_request(void) {
  volatile uint64_t *a = ctl(C_VID_ARGS), *o = ctl(C_VID_OUT);
  for (int i = 0; i < 16; ++i) o[i] = 0;
  VProfile vp;
  int r = vprofile(&vp, a[0], a[1], a[2], a[3]);
  if (r) return r;
  VCaps c;
  if (vcaps(&vp, a[0], &c) != VK_SUCCESS) return 0;
  int coincide = !!(c.dec.flags & VK_VIDEO_DECODE_CAPABILITY_DPB_AND_OUTPUT_COINCIDE_BIT_KHR);
  VkFormat dpb = vformat(&vp, VK_IMAGE_USAGE_VIDEO_DECODE_DPB_BIT_KHR | (coincide ? VK_IMAGE_USAGE_VIDEO_DECODE_DST_BIT_KHR : 0));
  VkFormat out = coincide ? dpb : vformat(&vp, VK_IMAGE_USAGE_VIDEO_DECODE_DST_BIT_KHR);
  if (dpb == VK_FORMAT_UNDEFINED || out == VK_FORMAT_UNDEFINED || !(c.dec.flags & (VK_VIDEO_DECODE_CAPABILITY_DPB_AND_OUTPUT_COINCIDE_BIT_KHR | VK_VIDEO_DECODE_CAPABILITY_DPB_AND_OUTPUT_DISTINCT_BIT_KHR))) return 0;
  o[0] = 1;
  o[1] = c.caps.maxCodedExtent.width; o[2] = c.caps.maxCodedExtent.height;
  o[3] = c.caps.minCodedExtent.width; o[4] = c.caps.minCodedExtent.height;
  o[5] = c.caps.maxDpbSlots < VS_SLOTS ? c.caps.maxDpbSlots : VS_SLOTS;
  o[6] = c.caps.maxActiveReferencePictures < VS_REFS ? c.caps.maxActiveReferencePictures : VS_REFS;
  o[7] = c.caps.pictureAccessGranularity.width; o[8] = c.caps.pictureAccessGranularity.height;
  o[9] = c.caps.minBitstreamBufferOffsetAlignment; o[10] = c.caps.minBitstreamBufferSizeAlignment;
  o[11] = (uint64_t)coincide | (c.dec.flags & VK_VIDEO_DECODE_CAPABILITY_DPB_AND_OUTPUT_DISTINCT_BIT_KHR ? 2 : 0) |
          (c.caps.flags & VK_VIDEO_CAPABILITY_SEPARATE_REFERENCE_IMAGES_BIT_KHR ? 4 : 0);
  o[12] = (uint64_t)dpb; o[13] = (uint64_t)out;
  o[14] = a[0] == VC_H264 ? (uint64_t)c.h264.maxLevelIdc : a[0] == VC_H265 ? (uint64_t)c.h265.maxLevelIdc : (uint64_t)c.av1.maxLevel;
  o[15] = c.caps.stdHeaderVersion.specVersion;
  return 0;
}

static VkResult vmem_alloc(VWait *v, const VkMemoryRequirements *req, VkMemoryPropertyFlags want, VkDeviceMemory *m) {
  uint32_t mt = find_mem(req->memoryTypeBits, want);
  if (mt == UINT32_MAX && !(want & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)) mt = find_mem(req->memoryTypeBits, 0);
  oom_mt = mt; oom_ask = req->size;
  if (mt == UINT32_MAX) return VK_ERROR_FORMAT_NOT_SUPPORTED;
  VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req->size, .memoryTypeIndex = mt};
  for (;;) {
    VkResult r = fits_budget(mt, req->size) ? vkAllocateMemory(dev, &ai, NULL, m) : VK_ERROR_OUT_OF_DEVICE_MEMORY;
    if (r == VK_SUCCESS || !vram_retry(v, r, VK_ERROR_OUT_OF_DEVICE_MEMORY, mt, req->size)) return r;
  }
}

static void vsession_free(VSession *S) {
  if (S->params) vk_pdestroy(dev, S->params, NULL);
  if (S->pend && S->pend != S->params) vk_pdestroy(dev, S->pend, NULL);
  if (S->session) vk_vdestroy(dev, S->session, NULL);
  for (uint32_t i = 0; i < S->nsmem; ++i) vkFreeMemory(dev, S->smem[i], NULL);
  vkDestroyImageView(dev, S->dpb_view, NULL);
  vkDestroyImageView(dev, S->out_view, NULL);
  vkDestroyImage(dev, S->dpb, NULL);
  vkDestroyImage(dev, S->out, NULL);
  vkFreeMemory(dev, S->dpb_mem, NULL);
  vkFreeMemory(dev, S->out_mem, NULL);
  if (S->bs_map) vkUnmapMemory(dev, S->bs_mem);
  vkDestroyBuffer(dev, S->bs, NULL);
  vkFreeMemory(dev, S->bs_mem, NULL);
  free(S->key);
  free(S->pkey);
  memset(S, 0, sizeof *S);
}

static VkResult vimage(VWait *v, VSession *S, VkImageUsageFlags usage, VkImage *img, VkDeviceMemory *mem, VkImageView *view) {
  uint32_t fams[2] = {qfam, vqfam};
  VkImageCreateInfo im = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .pNext = &S->vp.list, .imageType = VK_IMAGE_TYPE_2D, .format = S->fmt,
    .extent = {S->w, S->h, 1}, .mipLevels = 1, .arrayLayers = S->slots, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
    .usage = usage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, .sharingMode = qfam != vqfam ? VK_SHARING_MODE_CONCURRENT : VK_SHARING_MODE_EXCLUSIVE,
    .queueFamilyIndexCount = qfam != vqfam ? 2 : 0, .pQueueFamilyIndices = fams};
  VkResult r = vkCreateImage(dev, &im, NULL, img);
  if (r != VK_SUCCESS) return r;
  VkMemoryRequirements req;
  vkGetImageMemoryRequirements(dev, *img, &req);
  r = vmem_alloc(v, &req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, mem);
  if (r != VK_SUCCESS) return r;
  S->bytes += req.size;
  r = vkBindImageMemory(dev, *img, *mem, 0);
  if (r != VK_SUCCESS) return r;
  VkImageViewUsageCreateInfo vu = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO, .usage = usage};
  VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .pNext = &vu, .image = *img, .viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY, .format = S->fmt,
    .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, S->slots}};
  return vkCreateImageView(dev, &vi, NULL, view);
}

static VkResult vsession_make(VSession *S, VWait *v, const volatile uint64_t *a) {
  VCaps c;
  VkResult r = vcaps(&S->vp, S->codec, &c);
  if (r != VK_SUCCESS) return VK_ERROR_FORMAT_NOT_SUPPORTED;
  int distinct = !!(c.dec.flags & VK_VIDEO_DECODE_CAPABILITY_DPB_AND_OUTPUT_DISTINCT_BIT_KHR);
  S->coincide = !!(c.dec.flags & VK_VIDEO_DECODE_CAPABILITY_DPB_AND_OUTPUT_COINCIDE_BIT_KHR) && !(distinct && S->codec == VC_AV1 && S->vp.av1.filmGrainSupport);
  if (!S->coincide && !distinct) return VK_ERROR_FORMAT_NOT_SUPPORTED;
  VkImageUsageFlags du = VK_IMAGE_USAGE_VIDEO_DECODE_DPB_BIT_KHR | (S->coincide ? VK_IMAGE_USAGE_VIDEO_DECODE_DST_BIT_KHR : 0);
  S->fmt = vformat(&S->vp, du);
  VkFormat ofmt = S->coincide ? S->fmt : vformat(&S->vp, VK_IMAGE_USAGE_VIDEO_DECODE_DST_BIT_KHR);
  if (S->fmt == VK_FORMAT_UNDEFINED || ofmt != S->fmt) return VK_ERROR_FORMAT_NOT_SUPPORTED;
  uint64_t w = a[4], h = a[5], slots = a[6], refs = a[7], bs = a[8];
  if (w < c.caps.minCodedExtent.width || h < c.caps.minCodedExtent.height || w > c.caps.maxCodedExtent.width || h > c.caps.maxCodedExtent.height ||
      (w | h) & 1 || !slots || slots > c.caps.maxDpbSlots || slots > VS_SLOTS || refs > c.caps.maxActiveReferencePictures || refs > VS_REFS || refs >= slots ||
      !bs || bs > VS_BS_MAX) return VK_ERROR_FORMAT_NOT_SUPPORTED;
  S->w = (uint32_t)w; S->h = (uint32_t)h; S->slots = (uint32_t)slots; S->refs = (uint32_t)refs;
  S->minw = c.caps.minCodedExtent.width; S->minh = c.caps.minCodedExtent.height;
  S->bs_align = c.caps.minBitstreamBufferOffsetAlignment ? c.caps.minBitstreamBufferOffsetAlignment : 1;
  S->bs_size_align = c.caps.minBitstreamBufferSizeAlignment ? c.caps.minBitstreamBufferSizeAlignment : 1;
  VkVideoSessionCreateInfoKHR si = {.sType = VK_STRUCTURE_TYPE_VIDEO_SESSION_CREATE_INFO_KHR, .queueFamilyIndex = vqfam, .pVideoProfile = &S->vp.p,
    .pictureFormat = S->fmt, .maxCodedExtent = {S->w, S->h}, .referencePictureFormat = S->fmt, .maxDpbSlots = S->slots,
    .maxActiveReferencePictures = S->refs, .pStdHeaderVersion = &c.caps.stdHeaderVersion};
  r = vk_vcreate(dev, &si, NULL, &S->session);
  if (r != VK_SUCCESS) return r;
  VkVideoSessionMemoryRequirementsKHR mr[16];
  uint32_t n = 0;
  r = vk_vmemreq(dev, S->session, &n, NULL);
  if (r != VK_SUCCESS || n > 16) return r != VK_SUCCESS ? r : VK_ERROR_FORMAT_NOT_SUPPORTED;
  for (uint32_t i = 0; i < n; ++i) mr[i] = (VkVideoSessionMemoryRequirementsKHR){.sType = VK_STRUCTURE_TYPE_VIDEO_SESSION_MEMORY_REQUIREMENTS_KHR};
  r = vk_vmemreq(dev, S->session, &n, mr);
  if (r != VK_SUCCESS) return r;
  VkBindVideoSessionMemoryInfoKHR bind[16];
  for (uint32_t i = 0; i < n; ++i) {
    r = vmem_alloc(v, &mr[i].memoryRequirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &S->smem[i]);
    if (r != VK_SUCCESS) return r;
    S->nsmem = i + 1;
    S->bytes += mr[i].memoryRequirements.size;
    bind[i] = (VkBindVideoSessionMemoryInfoKHR){.sType = VK_STRUCTURE_TYPE_BIND_VIDEO_SESSION_MEMORY_INFO_KHR, .memoryBindIndex = mr[i].memoryBindIndex,
      .memory = S->smem[i], .memoryOffset = 0, .memorySize = mr[i].memoryRequirements.size};
  }
  if (n && (r = vk_vbind(dev, S->session, n, bind)) != VK_SUCCESS) return r;
  if ((r = vimage(v, S, du, &S->dpb, &S->dpb_mem, &S->dpb_view)) != VK_SUCCESS) return r;
  if (!S->coincide && (r = vimage(v, S, VK_IMAGE_USAGE_VIDEO_DECODE_DST_BIT_KHR, &S->out, &S->out_mem, &S->out_view)) != VK_SUCCESS) return r;
  S->bs_cap = (bs + S->bs_size_align - 1) / S->bs_size_align * S->bs_size_align;
  VkBufferCreateInfo bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .pNext = &S->vp.list, .size = S->bs_cap, .usage = VK_BUFFER_USAGE_VIDEO_DECODE_SRC_BIT_KHR,
    .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
  if ((r = vkCreateBuffer(dev, &bci, NULL, &S->bs)) != VK_SUCCESS) return r;
  VkMemoryRequirements breq;
  vkGetBufferMemoryRequirements(dev, S->bs, &breq);
  if ((r = vmem_alloc(v, &breq, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &S->bs_mem)) != VK_SUCCESS) return r;
  if ((r = vkBindBufferMemory(dev, S->bs, S->bs_mem, 0)) != VK_SUCCESS) return r;
  if ((r = vkMapMemory(dev, S->bs_mem, 0, VK_WHOLE_SIZE, 0, (void **)&S->bs_map)) != VK_SUCCESS) return r;
  S->key = malloc(sizeof rel_key);
  S->pkey = malloc(sizeof rel_key);
  if (!S->key || !S->pkey) return VK_ERROR_OUT_OF_HOST_MEMORY;
  S->st.fresh = 1;
  return VK_SUCCESS;
}

static int video_session_request(void) {
  volatile uint64_t *a = ctl(C_VID_ARGS), *o = ctl(C_VID_OUT);
  uint64_t id = a[0], codec = a[1];
  if (!video_ops) return VID_UNSUPPORTED;
  if (id >= VS_MAX || a[9] > 1) return -1;
  if (vs[id].live) {
    *ctl(C_TEX_BYTES) -= vs[id].bytes;
    vsession_free(&vs[id]);
  }
  if (!codec) return 0;
  VSession *S = &vs[id];
  int pr = vprofile(&S->vp, codec, a[2], a[3], a[9]);
  if (pr) { memset(S, 0, sizeof *S); return pr; }
  S->codec = (uint32_t)codec; S->depth = (uint32_t)a[3];
  VWait v;
  vw_init(&v);
  oom_mt = UINT32_MAX; oom_ask = 0;
  VkResult r = vsession_make(S, &v, a);
  if (r != VK_SUCCESS) {
    char nums[256] = "";
    if (r == VK_ERROR_OUT_OF_DEVICE_MEMORY) oom_numbers(nums, sizeof nums, oom_mt, oom_ask, v.waited);
    if (r != VK_ERROR_FORMAT_NOT_SUPPORTED) fprintf(stderr, "{\"err\":\"rigvk_video\",\"result\":%d%s}\n", r, nums);
    vsession_free(S);
    if (r == VK_ERROR_DEVICE_LOST) vkfail("video_session", r);
    return r == VK_ERROR_OUT_OF_DEVICE_MEMORY || r == VK_ERROR_OUT_OF_HOST_MEMORY ? -3 : -1;
  }
  vw_done(&v, "video");
  S->live = 1;
  *ctl(C_TEX_BYTES) += S->bytes;
  o[0] = (uint64_t)S->fmt; o[1] = (uint64_t)S->coincide; o[2] = S->bs_cap; o[3] = S->bytes;
  return 0;
}

static int vinvalid(const char *why) {
  fprintf(stderr, "{\"err\":\"rigvk_invalid_step\",\"video\":\"%s\"}\n", why);
  return -1;
}

typedef struct { const uint8_t *raw; uint64_t n; size_t used, klen; int bad, keyed; } Rel;
static void *rel_take(Rel *R, uint64_t off, size_t size, size_t align, uint64_t count, uint64_t extra, int required) {
  if (!off) {
    if (required || size * count > sizeof vzero) R->bad = 1;
    return vzero;
  }
  if (!count) return vzero;
  if (off % align || off < VDR_HEAD || off >= R->n || count > (R->n - off) / size) { R->bad = 1; return vzero; }
  uint64_t have = (R->n - off) / size, c = count + extra <= have ? count + extra : have;
  size_t bytes = size * c, at = (R->used + 63) & ~(size_t)63;
  if (at + bytes + 64 > REL_ARENA) { R->bad = 1; return vzero; }
  memcpy(rel_arena + at, R->raw + off, bytes);
  memset(rel_arena + at + bytes, 0, 64);
  R->used = at + bytes + 64;
  if (R->keyed) {
    if (R->klen + 8 + bytes > sizeof rel_key) R->bad = 1;
    else { memcpy(rel_key + R->klen, &off, 8); memcpy(rel_key + R->klen + 8, R->raw + off, bytes); R->klen += 8 + bytes; }
  }
  return rel_arena + at;
}
#define REL(R, field, T, count, extra, req) ((field) = rel_take((R), (uint64_t)(uintptr_t)(field), sizeof(T), _Alignof(T), (count), (extra), (req)))
#define TAKE(R, off, T) ((T *)rel_take((R), (off), sizeof(T), _Alignof(T), 1, 0, 1))

static void rel_h265_hrd(Rel *R, const StdVideoH265HrdParameters **pp, uint32_t sub) {
  StdVideoH265HrdParameters *h = (StdVideoH265HrdParameters *)REL(R, *pp, StdVideoH265HrdParameters, 1, 0, 0);
  if (h == (void *)vzero) return;
  REL(R, h->pSubLayerHrdParametersNal, StdVideoH265SubLayerHrdParameters, sub, 0, 0);
  REL(R, h->pSubLayerHrdParametersVcl, StdVideoH265SubLayerHrdParameters, sub, 0, 0);
}

static int vdecode_params(Rel *R, VSession *S, const VdrHead *h, void *pic, const char **why) {
  *why = "struct";
  R->keyed = 1;
  R->klen = 0;
  VkVideoSessionParametersCreateInfoKHR pci = {.sType = VK_STRUCTURE_TYPE_VIDEO_SESSION_PARAMETERS_CREATE_INFO_KHR, .videoSession = S->session};
  VkVideoDecodeH264SessionParametersAddInfoKHR a264 = {.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_SESSION_PARAMETERS_ADD_INFO_KHR};
  VkVideoDecodeH264SessionParametersCreateInfoKHR c264 = {.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_SESSION_PARAMETERS_CREATE_INFO_KHR, .maxStdSPSCount = 1, .maxStdPPSCount = 1, .pParametersAddInfo = &a264};
  VkVideoDecodeH265SessionParametersAddInfoKHR a265 = {.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_SESSION_PARAMETERS_ADD_INFO_KHR};
  VkVideoDecodeH265SessionParametersCreateInfoKHR c265 = {.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_SESSION_PARAMETERS_CREATE_INFO_KHR, .maxStdVPSCount = 1, .maxStdSPSCount = 1, .maxStdPPSCount = 1, .pParametersAddInfo = &a265};
  VkVideoDecodeAV1SessionParametersCreateInfoKHR cav1 = {.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_AV1_SESSION_PARAMETERS_CREATE_INFO_KHR};
  uint32_t d8 = S->depth - 8;
  if (S->codec == VC_H264) {
    StdVideoH264SequenceParameterSet *sps = TAKE(R, h->ps[0], StdVideoH264SequenceParameterSet);
    StdVideoH264PictureParameterSet *pps = TAKE(R, h->ps[1], StdVideoH264PictureParameterSet);
    if (R->bad || h->ps[2]) return -1;
    REL(R, sps->pOffsetForRefFrame, int32_t, sps->num_ref_frames_in_pic_order_cnt_cycle, 0, 0);
    REL(R, sps->pScalingLists, StdVideoH264ScalingLists, 1, 0, 0);
    StdVideoH264SequenceParameterSetVui *vui = (StdVideoH264SequenceParameterSetVui *)REL(R, sps->pSequenceParameterSetVui, StdVideoH264SequenceParameterSetVui, 1, 0, 0);
    if (vui != (void *)vzero) REL(R, vui->pHrdParameters, StdVideoH264HrdParameters, 1, 0, 0);
    REL(R, pps->pScalingLists, StdVideoH264ScalingLists, 1, 0, 0);
    const StdVideoDecodeH264PictureInfo *p = pic;
    if (R->bad) return -1;
    *why = "format";
    if (sps->chroma_format_idc != STD_VIDEO_H264_CHROMA_FORMAT_IDC_420 || sps->bit_depth_luma_minus8 != d8 || sps->bit_depth_chroma_minus8 != d8) return -1;
    *why = "ids";
    if (sps->seq_parameter_set_id != pps->seq_parameter_set_id || p->seq_parameter_set_id != sps->seq_parameter_set_id || p->pic_parameter_set_id != pps->pic_parameter_set_id) return -1;
    *why = "field";
    if (p->flags.field_pic_flag) return -1;
    *why = "range";
    if (sps->log2_max_frame_num_minus4 > 12 || sps->log2_max_pic_order_cnt_lsb_minus4 > 12 || sps->pic_order_cnt_type > 2) return -1;
    *why = "size";
    if ((uint64_t)(sps->pic_width_in_mbs_minus1 + 1) * 16 > S->w || (uint64_t)(sps->pic_height_in_map_units_minus1 + 1) * 16 * (2 - sps->flags.frame_mbs_only_flag) > S->h) return -1;
    a264.stdSPSCount = 1; a264.pStdSPSs = sps; a264.stdPPSCount = 1; a264.pStdPPSs = pps;
    pci.pNext = &c264;
  } else if (S->codec == VC_H265) {
    StdVideoH265VideoParameterSet *vps = TAKE(R, h->ps[0], StdVideoH265VideoParameterSet);
    StdVideoH265SequenceParameterSet *sps = TAKE(R, h->ps[1], StdVideoH265SequenceParameterSet);
    StdVideoH265PictureParameterSet *pps = TAKE(R, h->ps[2], StdVideoH265PictureParameterSet);
    if (R->bad) return -1;
    *why = "range";
    if (vps->vps_max_sub_layers_minus1 > 6 || sps->sps_max_sub_layers_minus1 > 6) return -1;
    *why = "struct";
    REL(R, vps->pDecPicBufMgr, StdVideoH265DecPicBufMgr, 1, 0, 0);
    rel_h265_hrd(R, &vps->pHrdParameters, vps->vps_max_sub_layers_minus1 + 1u);
    REL(R, vps->pProfileTierLevel, StdVideoH265ProfileTierLevel, 1, 0, 0);
    REL(R, sps->pProfileTierLevel, StdVideoH265ProfileTierLevel, 1, 0, 0);
    REL(R, sps->pDecPicBufMgr, StdVideoH265DecPicBufMgr, 1, 0, 0);
    REL(R, sps->pScalingLists, StdVideoH265ScalingLists, 1, 0, 0);
    REL(R, sps->pShortTermRefPicSet, StdVideoH265ShortTermRefPicSet, sps->num_short_term_ref_pic_sets, 0, 0);
    REL(R, sps->pLongTermRefPicsSps, StdVideoH265LongTermRefPicsSps, 1, 0, 0);
    StdVideoH265SequenceParameterSetVui *vui = (StdVideoH265SequenceParameterSetVui *)REL(R, sps->pSequenceParameterSetVui, StdVideoH265SequenceParameterSetVui, 1, 0, 0);
    if (vui != (void *)vzero) rel_h265_hrd(R, &vui->pHrdParameters, sps->sps_max_sub_layers_minus1 + 1u);
    REL(R, sps->pPredictorPaletteEntries, StdVideoH265PredictorPaletteEntries, 1, 0, 0);
    REL(R, pps->pScalingLists, StdVideoH265ScalingLists, 1, 0, 0);
    REL(R, pps->pPredictorPaletteEntries, StdVideoH265PredictorPaletteEntries, 1, 0, 0);
    const StdVideoDecodeH265PictureInfo *p = pic;
    if (R->bad) return -1;
    *why = "format";
    if (sps->chroma_format_idc != STD_VIDEO_H265_CHROMA_FORMAT_IDC_420 || sps->bit_depth_luma_minus8 != d8 || sps->bit_depth_chroma_minus8 != d8) return -1;
    *why = "ids";
    if (sps->sps_video_parameter_set_id != vps->vps_video_parameter_set_id || pps->sps_video_parameter_set_id != vps->vps_video_parameter_set_id ||
        pps->pps_seq_parameter_set_id != sps->sps_seq_parameter_set_id || p->sps_video_parameter_set_id != vps->vps_video_parameter_set_id ||
        p->pps_seq_parameter_set_id != sps->sps_seq_parameter_set_id || p->pps_pic_parameter_set_id != pps->pps_pic_parameter_set_id) return -1;
    *why = "size";
    if (!sps->pic_width_in_luma_samples || !sps->pic_height_in_luma_samples || sps->pic_width_in_luma_samples > S->w || sps->pic_height_in_luma_samples > S->h) return -1;
    a265.stdVPSCount = 1; a265.pStdVPSs = vps; a265.stdSPSCount = 1; a265.pStdSPSs = sps; a265.stdPPSCount = 1; a265.pStdPPSs = pps;
    pci.pNext = &c265;
  } else {
    StdVideoAV1SequenceHeader *sh = TAKE(R, h->ps[0], StdVideoAV1SequenceHeader);
    if (R->bad || h->ps[1] || h->ps[2]) return -1;
    const StdVideoAV1ColorConfig *cc = REL(R, sh->pColorConfig, StdVideoAV1ColorConfig, 1, 0, 1);
    REL(R, sh->pTimingInfo, StdVideoAV1TimingInfo, 1, 0, 0);
    if (R->bad) return -1;
    *why = "format";
    if (cc->BitDepth != S->depth || cc->flags.mono_chrome || cc->subsampling_x != 1 || cc->subsampling_y != 1) return -1;
    *why = "size";
    if (sh->max_frame_width_minus_1 + 1u > S->w || sh->max_frame_height_minus_1 + 1u > S->h) return -1;
    cav1.pStdSequenceHeader = sh;
    pci.pNext = &cav1;
  }
  R->keyed = 0;
  *why = "struct";
  if (R->bad) return -1;
  if (S->pend && R->klen == S->pklen && !memcmp(rel_key, S->pkey, R->klen)) return 0;
  VkVideoSessionParametersKHR np;
  VkResult r = vk_pcreate(dev, &pci, NULL, &np);
  if (r == VK_ERROR_DEVICE_LOST) vkfail("video_parameters", r);
  *why = "params";
  if (r != VK_SUCCESS) { fprintf(stderr, "{\"err\":\"rigvk_video_parameters\",\"result\":%d}\n", r); return -1; }
  vmade[nvmade] = np;
  vmade_s[nvmade++] = (uint32_t)(S - vs);
  S->pend = np;
  memcpy(S->pkey, rel_key, R->klen);
  S->pklen = R->klen;
  return 0;
}

static void vbarrier(VkImageMemoryBarrier2 *b, VkImage img, uint32_t layer, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 dst, VkAccessFlags2 access) {
  *b = (VkImageMemoryBarrier2){.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2, .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
    .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT, .dstStageMask = dst, .dstAccessMask = access, .oldLayout = from, .newLayout = to,
    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = img, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, layer, 1}};
}

static int decode_step(const Step *s, VkCommandBuffer vc) {
  uint64_t bytes = s->b, ho = s->a - *ctl(C_DEV_BASE);
  if (s->c || bytes < VDR_HEAD || bytes > VDR_MAX || ho >= heap_size || bytes > heap_size - ho) return vinvalid("block");
  memcpy(vblk, shm + heap_off + ho, bytes);
  VdrHead h;
  memcpy(&h, vblk, sizeof h);
  if (h.session >= VS_MAX || !vs[h.session].live) return vinvalid("session");
  VSession *S = &vs[h.session];
  VState *st = &S->st;
  int reset = st->fresh || (h.flags & 1), av1 = S->codec == VC_AV1;
  uint64_t bo = h.bs_addr - *ctl(C_DEV_BASE);
  if (h.flags > 1 || h.reserved0 || h.reserved1 || (!av1 && (h.tile_sizes || h.frame_header))) return vinvalid("reserved");
  for (int i = 0; i < 16; ++i) if (h.reserved2[i]) return vinvalid("reserved");
  if (h.setup_slot >= S->slots) return vinvalid("slot");
  if (h.nref > S->refs || (reset && h.nref)) return vinvalid("refs");
  if (!h.width || !h.height || h.width < S->minw || h.height < S->minh || h.width > S->w || h.height > S->h) return vinvalid("extent");
  if (!h.bs_bytes || bo >= heap_size || h.bs_bytes > heap_size - bo || (av1 && h.frame_header >= h.bs_bytes)) return vinvalid("bitstream");
  if (!h.nslice || h.nslice > 4096) return vinvalid("slices");
  uint32_t ref_slots[VS_REFS];
  for (uint32_t i = 0; i < h.nref; ++i) {
    uint32_t k = h.ref[i].slot;
    if (k >= S->slots || k == h.setup_slot || !st->active[k]) return vinvalid("refs");
    for (uint32_t j = 0; j < i; ++j) if (ref_slots[j] == k) return vinvalid("refs");
    ref_slots[i] = k;
  }
  for (uint32_t i = h.nref; i < VS_REFS; ++i) if (h.ref[i].slot || h.ref[i].info) return vinvalid("reserved");
  for (int i = 0; i < 7; ++i) {
    int32_t k = h.av1_ref_slot[i];
    if (!av1 && k) return vinvalid("reserved");
    if (!av1 || k == -1) continue;
    int found = 0;
    for (uint32_t j = 0; j < h.nref; ++j) found |= (int32_t)ref_slots[j] == k;
    if (!found) return vinvalid("av1_refs");
  }
  Rel R = {.raw = vblk, .n = bytes};
  const uint32_t *slices = rel_take(&R, h.slices, 4, 4, h.nslice, 0, 1);
  const uint32_t *tsizes = av1 ? rel_take(&R, h.tile_sizes, 4, 4, h.nslice, 0, 1) : NULL;
  if (R.bad) return vinvalid("struct");
  for (uint32_t i = 0; i < h.nslice; ++i)
    if (slices[i] >= h.bs_bytes || (av1 && (!tsizes[i] || tsizes[i] > h.bs_bytes - slices[i]))) return vinvalid("slices");
  size_t psz = S->codec == VC_H264 ? sizeof(StdVideoDecodeH264PictureInfo) : S->codec == VC_H265 ? sizeof(StdVideoDecodeH265PictureInfo) : sizeof(StdVideoDecodeAV1PictureInfo);
  size_t rsz = S->codec == VC_H264 ? sizeof(StdVideoDecodeH264ReferenceInfo) : S->codec == VC_H265 ? sizeof(StdVideoDecodeH265ReferenceInfo) : sizeof(StdVideoDecodeAV1ReferenceInfo);
  size_t pal = S->codec == VC_H264 ? _Alignof(StdVideoDecodeH264PictureInfo) : S->codec == VC_H265 ? _Alignof(StdVideoDecodeH265PictureInfo) : _Alignof(StdVideoDecodeAV1PictureInfo);
  void *pic = rel_take(&R, h.pic, psz, pal, 1, 0, 1);
  void *setup_info = rel_take(&R, h.setup_ref, rsz, 4, 1, 0, 1);
  void *ref_info[VS_REFS];
  for (uint32_t i = 0; i < h.nref; ++i) ref_info[i] = rel_take(&R, h.ref[i].info, rsz, 4, 1, 0, 1);
  if (R.bad) return vinvalid("struct");
  if (S->codec == VC_H265) {
    const StdVideoDecodeH265PictureInfo *p = pic;
    const uint8_t *lists[3] = {p->RefPicSetStCurrBefore, p->RefPicSetStCurrAfter, p->RefPicSetLtCurr};
    for (int l = 0; l < 3; ++l)
      for (uint32_t i = 0; i < STD_VIDEO_DECODE_H265_REF_PIC_SET_LIST_SIZE; ++i) {
        int found = lists[l][i] == STD_VIDEO_H265_NO_REFERENCE_PICTURE;
        for (uint32_t j = 0; j < h.nref; ++j) found |= lists[l][i] == ref_slots[j];
        if (!found) return vinvalid("rps");
      }
  } else if (av1) {
    StdVideoDecodeAV1PictureInfo *p = pic;
    StdVideoAV1TileInfo *ti = (StdVideoAV1TileInfo *)REL(&R, p->pTileInfo, StdVideoAV1TileInfo, 1, 0, 1);
    if (R.bad) return vinvalid("struct");
    if (!ti->TileCols || !ti->TileRows || ti->TileCols > STD_VIDEO_AV1_MAX_TILE_COLS || ti->TileRows > STD_VIDEO_AV1_MAX_TILE_ROWS ||
        h.nslice > (uint32_t)ti->TileCols * ti->TileRows) return vinvalid("tiles");
    REL(&R, ti->pMiColStarts, uint16_t, ti->TileCols, 1, 1);
    REL(&R, ti->pMiRowStarts, uint16_t, ti->TileRows, 1, 1);
    REL(&R, ti->pWidthInSbsMinus1, uint16_t, ti->TileCols, 0, 1);
    REL(&R, ti->pHeightInSbsMinus1, uint16_t, ti->TileRows, 0, 1);
    REL(&R, p->pQuantization, StdVideoAV1Quantization, 1, 0, 0);
    REL(&R, p->pSegmentation, StdVideoAV1Segmentation, 1, 0, 0);
    REL(&R, p->pLoopFilter, StdVideoAV1LoopFilter, 1, 0, 0);
    REL(&R, p->pCDEF, StdVideoAV1CDEF, 1, 0, 0);
    REL(&R, p->pLoopRestoration, StdVideoAV1LoopRestoration, 1, 0, 0);
    REL(&R, p->pGlobalMotion, StdVideoAV1GlobalMotion, 1, 0, 0);
    REL(&R, p->pFilmGrain, StdVideoAV1FilmGrain, 1, 0, 0);
    if (R.bad) return vinvalid("struct");
    if (p->flags.apply_grain && (!S->vp.av1.filmGrainSupport || S->coincide)) return vinvalid("grain");
  }
  const char *why;
  if (vdecode_params(&R, S, &h, pic, &why)) return vinvalid(why);
  VkDeviceSize at = (S->bs_used + S->bs_align - 1) / S->bs_align * S->bs_align;
  VkDeviceSize range = (h.bs_bytes + S->bs_size_align - 1) / S->bs_size_align * S->bs_size_align;
  if (at > S->bs_cap || range > S->bs_cap - at) return vinvalid("capacity");
  memcpy(S->bs_map + at, shm + heap_off + bo, h.bs_bytes);
  memset(S->bs_map + at + h.bs_bytes, 0, range - h.bs_bytes);
  S->bs_used = at + range;
  if (reset) memset(st->active, 0, sizeof st->active);
  VkImageMemoryBarrier2 ib[VS_REFS + 2];
  uint32_t nb = 0;
  if (st->lay[h.setup_slot] != VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR)
    vbarrier(&ib[nb++], S->dpb, h.setup_slot, st->lay[h.setup_slot], VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR, VK_PIPELINE_STAGE_2_VIDEO_DECODE_BIT_KHR,
             VK_ACCESS_2_VIDEO_DECODE_READ_BIT_KHR | VK_ACCESS_2_VIDEO_DECODE_WRITE_BIT_KHR);
  if (!S->coincide && st->olay[h.setup_slot] != VK_IMAGE_LAYOUT_VIDEO_DECODE_DST_KHR)
    vbarrier(&ib[nb++], S->out, h.setup_slot, st->olay[h.setup_slot], VK_IMAGE_LAYOUT_VIDEO_DECODE_DST_KHR, VK_PIPELINE_STAGE_2_VIDEO_DECODE_BIT_KHR, VK_ACCESS_2_VIDEO_DECODE_WRITE_BIT_KHR);
  for (uint32_t i = 0; i < h.nref; ++i)
    if (st->lay[ref_slots[i]] != VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR)
      vbarrier(&ib[nb++], S->dpb, ref_slots[i], st->lay[ref_slots[i]], VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR, VK_PIPELINE_STAGE_2_VIDEO_DECODE_BIT_KHR, VK_ACCESS_2_VIDEO_DECODE_READ_BIT_KHR);
  VkMemoryBarrier2 mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT,
    .dstStageMask = VK_PIPELINE_STAGE_2_VIDEO_DECODE_BIT_KHR, .dstAccessMask = VK_ACCESS_2_VIDEO_DECODE_READ_BIT_KHR | VK_ACCESS_2_VIDEO_DECODE_WRITE_BIT_KHR};
  VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &mb, .imageMemoryBarrierCount = nb, .pImageMemoryBarriers = ib};
  vk_barrier2(vc, &di);
  VkVideoPictureResourceInfoKHR setup_res = {.sType = VK_STRUCTURE_TYPE_VIDEO_PICTURE_RESOURCE_INFO_KHR, .codedExtent = {h.width, h.height},
    .baseArrayLayer = h.setup_slot, .imageViewBinding = S->dpb_view}, out_res = setup_res, ref_res[VS_REFS];
  if (!S->coincide) out_res.imageViewBinding = S->out_view;
  VkVideoDecodeH264DpbSlotInfoKHR d264[VS_REFS + 1];
  VkVideoDecodeH265DpbSlotInfoKHR d265[VS_REFS + 1];
  VkVideoDecodeAV1DpbSlotInfoKHR dav1[VS_REFS + 1];
  VkVideoReferenceSlotInfoKHR begin_slots[VS_REFS + 1], dec_slots[VS_REFS + 1];
  for (uint32_t i = 0; i <= h.nref; ++i) {
    void *info = i < h.nref ? ref_info[i] : setup_info;
    d264[i] = (VkVideoDecodeH264DpbSlotInfoKHR){.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_DPB_SLOT_INFO_KHR, .pStdReferenceInfo = info};
    d265[i] = (VkVideoDecodeH265DpbSlotInfoKHR){.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_DPB_SLOT_INFO_KHR, .pStdReferenceInfo = info};
    dav1[i] = (VkVideoDecodeAV1DpbSlotInfoKHR){.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_AV1_DPB_SLOT_INFO_KHR, .pStdReferenceInfo = info};
    void *dpb_info = S->codec == VC_H264 ? (void *)&d264[i] : S->codec == VC_H265 ? (void *)&d265[i] : (void *)&dav1[i];
    if (i < h.nref) {
      uint32_t k = ref_slots[i];
      ref_res[i] = (VkVideoPictureResourceInfoKHR){.sType = VK_STRUCTURE_TYPE_VIDEO_PICTURE_RESOURCE_INFO_KHR, .codedExtent = {st->ew[k], st->eh[k]}, .baseArrayLayer = k, .imageViewBinding = S->dpb_view};
      begin_slots[i] = (VkVideoReferenceSlotInfoKHR){.sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR, .slotIndex = (int32_t)k, .pPictureResource = &ref_res[i]};
      dec_slots[i] = begin_slots[i];
      dec_slots[i].pNext = dpb_info;
    } else {
      begin_slots[i] = (VkVideoReferenceSlotInfoKHR){.sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR, .slotIndex = -1, .pPictureResource = &setup_res};
      dec_slots[i] = (VkVideoReferenceSlotInfoKHR){.sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR, .pNext = dpb_info, .slotIndex = (int32_t)h.setup_slot, .pPictureResource = &setup_res};
    }
  }
  VkVideoBeginCodingInfoKHR bi = {.sType = VK_STRUCTURE_TYPE_VIDEO_BEGIN_CODING_INFO_KHR, .videoSession = S->session, .videoSessionParameters = S->pend,
    .referenceSlotCount = h.nref + 1, .pReferenceSlots = begin_slots};
  vk_vbegin(vc, &bi);
  if (reset) {
    VkVideoCodingControlInfoKHR ci = {.sType = VK_STRUCTURE_TYPE_VIDEO_CODING_CONTROL_INFO_KHR, .flags = VK_VIDEO_CODING_CONTROL_RESET_BIT_KHR};
    vk_vcontrol(vc, &ci);
  }
  VkVideoDecodeH264PictureInfoKHR p264 = {.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_PICTURE_INFO_KHR, .pStdPictureInfo = pic, .sliceCount = h.nslice, .pSliceOffsets = slices};
  VkVideoDecodeH265PictureInfoKHR p265 = {.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_PICTURE_INFO_KHR, .pStdPictureInfo = pic, .sliceSegmentCount = h.nslice, .pSliceSegmentOffsets = slices};
  VkVideoDecodeAV1PictureInfoKHR pav1 = {.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_AV1_PICTURE_INFO_KHR, .pStdPictureInfo = pic, .frameHeaderOffset = h.frame_header,
    .tileCount = h.nslice, .pTileOffsets = slices, .pTileSizes = tsizes};
  memcpy(pav1.referenceNameSlotIndices, h.av1_ref_slot, sizeof h.av1_ref_slot);
  VkVideoDecodeInfoKHR dinfo = {.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_INFO_KHR,
    .pNext = S->codec == VC_H264 ? (void *)&p264 : S->codec == VC_H265 ? (void *)&p265 : (void *)&pav1,
    .srcBuffer = S->bs, .srcBufferOffset = at, .srcBufferRange = range, .dstPictureResource = out_res,
    .pSetupReferenceSlot = &dec_slots[h.nref], .referenceSlotCount = h.nref, .pReferenceSlots = dec_slots};
  vk_vdecode(vc, &dinfo);
  VkVideoEndCodingInfoKHR ei = {.sType = VK_STRUCTURE_TYPE_VIDEO_END_CODING_INFO_KHR};
  vk_vend(vc, &ei);
  st->lay[h.setup_slot] = VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR;
  for (uint32_t i = 0; i < h.nref; ++i) st->lay[ref_slots[i]] = VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR;
  if (!S->coincide) st->olay[h.setup_slot] = VK_IMAGE_LAYOUT_VIDEO_DECODE_DST_KHR;
  int isref = S->codec == VC_H264 ? ((const StdVideoDecodeH264PictureInfo *)pic)->flags.is_reference :
              S->codec == VC_H265 ? ((const StdVideoDecodeH265PictureInfo *)pic)->flags.IsReference :
              ((const StdVideoDecodeAV1PictureInfo *)pic)->refresh_frame_flags != 0;
  st->active[h.setup_slot] = (uint8_t)!!isref;
  st->decoded[h.setup_slot] = 1;
  st->ew[h.setup_slot] = h.width;
  st->eh[h.setup_slot] = h.height;
  st->fresh = 0;
  return 0;
}

static int vcopy_step(const Step *s) {
  if (s->a >= VS_MAX || !vs[s->a].live) return vinvalid("session");
  VSession *S = &vs[s->a];
  VState *st = &S->st;
  uint64_t k = s->b, r[4];
  memcpy(r, s->pc, sizeof r);
  if (k >= S->slots || !st->decoded[k]) return vinvalid("slot");
  for (int i = 4; i < PC_BYTES / 8; ++i) { uint64_t z; memcpy(&z, s->pc + 8 * i, 8); if (z) return vinvalid("reserved"); }
  if (!r[2] && !r[3] && !r[0] && !r[1]) { r[2] = st->ew[k]; r[3] = st->eh[k]; }
  if (!r[2] || !r[3] || (r[0] | r[1]) & 1 || r[0] > st->ew[k] || r[1] > st->eh[k] || r[2] > st->ew[k] - r[0] || r[3] > st->eh[k] - r[1]) return vinvalid("rect");
  uint64_t bps = S->depth > 8 ? 2 : 1, cw = (r[2] + 1) / 2, ch = (r[3] + 1) / 2, yb = r[2] * r[3] * bps, co = (yb + 3) & ~3ull, total = co + cw * ch * 2 * bps;
  Region d = region(s->c, total);
  if (!d.buffer || (d.offset & 3)) return vinvalid("dst");
  VkImage img = S->coincide ? S->dpb : S->out;
  VkImageLayout *lay = S->coincide ? &st->lay[k] : &st->olay[k];
  if (*lay != VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) {
    VkImageMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
      .oldLayout = *lay, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .image = img, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, (uint32_t)k, 1}};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
    *lay = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
  }
  VkBufferImageCopy c[2] = {
    {.bufferOffset = d.offset, .imageSubresource = {VK_IMAGE_ASPECT_PLANE_0_BIT, 0, (uint32_t)k, 1}, .imageOffset = {(int32_t)r[0], (int32_t)r[1], 0}, .imageExtent = {(uint32_t)r[2], (uint32_t)r[3], 1}},
    {.bufferOffset = d.offset + co, .imageSubresource = {VK_IMAGE_ASPECT_PLANE_1_BIT, 0, (uint32_t)k, 1}, .imageOffset = {(int32_t)r[0] / 2, (int32_t)r[1] / 2, 0}, .imageExtent = {(uint32_t)cw, (uint32_t)ch, 1}}};
  vkCmdCopyImageToBuffer(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, d.buffer, 2, c);
  return 0;
}

static void vlist_begin(void) {
  nvmade = 0;
  for (int i = 0; i < VS_MAX; ++i) { vsaved[i] = vs[i].st; vs[i].bs_used = 0; }
}
static void vlist_end(int queued) {
  for (uint32_t i = 0; i < nvmade; ++i) {
    VSession *S = &vs[vmade_s[i]];
    if (!queued || vmade[i] != S->pend) vk_pdestroy(dev, vmade[i], NULL);
  }
  for (int i = 0; i < VS_MAX; ++i) {
    VSession *S = &vs[i];
    if (!S->live) continue;
    if (!queued) { S->st = vsaved[i]; S->pend = S->params; S->pklen = S->klen; memcpy(S->pkey, S->key, S->klen); continue; }
    if (S->pend != S->params) {
      if (S->params) vk_pdestroy(dev, S->params, NULL);
      S->params = S->pend;
      memcpy(S->key, S->pkey, S->pklen);
      S->klen = S->pklen;
    }
  }
  nvmade = 0;
}

static const char *gc_find(uint32_t id, uint32_t *kind, uint32_t *k, char *ta, char *tb, const char **fn, uint32_t *fnlen) {
  uint64_t nwords;
  const uint32_t *w = spv_get(&nwords);
  nwords /= 4;
  for (uint64_t i = 5; w && i < nwords;) {
    uint32_t wc = w[i] >> 16, op = w[i] & 0xffff;
    if (!wc || i + wc > nwords) return NULL;
    if (op == 7 && wc > 2) {
      const char *str = (const char *)&w[i + 2];
      size_t len = strnlen(str, (wc - 2) * 4);
      unsigned id2, kind2, k2, n = 0;
      char a2[8], b2[8];
      if (len < (wc - 2) * 4 && sscanf(str, "rigc_contract %u %u %u %7s %7s %n", &id2, &kind2, &k2, a2, b2, (int *)&n) == 5 && n && id2 == id) {
        *kind = kind2; *k = k2; memcpy(ta, a2, 8); memcpy(tb, b2, 8); *fn = str + n; *fnlen = (uint32_t)(len - n);
        return str;
      }
    }
    i += wc;
  }
  return NULL;
}

static void gc_value(char *out, size_t cap, const char *t, uint64_t bits) {
  if (!strcmp(t, "i64")) snprintf(out, cap, "%lld", (long long)bits);
  else if (!strcmp(t, "i32")) snprintf(out, cap, "%d", (int)(uint32_t)bits);
  else if (!strcmp(t, "bool")) snprintf(out, cap, "%u", (unsigned)(bits & 1));
  else if (!strcmp(t, "f32")) { float f; uint32_t u = (uint32_t)bits; memcpy(&f, &u, 4); snprintf(out, cap, "\"%.9g\"", f); }
  else if (!strcmp(t, "f64")) { double d; memcpy(&d, &bits, 8); snprintf(out, cap, "\"%.17g\"", d); }
  else if (!strcmp(t, "ptr")) snprintf(out, cap, "\"0x%llx\"", (unsigned long long)bits);
  else snprintf(out, cap, "null");
}

static int gc_need(void) {
  uint64_t nbytes, nwords;
  const uint32_t *w = spv_get(&nbytes);
  if (!w) return 0;
  nwords = nbytes / 4;
  for (uint64_t i = 5; i < nwords;) {
    uint32_t wc = w[i] >> 16, op = w[i] & 0xffff;
    if (!wc || i + wc > nwords) return 0;
    if (op == 72 && wc == 5 && w[i + 3] == 35 && w[i + 4] >= PC_BYTES) return 1;
    i += wc;
  }
  return 0;
}
static int gc_refuse(void) {
  if (gc_ok || !gc_need()) return 0;
  fprintf(stderr, "{\"err\":\"rigvk_contracts_unsupported\",\"need\":\"maxPushConstantsSize >= 136\"}\n");
  return 1;
}
static int nu_refuse(void) {
  uint64_t nbytes, nwords;
  const uint32_t *w = spv_get(&nbytes);
  if (!w) return 0;
  nwords = nbytes / 4;
  int need_s = 0, need_t = 0;
  for (uint64_t i = 5; i < nwords;) {
    uint32_t wc = w[i] >> 16, op = w[i] & 0xffff;
    if (!wc || i + wc > nwords) break;
    if (op == 17 && wc == 2) { need_s |= w[i + 1] == 5307; need_t |= w[i + 1] == 5309; }
    else if (op != 17 && op != 10 && op != 11 && op != 14) break;
    i += wc;
  }
  if ((!need_s || nu_sampled) && (!need_t || nu_storage)) return 0;
  int ms = need_s && !nu_sampled, mt = need_t && !nu_storage;
  fprintf(stderr, "{\"err\":\"rigvk_nonuniform_unsupported\",\"need\":\"%s%s%s\"}\n", ms ? "shaderSampledImageArrayNonUniformIndexing" : "",
          ms && mt ? "+" : "", mt ? "shaderStorageImageArrayNonUniformIndexing" : "");
  return 1;
}
static int mod_refuse(void) { return gc_refuse() || nu_refuse(); }

static int gc_report(void) {
  if (!gc_ok) return 0;
  uint32_t count;
  memcpy(&count, gcmap, 4);
  *ctl(C_GC_COUNT) = count;
  if (!count) return 0;
  uint32_t n = count < GC_MAX ? count : GC_MAX;
  memcpy(shm + C_GC_REC, gcmap + 64, (size_t)(n < GC_COPY ? n : GC_COPY) * GC_REC);
  static const char *kinds[] = {"require", "ensure", "check"};
  uint32_t pick[GC_PRINT], np = 0;
  uint8_t used[GC_MAX] = {0};
  for (int pass = 0; pass < 2; pass++)
    for (uint32_t i = 0; i < n && np < GC_PRINT; i++) {
      uint32_t id;
      memcpy(&id, gcmap + 64 + (size_t)i * GC_REC, 4);
      int dup = 0;
      for (uint32_t j = 0; j < np && !pass; j++) { uint32_t id2; memcpy(&id2, gcmap + 64 + (size_t)pick[j] * GC_REC, 4); dup |= id2 == id; }
      if (!used[i] && !dup) { used[i] = 1; pick[np++] = i; }
    }
  for (uint32_t q = 0; q < np; q++) {
    const uint8_t *r = gcmap + 64 + (size_t)pick[q] * GC_REC;
    uint32_t id, gx, gy, gz, kind = 0, k = 0, fnlen = 0;
    uint64_t a, b;
    memcpy(&id, r, 4); memcpy(&gx, r + 4, 4); memcpy(&gy, r + 8, 4); memcpy(&gz, r + 12, 4); memcpy(&a, r + 16, 8); memcpy(&b, r + 24, 8);
    char ta[8] = "-", tb[8] = "-", va[48], vb[48];
    const char *fn = "?";
    if (!gc_find(id, &kind, &k, ta, tb, &fn, &fnlen)) { fn = "?"; fnlen = 1; }
    gc_value(va, sizeof va, ta, a);
    gc_value(vb, sizeof vb, tb, b);
    fprintf(stderr, "{\"gpu_contract\":\"%s\",\"fn\":\"%.*s\",\"check\":%u,\"gid\":[%u,%u,%u],\"a\":%s,\"b\":%s,\"failures\":%u}\n",
            kinds[kind < 3 ? kind : 2], (int)fnlen, fn, k, gx, gy, gz, va, vb, count);
  }
  return -7;
}

static int record_compute_step(Step *s, uint64_t *hash, VkPipeline *bound) {
  if (s->kind == 1 || s->kind == STEP_INDIRECT || s->kind == STEP_INDIRECT_REUSE) {
    const uint32_t *max = props.limits.maxComputeWorkGroupCount;
    if (!memchr(s->name, 0, sizeof s->name) || (s->kind == 1 && (s->a > max[0] || s->b > max[1] || s->c > max[2]))) return invalid();
    Region args = {0};
    if (s->kind != 1) { args = region(s->a, 12); if (!args.buffer || (args.offset & 3)) return invalid(); }
    if (!*hash) { *hash = module_hash(); if (mod_refuse()) return invalid(); }
    VkPipeline p = get_pipeline(s->name, *hash, s->smask, s->sval, 0);
    if (p != *bound) { vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p); *bound = p; }
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, PC_BYTES, s->pc);
    if (s->kind == 1) vkCmdDispatch(cmd, s->a, s->b, s->c);
    else vkCmdDispatchIndirect(cmd, args.buffer, args.offset);
  } else if (s->kind == STEP_VCOPY) {
    if (vcopy_step(s)) return -1;
  } else if (s->kind >= 4) {
    if (texture_step(s)) return -1;
  } else {
    Region dst = region(s->a, s->c);
    if (!dst.buffer || !s->c) return invalid();
    if (s->kind == 2) {
      Region src = region(s->b, s->c);
      if (!src.buffer || (dst.buffer == src.buffer && dst.offset < src.offset+s->c && src.offset < dst.offset+s->c)) return invalid();
      VkBufferCopy copy = {.srcOffset = src.offset, .dstOffset = dst.offset, .size = s->c};
      vkCmdCopyBuffer(cmd, src.buffer, dst.buffer, 1, &copy);
    } else if (s->kind == 3 && !((dst.offset | s->c) & 3))
      vkCmdFillBuffer(cmd, dst.buffer, dst.offset, s->c, (uint32_t)s->b);
    else return invalid();
  }
  return 0;
}

static VkCommandBuffer seg_buffer(int video, uint32_t i) {
  VkCommandBuffer *b = video ? &vcmds[i] : &ccmds[i];
  if (!*b) {
    VkCommandBufferAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = video ? vpool : cpool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
    VK(vkAllocateCommandBuffers(dev, &ai, b));
  }
  return *b;
}

static int submit_video(Step *steps, uint64_t count) {
  uint64_t skip = *ctl(C_EXPORT_SKIP), seg_end[SEG_MAX];
  uint32_t seg_q[SEG_MAX], nseg = 0, nc = 0, nv = 0;
  int firstc = -1, lastc = -1;
  if (!video_ops) return vinvalid("unsupported");
  for (uint64_t i = 0; i < count; ++i) {
    uint32_t q = steps[i].kind == STEP_DECODE;
    if (!nseg || seg_q[nseg - 1] != q) { if (nseg == SEG_MAX) return vinvalid("segments"); seg_q[nseg++] = q; }
    seg_end[nseg - 1] = i + 1;
    steps[i].ns = 0;
  }
  VkCommandBuffer segcb[SEG_MAX];
  for (uint32_t k = 0; k < nseg; ++k) {
    segcb[k] = seg_q[k] ? seg_buffer(1, nv++) : seg_buffer(0, nc++);
    if (!seg_q[k]) { if (firstc < 0) firstc = (int)k; lastc = (int)k; }
    if (k + 1 < nseg && !segsem[k]) {
      VkSemaphoreCreateInfo sci = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
      VK(vkCreateSemaphore(dev, &sci, NULL, &segsem[k]));
    }
  }
  VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
  const VkPipelineStageFlags list_stages = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
  const VkMemoryBarrier first = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                                 .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
  const VkMemoryBarrier between = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
                                   .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT};
  VkCommandBuffer main_cmd = cmd;
  uint64_t i = 0, hash = 0;
  for (uint32_t k = 0; k < nseg; ++k) {
    VkCommandBuffer cb = segcb[k];
    VK(vkResetCommandBuffer(cb, 0));
    VK(vkBeginCommandBuffer(cb, &bi));
    if (seg_q[k]) {
      for (; i < seg_end[k]; ++i) if (decode_step(&steps[i], cb)) return -1;
    } else {
      cmd = cb;
      if (descriptors) {
        if ((int)k == firstc) {
          for (int t = 0; t < 2; ++t) start_texture(&dummy[t]);
          for (int t = 0; t < TEX_COUNT; ++t) start_texture(&textures[t]);
          foreign_barriers(1, skip);
        }
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &descriptors, 0, NULL);
      }
      if (gc_ok) vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, PC_RING, 8, &gc_addr);
      VkPipeline bound = VK_NULL_HANDLE;
      for (uint64_t i0 = i; i < seg_end[k]; ++i) {
        if (i == i0) vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &first, 0, NULL, 0, NULL);
        else vkCmdPipelineBarrier(cmd, list_stages, list_stages, 0, 1, &between, 0, NULL, 0, NULL);
        if (record_compute_step(&steps[i], &hash, &bound)) { cmd = main_cmd; return -1; }
      }
      if ((int)k == lastc) {
        VkMemoryBarrier mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
        if (descriptors) foreign_barriers(0, skip);
      }
      cmd = main_cmd;
    }
    VK(vkEndCommandBuffer(cb));
  }
  if (copy_mode) memcpy(devmap, shm + heap_off, heap_size);
  if (gc_ok) memset(gcmap, 0, 64);
  VK(vkResetFences(dev, 1, &fence));
  for (uint32_t k = 0; k < nseg; ++k) {
    VkPipelineStageFlags ws = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    int last = k + 1 == nseg, sig = last ? pending_point && tl_mode == TL_SYNC_FILE && !copy_mode : 1;
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .waitSemaphoreCount = k > 0, .pWaitSemaphores = k ? &segsem[k - 1] : NULL, .pWaitDstStageMask = &ws,
                       .commandBufferCount = 1, .pCommandBuffers = &segcb[k], .signalSemaphoreCount = (uint32_t)sig, .pSignalSemaphores = last ? &tl_sem : &segsem[k]};
    VK(vkQueueSubmit(seg_q[k] ? vqueue : queue, 1, &si, last ? fence : VK_NULL_HANDLE));
  }
  tl_attach();
  VK(vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX));
  *ctl(C_NS) = 0;
  if (firstc >= 0) {
    for (int t = 0; t < 2; ++t) dummy[t].initialized = 1;
    for (int t = 0; t < TEX_COUNT; ++t) {
      textures[t].initialized = !!textures[t].image;
      if (descriptors && export_moves(t, skip)) textures[t].foreign = 1;
    }
  }
  if (copy_mode) memcpy(shm + heap_off, devmap, heap_size);
  return gc_report();
}

static int submit_plain(Step *steps, uint64_t count);
static int chain_mode;
static int submit(Step *steps, uint64_t count) {
  *ctl(C_GC_COUNT) = 0;
  if (count > MAX_STEPS) return invalid();
  int video = 0;
  for (uint64_t i = 0; i < count; ++i) video |= steps[i].kind == STEP_DECODE;
  if (video) for (uint64_t i = 0; i < count; ++i) if (steps[i].kind == STEP_INDIRECT || steps[i].kind == STEP_INDIRECT_REUSE) return invalid();
  vlist_begin();
  int r = video ? submit_video(steps, count) : submit_plain(steps, count);
  vlist_end(r != -1);
  return r;
}

static int submit_plain(Step *steps, uint64_t count) {
  uint64_t skip = *ctl(C_EXPORT_SKIP);
  VK(vkResetCommandBuffer(cmd, 0));
  VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
  VK(vkBeginCommandBuffer(cmd, &bi));
  if (queries) {
    vkCmdResetQueryPool(cmd, queries, 0, count+1);
    vkCmdWriteTimestamp(cmd, chain_mode ? VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, queries, 0);
  }
  if (descriptors) {
    for (int i = 0; i < 2; ++i) start_texture(&dummy[i]);
    for (int i = 0; i < TEX_COUNT; ++i) start_texture(&textures[i]);
    foreign_barriers(1, skip);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &descriptors, 0, NULL);
  }
  if (gc_ok) vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, PC_RING, 8, &gc_addr);
  uint64_t hash = 0, published[MAX_PUBLISHED];
  uint32_t npublished = 0;
  VkPipeline bound = VK_NULL_HANDLE;
  const VkPipelineStageFlags list_stages = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
  const VkMemoryBarrier first = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                                 .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
  const VkMemoryBarrier between = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
                                   .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT};
  for (uint64_t i = 0; i < count; ++i) {
    Step *s = &steps[i];
    if (s->kind == STEP_INDIRECT_REUSE) {
      uint32_t k = 0;
      while (k < npublished && published[k] != s->a) k++;
      if (k == npublished) return invalid();
    }
    if (s->kind == STEP_INDIRECT && npublished < MAX_PUBLISHED) {
      uint32_t k = 0;
      while (k < npublished && published[k] != s->a) k++;
      if (k == npublished) published[npublished++] = s->a;
    }
    if (!i) vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &first, 0, NULL, 0, NULL);
    else if (s->kind == STEP_INDIRECT) {
      VkMemoryBarrier ind = between;
      ind.dstAccessMask |= VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
      vkCmdPipelineBarrier(cmd, list_stages, list_stages | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT, 0, 1, &ind, 0, NULL, 0, NULL);
    } else vkCmdPipelineBarrier(cmd, list_stages, list_stages, 0, 1, &between, 0, NULL, 0, NULL);
    if (record_compute_step(s, &hash, &bound)) return -1;
    if (queries) vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, queries, i+1);
  }
  VkMemoryBarrier mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
  if (descriptors) foreign_barriers(0, skip);
  if (copy_mode) memcpy(devmap, shm + heap_off, heap_size);
  VK(vkEndCommandBuffer(cmd));
  VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd,
                     .signalSemaphoreCount = pending_point && tl_mode == TL_SYNC_FILE && !copy_mode, .pSignalSemaphores = &tl_sem};
  if (gc_ok) memset(gcmap, 0, 64);
  VK(vkResetFences(dev, 1, &fence));
  VK(vkQueueSubmit(queue, 1, &si, fence));
  tl_attach();
  if (chain_mode) {
    for (int i = 0; i < 2; ++i) dummy[i].initialized = 1;
    for (int i = 0; i < TEX_COUNT; ++i) {
      textures[i].initialized = !!textures[i].image;
      if (descriptors && export_moves(i, skip)) textures[i].foreign = 1;
    }
    if (pending_point) VK(vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX));
    return 0;
  }
  VK(vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX));
  if (queries) {
    uint64_t ticks[MAX_STEPS+1], mask = UINT64_MAX >> (64-timestamp_bits);
    VK(vkGetQueryPoolResults(dev, queries, 0, count+1, (count+1)*8, ticks, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
    double period = props.limits.timestampPeriod;
    *ctl(C_NS) = ((ticks[count]-ticks[0]) & mask)*period;
    for (uint64_t i = 0; i < count; ++i) steps[i].ns = ((ticks[i+1]-ticks[i]) & mask)*period;
  }
  for (int i = 0; i < 2; ++i) dummy[i].initialized = 1;
  for (int i = 0; i < TEX_COUNT; ++i) {
    textures[i].initialized = !!textures[i].image;
    if (descriptors && export_moves(i, skip)) textures[i].foreign = 1;
  }
  if (copy_mode) memcpy(shm + heap_off, devmap, heap_size);
  return gc_report();
}

typedef struct { VkCommandBuffer cmd; VkFence fence; VkQueryPool q; uint64_t seq, count; int busy; } ChainSlot;
typedef struct { uint64_t seq, ns, count, gc_count; int64_t status; uint64_t step_ns[MAX_STEPS]; uint8_t gcrec[GC_COPY * GC_REC]; } ChainRes;
static ChainSlot cslot[NCHAIN];
static ChainRes cres[NCHAIN];
static uint64_t chain_last, chain_done;
static int chain_ready;
static const size_t GC_RING = 64 + (GC_MAX + 1) * GC_REC;

static void chain_setup(void) {
  if (chain_ready) return;
  chain_ready = 1;
  for (int k = 0; k < NCHAIN; ++k) {
    VkCommandBufferAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = cpool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
    VK(vkAllocateCommandBuffers(dev, &ai, &cslot[k].cmd));
    VkFenceCreateInfo fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VK(vkCreateFence(dev, &fci, 0, &cslot[k].fence));
    if (queries) {
      VkQueryPoolCreateInfo qi = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = MAX_STEPS+1};
      VK(vkCreateQueryPool(dev, &qi, 0, &cslot[k].q));
    }
  }
}

static void chain_finish(int k) {
  ChainSlot *s = &cslot[k];
  VK(vkWaitForFences(dev, 1, &s->fence, VK_TRUE, UINT64_MAX));
  ChainRes *r = &cres[s->seq % NCHAIN];
  memset(r, 0, offsetof(ChainRes, step_ns));
  r->seq = s->seq;
  r->count = s->count;
  if (s->q && s->count) {
    uint64_t ticks[MAX_STEPS+1], mask = UINT64_MAX >> (64-timestamp_bits);
    VK(vkGetQueryPoolResults(dev, s->q, 0, s->count+1, (s->count+1)*8, ticks, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
    double period = props.limits.timestampPeriod;
    r->ns = ((ticks[s->count]-ticks[0]) & mask)*period;
    for (uint64_t i = 0; i < s->count; ++i) r->step_ns[i] = ((ticks[i+1]-ticks[i]) & mask)*period;
  }
  uint8_t *map0 = gcmap;
  if (gc_ok) gcmap = map0 + (size_t)(k + 1) * GC_RING;
  *ctl(C_GC_COUNT) = 0;
  r->status = gc_report();
  r->gc_count = *ctl(C_GC_COUNT);
  if (r->gc_count) memcpy(r->gcrec, shm + C_GC_REC, sizeof r->gcrec);
  gcmap = map0;
  s->busy = 0;
  chain_done = s->seq;
}

static int chain_oldest(void) {
  int k = -1;
  for (int i = 0; i < NCHAIN; ++i) if (cslot[i].busy && (k < 0 || cslot[i].seq < cslot[k].seq)) k = i;
  return k;
}

static void chain_collect(void) {
  for (int k; (k = chain_oldest()) >= 0;) {
    VkResult fr = vkGetFenceStatus(dev, cslot[k].fence);
    if (fr == VK_NOT_READY) break;
    VK(fr);
    chain_finish(k);
  }
}

static void chain_drain(void) {
  for (int k; (k = chain_oldest()) >= 0;) chain_finish(k);
}

static int64_t chain_refuse(const char *why) {
  fprintf(stderr, "{\"err\":\"rigvk_chain\",\"reason\":\"%s\"}\n", why);
  return -1;
}

static int64_t chain_submit(Step *steps, uint64_t count) {
  if (copy_mode) return chain_refuse("copy_mode");
  for (uint64_t i = 0; i < count; ++i) if (steps[i].kind == STEP_DECODE) return chain_refuse("video");
  if (pending_point && tl_mode != TL_SYNC_FILE) return chain_refuse("cpu_signal");
  chain_setup();
  chain_collect();
  int k = -1;
  for (int i = 0; i < NCHAIN && k < 0; ++i) if (!cslot[i].busy) k = i;
  if (k < 0) { chain_finish(chain_oldest()); for (int i = 0; i < NCHAIN && k < 0; ++i) if (!cslot[i].busy) k = i; }
  VkCommandBuffer c0 = cmd;
  VkFence f0 = fence;
  VkQueryPool q0 = queries;
  uint8_t *m0 = gcmap;
  uint64_t a0 = gc_addr;
  cmd = cslot[k].cmd;
  fence = cslot[k].fence;
  queries = cslot[k].q;
  if (gc_ok) { gcmap = m0 + (size_t)(k + 1) * GC_RING; gc_addr = a0 + (uint64_t)(k + 1) * GC_RING; }
  chain_mode = 1;
  int r = submit(steps, count);
  chain_mode = 0;
  cmd = c0; fence = f0; queries = q0; gcmap = m0; gc_addr = a0;
  if (r) return r;
  cslot[k].busy = 1;
  cslot[k].seq = ++chain_last;
  cslot[k].count = count;
  return (int64_t)cslot[k].seq;
}

static int64_t chain_poll(uint64_t seq) {
  chain_collect();
  if (!seq || seq > chain_last) return -1;
  return seq <= chain_done;
}

static int64_t chain_wait(uint64_t seq) {
  if (!seq || seq > chain_last || seq + NCHAIN <= chain_last) return -1;
  while (chain_done < seq) chain_finish(chain_oldest());
  ChainRes *r = &cres[seq % NCHAIN];
  if (r->seq != seq) return -1;
  *ctl(C_NS) = r->ns;
  *ctl(C_GC_COUNT) = r->gc_count;
  if (r->gc_count) memcpy(shm + C_GC_REC, r->gcrec, sizeof r->gcrec);
  return r->status;
}

static int64_t chain_steps(uint64_t seq, uint64_t off) {
  chain_collect();
  ChainRes *r = &cres[seq % NCHAIN];
  if (!seq || seq > chain_done || seq + NCHAIN <= chain_last || r->seq != seq || off % 8 || off > heap_size || r->count * 8 > heap_size - off) return -1;
  memcpy(shm + heap_off + off, r->step_ns, r->count * 8);
  return (int64_t)r->count;
}

static int slot_fd = -1;
static void cloexec_all(void) {
  DIR *d = opendir("/proc/self/fd");
  if (!d) return;
  int self = dirfd(d);
  struct dirent *e;
  while ((e = readdir(d))) {
    if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
    int fd = atoi(e->d_name);
    if (fd == self) continue;
    int fl = fcntl(fd, F_GETFD);
    if (fl >= 0 && !(fl & FD_CLOEXEC)) fcntl(fd, F_SETFD, fl | FD_CLOEXEC);
  }
  closedir(d);
}
static int client_match(const char *l, const char *test, int nv) {
  if (test) return !strcmp(l, test);
  if (nv) return !strncmp(l, "/dev/nvidia", 11) && l[11] >= '0' && l[11] <= '9';
  return !strncmp(l, "/dev/dri/renderD", 16) || !strncmp(l, "/dev/dri/card", 13);
}
static long gpu_clients(const pid_t *held, int nheld) {
  const char *tenv = getenv("RIGVK_TEST_CLIENT_NODE");
  char tbuf[4096];
  const char *test = tenv && *tenv ? (realpath(tenv, tbuf) ? tbuf : tenv) : NULL;
  int nv = access("/dev/nvidia0", F_OK) == 0;
  DIR *p = opendir("/proc");
  if (!p) return 0;
  long n = 0;
  uid_t me = getuid();
  pid_t self = getpid(), anc[64];
  int na = 0;
  for (pid_t q = getppid(); q > 1 && na < 64; ) {
    anc[na++] = q;
    char sp[64], sb[512];
    snprintf(sp, sizeof sp, "/proc/%d/stat", (int)q);
    int sf = open(sp, O_RDONLY | O_CLOEXEC);
    if (sf < 0) break;
    ssize_t k = read(sf, sb, sizeof sb - 1);
    close(sf);
    if (k <= 0) break;
    sb[k] = 0;
    char *rp = strrchr(sb, ')');
    int pp = 0;
    if (!rp || sscanf(rp + 1, " %*c %d", &pp) != 1) break;
    q = pp;
  }
  struct dirent *e;
  while ((e = readdir(p))) {
    if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
    pid_t pid = atoi(e->d_name);
    int skip = pid == self;
    for (int i = 0; i < na && !skip; ++i) skip = anc[i] == pid;
    if (skip) continue;
    int is_holder = 0;
    for (int i = 0; i < nheld && !is_holder; ++i) is_holder = held[i] == pid;
    if (is_holder) { n++; continue; }
    char path[300], link[256];
    snprintf(path, sizeof path, "/proc/%s/fd", e->d_name);
    int dfd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dfd < 0) continue;
    struct stat st;
    DIR *f = fstat(dfd, &st) || st.st_uid != me ? NULL : fdopendir(dfd);
    if (!f) { close(dfd); continue; }
    struct dirent *g;
    while ((g = readdir(f))) {
      if (g->d_name[0] < '0' || g->d_name[0] > '9') continue;
      ssize_t k = readlinkat(dfd, g->d_name, link, sizeof link - 1);
      if (k <= 0) continue;
      link[k] = 0;
      if (client_match(link, test, nv)) { n++; break; }
    }
    closedir(f);
  }
  closedir(p);
  return n;
}
static void slot_fail(const char *reason, const char *extra) {
  fprintf(stderr, "{\"err\":\"rigvk_slot\",\"reason\":\"%s\"%s}\n", reason, extra);
  if (!shm) _exit(125);
  *ctl(C_STATUS) = (uint64_t)-3;
  __atomic_store_n(ctl(C_FAULT), (uint64_t)-3, __ATOMIC_RELEASE);
  __atomic_store_n(ctl(C_READY), (uint64_t)-1, __ATOMIC_RELEASE);
  wake(C_READY);
  _exit(1);
}
static int env_long(const char *name, long *out) {
  const char *e = getenv(name);
  if (!e || !*e) return 0;
  char *end;
  errno = 0;
  long v = strtol(e, &end, 10);
  if (*end || errno) return -1;
  *out = v;
  return 1;
}
static int slot_alive(int dfd, const char *name) {
  int fd = openat(dfd, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
  if (fd < 0) return errno != ENOENT;
  int alive = flock(fd, LOCK_SH | LOCK_NB) != 0;
  close(fd);
  return alive;
}
typedef struct { long ctx, vram; int owner, nh; long ahead; pid_t hp[256]; } SlotScan;
static void slot_scan(int dfd, const char *key, uint64_t ticket, SlotScan *s) {
  memset(s, 0, sizeof *s);
  int d2 = openat(dfd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  DIR *d = d2 >= 0 ? fdopendir(d2) : NULL;
  if (!d) { if (d2 >= 0) close(d2); slot_fail("dir_read", ""); }
  struct dirent *e;
  while ((e = readdir(d))) {
    const char *n = e->d_name;
    if (!strncmp(n, "cap.", 4)) {
      int cp = atoi(n + 4);
      if (cp > 0 && kill(cp, 0) && errno == ESRCH) unlinkat(dfd, n, 0);
      continue;
    }
    int h = n[0] == 'h' && n[1] == '-', q = n[0] == 'q' && n[1] == '-', rr = n[0] == 'r' && n[1] == '-';
    if (!h && !q && !rr) continue;
    if (!slot_alive(dfd, n)) { unlinkat(dfd, n, 0); continue; }
    if (rr) continue;
    if (q) { if (strtoull(n + 2, NULL, 10) < ticket) s->ahead++; continue; }
    size_t nl0 = strlen(n);
    if (s->nh < 256 && !(nl0 > 2 && !strcmp(n + nl0 - 2, "-w"))) s->hp[s->nh++] = (pid_t)atoi(n + 2);
    char b[600] = {0};
    int fd = openat(dfd, n, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) continue;
    ssize_t r = read(fd, b, sizeof b - 1);
    close(fd);
    if (r <= 0) continue;
    b[r] = 0;
    char *end, *nl = strchr(b, '\n');
    if (!nl) continue;
    *nl = 0;
    long c = strtol(b, &end, 10);
    if (*end != ' ') continue;
    long v = strtol(end + 1, &end, 10);
    if (*end != ' ') continue;
    s->ctx += c;
    s->vram += v;
    if (!strcmp(end + 1, key)) s->owner = 1;
  }
  closedir(d);
}
static int slot_lock(int dfd) {
  int fd = openat(dfd, "lock", O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
  if (fd < 0 || flock(fd, LOCK_EX)) slot_fail("lock", "");
  return fd;
}
static int slot_file(int dfd, const char *name, const char *body) {
  int fd = openat(dfd, name, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
  if (fd < 0 || flock(fd, LOCK_EX | LOCK_NB)) slot_fail("create", "");
  size_t n = strlen(body);
  if (write(fd, body, n) != (ssize_t)n) slot_fail("create", "");
  return fd;
}
enum { SLOT_MAX_CTX = 1 << 20 };
static const long SLOT_MAX_MB = 1L << 40;
static char *slot_trim(char *a) {
  while (*a == ' ' || *a == '\t') ++a;
  char *z = a + strlen(a);
  while (z > a && (z[-1] == ' ' || z[-1] == '\t' || z[-1] == '\r')) *--z = 0;
  return a;
}
static int slot_config(int dfd, long *ctx, long *vram, long *maxc, long *limit, long *ttl) {
  int cf = openat(dfd, "config", O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
  if (cf < 0 && errno == ENOENT) return 0;
  struct stat cs;
  if (cf < 0 || fstat(cf, &cs) || !S_ISREG(cs.st_mode)) { if (cf >= 0) close(cf); return -1; }
  char b[8192];
  size_t n = 0;
  ssize_t r = 0;
  while (n < sizeof b && (r = read(cf, b + n, sizeof b - n)) > 0) n += (size_t)r;
  close(cf);
  if (r < 0 || n == sizeof b || memchr(b, 0, n)) return -1;
  b[n] = 0;
  for (char *l = b, *nx; l; l = nx) {
    nx = strchr(l, '\n');
    if (nx) *nx++ = 0;
    char *t = slot_trim(l);
    if (!*t || *t == '#') continue;
    char *eq = strchr(t, '='), *end;
    if (!eq) return -1;
    *eq = 0;
    char *k = slot_trim(t), *vs = slot_trim(eq + 1);
    errno = 0;
    long v = strtol(vs, &end, 10);
    if (!*vs || *end || errno) return -1;
    if (!strcmp(k, "ctx")) *ctx = v;
    else if (!strcmp(k, "vram_mb")) *vram = v;
    else if (!strcmp(k, "max_clients")) *maxc = v;
    else if (!strcmp(k, "wait_ms")) *limit = v;
    else if (!strcmp(k, "cap_ttl_s")) *ttl = v;
    else return -1;
  }
  return 0;
}
static int env_range(const char *name, long *out, long lo, long hi, const char *bad) {
  long v;
  int h = env_long(name, &v);
  if (h < 0 || (h && (v < lo || v > hi))) slot_fail(bad, "");
  if (h) *out = v;
  return h;
}
static char slot_token[320], slot_dirpath[4096];
static int slot_is_wrapper, slot_in_res;
static long slot_cctx = -1, slot_cvram = -1;
static uint64_t slot_parent, slot_ticket_keep, slot_t0;
static int slot_qf = -1;
static void slot_reserved(int dfd, const char *tok, long cctx, long cvram) {
  char x[512], b[600] = {0}, pre[256], rn[300], body[64];
  if ((strncmp(tok, "h-", 2) && strncmp(tok, "r-", 2)) || strchr(tok, '/') || strlen(tok) >= 200) slot_fail("bad_reservation", "");
  int lk = slot_lock(dfd);
  if (!slot_alive(dfd, tok)) slot_fail("reservation_gone", "");
  int fd = openat(dfd, tok, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
  ssize_t r = fd >= 0 ? read(fd, b, sizeof b - 1) : -1;
  if (fd >= 0) close(fd);
  char *end;
  long rc = r > 0 ? strtol(b, &end, 10) : -1, rv = r > 0 && *end == ' ' ? strtol(end + 1, &end, 10) : -1;
  if (rc < 0 || rv < 0) slot_fail("reservation_gone", "");
  snprintf(pre, sizeof pre, "r-%s-", tok + 2);
  size_t pl = strlen(pre);
  long uc = 0, uv = 0;
  int d2 = openat(dfd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  DIR *d = d2 >= 0 ? fdopendir(d2) : NULL;
  if (!d) { if (d2 >= 0) close(d2); slot_fail("dir_read", ""); }
  struct dirent *e;
  while ((e = readdir(d))) {
    if (strncmp(e->d_name, pre, pl)) continue;
    const char *rest = e->d_name + pl, *dash = strchr(rest, '-');
    if (!dash || strchr(dash + 1, '-')) continue;
    if (!slot_alive(dfd, e->d_name)) { unlinkat(dfd, e->d_name, 0); continue; }
    char c[64] = {0};
    int f = openat(dfd, e->d_name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (f < 0) continue;
    if (read(f, c, sizeof c - 1) > 0) { uc += strtol(c, &end, 10); if (*end == ' ') uv += strtol(end + 1, NULL, 10); }
    close(f);
  }
  closedir(d);
  if (uc + cctx > rc || uv + cvram > rv) {
    snprintf(x, sizeof x, ",\"reserved_ctx\":%ld,\"reserved_vram_mb\":%ld,\"used_ctx\":%ld,\"used_vram_mb\":%ld,\"ctx\":%ld,\"vram_mb\":%ld", rc, rv, uc, uv, cctx, cvram);
    slot_fail("reservation_exceeded", x);
  }
  slot_in_res = 1;
  slot_cctx = cctx;
  snprintf(rn, sizeof rn, "%s%d-%llu", pre, (int)getpid(), (unsigned long long)now_us());
  snprintf(body, sizeof body, "%ld %ld\n", cctx, cvram);
  slot_fd = slot_file(dfd, rn, body);
  snprintf(slot_token, sizeof slot_token, "%s", rn);
  close(lk);
  close(dfd);
}
static long slot_now_s(void) {
  struct timespec ts;
  clock_gettime(CLOCK_BOOTTIME, &ts);
  return (long)ts.tv_sec;
}
static long slot_cap(int dfd, long ttl, long *raw) {
  char b[64] = {0};
  *raw = -1;
  int fd = openat(dfd, "cap", O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
  if (fd < 0) return LONG_MAX;
  ssize_t r = read(fd, b, sizeof b - 1);
  close(fd);
  char *end;
  long c = r > 0 ? strtol(b, &end, 10) : -1, ts = r > 0 && *end == ' ' ? strtol(end + 1, &end, 10) : -1;
  if (c < 0 || ts < 0) return LONG_MAX;
  if (ttl <= 0) return LONG_MAX;
  long now = slot_now_s(), age = now > ts ? now - ts : 0, add = age / ttl;
  *raw = c;
  return c > LONG_MAX - add ? LONG_MAX : c + add;
}
typedef struct { long ctot, vtot, maxc, limit, ttl, cap, cfg; } SlotTot;
static int slot_totals(int dfd, const char *se, int machine, int soft, SlotTot *t) {
  t->ctot = 0, t->vtot = 0, t->limit = -1, t->maxc = 0, t->ttl = 900;
  if (!machine) {
    char *end;
    errno = 0;
    t->ctot = strtol(se, &end, 10);
    if (*end || errno || t->ctot <= 0 || t->ctot > SLOT_MAX_CTX) slot_fail("bad_slots", "");
  } else {
    t->ctot = 6, t->vtot = 6144;
    if (slot_config(dfd, &t->ctot, &t->vtot, &t->maxc, &t->limit, &t->ttl) ||
        t->ctot <= 0 || t->ctot > SLOT_MAX_CTX || t->vtot < 0 || t->vtot > SLOT_MAX_MB || t->maxc < 0 || t->limit < -1 || t->ttl < 0) {
      if (soft) return -1;
      slot_fail("bad_config", "");
    }
  }
  env_range("RIGVK_GPU_SLOT_CTX_TOTAL", &t->ctot, 1, SLOT_MAX_CTX, "bad_ctx_total");
  env_range("RIGVK_GPU_SLOT_VRAM_TOTAL_MB", &t->vtot, 0, SLOT_MAX_MB, "bad_vram_total");
  env_range("RIGVK_GPU_SLOT_WAIT_MS", &t->limit, -1, LONG_MAX, "bad_wait");
  env_range("RIGVK_GPU_MAX_CLIENTS", &t->maxc, 0, LONG_MAX, "bad_max_clients");
  env_range("RIGVK_GPU_SLOT_CAP_TTL_S", &t->ttl, 0, LONG_MAX, "bad_cap_ttl");
  long raw;
  t->cfg = t->ctot;
  t->cap = slot_cap(dfd, t->ttl, &raw);
  if (t->cap < t->ctot) t->ctot = t->cap;
  else t->cap = -1;
  return 0;
}
static void slot_fit(long cctx, long cvram, const SlotTot *t) {
  char x[256];
  if (cctx > t->cfg || (t->vtot && cvram > t->vtot)) {
    snprintf(x, sizeof x, ",\"ctx\":%ld,\"vram_mb\":%ld,\"ctx_total\":%ld,\"vram_total_mb\":%ld", cctx, cvram, t->cfg, t->vtot);
    slot_fail("too_big", x);
  }
  if (cctx > t->ctot) {
    snprintf(x, sizeof x, ",\"ctx\":%ld,\"ctx_total\":%ld,\"observed\":%ld", cctx, t->cfg, t->cap);
    slot_fail("capacity", x);
  }
}
static void slot_take(uint64_t parent, long cctx, long cvram) {
  const char *se = getenv("RIGVK_GPU_SLOTS"), *res = getenv("RIGVK_GPU_SLOT_RESERVATION");
  if (res && !*res) res = NULL;
  if ((!se || !*se) && !res) return;
  if (!se) se = "";
  long clients = -1;
  char x[512];
  int machine = !strcmp(se, "machine");
  if (!machine && !res) {
    char *end;
    errno = 0;
    long n = strtol(se, &end, 10);
    if (*end || errno || n <= 0 || n > SLOT_MAX_CTX) slot_fail("bad_slots", "");
  }
  char dir[4096];
  const char *sd = getenv("RIGVK_GPU_SLOT_DIR"), *rt = getenv("XDG_RUNTIME_DIR");
  if (sd && *sd) snprintf(dir, sizeof dir, "%s", sd);
  else if (rt && *rt) snprintf(dir, sizeof dir, "%s/rigvk-slots", rt);
  else slot_fail("no_dir", "");
  if (mkdir(dir, 0700) && errno != EEXIST) slot_fail("dir", "");
  int dfd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
  struct stat st;
  if (dfd < 0 || fstat(dfd, &st) || st.st_uid != getuid()) slot_fail("dir", "");
  snprintf(slot_dirpath, sizeof slot_dirpath, "%s", dir);
  if (res) {
    if (cctx < 0) { cctx = 1; env_range("RIGVK_GPU_SLOT_CTX", &cctx, 1, SLOT_MAX_CTX, "bad_ctx"); }
    if (cvram < 0) {
      uint64_t vb = *ctl(C_VRAM_SIZE);
      cvram = (long)(vb >> 20) + ((vb & ((1u << 20) - 1)) != 0);
      env_range("RIGVK_GPU_SLOT_VRAM_MB", &cvram, 0, SLOT_MAX_MB, "bad_vram");
    }
    slot_reserved(dfd, res, cctx, cvram);
    return;
  }
  SlotTot tt;
  slot_totals(dfd, se, machine, 0, &tt);
  if (cctx < 0) {
    cctx = 1;
    env_range("RIGVK_GPU_SLOT_CTX", &cctx, 1, SLOT_MAX_CTX, "bad_ctx");
  }
  if (cvram < 0) {
    uint64_t vb = *ctl(C_VRAM_SIZE);
    cvram = (long)(vb >> 20) + ((vb & ((1u << 20) - 1)) != 0);
    env_range("RIGVK_GPU_SLOT_VRAM_MB", &cvram, 0, SLOT_MAX_MB, "bad_vram");
  }
  slot_cctx = cctx, slot_cvram = cvram, slot_parent = parent;
  slot_fit(cctx, cvram, &tt);
  char key[512];
  const char *ek = getenv("RIGVK_GPU_SLOT_KEY");
  if (ek && *ek) snprintf(key, sizeof key, "%s", ek);
  else snprintf(key, sizeof key, "pid:%llu", (unsigned long long)parent);
  for (char *c = key; *c; ++c) if (*c == '\n') *c = ' ';
  int lk = slot_lock(dfd);
  uint64_t ticket = slot_ticket_keep;
  if (!ticket) {
    int tf = openat(dfd, "ticket", O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (tf < 0) slot_fail("ticket", "");
    if (pread(tf, &ticket, 8, 0) != 8) ticket = 0;
    ticket++;
    if (pwrite(tf, &ticket, 8, 0) != 8) slot_fail("ticket", "");
    close(tf);
    slot_ticket_keep = ticket;
  }
  char qn[64], hn[64], body[600];
  snprintf(qn, sizeof qn, "q-%020llu-%d", (unsigned long long)ticket, (int)getpid());
  int qf = slot_qf >= 0 ? slot_qf : slot_file(dfd, qn, "");
  slot_qf = -1;
  close(lk);
  if (!slot_t0) slot_t0 = now_us();
  uint64_t t0 = slot_t0, waited = 0, counted = 0, reread = now_us();
  int told = 0;
  const char *blocked = "queue";
  SlotScan sc;
  for (;;) {
    if (now_us() - reread >= 1000000) {
      reread = now_us();
      SlotTot nt;
      if (!slot_totals(dfd, se, machine, 1, &nt)) tt = nt;
      slot_fit(cctx, cvram, &tt);
    }
    lk = slot_lock(dfd);
    long rawc, capn = slot_cap(dfd, tt.ttl, &rawc);
    if (capn < tt.cfg) { tt.ctot = capn; tt.cap = capn; } else { tt.ctot = tt.cfg; tt.cap = -1; }
    slot_fit(cctx, cvram, &tt);
    slot_scan(dfd, key, ticket, &sc);
    int room_c = sc.ctx + cctx <= tt.ctot, room_v = !tt.vtot || sc.vram + cvram <= tt.vtot;
    int head = !sc.ahead || sc.owner;
    if (head && room_c && room_v && tt.maxc && !sc.owner && (clients < 0 || now_us() - counted >= 1000000)) { clients = gpu_clients(sc.hp, sc.nh); counted = now_us(); }
    int ok_clients = sc.owner || !tt.maxc || clients < tt.maxc;
    blocked = !head ? "queue" : !room_c ? "ctx" : !room_v ? "vram" : !ok_clients ? "clients" : "";
    if (!*blocked) {
      snprintf(hn, sizeof hn, "h-%d-%llu%s", (int)getpid(), (unsigned long long)now_us(), slot_is_wrapper ? "-w" : "");
      snprintf(body, sizeof body, "%ld %ld %s\n", cctx, cvram, key);
      slot_fd = slot_file(dfd, hn, body);
      snprintf(slot_token, sizeof slot_token, "%s", hn);
      unlinkat(dfd, qn, 0);
      close(qf);
      close(lk);
      break;
    }
    close(lk);
    waited = (now_us() - t0) / 1000;
    int l = snprintf(x, sizeof x, ",\"waited_ms\":%llu,\"pos\":%ld,\"blocked\":\"%s\",\"ctx\":%ld,\"vram_mb\":%ld,\"ctx_used\":%ld,\"ctx_total\":%ld,\"vram_used_mb\":%ld,\"vram_total_mb\":%ld",
                     (unsigned long long)waited, sc.ahead + 1, blocked, cctx, cvram, sc.ctx, tt.ctot, sc.vram, tt.vtot);
    if (tt.cap >= 0) l += snprintf(x + l, sizeof x - (size_t)l, ",\"observed\":%ld", tt.cap);
    if (tt.maxc) snprintf(x + l, sizeof x - (size_t)l, ",\"clients\":%ld,\"max_clients\":%ld", clients, tt.maxc);
    if (tt.limit >= 0 && waited >= (uint64_t)tt.limit) slot_fail("timeout", x);
    if (!told && waited >= 10000) { told = 1; fprintf(stderr, "{\"rigvk_slot_waiting\":true%s}\n", x); }
    struct timespec ts = {0, 50 * 1000000L};
    nanosleep(&ts, NULL);
  }
  close(dfd);
  if (trace_time && now_us() - t0 > 50000)
    fprintf(stderr, "{\"rigvk_time\":\"slot_wait\",\"name\":\"\",\"us\":%llu,\"ctx\":%ld,\"vram_mb\":%ld,\"joined\":%d,\"clients\":%ld,\"max_clients\":%ld}\n",
            (unsigned long long)(now_us() - t0), cctx, cvram, sc.owner, clients, tt.maxc);
}
static long slot_res_unused_live(int dfd, const char *tok) {
  char cur[340], pre[352], b[64];
  long unused = 0;
  snprintf(cur, sizeof cur, "%s", tok);
  for (int depth = 0; depth < 16; ++depth) {
    int fd = openat(dfd, cur, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) break;
    memset(b, 0, sizeof b);
    ssize_t r = read(fd, b, sizeof b - 1);
    close(fd);
    long rc = r > 0 ? strtol(b, NULL, 10) : 0, uc = 0;
    snprintf(pre, sizeof pre, "r-%s-", cur + 2);
    size_t pl = strlen(pre);
    int d2 = openat(dfd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    DIR *d = d2 >= 0 ? fdopendir(d2) : NULL;
    if (!d) { if (d2 >= 0) close(d2); break; }
    struct dirent *e;
    while ((e = readdir(d))) {
      if (strncmp(e->d_name, pre, pl)) continue;
      const char *rest = e->d_name + pl, *dash = strchr(rest, '-');
      if (!dash || strchr(dash + 1, '-') || !slot_alive(dfd, e->d_name)) continue;
      char c[64] = {0};
      int f = openat(dfd, e->d_name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
      if (f < 0) continue;
      if (read(f, c, sizeof c - 1) > 0) uc += strtol(c, NULL, 10);
      close(f);
    }
    closedir(d);
    if (rc > uc) unused += rc - uc;
    if (cur[0] == 'h') break;
    char *z = strrchr(cur + 2, '-');
    if (!z) break;
    *z = 0;
    z = strrchr(cur + 2, '-');
    if (!z) break;
    *z = 0;
    cur[0] = 'h';
    if (faccessat(dfd, cur, F_OK, AT_SYMLINK_NOFOLLOW)) cur[0] = 'r';
  }
  return unused;
}
static void slot_capacity(VkResult r) {
  (void)r;
  int dfd = open(slot_dirpath, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
  if (dfd < 0) slot_fail("dir", "");
  int lk = slot_lock(dfd);
  SlotScan sc;
  slot_scan(dfd, "\n", UINT64_MAX, &sc);
  long cap = sc.ctx - slot_cctx - (slot_in_res ? slot_res_unused_live(dfd, getenv("RIGVK_GPU_SLOT_RESERVATION") ? getenv("RIGVK_GPU_SLOT_RESERVATION") : "") : 0);
  if (cap < 0) cap = 0;
  const char *se = getenv("RIGVK_GPU_SLOTS");
  SlotTot tt = {0};
  if (!se || !*se) se = "machine";
  if (slot_totals(dfd, se, !strcmp(se, "machine"), 1, &tt)) tt.cfg = 0;
  char b[64], tmp[96];
  snprintf(b, sizeof b, "%ld %ld\n", cap, slot_now_s());
  snprintf(tmp, sizeof tmp, "cap.%d.tmp", (int)getpid());
  int written = 0, fd = cap > 0 && tt.ttl > 0 && cap < tt.cfg ? openat(dfd, tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600) : -1;
  if (fd >= 0) {
    ssize_t w = write(fd, b, strlen(b));
    close(fd);
    if (w == (ssize_t)strlen(b) && !renameat(dfd, tmp, dfd, "cap")) written = 1;
    else unlinkat(dfd, tmp, 0);
  }
  char x[256];
  snprintf(x, sizeof x, ",\"ctx_total\":%ld,\"observed\":%ld,\"held\":%ld", tt.cfg, cap, sc.ctx);
  if (slot_in_res || !written || cap < slot_cctx) { close(lk); slot_fail("capacity", x); }
  fprintf(stderr, "{\"rigvk_slot_requeued\":true,\"reason\":\"capacity\"%s}\n", x);
  char qn[64];
  snprintf(qn, sizeof qn, "q-%020llu-%d", (unsigned long long)slot_ticket_keep, (int)getpid());
  slot_qf = slot_file(dfd, qn, "");
  unlinkat(dfd, slot_token, 0);
  close(slot_fd);
  slot_fd = -1;
  slot_token[0] = 0;
  close(lk);
  close(dfd);
  slot_take(slot_parent, slot_cctx, slot_cvram);
}
static pid_t wrap_child;
static void wrap_forward(int sig) { if (wrap_child > 0) kill(-wrap_child, sig); }
static int slot_wrap(int argc, char **argv) {
  long cctx = 1, cvram = 0;
  int i = 2, sized = 0;
  for (; i < argc && strcmp(argv[i], "--"); ++i) {
    char *end = NULL;
    long *dst = !strcmp(argv[i], "--ctx") ? &cctx : !strcmp(argv[i], "--vram-mb") ? &cvram : NULL;
    sized = 1;
    if (!dst || i + 1 >= argc) { fprintf(stderr, "{\"err\":\"rigvk_slot\",\"reason\":\"usage\"}\n"); return 2; }
    errno = 0;
    *dst = strtol(argv[++i], &end, 10);
    if (!*argv[i] || *end || errno || *dst < 0 || *dst > (dst == &cctx ? SLOT_MAX_CTX : SLOT_MAX_MB)) { fprintf(stderr, "{\"err\":\"rigvk_slot\",\"reason\":\"usage\"}\n"); return 2; }
  }
  if (i + 1 >= argc) { fprintf(stderr, "{\"err\":\"rigvk_slot\",\"reason\":\"usage\"}\n"); return 2; }
  char **cmd = argv + i + 1;
  trace_time = getenv("RIGVK_TIME") != NULL;
  slot_is_wrapper = 1;
  int bare = 0;
  const char *wres = getenv("RIGVK_GPU_SLOT_RESERVATION");
  if (!getenv("RIGVK_GPU_SLOTS") && !(wres && *wres)) {
    setenv("RIGVK_GPU_SLOTS", "machine", 1);
    bare = !sized;
  }
  if (!bare) slot_take((uint64_t)getpid(), cctx, cvram);
  if (slot_token[0]) {
    setenv("RIGVK_GPU_SLOT_RESERVATION", slot_token, 1);
    setenv("RIGVK_GPU_SLOT_DIR", slot_dirpath, 1);
  }
  int pfd[2];
  if (pipe2(pfd, O_CLOEXEC)) slot_fail("pipe", "");
  pid_t me = getpid();
  sigset_t fw, old;
  sigemptyset(&fw);
  sigaddset(&fw, SIGTERM); sigaddset(&fw, SIGINT); sigaddset(&fw, SIGHUP);
  sigprocmask(SIG_BLOCK, &fw, &old);
  struct sigaction sa = {.sa_handler = wrap_forward}, prev;
  sigemptyset(&sa.sa_mask);
  const int fsig[3] = {SIGTERM, SIGINT, SIGHUP};
  int ign[3];
  for (int k = 0; k < 3; ++k) {
    sigaction(fsig[k], NULL, &prev);
    ign[k] = prev.sa_handler == SIG_IGN;
    if (!ign[k]) sigaction(fsig[k], &sa, NULL);
  }
  pid_t ch = fork();
  if (ch < 0) slot_fail("fork", "");
  if (ch) { setpgid(ch, ch); wrap_child = ch; sigprocmask(SIG_SETMASK, &old, NULL); }
  if (!ch) {
    close(pfd[0]);
    setpgid(0, 0);
    for (int k = 0; k < 3; ++k) signal(fsig[k], ign[k] ? SIG_IGN : SIG_DFL);
    sigprocmask(SIG_SETMASK, &old, NULL);
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    if (getppid() != me) _exit(127);
    if (slot_fd >= 0) close(slot_fd);
    execvp(cmd[0], cmd);
    int e = errno;
    if (write(pfd[1], &e, sizeof e) != (ssize_t)sizeof e) {}
    _exit(127);
  }
  close(pfd[1]);
  int e = 0;
  ssize_t r;
  while ((r = read(pfd[0], &e, sizeof e)) < 0 && errno == EINTR) {}
  close(pfd[0]);
  int st = 0;
  while (waitpid(wrap_child, &st, 0) < 0 && errno == EINTR) {}
  wrap_child = 0;
  if (r == (ssize_t)sizeof e) {
    fprintf(stderr, "{\"err\":\"rigvk_slot\",\"reason\":\"exec\",\"errno\":%d}\n", e);
    return 127;
  }
  return WIFEXITED(st) ? WEXITSTATUS(st) : WIFSIGNALED(st) ? 128 + WTERMSIG(st) : 1;
}

int main(int argc, char **argv) {
  if (argc > 1 && !strcmp(argv[1], "--slot")) return slot_wrap(argc, argv);
  if (!freopen("/dev/null", "w", stdout)) { fprintf(stderr, "{\"err\":\"rigvk_stdout\"}\n"); return 1; }
  struct stat sb;
  if (fstat(3, &sb) || sb.st_size < 8192) { fprintf(stderr, "{\"err\":\"rigvk_no_shm\"}\n"); return 1; }
  shm_size = (uint64_t)sb.st_size;
  shm = mmap(0, shm_size, PROT_READ | PROT_WRITE, MAP_SHARED, 3, 0);
  if (shm == MAP_FAILED) { fprintf(stderr, "{\"err\":\"rigvk_mmap\"}\n"); return 1; }
  uint64_t parent = *ctl(C_PARENT);
  if (!parent) parent = getppid();  /* Legacy clients have no parent slot. */
  if (prctl(PR_SET_PDEATHSIG, SIGKILL) || (uint64_t)getppid() != parent || (!*ctl(C_PARENT) && parent == 1)) return 1;
  heap_off = *ctl(C_HEAP_OFF);
  if ((heap_off != LIST_OFF && heap_off != LIST_OFF + 512*STEP_SIZE && heap_off != LIST_OFF + MAX_STEPS*STEP_SIZE) || heap_off >= shm_size || heap_off % 4096) { fprintf(stderr, "{\"err\":\"rigvk_bad_heap_off\"}\n"); return 1; }
  heap_size = shm_size - heap_off;
  import_env(parent);
  crash_guard();
  compile_guard();
  trace_time = getenv("RIGVK_TIME") != NULL;
  slot_take(parent, -1, -1);
  uint64_t t_init = now_us();
  init_vulkan();
  cache_open();
  trace("init", "", t_init);
  cloexec_all();
  __atomic_store_n(ctl(C_READY), 1, __ATOMIC_RELEASE);
  wake(C_READY);
  uint32_t seen = 0;
  for (;;) {
    uint32_t r = (uint32_t)__atomic_load_n(ctl(C_REQ), __ATOMIC_ACQUIRE);
    if (r == seen) { wait_change(C_REQ, seen); continue; }
    seen = active_seq = r;
    uint64_t c = *ctl(C_CMD);
    pending_point = (c == CMD_SUBMIT || c == CMD_CHAIN) && drm_fd >= 0 ? *ctl(C_SIGNAL) : 0;
    if (c != CMD_CHAIN && c != CMD_CHAIN_POLL && c != CMD_CHAIN_WAIT && c != CMD_CHAIN_STEPS) chain_drain();
    if (c == CMD_QUIT) { cache_save(); *ctl(C_DONE) = r; wake(C_DONE); break; }
    if (c == CMD_DISPATCH) {
      Step step = {.kind = 1, .a = *ctl(C_GX), .b = *ctl(C_GY), .c = *ctl(C_GZ)};
      memcpy(step.name, shm+C_NAME, sizeof step.name);
      memcpy(step.pc, shm+C_PC, PC_BYTES);
      step.smask = *ctl(C_SPEC);
      memcpy(step.sval, shm+C_SPEC+8, sizeof step.sval);
      *ctl(C_STATUS) = submit(&step, 1);
    } else if (c == CMD_PREPARE) {
      if (mod_refuse()) *ctl(C_STATUS) = invalid();
      else if (shm[C_NAME]) { get_pipeline((char *)shm+C_NAME, module_hash(), *ctl(C_SPEC), (const uint32_t *)(shm+C_SPEC+8), 1); *ctl(C_STATUS) = 0; }
      else *ctl(C_STATUS) = prepare_all();
    } else if (c == CMD_TEX_CREATE || c == CMD_TEX_DESTROY || c == CMD_TEX_EXPORT) *ctl(C_STATUS) = texture_request(c == CMD_TEX_EXPORT ? 2 : c == CMD_TEX_CREATE);
    else if (c == CMD_TEX_INFO) *ctl(C_STATUS) = texture_info();
    else if (c == CMD_SUBMIT && heap_off > LIST_OFF && *ctl(C_COUNT) <= (heap_off-LIST_OFF)/STEP_SIZE) {
      uint64_t t0 = now_us();
      *ctl(C_STATUS) = submit((Step *)(shm+LIST_OFF), *ctl(C_COUNT));
      trace("submit", "", t0);
    }
    else if (c == CMD_CHAIN && heap_off > LIST_OFF && *ctl(C_COUNT) <= (heap_off-LIST_OFF)/STEP_SIZE) {
      uint64_t t0 = now_us();
      *ctl(C_STATUS) = (uint64_t)chain_submit((Step *)(shm+LIST_OFF), *ctl(C_COUNT));
      trace("chain", "", t0);
    }
    else if (c == CMD_CHAIN_POLL) *ctl(C_STATUS) = (uint64_t)chain_poll(*ctl(C_GX));
    else if (c == CMD_CHAIN_WAIT) *ctl(C_STATUS) = (uint64_t)chain_wait(*ctl(C_GX));
    else if (c == CMD_CHAIN_STEPS) *ctl(C_STATUS) = (uint64_t)chain_steps(*ctl(C_GX), *ctl(C_GY));
    else if (c == CMD_TIMELINE) *ctl(C_STATUS) = timeline_request();
    else if (c == CMD_VIDEO_CAPS) *ctl(C_STATUS) = (uint64_t)(int64_t)video_caps_request();
    else if (c == CMD_VIDEO_SESSION) *ctl(C_STATUS) = (uint64_t)(int64_t)video_session_request();
    else if (c == CMD_ONE) {
      Step one;
      memcpy(&one, shm + C_ONE, sizeof one);
      *ctl(C_STATUS) = submit(&one, 1);
      *ctl(C_ONE + offsetof(Step, ns)) = one.ns;
    }
    else *ctl(C_STATUS) = invalid();
    if (tl_settle() && (!*ctl(C_STATUS) || (c == CMD_CHAIN && (int64_t)*ctl(C_STATUS) > 0))) *ctl(C_STATUS) = (uint64_t)-1;
    cache_save();
    cloexec_all();
    __atomic_store_n(ctl(C_DONE), (uint64_t)r, __ATOMIC_RELEASE);
    wake(C_DONE);
  }
  for (int i = 0; i < VS_MAX; ++i) if (vs[i].live) vsession_free(&vs[i]);
  for (int i = 0; i < SEG_MAX; ++i) if (segsem[i]) vkDestroySemaphore(dev, segsem[i], NULL);
  if (vpool && vpool != cpool) vkDestroyCommandPool(dev, vpool, NULL);
  vkDestroyCommandPool(dev, cpool, NULL);
  vkDestroyFence(dev, fence, NULL);
  vkDestroyQueryPool(dev, queries, NULL);
  for (int k = 0; k < NCHAIN; ++k) {
    if (cslot[k].fence) vkDestroyFence(dev, cslot[k].fence, NULL);
    if (cslot[k].q) vkDestroyQueryPool(dev, cslot[k].q, NULL);
  }
  for (size_t i = 0; i < npipes; ++i) {
    vkDestroyPipeline(dev, pipes[i].pipe, NULL);
    vkDestroyShaderModule(dev, pipes[i].sm, NULL);
  }
  free(pipes);
  if (pcache) vkDestroyPipelineCache(dev, pcache, NULL);
  if (tl_sem) vkDestroySemaphore(dev, tl_sem, NULL);
  if (drm_fd >= 0) close(drm_fd);
  vkDestroyPipelineLayout(dev, layout, NULL);
  vkDestroyDescriptorPool(dev, descriptor_pool, NULL);
  vkDestroyDescriptorSetLayout(dev, set_layout, NULL);
  for (int i = 0; i < TEX_COUNT; ++i) if (textures[i].image) free_texture(&textures[i]);
  for (int i = 0; i < 2; ++i) free_texture(&dummy[i]);
  for (int i = 0; i < 4; ++i) vkDestroySampler(dev,samplers[i],NULL);
  if (gcmap) vkUnmapMemory(dev, gcmem);
  vkDestroyBuffer(dev, gcbuf, NULL);
  vkFreeMemory(dev, gcmem, NULL);
  if (devmap) vkUnmapMemory(dev, mem);
  vkDestroyBuffer(dev, buf, NULL);
  vkDestroyBuffer(dev, vbuf, NULL);
  vkFreeMemory(dev, mem, NULL);
  vkFreeMemory(dev, vmem, NULL);
  vkDestroyDevice(dev, NULL);
  vkDestroyInstance(inst, NULL);
  munmap(shm, shm_size);
  return 0;
}
