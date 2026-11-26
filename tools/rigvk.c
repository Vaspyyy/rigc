#define _GNU_SOURCE
#include <linux/futex.h>
#include <stdint.h>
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
enum { CMD_DISPATCH = 1, CMD_QUIT = 2 };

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
static Pipe pipes[64];
static int npipes;

static volatile uint64_t *ctl(uint32_t off) { return (volatile uint64_t *)(shm + off); }
static void wake(uint32_t off) { syscall(SYS_futex, shm + off, FUTEX_WAKE, 0x7fffffff, 0, 0, 0); }
static void wait_change(uint32_t off, uint32_t seen) { syscall(SYS_futex, shm + off, FUTEX_WAIT, seen, 0, 0, 0); }

static void vkfail(const char *call, VkResult r) {
  fprintf(stderr, "{\"err\":\"vk\",\"call\":\"%s\",\"result\":%d}\n", call, (int)r);
  *ctl(C_READY) = (uint64_t)-1;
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
  vkEnumerateDeviceExtensionProperties(pd, 0, &n, 0);
  VkExtensionProperties *e = calloc(n, sizeof *e);
  vkEnumerateDeviceExtensionProperties(pd, 0, &n, e);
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
  vkGetPhysicalDeviceQueueFamilyProperties(pd, &nq, qp);
  for (uint32_t i = 0; i < nq && qf == UINT32_MAX; i++) if (qp[i].queueFlags & VK_QUEUE_COMPUTE_BIT) qf = i;
  free(qp);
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
                            .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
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

static VkPipeline get_pipeline(void) {
  uint64_t off = *ctl(C_SPV_OFF), nbytes;
  memcpy(&nbytes, shm + off, 8);
  const char *name = (const char *)(shm + C_NAME);
  uint64_t h = 1469598103934665603ull;
  for (uint64_t i = 0; i < nbytes; i++) h = (h ^ shm[off + 8 + i]) * 1099511628211ull;
  for (int i = 0; i < npipes; i++) if (pipes[i].hash == h && !strcmp(pipes[i].name, name)) return pipes[i].pipe;
  if (npipes == 64) vkfail("pipeline_cache_full", VK_ERROR_TOO_MANY_OBJECTS);
  Pipe *P = &pipes[npipes++];
  P->hash = h;
  snprintf(P->name, sizeof P->name, "%s", name);
  uint32_t *code = malloc(nbytes);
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

static int64_t dispatch(void) {
  VkPipeline pipe = get_pipeline();
  if (copy_mode) memcpy(devmap, shm + heap_off, heap_size);
  VK(vkResetCommandBuffer(cmd, 0));
  VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
  VK(vkBeginCommandBuffer(cmd, &bi));
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
  vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, PC_BYTES, shm + C_PC);
  vkCmdDispatch(cmd, (uint32_t)*ctl(C_GX), (uint32_t)*ctl(C_GY), (uint32_t)*ctl(C_GZ));
  VkMemoryBarrier mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, 0, 0, 0);
  VK(vkEndCommandBuffer(cmd));
  VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd};
  VK(vkResetFences(dev, 1, &fence));
  VK(vkQueueSubmit(queue, 1, &si, fence));
  VK(vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX));
  if (copy_mode) memcpy(shm + heap_off, devmap, heap_size);
  return 0;
}

int main(void) {
  struct stat sb;
  if (fstat(3, &sb) || sb.st_size < 8192) { fprintf(stderr, "{\"err\":\"rigvk_no_shm\"}\n"); return 1; }
  shm_size = (uint64_t)sb.st_size;
  shm = mmap(0, shm_size, PROT_READ | PROT_WRITE, MAP_SHARED, 3, 0);
  if (shm == MAP_FAILED) { fprintf(stderr, "{\"err\":\"rigvk_mmap\"}\n"); return 1; }
  heap_off = *ctl(C_HEAP_OFF);
  if (heap_off < 8192 || heap_off >= shm_size || heap_off % 4096) { fprintf(stderr, "{\"err\":\"rigvk_bad_heap_off\"}\n"); return 1; }
  heap_size = shm_size - heap_off;
  init_vulkan();
  *ctl(C_READY) = 1;
  wake(C_READY);
  uint32_t seen = 0;
  for (;;) {
    uint32_t r = (uint32_t)*ctl(C_REQ);
    if (r == seen) { wait_change(C_REQ, seen); continue; }
    seen = r;
    uint64_t c = *ctl(C_CMD);
    if (c == CMD_QUIT) { *ctl(C_DONE) = r; wake(C_DONE); break; }
    *ctl(C_STATUS) = c == CMD_DISPATCH ? (uint64_t)dispatch() : (uint64_t)-1;
    __atomic_store_n(ctl(C_DONE), (uint64_t)r, __ATOMIC_RELEASE);
    wake(C_DONE);
  }
  vkDeviceWaitIdle(dev);
  return 0;
}
