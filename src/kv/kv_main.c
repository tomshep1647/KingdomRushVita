/* klove-vita entry point: boots the game like LÖVE 0.10.2 (conf.lua, window, main.lua, love.run, love.errhand) and
 * carries a small test harness (timed screenshots, scripted input, quit-after) used by `make shots` on PC.
 *
 * usage: klove [GAMEDIR] [--quit-after S] [--shots DIR] [--shot-every S] [--script FILE] [--log FILE] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "kv.h"
#include <luajit.h>   /* LUAJIT_VERSION_NUM: the 2.1 build reads overlay21 */
#include "kv_event.h"
#include "kv_plat.h"
extern int kv_late_skip;     /* kv_event.c tm_sleep */
extern long kv_late_skipped;
static int gfxprof_call(lua_State *L)   /* gfxprof: a timed love.graphics C function (upvalue 1: the real one) */
{
  lua_CFunction f = (lua_CFunction)lua_touserdata(L, lua_upvalueindex(1));
  double t0 = kv_time();
  int r = f(L);
  kv_prof[KV_PROF_GFXC] += kv_time() - t0;
  kv_prof[KV_PROF_GFXN] += 1;
  return r;
}

uint8_t *kv_gfx_read_screen(int *w, int *h);
int kv_write_png(const char *path, int w, int h, const uint8_t *rgba);
void kv_fs_set_save_root(const char *dir);

/* ------------------------------------------------------------------ harness */
static double quit_after = -1, shot_every = -1, next_shot = -1, t_start;
static char shot_dir[512];
static int shot_n, frame_n;
static double luaprof_from, luaprof_to;  /* KV_LUAPROF time window (PC) */
static int luaprof_state = -1;
typedef struct { double at; char op[16]; double x, y; char arg[64]; int done; } Step;
static Step *steps;
static int nsteps;
static int shot_pending;
static char shot_name[96];
static double frame_t_prev, frame_worst, frame_sum;
static int frame_cnt;
static lua_State *main_L;
long kv_gfx_texmem(void);

static void load_script(const char *path)
{
  FILE *f = fopen(path, "r");
  char line[256];
  if (!f) { kv_log("script %s not found", path); return; }
  while (fgets(line, sizeof line, f)) {
    Step s;
    memset(&s, 0, sizeof s);
    if (line[0] == '#' || line[0] == '\n') continue;
    if (sscanf(line, "%lf %15s", &s.at, s.op) < 2) continue;
    if (strcmp(s.op, "click") == 0 || strcmp(s.op, "move") == 0 || strncmp(s.op, "touch", 5) == 0) sscanf(line, "%*f %*s %lf %lf", &s.x, &s.y);
    else sscanf(line, "%*f %*s %63s", s.arg);
    steps = (Step *)realloc(steps, (size_t)(nsteps + 1) * sizeof *steps);
    steps[nsteps++] = s;
  }
  fclose(f);
  kv_log("script %s: %d steps", path, nsteps);
}

static void take_shot(const char *name)
{
  int w, h;
  uint8_t *px;
  char path[700];
  if (!shot_dir[0]) return;
  px = kv_gfx_read_screen(&w, &h);
  if (name && name[0]) snprintf(path, sizeof path, "%s/%s.png", shot_dir, name);
  else snprintf(path, sizeof path, "%s/shot_%03d.png", shot_dir, shot_n++);
  if (kv_write_png(path, w, h, px)) kv_log("screenshot %s (%dx%d, t=%.1fs, frame %d)", path, w, h, kv_time() - t_start, frame_n);
  free(px);
}

/* __kv_shot(name): a screenshot of the next frame into the shots folder (test-only pre.lua; needs --shots on PC) */
static int lua_shot(lua_State *L)
{
  snprintf(shot_name, sizeof shot_name, "%s", luaL_optstring(L, 1, "shot"));
  shot_pending = 1;
  return 0;
}

void kv_main_before_present(void)
{
  double now = kv_time() - t_start;
  if (shot_pending) { take_shot(shot_name); shot_pending = 0; }
  if (shot_every > 0 && now >= next_shot) { take_shot(NULL); next_shot = now + shot_every; }
}

void kv_main_after_present(void)
{
  double now = kv_time(), el = now - t_start, dt;
  int i;
  frame_n++;
#ifndef __vita__
  static int zoom_was_on;
  if (kv_view_enabled() != zoom_was_on && (zoom_was_on = kv_view_enabled()) && getenv("KV_ZOOM")) {
    /* PC test of the battle zoom: KV_ZOOM=z,vx,vy, set when a battle turns the zoom on */
    double z = 1, vx = 0, vy = 0;
    sscanf(getenv("KV_ZOOM"), "%lf,%lf,%lf", &z, &vx, &vy);
    kv_view_set(z, vx, vy);
    kv_view_get(&z, &vx, &vy);
    kv_log("view zoom %.2fx at %.0f,%.0f (KV_ZOOM)", z, vx, vy);
  }
  {   /* PC test of zoom/pan changes during a battle: KV_ZOOM_STEPS="t:z,vx,vy;t:z,vx,vy" (t = seconds after the
         battle turned the zoom on) */
    static double t_on;
    static int next_step;
    const char *steps = getenv("KV_ZOOM_STEPS");
    if (!kv_view_enabled()) { t_on = 0; next_step = 0; }
    else if (steps) {
      const char *p = steps;
      int k;
      if (t_on == 0) t_on = now;
      for (k = 0; p && k < next_step; k++) { p = strchr(p, ';'); if (p) p++; }
      if (p && *p) {
        double t, z, vx, vy;
        if (sscanf(p, "%lf:%lf,%lf,%lf", &t, &z, &vx, &vy) == 4 && now - t_on >= t) {
          kv_view_set(z, vx, vy);
          kv_view_get(&z, &vx, &vy);
          kv_log("view zoom %.2fx at %.0f,%.0f (KV_ZOOM_STEPS, %.1f s)", z, vx, vy, now - t_on);
          next_step++;
        }
      }
    }
  }
  if (frame_n == 2 && getenv("KV_CURSOR")) {   /* PC look at the button cursor ring: KV_CURSOR=x,y */
    double x = 480, y = 272;
    sscanf(getenv("KV_CURSOR"), "%lf,%lf", &x, &y);
    kv_pad_cursor_set(1, x, y);
  }
#endif
  if (frame_t_prev > 0) {
    static double prof_prev[KV_PROF_COUNT], last_hitch_log;
    static int lua_kb_prev;
    int lua_kb = main_L ? lua_gc(main_L, LUA_GCCOUNT, 0) : 0;
    dt = now - frame_t_prev;
    /* a single long frame: where it went (the 300-frame averages hide it). The game runs collectgarbage("step") once
       a frame outside update/draw, so a GC step shows as "other", and a Lua memory drop marks a sweep. */
    static double hitch_s = 0.05;   /* over 50 ms = at least one 30 fps frame lost (log lines are cheap since the writer thread) */
#ifndef __vita__
    if (frame_n == 2 && getenv("KV_HITCH_MS")) hitch_s = atof(getenv("KV_HITCH_MS")) / 1000;   /* PC: a lower bar */
#endif
    if (dt > hitch_s && now - last_hitch_log > 0.2 && el > 5) {
      double d[KV_PROF_COUNT];
      int k;
      for (k = 0; k < KV_PROF_COUNT; k++) d[k] = (kv_prof[k] - prof_prev[k]) * 1000;
      {
        double other = dt * 1000 - d[KV_PROF_UPDATE] - d[KV_PROF_DRAW] - d[KV_PROF_SWAP] - d[KV_PROF_SLEEP];
        const char *tag = d[KV_PROF_UPDATE] >= other && d[KV_PROF_UPDATE] >= d[KV_PROF_DRAW] ? "[CPU-bound] hitch in game logic (love.update)"
                        : d[KV_PROF_DRAW] >= other ? "[CPU-bound] hitch in love.draw"
                        : "[CPU-bound] hitch outside update/draw (GC step, events, loading)";
        kv_log("%s: frame %.0f ms = update %.0f, draw %.0f (GL submit %.0f), swap %.0f, sleep %.0f, other %.0f "
               "(of it game's collectgarbage %.0f; new glyphs %.0f, new canvases %.0f, new images %.0f, canvas switches %.0f); "
               "Lua memory %d -> %d KB", tag,
               dt * 1000, d[KV_PROF_UPDATE], d[KV_PROF_DRAW], d[KV_PROF_SUBMIT], d[KV_PROF_SWAP], d[KV_PROF_SLEEP], other,
               d[KV_PROF_GC], d[KV_PROF_GLYPH], d[KV_PROF_CANVAS], d[KV_PROF_IMAGE], d[KV_PROF_SETCANVAS], lua_kb_prev, lua_kb);
      }
      last_hitch_log = now;
    }
    memcpy(prof_prev, kv_prof, sizeof prof_prev);
    lua_kb_prev = lua_kb;
    frame_sum += dt; frame_cnt++;
    if (dt > frame_worst) frame_worst = dt;
    if (frame_cnt == 300) {
      double perf_t0 = kv_time();
      char mem[256];
      kv_plat_mem_line(mem, sizeof mem);
      kv_log("perf: %d frames, avg %.1f ms (%.1f fps), worst %.1f ms; lua %d KB, textures %ld KB; %s", frame_cnt,
             frame_sum / frame_cnt * 1000, frame_cnt / frame_sum, frame_worst * 1000,
             main_L ? lua_gc(main_L, LUA_GCCOUNT, 0) : 0, kv_gfx_texmem() / 1024, mem);
      if (frame_worst > 0.1) kv_log("[CPU-bound] main-thread stall: worst frame %.0f ms in the last 300", frame_worst * 1000);
      {
        char cpu[512];
        kv_plat_cpu_line(cpu, sizeof cpu);
        if (cpu[0]) kv_log("cpu load (%% of one core, last 300 frames): %s", cpu);
        kv_box_count_line(cpu, sizeof cpu);
        kv_log("%s", cpu);
      }
      {   /* where the frame went (ms per frame, averaged) and what bounds it */
        double n = frame_cnt, up = kv_prof[KV_PROF_UPDATE] / n * 1000, dr = kv_prof[KV_PROF_DRAW] / n * 1000;
        double sub = kv_prof[KV_PROF_SUBMIT] / n * 1000, sw = kv_prof[KV_PROF_SWAP] / n * 1000;
        double aw = kv_prof[KV_PROF_AUDIOWAIT] / n * 1000, fr = frame_sum / n * 1000;
        double sl = kv_prof[KV_PROF_SLEEP] / n * 1000;
        double other = fr - up - dr - sw - sl;
        const char *tag = "";
        if (fr > 34.5) {   /* missed 30 FPS: name the biggest part */
          if (up >= dr - sub && up >= sub && up >= sw) tag = "[CPU-bound] game logic (Lua love.update) on the main thread: ";
          else if (dr - sub >= sub && dr - sub >= sw) tag = "[CPU-bound] draw-list building (Lua love.draw) on the main thread: ";
          else if (sub >= sw) tag = "[CPU-bound] GL submit (vitaGL draw calls) on the main thread: ";
          else tag = "[GPU-bound] swap waited for the GPU (fill rate / overdraw): ";
        }
        kv_log("%sframe split, ms per frame: update %.1f, draw %.1f (of it GL submit %.1f), swap+vsync %.1f, "
               "game's sleep %.1f, audio-lock wait %.2f, other %.1f (of it game's collectgarbage %.1f); particles %.1f ms "
               "(%.0f drawn); %.0f draw calls, %.0f vertices per frame; late sleeps skipped %ld", tag, up, dr, sub, sw, sl, aw, other,
               kv_prof[KV_PROF_GC] / n * 1000,
               kv_prof[KV_PROF_PARTICLES] / n * 1000, kv_prof[KV_PROF_NPART] / n, kv_prof[KV_PROF_DRAWS] / n, kv_prof[KV_PROF_VERTS] / n,
               kv_late_skipped);
        kv_late_skipped = 0;
        if (kv_prof[KV_PROF_GFXN] > 0)
          kv_log("gfxprof: our love.graphics C code %.2f ms per frame in %.0f calls (%.2f us per call), of draw %.1f ms "
                 "(the rest of draw is the game's Lua; GL submit %.2f ms is inside the C share)",
                 kv_prof[KV_PROF_GFXC] / n * 1000, kv_prof[KV_PROF_GFXN] / n,
                 kv_prof[KV_PROF_GFXC] / kv_prof[KV_PROF_GFXN] * 1e6, dr, sub);
        memset(kv_prof, 0, sizeof kv_prof);
        memset(prof_prev, 0, sizeof prof_prev);
      }
      frame_sum = 0; frame_cnt = 0; frame_worst = 0;
      {   /* this block's own cost lands in the next frame: say so when it is not negligible */
        double ms = (kv_time() - perf_t0) * 1000;
        if (ms > 3) kv_log("[CPU-bound] these perf lines cost %.1f ms on the main thread (logging overhead)", ms);
      }
    }
  }
  frame_t_prev = now;
  if (main_L && luaprof_to > 0) {   /* the Lua profiler's time window */
    int on = el >= luaprof_from && el < luaprof_to;
    if (on != luaprof_state) {
      lua_pushboolean(main_L, on);
      lua_setglobal(main_L, "__kv_luaprof_on");
      kv_log("lua profiler %s at t=%.1f s", on ? "sampling" : "stopped", el);
      luaprof_state = on;
    }
  }
  for (i = 0; i < nsteps; i++) {
    Step *s = &steps[i];
    if (s->done || el < s->at) continue;
    s->done = 1;
    if (strcmp(s->op, "click") == 0) {
      kv_in_mouse_move(s->x, s->y, 0, 0, 0);
      kv_in_mouse_button(s->x, s->y, 1, 1, 0);
      kv_in_mouse_button(s->x, s->y, 1, 0, 0);
      kv_log("script t=%.1f: click %.0f %.0f", el, s->x, s->y);
    } else if (strcmp(s->op, "move") == 0) {
      kv_in_mouse_move(s->x, s->y, 0, 0, 0);
    } else if (strcmp(s->op, "touchdown") == 0 || strcmp(s->op, "touchup") == 0) {   /* a finger, as the Vita sends it */
      int down = s->op[5] == 'd';
      kv_in_touch(1, s->x, s->y, 0, 0, 1, down ? 0 : 2);
      if (down) kv_in_mouse_move(s->x, s->y, 0, 0, 1);
      kv_in_mouse_button(s->x, s->y, 1, down, 1);
      kv_log("script t=%.1f: %s %.0f %.0f", el, s->op, s->x, s->y);
    } else if (strcmp(s->op, "key") == 0) {
      kv_in_key(s->arg, s->arg, 1, 0);
      kv_in_key(s->arg, s->arg, 0, 0);
      kv_log("script t=%.1f: key %s", el, s->arg);
    } else if (strcmp(s->op, "shot") == 0) {
      snprintf(shot_name, sizeof shot_name, "%s", s->arg);
      shot_pending = 1;
    } else if (strcmp(s->op, "quit") == 0) {
      kv_in_quit();
    }
  }
  if (quit_after > 0 && el >= quit_after) {
    static int sent;
    if (!sent) { kv_log("quit-after %.0fs reached (frame %d)", quit_after, frame_n); kv_in_quit(); sent = 1; }
    else if (el >= quit_after + 5) { kv_log("quit ignored by the game; exiting"); exit(0); }
  }
}

