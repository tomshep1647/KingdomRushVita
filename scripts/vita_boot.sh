#!/bin/sh
# vita_boot.sh - install build/vita/kingdomrush.vpk on the owner's Vita through vita-agent-use, launch it, wait for the
# game's launcher (our log), screenshot; then tap START (unless --no-start), wait, screenshot the main menu; download the
# log and the bridge's performance samples. Needs the data from scripts/vita_data_upload.sh. Output: build/device/.
# Leaves the game and `serve` running.
set -e
cd "$(dirname "$0")/.."
VA=${VITA_AGENT:-$HOME/vita-agent-use/vita-agent}
export VITA_AGENT_CONFIG_DIR=${VITA_AGENT_CONFIG_DIR:-$HOME/vita-agent-use/agent/vita-agent-us}
OUT=build/device; mkdir -p "$OUT"
rm -f "$OUT"/*.jpg "$OUT/log.txt"
"$VA" serve > "$OUT/serve.log" 2>&1 &
sleep 3
# the log always into a new local file first (a --live download onto an existing file resumes stale data: Bookworm, 2026-11-22)
getlog() { t="$OUT/log.txt.dl$$.$(date +%s%N)"; "$VA" fs download ux0:data/kingdomrush/log.txt "$t" --live > /dev/null 2>&1 && mv -f "$t" "$OUT/log.txt"; rm -f "$t"; }
tap() {   # tap at game/screen coordinates (960x544) -> front panel (1920x1088)
    j="$OUT/tap.json"
    python3 -c "import json,sys; x,y=int(sys.argv[1])*2,int(sys.argv[2])*2; json.dump({'events':[{'at_us':0,'front':[{'id':1,'x':x,'y':y,'force':128}]},{'at_us':120000,'front':[]}],'duration_us':300000},open(sys.argv[3],'w'))" "$1" "$2" "$j"
    "$VA" input submit "$j" > /dev/null
}
shot() { "$VA" screen capture --output "$OUT/$1.jpg" > /dev/null 2>&1 && echo "screenshot $OUT/$1.jpg" || echo "screenshot $1 failed"; }
"$VA" app close KRVT00001 > /dev/null 2>&1 || true   # installing over a running app fails
"$VA" app close KRVT00002 > /dev/null 2>&1 || true   # the LuaJIT 2.1 app (RUN_JSON=scripts/vita_run_boot21.json)
"$VA" run start ${RUN_JSON:-scripts/vita_run_boot.json} --yes > "$OUT/run_start.json"
phase() { "$VA" run status > "$OUT/run_status.json"; python3 -c "import json,sys; d=json.load(open(sys.argv[1])); r=d.get('result', d); print((r or {}).get('phase', 'none'))" "$OUT/run_status.json"; }
while :; do p=$(phase); case "$p" in completed|failed|cancelled|connection_lost|none) break;; esac; sleep 2; done
getlog
[ "$p" = completed ] || { echo "run ended '$p' (no launcher in the log): $OUT/run_status.json, $OUT/log.txt"; tail -20 "$OUT/log.txt" 2>/dev/null; exit 1; }
sleep 2; shot launcher
case " $* " in *" --no-start "*) exit 0;; esac
# launcher START: retried until the log shows the game window (taps during the launcher's first seconds were ignored, 2026-12-09)
for i in 1 2 3 4 5; do
    tap 300 452; sleep 8; getlog
    grep -q 'setMode(960, 544)' "$OUT/log.txt" && break
    echo "launcher: START not taken yet (try $i)"
done
sleep ${MENU_WAIT:-17}
shot menu
getlog
lua_error() { getlog; grep -q 'Lua error' "$OUT/log.txt"; }
case " $* " in *" --level1 "*)
    # menu START, slot 1 "New game", Normal, the level 1 flag, "To battle", skip the tutorial, "Start battle"
    # (960x544 positions from the PC run with the same settings: tests/vita_start.script)
    tap 210 408; sleep 5; shot slots
    # New game -> loading screen -> world map: a screenshot about every second (the owner saw a blue screen here, 2026-12-09)
    tap 372 387
    for i in $(seq -w 1 25); do shot load_$i; sleep 0.5; done
    shot difficulty
    if lua_error; then echo "LUA ERROR after New game:"; grep -B2 -A12 'Lua error' "$OUT/log.txt" | cut -c1-240; exit 1; fi
    tap 480 270; sleep 8; shot map
    tap 147 405; sleep 5; shot level1_card
    tap 613 355; sleep ${LEVEL_WAIT:-25}; shot level1_intro
    tap 415 400; sleep 3
    tap 897 522; sleep 20; shot level1_battle
    sleep 15; shot level1_battle_35s
    getlog;;
esac
echo "log: $OUT/log.txt"; grep -E 'perf:|error|Error|bound\]' "$OUT/log.txt" | tail -12
