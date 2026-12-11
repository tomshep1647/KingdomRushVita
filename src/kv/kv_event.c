/* love.event and love.timer. The queue is filled by the platform layer (kv_plat_*.c) through kv_ev_* and kv_in_*. */
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include "kv.h"
#include "kv_event.h"
#include "kv_plat.h"

#define EV_MAXARGS 8
enum { A_NIL, A_NUM, A_STR, A_BOOL, A_OBJ };
typedef struct { int t; double n; char *s; KvObj *o; } EvArg;
typedef struct { char name[32]; int nargs; EvArg a[EV_MAXARGS]; } Event;

static pthread_mutex_t ev_mu = PTHREAD_MUTEX_INITIALIZER;
static Event *q;
static int q_head, q_len, q_cap;
static Event cur;

void kv_ev_begin(const char *name)
{
  pthread_mutex_lock(&ev_mu);
  memset(&cur, 0, sizeof cur);
  strncpy(cur.name, name, sizeof cur.name - 1);
}

static EvArg *next_arg(void) { return cur.nargs < EV_MAXARGS ? &cur.a[cur.nargs++] : NULL; }
void kv_ev_num(double v) { EvArg *a = next_arg(); if (a) { a->t = A_NUM; a->n = v; } }
void kv_ev_str(const char *s) { EvArg *a = next_arg(); if (a) { a->t = A_STR; a->s = strdup(s ? s : ""); } }
void kv_ev_bool(int b) { EvArg *a = next_arg(); if (a) { a->t = A_BOOL; a->n = b ? 1 : 0; } }
void kv_ev_obj(KvObj *o) { EvArg *a = next_arg(); if (a) { a->t = o ? A_OBJ : A_NIL; a->o = o; kv_obj_retain(o); } }

void kv_ev_end(void)
{
  if (q_len == q_cap) {
    int ncap = q_cap ? q_cap * 2 : 64, i;
    Event *nq = (Event *)malloc((size_t)ncap * sizeof *nq);
    for (i = 0; i < q_len; i++) nq[i] = q[(q_head + i) % q_cap];
    free(q);
    q = nq;
    q_cap = ncap;
    q_head = 0;
  }
  q[(q_head + q_len) % q_cap] = cur;
  q_len++;
  pthread_mutex_unlock(&ev_mu);
}

static int pop_event(Event *e)
{
  int ok = 0;
  pthread_mutex_lock(&ev_mu);
  if (q_len > 0) {
    *e = q[q_head];
    q_head = (q_head + 1) % q_cap;
    q_len--;
    ok = 1;
  }
  pthread_mutex_unlock(&ev_mu);
  return ok;
}

void kv_joy_push(lua_State *L, KvObj *o);   /* kv_input.c: cached userdata per joystick */

static int push_event(lua_State *L, Event *e)
{
  int i;
  lua_pushstring(L, e->name);
  for (i = 0; i < e->nargs; i++) {
    EvArg *a = &e->a[i];
    switch (a->t) {
    case A_NUM: lua_pushnumber(L, a->n); break;
    case A_STR: lua_pushstring(L, a->s); free(a->s); break;
    case A_BOOL: lua_pushboolean(L, a->n != 0); break;
    case A_OBJ:
      if (a->o->type == KV_T_JOYSTICK) kv_joy_push(L, a->o);
      else { kv_obj_retain(a->o); kv_push_obj(L, a->o); }
      kv_obj_release(a->o);
      break;
    default: lua_pushnil(L);
    }
  }
  return 1 + e->nargs;
}

static int poll_iter(lua_State *L)
{
  Event e;
  if (!pop_event(&e)) return 0;
  return push_event(L, &e);
}

