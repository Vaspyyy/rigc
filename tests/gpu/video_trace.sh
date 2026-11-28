#!/bin/sh
ffmpeg -hide_banner -nostdin -i "$1" -c copy -bsf:v trace_headers -f null - 2>&1 | sed -n 's/^\[trace_headers @ [0-9a-fx]*\] //p' | awk '
/^Packet/ {pk++; next}
/^[A-Z][A-Za-z0-9 ]+$/ {sec=$0; gsub(/ /,"_",sec); next}
/^[0-9]+ +[A-Za-z_]/ {if (pk) print pk ":" sec ":" $2 "=" $NF "@" $1}'