/* ------------------------------------------------------------------ boot (our own Lua, LÖVE 0.10.2 behaviour) */
static const char *boot_lua =
  "local love = love\n"
  "love.handlers = setmetatable({\n"
  "  keypressed = function(b, s, r) if love.keypressed then return love.keypressed(b, s, r) end end,\n"
  "  keyreleased = function(b, s) if love.keyreleased then return love.keyreleased(b, s) end end,\n"
  "  textinput = function(t) if love.textinput then return love.textinput(t) end end,\n"
  "  textedited = function(t, s, l) if love.textedited then return love.textedited(t, s, l) end end,\n"
  "  mousemoved = function(x, y, dx, dy, t) if love.mousemoved then return love.mousemoved(x, y, dx, dy, t) end end,\n"
  "  mousepressed = function(x, y, b, t) if love.mousepressed then return love.mousepressed(x, y, b, t) end end,\n"
  "  mousereleased = function(x, y, b, t) if love.mousereleased then return love.mousereleased(x, y, b, t) end end,\n"
  "  wheelmoved = function(x, y) if love.wheelmoved then return love.wheelmoved(x, y) end end,\n"
  "  touchpressed = function(id, x, y, dx, dy, p) if love.touchpressed then return love.touchpressed(id, x, y, dx, dy, p) end end,\n"
  "  touchreleased = function(id, x, y, dx, dy, p) if love.touchreleased then return love.touchreleased(id, x, y, dx, dy, p) end end,\n"
  "  touchmoved = function(id, x, y, dx, dy, p) if love.touchmoved then return love.touchmoved(id, x, y, dx, dy, p) end end,\n"
  "  joystickpressed = function(j, b) if love.joystickpressed then return love.joystickpressed(j, b) end end,\n"
  "  joystickreleased = function(j, b) if love.joystickreleased then return love.joystickreleased(j, b) end end,\n"
  "  joystickaxis = function(j, a, v) if love.joystickaxis then return love.joystickaxis(j, a, v) end end,\n"
  "  joystickhat = function(j, h, v) if love.joystickhat then return love.joystickhat(j, h, v) end end,\n"
  "  gamepadpressed = function(j, b) if love.gamepadpressed then return love.gamepadpressed(j, b) end end,\n"
  "  gamepadreleased = function(j, b) if love.gamepadreleased then return love.gamepadreleased(j, b) end end,\n"
  "  gamepadaxis = function(j, a, v) if love.gamepadaxis then return love.gamepadaxis(j, a, v) end end,\n"
  "  joystickadded = function(j) if love.joystickadded then return love.joystickadded(j) end end,\n"
  "  joystickremoved = function(j) if love.joystickremoved then return love.joystickremoved(j) end end,\n"
  "  focus = function(f) if love.focus then return love.focus(f) end end,\n"
  "  mousefocus = function(f) if love.mousefocus then return love.mousefocus(f) end end,\n"
  "  visible = function(v) if love.visible then return love.visible(v) end end,\n"
  "  quit = function() return end,\n"
  "  threaderror = function(t, err) if love.threaderror then return love.threaderror(t, err) end end,\n"
  "  resize = function(w, h) if love.resize then return love.resize(w, h) end end,\n"
  "  filedropped = function(f) if love.filedropped then return love.filedropped(f) end end,\n"
  "  directorydropped = function(d) if love.directorydropped then return love.directorydropped(d) end end,\n"
  "  lowmemory = function() if love.lowmemory then love.lowmemory() end collectgarbage() collectgarbage() end,\n"
  "}, { __index = function(t, name) error('Unknown event: ' .. name) end })\n"
  "\n"
  "function love.createhandlers() end\n"
  "\n"
  "local c = {\n"
  "  title = 'Untitled', version = love._version, identity = false, appendidentity = false,\n"
  "  externalstorage = false, accelerometerjoystick = true, gammacorrect = false, console = false,\n"
  "  window = { width = 800, height = 600, x = nil, y = nil, minwidth = 1, minheight = 1, fullscreen = false,\n"
  "    fullscreentype = 'desktop', display = 1, vsync = true, msaa = 0, borderless = false, resizable = false,\n"
  "    centered = true, highdpi = false },\n"
  "  modules = {},\n"
  "}\n"
  "if love.filesystem.isFile('conf.lua') then\n"
  "  local ok, err = pcall(require, 'conf')\n"
  "  if not ok then print('conf.lua: ' .. tostring(err)) end\n"
  "end\n"
  "if love.conf then love.conf(c) end\n"
  "love.filesystem.setIdentity(c.identity or love.filesystem.getIdentity())\n"
  "if c.window then\n"
  "  love.window.setTitle(c.window.title or c.title)\n"
  "  assert(love.window.setMode(c.window.width, c.window.height, c.window), 'Could not set window mode')\n"
  "end\n"
  "\n"
  "if not love.run then\n"
  "  function love.run()\n"
  "    if love.math then love.math.setRandomSeed(os.time()) end\n"
  "    if love.load then love.load(arg) end\n"
  "    if love.timer then love.timer.step() end\n"
  "    local dt = 0\n"
  "    while true do\n"
  "      love.event.pump()\n"
  "      for name, a, b, cc, d, e, f in love.event.poll() do\n"
  "        if name == 'quit' then if not love.quit or not love.quit() then return a end end\n"
  "        love.handlers[name](a, b, cc, d, e, f)\n"
  "      end\n"
  "      love.timer.step(); dt = love.timer.getDelta()\n"
  "      if love.update then love.update(dt) end\n"
  "      love.graphics.clear(love.graphics.getBackgroundColor()); love.graphics.origin()\n"
  "      if love.draw then love.draw() end\n"
  "      love.graphics.present()\n"
  "      love.timer.sleep(0.001)\n"
  "    end\n"
  "  end\n"
  "end\n";

