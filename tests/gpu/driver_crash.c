#include <signal.h>
#include <stdlib.h>
#include <vulkan/vulkan.h>

VkResult __real_vkCreateComputePipelines(VkDevice, VkPipelineCache, uint32_t, const VkComputePipelineCreateInfo *, const VkAllocationCallbacks *, VkPipeline *);

VkResult __wrap_vkCreateComputePipelines(VkDevice dev, VkPipelineCache cache, uint32_t n, const VkComputePipelineCreateInfo *info,
                                         const VkAllocationCallbacks *alloc, VkPipeline *out) {
  if (getenv("RIGVK_TEST_CRASH")) raise(SIGSEGV);
  return __real_vkCreateComputePipelines(dev, cache, n, info, alloc, out);
}
