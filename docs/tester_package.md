# Tester package: plan (not built yet)

Status: approved by the owner on 2026-12-10; to be built after the smoothness work. The repo stays private, and no release
builds go anywhere public until the owner says so.

## What a tester gets

A single `kingdomrush.vpk` holding only our code: the klove runtime, LuaJIT, vitaGL, the first-launch setup, and
our own original LiveArea art (see `livearea_drafts/`). It contains no game scripts, images, sounds, fonts or strings,
and no art made from them. `scripts/prepush_check.sh` already blocks game data from git; the VPK build gets the
same check (it lists every file in the VPK and fails on any file type the game ships).

## What the tester does

1. Install the VPK (VitaShell).
2. Copy their own unmodified `Kingdom Rush.exe` from their GOG or Steam install to `ux0:data/kingdomrush/`.
3. Launch. The first launch runs the setup below with a progress screen; later launches go straight to the game.

## First-launch setup (on the Vita, in C)

1. **Find and check the exe.** Find the zip appended to the fused LÖVE exe (the zip's end-of-central-directory
   record at the end of the file) and read its directory in place with miniz, without copying the exe.
   Check that it is a supported desktop build: the expected file list (for example `main.lua` and
   `_assets/kr1-desktop/...`) and the version string in its config. This checks the build version only; it is
   not a crack or DRM check, and nothing about DRM is touched. If the build is unsupported, show which build
   was found and which builds are supported, then stop.
2. **Free-space check** before writing anything: the needed size (below) plus a margin, against `ux0:` free space.
   If there isn't enough room, say how much is needed.
3. **Scripts:** used as they are (LuaJIT 2.0 stays the default; see the measurements below).
4. **Images:** decode the PNGs (stb_image), compress to DXT5 (stb_dxt), and write the same cache format
   `kv_gfx` loads today. Three worker threads, one per core; the fourth core when CapUnlocker is installed.
   Image fonts stay PNG (exact separator colours).
5. **Sounds, fonts, data:** copied out of the zip unchanged.
6. **Resumable:** a journal file lists the finished entries. Each output is written to a temp name and renamed
   when complete, so an interrupted setup (sleep, power off, crash) continues where it stopped.
7. **Afterwards:** offer to delete the exe to free space. This is optional and asks first; the default is keep.

## Measured on the Vita (2026-12-10, 500/222 MHz, driven by the agent)

`src/kv/kv_bench.c` (runs instead of the game when `ux0:data/kingdomrush/bench/run.txt` exists, then renames it to
`run.txt.done`) on 6 of the game's "ipad" PNGs (three 2048x2048, two 1024x1024, one small; 14.7 Mpx):

| Step | Vita | PC (same code) |
| --- | --- | --- |
| PNG decode (stb_image), 1 core | 32.4 s per 100 Mpx (1.4-1.5 s per 2048 atlas) | 1.4 s per 100 Mpx |
| DXT5 encode (kv_dxt.c), 1 core | 113 s per 100 Mpx (4.0-5.7 s per 2048 atlas) | 3.0 s |
| DXT5 encode, 3 threads | 40.5 s per 100 Mpx (2.8x) | 1.3 s |
| Read with stdio fopen/fread | ~4 MB/s (the setup will use big sceIo reads: 9-12 MB/s measured in klove) | |

**The whole image set** (231 "ipad" PNGs, 201 Mpx, 122 MB): decode ~65 s on one core, DXT5 ~227 s on one core. With
decode and encode both spread over 3 cores: **about 100 s**; about 75 s with the fourth core (CapUnlocker). Reading
122 MB at ~10 MB/s (~12 s) and writing ~265 MB overlap with that. Not optimised yet (no NEON in the encoder).

**Scripts:** LuaJIT 2.0 stays the default (2.1 was slower on the Vita, TASKS.md), so the scripts are used as they are;
no bytecode conversion.

**Music:** today's build plays music as hardware AAC (`tools/mkaac.py`, ffmpeg on the PC, 659 s of music, 16
files). On the device the setup uses VisualOn's vo-aacenc (Apache 2.0, fixed point; `mk/voaac.mk`, plain C so far):
measured on the Vita on two tracks (152 s of music): Vorbis decode 22x real time, AAC encode 8x real time on one
core. For all 659 s: ~30 s decode + ~82 s encode on one core, **~40 s with the files spread over 3 cores**. The PC
output plays (ffprobe: AAC-LC 44.1 kHz stereo, 160 kb/s). Still to settle: the encoder delay (priming samples) for
gapless loops, as mkaac.py measured for ffmpeg.

**Storage:** the setup writes a Vita data zip like today's `game-<sha>.zip` (everything except the unused Full HD
images, with the "ipad" images as DXT5): ~266 MB, plus ~13 MB of AAC music. During setup the exe (358 MB) is also
needed: **~650 MB free on ux0: during setup, ~280 MB afterwards** if the tester deletes the exe (the game no longer
reads it once the zip is written).

**Estimated total first-launch setup: about 3 minutes on 3 cores** (images ~100 s, music ~40 s, copying the other
~70 MB and writing ~15-20 s); about 2.5 minutes with the fourth core.

## README install guide (to write with the build)

- Requirements: PS Vita with HENkaku/Enso, `libshacccg.suprx` extracted on the console (vitaGL needs it), about
  N GB free on `ux0:` (from the table), and your own legally owned copy of Kingdom Rush (GOG or Steam, desktop
  version).
- Where to copy the exe, what the first launch does, how long it takes, and how to resume an interrupted setup.
- Optional: overclocking (500/222 MHz) is done by the user with their own plugin; DMR and CapUnlocker are optional.
