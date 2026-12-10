# Project: run the owner's GOG Kingdom Rush on the PS Vita

## Goal
Make a working PS Vita version of **Kingdom Rush** (Ironhide, the owner's own GOG copy) by writing our own runtime for the
game's code. The GOG game is a **fused LÖVE 0.10.2** program: `Kingdom Rush.exe` is love.exe with a zip appended
(scripts as **LuaJIT 2.0 bytecode** with debug info, PNG atlases, OGG audio, fonts, 7 GLSL effects). We do not port LÖVE
itself: we write **klove**, a thin LÖVE 0.10.2-compatible layer in C over LuaJIT 2.0.5, with an SDL2+OpenGL backend on PC
and vitaGL on the Vita, and run the game's own bytecode unchanged.

The owner's setup (shared with the Bookworm port, `~/bookworm-vita`): PC with WSL2, VitaSDK in `~/vitasdk`, a hacked Vita
(HENkaku/taiHEN, firmware 3.65, SD2Vita as `ux0:`, `ur0:data/libshacccg.suprx` installed for vitaGL), driven from the PC
over Wi-Fi with **vita-agent-use** (`~/vita-agent-use`; setup and commands in `~/bookworm-vita/docs/vita_agent.md`).

## Rules (read first)
- **Game data: only the owner's GOG copy** in the folder `GAMEDIR` names (set in the git-ignored `local.mk`; read by
  the Makefile). Never use the Android xapk or the `game/` folder next to it. **Never modify anything in that folder.**
  `make extract` copies the zip's contents into `build/game` and makes the copy read-only.
- **Assets are not ours.** `input/`, `build/`, `reference/` and `third_party/src/` are git-ignored. Never commit or upload
  game data (bytecode, decompiled code, images, sounds, strings, string dumps). Docs may cite file names and counts as
  evidence, never bulk content. Only our own code goes in git (local repo only, no GitHub remote).
- **No disassembly of the exe or the DLLs.** Evidence comes from the game's own bytecode and its debug info (file:line),
  and from the public LÖVE 0.10.2 API.
- **The Vita:** never change its `tai/config.txt`, plugins or system files and never reboot it without the owner's OK.
  Only install our VPKs (KRVT00001, and KRVT00002 = the LuaJIT 2.1 build) and write under `ux0:data/kingdomrush/`.
- **Using the Vita through vita-agent-use is approved by default** (owner, 2026-12-09 11:07-11:08): install our builds,
  launch, tap, screenshot and pull logs without asking each time. The owner says when to stop (e.g. while playing) and
  when to resume; until a resume, stay hands-off. Back up `ux0:data/kingdomrush/save` before installing. The
  tai/plugins/reboot rule above still needs an explicit OK every time.
- **Targets (project rules):** 30 FPS locked (owner's decision, 2026-12-09). Clocks default 500 MHz CPU / 222 MHz GPU:
  the owner overclocks the Vita himself. DMR (381 MiB RAM) and CapUnlocker (4th core) are kernel plugins the owner installs
  himself: do not assume them until he says they are in. Report peak RAM/VMEM in every build summary.
- **Log tags:** every perf/error log line names what is bound, in brackets, plus the cause, e.g.
  `[CPU-bound] main-thread stall`, `[VMEM-bound] texture spill`, `[RAM-bound] heap exhausted`.
- **Say what is verified.** "ran on PC", "ran in the test suite", "ran on the Vita (driven by the agent)" (seen through
  vita-agent-use: screenshots, the log), "ran on the Vita" (the owner's report). Never claim more than was seen.
- **Small steps, always green.** `make test` before saying something works; commit after each green step.
- **No `%z` in printf formats, not even in comments** (Vita newlib prints "zu" literally and shifts every later argument:
  a `%s` after it reads a number as a pointer; that crashed the Vita with C2-12828-1 on 2026-12-09). Cast to `unsigned long`
  and use `%lu`. `make test` fails on any `%z` in src/ or tests/, so **run `make test` before every Vita deploy**.
- Unknown LÖVE calls: stubs that log once with the caller's `file:line` from the bytecode debug info (`luaL_where`).
- If a task needs the owner's hands or a decision, write `NEEDS_HUMAN.md` and report it.
- **LiveArea (icon0, bg, startup gate, template.xml) is taken in only on a FRESH install** (owner's Vita, 2026-12-10:
  update installs through vita-agent and through VitaShell, and VitaShell's Refresh LiveArea, all left
  `ur0:appmeta/<id>/livearea` missing; delete bubble + VitaShell install fixed it at once). So: any change to LiveArea
  art needs the bubble deleted and the VPK installed fresh; batch art changes into one reinstall and tell the owner
  when. Saves (`ux0:data/kingdomrush/save`) and the converted game are not touched by deleting the bubble; back the save
  up first anyway. Game art for LiveArea comes from the player's own copy (personal VPK: tools/livearea_personal.py;
  testers: kv_setup.c), never from git or the shared tester VPK.

## Layout
```
patches/           luajit-2.0.5-psp2.patch: PSP2 target backported from SonicMastr/LuaJIT-Vita (2.1) to 2.0.5
mk/                luajit.mk (T2 builds), klove.mk (T3 runtime)
tools/hostcc32.sh  32-bit host gcc for LuaJIT's build tools (static, against Ubuntu's i386 libc unpacked by apt-get download)
src/klove/         the LÖVE 0.10.2-compatible runtime (portable C99 + backend files)
tests/             loadtest.c (every .lua through luaL_loadbuffer), klove tests
third_party/       vendored single-header libs (stb_*); third_party/src/ = downloaded sources (git-ignored)
build/game/        the game zip extracted (read-only, git-ignored)
```
Commands: `make extract` (T1), `make luajit` (PC + Vita libs), `make test`, `make luajit-patch` (regenerate the patch
after editing `third_party/src/luajit-2.0.5`, which is a git checkout of the pristine tag).

## What the game contains (from `make extract`)
1,418 files: 546 `.lua` (all LuaJIT 2.0 bytecode, header `1B 4C 4A 01`, flags 0 = not stripped, so file:line debug info
is present), 508 `.png`, 331 `.ogg`, 22 fonts (`.ttf`/`.otf`), 7 shaders (`_assets/all-desktop/shaders/*.c`, GLSL).
Top level: `conf.lua`, `main.lua`, `main_globals.lua`, `version.lua`, `features.lua`, `log_levels_release.lua`, and the
folders `all`, `all-desktop`, `kr1`, `kr1-desktop`, `lib`, `_assets/{all-desktop,kr1-desktop}` (327 MB of kr1 art).
Some scripts reference `ffi` (storage, utils); FFI is built in on both targets.

## LuaJIT (T2)
- 2.0.5, JIT and FFI on, both targets. PC: x86_64 static lib + `luajit` binary. Vita: `TARGET_SYS=PSP2`, static lib,
  `-mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -mthumb`, newlib malloc (`LUAJIT_USE_SYSMALLOC`, no mmap on the Vita).
- PSP2 port: machine code in `sceKernelAllocMemBlockForVM` blocks (1 MB areas, 4 MB max), written with the VM domain open
  (`sceKernelOpenVMDomain`) and run closed, I-cache synced with `sceKernelSyncVMDomain`. No dlopen: `ffi.C` symbol lookups
  fail on the Vita (cdef/new/cast work).
- **TODO(verify on the Vita):** ARM traces exit with relative branches (±32 MB, `LJ_TARGET_JUMPRANGE`); the VM block must
  land within 16 MB of the static code or the JIT gives up and stays in the interpreter. Check with the first device run.
