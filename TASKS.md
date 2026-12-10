# Tasks (in order)

## 2026-12-10 (the owner back 05:11; queue from the owner via the project thread)

**Verified on the Vita (driven by the agent), LuaJIT 2.0, 500/222 MHz:**
- HUD at 1.5x desktop (gui_ref.txt = 683x512, also the built-in default). L/R power taps follow kv_hud_scale.
- Battle zoom: front-screen pinch zooms only the battlefield, HUD fixed. Zoomed tap on a tower spot opens the build
  ring and builds (the battlefield was drawn ~44 px off the tap mapping: draw_game reads origin.y the other way round;
  fixed with a separate origin while draw_game runs).
- 10 s hitch gone (per-line log file I/O, ~90 ms per perf block; now a writer thread). Reads 9-12 MB/s (was 3.6).
- Battle, stage 4 before busy waves: 29.9-30.0 FPS, update 8-9 + draw 4-5 ms. Heap peak 87 MB of 192, VRAM 31-49 MB free.

- World map zoom (only screen_map.map_view moves; zoomed flag tap opens the stage book). Font file cache (first
  tower-spot tap no longer re-reads the 2 MB CJK font).
- GC: the game's setpause 100 made each cycle's first step run the whole mark phase (27-45 ms, ~15000 propagate
  steps, every 9-20 s). Pause 200 (gcpause.txt / KV_GCPAUSE overrides): no GC step stalls on the map, 0-1 per 3 min
  in battle. Atomic phase is ~10 ms (grayagain, ~810 tables) and stays.
- Text: new glyphs are uploaded once per batch (glTexSubImage2D into an atlas in use = vitaGL copies the 1 MB
  texture), and common letters of used fonts are drawn ahead in the frame-limiter sleep (~2100 letters, ~250 ms in
  all, 0.12 ms each). Battle hitches over 50 ms per 3 min: 9-11 -> 4 (log_w20). Fonts cost +256 KB RAM each (alpha
  copy of the atlas being filled).
- Loading: repeated full collects within 0.5 s are merged into one after the frame (were dropped, which kept old
  textures in VMEM until the VMEM-low collect ran).
- **LuaJIT 2.1 vs 2.0, same route (log_x21 vs log_w20):** 2.1 is worse on this game: draw 10 vs 8 ms per frame in
  late battle, update about equal, 13 vs 4 battle hitches, slowest stage-load frame 2.8 vs 2.0 s, one 33 ms texture
  upload on the main thread. **Default stays LuaJIT 2.0.** The tester package therefore does not need the 2.0 -> 2.1
  bytecode conversion.

**Still open in smoothness:** Defeat/Victory popup opening is one ~180 ms frame (draw 113-157 ms: 15-19 new canvases
cost ~16 ms, the rest is the game's own Lua UI code on first draw; no canvas switches). Stage load ~2 s frame.

**Open, in order:**
1. Smoothness leftovers above (low priority).
2. ~~LuaJIT 2.1 measurement~~ done: 2.0 stays.
3. **Tester package (the owner approved; build after 1):** shareable VPK with only our code and no game data, no icon or
   LiveArea from game art. On-device first-launch setup from the tester's own unmodified Kingdom Rush.exe
   (GOG/Steam) copied to ux0:data/kingdomrush/: check it is a supported desktop build (version string / file list,
   not a crack check), read the zip appended to the exe in place, convert LuaJIT 2.0 -> 2.1 bytecode in C, decode PNG
   and compress to DXT5 on several cores, write the cache, resumable, free-space check first, progress screen,
   optionally delete the exe afterwards. Plan in docs/ with time and storage measured on the Vita (PNG decode + DXT
   encode of a few 2048 atlases). README install guide: HENkaku/Enso, libshacccg, where to copy the exe, setup time and
   space, own legal copy required. **Repo stays private; no public release builds until the owner says.**
4. **LiveArea art drafts** (icon0 128x128, bg0 840x500, startup 280x158): 2-3 original variants drawn with code
   (fantasy tower-defense feel: stone tower on a hill, shield/banner, warm medieval palette; no Ironhide/Kingdom Rush
   logo, characters or derived game art). Saved in docs/livearea_drafts/ for the owner to pick; not in the VPK until they do.
   (Not in the Desktop game folder: that folder is never written to.)
5. Regression over all reachable stages: **left to the testers** (the owner, 2026-12-10). Stage 1 at 333/111 ran ~21.5 FPS
   in busy fights [CPU-bound: Lua draw-list building on the main thread].
5b. **Bigger menu screens** (the owner, 2026-12-10): Hero room, Upgrades, Encyclopedia and Achievements are not reached by
   the HUD scale and look small on the 5" screen. Find how they size themselves (own reference resolution or fixed
   layout), propose the approach with before/after screenshots, then implement to match the HUD's ~1.5x feel. After the
   LiveArea refresh and the regression run.
