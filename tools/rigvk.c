#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/futex.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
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
  uint64_t ns, reserved[11];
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

typedef struct { uint64_t hash; char name[256]; VkShaderModule sm; VkPipeline pipe; } Pipe;
static Pipe *pipes;
static size_t capacity;
static size_t npipes;

static VkBuffer gcbuf;
static VkDeviceMemory gcmem;
static uint8_t *gcmap;
static uint64_t gc_addr;
static int gc_ok;
static int trace_time;
static uint64_t now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000 + (uint64_t)t.tv_nsec / 1000; }
static void trace(const char *what, const char *name, uint64_t t0) { if (trace_time) fprintf(stderr, "{\"rigvk_time\":\"%s\",\"name\":\"%s\",\"us\":%llu}\n", what, name, (unsigned long long)(now_us() - t0)); }
static volatile uint64_t *ctl(uint32_t off) { return (volatile uint64_t *)(shm + off); }

static void import_env(uint64_t parent) {
  char path[64];
  snprintf(path, sizeof path, "/proc/%llu/environ", (unsigned long long)parent);
  FILE *f = fopen(path, "rb");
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
typedef struct { uint64_t t0, delay, limit, waited; int slept, mem; } VWait;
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
static int vram_retry(VWait *v, VkResult r, VkResult also, uint32_t mt, VkDeviceSize asked) {
  v->mem = 0;
  if (r != VK_ERROR_OUT_OF_DEVICE_MEMORY && r != also) return 0;
  VkDeviceSize nums[3] = {0, 0, 0};
  fits_budget_n(mt, asked, nums);
  if (r == VK_ERROR_OUT_OF_DEVICE_MEMORY) v->mem = 1;
  else v->mem = memory_budget && (nums[1] >= nums[0] || nums[0] - nums[1] < ((VkDeviceSize)256 << 20));
  if (!v->mem || asked > nums[2]) return 0;
  return vw_again(v);
}
#define VKMW(v, call, mt, asked, also) do { VkResult r_; \
  while (vram_retry(&(v), r_ = (call), (also), (mt), (asked))) {} \
  if (r_ != VK_SUCCESS && (v).mem) oom_numbers(vk_extra, sizeof vk_extra, (mt), (asked), (v).waited); \
  if (r_ != VK_SUCCESS) { vkfail(#call, r_); } \
  vw_done(&(v), #call); } while (0)
#define VKM(call, mt, asked, also) do { VWait vv_, *vp_ = open_wait; if (!vp_) { vw_init(&vv_); vp_ = &vv_; } VKMW(*vp_, call, mt, asked, also); } while (0)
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
  for (int i = 0; i < 2; ++i) VKM((free_texture(&dummy[i]), make_texture(&dummy[i], i, 1, 1, 1, 0x103)), oom_mt, oom_ask, VK_ERROR_OUT_OF_DEVICE_MEMORY);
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
      if (!vram_retry(&v, r, r, oom_mt, oom_ask)) break;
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
  if (qf == UINT32_MAX) vkfail("no_compute_queue", VK_ERROR_INITIALIZATION_FAILED);

  int host_import = has_ext(VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME) && !*ctl(C_FORCE_COPY);
  float prio = 1.0f;
  VkDeviceQueueCreateInfo qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = qf, .queueCount = 1, .pQueuePriorities = &prio};
  VkPhysicalDeviceVulkan12Features f12 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, .bufferDeviceAddress = VK_TRUE};
  VkPhysicalDeviceFeatures2 f2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f12};
  f2.features.shaderInt64 = VK_TRUE;
  f2.features.shaderFloat64 = VK_TRUE;
  VkPhysicalDeviceShaderAtomicFloatFeaturesEXT atomic = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_FLOAT_FEATURES_EXT};
  int atomic_ext = has_ext(VK_EXT_SHADER_ATOMIC_FLOAT_EXTENSION_NAME);
  VkPhysicalDeviceFeatures2 supported = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = atomic_ext ? &atomic : NULL};
  vkGetPhysicalDeviceFeatures2(pd, &supported);
  VkPhysicalDeviceLimits *lim = &props.limits;
  int texture_support = supported.features.shaderStorageImageReadWithoutFormat && supported.features.shaderStorageImageWriteWithoutFormat &&
    supported.features.shaderSampledImageArrayDynamicIndexing && supported.features.shaderStorageImageArrayDynamicIndexing &&
    lim->maxPerStageDescriptorSamplers >= TEX_COUNT && lim->maxDescriptorSetSamplers >= TEX_COUNT &&
    lim->maxPerStageDescriptorSampledImages >= TEX_COUNT && lim->maxDescriptorSetSampledImages >= TEX_COUNT &&
    lim->maxPerStageDescriptorStorageImages >= TEX_COUNT && lim->maxDescriptorSetStorageImages >= TEX_COUNT && lim->maxPerStageResources >= 2*TEX_COUNT;
  f2.features.shaderStorageImageReadWithoutFormat = f2.features.shaderStorageImageWriteWithoutFormat = texture_support;
  f2.features.shaderSampledImageArrayDynamicIndexing = f2.features.shaderStorageImageArrayDynamicIndexing = texture_support;
  const char *exts[12];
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
  VkDeviceCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &f2, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci,
                            .enabledExtensionCount = next, .ppEnabledExtensionNames = exts};
  VKM(vkCreateDevice(pd, &dci, 0, &dev), UINT32_MAX, 0, VK_ERROR_INITIALIZATION_FAILED);
  vkGetDeviceQueue(dev, qf, 0, &queue);
  qfam = qf;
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
                            .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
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
    VKM(vkAllocateMemory(dev, &mai, 0, &mem), mt, req.size, VK_ERROR_OUT_OF_DEVICE_MEMORY);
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
    VKMW(*open_wait, vkAllocateMemory(dev, &ai, NULL, &vmem), mt, req.size, VK_ERROR_OUT_OF_DEVICE_MEMORY);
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
    VkBufferCreateInfo gci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 64 + (GC_MAX + 1) * GC_REC,
                              .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT};
    VK(vkCreateBuffer(dev, &gci, NULL, &gcbuf));
    VkMemoryRequirements greq;
    vkGetBufferMemoryRequirements(dev, gcbuf, &greq);
    uint32_t gmt = find_mem(greq.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (gmt != UINT32_MAX) {
      VkMemoryAllocateInfo gai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &flags, .allocationSize = greq.size, .memoryTypeIndex = gmt};
      VKM(vkAllocateMemory(dev, &gai, NULL, &gcmem), gmt, greq.size, VK_ERROR_OUT_OF_DEVICE_MEMORY);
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
  VkFenceCreateInfo fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  VK(vkCreateFence(dev, &fci, 0, &fence));
  open_wait = NULL;
}

