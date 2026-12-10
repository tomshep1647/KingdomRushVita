# Changelog

Version numbers are MAJOR.MINOR; the app shows its version on the setup screen and at the top of `log.txt`
(`klove-vita 0.1 ...`), and the Vita's app information shows it as `00.01`.

## 0.1 (first tester build)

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
