/* love.math, love.system, love.window, love.video (stub). */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "kv.h"
#include "kv_plat.h"

/* ------------------------------------------------------------------ love.math */
typedef struct { KvObj o; uint64_t state, seed; double last_normal; int has_normal; } Rng;

static uint64_t rng_next(Rng *r)
{
  /* xorshift64* as in LÖVE 0.10 */
  r->state ^= r->state >> 12;
  r->state ^= r->state << 25;
  r->state ^= r->state >> 27;
  return r->state * 2685821657736338717ULL;
}
static double rng_double(Rng *r) { uint64_t v = rng_next(r); return (double)(v >> 11) * (1.0 / 9007199254740992.0); }
static void rng_seed(Rng *r, uint64_t s)
{
  int i;
  r->seed = s;
  r->state = s ? s : 0xCBBF7A44F5F2E4D1ULL;
  for (i = 0; i < 16; i++) rng_next(r);   /* mix */
  r->has_normal = 0;
}
static double rng_normal(Rng *r)
{
  double u1, u2, rad;
  if (r->has_normal) { r->has_normal = 0; return r->last_normal; }
  u1 = rng_double(r); u2 = rng_double(r);
  rad = sqrt(-2.0 * log(1.0 - u1));
  r->last_normal = rad * cos(2 * 3.14159265358979323846 * u2);
  r->has_normal = 1;
  return rad * sin(2 * 3.14159265358979323846 * u2);
}

static Rng global_rng;

static int rand_common(lua_State *L, Rng *r, int a)
{
  double v = rng_double(r);
  int n = lua_gettop(L) - (a - 1);
  if (n <= 0) { lua_pushnumber(L, v); return 1; }
  if (n == 1) { double mx = floor(luaL_checknumber(L, a)); lua_pushnumber(L, floor(v * mx) + 1); return 1; }
  {
    double lo = floor(luaL_checknumber(L, a)), hi = floor(luaL_checknumber(L, a + 1));
    lua_pushnumber(L, floor(v * (hi - lo + 1)) + lo);
  }
  return 1;
}
static void seed_from_args(lua_State *L, Rng *r, int a)
{
  uint64_t lo = (uint64_t)(int64_t)luaL_checknumber(L, a);
  if (lua_isnumber(L, a + 1)) lo = (lo & 0xFFFFFFFFULL) | ((uint64_t)(uint32_t)lua_tonumber(L, a + 1) << 32);
  rng_seed(r, lo);
}
static int m_random(lua_State *L) { return rand_common(L, &global_rng, 1); }
static int m_randomNormal(lua_State *L)
{
  double sd = luaL_optnumber(L, 1, 1), mean = luaL_optnumber(L, 2, 0);
  lua_pushnumber(L, rng_normal(&global_rng) * sd + mean);
  return 1;
}
static int m_setRandomSeed(lua_State *L) { seed_from_args(L, &global_rng, 1); return 0; }
static int m_getRandomSeed(lua_State *L)
{
  lua_pushnumber(L, (double)(uint32_t)global_rng.seed);
  lua_pushnumber(L, (double)(uint32_t)(global_rng.seed >> 32));
  return 2;
}
static void rng_destroy(KvObj *o) { free(o); }
static int m_newRandomGenerator(lua_State *L)
{
  Rng *r = (Rng *)calloc(1, sizeof *r);
  kv_obj_init(&r->o, KV_T_RNG, rng_destroy);
  if (lua_gettop(L) >= 1) seed_from_args(L, r, 1); else rng_seed(r, 0x0139408DCBBF7A44ULL);
  kv_push_obj(L, &r->o);
  return 1;
}
#define RNG(L) ((Rng *)kv_check_obj(L, 1, KV_T_RNG))
static int r_random(lua_State *L) { return rand_common(L, RNG(L), 2); }
static int r_randomNormal(lua_State *L)
{
  Rng *r = RNG(L);
  double sd = luaL_optnumber(L, 2, 1), mean = luaL_optnumber(L, 3, 0);
  lua_pushnumber(L, rng_normal(r) * sd + mean);
  return 1;
}
static int r_setSeed(lua_State *L) { seed_from_args(L, RNG(L), 2); return 0; }
static int r_getSeed(lua_State *L) { Rng *r = RNG(L); lua_pushnumber(L, (double)(uint32_t)r->seed); lua_pushnumber(L, (double)(uint32_t)(r->seed >> 32)); return 2; }
static int r_getState(lua_State *L) { char b[32]; snprintf(b, sizeof b, "0x%016llx", (unsigned long long)RNG(L)->state); lua_pushstring(L, b); return 1; }
static int r_setState(lua_State *L) { RNG(L)->state = strtoull(luaL_checkstring(L, 2), NULL, 16); return 0; }

