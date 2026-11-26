#!/bin/sh
set -u
cd "$(dirname "$0")/.."
T=build/t
mkdir -p "$T"
python3 tools/gen.py 100000 1 > "$T/g100k.rig"
best=""
for i in 1 2 3 4 5; do
  line=$(build/rigc "$T/g100k.rig" -o "$T/g100k" --time 2>&1) || { echo "$line"; exit 1; }
  tot=$(echo "$line" | sed 's/.*"total":\([0-9]*\).*/\1/')
  if [ -z "$best" ] || [ "$tot" -lt "$best" ]; then best=$tot; bestline=$line; fi
done
echo "$bestline"
"$T/g100k"; c=$?
[ "$c" = 0 ] || { echo "{\"bench\":\"g100k\",\"ok\":false,\"got\":\"exit $c\"}"; exit 1; }
[ "$best" -lt 100000 ] || { echo "{\"bench\":\"g100k\",\"ok\":false,\"got\":\"${best}us >= 100ms\"}"; exit 1; }
echo "{\"bench\":\"g100k\",\"ok\":true,\"best_us\":$best}"
