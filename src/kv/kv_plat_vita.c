/* PS Vita platform layer: vitaGL (GL over sceGxm) at 960x544, SceCtrl as a gamepad, front touch as touch + mouse
 * (like LÖVE on touch devices), SceAudio BGM port at 44.1 kHz stereo pulled by our own thread, time from the process
 * timer. Clocks are never changed here: overclocking is the owner's choice (PSVshell); we only log what we see. */
#include <malloc.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <psp2/audioout.h>
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/touch.h>
#include <vitaGL.h>

#include "kv.h"
#include "kv_event.h"
#include "kv_plat.h"
#include "kv_stick.h"
#include "kv_touchfilter.h"

static void power_watch_start(void);   /* sleep / resume notes (below kv_time) */

#define SCREEN_W 960
#define SCREEN_H 544

/* newlib heap (Lua heap, decoded images, audio PCM). vitaGL then takes the rest of main memory minus ram_keep. */
int _newlib_heap_size_user = 192 * 1024 * 1024;
unsigned int sceUserMainThreadStackSize = 2 * 1024 * 1024;   /* Lua <-> C recursion on the main thread */

/* Heap figure: the break (sbrk(0)) less the heap's start = the most the heap has ever held (newlib never gives
   memory back), which is the peak RAM we report. Not mallinfo(): it walks every free chunk, and on the Vita that took
   90-160 ms each time the 10 s perf line ran, the "hitch every 10 s" in battle (log_d20, 2026-12-10). */
static char *heap_base;
static size_t heap_base_used;
void kv_plat_mem_line(char *buf, size_t n)
{
  char *brk = (char *)sbrk(0);
  if (!heap_base) { struct mallinfo mi = mallinfo(); heap_base = brk; heap_base_used = mi.arena; }   /* once, at boot */
  /* clocks read every time (the owner may overclock mid-game, e.g. with PSVshell) */
  snprintf(buf, n, "heap peak %u KB of %u KB, vitaGL free: vram %u KB ram %u KB phycont %u KB; clocks CPU %d GPU %d "
           "bus %d MHz; battery %d%%%s",
           (unsigned)((brk - heap_base + heap_base_used) / 1024), (unsigned)(_newlib_heap_size_user / 1024),
           (unsigned)(vglMemFree(VGL_MEM_VRAM) / 1024), (unsigned)(vglMemFree(VGL_MEM_RAM) / 1024),
           (unsigned)(vglMemFree(VGL_MEM_PHYCONT) / 1024), scePowerGetArmClockFrequency(),
           scePowerGetGpuClockFrequency(), scePowerGetBusClockFrequency(), scePowerGetBatteryLifePercent(),
           scePowerIsBatteryCharging() ? " charging" : "");
}

/* per-thread CPU time, for the per-core load line: each of our threads registers itself; the kernel counts its run
   time (runClocks, microseconds) and says which core it ran on last */
#define MAX_REG_THREADS 16
static struct { SceUID id; char name[16]; SceKernelSysClock prev_clk; } reg_th[MAX_REG_THREADS];
static volatile int n_reg_th;
static SceUInt64 cpu_line_prev;

void kv_plat_thread_register(const char *name)
{
  int i = __atomic_fetch_add(&n_reg_th, 1, __ATOMIC_SEQ_CST);
  if (i >= MAX_REG_THREADS) return;
  snprintf(reg_th[i].name, sizeof reg_th[i].name, "%s", name);
  reg_th[i].prev_clk = 0;
  __atomic_store_n(&reg_th[i].id, sceKernelGetThreadId(), __ATOMIC_SEQ_CST);
}

void kv_plat_cpu_line(char *buf, size_t n)
{
  SceUInt64 now = sceKernelGetProcessTimeWide();
  double wall = cpu_line_prev ? (double)(now - cpu_line_prev) : 0, core_load[4] = { 0, 0, 0, 0 };
  size_t len = 0;
  int i, cnt = n_reg_th > MAX_REG_THREADS ? MAX_REG_THREADS : n_reg_th;
  buf[0] = 0;
  for (i = 0; i < cnt; i++) {
    SceKernelThreadInfo ti;
    if (!reg_th[i].id) continue;
    memset(&ti, 0, sizeof ti);
    ti.size = sizeof ti;
    if (sceKernelGetThreadInfo(reg_th[i].id, &ti) < 0) { reg_th[i].id = 0; continue; }   /* thread ended */
    if (wall > 0) {
      double pct = (double)(ti.runClocks - reg_th[i].prev_clk) * 100.0 / wall;
      int core = ti.lastExecutedCpuId;
      if (core >= 0 && core < 4) core_load[core] += pct;
      if (len < n) len += snprintf(buf + len, n - len, "%s%s %.0f%% (core %d)", len ? ", " : "", reg_th[i].name, pct, core);
    }
    reg_th[i].prev_clk = ti.runClocks;
  }
  if (wall > 0 && len < n)
    snprintf(buf + len, n - len, "; per core (our threads): %.0f%% %.0f%% %.0f%% %.0f%%", core_load[0], core_load[1],
             core_load[2], core_load[3]);
  cpu_line_prev = now;
}