/* Per-frame profile: love.update / love.draw timed by wrappers (draw includes GL submit, which kv_gfx_flush times on
   its own); also says once whether LuaJIT's JIT compiler is on (on the Vita it needs its machine-code memory block). */
double kv_prof[KV_PROF_COUNT];
static int prof_add(lua_State *L)
{
  int slot = (int)luaL_checkinteger(L, 1);
  if (slot >= 0 && slot < KV_PROF_COUNT) kv_prof[slot] += luaL_checknumber(L, 2);
  return 0;
}
static int lua_kvlog(lua_State *L) { kv_log("%s", luaL_checkstring(L, 1)); return 0; }
/* The game's middleclass (an early 4.x) gives every subclass of a subclass a *function* __index: each method lookup
   on a UI object is a Lua call that looks in its class's dict and then calls its parent's wrapper, and so on up to
   the root. The PC profile put that function (middleclass.lua:35) at 25-40% of all Lua time. A subclass's dict already
   holds copies of all its ancestors' methods (middleclass copies them on subclassing and on every later declaration),
   so when the wrapped __index is an ancestor's dict the wrapper can only ever find what the plain dict finds. We
   swap middleclass's internal _createIndexWrapper (an upvalue, found by name) for one that returns the class's own
   dict in exactly that case and calls the original otherwise (a game-declared __index keeps its wrapper). The game's
   files are not changed: this runs on the module it loads. Measured: tools/probe_mc.lua (98 of 99 classes wrapped). */
/* kui hover check: every frame each KWindow's update hit-tests the whole view tree under the mouse (hit_topmost) only
   to send on_enter / on_exit (hover). PC profile, busy stage 5: 5.1% of all Lua time. Inside update the call site is
   always the same (same filter), so the answer for an unchanged mouse position is reused for up to 0.2 s per window;
   presses (on_down etc.) call hit_topmost outside update and are always fresh. Measured: 5.1% -> 0.9%. Off with
   KV_NO_HOVERCACHE / KV_ROOT/no_hovercache.txt. */
static const char *hover_lua =
  "local LOG = __kv_log\n"
  "local orig_require, done = require, false\n"
  "function require(name)\n"
  "  local m = orig_require(name)\n"
  "  if name == 'klove.kui' and not done then\n"
  "    done = true\n"
  "    local KW = rawget(_G, 'KWindow')\n"
  "    local ht, upd = KW and KW.hit_topmost, KW and KW.update\n"
  "    if type(ht) ~= 'function' or type(upd) ~= 'function' then LOG('hover cache: kui not as expected, off') return m end\n"
  "    local in_upd, cache = false, setmetatable({}, { __mode = 'k' })\n"
  "    local clock = love.timer.getTime\n"
  "    KW.update = function(self, dt) in_upd = true; upd(self, dt); in_upd = false end\n"
  "    KW.hit_topmost = function(self, x, y, f)\n"
  "      if not in_upd then return ht(self, x, y, f) end\n"
  "      local now, c = clock(), cache[self]\n"
  "      if c and c[1] == x and c[2] == y and now - c[3] < 0.2 then return c[4] end\n"
  "      local v = ht(self, x, y, f)\n"
  "      if c then c[1], c[2], c[3], c[4] = x, y, now, v else cache[self] = { x, y, now, v } end\n"
  "      return v\n"
  "    end\n"
  "    LOG('hover cache on (kui KWindow hover hit test reused for an unchanged mouse position, 0.2 s)')\n"
  "  end\n"
  "  return m\n"
  "end\n";
static const char *mcfix_lua =
  "local LOG = __kv_log\n"
  "__kv_log = nil\n"
  "local loaders = package.loaders or package.searchers\n"
  "package.preload.middleclass = function(name)\n"
  "  local mod\n"
  "  for i = 2, #loaders do\n"   /* 1 is the preload searcher: skip it */
  "    local f = loaders[i](name)\n"
  "    if type(f) == 'function' then mod = f(name) break end\n"
  "  end\n"
  "  if mod == nil then error('middleclass not found') end\n"
  "  local getup, setup, done, n = debug.getupvalue, debug.setupvalue, {}, 0\n"
  "  local orig, fixed\n"
  "  local function walk(v)\n"
  "    if done[v] then return end\n"
  "    done[v] = true\n"
  "    if type(v) == 'table' then\n"
  "      for _, x in next, v do if type(x) == 'function' or type(x) == 'table' then walk(x) end end\n"
  "      local mt = getmetatable(v)\n"
  "      if type(mt) == 'table' then walk(mt) end\n"
  "    elseif type(v) == 'function' then\n"
  "      for i = 1, 60 do\n"
  "        local un, uv = getup(v, i)\n"
  "        if not un then break end\n"
  "        if un == '_createIndexWrapper' and type(uv) == 'function' then\n"
  "          if not orig then\n"
  "            orig = uv\n"
  "            fixed = function(aClass, f)\n"
  "              if type(f) == 'table' then\n"
  "                local s = aClass.super\n"
  "                while s do\n"
  "                  if rawget(s, '__instanceDict') == f then return aClass.__instanceDict end\n"
  "                  s = s.super\n"
  "                end\n"
  "              end\n"
  "              return orig(aClass, f)\n"
  "            end\n"
  "          end\n"
  "          if uv == orig then setup(v, i, fixed); n = n + 1 end\n"
  "        elseif type(uv) == 'function' or type(uv) == 'table' then walk(uv) end\n"
  "      end\n"
  "    end\n"
  "  end\n"
  "  walk(mod)\n"
  "  LOG(n > 0 and ('middleclass fix: method lookups go straight to the class table (' .. n .. ' references patched)')\n"
  "        or '[CPU-bound] middleclass fix: _createIndexWrapper not found, lookups stay slow')\n"
  "  return mod\n"
  "end\n";

/* Battle zoom. The desktop game draws the battlefield with game.game_scale and game.game_ref_origin (world -> screen
   pixels: sx = x * scale + ox, sy = screen_h - (y * scale + oy)), and its HUD converts taps and places world-anchored
   widgets with the same two values (game_gui g2u / u2g). So zooming = scaling those two each frame from the engine's
   view state (kv_view_*: pinch on the front screen, right stick): the battlefield, the tap mapping and the tower
   menus follow; the HUD (top bar, powers, pause) keeps its size and place. The game's files are not changed: this
   wraps the 'game' module when it is first required. The phone builds have a camera for this; the desktop data does
   not use it. */
double kv_hud_scale = 544.0 / 768;   /* desktop default */

static int lua_view_get(lua_State *L)
{
  double z, x, y;
  kv_view_get(&z, &x, &y);
  lua_pushnumber(L, z); lua_pushnumber(L, x); lua_pushnumber(L, y);
  return 3;
}
static int lua_view_enable(lua_State *L) { kv_view_enable(lua_toboolean(L, 1)); return 0; }