5c. Input (2026-12-10): map crept / taps failed on the owner's Vita; the jitter is also in the system menus, so hardware
   (stick drift, and a phantom front touch centre-left). Committed: learned stick rest + 25% round dead zone, ring only
   on a deliberate push; ghost-touch filter written and unit-tested but OFF by default (controls.txt: ghosttouch 1).
   the owner: leave it as is for now.
6. Render thread: not started on purpose (GL submit ~0.5 ms of the frame). Per-core load line to be checked.

## Where we stopped (2026-12-09, ~20:55 JST; the owner asked to finish the 2.0 vs 2.1 run, then stop)

**On the Vita now:** KRVT00001 = the LuaJIT 2.0 build at commit below (canvas framebuffer cap + middleclass lookup fix),
closed (home screen). HUD `ux0:data/kingdomrush/gui_ref.txt` = 732x549 (1.4x desktop, the owner 11:16; checked on PC only).
`ux0:data/kingdomrush/overlay21/` holds the 441 converted 2.1 scripts (read only by a 2.1 build). The owner's save backup:
`build/device/save_backup_20261209_1948`. KRVT00002 ("Kingdom Rush (LuaJIT 2.1)") is installed but **runs at
333/111 MHz**: The owner's overclock is set per app, so 2.1 must be measured under KRVT00001 (`build/vita21as1/`) or the owner
sets the clocks for KRVT00002.

**Verified on the Vita (driven by the agent), 2.0 build, 500/222 MHz:**
- Settings from the main menu and from the world map open, no crash (was: GXM out of render targets, dump
  psp2core-1796811919; fix: at most 16 live canvas framebuffers, `canvas_fbo()` in kv_gfx.c).
- World map: 30.0 FPS, update 10.5 + draw 13.0 ms (before the lookup fix: ~20 FPS, 24.8 + 22.9 ms).
- Stage 4, busy wave (7 archer towers, waves called early): 29.1-29.6 FPS, update ~18 + draw ~7 ms [CPU-bound: Lua on
  the main thread]; worst frames 150-250 ms every 10 s window [CPU-bound: main-thread stall, likely Lua GC; to diagnose].
- Peak: heap 60 MB of 192, textures 66.5 MB, VMEM >= 18 MB free (map). Audio 0.17-0.37 ms/frame, 0-1 underruns.

**LuaJIT 2.1 on the Vita:** boots (JIT on, overlay21 found, lookup fix applied) and holds 30 FPS on the launcher at
500/222 (as KRVT00001). **Not measured further**: the Vita's screen went off (capture `frame_unavailable`, taps not
received) while the owner slept. Two start-up bugs fixed on the way: kv_main.c lacked `luajit.h` (no overlay21), and
overlay21 lacked `fullhd/screen_settings.lua`. Next: rerun `scratchpad flow21.sh` equivalent (boot 2.1 as KRVT00001,
menu Options, map, map Options, stage 4 busy wave), then reinstall the 2.0 build. Overlay upload: rare transient
"Denied by file policy" on one file; a retry went through (scripts/vita_overlay21_upload.sh continues past failures).

**Next tasks, in order:** 1) finish the 2.1 Vita measurement (above); 2) the 150-250 ms hitches in battle (GC?);
3) render thread (GPU submit + swap on a second core; measure first how much of "draw" is submit); 4) zoom: map first,
then battle (T11); 5) button controls (T9); 6) parked: skip the per-frame UI hit-test when input is idle (changes hover
behaviour; ~8% of Lua time on PC).

Status words: **done** (with how it was verified), **in progress**, **open**. "PC" = verified on PC only; nothing is
verified on the Vita until a run there is seen.

- **T1 `make extract`**: unzip the game zip appended to the owner's GOG `Kingdom Rush.exe` (fused LÖVE 0.10.2) into `build/game`.
  The GOG folder is read-only source. **Done (PC)**: 1418 files, 546 LuaJIT bytecode `.lua`.
- **T2 LuaJIT 2.0.5** for PC (x86_64) and PSP2. Backport SonicMastr/LuaJIT-Vita's PSP2 patches (lj_arch.h OS define,
  lj_mcode.c `sceKernelAllocMemBlockForVM` / `sceKernelOpenVMDomain` / `sceKernelCloseVMDomain`, Makefile `TARGET_SYS=PSP2`)
  onto 2.0.5; JIT on, FFI may be off. Test: load every `.lua` in build/game with `luaL_loadbuffer`, failures must be 0.
  **Done (PC)**: load test 546 loaded, 0 failed; the PSP2 static lib cross-builds (JIT + FFI in). Not run on the Vita yet
  (open question: ARM branch range of JIT traces, see CLAUDE.md).