static double g2l(double c) { return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4); }
static double l2g(double c) { return c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1 / 2.4) - 0.055; }
static int conv_color(lua_State *L, double (*f)(double))
{
  int i, n = 0;
  double c[4];
  if (lua_istable(L, 1)) {
    for (i = 0; i < 4; i++) { lua_rawgeti(L, 1, i + 1); if (lua_isnumber(L, -1)) c[n++] = lua_tonumber(L, -1); lua_pop(L, 1); }
  } else {
    for (i = 1; i <= lua_gettop(L) && n < 4; i++) c[n++] = luaL_checknumber(L, i);
  }
  for (i = 0; i < n; i++) lua_pushnumber(L, i < 3 ? f(c[i] / 255.0) * 255.0 : c[i]);
  return n;
}
static int m_gammaToLinear(lua_State *L) { return conv_color(L, g2l); }
static int m_linearToGamma(lua_State *L) { return conv_color(L, l2g); }

/* BezierCurve: evaluate (de Casteljau) and render (uniform sampling) */
typedef struct { KvObj o; int n; double *p; } Bezier;
static void bezier_destroy(KvObj *o) { free(((Bezier *)o)->p); free(o); }
static int m_newBezierCurve(lua_State *L)
{
  Bezier *b = (Bezier *)calloc(1, sizeof *b);
  int i, n;
  kv_obj_init(&b->o, KV_T_BEZIER, bezier_destroy);
  if (lua_istable(L, 1)) {
    n = (int)lua_objlen(L, 1);
    b->p = (double *)malloc(sizeof(double) * (size_t)(n + 2));
    for (i = 0; i < n; i++) { lua_rawgeti(L, 1, i + 1); b->p[i] = lua_tonumber(L, -1); lua_pop(L, 1); }
  } else {
    n = lua_gettop(L);
    b->p = (double *)malloc(sizeof(double) * (size_t)(n + 2));
    for (i = 0; i < n; i++) b->p[i] = luaL_checknumber(L, i + 1);
  }
  b->n = n / 2;
  kv_push_obj(L, &b->o);
  return 1;
}
static void bez_eval(Bezier *b, double t, double *x, double *y)
{
  double tmp[64];
  int i, k, n = KV_MIN(b->n, 32);
  memcpy(tmp, b->p, sizeof(double) * 2 * (size_t)n);
  for (k = n - 1; k > 0; k--)
    for (i = 0; i < k; i++) {
      tmp[i * 2] = tmp[i * 2] * (1 - t) + tmp[i * 2 + 2] * t;
      tmp[i * 2 + 1] = tmp[i * 2 + 1] * (1 - t) + tmp[i * 2 + 3] * t;
    }
  *x = tmp[0]; *y = tmp[1];
}
#define BEZ(L) ((Bezier *)kv_check_obj(L, 1, KV_T_BEZIER))
static int bz_evaluate(lua_State *L)
{
  double x, y;
  bez_eval(BEZ(L), luaL_checknumber(L, 2), &x, &y);
  lua_pushnumber(L, x); lua_pushnumber(L, y);
  return 2;
}
static int bz_render(lua_State *L)
{
  Bezier *b = BEZ(L);
  int depth = (int)luaL_optnumber(L, 2, 5), steps = 1 << KV_CLAMP(depth, 1, 10), i;
  lua_createtable(L, (steps + 1) * 2, 0);
  for (i = 0; i <= steps; i++) {
    double x, y;
    bez_eval(b, (double)i / steps, &x, &y);
    lua_pushnumber(L, x); lua_rawseti(L, -2, i * 2 + 1);
    lua_pushnumber(L, y); lua_rawseti(L, -2, i * 2 + 2);
  }
  return 1;
}
static int bz_getControlPointCount(lua_State *L) { lua_pushinteger(L, BEZ(L)->n); return 1; }
static int bz_getControlPoint(lua_State *L)
{
  Bezier *b = BEZ(L);
  int i = (int)luaL_checknumber(L, 2) - 1;
  if (i < 0 || i >= b->n) return luaL_error(L, "Invalid control point index");
  lua_pushnumber(L, b->p[i * 2]); lua_pushnumber(L, b->p[i * 2 + 1]);
  return 2;
}
static int bz_setControlPoint(lua_State *L)
{
  Bezier *b = BEZ(L);
  int i = (int)luaL_checknumber(L, 2) - 1;
  if (i < 0 || i >= b->n) return luaL_error(L, "Invalid control point index");
  b->p[i * 2] = luaL_checknumber(L, 3); b->p[i * 2 + 1] = luaL_checknumber(L, 4);
  return 0;
}

