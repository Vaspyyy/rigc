VD="$T/video"
mkdir -p "$VD"
venc_ok=1
for e in libx264 libx265 libaom-av1 libdav1d; do ffmpeg -hide_banner -nostdin -loglevel error -h "encoder=$e" 2>/dev/null | grep -q . || ffmpeg -hide_banner -nostdin -loglevel error -h "decoder=$e" 2>/dev/null | grep -q . || venc_ok=0; done
if [ "$venc_ok" = 1 ]; then
  X264="-pix_fmt yuv420p -c:v libx264 -profile:v high -preset medium -bf 0 -refs 1 -x264-params slices=1:threads=1:weightp=0:annexb=1 -bsf:v filter_units=remove_types=6"
  X265="bframes=0:ref=1:frame-threads=1:pools=none:info=0:log-level=error"
  ffmpeg -hide_banner -nostdin -loglevel error -y -f lavfi -i testsrc2=size=64x64:rate=25 -frames:v 3 $X264 -g 1 "$VD/h264_intra.264" &&
  ffmpeg -hide_banner -nostdin -loglevel error -y -f lavfi -i testsrc2=size=64x64:rate=25 -frames:v 3 $X264 -g 10 "$VD/h264_ipp.264" &&
  ffmpeg -hide_banner -nostdin -loglevel error -y -f lavfi -i testsrc2=size=160x144:rate=25 -frames:v 3 -pix_fmt yuv420p -c:v libx265 -x265-params "keyint=1:$X265" "$VD/h265_intra.265" &&
  ffmpeg -hide_banner -nostdin -loglevel error -y -f lavfi -i testsrc2=size=160x144:rate=25 -frames:v 3 -pix_fmt yuv420p -c:v libx265 -x265-params "keyint=10:$X265" "$VD/h265_ipp.265" &&
  ffmpeg -hide_banner -nostdin -loglevel error -y -f lavfi -i testsrc2=size=160x144:rate=25 -frames:v 3 -pix_fmt yuv420p10le -c:v libx265 -profile:v main10 -x265-params "keyint=10:$X265" "$VD/h265_10.265" &&
  ffmpeg -hide_banner -nostdin -loglevel error -y -f lavfi -i testsrc2=size=160x128:rate=25 -frames:v 1 -pix_fmt yuv420p -c:v libaom-av1 -cpu-used 8 -g 1 -lag-in-frames 0 -row-mt 0 -tiles 1x1 -threads 1 -denoise-noise-level 0 -f obu "$VD/av1_key.obu" &&
  ok video:streams || bad video:streams "ffmpeg failed"
  for s in h264_intra.264 h264_ipp.264 h265_intra.265 h265_ipp.265 h265_10.265 av1_key.obu; do
    n=${s%.*}
    sh tests/gpu/video_trace.sh "$VD/$s" | awk '/short_term_ref_pic_set_sps_flag|slice_temporal_mvp_enabled_flag|reduced_tx_set/ {print; next} {sub(/@[0-9]+$/, ""); print}' > "$VD/$n.trace"
    miss=$(grep -Fvx -f "$VD/$n.trace" "tests/gpu/video/$n.hdr" | head -3 | tr '\n' ' ')
    [ -z "$miss" ] && ok "video:headers:$n" || bad "video:headers:$n" "encoder output changed, the test's hard-coded Std values no longer match: $miss"
    case $n in h265_10) pf=yuv420p10le ;; *) pf=yuv420p ;; esac
    case $n in av1*) dec="-c:v libdav1d" ;; *) dec="" ;; esac
    ffmpeg -hide_banner -nostdin -loglevel error -y $dec -i "$VD/$s" -f rawvideo -pix_fmt $pf "$VD/$n.ref"
  done
  ve=$(timeout 60 "$T/gpu_video" 1 "$VD/h264_intra.264" "$VD/caps.yuv" 7 2>&1)
  vcap=$?
  if [ "$vcap" = 0 ] && [ "$(echo "$ve" | head -1)" = "video=7" ]; then
    ok video:caps
    for c in "1 h264_intra 264" "2 h264_ipp 264" "3 h265_intra 265" "4 h265_ipp 265" "5 h265_10 265" "6 av1_key obu"; do
      set -- $c
      for m in 0 1 2 3; do
        timeout 60 "$T/gpu_video" "$1" "$VD/$2.$3" "$VD/$2.$m.yuv" "$m" >"$VD/$2.$m.out" 2>&1; rc=$?
        if [ "$rc" = 0 ] && cmp -s "$VD/$2.$m.yuv" "$VD/$2.ref"; then ok "video:bitexact:$2:mode$m"
        else bad "video:bitexact:$2:mode$m" "exit $rc $(head -c 200 "$VD/$2.$m.out") $(cmp "$VD/$2.$m.yuv" "$VD/$2.ref" 2>&1 | head -1)"; fi
      done
    done
    timeout 60 "$T/gpu_video" 1 "$VD/h264_intra.264" "$VD/neg.yuv" 9 >"$VD/neg.out" 2>"$VD/neg.err"; rc=$?
    if [ "$rc" = 0 ] && cmp -s "$VD/neg.out" tests/gpu/video/neg.out && cmp -s "$VD/neg.err" tests/gpu/video/neg.err; then ok "video:negative:$(wc -l < tests/gpu/video/neg.err)_rejections"
    else bad video:negative "exit $rc $(diff "$VD/neg.out" tests/gpu/video/neg.out | head -3 | tr '\n' ' ') $(diff "$VD/neg.err" tests/gpu/video/neg.err | head -3 | tr '\n' ' ')"; fi
    vlog="$VD/validation.log"; rm -f "$vlog"
    if [ -f /usr/share/vulkan/explicit_layer.d/VkLayer_khronos_validation.json ]; then
      for c in "2 h264_ipp 264" "5 h265_10 265" "6 av1_key obu"; do
        set -- $c
        VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation VK_KHRONOS_VALIDATION_LOG_FILENAME="$vlog" VK_KHRONOS_VALIDATION_DEBUG_ACTION=VK_DBG_LAYER_ACTION_LOG_MSG \
          VK_KHRONOS_VALIDATION_VALIDATE_SYNC=true timeout 120 "$T/gpu_video" "$1" "$VD/$2.$3" "$VD/$2.val.yuv" 1 >/dev/null 2>&1
        rc=$?
        [ "$rc" = 0 ] && cmp -s "$VD/$2.val.yuv" "$VD/$2.ref" && ! grep -q '^Validation \(Error\|Warning\)' "$vlog" && ok "video:validation:$2" || bad "video:validation:$2" "exit $rc $(grep -m2 '^Validation' "$vlog" | tr '\n' ' ')"
      done
    else echo '{"test":"video:validation","skipped":"no validation layer"}'; fi
  elif [ "$vcap" = 0 ]; then echo "{\"test\":\"video:decode\",\"skipped\":\"device video caps $(echo "$ve" | head -1)\"}"
  else bad video:caps "exit $vcap $(echo "$ve" | head -c 200)"; fi
  nv=$(RIGVK_NO_VIDEO=1 timeout 60 "$T/gpu_video" 1 "$VD/h264_intra.264" "$VD/nv.yuv" 8 2>"$VD/nv.err" | tr '\n' ' '); rc=$?
  [ "$rc" = 0 ] && [ "$nv" = "video=0 caps=-10 session=-10 list=-1 copy=-1 " ] && [ "$(tr '\n' ' ' < "$VD/nv.err")" = '{"err":"rigvk_invalid_step","video":"unsupported"} {"err":"rigvk_invalid_step","video":"session"} ' ] && ok video:no_video_device || bad video:no_video_device "exit $rc $nv $(head -c 200 "$VD/nv.err")"
else echo '{"test":"video","skipped":"ffmpeg without libx264/libx265/libaom-av1/libdav1d"}'; fi