static int gl_up;
static char title[256] = "Untitled";
static SceUInt64 t0;
static void audio_stop(void);
extern uint32_t vsync_interval;   /* vitaGL: vblanks per flip (what eglSwapInterval sets) */

static SceUID main_tid;   /* the game's (Lua) thread */
int kv_plat_init(void)
{
  t0 = sceKernelGetProcessTimeWide();
  main_tid = sceKernelGetThreadId();
  kv_plat_thread_register("game (Lua+GL)");
  sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
  sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);  kv_log("vita: clocks CPU %d MHz, GPU %d MHz, bus %d MHz (set by the owner, e.g. PSVshell; not changed by us)",
         scePowerGetArmClockFrequency(), scePowerGetGpuClockFrequency(), scePowerGetBusClockFrequency());
  {
    SceKernelFreeMemorySizeInfo fm;
    fm.size = sizeof fm;
    if (sceKernelGetFreeMemorySize(&fm) == 0)
      kv_log("vita: free memory at start: main %d KB, cdram %d KB, phycont %d KB",
             fm.size_user / 1024, fm.size_cdram / 1024, fm.size_phycont / 1024);
  }
  power_watch_start();
  {   /* where would LuaJIT's compiled code land? (diagnostic: ARM traces must be within 32 MB of the VM's code) */
    extern void lj_vm_exit_handler(void);
    void *p = NULL;
    SceUID b = sceKernelAllocMemBlockForVM("kv_jitprobe", 1024 * 1024);
    if (b >= 0 && sceKernelGetMemBlockBase(b, &p) == 0) {
      long d = (long)((char *)p - (char *)(void *)lj_vm_exit_handler);
      kv_log("vita: an executable block lands at %p, the Lua VM's code at %p: %ld MB apart (JIT needs under 16)",
             p, (void *)lj_vm_exit_handler, (d < 0 ? -d : d) >> 20);
    } else kv_log("vita: no executable block (sceKernelAllocMemBlockForVM 0x%08x): no JIT possible", (unsigned)b);
    if (b >= 0) sceKernelFreeMemBlock(b);
  }
  return 1;
}

void kv_plat_quit(void)
{
  audio_stop();
  gl_up = 0;   /* vitaGL has no teardown; the process exits next */
}

/* The Vita screen is always 960x544; the game's requested size is only logged. */
int kv_plat_set_mode(int w, int h, int fullscreen, int vsync, int msaa, int resizable)
{
  (void)fullscreen; (void)msaa; (void)resizable;
  if (!gl_up) {
    SceKernelFreeMemorySizeInfo fm;
    /* leave RAM for the Lua heap, decoded images in flight and audio: vitaGL takes main memory above this threshold */
    int ram_keep = 16 * 1024 * 1024;   /* thread stacks, audio, sce modules */
    const char *e = getenv("KV_VGL_RAM_KEEP_MB");
    if (e) ram_keep = atoi(e) * 1024 * 1024;
    vglSetupGarbageCollector(127, SCE_KERNEL_CPU_MASK_USER_2);
    /* vitaGL's return value means "the resolution had to be lowered" (GL_FALSE = got 960x544), not success/failure */
    /* PHYCONT: 4 MB stay free. vitaGL would otherwise take all of it, and the system's (and vita-agent-use's) screen
       capture buffers are PHYCONT blocks allocated on demand: captures failed at stage "pool" (2026-12-09). */
    if (vglInitWithCustomThreshold(0, SCREEN_W, SCREEN_H, ram_keep, 0, 4 * 1024 * 1024, 0x8C6000 /* vitaGL's CDIALOG default */,
                                   SCE_GXM_MULTISAMPLE_NONE))
      kv_log("vita: vitaGL lowered the display resolution below %dx%d", SCREEN_W, SCREEN_H);
    gl_up = 1;
    fm.size = sizeof fm;
    sceKernelGetFreeMemorySize(&fm);
    kv_log("vita: vitaGL up: vram free %u KB, ram free %u KB, phycont free %u KB; system main %d KB left",
           (unsigned)(vglMemFree(VGL_MEM_VRAM) / 1024), (unsigned)(vglMemFree(VGL_MEM_RAM) / 1024),
           (unsigned)(vglMemFree(VGL_MEM_PHYCONT) / 1024), fm.size_user / 1024);
  }
  (void)vsync;
  /* 30 FPS locked (owner's decision): the display queue flips once every 2 vblanks (60 Hz panel), whatever the
   * game asks for, so the game can never run faster and never tears. */
  vsync_interval = 2;
  kv_log("vita: game asked for %dx%d, screen is %dx%d, frame rate locked to 30 FPS (flip every 2nd vblank)",
         w, h, SCREEN_W, SCREEN_H);
  return 1;
}

