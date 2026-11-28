#include <stdlib.h>
#include <vulkan/vulkan.h>

void __real_vkGetPhysicalDeviceMemoryProperties2(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties2 *);
VkResult __real_vkAllocateMemory(VkDevice, const VkMemoryAllocateInfo *, const VkAllocationCallbacks *, VkDeviceMemory *);
VkResult __real_vkCreateDevice(VkPhysicalDevice, const VkDeviceCreateInfo *, const VkAllocationCallbacks *, VkDevice *);

static long budget_calls, alloc_calls, device_calls;

static long env(const char *name) { const char *e = getenv(name); return e ? atol(e) : 0; }
static int refuse(long *calls, const char *fails, const char *skip) {
  long n = env(fails), s = env(skip), c = (*calls)++;
  return c >= s && (n < 0 || c < s + n);
}

void __wrap_vkGetPhysicalDeviceMemoryProperties2(VkPhysicalDevice pd, VkPhysicalDeviceMemoryProperties2 *mp) {
  __real_vkGetPhysicalDeviceMemoryProperties2(pd, mp);
  int full = refuse(&budget_calls, "RIGVK_TEST_BUDGET_FAILS", "RIGVK_TEST_BUDGET_SKIP");
  for (VkBaseOutStructure *s = (VkBaseOutStructure *)mp->pNext; s; s = s->pNext)
    if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT) {
      VkPhysicalDeviceMemoryBudgetPropertiesEXT *b = (VkPhysicalDeviceMemoryBudgetPropertiesEXT *)s;
      for (uint32_t i = 0; i < VK_MAX_MEMORY_HEAPS; i++) b->heapBudget[i] = b->heapUsage[i] + (full ? 4096 : mp->memoryProperties.memoryHeaps[i].size);
    }
}

VkResult __wrap_vkAllocateMemory(VkDevice dev, const VkMemoryAllocateInfo *ai, const VkAllocationCallbacks *cb, VkDeviceMemory *out) {
  if (ai->allocationSize >= (VkDeviceSize)env("RIGVK_TEST_ALLOC_MIN") && refuse(&alloc_calls, "RIGVK_TEST_ALLOC_FAILS", "RIGVK_TEST_ALLOC_SKIP"))
    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
  return __real_vkAllocateMemory(dev, ai, cb, out);
}

VkResult __wrap_vkCreateDevice(VkPhysicalDevice pd, const VkDeviceCreateInfo *ci, const VkAllocationCallbacks *cb, VkDevice *out) {
  if (refuse(&device_calls, "RIGVK_TEST_DEVICE_FAILS", "RIGVK_TEST_DEVICE_SKIP"))
    return getenv("RIGVK_TEST_DEVICE_FEATURE") ? VK_ERROR_FEATURE_NOT_PRESENT : getenv("RIGVK_TEST_DEVICE_HOST") ? VK_ERROR_OUT_OF_HOST_MEMORY :
           getenv("RIGVK_TEST_DEVICE_INIT") ? VK_ERROR_INITIALIZATION_FAILED : VK_ERROR_OUT_OF_DEVICE_MEMORY;
  return __real_vkCreateDevice(pd, ci, cb, out);
}