static const char *zoom_lua =
  "local LOG, VGET, VON = __kv_log, __kv_view_get, __kv_view_enable\n"
  "__kv_view_get, __kv_view_enable = nil, nil\n"
  "local loaders = package.loaders or package.searchers\n"
  "package.preload.game = function(name)\n"
  "  local mod\n"
  "  for i = 2, #loaders do\n"
  "    local f = loaders[i](name)\n"
  "    if type(f) == 'function' then mod = f(name) break end\n"
  "  end\n"
  "  if type(mod) ~= 'table' or type(mod.init) ~= 'function' or type(mod.update) ~= 'function' then\n"
  "    LOG('battle zoom: game module not as expected, zoom off') return mod end\n"
  "  local base_s, base_o, applied\n"   /* the game's own values, and what we last set (to see the game change them) */
  "  local function apply(g)\n"
  "    if not base_s then return end\n"
  "    if g.game_scale ~= (applied and applied.s or base_s) or g.game_ref_origin ~= (applied and applied.o or base_o) then\n"
  "      base_s, base_o = g.game_scale, g.game_ref_origin end\n"   /* the game set new ones (resize/restart) */
  "    local z, vx, vy = VGET()\n"
  "    if z == 1 and not applied then return end\n"
  "    if z == 1 then g.game_scale, g.game_ref_origin, applied = base_s, base_o, nil return end\n"
  "    local H = g.screen_h or 544\n"
  /* The game reads origin.y two ways: taps (game_gui u2g) as sy = H - (y * scale + oy), the battlefield drawing as
     sy = (Hw - y) * scale + oy. They agree only for the game's own oy (0 on desktop), so a zoomed origin needs one oy
     for taps and another while the battlefield is drawn (draw_game below). Found on the Vita: towers drawn 25 px
     off from where taps landed. */
  "    local o = { x = z * (base_o.x - vx), y = H - z * H + z * base_o.y + z * vy }\n"
  "    local od = { x = o.x, y = z * (base_o.y - vy) }\n"
  "    g.game_scale, g.game_ref_origin = base_s * z, o\n"
  "    applied = { s = g.game_scale, o = o, od = od }\n"
  "  end\n"
  "  local dg = mod.draw_game\n"
  "  if type(dg) == 'function' then mod.draw_game = function(g, ...)\n"
  "    if not applied or g.game_ref_origin ~= applied.o then return dg(g, ...) end\n"
  "    g.game_ref_origin = applied.od\n"
  "    local ok, e = pcall(dg, g, ...)\n"
  "    g.game_ref_origin = applied.o\n"
  "    if not ok then error(e, 0) end\n"
  "  end end\n"
  "  local init, update, destroy = mod.init, mod.update, mod.destroy\n"
  "  mod.init = function(g, ...)\n"
  "    VON(false); applied = nil\n"
  "    local r = { init(g, ...) }\n"
  "    if type(g.game_scale) == 'number' and type(g.game_ref_origin) == 'table' and not g.camera then\n"
  "      base_s, base_o = g.game_scale, g.game_ref_origin; VON(true)\n"
  "    else LOG('battle zoom: no game_scale/game_ref_origin, zoom off for this battle') end\n"
  "    return unpack(r)\n"
  "  end\n"
  /* HUD widgets anchored to a world point (rally / tower range circles, the rally flag, the incoming-wave flags) are
     placed by the game once, with g2u, when they appear; they stayed at that screen spot while the view was zoomed
     or panned (owner, 2026-12-11). Each frame: if the game moved one, learn its world point (u2g, same transform
     the game used); then put it where that point now is, range circles also sized with the zoom, wave flags kept on
     screen so they can still be tapped. */
  "  local tracked = setmetatable({}, { __mode = 'k' })\n"
  "  local function reanchor(gg, v, z, sc, clamp, W, H)\n"
  "    if type(v) ~= 'table' or type(v.pos) ~= 'table' or type(v.scale) ~= 'table' then return end\n"
  "    if v.hidden then tracked[v] = nil return end\n"
  "    local t = tracked[v]\n"
  "    if not t or v.pos.x ~= t.px or v.pos.y ~= t.py or (sc and (v.scale.x ~= t.wsx or v.scale.y ~= t.wsy)) then\n"
  "      local ok, wx, wy = pcall(gg.u2g, gg, { x = v.pos.x, y = v.pos.y })\n"
  "      if not ok or type(wx) ~= 'number' or type(wy) ~= 'number' then return end\n"
  "      t = { wx = wx, wy = wy, z0 = z, sx = v.scale.x, sy = v.scale.y }\n"
  "      tracked[v] = t\n"
  "    end\n"
  "    local ok, ux, uy = pcall(gg.g2u, gg, { x = t.wx, y = t.wy })\n"
  "    if not ok or type(ux) ~= 'number' or type(uy) ~= 'number' then return end\n"
  "    if clamp and z > 1 then ux =math.max(32, math.min(W - 32, ux)); uy = math.max(64, math.min(H - 64, uy)) end\n"
  "    v.pos.x, v.pos.y, t.px, t.py = ux, uy, ux, uy\n"
  "    if sc then v.scale.x, v.scale.y = t.sx * z / t.z0, t.sy * z / t.z0; t.wsx, t.wsy = v.scale.x, v.scale.y end\n"
  "  end\n"
  "  local function reanchor_all()\n"
  "    local gg = package.loaded.game_gui\n"
  "    if not base_s or type(gg) ~= 'table' or type(gg.g2u) ~= 'function' or type(gg.u2g) ~= 'function' then return end\n"
  "    local z = VGET()\n"
  "    local gs = tonumber(gg.gui_scale) or 1\n"
  "    local W, H = love.graphics.getWidth() / gs, love.graphics.getHeight() / gs\n"
  "    reanchor(gg, rawget(gg, 'rallyrange'), z, true)\n"
  "    reanchor(gg, rawget(gg, 'tower_range'), z, true)\n"
  "    reanchor(gg, rawget(gg, 'tower_range_upgrade'), z, true)\n"
  "    reanchor(gg, rawget(gg, 'rallyflag'), z, false)\n"
  "    local wf = rawget(gg, 'wave_flags')\n"
  "    if type(wf) == 'table' then for _, f in ipairs(wf) do reanchor(gg, f, z, false, true, W, H) end end\n"
  "  end\n"
  "  mod.update = function(g, ...)\n"
  "    apply(g)\n"
  "    local r = { update(g, ...) }\n"
  "    local ok, e = pcall(reanchor_all)\n"
  "    if not ok then LOG('battle zoom: HUD anchors off: ' .. tostring(e)); reanchor_all = function() end end\n"
  "    return unpack(r)\n"
  "  end\n"
  "  local mp, ntap = mod.mousepressed, 0\n"   /* the first taps while zoomed: where they land in the world (check) */
  "  if type(mp) == 'function' then mod.mousepressed = function(g, x, y, ...)\n"
  "    local z, vx, vy = VGET()\n"
  "    if z > 1 and ntap < 12 then ntap = ntap + 1\n"
  "      local gg = package.loaded.game_gui\n"
  "      local wx, wy = '?', '?'\n"
  "      if type(gg) == 'table' and gg.u2g then local ok, a, b = pcall(gg.u2g, gg, { x = x / (gg.gui_scale or 1), y = y / (gg.gui_scale or 1) }) if ok then wx, wy = a, b end end\n"
  "      LOG(string.format('battle zoom: tap %.0f,%.0f at %.2fx (view %.0f,%.0f) -> world %s,%s; scale %.3f origin %.1f,%.1f',\n"
  "        x, y, z, vx, vy, tostring(wx), tostring(wy), g.game_scale or -1, g.game_ref_origin and g.game_ref_origin.x or -1,\n"
  "        g.game_ref_origin and g.game_ref_origin.y or -1)) end\n"
  "    return mp(g, x, y, ...) end end\n"
  "  if type(destroy) == 'function' then\n"
  "    mod.destroy = function(g, ...)\n"
  "      if applied then g.game_scale, g.game_ref_origin = base_s, base_o end\n"
  "      VON(false); base_s, base_o, applied = nil, nil, nil\n"
  "      return destroy(g, ...)\n"
  "    end\n"
  "  end\n"
  "  LOG('battle zoom: installed (pinch on the front screen, right stick pans)')\n"
  "  return mod\n"
  "end\n"
  /* World map: the map is its own view node (screen_map.map_view, a MapView in the screen's window) beside the HUD
     nodes, so scaling and moving that node alone zooms the map; taps on flags go through the view tree. */
  "package.preload.screen_map = function(name)\n"
  "  local mod\n"
  "  for i = 2, #loaders do\n"
  "    local f = loaders[i](name)\n"
  "    if type(f) == 'function' then mod = f(name) break end\n"
  "  end\n"
  "  if type(mod) ~= 'table' or type(mod.init) ~= 'function' or type(mod.update) ~= 'function' then\n"
  "    LOG('map zoom: screen_map module not as expected, zoom off') return mod end\n"
  "  local base, last\n"
  "  local function apply(sm)\n"
  "    local mv, w = sm.map_view, sm.window\n"
  "    if not base or type(mv) ~= 'table' or type(mv.pos) ~= 'table' or type(mv.scale) ~= 'table' or not w or not w.scale then return end\n"
  "    local z, vx, vy = VGET()\n"
  "    if last and z == last[1] and vx == last[2] and vy == last[3] then return end\n"
  "    last = { z, vx, vy }\n"
  "    local ws = w.scale.x ~= 0 and w.scale.x or 1\n"
  "    mv.scale.x, mv.scale.y = base.sx * z, base.sy * z\n"
  "    mv.pos.x, mv.pos.y = z * (base.px - vx / ws), z * (base.py - vy / ws)\n"
  "  end\n"
  "  local init, update, destroy = mod.init, mod.update, mod.destroy\n"
  "  mod.init = function(sm, ...)\n"
  "    VON(false); base, last = nil, nil\n"
  "    local r = { init(sm, ...) }\n"
  "    local mv = sm.map_view\n"
  "    if type(mv) == 'table' and type(mv.pos) == 'table' and type(mv.scale) == 'table' and sm.window and sm.window.scale then\n"
  "      base = { px = mv.pos.x, py = mv.pos.y, sx = mv.scale.x, sy = mv.scale.y }; VON(true)\n"
  "      LOG('map zoom: installed (pinch on the front screen, right stick pans)')\n"
  "    else LOG('map zoom: no map_view node, zoom off') end\n"
  "    return unpack(r)\n"
  "  end\n"
  "  mod.update = function(sm, ...) apply(sm) return update(sm, ...) end\n"
  "  if type(destroy) == 'function' then\n"
  "    mod.destroy = function(sm, ...)\n"
  "      local mv = sm.map_view\n"
  "      if base and type(mv) == 'table' then mv.pos.x, mv.pos.y, mv.scale.x, mv.scale.y = base.px, base.py, base.sx, base.sy end\n"
  "      VON(false); base, last = nil, nil\n"
  "      return destroy(sm, ...)\n"
  "    end\n"
  "  end\n"
  "  return mod\n"
  "end\n";