static int ev_poll(lua_State *L) { lua_pushcfunction(L, poll_iter); return 1; }
static int ev_poll_i(lua_State *L) { return poll_iter(L); }
static int ev_pump(lua_State *L) { (void)L; kv_plat_pump(); return 0; }
static int ev_wait(lua_State *L)
{
  Event e;
  for (;;) {
    kv_plat_pump();
    if (pop_event(&e)) return push_event(L, &e);
    kv_sleep(0.005);
  }
}
static int ev_clear(lua_State *L)
{
  Event e;
  (void)L;
  while (pop_event(&e)) {
    int i;
    for (i = 0; i < e.nargs; i++) {
      if (e.a[i].t == A_STR) free(e.a[i].s);
      if (e.a[i].t == A_OBJ) kv_obj_release(e.a[i].o);
    }
  }
  return 0;
}
static int ev_push(lua_State *L)
{
  int i, n = lua_gettop(L);
  kv_ev_begin(luaL_checkstring(L, 1));
  for (i = 2; i <= n && i <= EV_MAXARGS + 1; i++) {
    switch (lua_type(L, i)) {
    case LUA_TNUMBER: kv_ev_num(lua_tonumber(L, i)); break;
    case LUA_TSTRING: kv_ev_str(lua_tostring(L, i)); break;
    case LUA_TBOOLEAN: kv_ev_bool(lua_toboolean(L, i)); break;
    case LUA_TUSERDATA: kv_ev_obj(kv_to_any(L, i)); break;
    default: kv_ev_obj(NULL);
    }
  }
  kv_ev_end();
  lua_pushboolean(L, 1);
  return 1;
}
static int ev_quit(lua_State *L)
{
  kv_ev_begin("quit");
  if (lua_isnumber(L, 1)) kv_ev_num(lua_tonumber(L, 1));
  else if (lua_isstring(L, 1)) kv_ev_str(lua_tostring(L, 1));
  kv_ev_end();
  lua_pushboolean(L, 1);
  return 1;
}

int kv_open_event(lua_State *L)
{
  static const luaL_Reg fns[] = {
    { "poll", ev_poll }, { "poll_i", ev_poll_i }, { "pump", ev_pump }, { "wait", ev_wait }, { "clear", ev_clear },
    { "push", ev_push }, { "quit", ev_quit }, { NULL, NULL }
  };
  kv_new_module(L, "event", fns);
  return 0;
}

/* ------------------------------------------------------------------ love.timer */
static double t_prev, t_dt, t_fps_time, t_avg = 1.0 / 60;
static int t_frames, t_fps;

volatile int kv_resumed;   /* set by the Vita's power callback after a sleep/resume (kv_plat_vita.c) */
static int tm_step(lua_State *L)
{
  double now = kv_time();
  (void)L;
  if (t_prev == 0) t_prev = now;
  t_dt = now - t_prev;
  if (kv_resumed) {   /* the first step after a resume: one frame, not the time asleep */
    kv_resumed = 0;
    kv_log("power: first time step after resume was %.3f s, given to the game as %.3f s", t_dt, 1.0 / 30);
    t_dt = 1.0 / 30;
  }
  t_prev = now;
  t_frames++;
  if (now - t_fps_time >= 1.0) {
    t_fps = (int)(t_frames / (now - t_fps_time) + 0.5);
    t_avg = (now - t_fps_time) / (t_frames ? t_frames : 1);
    t_fps_time = now;
    t_frames = 0;
  }
  return 0;
}
static int tm_getDelta(lua_State *L) { lua_pushnumber(L, t_dt); return 1; }
static int tm_getFPS(lua_State *L) { lua_pushinteger(L, t_fps); return 1; }
static int tm_getAverageDelta(lua_State *L) { lua_pushnumber(L, t_avg); return 1; }
static int tm_getTime(lua_State *L) { lua_pushnumber(L, kv_time()); return 1; }
/* A short rest (2 ms or less) asked for when this frame is already past its 30 FPS budget is skipped: on the Vita a
   1 ms sleep costs 1.2-2 ms and the frame will miss its vblank anyway (log_21, stage 21 late waves: update 31 ms,
   draw 10 ms, game's sleep 1.2 ms per frame). Our other threads run on other cores, so nothing waits for this yield.
   Off with KV_ROOT/no_lateskip.txt (Vita) or KV_NO_LATESKIP (PC). */
int kv_late_skip = 1;
long kv_late_skipped;
static int tm_sleep(lua_State *L)
{
  double t0 = kv_time(), s = luaL_optnumber(L, 1, 0);
  double kv_font_idle(double budget);
  if (kv_late_skip && s > 0 && s <= 0.002 && t_prev > 0 && t0 - t_prev > 1.0 / 30) { kv_late_skipped++; return 0; }
  if (s > 0.008) s -= kv_font_idle(s - 0.006 < 0.004 ? s - 0.006 : 0.004);   /* letters drawn ahead (kv_font.c) */
  if (s > 0) kv_sleep(s);
  kv_prof[KV_PROF_SLEEP] += kv_time() - t0;   /* the game's own frame limiter: idle, not work */
  return 0;
}

int kv_open_timer(lua_State *L)
{
  static const luaL_Reg fns[] = {
    { "step", tm_step }, { "getDelta", tm_getDelta }, { "getFPS", tm_getFPS }, { "getAverageDelta", tm_getAverageDelta },
    { "getTime", tm_getTime }, { "sleep", tm_sleep }, { NULL, NULL }
  };
  kv_new_module(L, "timer", fns);
  return 0;
}
