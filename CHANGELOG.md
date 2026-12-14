# Changelog

Version numbers are MAJOR.MINOR[.PATCH]; the app shows its version on the setup screen and at the top of `log.txt`
(`klove-vita 0.1.1 ...`). The Vita's app information shows 0.1 as `00.01` and 0.1.1 as `00.11`.

## 0.1.2 (early release)

Only the first-launch setup changed; checked on PC, not on a Vita. If your game is already set up, nothing changes.

- Setup, experimental: an empty `try_any_version.txt` in the data folder lets the setup try a version it does not
  support (such as Steam's 6.4.46), with an on-screen warning. Untested: see the README.
- Setup: the log now names the game's version, its script format and how many files of each kind it has (no game
  content), to help with reports. Scripts in a format the port cannot run (LuaJIT 2.1) stop the setup with a message.
- Known: older 4.x desktop builds convert with the opt-in but stop on the first frame (checked on PC with 4.2.22).

## 0.1.1 (early release)

Install it over 0.1 with VitaShell: your saves and the converted game are kept, the setup does not run again.

- Victory screen: the CONTINUE and RESTART buttons show their text again (it was blank).
- World map: the stage popup (tap a stage flag) is 1.4x larger, like the other map menus.
- Battle zoom: the rally-point and tower range circles, the rally flag and the incoming-wave flags stay on their spot
  when you zoom or move the view (they used to drift with the view).
- Setup: if it finds an unsupported version (such as Steam's current 6.x build) it says to use the GOG version.
- README: only the GOG version (5.x) works for now; Steam currently ships 6.4.46, which is not supported yet.
- Known: opening the Victory popup still costs one slow frame (about 0.1 s measured on the Vita at 500/222 MHz).

## 0.1 (early release)

- Battle: the "New towers unlocked" card with two towers (stages 6 and 8) fits the screen; its OK button was
  off-screen with the larger Vita HUD, so the battle could not go on.
- Much smoother big fights: Lua's JIT compiler is switched off on the Vita, where it could never compile anything and
  only wasted time (stage 13 with every spot a top tower: 18 -> 28 FPS average; stages 6-26 now average 29-30 FPS).
- Heaviest fights slightly smoother: about 1 ms per frame back when a frame is already late (+0.1 to +0.8 FPS).
- Licence: the port's own code is GPL 3.0 or later (`LICENSE`, now also in the package). The game stays Ironhide's.
- Zoom without touch: hold Triangle to zoom in and Square to zoom out, on the battlefield and the world map.
- Setup: the last screen's hint about the optional icon/LiveArea VPK no longer runs off both edges of the screen.
- Sleep/resume: after waking the Vita (power button) a battle carries on from where it was instead of jumping ahead.

- Hero room: the close button (X) sits in its round socket (it was drawn beside it, leaving an empty circle).
- Less Lua work per frame on every screen: the menu hover check is reused while the cursor or finger has not moved
  (measured on PC in a busy battle: 5.1% -> 0.9% of Lua time).
- Loading a stage or going back to the map freezes about 0.4 s less than in the earlier test builds: a memory clean-up
  that freed almost nothing now runs only when video memory is nearly full.
- Runs the desktop Kingdom Rush (5.6.12, the GOG version; Steam has since moved to 6.x, not supported yet) from your own `Kingdom Rush.exe`, converted on the Vita on the
  first launch (about 3 minutes at 500 MHz; resumable). No game data is in the VPK.
- 960x544, locked 30 FPS. The game's launcher window is skipped (fixed resolution and frame rate).
- Battle HUD at 1.5x the desktop size; world-map menus (Hero room, Upgrades, Encyclopedia, Achievements, Options) at
  1.4x, adjustable with `menu_scale.txt`.
- Touch controls, pinch zoom on the battlefield and the world map, right stick to move the zoomed view, optional
  button cursor (left stick / D-pad + Cross), L/R for the two powers, Circle for back/pause.
- Music as AAC through the Vita's hardware decoder; sound effects mixed in software.
- Optional icon and LiveArea made from your own copy (`kingdomrush_icon.vpk`, install fresh).
- Known: busy late-game battles may drop below 30 FPS at the standard clocks (about 21 FPS measured on stage 1 at
  333/111 MHz); opening the Victory/Defeat popup and loading a stage each freeze for a moment.
