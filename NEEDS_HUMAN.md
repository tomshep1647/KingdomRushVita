# Needs the owner (hands on the Vita, or a decision)

Nothing here blocks the PC work. These are needed before T6 (first VPK on the Vita).

1. **libshacccg.suprx** on the Vita (vitaGL compiles the game's GLSL effect shaders at runtime). If it is already
   there from the Bookworm port, nothing to do; otherwise extract it on the console yourself (it cannot be shipped).
2. **vita-agent-use bridge** running and reachable from this PC, as for Bookworm, so I can install, launch, screenshot
   and read logs.
3. **Overclock (500 MHz CPU / 222 MHz GPU)**: the project default, which you set yourself. It adds heat and may shorten
   hardware life. Until you say it is on, I will log the clocks I actually see.
4. **DMR (381 MiB RAM) and CapUnlocker (4th core)**: kernel plugins you install yourself if you want them. I will not
   touch tai config or plugins, or reboot the Vita. Memory is the main risk for this game (see TASKS.md T5), so DMR
   matters here.
5. **Decision, later**: the game's launcher offers "HD" vs "Full HD" image sets. My plan is HD, downscaled further for
   960x544 (T5). Say if you prefer otherwise.