static uint64_t module_hash(void) {
  uint64_t off = *ctl(C_SPV_OFF), nbytes;
  if (off != 4096) vkfail("module_offset", VK_ERROR_INITIALIZATION_FAILED);
  memcpy(&nbytes, shm + off, 8);
  if (!nbytes || nbytes % 4 || nbytes > 1048576-8) vkfail("module_size", VK_ERROR_INITIALIZATION_FAILED);
  uint64_t h = 1469598103934665603ull;
  for (uint64_t i = 0; i < nbytes; i++) h = (h ^ shm[off + 8 + i]) * 1099511628211ull;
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
  FILE *f = fopen("/proc/self/exe", "rb");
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
  uint64_t cfg[4] = {exe_hash(), *ctl(C_TEXTURES), *ctl(C_ATOMIC_ADD), (uint64_t)export_support};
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

static Pipe *new_pipe(const char *name, uint64_t h) {
  if (npipes == capacity) {
    capacity = capacity ? 2 * capacity : 64;
    pipes = reallocarray(pipes, capacity, sizeof *pipes);
    if (!pipes) vkfail("pipeline_cache", VK_ERROR_OUT_OF_HOST_MEMORY);
  }
  Pipe *P = &pipes[npipes++];
  *P = (Pipe){.hash = h};
  snprintf(P->name, sizeof P->name, "%s", name);
  return P;
}

static void build_pipe(Pipe *P) {
  uint64_t t0 = now_us(), off = *ctl(C_SPV_OFF), nbytes = *ctl(off);
  VkShaderModuleCreateInfo smci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = nbytes, .pCode = (const uint32_t *)(shm + off + 8)};
  VK(vkCreateShaderModule(dev, &smci, 0, &P->sm));
  VkComputePipelineCreateInfo cpi = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = layout,
                                     .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                                               .module = P->sm, .pName = P->name}};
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

static Pipe *find_pipe(const char *name, uint64_t h) {
  for (size_t i = 0; i < npipes; i++) if (pipes[i].hash == h && !strcmp(pipes[i].name, name)) return &pipes[i];
  return NULL;
}

