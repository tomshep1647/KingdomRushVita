#!/bin/sh
# vita_data_upload.sh - copy the owner's game data (build/vita-data, from `make vita-data`) to ux0:data/kingdomrush on the
# owner's own Vita through vita-agent-use. The zip is uploaded as game-<sha8>.zip and named in data.txt, so changed data
# is a new file: an overwrite would leave a full hidden copy (.old) that no bridge command can delete.
# The settings seed is uploaded only if the Vita has none yet (the player's own settings are never replaced).
set -e
cd "$(dirname "$0")/.."
VA=${VITA_AGENT:-$HOME/vita-agent-use/vita-agent}
export VITA_AGENT_CONFIG_DIR=${VITA_AGENT_CONFIG_DIR:-$HOME/vita-agent-use/agent/vita-agent-us}
OUT=build/device; mkdir -p "$OUT"
ZIP=build/vita-data/game.zip
SHA=$(sha256sum "$ZIP" | cut -c1-8)
NAME="game-$SHA.zip"
SIZE=$(stat -c %s "$ZIP")
"$VA" serve > "$OUT/serve.log" 2>&1 &
sleep 3
for d in ux0:data/kingdomrush ux0:data/kingdomrush/save ux0:data/kingdomrush/save/kingdom_rush; do
    "$VA" fs mkdir "$d" > /dev/null 2>&1 || true
done
have=$("$VA" fs stat "ux0:data/kingdomrush/$NAME" 2>/dev/null | python3 -c "import json,sys
try: print(json.load(sys.stdin)['result']['bytes'])
except Exception: print(0)")
if [ "$have" = "$SIZE" ]; then echo "data: $NAME already on the Vita"; else
    echo "data: uploading $NAME ($SIZE bytes)"
    "$VA" fs upload "$ZIP" "ux0:data/kingdomrush/$NAME" --yes --transfer-state "$OUT/upload_$NAME.json" > "$OUT/upload_$NAME.log" 2>&1
    tail -c 600 "$OUT/upload_$NAME.log"; echo
fi
printf '%s\n' "$NAME" > "$OUT/data.txt"
"$VA" fs upload "$OUT/data.txt" ux0:data/kingdomrush/data.txt --overwrite --yes --transfer-state "$OUT/upload_datatxt_$$_$(date +%s%N).json" > /dev/null
echo "data: data.txt -> $NAME"
# overlay: loose files that replace the zip's (build/vita-data/overlay -> ux0:data/kingdomrush/overlay). Only files whose
# content changed since the last upload (manifest of sha256 in build/device/overlay.sha) are sent; a changed file that is
# already there needs --overwrite, which keeps a hidden .old copy on the Vita, so keep overlay files small.
if [ -d build/vita-data/overlay ]; then
    touch "$OUT/overlay.sha"
    (cd build/vita-data/overlay && find . -type f | sort | xargs sha256sum) > "$OUT/overlay.sha.new"
    sent=0
    while read -r sum rel; do
        rel=${rel#./}
        grep -q "^$sum  ./$rel\$" "$OUT/overlay.sha" && continue
        dst="ux0:data/kingdomrush/overlay/$rel"
        d=$(dirname "$dst"); p=""
        for part in $(echo "$d" | tr '/' ' '); do p="${p:+$p/}$part"; case "$p" in ux0:*/*) "$VA" fs mkdir "$p" > /dev/null 2>&1 || true;; esac; done
        ow=""; "$VA" fs stat "$dst" > /dev/null 2>&1 && ow="--overwrite"
        "$VA" fs upload "build/vita-data/overlay/$rel" "$dst" $ow --yes --transfer-state "$OUT/ov_$$_$(date +%s%N).json" > "$OUT/ov_last.log" 2>&1 \
            || { echo "overlay: upload FAILED: $rel (see $OUT/ov_last.log)"; exit 1; }
        sent=$((sent + 1))
    done < "$OUT/overlay.sha.new"
    mv "$OUT/overlay.sha.new" "$OUT/overlay.sha"
    echo "overlay: $sent file(s) sent, $(wc -l < "$OUT/overlay.sha") in total"
fi
if "$VA" fs stat ux0:data/kingdomrush/save/kingdom_rush/settings.lua > /dev/null 2>&1; then echo "settings: the Vita already has its own (kept)"
else
    "$VA" fs upload build/vita-data/save/kingdom_rush/settings.lua ux0:data/kingdomrush/save/kingdom_rush/settings.lua --yes \
        --transfer-state "$OUT/upload_settings_$$.json" > /dev/null && echo "settings: seeded (960x544, 30 FPS, HD images)"
fi