- **T3 klove-vita**: thin LÖVE 0.10.2-compatible layer in C. Boot (conf.lua, main.lua, love.run with dt), filesystem,
  timer, event, graphics via OpenGL (SDL2+GL on PC, vitaGL on Vita): images, quads, draw, SpriteBatch, Canvas, scissor,
  stencil, transform stack, setColor, blend modes, fonts (stb_truetype), print/printf, ParticleSystem, shaders (the 7 GLSL
  effects in `_assets/all-desktop/shaders`), audio (OGG via stb_vorbis + SDL2 audio), mouse/keyboard/touch/joystick,
  love.thread (2 loader threads). Anything unused is a stub that logs once with file:line from the bytecode's debug info.
  **Done on PC (`src/kv`, `build/klove`)**. Vita platform layer (vitaGL, SceCtrl/SceTouch/SceAudio) still **open**.
  Audio was only run silent (WSL has no output device): mixing is untested by ear.
- **T4** PC build runs the GOG game to the main menu, then into level 1. Screenshot PNGs into `build/shots`.
  **Done (PC)**: `tests/start.script` drives launcher, menu, slot, difficulty, map, level 1, battle (wave 1/7).
  Run: `make shots SCRIPT=tests/start.script SECS=81`. Known gaps: custom mouse cursor is a stub; the game ran at 60 FPS
  on PC although the launcher's "30" was clicked (to check: does the click land, or is the cap applied elsewhere).
- **T5** Texture memory. **Done (Vita, driven by the agent, 2026-12-09)**: the "ipad" image set as full-size DXT5
  (`tools/mkdxt.c`, DDS under the same names; uploaded with `glCompressedTexImage2D`, no RGBA copy). Level 1: textures
  55 MB (RGBA was 141 MB, which ran RAM out on the world map: The owner's blue screen), VMEM >= 18 MB free, heap peak 100 MB
  of 192. Decoded ImageData is not kept on the Vita. Data updates go to `ux0:data/kingdomrush/overlay/` as loose files.
- **T6** First VPK. **Done (Vita, driven by the agent)**: installs, launches, launcher -> menu -> New game -> map ->
  level 1 battle (wave 2/7) at 30 FPS; the owner played stages 1 and 2. Log lines tagged.
- **T7 Audio under 1 ms per frame.** Music as KVAA (hardware AAC through SceAudiodec, `tools/mkaac.py`), a streamer
  thread decodes into per-source rings so the mixer never decodes or waits, block mixing with NEON, CPU-time (not wall)
  measurement. **In progress**: PC verified (0 underruns, music continuous); last Vita run (before the streamer) measured
  1.4-5 ms [CPU-bound: mixer waited on the decoder under the audio lock]. Needs a Vita run.
- **T7b Stage-change crash** (the owner, ~stage 3, 2026-12-09, no dump): log ends mid-load with textures 93 MB and 4.5 MB VMEM
  free [VMEM-bound: old stage's images not yet collected]. Fix in the build: full Lua GC before a texture upload when
  free VMEM < 24 MB (logged). Needs a Vita run through several stage changes.
- **T8 Stutter with many enemies / Rain of Fire** (the owner, stage 1). Diagnose first: per-frame split (Lua update, draw +
  GPU submit, particles, audio lock waits, GC), is LuaJIT's JIT active on the Vita (mcode allocation) or interpreting.
  Clocks were stock 333/166 MHz in the logs so far.
- **T9 Controls for touch and buttons** (the owner: "feels like a PC copy, finicky on touch"). Investigate in the bytecode
  whether the desktop build has a tablet/touch mode (ipad image set, `getTouches`, platform/device checks) that klove
  could enable by reporting a tablet. Plan buttons: stick / d-pad cursor, X = tap, shoulders for Rain of Fire and
  reinforcements, etc.
- **T10 UI too small at 960x544** (the owner). Same tablet-mode lead; else a UI scale factor.
- **T11 Zoom** (the owner), mainly on the world map, also in battle. Look for zoom/pinch/camera code in the bytecode first;
  fallback: engine-level zoom in klove (scale the frame around a focus point, pan with stick or drag, map touches back).
  Textures are full-size DXT5 already, so zooming in up to the HD art's 2048-wide scale stays sharp.

## 5d. Skip the launcher window on the Vita (low priority)
Go straight to the main menu with fixed 960x544 / 30 FPS, from the engine side (answer the launcher in klove), without modifying game files.

## 5e. Menu sizes (the owner approved on the Vita, 2026-12-10)
Battle HUD: GUI ref 683x512 (1.5x desktop, drawn at 1.06x). Map-screen menus (Hero room, Upgrades, Encyclopedia, Achievements, map Options, difficulty): 1.4x around the screen centre. Default in code for personal and tester builds; override with menu_scale.txt in the data folder.