int kv_plat_has_window(void) { return gl_up; }
void kv_plat_get_size(int *w, int *h) { *w = SCREEN_W; *h = SCREEN_H; }
void kv_plat_desktop_size(int *w, int *h) { *w = SCREEN_W; *h = SCREEN_H; }
void kv_plat_set_title(const char *t) { snprintf(title, sizeof title, "%s", t); }
const char *kv_plat_get_title(void) { return title; }
void kv_plat_swap(void) { vglSwapBuffers(GL_FALSE); }

double kv_time(void) { return (double)(sceKernelGetProcessTimeWide() - t0) / 1e6; }

/* Sleep (power button) and the PS button: a power callback notes each suspend and resume in the log, and after a
   resume the game's next time step is one normal frame instead of however long the Vita slept (kv_event.c tm_step
   reads kv_resumed), so enemies and wave timers carry on where they were rather than jumping ahead. Nothing else
   changes: the screen, audio and input are the system's to restore. Not yet verified on hardware with a real sleep
   (needs the owner's hands on the power button); the log lines say what happened when it is. */
extern volatile int kv_resumed;   /* kv_event.c */
static int power_cb(int notify_id, int notify_count, int arg, void *common)
{
  (void)notify_id; (void)notify_count; (void)common;
  if (arg & (SCE_POWER_CB_SYSTEM_SUSPEND | SCE_POWER_CB_APP_SUSPEND))
    kv_log("power: %s at %.3f s", arg & SCE_POWER_CB_SYSTEM_SUSPEND ? "going to sleep" : "app suspended", kv_time());
  if (arg & (SCE_POWER_CB_SYSTEM_RESUME | SCE_POWER_CB_APP_RESUME)) {
    kv_resumed = 1;
    kv_log("power: %s at %.3f s (next game time step: one frame)", arg & SCE_POWER_CB_SYSTEM_RESUME ? "woke from sleep" : "app resumed",
           kv_time());
  }
  return 0;
}
static int power_thread(SceSize args, void *argp)
{
  (void)args; (void)argp;
  SceUID cb = sceKernelCreateCallback("kv power", 0, power_cb, NULL);
  if (cb < 0 || scePowerRegisterCallback(cb) < 0) { kv_log("power callback not registered (0x%08x)", (unsigned)cb); return 0; }
  for (;;) sceKernelDelayThreadCB(1000 * 1000);   /* callbacks run here; ~0 CPU */
  return 0;
}
static void power_watch_start(void)
{
  SceUID th = sceKernelCreateThread("kv power", power_thread, 160, 0x4000, 0, 0, NULL);   /* low priority, any core */
  if (th >= 0) sceKernelStartThread(th, 0, NULL);
}
void kv_sleep(double s) { if (s > 0) sceKernelDelayThread((SceUInt)(s * 1e6)); }

/* ------------------------------------------------------------------ input */
static uint32_t prev_buttons;
static int pad_added;
static struct { int id; int down; float x, y; } prev_touch[SCE_TOUCH_MAX_REPORT];
static int prev_ntouch;

static const struct { uint32_t mask; const char *gp; int idx; } btn_map[] = {
  { SCE_CTRL_CROSS, "a", 0 }, { SCE_CTRL_CIRCLE, "b", 1 }, { SCE_CTRL_SQUARE, "x", 2 }, { SCE_CTRL_TRIANGLE, "y", 3 },
  { SCE_CTRL_SELECT, "back", 4 }, { SCE_CTRL_START, "start", 6 }, { SCE_CTRL_LTRIGGER, "leftshoulder", 9 },
  { SCE_CTRL_RTRIGGER, "rightshoulder", 10 }, { SCE_CTRL_UP, "dpup", 11 }, { SCE_CTRL_DOWN, "dpdown", 12 },
  { SCE_CTRL_LEFT, "dpleft", 13 }, { SCE_CTRL_RIGHT, "dpright", 14 },
};

/* Sticks: learned rest + round dead zone (kv_stick.c). controls.txt in the data folder can set "deadzone 0.3" and
   "cursor 0" (no button cursor: left stick / d-pad / Cross do nothing, touch only). */
static KvStick stick_l, stick_r;
static double lsx, lsy, rsx, rsy;           /* filtered, -1..1 */
static int cursor_enabled = 1, sticks_ready;
static double stick_deadzone = 0.25;
static SceUInt64 last_touch_time;           /* the stick cursor waits a moment after the screen was touched */
static KvTouchFilter tfilter;
static int ghost_filter_on = 0, tf_ready;   /* off by default (owner: the ghost touch is hardware); controls.txt ghosttouch 1 */

void kv_plat_controls(const char *path)
{
  FILE *f = fopen(path, "r");
  char k[32];
  double v;
  if (f) {
    while (fscanf(f, "%31s %lf", k, &v) == 2) {
      if (strcmp(k, "deadzone") == 0 && v >= 0.05 && v <= 0.9) stick_deadzone = v;
      else if (strcmp(k, "cursor") == 0) cursor_enabled = v != 0;
      else if (strcmp(k, "ghosttouch") == 0) ghost_filter_on = v != 0;
    }
    fclose(f);
  }
  kv_log("input: stick dead zone %.0f%% (round, rest learned), button cursor %s, ghost-touch filter %s%s",
         stick_deadzone * 100, cursor_enabled ? "on" : "off", ghost_filter_on ? "on" : "off", f ? " (controls.txt)" : "");
}