int kv_open_math(lua_State *L)
{
  static const luaL_Reg fns[] = {
    { "random", m_random }, { "randomNormal", m_randomNormal }, { "setRandomSeed", m_setRandomSeed },
    { "getRandomSeed", m_getRandomSeed }, { "newRandomGenerator", m_newRandomGenerator },
    { "gammaToLinear", m_gammaToLinear }, { "linearToGamma", m_linearToGamma }, { "newBezierCurve", m_newBezierCurve },
    { NULL, NULL }
  };
  static const luaL_Reg rm[] = {
    { "random", r_random }, { "randomNormal", r_randomNormal }, { "setSeed", r_setSeed }, { "getSeed", r_getSeed },
    { "getState", r_getState }, { "setState", r_setState }, { NULL, NULL }
  };
  static const luaL_Reg bm[] = {
    { "evaluate", bz_evaluate }, { "render", bz_render }, { "getControlPointCount", bz_getControlPointCount },
    { "getControlPoint", bz_getControlPoint }, { "setControlPoint", bz_setControlPoint }, { NULL, NULL }
  };
  if (!global_rng.state) rng_seed(&global_rng, 0x0139408DCBBF7A44ULL);
  kv_register_type(L, KV_T_RNG, rm);
  kv_register_type(L, KV_T_BEZIER, bm);
  kv_new_module(L, "math", fns);
  return 0;
}

/* ------------------------------------------------------------------ love.system */
static char clipboard[1024];
static int s_getOS(lua_State *L) { lua_pushstring(L, kv_plat_os()); return 1; }
static int s_getProcessorCount(lua_State *L) { lua_pushinteger(L, kv_plat_cpu_count()); return 1; }
static int s_getPowerInfo(lua_State *L) { lua_pushstring(L, "nobattery"); return 1; }
static int s_openURL(lua_State *L) { kv_logl(L, "love.system.openURL(%s): not opened", luaL_checkstring(L, 1)); lua_pushboolean(L, 0); return 1; }
static int s_getClipboardText(lua_State *L) { lua_pushstring(L, clipboard); return 1; }
static int s_setClipboardText(lua_State *L) { snprintf(clipboard, sizeof clipboard, "%s", luaL_checkstring(L, 1)); return 0; }
static int s_vibrate(lua_State *L) { (void)L; return 0; }

