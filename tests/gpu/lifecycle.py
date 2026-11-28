"""Headless process, cache growth, and Vulkan failure oracles."""
import ctypes
import os
from pathlib import Path
import select
import signal
import subprocess
import sys

tmp = Path(sys.argv[1])
client = tmp / "gpu_lifecycle"
helper = "build/rigvk"
# Reap the orphan ourselves, so a zombie cannot satisfy the exit oracle.
assert ctypes.CDLL(None).prctl(36, 1, 0, 0, 0) == 0
for normal_exit in (True, False):
    with subprocess.Popen([client, helper], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE) as parent:
        pidfd = None
        try:
            assert select.select([parent.stdout], [], [], 5)[0], "missing helper pid"
            raw = os.read(parent.stdout.fileno(), 8)
            assert len(raw) == 8
            pid = int.from_bytes(raw, "little")
            pidfd = os.pidfd_open(pid)
            assert select.select([parent.stdout], [], [], 5)[0], "helper holds stdout open"
            assert os.read(parent.stdout.fileno(), 1) == b""
            assert parent.poll() is None
            if normal_exit:
                parent.stdin.close()
            else:
                parent.kill()
            assert parent.wait(timeout=5) == (0 if normal_exit else -signal.SIGKILL)
            assert select.select([pidfd], [], [], 5)[0], "helper survived parent exit"
            assert os.waitpid(pid, 0)[1] == signal.SIGKILL
            assert select.select([parent.stderr], [], [], 5)[0], "stderr pipe still open"
            assert os.read(parent.stderr.fileno(), 1) == b""
        finally:
            parent.kill()
            parent.wait()
            if pidfd is not None:
                try:
                    signal.pidfd_send_signal(pidfd, signal.SIGKILL)
                    os.waitpid(pid, 0)
                except ProcessLookupError:
                    pass
                finally:
                    os.close(pidfd)
subprocess.run([client, helper, "kill", "helper"], check=True, timeout=8)
wrapper = tmp / "device_loss.c"
wrapper.write_text('''#include <vulkan/vulkan.h>
VkResult __wrap_vkQueueSubmit(VkQueue q, uint32_t n, const VkSubmitInfo *s, VkFence f) {
    return VK_ERROR_DEVICE_LOST;
}
''')
lost = tmp / "rigvk_lost"
subprocess.run(["cc", "tools/rigvk.c", wrapper, "-Wl,--wrap=vkQueueSubmit", "-lvulkan", "-o", lost], check=True)
subprocess.run([client, lost, "loss"], check=True, timeout=8)

source = tmp / "prepare65.rig"
out = tmp / "prepare65"
with source.open("w") as f:
    print('import "std/gpu.rig"', file=f)
    for i in range(65):
        print(f"kernel fn k{i}() -> void {{\nentry:\n  ret\n}}", file=f)
    print('''fn main() -> i64 {
entry:
  %path: ptr = str "build/rigvk\\0"
  %g: ptr = call gpu_open(%path, 4096:i64, 0:i64)
  %m: ptr = spirv_module
  %load: i64 = call gpu_load(%g, %m)''', file=f)
    for i in range(65):
        print(f'  %name{i}: ptr = str "k{i}\\0"', file=f)
        print(f'  %s{i}: i64 = call gpu_prepare(%g, %name{i})', file=f)
        print(f'  %r{i}: i64 = or.i64 %s{i}, ' + (f'%r{i-1}' if i else '%load'), file=f)
    print("  call gpu_close(%g)\n  ret %r64\n}", file=f)
subprocess.run(["build/rigc", source, "-o", out], check=True)
subprocess.run([out], check=True, timeout=15)
