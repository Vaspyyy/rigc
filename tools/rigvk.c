#define _GNU_SOURCE
#include <linux/futex.h>
#include <stdint.h>
#include <signal.h>
#include <sys/prctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <vulkan/vulkan.h>

enum {
  C_REQ = 0, C_DONE = 8, C_CMD = 16, C_STATUS = 24, C_SPV_OFF = 32, C_GX = 40, C_GY = 48, C_GZ = 56,
  C_DEV_BASE = 64, C_HEAP_OFF = 72, C_READY = 80, C_MODE = 88, C_FORCE_COPY = 96, C_PC = 128, C_NAME = 256, PC_BYTES = 128
};
enum { CMD_DISPATCH = 1, CMD_QUIT = 2, CMD_SUBMIT, CMD_PREPARE };

enum { C_VRAM_SIZE = 104, C_VRAM = 112, C_COUNT = 120, C_PARENT = 536, C_NS = 544, C_FAULT = 552,
       LIST_OFF = 1052672, STEP_SIZE = 512, MAX_STEPS = 512 };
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

static volatile uint64_t *ctl(uint32_t off) { return (volatile uint64_t *)(shm + off); }
static void wake(uint32_t off) { syscall(SYS_futex, shm + off, FUTEX_WAKE, 0x7fffffff, 0, 0, 0); }
static void wait_change(uint32_t off, uint32_t seen) { syscall(SYS_futex, shm + off, FUTEX_WAIT, seen, 0, 0, 0); }

static void vkfail(const char *call, VkResult r) {
  fprintf(stderr, "{\"err\":\"vk\",\"call\":\"%s\",\"result\":%d}\n", call, (int)r);
  int status = r == VK_ERROR_DEVICE_LOST ? -4 :
               (r == VK_ERROR_OUT_OF_DEVICE_MEMORY || r == VK_ERROR_OUT_OF_HOST_MEMORY) ? -3 : -1;
  *ctl(C_STATUS) = status;
  __atomic_store_n(ctl(C_FAULT), status, __ATOMIC_RELEASE);
  if (active_seq) {
    __atomic_store_n(ctl(C_DONE), active_seq, __ATOMIC_RELEASE);
    wake(C_DONE);
  }
  __atomic_store_n(ctl(C_READY), (uint64_t)-1, __ATOMIC_RELEASE);
  wake(C_READY);
  exit(1);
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

static void init_vulkan(void) {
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
  const char *exts[] = {VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME};
  VkDeviceCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &f2, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci,
                            .enabledExtensionCount = host_import ? 1u : 0u, .ppEnabledExtensionNames = exts};
  VK(vkCreateDevice(pd, &dci, 0, &dev));
  vkGetDeviceQueue(dev, qf, 0, &queue);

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
    VK(vkAllocateMemory(dev, &mai, 0, &mem));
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
    if (has_ext(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME)) {
      VkPhysicalDeviceMemoryBudgetPropertiesEXT budget = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
      VkPhysicalDeviceMemoryProperties2 mp2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, .pNext = &budget};
      vkGetPhysicalDeviceMemoryProperties2(pd, &mp2);
      uint32_t h = mp.memoryTypes[mt].heapIndex;
      if (budget.heapUsage[h] >= budget.heapBudget[h] || req.size > budget.heapBudget[h] - budget.heapUsage[h])
        vkfail("vram_budget", VK_ERROR_OUT_OF_DEVICE_MEMORY);
    }
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &flags, .allocationSize = req.size, .memoryTypeIndex = mt};
    VK(vkAllocateMemory(dev, &ai, NULL, &vmem));
    VK(vkBindBufferMemory(dev, vbuf, vmem, 0));
    bai.buffer = vbuf;
    *ctl(C_VRAM) = vkGetBufferDeviceAddress(dev, &bai);
  }
  if (timestamp_bits) {
    VkQueryPoolCreateInfo qi = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = MAX_STEPS+1};
    VK(vkCreateQueryPool(dev, &qi, NULL, &queries));
  }
  VkPushConstantRange pcr = {.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT, .offset = 0, .size = PC_BYTES};
  VkPipelineLayoutCreateInfo plci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr};
  VK(vkCreatePipelineLayout(dev, &plci, 0, &layout));
  VkCommandPoolCreateInfo cpci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = qf};
  VK(vkCreateCommandPool(dev, &cpci, 0, &cpool));
  VkCommandBufferAllocateInfo cbai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = cpool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
  VK(vkAllocateCommandBuffers(dev, &cbai, &cmd));
  VkFenceCreateInfo fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  VK(vkCreateFence(dev, &fci, 0, &fence));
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