int kv_open_system(lua_State *L)
{
  static const luaL_Reg fns[] = {
    { "getOS", s_getOS }, { "getProcessorCount", s_getProcessorCount }, { "getPowerInfo", s_getPowerInfo },
    { "openURL", s_openURL }, { "getClipboardText", s_getClipboardText }, { "setClipboardText", s_setClipboardText },
    { "vibrate", s_vibrate }, { NULL, NULL }
  };
  kv_new_module(L, "system", fns);
  return 0;
}

/* ------------------------------------------------------------------ love.window */
int kv_gfx_init_gl(void);
void kv_gfx_resized(void);
static int win_full, win_vsync = 1, win_msaa, win_resizable;

static int opt_bool(lua_State *L, int t, const char *k, int def)
{
  int v = def;
  if (!lua_istable(L, t)) return def;
  lua_getfield(L, t, k);
  if (!lua_isnil(L, -1)) v = lua_toboolean(L, -1);
  lua_pop(L, 1);
  return v;
}
static int opt_int(lua_State *L, int t, const char *k, int def)
{
  int v = def;
  if (!lua_istable(L, t)) return def;
  lua_getfield(L, t, k);
  if (lua_isnumber(L, -1)) v = (int)lua_tonumber(L, -1);
  lua_pop(L, 1);
  return v;
}

static int w_setMode(lua_State *L)
{
  int w = (int)luaL_checknumber(L, 1), h = (int)luaL_checknumber(L, 2);
  win_full = opt_bool(L, 3, "fullscreen", 0);
  win_vsync = opt_bool(L, 3, "vsync", 1);
  win_msaa = opt_int(L, 3, "msaa", 0);
  win_resizable = opt_bool(L, 3, "resizable", 0);
  if (!kv_plat_set_mode(w, h, win_full, win_vsync, win_msaa, win_resizable)) {
    lua_pushboolean(L, 0);
    return 1;
  }
  if (!kv_gfx_init_gl()) return luaL_error(L, "could not initialize graphics");
  kv_gfx_resized();
  {
    int aw, ah;
    kv_plat_get_size(&aw, &ah);
    kv_logl(L, "love.window.setMode(%d, %d) -> %dx%d", w, h, aw, ah);
  }
  lua_pushboolean(L, 1);
  return 1;
}
static int w_getMode(lua_State *L)
{
  int w, h;
  kv_plat_get_size(&w, &h);
  lua_pushinteger(L, w);
  lua_pushinteger(L, h);
  lua_newtable(L);
  lua_pushboolean(L, win_full); lua_setfield(L, -2, "fullscreen");
  lua_pushstring(L, "desktop"); lua_setfield(L, -2, "fullscreentype");
  lua_pushboolean(L, win_vsync); lua_setfield(L, -2, "vsync");
  lua_pushinteger(L, win_msaa); lua_setfield(L, -2, "msaa");
  lua_pushboolean(L, win_resizable); lua_setfield(L, -2, "resizable");
  lua_pushboolean(L, 0); lua_setfield(L, -2, "borderless");
  lua_pushboolean(L, 1); lua_setfield(L, -2, "centered");
  lua_pushinteger(L, 1); lua_setfield(L, -2, "display");
  lua_pushboolean(L, 0); lua_setfield(L, -2, "highdpi");
  lua_pushnumber(L, 0); lua_setfield(L, -2, "refreshrate");
  lua_pushinteger(L, 0); lua_setfield(L, -2, "x");
  lua_pushinteger(L, 0); lua_setfield(L, -2, "y");
  return 3;
}
static int w_getFullscreenModes(lua_State *L)
{
  int w, h;
  kv_plat_desktop_size(&w, &h);
  lua_newtable(L);
  lua_newtable(L);
  lua_pushinteger(L, w); lua_setfield(L, -2, "width");
  lua_pushinteger(L, h); lua_setfield(L, -2, "height");
  lua_rawseti(L, -2, 1);
  return 1;
}
static int w_getDesktopDimensions(lua_State *L) { int w, h; kv_plat_desktop_size(&w, &h); lua_pushinteger(L, w); lua_pushinteger(L, h); return 2; }
static int w_isCreated(lua_State *L) { lua_pushboolean(L, kv_plat_has_window()); return 1; }
static int w_setTitle(lua_State *L) { kv_plat_set_title(luaL_checkstring(L, 1)); return 0; }
static int w_getTitle(lua_State *L) { lua_pushstring(L, kv_plat_get_title()); return 1; }
static int w_true(lua_State *L) { lua_pushboolean(L, 1); return 1; }
static int w_false(lua_State *L) { lua_pushboolean(L, 0); return 1; }
static int w_noop(lua_State *L) { (void)L; return 0; }
static int w_identity(lua_State *L) { int n = lua_gettop(L); return n; }
static int w_getPixelScale(lua_State *L) { lua_pushnumber(L, 1); return 1; }
static int w_getFullscreen(lua_State *L) { lua_pushboolean(L, win_full); lua_pushstring(L, "desktop"); return 2; }
static int w_setFullscreen(lua_State *L)
{
  int w, h;
  win_full = lua_toboolean(L, 1);
  kv_plat_get_size(&w, &h);
  lua_pushboolean(L, kv_plat_set_mode(w, h, win_full, win_vsync, win_msaa, win_resizable));
  kv_gfx_resized();
  return 1;
}
static int w_getPosition(lua_State *L) { lua_pushinteger(L, 0); lua_pushinteger(L, 0); lua_pushinteger(L, 1); return 3; }
static int w_showMessageBox(lua_State *L)
{
  kv_log("[message box] %s: %s", luaL_checkstring(L, 1), luaL_checkstring(L, 2));
  kv_plat_show_message(lua_tostring(L, 1), lua_tostring(L, 2));
  if (lua_istable(L, 3)) { lua_pushinteger(L, 1); return 1; }
  lua_pushboolean(L, 1);
  return 1;
}
static int w_getDisplayName(lua_State *L) { lua_pushstring(L, "Display 1"); return 1; }

