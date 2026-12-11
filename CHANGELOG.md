# Changelog

Version numbers are MAJOR.MINOR; the app shows its version on the setup screen and at the top of `log.txt`
(`klove-vita 0.1 ...`), and the Vita's app information shows it as `00.01`.

## 0.1 (early release)

- Battle: the "New towers unlocked" card with two towers (stages 6 and 8) fits the screen; its OK button was
  off-screen with the larger Vita HUD, so the battle could not go on.
- Much smoother big fights: Lua's JIT compiler is switched off on the Vita, where it could never compile anything and
  only wasted time (stage 13 with every spot a top tower: 18 -> 28 FPS average; stages 6-26 now average 29-30 FPS).
- Heaviest fights slightly smoother: about 1 ms per frame back when a frame is already late (+0.1 to +0.8 FPS).
- Names: the files are `KingdomRushVita_0.1.zip` / `KingdomRushVita.vpk`, the home-screen bubble is "Kingdom Rush
  Vita" and the data folder is `ux0:data/KingdomRushVita`. A `ux0:data/kingdomrush_tester` folder from the first
  upload is renamed automatically on the next launch, keeping the converted game and saves.
- Licence: the port's own code is GPL 3.0 or later (`LICENSE`, now also in the package). The game stays Ironhide's.
- Zoom without touch: hold Triangle to zoom in and Square to zoom out, on the battlefield and the world map.
- Setup: the last screen's hint about the optional icon/LiveArea VPK no longer runs off both edges of the screen.
- Sleep/resume: after waking the Vita the game should carry on from where it was instead of jumping ahead (not yet
  tested with a real sleep: please report how it goes).

- Hero room: the close button (X) sits in its round socket (it was drawn beside it, leaving an empty circle).
- Less Lua work per frame on every screen: the menu hover check is reused while the cursor or finger has not moved
  (measured on PC in a busy battle: 5.1% -> 0.9% of Lua time).
- Loading a stage or going back to the map freezes about 0.4 s less than in the earlier test builds: a memory clean-up
  that freed almost nothing now runs only when video memory is nearly full.
- Runs the desktop Kingdom Rush (5.6.12, GOG or Steam) from your own `Kingdom Rush.exe`, converted on the Vita on the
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
