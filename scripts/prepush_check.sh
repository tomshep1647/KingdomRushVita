#!/bin/sh
# prepush_check.sh - refuse a push that would carry game data. Our repo holds only our code: the game's code, art,
# sounds and strings (Ironhide's) must never leave the owner's machine. Fails (exit 1) on any tracked file that is
#  - under build/, input/, reference/, third_party/src/ or an overlay folder,
#  - an image, sound, video, archive, font, VPK or binary,
#  - LuaJIT bytecode (starts with ESC 'L' 'J'), or larger than 300 KB (the stb headers are the largest we ship).
cd "$(dirname "$0")/.."
bad=0
for f in $(git ls-files); do
  case "$f" in
    build/*|input/*|reference/*|third_party/src/*|*overlay*/*) echo "game-data path: $f"; bad=1; continue;;
    *.png|*.jpg|*.jpeg|*.dds|*.ogg|*.wav|*.mp3|*.kvaa|*.aac|*.mp4|*.ogv|*.zip|*.vpk|*.ttf|*.otf|*.fnt|*.exe|*.dll|*.bin|*.a|*.o|*.elf)
      echo "binary/asset type: $f"; bad=1; continue;;
  esac
  if [ "$(head -c 3 "$f" | od -An -c | tr -d ' ')" = '033LJ' ]; then echo "LuaJIT bytecode: $f"; bad=1; fi
  sz=$(stat -c %s "$f"); [ "$sz" -gt 307200 ] && { echo "large file ($sz bytes): $f"; bad=1; }
done
[ $bad = 0 ] && echo "prepush: $(git ls-files | wc -l) tracked files, no game data" || { echo "prepush: REFUSED"; exit 1; }