static void sticks_sample(const SceCtrlData *p)
{
  if (!sticks_ready) {
    kv_stick_init(&stick_l, stick_deadzone); kv_stick_init(&stick_r, stick_deadzone);
    sticks_ready = 1;
    kv_log("input: sticks at rest: left %d,%d right %d,%d (centre 128; over ~19 off is drift the old filter let through)",
           p->lx, p->ly, p->rx, p->ry);
  }
  {
    int rl = stick_l.recal, rr = stick_r.recal;
    kv_stick_update(&stick_l, p->lx, p->ly, p->timeStamp, &lsx, &lsy);
    kv_stick_update(&stick_r, p->rx, p->ry, p->timeStamp, &rsx, &rsy);
    if (stick_l.recal != rl && stick_l.recal <= 20)
      kv_log("input: left stick rests at %.0f,%.0f now (drift, ignored)", stick_l.cx, stick_l.cy);
    if (stick_r.recal != rr && stick_r.recal <= 20)
      kv_log("input: right stick rests at %.0f,%.0f now (drift, ignored)", stick_r.cx, stick_r.cy);
  }
}

/* Input is read from the system's sample buffers (up to 64 samples, ~1 s), not just the newest sample: a quick tap or
   button press that starts and ends inside one long frame (loading stalls reach 800 ms) would otherwise be lost. */
#define KV_INBUF 64
static SceCtrlData pad_buf[KV_INBUF];
static SceTouchData touch_buf[KV_INBUF];
static uint64_t last_pad_ts, last_touch_ts;

static void pad_sample(const SceCtrlData *p);
static void touch_sample(const SceTouchData *t);
static void view_controls(SceUInt64 now);

static int by_ts_pad(const void *a, const void *b)
{ uint64_t x = ((const SceCtrlData *)a)->timeStamp, y = ((const SceCtrlData *)b)->timeStamp; return x < y ? -1 : x > y; }
static int by_ts_touch(const void *a, const void *b)
{ uint64_t x = ((const SceTouchData *)a)->timeStamp, y = ((const SceTouchData *)b)->timeStamp; return x < y ? -1 : x > y; }

void kv_plat_pump(void)
{
  int n, k;
  static SceUInt64 last_tick;
  SceUInt64 now = sceKernelGetProcessTimeWide();
  /* keep the screen on and the Vita out of auto-suspend while the game runs (a game has no idle state: the screen
     went off mid-run on 2026-12-09 and stopped screen capture and touch input of the test bridge) */
  if (now - last_tick > 1000000) {
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_OLED_OFF);
    last_tick = now;
  }
  if (!pad_added) { kv_joy_add(0, "PS Vita", "vita-builtin-pad", 1, 4, 15, 0); pad_added = 1; }
  n = sceCtrlPeekBufferPositive(0, pad_buf, KV_INBUF);
  if (n > 0) {
    qsort(pad_buf, n, sizeof pad_buf[0], by_ts_pad);
    for (k = 0; k < n; k++)
      if (pad_buf[k].timeStamp > last_pad_ts || last_pad_ts == 0) { pad_sample(&pad_buf[k]); last_pad_ts = pad_buf[k].timeStamp; }
  }
  n = sceTouchPeek(SCE_TOUCH_PORT_FRONT, touch_buf, KV_INBUF);
  if (n > 0) {
    qsort(touch_buf, n, sizeof touch_buf[0], by_ts_touch);
    for (k = 0; k < n; k++)
      if (touch_buf[k].timeStamp > last_touch_ts || last_touch_ts == 0) { touch_sample(&touch_buf[k]); last_touch_ts = touch_buf[k].timeStamp; }
  }
  view_controls(now);
}

/* Right stick: pans a zoomed battlefield (the front-screen pinch is in gesture_sample). */
static void view_controls(SceUInt64 now)
{
  static SceUInt64 prev;
  double dt = prev ? (now - prev) / 1e6 : 0;
  prev = now;
  if (dt > 0.1) dt = 0.1;
  /* right stick: pan, up to a screen width per second (filtered values from the last pad sample) */
  if (rsx != 0 || rsy != 0) kv_view_pan(-rsx * 960 * dt, -rsy * 960 * dt);
}

/* Button cursor: the left stick / d-pad move a ring (drawn by kv_gfx), Cross taps under it (a mouse click, like a
   finger), Circle is the game's Escape (back / pause). Those buttons are the cursor's, so the game gets no gamepad events
   for them. The ring hides after 4 s unused or when the screen is touched. At the edge of a zoomed view it pans. */
#define CURSOR_BTNS (SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_UP | SCE_CTRL_DOWN | SCE_CTRL_LEFT | SCE_CTRL_RIGHT | \
                     SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER)
