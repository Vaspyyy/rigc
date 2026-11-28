import re
import sys

HDRS = ["vulkan_video_codecs_common.h", "vulkan_video_codec_h264std.h", "vulkan_video_codec_h264std_decode.h",
        "vulkan_video_codec_h265std.h", "vulkan_video_codec_h265std_decode.h",
        "vulkan_video_codec_av1std.h", "vulkan_video_codec_av1std_decode.h"]


def parse(path):
    text = open(path).read()
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    defines, enums, structs = [], [], []
    for m in re.finditer(r"^#define\s+(STD_VIDEO_\w+|VK_STD_VULKAN_VIDEO_CODEC_\w+_SPEC_VERSION)\s+(\S[^\n]*)$", text, re.M):
        if '"' not in m.group(2):
            defines.append(m.group(1))
    for m in re.finditer(r"typedef enum (\w+) \{(.*?)\} \1;", text, re.S):
        for e in re.finditer(r"(STD_VIDEO_\w+)\s*=", m.group(2)):
            enums.append(e.group(1))
    for m in re.finditer(r"typedef struct (\w+) \{(.*?)\} \1;", text, re.S):
        fields = []
        for line in m.group(2).split(";"):
            line = " ".join(line.split())
            if not line:
                continue
            bf = re.fullmatch(r"(?:const )?([\w ]+?\*?) (\w+) : (\d+)", line)
            ar = re.fullmatch(r"(?:const )?([\w ]+?\*?) (\w+)((?:\[\w+\])+)", line)
            pl = re.fullmatch(r"(?:const )?([\w ]+?)\s*(\*?)\s*(\w+)", line)
            if bf:
                fields.append(("bit", bf.group(2)))
            elif ar:
                fields.append(("arr", ar.group(2)))
            elif pl:
                fields.append(("ptr" if pl.group(2) else "val", pl.group(3)))
            else:
                sys.exit("vkstd_gen: cannot parse field '%s' in %s" % (line, m.group(1)))
        structs.append((m.group(1), fields))
    return defines, enums, structs


def main():
    inc = sys.argv[1] if len(sys.argv) > 1 else "/usr/include/vk_video"
    out = ["#include <stddef.h>", "#include <stdint.h>", "#include <stdio.h>", "#include <string.h>", '#pragma GCC diagnostic ignored "-Woverflow"']
    for h in HDRS:
        out.append('#include "%s/%s"' % (inc, h))
    out.append("static void c(const char *n, long long v) { printf(\"const %s: i64 = %lld:i64\\n\", n, v); }")
    out.append("static int lowbit(const unsigned char *p, size_t n) { for (size_t i = 0; i < n * 8; i++) if (p[i / 8] >> (i % 8) & 1) return (int)i; return -1; }")
    out.append("static int bits(const unsigned char *p, size_t n) { int k = 0; for (size_t i = 0; i < n; i++) k += __builtin_popcount(p[i]); return k; }")
    out.append("int main(void) {")
    seen = set()
    for h in HDRS:
        defines, enums, structs = parse("%s/%s" % (inc, h))
        for d in defines:
            if d not in seen:
                seen.add(d)
                out.append('  c("%s", (long long)(%s));' % (d, d))
        for e in enums:
            if e not in seen:
                seen.add(e)
                out.append('  c("%s", (long long)(%s));' % (e, e))
        for name, fields in structs:
            out.append('  c("%s_SIZE", (long long)sizeof(%s));' % (name, name))
            out.append('  c("%s_ALIGN", (long long)_Alignof(%s));' % (name, name))
            for kind, f in fields:
                q = "%s_%s" % (name, f)
                if kind == "bit":
                    out.append("  { %s s; memset(&s, 0, sizeof s); s.%s = 1; c(\"%s_bit\", lowbit((unsigned char *)&s, sizeof s));" % (name, f, q))
                    out.append("    memset(&s, 0, sizeof s); s.%s = ~0u; int w = bits((unsigned char *)&s, sizeof s); if (w > 1) c(\"%s_width\", w); }" % (f, q))
                else:
                    out.append('  c("%s", (long long)offsetof(%s, %s));' % (q, name, f))
                    if kind == "arr":
                        out.append('  c("%s_N", (long long)(sizeof(((%s *)0)->%s) / sizeof(((%s *)0)->%s[0])));' % (q, name, f, name, f))
                        out.append('  c("%s_STRIDE", (long long)sizeof(((%s *)0)->%s[0]));' % (q, name, f))
    out.append("  return 0;")
    out.append("}")
    print("\n".join(out))


main()
