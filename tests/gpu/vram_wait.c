#include <stdlib.h>
#include <vulkan/vulkan.h>

void __real_vkGetPhysicalDeviceMemoryProperties2(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties2 *);

static long calls;

void __wrap_vkGetPhysicalDeviceMemoryProperties2(VkPhysicalDevice pd, VkPhysicalDeviceMemoryProperties2 *mp) {
  __real_vkGetPhysicalDeviceMemoryProperties2(pd, mp);
  const char *e = getenv("RIGVK_TEST_BUDGET_FAILS");
  long n = e ? atol(e) : 0;
  int full = n < 0 || calls++ < n;
  for (VkBaseOutStructure *s = (VkBaseOutStructure *)mp->pNext; s; s = s->pNext)
    if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT) {
      VkPhysicalDeviceMemoryBudgetPropertiesEXT *b = (VkPhysicalDeviceMemoryBudgetPropertiesEXT *)s;
      for (uint32_t i = 0; i < VK_MAX_MEMORY_HEAPS; i++) b->heapBudget[i] = b->heapUsage[i] + (full ? 4096 : mp->memoryProperties.memoryHeaps[i].size);
    }
}