static VkPipeline get_pipeline(const char *name, uint64_t h) {
  Pipe *P = find_pipe(name, h);
  if (P) return P->pipe;
  P = new_pipe(name, h);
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
  uint64_t h = module_hash(), off = *ctl(C_SPV_OFF), nwords = *ctl(off) / 4;
  const uint32_t *w = (const uint32_t *)(shm + off + 8);
  size_t first = npipes;
  for (int pass = 0; pass < 2; ++pass)
    for (uint64_t i = 5; i < nwords;) {
      uint32_t wc = w[i] >> 16, op = w[i] & 0xffff;
      if (!wc || i + wc > nwords) return invalid();
      if (op == 15 && wc > 3) {
        const char *name = (const char *)&w[i + 3];
        size_t len = strnlen(name, (wc - 3) * 4);
        if (len == (wc - 3) * 4 || len >= sizeof pipes->name) return invalid();
        if (pass && w[i + 1] == 5 && !find_pipe(name, h)) new_pipe(name, h);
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

static const char *gc_find(uint32_t id, uint32_t *kind, uint32_t *k, char *ta, char *tb, const char **fn, uint32_t *fnlen) {
  uint64_t off = *ctl(C_SPV_OFF), nwords = *ctl(off) / 4;
  const uint32_t *w = (const uint32_t *)(shm + off + 8);
  for (uint64_t i = 5; i < nwords;) {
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
  uint64_t off = *ctl(C_SPV_OFF), nbytes = *ctl(off), nwords = nbytes / 4;
  if (off != 4096 || nbytes > 1048576-8) return 0;
  const uint32_t *w = (const uint32_t *)(shm + off + 8);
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

static int submit(Step *steps, uint64_t count) {
  *ctl(C_GC_COUNT) = 0;
  if (count > MAX_STEPS) return invalid();
  uint64_t skip = *ctl(C_EXPORT_SKIP);
  VK(vkResetCommandBuffer(cmd, 0));
  VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
  VK(vkBeginCommandBuffer(cmd, &bi));
  if (queries) {
    vkCmdResetQueryPool(cmd, queries, 0, count+1);
    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, queries, 0);
  }
  if (descriptors) {
    for (int i = 0; i < 2; ++i) start_texture(&dummy[i]);
    for (int i = 0; i < TEX_COUNT; ++i) start_texture(&textures[i]);
    foreign_barriers(1, skip);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &descriptors, 0, NULL);
  }
  if (gc_ok) vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, PC_RING, 8, &gc_addr);
  uint64_t hash = 0;
  VkPipeline bound = VK_NULL_HANDLE;
  const VkPipelineStageFlags list_stages = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
  const VkMemoryBarrier first = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                                 .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
  const VkMemoryBarrier between = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
                                   .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT};
  for (uint64_t i = 0; i < count; ++i) {
    Step *s = &steps[i];
    if (!i) vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &first, 0, NULL, 0, NULL);
    else vkCmdPipelineBarrier(cmd, list_stages, list_stages, 0, 1, &between, 0, NULL, 0, NULL);
    if (s->kind == 1) {
      const uint32_t *max = props.limits.maxComputeWorkGroupCount;
      if (!memchr(s->name, 0, sizeof s->name) || s->a > max[0] || s->b > max[1] || s->c > max[2]) return invalid();
      if (!hash) { hash = module_hash(); if (gc_refuse()) return invalid(); }
      VkPipeline p = get_pipeline(s->name, hash);
      if (p != bound) { vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p); bound = p; }
      vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, PC_BYTES, s->pc);
      vkCmdDispatch(cmd, s->a, s->b, s->c);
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

int main(void) {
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
  uint64_t t_init = now_us();
  init_vulkan();
  cache_open();
  trace("init", "", t_init);
  __atomic_store_n(ctl(C_READY), 1, __ATOMIC_RELEASE);
  wake(C_READY);
  uint32_t seen = 0;
  for (;;) {
    uint32_t r = (uint32_t)__atomic_load_n(ctl(C_REQ), __ATOMIC_ACQUIRE);
    if (r == seen) { wait_change(C_REQ, seen); continue; }
    seen = active_seq = r;
    uint64_t c = *ctl(C_CMD);
    pending_point = c == CMD_SUBMIT && drm_fd >= 0 ? *ctl(C_SIGNAL) : 0;
    if (c == CMD_QUIT) { cache_save(); *ctl(C_DONE) = r; wake(C_DONE); break; }
    if (c == CMD_DISPATCH) {
      Step step = {.kind = 1, .a = *ctl(C_GX), .b = *ctl(C_GY), .c = *ctl(C_GZ)};
      memcpy(step.name, shm+C_NAME, sizeof step.name);
      memcpy(step.pc, shm+C_PC, PC_BYTES);
      *ctl(C_STATUS) = submit(&step, 1);
    } else if (c == CMD_PREPARE) {
      if (gc_refuse()) *ctl(C_STATUS) = invalid();
      else if (shm[C_NAME]) { get_pipeline((char *)shm+C_NAME, module_hash()); *ctl(C_STATUS) = 0; }
      else *ctl(C_STATUS) = prepare_all();
    } else if (c == CMD_TEX_CREATE || c == CMD_TEX_DESTROY || c == CMD_TEX_EXPORT) *ctl(C_STATUS) = texture_request(c == CMD_TEX_EXPORT ? 2 : c == CMD_TEX_CREATE);
    else if (c == CMD_TEX_INFO) *ctl(C_STATUS) = texture_info();
    else if (c == CMD_SUBMIT && heap_off > LIST_OFF && *ctl(C_COUNT) <= (heap_off-LIST_OFF)/STEP_SIZE) {
      uint64_t t0 = now_us();
      *ctl(C_STATUS) = submit((Step *)(shm+LIST_OFF), *ctl(C_COUNT));
      trace("submit", "", t0);
    }
    else if (c == CMD_TIMELINE) *ctl(C_STATUS) = timeline_request();
    else *ctl(C_STATUS) = invalid();
    if (tl_settle() && !*ctl(C_STATUS)) *ctl(C_STATUS) = (uint64_t)-1;
    cache_save();
    __atomic_store_n(ctl(C_DONE), (uint64_t)r, __ATOMIC_RELEASE);
    wake(C_DONE);
  }
  vkDestroyCommandPool(dev, cpool, NULL);
  vkDestroyFence(dev, fence, NULL);
  vkDestroyQueryPool(dev, queries, NULL);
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
