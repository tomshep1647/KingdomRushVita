# Kingdom Rush for PS Vita (unofficial port)

An unofficial PS Vita port of the desktop version of Kingdom Rush. **It contains no game data**: no game code,
images, sounds, music, fonts or text. You need your own, legally bought copy of the desktop game, **currently the GOG
version only** (see "What you need": Steam's current build is not supported yet). On its first launch the Vita converts the game from your own copy of `Kingdom Rush.exe`.

Not affiliated with or endorsed by Ironhide Game Studio. Please buy the game: this port does not work without it.

> Status: **early release (0.1.2)**. It plays well on the Vita, but expect bugs: please report them (see "Sending a
> bug report" below).

## What you need

- A PS Vita or PS TV running custom firmware: **HENkaku or Ensō**, with **VitaShell** installed.
- **libshacccg.suprx** extracted and decrypted on the console (the graphics library vitaGL needs it to compile
  shaders). Many homebrew ports need it, so you may have it already. If not, follow
  https://samilops2.gitbook.io/vita-troubleshooting-guide/shader-compiler/extract-libshacccg.suprx (the usual way is
  the ShaRKBR33D app).
- **Your own Kingdom Rush, desktop version 5.x: for now this means the GOG version.** Tested with GOG's 5.6.12.
  Other 5.x builds are accepted with an "untested version" note on the setup screen: please report how they run.
  - **Steam:** Steam now ships version **6.4.46**, which this port **does not support yet**: the setup stops with
    "Found Kingdom Rush Desktop version 6.4.46". You might find an older 5.x build in Steam under the game's
    Properties > Betas (untested by us; if it works, please tell us which one).
  - **Experimental, at your own risk:** see "Trying Steam's 6.x anyway" below.
- About **650 MB free on ux0:** while the setup runs (your exe is 358 MB, the converted game ~280 MB). Afterwards
  ~280 MB if you let the setup delete the exe.

## Install

1. Copy `KingdomRushVita.vpk` to your Vita (for example to `ux0:data/`), select it in VitaShell, press Cross
   and confirm the install. It appears on the home screen as "Kingdom Rush Vita",
   title ID **KRVT00003**.
2. On your PC, find `Kingdom Rush.exe` in your game folder:
   - GOG: usually `C:\GOG Games\Kingdom Rush\` (or right-click the game in GOG Galaxy > Manage installation > Show folder).
   - Steam (only for a 5.x build, see above): right-click Kingdom Rush > Manage > Browse local files.
3. Copy `Kingdom Rush.exe` to your Vita as **`ux0:data/KingdomRushVita/Kingdom Rush.exe`** (VitaShell's FTP or
   USB mode; create the `KingdomRushVita` folder if it is not there). Copy it as it is: do not rename, unpack or
   change it. Below, "the data folder" means `ux0:data/KingdomRushVita/`.
4. Start the game. The first launch shows the setup screen:
   - it checks the exe and the free space,
   - converts the images (to the Vita's compressed texture format) and the music (to AAC for the Vita's hardware
     audio decoder) on all CPU cores, with a progress bar,
   - and at the end asks whether to delete the exe (Cross: delete, Circle: keep). Your PC copy is never touched.

   The setup takes **about 3 minutes** at 500 MHz and **about 6 minutes** at the standard 333 MHz. Keep the Vita on
   the charger.
   If it is interrupted (battery, crash, closing the app), just start the game again: it carries on where it stopped.
5. Later launches go straight to the game. A new save starts with the difficulty choice, then the world map: tap the
   flag marked "Start here!" for the first stage.
6. Optional, for the game's own icon and LiveArea: the setup also builds **`KingdomRushVita_icon.vpk`** in the data folder
   (this same app plus icon and LiveArea art made from your own copy; nothing is downloaded). The Vita reads an
   app's LiveArea **only on a fresh install** (installing over the app keeps the old one), so:
   1. Close the game. On the home screen, hold its bubble and choose Delete. This removes only the app: your saves,
      the converted game and the VPK are in the data folder and stay.
   2. In VitaShell, open the data folder and install `KingdomRushVita_icon.vpk`.
   3. The new bubble (at the end of the home screen) has the game's icon and LiveArea. If you set a PSVshell
      overclock for KRVT00003, check it is still there.

### Trying Steam's 6.x anyway (experimental)

Nobody has run Steam's current build (6.4.46) with this port yet, so it may fail during the setup or in the game. To
try it anyway:

1. Before step 4 above, create an empty file named **`try_any_version.txt`** in the data folder
   (`ux0:data/KingdomRushVita/`).
2. Start the game. The setup shows "EXPERIMENTAL: VERSION ... IS UNTESTED AND MAY NOT WORK" and carries on.
3. Whatever happens, please send `log.txt` and `log.txt.prev` from the data folder (see "Sending a bug report") and
   say how far it got. The log lists the game's version and file counts, never game content.

If its scripts turn out to be in a newer format the port cannot run, the setup stops and says so; nothing is changed.
Older 4.x builds are known not to work: they convert, then stop on the first frame (checked on PC with 4.2.22).
To go back, delete the `game` folder and `data.txt` in the data folder and run the setup again with a GOG copy.

### Updating to a newer version

Install the new `KingdomRushVita.vpk` over the old one with VitaShell. Your saves and the converted game are in
the data folder and are kept; the setup does not run again. (If you installed `KingdomRushVita_icon.vpk`, installing
over it keeps its icon and LiveArea.)
## Controls

- **Touch screen**: works like the mouse (tap towers, buttons, the map).
- **Pinch** on the battlefield or the world map: zoom in and out (the buttons and HUD stay where they are).
  Without touch: hold **Triangle** to zoom in, **Square** to zoom out. **Right stick**: move around the zoomed view.
- **Left stick / D-pad + Cross**: a cursor ring for playing without touch (Cross taps under the ring).
- **Circle**: back / pause. **L / R**: the two powers (L: rain of fire, R: reinforcements).

Optional settings, as small text files in the data folder (create them with VitaShell; restart the game after a
change):

- `controls.txt`, one setting per line:
  - `deadzone 0.25`: stick dead zone (0 to 0.9). Raise it if the view or cursor drifts on its own.
  - `cursor 0`: turn the cursor ring off (Cross and the D-pad no longer move or tap it); `cursor 1` turns it on.
  - `ghosttouch 1`: ignore a touch that stays perfectly still for 1.5 s (for a front screen that registers
    phantom touches). Off by default.
- `menu_scale.txt`, one number: the size of the world-map menus (Hero room, Upgrades, Encyclopedia, Achievements,
  Options). Default `1.4`; try `1.2` to `1.6`. The battle HUD is not affected.

## Performance

The game runs at a locked 30 FPS. It is tested on a Vita at **500 MHz CPU / 222 MHz GPU**. Those clocks are an
overclock you set yourself, **per app**, with a plugin such as PSVshell: start the game, open PSVshell's menu, set
CPU 500 / GPU 222 and save the profile for this game (title ID **KRVT00003**). Overclocking adds heat and may
shorten the hardware's life; it is your choice. Measured on the Vita (waves called every 10-15 s, faster than
normal play):

| | 500 / 222 MHz | standard 333 / 111 MHz |
|---|---|---|
| Stages 6-26, average FPS | 29.0-29.9 | 28.7-29.5 (stages 10 and 19) |
| Slowest 10 s in those battles | 20-29 FPS | 19-22 FPS |
| Stage 13, every spot a top-level tower | 27.6 FPS average | 23.0-23.4 FPS average |

So the standard clocks play fine in most fights and slow down in the biggest ones. The DMR and CapUnlocker plugins
are optional.

## Problems

- The setup says the version is not supported: it is not a 5.x desktop build. Most often this is Steam's current
  6.x build, which is not supported yet (use the GOG version; see "What you need"). Otherwise tell us which version
  it found.
- "Not enough space": free the amount it shows on ux0: and start again.

## Sending a bug report

Copy these files to your PC (VitaShell's FTP or USB mode) and send them with a short description:

1. **What happened**, what you did just before, which stage or screen, and roughly when.
2. **`ux0:data/KingdomRushVita/log.txt`**: the log of the current (or last) run. It starts with the version line
   (`klove-vita 0.1 ...`), your clocks and free memory.
3. **`ux0:data/KingdomRushVita/log.txt.prev`**: the run before it. If the game crashed or froze and you started it
   again, the crash is in this one, so send it too.
4. If the Vita showed an error code (for example C2-12828-1): the code, and any **`ux0:data/*.psp2dmp`** file with
   that time (the Vita's own crash dump).
5. Optional: a screenshot (PS + START) and your PSVshell clocks.

The logs contain no personal data beyond the Vita's free space, memory and clock readings and the game's file names.
Your saves are in `ux0:data/KingdomRushVita/save/`: send them only if asked (they help reproduce a stuck stage).

## Version

The version (for example **0.1**) is on the setup screen, at the top of `log.txt` and in the Vita's app information
(`00.01`). What changed in each version is in `CHANGELOG.md`.

## Licence

The port's own code (the LÖVE-compatible engine, the Vita platform layer, the setup converter and the build
scripts) is free software under the **GNU General Public License, version 3 or (at your option) any later version**:
see `LICENSE`. Copyright (C) 2026 tomshep1647.

This covers only this project's code. Kingdom Rush itself (its code, images, sounds, music, fonts and text) belongs
to Ironhide Game Studio and is not part of this project or its licence; the third-party libraries below keep their
own licences.

## Third-party code in the VPK

The full licence texts are in `THIRD_PARTY_NOTICES.txt` in the package.

- **vitaGL** and **vitaShaRK** (Rinnegatamante), GNU LGPL 3.0, linked statically. Their sources are at
  https://github.com/Rinnegatamante/vitaGL and https://github.com/Rinnegatamante/vitaShaRK. A **relink kit**
  (`KingdomRushVita_relink_<version>.tar.gz`: the port's object files, the other static libraries and the link script)
  is attached to each release, so you can rebuild the app against a modified vitaGL or vitaShaRK.
- **LuaJIT 2.0.5** (MIT), with a PSP2 patch.
- **math-neon** (MIT), **stb_image / stb_image_write / stb_truetype / stb_rect_pack / stb_vorbis** (public domain /
  MIT), **VisualOn vo-aacenc** (Apache 2.0).
- **SceShaccCgExt** (bythos14), GNU LGPL 2.1, linked statically: https://github.com/bythos14/SceShaccCgExt. The same
  relink kit covers it.
- VitaSDK runtime libraries and system stubs.