static double cur_x = 480, cur_y = 272;
static int cur_on;
static SceUInt64 cur_last_use, cur_prev_ts;

static void cursor_sample(const SceCtrlData *p, uint32_t pressed, uint32_t released)
{
  double dt = cur_prev_ts ? (p->timeStamp - cur_prev_ts) / 1e6 : 0, sx = lsx, sy = lsy, vx, vy, m;
  cur_prev_ts = p->timeStamp;
  if (dt > 0.1) dt = 0.1;
  if (!cursor_enabled) {   /* touch only: Circle stays the game's Escape, L / R the power buttons */
    sx = sy = 0;
    pressed &= ~(uint32_t)(SCE_CTRL_CROSS | SCE_CTRL_UP | SCE_CTRL_DOWN | SCE_CTRL_LEFT | SCE_CTRL_RIGHT);
    released &= ~(uint32_t)SCE_CTRL_CROSS;
  } else if (!cur_on) {
    /* the ring only comes out for a deliberate push (half tilt) or the d-pad, and not within 1.5 s of a touch */
    int dpad = (p->buttons & (SCE_CTRL_UP | SCE_CTRL_DOWN | SCE_CTRL_LEFT | SCE_CTRL_RIGHT)) != 0;
    int recent_touch = last_touch_time && sceKernelGetProcessTimeWide() - last_touch_time < 1500000;
    if (recent_touch || (!dpad && sqrt(sx * sx + sy * sy) < 0.5)) sx = sy = 0;
  }
  if (cursor_enabled) {
    if (p->buttons & SCE_CTRL_LEFT) sx = -0.6;
    if (p->buttons & SCE_CTRL_RIGHT) sx = 0.6;
    if (p->buttons & SCE_CTRL_UP) sy = -0.6;
    if (p->buttons & SCE_CTRL_DOWN) sy = 0.6;
  }
  m = sqrt(sx * sx + sy * sy);
  if (m > 0) {   /* speed grows with the tilt: fine aiming near the centre, ~700 px/s at full tilt */
    double speed = 700 * m * m, ox = cur_x, oy = cur_y, z, vxv, vyv;
    vx = sx / m * speed * dt; vy = sy / m * speed * dt;
    cur_x += vx; cur_y += vy;
    kv_view_get(&z, &vxv, &vyv);
    if (z > 1) {   /* push against the edge of a zoomed view: pan it */
      double px = cur_x < 0 ? cur_x : cur_x > 959 ? cur_x - 959 : 0, py = cur_y < 0 ? cur_y : cur_y > 543 ? cur_y - 543 : 0;
      if (px || py) kv_view_pan(-px, -py);
    }
    cur_x = KV_CLAMP(cur_x, 0, 959); cur_y = KV_CLAMP(cur_y, 0, 543);
    cur_on = 1; cur_last_use = p->timeStamp;
    if (cur_x != ox || cur_y != oy) kv_in_mouse_move(cur_x, cur_y, cur_x - ox, cur_y - oy, 0);
  }
  if (pressed & SCE_CTRL_CROSS) { cur_on = 1; cur_last_use = p->timeStamp; kv_in_mouse_button(cur_x, cur_y, 1, 1, 0); }
  if (released & SCE_CTRL_CROSS) { cur_last_use = p->timeStamp; kv_in_mouse_button(cur_x, cur_y, 1, 0, 0); }
  /* L / R: the battle HUD's two power buttons (Rain of Fire, reinforcements), bottom-left at the 1.4 UI scale; then aim
     with the ring and drop with Cross. Outside a battle that spot is empty map/menu art, so a stray press does nothing. */
  /* measured on PC: (138,518)/(185,518) at HUD scale 0.71, (207,508)/(278,508) at 1.06 -> (195 s, 544 - 35 s), (261 s, ...) */
  if (pressed & SCE_CTRL_LTRIGGER) { kv_in_tap_game(195 * kv_hud_scale, 544 - 35 * kv_hud_scale); cur_on = 1; cur_last_use = p->timeStamp; }
  if (pressed & SCE_CTRL_RTRIGGER) { kv_in_tap_game(261 * kv_hud_scale, 544 - 35 * kv_hud_scale); cur_on = 1; cur_last_use = p->timeStamp; }
  if (pressed & SCE_CTRL_CIRCLE) kv_in_key("escape", "escape", 1, 0);
  if (released & SCE_CTRL_CIRCLE) kv_in_key("escape", "escape", 0, 0);
  /* Triangle / Square held: zoom in / out (2x per second) on the battlefield or world map, the same view a pinch
     moves, so the zoom needs no touch. Around the ring when it is out, else the screen centre. */
  if (kv_view_enabled() && dt > 0 && (p->buttons & (SCE_CTRL_TRIANGLE | SCE_CTRL_SQUARE))) {
    double f = pow(2.0, dt * ((p->buttons & SCE_CTRL_TRIANGLE) ? 1 : -1));
    if ((p->buttons & SCE_CTRL_TRIANGLE) && (p->buttons & SCE_CTRL_SQUARE)) f = 1;
    if (f != 1) kv_view_zoom_at(f, cur_on ? cur_x : 480, cur_on ? cur_y : 272);
  }
  if (cur_on &&!(p->buttons & SCE_CTRL_CROSS) && p->timeStamp - cur_last_use > 4000000) cur_on = 0;
  kv_pad_cursor_set(cur_on, cur_x, cur_y);
}