int kv_open_window(lua_State *L)
{
  static const luaL_Reg fns[] = {
    { "setMode", w_setMode }, { "getMode", w_getMode }, { "updateMode", w_setMode },
    { "getFullscreenModes", w_getFullscreenModes }, { "getDesktopDimensions", w_getDesktopDimensions },
    { "isCreated", w_isCreated }, { "isOpen", w_isCreated }, { "setTitle", w_setTitle }, { "getTitle", w_getTitle },
    { "setIcon", w_true }, { "toPixels", w_identity }, { "fromPixels", w_identity }, { "getPixelScale", w_getPixelScale },
    { "getFullscreen", w_getFullscreen }, { "setFullscreen", w_setFullscreen }, { "setPosition", w_noop },
    { "getPosition", w_getPosition }, { "minimize", w_noop }, { "maximize", w_noop }, { "restore", w_noop },
    { "hasFocus", w_true }, { "hasMouseFocus", w_true }, { "isVisible", w_true }, { "isMinimized", w_false },
    { "isMaximized", w_false }, { "showMessageBox", w_showMessageBox }, { "requestAttention", w_noop },
    { "setDisplaySleepEnabled", w_noop }, { "isDisplaySleepEnabled", w_true }, { "close", w_noop },
    { "getDisplayCount", w_true }, { "getDisplayName", w_getDisplayName }, { NULL, NULL }
  };
  kv_new_module(L, "window", fns);
  return 0;
}

/* ------------------------------------------------------------------ love.video: not used by the desktop data */
static int v_newVideoStream(lua_State *L) { return luaL_error(L, "video is not supported (%s)", luaL_optstring(L, 1, "?")); }
int kv_open_video(lua_State *L)
{
  static const luaL_Reg fns[] = { { "newVideoStream", v_newVideoStream }, { NULL, NULL } };
  kv_new_module(L, "video", fns);
  return 0;
}
