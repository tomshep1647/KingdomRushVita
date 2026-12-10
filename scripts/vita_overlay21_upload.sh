#!/bin/sh
# vita_overlay21_upload.sh - copy the LuaJIT 2.1 bytecode (build/vita-data/overlay21, from `make vita21-overlay`) to
# ux0:data/kingdomrush/overlay21 on the owner's Vita through vita-agent-use. Only the KRVT00002 app reads it.
# Files already sent with the same content (manifest build/device/overlay21.sha) are skipped.
cd "$(dirname "$0")/.."
VA=${VITA_AGENT:-$HOME/vita-agent-use/vita-agent}
export VITA_AGENT_CONFIG_DIR=${VITA_AGENT_CONFIG_DIR:-$HOME/vita-agent-use/agent/vita-agent-us}
OUT=build/device; mkdir -p "$OUT"
SRC=build/vita-data/overlay21
[ -d "$SRC" ] || { echo "no $SRC: run make vita21-overlay"; exit 1; }
touch "$OUT/overlay21.sha"
(cd "$SRC" && find . -type f | sort | xargs sha256sum) > "$OUT/overlay21.sha.new"
sent=0
# folders first (an upload into a missing folder fails with 0x80010002); mkdir of an existing one is ignored
"$VA" fs mkdir ux0:data/kingdomrush/overlay21 --yes > /dev/null 2>&1
(cd "$SRC" && find . -mindepth 1 -type d | sort) | while read -r d; do
    d=${d#./}
    grep -q "^$d\$" "$OUT/overlay21.dirs" 2>/dev/null && continue
    "$VA" fs mkdir "ux0:data/kingdomrush/overlay21/$d" --yes > /dev/null 2>&1
    echo "$d" >> "$OUT/overlay21.dirs"
done
while read -r sum rel; do
    rel=${rel#./}
    grep -q "^$sum  ./$rel\$" "$OUT/overlay21.sha" && continue
    ow=""; grep -q "  ./$rel\$" "$OUT/overlay21.sha" && ow=--overwrite
    "$VA" fs upload "$SRC/$rel" "ux0:data/kingdomrush/overlay21/$rel" $ow --yes \
        --transfer-state "$OUT/ov21_$$_$(date +%s%N).json" > "$OUT/ov21_last.log" 2>&1 \
        || { echo "overlay21: upload FAILED: $rel: $(grep -o '"message":"[^"]\{0,90\}' "$OUT/ov21_last.log" | tail -1)"; continue; }
    echo "  ./$rel" | sed "s|^|$sum|" >> "$OUT/overlay21.sha"
    sent=$((sent + 1))
done < "$OUT/overlay21.sha.new"
rm -f "$OUT"/ov21_*.json
echo "overlay21: $sent file(s) sent, $(wc -l < "$OUT/overlay21.sha.new") in total"
