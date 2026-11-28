#include <pthread.h>
#include <signal.h>
#include <sys/prctl.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <vulkan/vulkan.h>

VkResult __real_vkCreateComputePipelines(VkDevice, VkPipelineCache, uint32_t, const VkComputePipelineCreateInfo *, const VkAllocationCallbacks *, VkPipeline *);

static void *crash_thread(void *a) {
  (void)a;
  prctl(PR_SET_DUMPABLE, 0);
  raise(SIGSEGV);
  return NULL;
}

VkResult __wrap_vkCreateComputePipelines(VkDevice dev, VkPipelineCache cache, uint32_t n, const VkComputePipelineCreateInfo *info,
                                         const VkAllocationCallbacks *alloc, VkPipeline *out) {
  const char *c = getenv("RIGVK_TEST_CRASH");
  if (c && (!strcmp(c, "1") || !strcmp(c, info->stage.pName))) {
    if (getenv("RIGVK_TEST_CRASH_THREAD")) {
      pthread_t t;
      pthread_create(&t, NULL, crash_thread, NULL);
      pthread_join(t, NULL);
    }
    prctl(PR_SET_DUMPABLE, 0);
    raise(SIGSEGV);
  }
  const char *sl = getenv("RIGVK_TEST_COMPILE_SLEEP_MS"), *mb = getenv("RIGVK_TEST_COMPILE_ALLOC_MB");
  if (sl) { long ms = atol(sl); struct timespec ts = {ms / 1000, ms % 1000 * 1000000L}; nanosleep(&ts, NULL); }
  if (mb)
    for (long i = 0; i < atol(mb) / 16; i++) {
      char *p = malloc(16 << 20);
      if (p) memset(p, 1, 16 << 20);
      struct timespec ts = {0, 2000000L};
      nanosleep(&ts, NULL);
    }
  return __real_vkCreateComputePipelines(dev, cache, n, info, alloc, out);
}