static VkPipeline get_pipeline(const char *name, uint64_t h) {
  uint64_t off = *ctl(C_SPV_OFF), nbytes = *ctl(off);
  for (size_t i = 0; i < npipes; i++) if (pipes[i].hash == h && !strcmp(pipes[i].name, name)) return pipes[i].pipe;
  if (npipes == capacity) {
    capacity = capacity ? 2 * capacity : 64;
    pipes = reallocarray(pipes, capacity, sizeof *pipes);
    if (!pipes) vkfail("pipeline_cache", VK_ERROR_OUT_OF_HOST_MEMORY);
  }
  Pipe *P = &pipes[npipes++];
  P->hash = h;
  snprintf(P->name, sizeof P->name, "%s", name);
  uint32_t *code = malloc(nbytes);
  if (!code) vkfail("module_copy", VK_ERROR_OUT_OF_HOST_MEMORY);
  memcpy(code, shm + off + 8, nbytes);
  VkShaderModuleCreateInfo smci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = nbytes, .pCode = code};
  VK(vkCreateShaderModule(dev, &smci, 0, &P->sm));
  free(code);
  VkComputePipelineCreateInfo cpi = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = layout,
                                     .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                                               .module = P->sm, .pName = P->name}};
  VK(vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpi, 0, &P->pipe));
  return P->pipe;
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

static int submit(Step *steps, uint64_t count) {
  if (count > MAX_STEPS) return invalid();
  VK(vkResetCommandBuffer(cmd, 0));
  VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
  VK(vkBeginCommandBuffer(cmd, &bi));
  if (queries) {
    vkCmdResetQueryPool(cmd, queries, 0, count+1);
    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, queries, 0);
  }
  uint64_t hash = 0;
  for (uint64_t i = 0; i < count; ++i) {
    Step *s = &steps[i];
    VkMemoryBarrier mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                          .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
    if (s->kind == 1) {
      const uint32_t *max = props.limits.maxComputeWorkGroupCount;
      if (!memchr(s->name, 0, sizeof s->name) || s->a > max[0] || s->b > max[1] || s->c > max[2]) return invalid();
      if (!hash) hash = module_hash();
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, get_pipeline(s->name, hash));
      vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, PC_BYTES, s->pc);
      vkCmdDispatch(cmd, s->a, s->b, s->c);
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
  if (copy_mode) memcpy(devmap, shm + heap_off, heap_size);
  VK(vkEndCommandBuffer(cmd));
  VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd};
  VK(vkResetFences(dev, 1, &fence));
  VK(vkQueueSubmit(queue, 1, &si, fence));
  VK(vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX));
  if (queries) {
    uint64_t ticks[MAX_STEPS+1], mask = UINT64_MAX >> (64-timestamp_bits);
    VK(vkGetQueryPoolResults(dev, queries, 0, count+1, (count+1)*8, ticks, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
    double period = props.limits.timestampPeriod;
    *ctl(C_NS) = ((ticks[count]-ticks[0]) & mask)*period;
    for (uint64_t i = 0; i < count; ++i) steps[i].ns = ((ticks[i+1]-ticks[i]) & mask)*period;
  }
  if (copy_mode) memcpy(shm + heap_off, devmap, heap_size);
  return 0;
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
  if ((heap_off != LIST_OFF && heap_off != LIST_OFF + MAX_STEPS*STEP_SIZE) || heap_off >= shm_size || heap_off % 4096) { fprintf(stderr, "{\"err\":\"rigvk_bad_heap_off\"}\n"); return 1; }
  heap_size = shm_size - heap_off;
  init_vulkan();
  __atomic_store_n(ctl(C_READY), 1, __ATOMIC_RELEASE);
  wake(C_READY);
  uint32_t seen = 0;
  for (;;) {
    uint32_t r = (uint32_t)__atomic_load_n(ctl(C_REQ), __ATOMIC_ACQUIRE);
    if (r == seen) { wait_change(C_REQ, seen); continue; }
    seen = active_seq = r;
    uint64_t c = *ctl(C_CMD);
    if (c == CMD_QUIT) { *ctl(C_DONE) = r; wake(C_DONE); break; }
    if (c == CMD_DISPATCH) {
      Step step = {.kind = 1, .a = *ctl(C_GX), .b = *ctl(C_GY), .c = *ctl(C_GZ)};
      memcpy(step.name, shm+C_NAME, sizeof step.name);
      memcpy(step.pc, shm+C_PC, PC_BYTES);
      *ctl(C_STATUS) = submit(&step, 1);
    } else if (c == CMD_PREPARE) {
      get_pipeline((char *)shm+C_NAME, module_hash());
      *ctl(C_STATUS) = 0;
    } else if (c == CMD_SUBMIT && heap_off > LIST_OFF) *ctl(C_STATUS) = submit((Step *)(shm+LIST_OFF), *ctl(C_COUNT));
    else *ctl(C_STATUS) = invalid();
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
  vkDestroyPipelineLayout(dev, layout, NULL);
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