static void pad_sample(const SceCtrlData *p)
{
  SceCtrlData pad = *p;
  size_t i;
  {
    uint32_t ch = pad.buttons ^ prev_buttons;
    sticks_sample(&pad);
    cursor_sample(&pad, ch & pad.buttons, ch & prev_buttons);
    for (i = 0; i < sizeof btn_map / sizeof btn_map[0]; i++) {
      if (!(ch & btn_map[i].mask) || (btn_map[i].mask & CURSOR_BTNS)) continue;
      int down = (pad.buttons & btn_map[i].mask) != 0;
      kv_joy_button(0, btn_map[i].idx, down);
      kv_joy_gp_button(0, btn_map[i].gp, down);
    }
    prev_buttons = pad.buttons;
    {   /* only on change: a resting stick sends no events */
      static double last_rx = 0, last_ry = 0;
      if (rsx != last_rx) { kv_joy_gp_axis(0, "rightx", rsx); last_rx = rsx; }
      if (rsy != last_ry) { kv_joy_gp_axis(0, "righty", rsy); last_ry = rsy; }
    }
  }
}

/* Zoom gestures on the front screen, only while a battle has the zoom on (kv_view_enabled): a second finger starts a
   pinch (zoom around the fingers, and pan with them); one finger dragged more than 16 px while zoomed in pans. Either
   way the game's touch so far is cancelled (released far off-screen, so nothing is clicked) and the game gets no
   touches until every finger is up. A plain tap is passed through untouched. */
static int gest, gest_n;   /* gest: 0 none, 1 pinch, 2 one-finger pan */
static float gest_x[2], gest_y[2], tap_x0, tap_y0;

static void cancel_game_touches(void)
{
  int j;
  for (j = 0; j < prev_ntouch; j++) kv_in_touch(prev_touch[j].id + 1, -10000, -10000, 0, 0, 1, 2);
  if (prev_ntouch > 0) kv_in_mouse_button(-10000, -10000, 1, 0, 1);
  prev_ntouch = 0;
}

static int gesture_sample(const SceTouchData *td)
{
  int n = (int)td->reportNum, i, m;
  float x[2], y[2];
  double z, vx, vy;
  m = n > 2 ? 2 : n;
  for (i = 0; i < m; i++) { x[i] = td->report[i].x / 2.0f; y[i] = td->report[i].y / 2.0f; }
  if (!gest) {
    if (!kv_view_enabled()) return 0;
    kv_view_get(&z, &vx, &vy);
    if (n >= 2) gest = 1;
    else if (n == 1 && z > 1 && prev_ntouch == 1 && prev_touch[0].id == td->report[0].id &&
             hypot(x[0] - tap_x0, y[0] - tap_y0) > 16) gest = 2;
    if (!gest) return 0;
    cancel_game_touches();
    if (gest == 2) { x[0] = (float)tap_x0; y[0] = (float)tap_y0; }   /* pan from where the finger went down */
  } else if (n == 0) {
    gest = 0; gest_n = 0;
    return 1;
  } else if (m == 2 && gest_n == 2) {
    double d0 = hypot(gest_x[1] - gest_x[0], gest_y[1] - gest_y[0]), d1 = hypot(x[1] - x[0], y[1] - y[0]);
    double mx = (x[0] + x[1]) / 2, my = (y[0] + y[1]) / 2;
    kv_view_pan(mx - (gest_x[0] + gest_x[1]) / 2, my - (gest_y[0] + gest_y[1]) / 2);
    if (d0 > 30 && d1 > 30) kv_view_zoom_at(d1 / d0, mx, my);
  } else if (m == 1 && gest_n == 1) {
    kv_view_pan(x[0] - gest_x[0], y[0] - gest_y[0]);
  }
  for (i = 0; i < m; i++) { gest_x[i] = x[i]; gest_y[i] = y[i]; }
  gest_n = m;
  return 1;
}

static void touch_sample_filtered(const SceTouchData *t);