static const char *prof_lua =
  "local LOG = __kv_log\n"
  "__kv_log = nil\n"
  "local ok, jit = pcall(require, 'jit')\n"
  "if ok and jit then\n"
  "  local st = { jit.status() }\n"
  "  local on = table.remove(st, 1)\n"
  "  LOG(string.format('luajit: %s %s, JIT compiler %s (%s)', jit.version, jit.arch, on and 'ON' or 'OFF', table.concat(st, ' ')))\n"
  "  if not on then LOG('[CPU-bound] luajit: JIT off, all game code runs in the interpreter') end\n"
  "else LOG('luajit: no jit module') end\n"
  "local T, add = love.timer.getTime, __kv_prof_add\n"
  "__kv_prof_add = nil\n"
  "local function wrap(name, slot)\n"
  "  local f = love[name]\n"
  "  if type(f) ~= 'function' then LOG('prof: love.' .. name .. ' not set before love.run, not timed') return end\n"
  "  love[name] = function(...) __kv_phase = name; local t = T(); f(...); add(slot, T() - t); __kv_phase = 'other' end\n"
  "end\n"
  "wrap('update', 0)\n"
  "wrap('draw', 1)\n"
  /* the game's own collectgarbage calls, timed (slot KV_PROF_GC = 10); a call over 20 ms is logged with its caller */
  "do\n"
  "  local cg, getinfo, fmt, GCI = collectgarbage, debug.getinfo, string.format, __kv_gcinfo\n"
  "  __kv_gcinfo = nil\n"
  "  local GCA, atseq = __kv_gcatomic, nil\n"
  "  local GCS = __kv_gcstates\n"
  "  __kv_gcatomic, __kv_gcstates = nil, nil\n"
  "  local SN = { 'pause', 'propagate', 'atomic', 'sweepstring', 'sweep', 'finalize' }\n"
  "  local PAUSE = __kv_gcpause\n"
  "  __kv_gcpause = nil\n"
  "  if PAUSE then cg('setpause', PAUSE) end\n"
  /* Loading runs up to five full collects back to back (sound_db x2, image_db x2, director), 100-250 ms each on the
     Vita (1.6 s of a 4.2 s stage load, log_e20), and image_db up to 7 in one frame. A full collect asked for within
     0.5 s of the last one is deferred, not dropped: all such requests are merged into one collect after the frame is
     drawn (when the game has finished unloading). Dropping them (the first version) left the old stage's textures in
     video memory until our VMEM-low collect ran, 0.4-0.7 s each (log_p20). */
  "  local last_full, deferred, pending = -10, 0, false\n"
  /* Tried 2026-12-10 and dropped: running these full collects incrementally after each frame instead (old screens
     freed a few frames later). The Vita crashed while loading the world map (psp2core-1796908992, log_ldC): old and
     new textures together ran video memory out. Screen changes need the old screen freed at once.
     Also dropped, same day: skipping a full collect that came within 6 s of the last one when the Lua heap had grown
     < 2 MB and >= 16 MB VMEM was free (it skipped 30). The Vita crashed loading the world map after stage 1
     (psp2core-1796910500, log_ldE): 33 MB was free at the skip, but the map load needed the old stage freed. */
  "  local draw = love.draw\n"
  "  if type(draw) == 'function' then love.draw = function(...)\n"
  "    draw(...)\n"
  "    if pending and T() - last_full >= 0.5 then\n"
  "      pending = false\n"
  "      local t = T(); cg('collect'); last_full = T(); add(10, last_full - t)\n"
  "      LOG(fmt('GC: %d deferred full collect requests run as one after the frame: %.0f ms', deferred, (last_full - t) * 1000))\n"
  "      deferred = 0\n"
  "    end\n"
  "  end end\n"
  "  collectgarbage = function(opt, arg)\n"
  "    local t = T()\n"
  "    if (opt == nil or opt == 'collect') and (t - last_full < 0.5 or pending) then\n"
  "      pending, deferred = true, deferred + 1\n"
  "      return 0\n"
  "    end\n"
  /* The game sets pause 100 (main_utils.lua): a new cycle starts as soon as the last one ends, with the threshold at
     the live size, so the first collectgarbage("step") of each cycle owes the whole garbage of the last cycle as GC
     debt and runs the complete mark phase in one call (Vita, log_d21: ~15000 propagate steps, 27-45 ms, every ~9 s on
     the map, every ~20 s in battle: a dropped frame each time). With pause 200 the cycle starts when the heap has grown
     to twice the live size and the debt stays small, so marking is spread over frames as intended. Costs Lua heap:
     ~2x the live size (~14 -> ~28 MB at most) of the 192 MB. KV_GCPAUSE (PC) / gcpause.txt overrides. */
  "    if opt == 'setpause' and PAUSE and arg ~= PAUSE then\n"
  "      LOG(fmt('GC: game asked for collectgarbage(setpause, %s); using %d (spreads the mark phase over frames)', tostring(arg), PAUSE))\n"
  "      arg = PAUSE\n"
  "    elseif opt == 'setpause' or opt == 'setstepmul' or opt == 'stop' or opt == 'restart' then local i = getinfo(2, 'Sl')\n"
  "      LOG(fmt('GC: game sets collectgarbage(%s, %s) from %s:%s', tostring(opt), tostring(arg), i and i.short_src or '?', i and i.currentline or '?')) end\n"
  "    local s0 = GCI and GCI()\n"
  "    local st0 = GCS and GCS()\n"
  "    local a, b = cg(opt, arg)\n"
  "    local d = T() - t\n"
  "    if opt == nil or opt == 'collect' then last_full = T() end\n"
  "    add(10, d)\n"
  "    if d > (__kv_gcstall_s or 0.02) then local i = getinfo(2, 'Sl')\n"
  "      local ph = ''\n"
  "      if GCI then local s1, ns, kb, debt, mul, pause = GCI() ph = fmt(' (collector %s -> %s; %d strings, %d KB, debt %d KB, stepmul %d, pause %d)', s0, s1, ns, kb, debt, mul, pause) end\n"
  "      if GCA then local q, at, a1, a2, a3, a4, a5, nw, nga, nud = GCA()\n"
  "        if q and q ~= atseq then atseq = q\n"
  "          ph = ph .. fmt('; last atomic phase %.1f ms = remark %.1f, weak+roots %.1f (%d weak), grayagain %.1f (%d objects), userdata %.1f (%d), clearweak %.1f',\n"
  "            at, a1, a2, nw, a3, nga, a4, nud, a5) end end\n"
  "      if st0 then local st1, parts = GCS(), {}\n"
  "        for k = 1, 6 do local ms, n = st1[k * 2 - 1] - st0[k * 2 - 1], st1[k * 2] - st0[k * 2]\n"
  "          if n > 0 then parts[#parts + 1] = fmt('%s %.1f ms/%d', SN[k], ms, n) end end\n"
  "        ph = ph .. '; in this call: ' .. table.concat(parts, ', ') end\n"
  "      LOG(fmt('[CPU-bound] GC stall: collectgarbage(%s) took %.0f ms, called from %s:%s%s', tostring(opt or 'collect'), d * 1000,\n"
  "        i and i.short_src or '?', i and i.currentline or '?', ph)) end\n"
  "    return a, b\n"
  "  end\n"
  "end\n"
  "if __kv_probe then\n"   /* PC: run one of our Lua files once, __kv_probe_at seconds in (tools/probe_*.lua) */
  "  local path, at, u = __kv_probe, __kv_probe_at, love.update\n"
  "  love.update = function(...) u(...); if path and T() >= at then local p = path; path = nil\n"
  "    local ok, e = pcall(dofile, p); LOG('probe ' .. p .. ': ' .. (ok and 'done' or tostring(e))) end end\n"
  "end\n"
  /* Lua sampling profiler (off unless __kv_luaprof_every is set): every N VM instructions, credit the running
     function (self) and each distinct function on the stack (inclusive), per phase. Count hooks only fire in the
     interpreter, so it is run with the JIT off: the split is of interpreted work (JIT loops are over-weighted). */
  "if __kv_jitv then\n"   /* PC: LuaJIT's trace log (which loops compile, which abort and why) */
  "  local ok, v = pcall(require, 'jit.v')\n"
  "  if ok then v.on(__kv_jitv); LOG('jit.v trace log to ' .. __kv_jitv) else LOG('jit.v not found: ' .. tostring(v)) end\n"
  "end\n"
  "local every = __kv_luaprof_every\n"
  "if every then\n"
  "  local getinfo, self, incl, n = debug.getinfo, {}, {}, 0\n"
  "  local function key(i) return i.short_src .. ':' .. i.linedefined .. (i.name and (' ' .. i.name) or '') end\n"
  "  debug.sethook(function()\n"
  "    if not __kv_luaprof_on then return end\n"
  "    local ph = __kv_phase or 'other'\n"
  "    local i = getinfo(2, 'Sn')\n"
  "    if not i then return end\n"
  "    n = n + 1\n"
  "    local k = ph .. ' ' .. key(i)\n"
  "    self[k] = (self[k] or 0) + 1\n"
  "    local seen = {}\n"
  "    for lv = 2, 40 do\n"
  "      local j = getinfo(lv, 'Sn')\n"
  "      if not j then break end\n"
  "      local kk = ph .. ' ' .. key(j)\n"
  "      if not seen[kk] then seen[kk] = true; incl[kk] = (incl[kk] or 0) + 1 end\n"
  "    end\n"
  "  end, '', every)\n"
  "  __kv_luaprof_dump = function(path)\n"
  "    local f = io.open(path, 'w')\n"
  "    if not f then return end\n"
  "    local function top(t, title)\n"
  "      local a = {}\n"
  "      for k, v in pairs(t) do a[#a + 1] = { k, v } end\n"
  "      table.sort(a, function(x, y) return x[2] > y[2] end)\n"
  "      f:write(string.format('== %s (of %d samples)\\n', title, n))\n"
  "      for i = 1, math.min(#a, 60) do f:write(string.format('%6.2f%%  %s\\n', a[i][2] * 100 / n, a[i][1])) end\n"
  "    end\n"
  "    top(self, 'self'); top(incl, 'inclusive')\n"
  "    f:close()\n"
  "    LOG('lua profile: ' .. n .. ' samples written to ' .. path)\n"
  "  end\n"
  "  LOG('lua profiler on: a sample every ' .. every .. ' VM instructions (JIT off while profiling)')\n"
  "  if jit then jit.off(); jit.flush() end\n"
  "end\n";

static int traceback(lua_State *L)
{
  const char *msg = lua_tostring(L, 1);
  lua_getglobal(L, "debug");
  lua_getfield(L, -1, "traceback");
  lua_pushstring(L, msg ? msg : "(error object is not a string)");
  lua_pushinteger(L, 2);
  lua_call(L, 2, 1);
  return 1;
}

static int run_protected(lua_State *L, const char *what)
{
  int base = lua_gettop(L);   /* function on top */
  lua_pushcfunction(L, traceback);
  lua_insert(L, base);
  if (lua_pcall(L, 0, 1, base) != 0) {
    kv_log("%sLua error in %s: %s", kv_err_tag(lua_tostring(L, -1)), what, lua_tostring(L, -1));
    lua_remove(L, base);
    return 0;
  }
  lua_remove(L, base);
  return 1;
}

#ifdef __vita__
#ifndef KV_ROOT_DIR   /* the tester-package test build uses its own folder (mk/vita.mk, vita-tester) */
#define KV_ROOT_DIR "ux0:data/kingdomrush"
#endif
#define KV_ROOT KV_ROOT_DIR
#endif

