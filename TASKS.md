# Tasks (in order)

## 2026-12-10 night (the owner asleep; overnight perf + polish, Vita use allowed)

- Public repo (owner's choice on the decision card, 12:20 UTC): github.com/tomshep1647/KingdomRushVita, one commit of
  the cleaned files, author = GitHub noreply. This private repo keeps its history. **No release yet**: attaching the
  tester zip + relink kit waits for the owner's own yes.
- Hero room "white circle": the empty round socket at the panel's top right. The template places close_button for the
  fullhd panel art; the ipad art we load is narrower at the same height, so the X sat ~55 units right of its socket.
  Moved to (828, y-3) in the map-menu hook. **Verified on the Vita** (X in socket, tap closes the room).
- Stage-5 battle on the Vita, 9 archer towers, waves called early (log_p5, 500/222): 30.0 FPS throughout waves 1-5,
  peak update 12.8 + draw 5.2 ms, game thread 56% of core 1 (others <10%), heap peak 92 MB of 192, VMEM >= 33 MB free
  in battle, audio 0.36 ms/frame, 0 underruns. A "new tower unlocked" card paused it at wave 5 (route now taps its OK).
- kui hover cache (hover_lua in kv_main.c): KWindow's per-frame hover hit test reused for an unchanged mouse position
  (0.2 s). PC profile, busy stage 5: hit_topmost 5.1% -> 0.9% of Lua time; same game state. Vita run: in progress.
- Hover cache on the Vita (log_p6, same route): 30.0 FPS; early-wave update 5.7-6.1 ms vs 6.7-7.2 without (log_p5);
  busiest stretch (wave 6, many enemies) update 15.5 + draw 5.6 ms = 65% of core 1, worst frame 41 ms.
- **Stage loads (Vita, 5 stages in and out, loads.sh):** VMEM reserve 24 -> 3 MB (kv_plat.h). With 24 MB the
  VMEM-low full GC ran on 10 of 11 screen changes and freed 34-66 KB in 420-630 ms each time (log_ldA). With 3 MB it
  runs only near exhaustion (2 of 11, at 3.4 MB free; log_ldD). Per screen change, freeze total (frames > 50 ms)
  3.7-4.2 s -> 3.3-3.8 s where it no longer runs (~0.4 s less); no crash, min VMEM 3.4 MB. Repeat run (log_ldF):
  11 changes, no crash, collect never ran, min VMEM 6.7 MB, mean 3.49 s per change (ldA 3.86 s). The rest is the
  game's own Lua level load (~1.1-1.2 s) and its full collects (~1.2 s per load, needed: see next lines).
- **Night 2 (2026-12-10/11), all ran on the Vita (driven by me) at 500/222 unless marked PC:**
  - PC: all 26 stages started from a test save (every stage unlocked), waves called: 26/26 load, 0 Lua errors.
    PC: Heroic (mode 2) and Iron (mode 3) on all 26: 52/52 load, 0 Lua errors (hint cards stay up, so few waves ran).
  - Vita: stages 6-26, test save (owner's save moved aside and restored each run), no towers, a wave every 15 s,
    lives held: 0 crashes, 0 Lua errors; heap peak 93-98 MB of 192; VMEM free never under 24 MB. FPS dips to
    17.5-26 in the last minute of the heaviest (13, 14, 19, 26): [CPU-bound] game Lua, update 33 + draw 13 ms on one
    core (enemies pile up with no towers; harsher than play).
  - **Bug fixed (card fit):** with the 1.5x HUD the two-tower "New towers unlocked" card (stages 6, 8) was taller than
    the screen; its banner and OK were off-screen and the battle could not go on. Now shrunk to fit (0.80x) while
    shown. Vita: stage 8 card fits, OK closes it, waves run (5-7 waves vs 0 before).
  - **Late-frame sleep skip:** the game's 1 ms rest in a frame already past 33 ms is skipped. A/B on the Vita, stages
    13 and 19, two runs each: game's sleep 1.20 -> 0.00 ms per frame, last-minute FPS +0.1..+0.8 (20.1/21.1 -> 20.9/21.6
    and 20.9/21.3 -> 21.6/21.4). Kept on; KV_ROOT/no_lateskip.txt turns it off.
  - **Render thread: decided against (measured).** gfxprof switch (KV_ROOT/gfxprof.txt) on stage 13: our love.graphics
    C code is 1.9-3.1 ms of a 13-18 ms draw (700-1140 calls, 2.6 us each; GL submit 0.4-0.6 ms of it). The rest of
    draw and all of update is the game's own Lua, which must stay on the main thread. A render thread could move at
    most ~2-3 ms, minus the cost of handing commands over.
  - Sleep/resume: power callback logs sleep/wake and gives the game one frame (not the time asleep) as the first step
    after waking. Verified by the owner on the Vita (2026-12-11): power-button sleep mid-battle, the battle carried on normally.
  - **Tower stress (owner's request):** stages 21, 20, 26, 13, 19, every build spot (14-15) a top-tier tower with all
    abilities at max, a wave every 10 s: 0 crashes, 0 Lua errors, heap peak 86-99 MB, VMEM free >= 29 MB, audio
    0.3-0.8 ms per frame, 0 underruns. FPS (JIT as it was) avg 18-25, worst 10 s 12.6-16.6: [CPU-bound] game Lua.
    Per system (stage 13, ms per frame): main_script (unit/tower coroutines) 20-43, render 12-20, particle_system 5-7,
    game_gui 2. Heaviest scripts: tower_bfg, tower_arcane_wizard, soldier_barbarian, soldier_paladin, tower_tesla.
  - **LuaJIT's JIT never worked on the Vita (found 2026-12-11):** traces started 474k, compiled 0, flushes 321k in
    5 minutes. ARM traces must be within 32 MB of the VM code; sceKernelAllocMemBlockForVM gives blocks farther away,
    so each trace aborts after up to 25 allocate/free syscalls. JIT off: stage 13 tower stress avg 18.3 -> 28.0 FPS,
    worst 10 s 13.5 -> 21.6. Now off by default on the Vita (KV_ROOT/jit_on.txt turns it back on); boot log prints
    where an executable block lands vs the VM code, for a later attempt to place the code within range.
  - **After JIT off (Vita, tower stress, same 5 stages):** avg FPS 29.6 / 29.7 / 29.5 / 27.6 / 29.2 (stages 21, 20, 26,
    13, 19), worst 10 s 21.7-26.5; 0 crashes, 0 Lua errors, heap peak 92-97 MB, VMEM free >= 37 MB. The executable
    block lands at 0x8dc00000, the VM code at 0x810afb38 (203 MB apart). Repeats on stage 13: JIT on 18.1-19.3,
    off 27.6-28.3 (five runs). Per system with the JIT off (stage 13 late): main_script 12-15 ms, render 5.5-7,
    particle_system 3.3-4, game_gui 1.4-1.5 ms per frame.
  - Render thread, re-checked with the JIT off: our love.graphics C code 3.2-3.5 ms per frame (1230-1280 calls) of a
    13-14 ms draw, GL submit 0.7-0.9 ms of it. Most of the C share is batching that needs the main thread's state;
    a render thread could move about 1 ms. Not built.
  - GC pause A/B (JIT off, stage 13 tower stress, two runs each): 200 -> avg 28.2 / 28.1, 400 -> 28.3 / 28.2. No
    difference; 200 kept.
  - Sleep/resume via the bridge: not possible. The bridge cannot inject PS or power; `app launch NPXS10015` (Settings)
    closed the game instead of suspending it and Settings showed C2-12570-5. Left for the owner's power button.
  - Stage load (stage 13, Vita): two frames of ~1.3-1.4 s behind the loading screen; image creation is 135 ms of
    it, the rest is the game's own Lua and a 0.2 s full GC it asks for. Background image preloading could save at
    most ~0.1 s; not built.
  - **JIT on the Vita, attempt (patches/luajit-2.0.5-psp2.patch):** one 4 MB mcode area (never a second one) with
    veneers (`ldr pc, [pc, #-4]`) to lj_vm_exit_handler / lj_vm_exit_interp at its start. Vita, jit_on.txt, two runs:
    the game reached the main menu and then ignored taps (never reached the map) [CPU-bound: miscompiled or
    misbehaving traces]; JIT off on the same build: 28.0 / 28.5 FPS. Not pursued: PC shows only 5-10% less update
    time with the JIT for this game. The patch stays (it only matters with jit_on.txt); JIT stays off.
  - Heroic (3, 14) and Iron (9, 22) on the Vita, JIT off: 29.7-29.8 FPS avg, 0 Lua errors, 0 crashes.
  - 60 FPS: the game's tick follows its fps setting (TICK_LENGTH 1/60 at 60, PC); Vita tower stress needs ~25 ms
    logic + ~13 ms draw per frame, so 60 is out for busy fights. 30 locked stays.
  - Stages 6-26 on the JIT-off build (Vita, 500/222, no towers, wave every 15 s): avg 29.0-29.9 FPS on every stage,
    slowest 10 s 20.3-29.4 (right after loads), 0 crashes, 0 Lua errors, heap peak 95-99 MB, VMEM free >= 24 MB.
  - Standard clocks (KRVT00002 has no overclock: 333 / 111 MHz; current eboot put in, 2.1 eboot put back): stages 10
    and 19 avg 29.5 / 28.7 (slowest 10 s 22.0 / 19.0); stage 13 tower stress avg 23.0-23.4. README table updated.
  - Release prep (not published): tester zip + relink kit rebuilt from 180e571 (build/tester-package,
    build/kingdomrush_relink_0.1.tar.gz), scanned: no game files, no personal paths; tester eboot boot-checked as
    KRVT00003 (menu, JIT off). Public-repo update: local commit aaeb814 in build/public-sync (same snapshot as private
    HEAD, author = the owner's GitHub noreply), not pushed. Waiting for the owner: licence, README status line, go.
  - Vita cleanup: 227 of my test files in ux0:data/kingdomrush moved to the bridge trash; the owner's slot_1 is
    byte-identical to tonight's first backup.
  - Tester dry run (2026-12-11, release zip, KRVT00003 at 333/111): VPK install via the bridge, setup 1045 files in
    293.7 s + LiveArea VPK 20.9 s, 0 failed; new save -> difficulty (Cross works) -> map -> stage 1 at 30.0 FPS.
    Found: the setup's last screen ran its LiveArea hint off both edges (82 characters at scale 2): split in 4 lines.
  - "Dip after a stage loads" (log_19_nojit): the 10 s perf window that holds the load reads 21-26 FPS, but the slow
    frames are the load itself: game logic building the stage (1.0-1.4 s frames), the game's own full collects
    (sound_db.lua:313, 265 ms; deferred merges 175-299 ms). Once the stage is up it is 30.0 except one-off frames
    when a notification card first draws its text (new glyphs + canvases, 130-230 ms). Skipping the load collects
    crashed twice (VMEM, see kv_main.c), so they stay. Possible later: warm the notification card fonts/canvases.
  - Zoom without touch: Triangle / Square held zoom the battle and map view (2x per second), around the ring.
  - Endless mode: not in the GOG desktop release (no map flag, no HUD art; level 81 code and waves are leftovers).
    Forcing it crashes on the missing `top_left_endless` sprite; players cannot reach it. Nothing to port.
  - Test rig notes: the bridge does not overwrite an existing file (move it aside first) and keeps transfer state per
    source path (use a new source name per upload).
- **Release v0.1 (the owner, 2026-12-10 12:21: "Attach the package"):** DRAFT on the public repo KingdomRushVita, tag
  v0.1 on its main, with kingdomrush_vita_tester_0.1.zip and kingdomrush_relink_0.1.tar.gz built from cd9dbee
  (private repo). Not published: before publishing, the README's "private test build" line and the public repo's
  source (one commit behind these fixes) need the owner's decision. Relink kit objects no longer carry build paths
  (-ffile-prefix-map); checked: no /home paths, names or e-mail in either file. Boot check on the Vita: map, 0 errors.
- Final build battle check (log_p7, stage 5, 9 archers, to wave 6 of 15): 30.0 FPS in every 10 s window of the
  battle; worst battle frame 41.6 ms; busiest window update 14.8 + draw 5.5 ms, game thread 63% of one core, other
  cores <= 6%; Lua heap peak 95 MB of 192; VMEM >= 32 MB free in battle; audio 0.75 ms/frame at peak (budget 1 ms),
  0 underruns; 0 Lua errors.
- Popups (stage card, Victory/Defeat): a new canvas costs 2.3 ms on the Vita, nearly all the clear (log_ldF); canvases
  are ~19 ms of a ~196 ms stage-card frame. The rest is the game's own UI Lua on its first draw (PC profile: spread
  across kui, no hotspot). Left as is.
- Tried and dropped (2026-12-11): small canvases as a zeroed upload instead of a framebuffer clear. Canvas creation
  2.3 -> 0.1-0.2 ms and popup frames' canvas time 20 -> 1.5 ms (log_ldG vs log_ldF), but the popup frames themselves
  did not shrink (stage card 177-197 vs 180-196 ms): the cost is the first render pass on a new render target, paid
  when the game first draws into the canvas. No gain, so reverted.
- **Late waves (Vita, log_p8; test-only pre.lua held lives at 20, all 15 waves called early, so busier than normal
  play):** waves 13-15 update up to 20.3 + draw 7.8 ms, game thread up to 84% of one core, 29.5-30.0 FPS per 10 s
  window, single frames 40-45 ms; heap peak 98 MB; VMEM >= 28 MB free; audio <= 0.75 ms. PC wave-14 profile: the
  game's render system (systems.lua render.on_update, its own nested insertsort) 29% of Lua, entity iteration 9.5%,
  sprite drawing 18%. All game code; the sort is a closure inside the game's function, so not replaceable without
  rewriting game code. JIT: ~2/3 of traces abort on PC (pairs not compiled in 2.0); 2.1 was measured before (no gain).
- Tried and dropped: running the game's full collects incrementally after each frame. The Vita crashed loading the
  world map (psp2core-1796908992, log_ldC; old + new textures ran VMEM out). Screen changes need the old screen freed
  at once.
- Also tried and dropped: skipping the game's repeat full collects at the end of a screen change (heap grew < 2 MB in
  the last 6 s, >= 16 MB VMEM free; 169-283 ms each). Crashed loading the world map after stage 1
  (psp2core-1796910500, log_ldE) although 33 MB was free when it skipped. Lesson: on a screen change VMEM has no safe
  slack; do not delay or skip the game's collects. Remaining load time is the game's own Lua.
- (done, see above) Stage-load VMEM-low collect now only below 3 MB free.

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

**Still open in smoothness (2026-12-11: measured, left as the game's own cost):** popup opening is one ~180-200 ms
frame (~20 ms is new GXM render targets for its canvases, vitaGL destroys them when unused; the rest is the game's
own Lua UI code on first draw). Stage load: ~1.2 s game Lua + ~1.2 s of the game's full collects, which must stay
(two attempts to delay them crashed the Vita, see the night notes at the top).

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
6. Render thread: not started on purpose. Checked on the Vita 2026-12-10/11: GL submit 0.2-0.7 ms of the frame even in
   the busiest late waves, so a render thread could save at most that. The per-core load line works (log_p7, log_p8).
5b-status: done (menus at 1.4x, menu_scale.txt; in the README).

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
  measurement. **Done (Vita, driven by the agent, 2026-12-10/11)**: 0.17-0.75 ms per frame (busiest late waves 0.75),
  0 underruns in every battle and load run (log_p5..p8, log_ldA..ldG).
- **T7b Stage-change crash** (the owner, ~stage 3, 2026-12-09, no dump): log ends mid-load with textures 93 MB and 4.5 MB VMEM
  free [VMEM-bound: old stage's images not yet collected]. Fix in the build: full Lua GC before a texture upload when
  free VMEM is nearly gone (now < 3 MB, was 24 MB) plus the game's own collects merged after the frame. **Done (Vita,
  driven by the agent)**: stages 5-1 in and out, 11 screen changes per run, 5 runs without a crash (log_ldA, ldB, ldD,
  ldF, ldG; min VMEM 3.4-7.7 MB). Two variants that delayed the collects did crash (ldC, ldE) and were dropped.
- **T8 Stutter with many enemies / Rain of Fire** (the owner, stage 1). Diagnose first: per-frame split (Lua update, draw +
  GPU submit, particles, audio lock waits, GC), is LuaJIT's JIT active on the Vita (mcode allocation) or interpreting.
  Clocks were stock 333/166 MHz in the logs so far. **Measured (Vita, driven by the agent, 2026-12-11, 500/222,
  log_p9)**: stage 5, 9 archers, all 15 waves called early, Rain of Fire and reinforcements cast whenever ready, lives
  held at 20 by a test-only pre.lua (moved aside afterwards). The powers cost nothing visible (particles 0.0 ms). Every
  10 s window 29.4-30.0 FPS except the single busiest one at the end (all waves stacked): 25.6 FPS, update 28 + draw
  9 ms [CPU-bound: the game's own Lua on the main thread, 96% of one core; other cores <= 7%]. Heap peak 72 MB, VMEM
  >= 24 MB free, audio 0.42-0.56 ms, 0 underruns, 0 Lua errors. In normal play waves are not stacked like this.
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