/* Ghost touches (kv_touchfilter.c): removed before anything else sees the touch list. */
static void touch_sample(const SceTouchData *t)
{
  SceTouchData td = *t;
  KvTouchPt in[KV_TF_MAX], out[KV_TF_MAX];
  KvTfOut o;
  int n = (int)td.reportNum, k, j, nout;
  static int logged_start, ghost_lines;
  if (!tf_ready) { kv_tf_init(&tfilter, ghost_filter_on); tf_ready = 1; }
  if (n > KV_TF_MAX) n = KV_TF_MAX;
  if (!logged_start) {   /* what the panel reports at boot, before anyone touches it */
    char line[200] = "";
    for (k = 0; k < n; k++) snprintf(line + strlen(line), sizeof line - strlen(line), " (%d,%d)", td.report[k].x / 2, td.report[k].y / 2);
    kv_log("input: front touch at startup: %d report(s)%s; ghost-touch filter %s", n, line, ghost_filter_on ? "on" : "off");
    logged_start = 1;
  }
  for (k = 0; k < n; k++) { in[k].id = td.report[k].id; in[k].x = td.report[k].x / 2.0f; in[k].y = td.report[k].y / 2.0f; }
  nout = kv_tf_filter(&tfilter, in, n, td.timeStamp, out, &o);
  for (k = 0; k < o.nnew_ghosts && ghost_lines < 20; k++, ghost_lines++)
    kv_log("input: ghost touch at %.0f,%.0f (unmoved 1.5 s, nothing pressing there?): ignored, %d found so far",
           o.new_ghosts[k].x, o.new_ghosts[k].y, tfilter.ghosts_found);
  for (k = 0; k < o.ncancel; k++)   /* a ghost the game already has: its release goes off-screen, nothing is clicked */
    for (j = 0; j < prev_ntouch; j++)
      if (prev_touch[j].id == o.cancel_ids[k]) { prev_touch[j].x = -10000; prev_touch[j].y = -10000; }
  for (k = 0; k < nout; k++) {
    td.report[k].id = (uint8_t)out[k].id;
    td.report[k].x = (uint16_t)(out[k].x * 2); td.report[k].y = (uint16_t)(out[k].y * 2);
  }
  td.reportNum = (uint8_t)nout;
  touch_sample_filtered(&td);
  for (k = 0; k < o.ntaps; k++) {   /* a quick real tap on a ghost spot, held back until it lifted */
    float x = o.taps[k].x, y = o.taps[k].y;
    last_touch_time = sceKernelGetProcessTimeWide();
    kv_in_touch(o.taps[k].id + 1, x, y, 0, 0, 1, 0);
    kv_in_touch(o.taps[k].id + 1, x, y, 0, 0, 1, 2);
    if (prev_ntouch == 0) { kv_in_mouse_move(x, y, 0, 0, 1); kv_in_mouse_button(x, y, 1, 1, 1); kv_in_mouse_button(x, y, 1, 0, 1); }
  }
}

static void touch_sample_filtered(const SceTouchData *t)
{
  const SceTouchData td = *t;
  int k, j;
  if (td.reportNum > 0) last_touch_time = sceKernelGetProcessTimeWide();
  if (gesture_sample(&td)) return;
  /* front touch: panel is 1920x1088 -> 960x544. First finger also drives the mouse (LÖVE does the same on phones). */
  {
    int n = (int)td.reportNum;
    if (n == 1 && prev_ntouch == 0) { tap_x0 = td.report[0].x / 2.0f; tap_y0 = td.report[0].y / 2.0f; }
    for (k = 0; k < n; k++) {
      float x = td.report[k].x / 2.0f, y = td.report[k].y / 2.0f;
      int found = -1;
      for (j = 0; j < prev_ntouch; j++) if (prev_touch[j].id == td.report[k].id) found = j;
      if (found < 0) {
        if (cur_on) { cur_on = 0; kv_pad_cursor_set(0, cur_x, cur_y); }   /* a finger: the button cursor steps aside */
        kv_in_touch(td.report[k].id + 1, x, y, 0, 0, 1, 0);
        if (k == 0) { kv_in_mouse_move(x, y, 0, 0, 1); kv_in_mouse_button(x, y, 1, 1, 1); }
      } else if (prev_touch[found].x != x || prev_touch[found].y != y) {
        kv_in_touch(td.report[k].id + 1, x, y, x - prev_touch[found].x, y - prev_touch[found].y, 1, 1);
        if (k == 0) kv_in_mouse_move(x, y, x - prev_touch[found].x, y - prev_touch[found].y, 1);
      }
    }
    for (j = 0; j < prev_ntouch; j++) {
      int still = 0;
      for (k = 0; k < n; k++) if (td.report[k].id == prev_touch[j].id) still = 1;
      if (!still) {
        kv_in_touch(prev_touch[j].id + 1, prev_touch[j].x, prev_touch[j].y, 0, 0, 1, 2);
        if (j == 0) kv_in_mouse_button(prev_touch[j].x, prev_touch[j].y, 1, 0, 1);
      }
    }
    prev_ntouch = n > SCE_TOUCH_MAX_REPORT ? SCE_TOUCH_MAX_REPORT : n;
    for (k = 0; k < prev_ntouch; k++) {
      prev_touch[k].id = td.report[k].id;
      prev_touch[k].x = td.report[k].x / 2.0f;
      prev_touch[k].y = td.report[k].y / 2.0f;
    }
  }
}

void kv_plat_mouse_visible(int on) { (void)on; }
void kv_plat_mouse_set_pos(int x, int y) { (void)x; (void)y; }
void kv_plat_mouse_relative(int on) { (void)on; }
void kv_plat_mouse_grab(int on) { (void)on; }
int kv_plat_show_message(const char *t, const char *msg) { kv_log("message box: %s: %s", t, msg); return 1; }