int main(int argc, char **argv)
{
#ifdef __vita__
  const char *game = KV_ROOT "/game.zip";
  const char *log = KV_ROOT "/log.txt";
#else
  const char *game = "build/game";
  const char *log = "build/klove.log";
#endif
  int i, ok = 1;
  lua_State *L;
#ifdef __vita__
  static char game_zip[256];
#ifdef KV_ROOT_OLD_DIR
  /* The release build's data folder was renamed (0.1 early release: ux0:data/kingdomrush_tester -> KingdomRushVita).
     A player set up under the old name keeps the converted game and saves: the old folder is renamed once, here,
     before anything opens a file in it. */
  int migrated = 0;
  {
    struct stat st;
    if (stat(KV_ROOT, &st) != 0 && stat(KV_ROOT_OLD_DIR, &st) == 0) migrated = rename(KV_ROOT_OLD_DIR, KV_ROOT) == 0 ? 1 : -1;
  }
#endif
  kv_fs_set_save_root(KV_ROOT "/save");
  snprintf(shot_dir, sizeof shot_dir, "%s", "");
  {   /* data.txt names the current game zip (zips are named by content hash, so new data is a new file, never an overwrite) */
    FILE *df = fopen(KV_ROOT "/data.txt", "r");
    char name[128] = "";
    if (df) {
      if (fgets(name, sizeof name, df)) name[strcspn(name, "\r\n")] = 0;
      fclose(df);
    }
    if (name[0]) { snprintf(game_zip, sizeof game_zip, KV_ROOT "/%s", name); game = game_zip; }
  }
#endif
  for (i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--quit-after") == 0 && i + 1 < argc) quit_after = atof(argv[++i]);
    else if (strcmp(argv[i], "--shots") == 0 && i + 1 < argc) snprintf(shot_dir, sizeof shot_dir, "%s", argv[++i]);
    else if (strcmp(argv[i], "--shot-every") == 0 && i + 1 < argc) shot_every = atof(argv[++i]);
    else if (strcmp(argv[i], "--script") == 0 && i + 1 < argc) load_script(argv[++i]);
    else if (strcmp(argv[i], "--log") == 0 && i + 1 < argc) log = argv[++i];
    else if (strcmp(argv[i], "--save") == 0 && i + 1 < argc) kv_fs_set_save_root(argv[++i]);
    else if (argv[i][0] != '-') game = argv[i];
  }
  kv_log_open(log);
#ifdef KV_ROOT_OLD_DIR
  if (migrated == 1) kv_log("data folder: moved %s to %s (saves and converted game kept)", KV_ROOT_OLD_DIR, KV_ROOT);
  if (migrated == -1) kv_log("data folder: could not rename %s to %s; starting with the new folder", KV_ROOT_OLD_DIR, KV_ROOT);
#endif
#ifdef __vita__
  {   /* optional scripted input on the device: same format as tests/*.script */
    FILE *sf = fopen(KV_ROOT "/script.txt", "r");
    if (sf) { fclose(sf); load_script(KV_ROOT "/script.txt"); }
  }
#endif
#ifndef KV_VERSION
#define KV_VERSION "dev"
#endif
  kv_log("klove-vita %s (LOVE 0.10.2 API) starting, game %s", KV_VERSION, game);
  if (!kv_plat_init()) return 1;
#ifdef __vita__
  kv_plat_controls(KV_ROOT "/controls.txt");
#endif
  {   /* tester-package setup benchmark (kv_bench.c): runs instead of the game when its file list exists */
    void kv_bench_run(const char *dir, int nt);
#ifdef __vita__
    FILE *bf = fopen(KV_ROOT "/bench/run.txt", "r");
    if (bf) { fclose(bf); kv_bench_run(KV_ROOT "/bench", 3); kv_log_flush(); kv_plat_quit(); return 0; }
#else
    if (getenv("KV_BENCH")) { kv_bench_run(getenv("KV_BENCH"), 3); kv_log_flush(); kv_plat_quit(); return 0; }
#endif
  }
  {   /* tester package: with no data.txt, the first launch converts the tester's own exe (kv_setup.c) */
    int kv_setup_run(const char *root);
#ifdef __vita__
    if (!game_zip[0]) {
      if (!kv_setup_run(KV_ROOT)) { kv_log_flush(); kv_plat_quit(); return 0; }
      game = KV_ROOT "/game";
    }
#else
    if (getenv("KV_SETUP")) {   /* PC test: KV_SETUP=DIR holding "Kingdom Rush.exe"; writes DIR/game, then runs it */
      static char g[600];
      if (!kv_setup_run(getenv("KV_SETUP"))) { kv_log_flush(); kv_plat_quit(); return 0; }
      snprintf(g, sizeof g, "%s/game", getenv("KV_SETUP"));
      game = g;
    }
#endif
  }
  kv_fs_set_source(game);
#ifdef __vita__
#ifndef LUAJIT_VERSION_NUM
#error "LUAJIT_VERSION_NUM missing: the LuaJIT 2.1 build would not find its bytecode (overlay21)"
#endif
#if LUAJIT_VERSION_NUM >= 20100
  kv_fs_set_overlay(KV_ROOT "/overlay21");   /* the game's bytecode converted for LuaJIT 2.1 (tools/lj20to21.py) */
#endif
  kv_fs_set_overlay(KV_ROOT "/overlay");   /* data updates as loose files (scripts/vita_data_upload.sh) */
#else
  if (getenv("KV_OVERLAY21")) kv_fs_set_overlay(getenv("KV_OVERLAY21"));
  if (getenv("KV_OVERLAY")) kv_fs_set_overlay(getenv("KV_OVERLAY"));
#endif
  t_start = kv_time();
  next_shot = shot_every > 0 ? shot_every : -1;

  L = luaL_newstate();
  if (!L) { kv_log("[RAM-bound] luaL_newstate failed: no memory for the Lua state"); return 1; }
  main_L = L;
  kv_open_love(L, 1);
  /* arg table: arg[0] = the program, like the fused exe */
  lua_newtable(L);
  lua_pushstring(L, argv[0]);
  lua_rawseti(L, -2, 0);
  lua_setglobal(L, "arg");

  if (luaL_loadbuffer(L, boot_lua, strlen(boot_lua), "=[klove boot]") != 0 || !run_protected(L, "boot")) ok = 0;
  int hud_ref_set = 0;   /* the larger Vita HUD is on (gui_ref below): the card fit after it depends on it */
  {   /* experiment (off unless set): HUD size. The game sizes its HUD by GUI_REF_W x GUI_REF_H (1024x768 on desktop,
         480x320 on phones; at 544 lines the desktop HUD is drawn at 0.71x). KV_GUI_REF=WxH (PC env, or the first line
         of KV_ROOT/gui_ref.txt on the Vita) replaces the game's values when constants.lua sets them. */
    char ref[64] = "";
#ifdef __vita__
    FILE *gf;
    snprintf(ref, sizeof ref, "683x512");   /* default: HUD at 1.5x the desktop size (The owner, 2026-12-10); the file overrides */
    gf = fopen(KV_ROOT "/gui_ref.txt", "r");
    if (gf) { if (fgets(ref, sizeof ref, gf)) ref[strcspn(ref, "\r\n")] = 0; fclose(gf); }
#else
    if (getenv("KV_GUI_REF")) snprintf(ref, sizeof ref, "%s", getenv("KV_GUI_REF"));
#endif
    int rw, rh;
    if (ok && sscanf(ref, "%dx%d", &rw, &rh) == 2 && rw > 0 && rh > 0) {
      char code[512];
      snprintf(code, sizeof code,
               "local W, H = %d, %d\n"
               "setmetatable(_G, { __newindex = function(t, k, v)\n"
               "  if k == 'GUI_REF_W' then v = W elseif k == 'GUI_REF_H' then v = H end\n"
               "  rawset(t, k, v) end })\n", rw, rh);
      if (luaL_loadbuffer(L, code, strlen(code), "=[klove gui_ref]") == 0 && run_protected(L, "gui_ref")) {
        kv_hud_scale = 544.0 / rh;
        hud_ref_set = 1;
        kv_log("HUD reference size set to %dx%d (game default 1024x768): HUD drawn at %.2fx", rw, rh, 544.0 / rh);
      }
    }
  }
  if (ok && hud_ref_set) {   /* Battle notification card ("New towers unlocked"): laid out 640x568 for the desktop HUD
         (768 lines). With the larger Vita HUD (512 lines) a card with two towers is taller than the screen: its banner
         and OK button were off-screen, so the player could not close it (stages 6 and 8; PC repro at KV_GUI_REF=683x512,
         2026-12-11). While it is shown, shrink it (never grow) so everything from the banner to the OK button fits the
         screen with a small margin, centred. Cards that already fit are left as the game draws them. */
    static const char fit_lua[] =
      "local LOG = __kv_log\n"
      "__kv_log = nil\n"
      "local orig_require, done = require, false\n"
      "local function fit(nv, win)\n"
      "  if nv.hidden or type(nv.children) ~= 'table' or type(nv.pos) ~= 'table' or type(nv.scale) ~= 'table' then return end\n"
      "  local y0, y1 = math.huge, -math.huge\n"
      "  for _, c in ipairs(nv.children) do\n"
      "    if not c.hidden and type(c.pos) == 'table' and type(c.size) == 'table' then\n"
      "      local ay = type(c.anchor) == 'table' and c.anchor.y or 0\n"
      "      y0 = math.min(y0, c.pos.y - ay); y1 = math.max(y1, c.pos.y - ay + c.size.y)\n"
      "    end\n"
      "  end\n"
      "  if y1 <= y0 then return end\n"
      "  local W = (type(win) == 'table' and type(win.scale) == 'table' and win.scale.y) or 1\n"
      "  local H = love.graphics.getHeight() / W            -- screen height in HUD units\n"
      "  local ay = type(nv.anchor) == 'table' and nv.anchor.y or 0\n"
      "  local s = math.min(1, (H - 16 / W) / (y1 - y0))\n"
      "  if s >= 0.999 or nv.scale.y < s then return end      -- fits already, or the game is still popping it in\n"
      "  nv.scale.x, nv.scale.y = s, s\n"
      "  nv.pos.y = H / 2 - ((y0 + y1) / 2 - ay) * s\n"
      "  if not nv.__kv_fit_logged then nv.__kv_fit_logged = true\n"
      "    LOG(string.format('notification card fitted to the screen: %.2fx (content %.0f HUD units, screen %.0f)', s, y1 - y0, H)) end\n"
      "end\n"
      "function require(name)\n"
      "  local m = orig_require(name)\n"
      "  if name == 'game_gui' and type(m) == 'table' and not done and type(m.init) == 'function' then\n"
      "    done = true\n"
      "    local init = m.init\n"
      "    m.init = function(...)\n"
      "      local r = { init(...) }\n"
      "      local nv = rawget(m, 'notiview')\n"
      "      if type(nv) == 'table' and type(nv.update) == 'function' then\n"
      "        local up = nv.update\n"
      "        nv.update = function(self, ...) local u = { up(self, ...) } fit(self, rawget(m, 'window')) return unpack(u) end\n"
      "      else LOG('notification card fit: notiview not found') end\n"
      "      return unpack(r)\n"
      "    end\n"
      "  end\n"
      "  return m\n"
      "end\n";
    lua_pushcfunction(L, lua_kvlog);
    lua_setglobal(L, "__kv_log");
    if (luaL_loadbuffer(L, fit_lua, strlen(fit_lua), "=[klove card fit]") != 0 || !run_protected(L, "card fit"))
      kv_log("notification card fit not installed: %s", lua_tostring(L, -1));
    lua_pop(L, 1);   /* the chunk's result, or the error */
  }
  {   /* Map-screen menus (Hero room, Upgrades, Encyclopedia, Achievements, map Options, difficulty): the map screen is
         laid out for 1920x1080, so at 544 lines they are drawn at 0.50x. Each menu is a full-screen layer under the
         map's root view; scale that layer by S around the screen centre (panel and contents share the pivot, the map
         itself is untouched). Default 1.4 (The owner, 2026-12-10); KV_ROOT/menu_scale.txt (Vita) or KV_MENU_SCALE (PC). */
    double ms = 1.4;
#ifdef __vita__
    FILE *mf = fopen(KV_ROOT "/menu_scale.txt", "r");
    if (mf) { if (fscanf(mf, "%lf", &ms) != 1) ms = 1.4; fclose(mf); }
#else
    if (getenv("KV_MENU_SCALE")) ms = atof(getenv("KV_MENU_SCALE"));
#endif
    if (ms < 0.5 || ms > 2.5) ms = 1.4;
    if (ok && ms != 1.0) {
      char code[4800];
      snprintf(code, sizeof code,
               "local S = %.3f\n"
               "local LOG = __kv_log\n"
               "__kv_log = nil\n"
               "local NAMES = { 'hero_room', 'upgrades', 'encyclopedia', 'achievements', 'option_panel', 'difficulty_view' }\n"
               "local orig_require, done = require, false\n"
               "function require(name)\n"
               "  local m = orig_require(name)\n"
               "  if name == 'screen_map' and type(m) == 'table' and not done and type(m.init) == 'function' then\n"
               "    done = true\n"
               "    local init = m.init\n"
               "    m.init = function(self, ...)\n"
               "      local r = { init(self, ...) }\n"
               "      local n = 0\n"
               "      for _, k in ipairs(NAMES) do\n"
               "        local v = rawget(self, k)\n"
               "        if type(v) == 'table' and type(v.scale) == 'table' and type(v.pos) == 'table' and type(v.size) == 'table' then\n"
               "          v.scale.x, v.scale.y = S, S\n"
               "          v.pos.x, v.pos.y = v.size.x / 2 * (1 - S), v.size.y / 2 * (1 - S)\n"
               "          n = n + 1\n"
               "        end\n"
               "      end\n"
               "      LOG(string.format('map menus at %%.2fx (%%d of %%d found)', S, n, #NAMES))\n"
               /* Hero room close button: the template places it for the fullhd panel art (920x752, ratio 1.22); the
                  ipad art we load (619x535, ratio 1.16) is drawn at the same height, so its frame ends ~55 units
                  short and the X sat beside its round socket (the "white circle"). Move it into the socket. */
               "      local function find(nd, id, d)\n"
               "        if type(nd) ~= 'table' or d > 6 then return nil end\n"
               "        if nd.id == id then return nd end\n"
               "        for _, c in ipairs(nd.children or {}) do local f = find(c, id, d + 1) if f then return f end end\n"
               "      end\n"
               "      local cb = find(rawget(self, 'hero_room'), 'close_button', 0)\n"
               "      if cb and type(cb.pos) == 'table' and cb.pos.x == 886 then cb.pos.x, cb.pos.y = 828, cb.pos.y - 3\n"
               "        LOG('hero room close button moved into its socket') end\n"
               "      return unpack(r)\n"
               "    end\n"
               /* Stage popup (LevelSelectView / EndlessLevelSelectView): made on each tap on a stage flag and kept as
                  screen_map.level_select, so it is scaled when it appears, around its own centre, once it is at
                  rest (scale 1: any pop-in tween has ended). Owner, 2026-12-11: it was smaller than the other menus. */
               "    local update = m.update\n"
               "    if type(update) == 'function' then\n"
               "      m.update = function(self, ...)\n"
               "        local v = rawget(self, 'level_select')\n"
               "        if type(v) == 'table' and type(v.scale) == 'table' and type(v.pos) == 'table' and type(v.size) == 'table'\n"
               "           and v.scale.x == 1 and v.scale.y == 1 then\n"
               "          local ax, ay = 0, 0\n"
               "          if type(v.anchor) == 'table' then ax, ay = v.anchor.x or 0, v.anchor.y or 0 end\n"
               "          v.scale.x, v.scale.y = S, S\n"
               "          v.pos.x = v.pos.x + (1 - S) * (v.size.x / 2 - ax)\n"
               "          v.pos.y = v.pos.y + (1 - S) * (v.size.y / 2 - ay)\n"
               "          if not self.__kv_ls_logged then self.__kv_ls_logged = true\n"
               "            LOG(string.format('stage popup at %%.2fx (size %%dx%%d)', S, v.size.x, v.size.y)) end\n"
               "        end\n"
               "        return update(self, ...)\n"
               "      end\n"
               "    end\n"
               "  end\n"
               "  return m\n"
               "end\n", ms);
      lua_pushcfunction(L, lua_kvlog);
      lua_setglobal(L, "__kv_log");
      if (luaL_loadbuffer(L, code, strlen(code), "=[klove menu_scale]") == 0 && run_protected(L, "menu_scale")) lua_pop(L, 1);
      else { kv_log("map menu scale not installed: %s", lua_tostring(L, -1)); lua_pop(L, 1); }
    }
  }
  {   /* Skip the game's launcher window (screen_settings: resolution list + Play). On the Vita the resolution is fixed
         (960x544, 30 FPS), so press its Play for the player on the launcher's first update: the game's own
         handle_play_button runs, exactly as a tap on Play would. Vita: on unless KV_ROOT/launcher.txt holds 1;
         PC: only with KV_SKIP_LAUNCHER=1. */
    int skip = 0;
#ifdef __vita__
    skip = 1;
    FILE *lf = fopen(KV_ROOT "/launcher.txt", "r");
    if (lf) { int v = 0; if (fscanf(lf, "%d", &v) == 1 && v == 1) skip = 0; fclose(lf); }
#else
    skip = getenv("KV_SKIP_LAUNCHER") && atoi(getenv("KV_SKIP_LAUNCHER")) == 1;
#endif
    if (ok && skip) {
      static const char *skip_lua =
        "local LOG = __kv_log\n"
        "__kv_log = nil\n"
        "local orig_require, done = require, false\n"
        "function require(name)\n"
        "  local m = orig_require(name)\n"
        "  if name == 'screen_settings' and type(m) == 'table' and not done\n"
        "     and type(m.update) == 'function' and type(m.handle_play_button) == 'function' then\n"
        "    done = true\n"
        "    local upd, pressed = m.update, false\n"
        "    m.update = function(self, ...)\n"
        "      local r = { upd(self, ...) }\n"
        "      if not pressed then\n"
        "        pressed = true\n"
        "        local okp, err = pcall(m.handle_play_button, self)\n"
        "        LOG(okp and 'launcher skipped (pressed its Play)' or ('launcher skip failed, showing it: ' .. tostring(err)))\n"
        "      end\n"
        "      return unpack(r)\n"
        "    end\n"
        "  end\n"
        "  return m\n"
        "end\n";
      lua_pushcfunction(L, lua_kvlog);
      lua_setglobal(L, "__kv_log");
      if (luaL_loadbuffer(L, skip_lua, strlen(skip_lua), "=[klove launcher_skip]") == 0 && run_protected(L, "launcher_skip")) lua_pop(L, 1);
      else { kv_log("launcher skip not installed: %s", lua_tostring(L, -1)); lua_pop(L, 1); }
    }
  }
  {   /* experiments: a Lua file run before the game (PC: KV_PRELUA=file; Vita: KV_ROOT/pre.lua if present) */
#ifdef __vita__
    const char *pre = KV_ROOT "/pre.lua";
    FILE *pf2 = fopen(pre, "r");
    if (pf2) fclose(pf2); else pre = NULL;
#else
    const char *pre = getenv("KV_PRELUA");
#endif
    if (ok && pre) {
#ifdef __vita__
      /* for the experiment only: __kv_shot(name) saves the next frame as KV_ROOT/shots/name.png (the bridge's own
         capture can fail with frame_unavailable while the game runs, 2026-12-13) */
      mkdir(KV_ROOT "/shots", 0777);
      snprintf(shot_dir, sizeof shot_dir, "%s", KV_ROOT "/shots");
#endif
      lua_pushcfunction(L, lua_shot);
      lua_setglobal(L, "__kv_shot");
      if (luaL_loadfile(L, pre) == 0 && run_protected(L, "pre.lua")) kv_log("experiment: ran %s before the game", pre);
      else { kv_log("experiment: %s failed: %s", pre, lua_tostring(L, -1)); lua_pop(L, 1); }
    }
  }
  {   /* measurement only: KV_ROOT/gfxprof.txt (Vita) or KV_GFXPROF (PC) times every love.graphics C function (except
         present, which waits for vblank), to see how much of love.draw a render thread could take off the main thread */
#ifdef __vita__
    FILE *gf = fopen(KV_ROOT "/gfxprof.txt", "r");
    int on = gf != NULL;
    if (gf) fclose(gf);
#else
    int on = getenv("KV_GFXPROF") != NULL;
#endif
    if (ok && on) {
      int n = 0;
      lua_getglobal(L, "love");
      lua_getfield(L, -1, "graphics");
      if (lua_istable(L, -1)) {
        lua_pushnil(L);
        while (lua_next(L, -2)) {
          if (lua_iscfunction(L, -1) && lua_type(L, -2) == LUA_TSTRING && strcmp(lua_tostring(L, -2), "present") != 0) {
            lua_CFunction f = lua_tocfunction(L, -1);
            lua_pushvalue(L, -2);                         /* key */
            lua_pushlightuserdata(L, (void *)f);
            lua_pushcclosure(L, gfxprof_call, 1);
            lua_rawset(L, -5);                            /* graphics[key] = timed f (same key: safe during lua_next) */
            n++;
          }
          lua_pop(L, 1);
        }
      }
      lua_pop(L, 2);
      kv_log("gfxprof on (measurement build switch): %d love.graphics functions timed", n);
    }
  }
  {   /* LuaJIT's trace compiler: off on the Vita unless KV_ROOT/jit_on.txt (PC: on unless KV_JIT_OFF).
         On the Vita it never compiles a trace: ARM traces must sit within 32 MB of the VM's own code (branch range),
         and sceKernelAllocMemBlockForVM places executable blocks farther away, so every trace aborts after up to 25
         allocate-and-free attempts and the JIT flushes. Vita 2026-12-11, stage 13 with 15 top towers: 474k traces
         started, 0 compiled, 321k flushes; FPS avg 18.3 with the JIT on vs 28.0 off. */
#ifdef __vita__
    FILE *jf = fopen(KV_ROOT "/jit_on.txt", "r");
    int jit_on = jf != NULL;
    if (jf) fclose(jf);
#else
    int jit_on = getenv("KV_JIT_OFF") == NULL;
#endif
    if (!jit_on) luaJIT_setmode(L, 0, LUAJIT_MODE_ENGINE | LUAJIT_MODE_OFF);
#ifdef __vita__
    kv_log("luajit: trace compiler %s", jit_on ? "left on (switch jit_on.txt)" :
           "off: it cannot place compiled code within branch range on the Vita, so traces only cost time");
#else
    kv_log("luajit: trace compiler %s", jit_on ? "on" : "off (KV_JIT_OFF)");
#endif
  }
  {   /* late-frame sleep skip (kv_event.c tm_sleep): on unless KV_NO_LATESKIP / KV_ROOT/no_lateskip.txt */
#ifdef __vita__
    FILE *nf = fopen(KV_ROOT "/no_lateskip.txt", "r");
    if (nf) { fclose(nf); kv_late_skip = 0; }
#else
    if (getenv("KV_NO_LATESKIP")) kv_late_skip = 0;
#endif
    kv_log("late-frame sleep skip %s (a short sleep in a frame already past 33 ms is skipped)", kv_late_skip ? "on" : "off");
  }
  {   /* middleclass lookup fix (on unless KV_NO_MCFIX / KV_ROOT/no_mcfix.txt): see mcfix_lua */
#ifdef __vita__
    FILE *nf = fopen(KV_ROOT "/no_mcfix.txt", "r");
    int off = nf != NULL;
    if (nf) fclose(nf);
#else
    int off = getenv("KV_NO_MCFIX") != NULL;
#endif
    if (ok && !off) {
      lua_pushcfunction(L, lua_kvlog);
      lua_setglobal(L, "__kv_log");
      if (luaL_loadbuffer(L, mcfix_lua, strlen(mcfix_lua), "=[klove mcfix]") != 0 || !run_protected(L, "mcfix")) {
        kv_log("middleclass fix not installed: %s", lua_tostring(L, -1));
        lua_pop(L, 1);
      }
    } else if (off) kv_log("middleclass fix off (A/B switch)");
  }
  {   /* kui hover cache (on unless KV_NO_HOVERCACHE / KV_ROOT/no_hovercache.txt): see hover_lua */
#ifdef __vita__
    FILE *nf = fopen(KV_ROOT "/no_hovercache.txt", "r");
    int off = nf != NULL;
    if (nf) fclose(nf);
#else
    int off = getenv("KV_NO_HOVERCACHE") != NULL;
#endif
    if (ok && !off) {
      lua_pushcfunction(L, lua_kvlog);
      lua_setglobal(L, "__kv_log");
      if (luaL_loadbuffer(L, hover_lua, strlen(hover_lua), "=[klove hover]") != 0 || !run_protected(L, "hover")) {
        kv_log("hover cache not installed: %s", lua_tostring(L, -1));
        lua_pop(L, 1);
      }
    } else if (off) kv_log("hover cache off (A/B switch)");
  }
  if (ok) {   /* battle zoom (zoom_lua): the battlefield zooms, the HUD does not */
    lua_pushcfunction(L, lua_kvlog);
    lua_setglobal(L, "__kv_log");
    lua_pushcfunction(L, lua_view_get);
    lua_setglobal(L, "__kv_view_get");
    lua_pushcfunction(L, lua_view_enable);
    lua_setglobal(L, "__kv_view_enable");
    if (luaL_loadbuffer(L, zoom_lua, strlen(zoom_lua), "=[klove zoom]") != 0 || !run_protected(L, "zoom")) {
      kv_log("battle zoom not installed: %s", lua_tostring(L, -1));
      lua_pop(L, 1);
    }
  }
  if (ok) {
    lua_getglobal(L, "require");
    lua_pushstring(L, "main");
    lua_pushcfunction(L, traceback);
    lua_insert(L, -3);
    if (lua_pcall(L, 1, 0, -3) != 0) { kv_log("[CPU-bound] Lua error loading main.lua: %s", lua_tostring(L, -1)); ok = 0; }
    lua_pop(L, ok ? 1 : 2);
  }
  if (ok) {
    lua_pushcfunction(L, prof_add);
    lua_setglobal(L, "__kv_prof_add");
    lua_pushcfunction(L, lua_kvlog);
    lua_setglobal(L, "__kv_log");
    { void kv_gcinfo_open(lua_State *L); kv_gcinfo_open(L); }
    {   /* GC pause used instead of the game's 100 (see prof_lua); 0 keeps the game's own */
      int pause = 200;
#ifdef __vita__
      FILE *pf = fopen(KV_ROOT "/gcpause.txt", "r");
      if (pf) { if (fscanf(pf, "%d", &pause) != 1) pause = 200; fclose(pf); }
#else
      if (getenv("KV_GCPAUSE")) pause = atoi(getenv("KV_GCPAUSE"));
#endif
      if (pause > 0) { lua_pushinteger(L, pause); lua_setglobal(L, "__kv_gcpause"); }
    }
#ifndef __vita__
    if (getenv("KV_GCSTALL_MS")) { lua_pushnumber(L, atof(getenv("KV_GCSTALL_MS")) / 1000); lua_setglobal(L, "__kv_gcstall_s"); }
    if (getenv("KV_JITV")) { lua_pushstring(L, getenv("KV_JITV")); lua_setglobal(L, "__kv_jitv"); }
    if (getenv("KV_PROBE")) {   /* KV_PROBE=file.lua[,seconds] */
      char pf[512]; double at = 30;
      snprintf(pf, sizeof pf, "%s", getenv("KV_PROBE"));
      if (strchr(pf, ',')) { at = atof(strchr(pf, ',') + 1); *strchr(pf, ',') = 0; }
      lua_pushstring(L, pf); lua_setglobal(L, "__kv_probe");
      lua_pushnumber(L, at); lua_setglobal(L, "__kv_probe_at");
    }
    if (getenv("KV_LUAPROF")) {   /* KV_LUAPROF=N[,from_s,to_s]: sample every N VM instructions in that time window */
      int every = 1000;
      luaprof_to = 1e9;
      sscanf(getenv("KV_LUAPROF"), "%d,%lf,%lf", &every, &luaprof_from, &luaprof_to);
      lua_pushinteger(L, every > 0 ? every : 1000);
      lua_setglobal(L, "__kv_luaprof_every");
    }
#endif
    if (luaL_loadbuffer(L, prof_lua, strlen(prof_lua), "=[klove prof]") != 0 || !run_protected(L, "prof")) {
      kv_log("profiling hooks not installed: %s", lua_tostring(L, -1));
      lua_pop(L, 1);
    }
    lua_getglobal(L, "love");
    lua_getfield(L, -1, "run");
    lua_remove(L, -2);
    ok = run_protected(L, "love.run");
  }
  if (!ok) {
    /* the game's own error screen (love.errhand), as LÖVE does */
    const char *err = lua_tostring(L, -1);
    lua_getglobal(L, "love");
    lua_getfield(L, -1, "errhand");
    if (lua_isfunction(L, -1)) {
      lua_pushstring(L, err ? err : "unknown error");
      if (lua_pcall(L, 1, 0, 0) != 0) kv_log("error in love.errhand: %s", lua_tostring(L, -1));
    }
  }
  lua_getglobal(L, "__kv_luaprof_dump");
  if (lua_isfunction(L, -1)) {
    lua_pushstring(L, getenv("KV_LUAPROF_OUT") ? getenv("KV_LUAPROF_OUT") : "build/luaprof.txt");
    if (lua_pcall(L, 1, 0, 0) != 0) { kv_log("lua profile dump failed: %s", lua_tostring(L, -1)); lua_pop(L, 1); }
  } else lua_pop(L, 1);
  {
    uint64_t st_us; uint32_t und;
    kv_audio_stats(&st_us, &und);
    kv_log("exit (%s), %d frames; audio: music streamer %.1f ms CPU in all, %u mixer underruns",
           ok ? "ok" : "error", frame_n, st_us / 1000.0, und);
  }
  lua_close(L);
  kv_log_flush();
  kv_plat_quit();
  return ok ? 0 : 1;
}
