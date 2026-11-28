#include <vulkan/vulkan.h>

VkResult __real_vkCreateImageView(VkDevice, const VkImageViewCreateInfo *, const VkAllocationCallbacks *, VkImageView *);

VkResult __wrap_vkCreateImageView(VkDevice dev, const VkImageViewCreateInfo *info,
                                  const VkAllocationCallbacks *allocator, VkImageView *view) {
  if (info->format == VK_FORMAT_R16G16_SFLOAT) {
    *view = VK_NULL_HANDLE;
    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
  }
  return __real_vkCreateImageView(dev, info, allocator, view);
}