/* ------------------------------------------------------------------ audio */
#define AUDIO_GRAIN 1024
static pthread_mutex_t audio_mu = PTHREAD_MUTEX_INITIALIZER;
static void (*mix_fn)(int16_t *, int);
static int audio_port = -1;
static volatile int audio_run;
static SceUID audio_thid;

static int audio_thread(SceSize args, void *argp)
{
  static int16_t buf[2][AUDIO_GRAIN * 2];
  int cur = 0;
  kv_plat_thread_register("audio mixer");
  SceUInt64 worst = 0, cpu0 = kv_plat_thread_cpu_us(), st0 = 0;
  uint32_t und0 = 0;
  int n = 0;
  (void)args; (void)argp;
  kv_audio_stats(&st0, &und0);
  while (audio_run) {
    SceUInt64 a = sceKernelGetProcessTimeWide(), d;
    pthread_mutex_lock(&audio_mu);
    mix_fn(buf[cur], AUDIO_GRAIN);
    pthread_mutex_unlock(&audio_mu);
    d = sceKernelGetProcessTimeWide() - a;
    if (d > worst) worst = d;
    if (++n == 1300) {   /* ~30 s of audio: CPU time (not wall time) of the mixer and of the music streamer */
      SceUInt64 cpu1 = kv_plat_thread_cpu_us(), st1;
      uint32_t und1;
      double frames30 = n * (double)AUDIO_GRAIN / 44100.0 * 30.0;   /* 30 FPS frames in this period */
      double mix_ms, st_ms;
      kv_audio_stats(&st1, &und1);
      mix_ms = (double)(cpu1 - cpu0) / frames30 / 1000.0;
      st_ms = (double)(st1 - st0) / frames30 / 1000.0;
      kv_log("%saudio: %.2f ms CPU per frame at 30 FPS (mixer %.2f + music decode %.2f), budget 1 ms; worst mix %.2f ms "
             "of a %.1f ms grain; %u underruns", mix_ms + st_ms > 1.0 ? "[CPU-bound] audio over budget: " : "",
             mix_ms + st_ms, mix_ms, st_ms, worst / 1000.0, AUDIO_GRAIN * 1000.0 / 44100.0, und1 - und0);
      n = 0; worst = 0; cpu0 = cpu1; st0 = st1; und0 = und1;
    }
    sceAudioOutOutput(audio_port, buf[cur]);
    cur ^= 1;
  }
  return 0;
}

int kv_plat_audio_open(int rate, void (*mix)(int16_t *out, int frames))
{
  if (getenv("KV_NOAUDIO")) return 0;
  audio_port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, AUDIO_GRAIN, rate, SCE_AUDIO_OUT_MODE_STEREO);
  if (audio_port < 0) { kv_log("vita: sceAudioOutOpenPort failed 0x%08x", audio_port); return 0; }
  mix_fn = mix;
  audio_run = 1;
  /* core 3 if CapUnlocker made it available to us, else core 2 (the main thread runs on core 0) */
  audio_thid = sceKernelCreateThread("kv_audio", audio_thread, 64, 64 * 1024, 0, SCE_KERNEL_CPU_MASK_USER_2, NULL);
  if (audio_thid < 0) { kv_log("vita: audio thread failed 0x%08x", audio_thid); return 0; }
  sceKernelStartThread(audio_thid, 0, NULL);
  kv_log("vita: audio port %d open, %d Hz stereo, grain %d", audio_port, rate, AUDIO_GRAIN);
  return 1;
}

static void audio_stop(void)
{
  if (audio_thid > 0) {
    audio_run = 0;
    sceKernelWaitThreadEnd(audio_thid, NULL, NULL);
    sceKernelDeleteThread(audio_thid);
    audio_thid = 0;
  }
  if (audio_port >= 0) sceAudioOutReleasePort(audio_port);
  audio_port = -1;
}

void kv_plat_audio_lock(void)
{
  if (pthread_mutex_trylock(&audio_mu) == 0) return;
  if (sceKernelGetThreadId() == main_tid) {   /* the game's thread waits for the mixer: count it */
    double t0 = kv_time();
    pthread_mutex_lock(&audio_mu);
    kv_prof[KV_PROF_AUDIOWAIT] += kv_time() - t0;
  } else pthread_mutex_lock(&audio_mu);
}
void kv_plat_audio_unlock(void) { pthread_mutex_unlock(&audio_mu); }
const char *kv_plat_os(void) { return "Windows"; }
int kv_plat_cpu_count(void) { return 4; }
size_t kv_plat_vram_free(void) { return vglMemFree(VGL_MEM_VRAM); }
uint64_t kv_plat_thread_cpu_us(void)
{
  SceKernelThreadInfo info;
  memset(&info, 0, sizeof info);
  info.size = sizeof info;
  if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) < 0) return 0;
  return (uint64_t)info.runClocks;                       /* run time in microseconds */
}
