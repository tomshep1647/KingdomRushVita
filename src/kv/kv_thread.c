/* love.thread: Threads (own lua_State with the thread-safe love modules, on a pthread) and Channels (thread-safe
 * queues of copied values; LÖVE objects travel by reference count). The game's image loader uses two threads. */
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#include "kv.h"
#include "kv_event.h"
#include "kv_plat.h"

/* ------------------------------------------------------------------ variants */
enum { V_NIL, V_BOOL, V_NUM, V_STR, V_TABLE, V_OBJ };
typedef struct Var Var;
struct Var {
  int t;
  double n;
  char *s; size_t len;
  KvObj *o;
  int nkv; Var *kv;   /* table: pairs k0 v0 k1 v1 ... */
};

static void var_free(Var *v)
{
  int i;
  if (v->t == V_STR) free(v->s);
  else if (v->t == V_OBJ) kv_obj_release(v->o);
  else if (v->t == V_TABLE) { for (i = 0; i < v->nkv * 2; i++) var_free(&v->kv[i]); free(v->kv); }
  v->t = V_NIL;
}

static int var_from_lua(lua_State *L, int idx, Var *v, int depth)
{
  memset(v, 0, sizeof *v);
  if (idx < 0) idx = lua_gettop(L) + idx + 1;
  switch (lua_type(L, idx)) {
  case LUA_TNIL: case LUA_TNONE: v->t = V_NIL; return 1;
  case LUA_TBOOLEAN: v->t = V_BOOL; v->n = lua_toboolean(L, idx); return 1;
  case LUA_TNUMBER: v->t = V_NUM; v->n = lua_tonumber(L, idx); return 1;
  case LUA_TSTRING: {
    const char *s = lua_tolstring(L, idx, &v->len);
    v->t = V_STR; v->s = (char *)malloc(v->len + 1); memcpy(v->s, s, v->len + 1);
    return 1;
  }
  case LUA_TUSERDATA: {
    KvObj *o = kv_to_any(L, idx);
    if (!o) return 0;
    v->t = V_OBJ; v->o = o; kv_obj_retain(o);
    return 1;
  }
  case LUA_TTABLE: {
    int cap = 8;
    if (depth > 16) return 0;
    v->t = V_TABLE;
    v->kv = (Var *)malloc((size_t)cap * 2 * sizeof(Var));
    lua_pushnil(L);
    while (lua_next(L, idx)) {
      if (v->nkv == cap) { cap *= 2; v->kv = (Var *)realloc(v->kv, (size_t)cap * 2 * sizeof(Var)); }
      if (!var_from_lua(L, -2, &v->kv[v->nkv * 2], depth + 1) ||
          !var_from_lua(L, -1, &v->kv[v->nkv * 2 + 1], depth + 1)) { lua_pop(L, 2); return 0; }
      v->nkv++;
      lua_pop(L, 1);
    }
    return 1;
  }
  default: return 0;
  }
}

void kv_joy_push(lua_State *L, KvObj *o);

static void var_to_lua(lua_State *L, const Var *v)
{
  int i;
  switch (v->t) {
  case V_BOOL: lua_pushboolean(L, v->n != 0); break;
  case V_NUM: lua_pushnumber(L, v->n); break;
  case V_STR: lua_pushlstring(L, v->s, v->len); break;
  case V_OBJ:
    if (v->o->type == KV_T_JOYSTICK) kv_joy_push(L, v->o);
    else { kv_obj_retain(v->o); kv_push_obj(L, v->o); }
    break;
  case V_TABLE:
    lua_createtable(L, 0, v->nkv);
    for (i = 0; i < v->nkv; i++) { var_to_lua(L, &v->kv[i * 2]); var_to_lua(L, &v->kv[i * 2 + 1]); lua_rawset(L, -3); }
    break;
  default: lua_pushnil(L);
  }
}

/* ------------------------------------------------------------------ Channel */
typedef struct {
  KvObj o;
  pthread_mutex_t mu;
  pthread_cond_t cv;
  Var *q; int head, len, cap;
  unsigned long sent, received;
  char name[64];
} Channel;

static void channel_destroy(KvObj *o)
{
  Channel *c = (Channel *)o;
  int i;
  for (i = 0; i < c->len; i++) var_free(&c->q[(c->head + i) % c->cap]);
  free(c->q);
  pthread_mutex_destroy(&c->mu);
  pthread_cond_destroy(&c->cv);
  free(c);
}

static Channel *channel_new(const char *name)
{
  Channel *c = (Channel *)calloc(1, sizeof *c);
  kv_obj_init(&c->o, KV_T_CHANNEL, channel_destroy);
  pthread_mutex_init(&c->mu, NULL);
  pthread_cond_init(&c->cv, NULL);
  if (name) snprintf(c->name, sizeof c->name, "%s", name);
  return c;
}

static unsigned long ch_push_var(Channel *c, Var *v)
{
  unsigned long id;
  pthread_mutex_lock(&c->mu);
  if (c->len == c->cap) {
    int ncap = c->cap ? c->cap * 2 : 16, i;
    Var *nq = (Var *)malloc((size_t)ncap * sizeof *nq);
    for (i = 0; i < c->len; i++) nq[i] = c->q[(c->head + i) % c->cap];
    free(c->q);
    c->q = nq; c->cap = ncap; c->head = 0;
  }
  c->q[(c->head + c->len) % c->cap] = *v;
  c->len++;
  id = ++c->sent;
  pthread_cond_broadcast(&c->cv);
  pthread_mutex_unlock(&c->mu);
  return id;
}

/* pop with the mutex held */
static int ch_pop_locked(Channel *c, Var *out)
{
  if (!c->len) return 0;
  *out = c->q[c->head];
  c->head = (c->head + 1) % c->cap;
  c->len--;
  c->received++;
  pthread_cond_broadcast(&c->cv);
  return 1;
}

static void deadline(struct timespec *ts, double secs)
{
  struct timeval tv;
  long ns;
  gettimeofday(&tv, NULL);
  ts->tv_sec = tv.tv_sec + (time_t)secs;
  ns = tv.tv_usec * 1000L + (long)((secs - (double)(long)secs) * 1e9);
  ts->tv_sec += ns / 1000000000L;
  ts->tv_nsec = ns % 1000000000L;
}

#define CH(L) ((Channel *)kv_check_obj(L, 1, KV_T_CHANNEL))
static int c_push(lua_State *L)
{
  Channel *c = CH(L);
  Var v;
  if (!var_from_lua(L, 2, &v, 0)) { var_free(&v); return luaL_argerror(L, 2, "boolean, number, string, love type, or flat table expected"); }
  lua_pushnumber(L, (lua_Number)ch_push_var(c, &v));
  return 1;
}
static int c_supply(lua_State *L)
{
  Channel *c = CH(L);
  Var v;
  unsigned long id;
  if (!var_from_lua(L, 2, &v, 0)) { var_free(&v); return luaL_argerror(L, 2, "boolean, number, string, love type, or flat table expected"); }
  id = ch_push_var(c, &v);
  pthread_mutex_lock(&c->mu);
  while (c->received < id) pthread_cond_wait(&c->cv, &c->mu);
  pthread_mutex_unlock(&c->mu);
  lua_pushboolean(L, 1);
  return 1;
}
static int c_pop(lua_State *L)
{
  Channel *c = CH(L);
  Var v;
  int ok;
  pthread_mutex_lock(&c->mu);
  ok = ch_pop_locked(c, &v);
  pthread_mutex_unlock(&c->mu);
  if (!ok) return 0;
  var_to_lua(L, &v);
  var_free(&v);
  return 1;
}
static int c_demand(lua_State *L)
{
  Channel *c = CH(L);
  Var v;
  int ok;
  double timeout = luaL_optnumber(L, 2, -1);
  pthread_mutex_lock(&c->mu);
  if (timeout < 0) {
    while (!(ok = ch_pop_locked(c, &v))) pthread_cond_wait(&c->cv, &c->mu);
  } else {
    struct timespec ts;
    deadline(&ts, timeout);
    while (!(ok = ch_pop_locked(c, &v)))
      if (pthread_cond_timedwait(&c->cv, &c->mu, &ts) != 0) { ok = ch_pop_locked(c, &v); break; }
  }
  pthread_mutex_unlock(&c->mu);
  if (!ok) return 0;
  var_to_lua(L, &v);
  var_free(&v);
  return 1;
}
static int c_peek(lua_State *L)
{
  Channel *c = CH(L);
  int ok = 0;
  pthread_mutex_lock(&c->mu);
  if (c->len) { var_to_lua(L, &c->q[c->head]); ok = 1; }
  pthread_mutex_unlock(&c->mu);
  return ok;
}
static int c_getCount(lua_State *L) { Channel *c = CH(L); lua_pushinteger(L, c->len); return 1; }
static int c_clear(lua_State *L)
{
  Channel *c = CH(L);
  Var v;
  pthread_mutex_lock(&c->mu);
  while (ch_pop_locked(c, &v)) var_free(&v);
  pthread_mutex_unlock(&c->mu);
  return 0;
}
static int c_hasRead(lua_State *L) { Channel *c = CH(L); lua_pushboolean(L, c->received >= (unsigned long)luaL_checknumber(L, 2)); return 1; }
static int c_performAtomic(lua_State *L)
{
  Channel *c = CH(L);
  int n = lua_gettop(L), err;
  luaL_checktype(L, 2, LUA_TFUNCTION);
  /* the mutex is not recursive: run the function without it (atomicity is not needed by the game) */
  (void)c;
  lua_pushvalue(L, 2);
  lua_pushvalue(L, 1);
  {
    int i;
    for (i = 3; i <= n; i++) lua_pushvalue(L, i);
  }
  err = lua_pcall(L, n - 1, LUA_MULTRET, 0);
  if (err) return lua_error(L);
  return lua_gettop(L) - n;
}

static pthread_mutex_t named_mu = PTHREAD_MUTEX_INITIALIZER;
static Channel *named[64];
static int nnamed;

static int th_getChannel(lua_State *L)
{
  const char *name = luaL_checkstring(L, 1);
  Channel *c = NULL;
  int i;
  pthread_mutex_lock(&named_mu);
  for (i = 0; i < nnamed; i++) if (strcmp(named[i]->name, name) == 0) c = named[i];
  if (!c && nnamed < 64) { c = channel_new(name); named[nnamed++] = c; }
  pthread_mutex_unlock(&named_mu);
  if (!c) return luaL_error(L, "too many named channels");
  kv_obj_retain(&c->o);
  kv_push_obj(L, &c->o);
  return 1;
}
static int th_newChannel(lua_State *L) { kv_push_obj(L, &channel_new(NULL)->o); return 1; }

/* ------------------------------------------------------------------ Thread */
typedef struct {
  KvObj o;
  char *code; size_t len; char name[128];
  pthread_t th;
  volatile int running, started;
  char *error;
  Var *args; int nargs;
  pthread_mutex_t mu;
} Thread;

static void thread_destroy(KvObj *o)
{
  Thread *t = (Thread *)o;
  int i;
  if (t->started) {
    if (pthread_equal(t->th, pthread_self())) pthread_detach(t->th);   /* last reference dropped by the thread itself */
    else pthread_join(t->th, NULL);
  }
  for (i = 0; i < t->nargs; i++) var_free(&t->args[i]);
  free(t->args);
  free(t->code);
  free(t->error);
  pthread_mutex_destroy(&t->mu);
  free(t);
}

static void *thread_main(void *ud)
{
  Thread *t = (Thread *)ud;
  lua_State *L = luaL_newstate();
  kv_plat_thread_register("love.thread");
  int i;
  kv_open_love(L, 0);
  if (luaL_loadbuffer(L, t->code, t->len, t->name) != 0) goto fail;
  for (i = 0; i < t->nargs; i++) var_to_lua(L, &t->args[i]);
  if (lua_pcall(L, t->nargs, 0, 0) != 0) goto fail;
  goto done;
fail:
  pthread_mutex_lock(&t->mu);
  t->error = strdup(lua_tostring(L, -1) ? lua_tostring(L, -1) : "unknown error");
  pthread_mutex_unlock(&t->mu);
  kv_log("%sthread %s error: %s", kv_err_tag(t->error), t->name, t->error);
  kv_ev_begin("threaderror");
  kv_ev_obj(&t->o);
  kv_ev_str(t->error);
  kv_ev_end();
done:
  lua_close(L);
  t->running = 0;
  kv_obj_release(&t->o);   /* the reference start() took */
  return NULL;
}

static int th_newThread(lua_State *L)
{
  Thread *t = (Thread *)calloc(1, sizeof *t);
  KvObj *o = kv_to_any(L, 1);
  kv_obj_init(&t->o, KV_T_THREAD, thread_destroy);
  pthread_mutex_init(&t->mu, NULL);
  if (o && o->type == KV_T_FILEDATA) {
    const char *kv_filedata_get(KvObj *o, size_t *len, const char **name);
    const char *nm;
    const char *d = kv_filedata_get(o, &t->len, &nm);
    t->code = (char *)malloc(t->len + 1);
    memcpy(t->code, d, t->len + 1);
    snprintf(t->name, sizeof t->name, "@%s", nm);
  } else {
    size_t len;
    const char *s = luaL_checklstring(L, 1, &len);
    if (len < 1024 && !strchr(s, '\n') && kv_fs_exists(s, NULL)) {
      t->code = kv_fs_read(s, &t->len);
      snprintf(t->name, sizeof t->name, "@%s", s);
    } else {
      t->code = (char *)malloc(len + 1);
      memcpy(t->code, s, len + 1);
      t->len = len;
      snprintf(t->name, sizeof t->name, "=[love \"thread\"]");
    }
  }
  kv_push_obj(L, &t->o);
  return 1;
}

#define TH(L) ((Thread *)kv_check_obj(L, 1, KV_T_THREAD))
static int t_start(lua_State *L)
{
  Thread *t = TH(L);
  int i, n = lua_gettop(L) - 1;
  if (t->running) return luaL_error(L, "Thread is already running");
  if (t->started) { pthread_join(t->th, NULL); t->started = 0; }
  for (i = 0; i < t->nargs; i++) var_free(&t->args[i]);
  free(t->args);
  t->args = (Var *)calloc((size_t)(n > 0 ? n : 1), sizeof(Var));
  t->nargs = n;
  for (i = 0; i < n; i++) var_from_lua(L, 2 + i, &t->args[i], 0);
  free(t->error);
  t->error = NULL;
  t->running = 1;
  t->started = 1;
  kv_obj_retain(&t->o);
  {
    pthread_attr_t attr;
    int rc;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 1024 * 1024);   /* Lua in the thread; the Vita's pthread default is small */
    rc = pthread_create(&t->th, &attr, thread_main, t);
    pthread_attr_destroy(&attr);
    if (rc != 0) goto failed;
  }
  if (0) {
  failed:
    t->running = 0; t->started = 0;
    kv_obj_release(&t->o);
    return luaL_error(L, "Could not start thread");
  }
  return 0;
}
static int t_wait(lua_State *L)
{
  Thread *t = TH(L);
  if (t->started) { pthread_join(t->th, NULL); t->started = 0; }
  return 0;
}
static int t_isRunning(lua_State *L) { lua_pushboolean(L, TH(L)->running); return 1; }
static int t_getError(lua_State *L)
{
  Thread *t = TH(L);
  int r = 0;
  pthread_mutex_lock(&t->mu);
  if (t->error) { lua_pushstring(L, t->error); r = 1; }
  pthread_mutex_unlock(&t->mu);
  return r;
}

int kv_open_thread(lua_State *L)
{
  static const luaL_Reg fns[] = {
    { "newThread", th_newThread }, { "newChannel", th_newChannel }, { "getChannel", th_getChannel }, { NULL, NULL }
  };
  static const luaL_Reg cm[] = {
    { "push", c_push }, { "supply", c_supply }, { "pop", c_pop }, { "demand", c_demand }, { "peek", c_peek },
    { "getCount", c_getCount }, { "clear", c_clear }, { "hasRead", c_hasRead }, { "performAtomic", c_performAtomic },
    { NULL, NULL }
  };
  static const luaL_Reg tm[] = {
    { "start", t_start }, { "wait", t_wait }, { "isRunning", t_isRunning }, { "getError", t_getError }, { NULL, NULL }
  };
  kv_register_type(L, KV_T_CHANNEL, cm);
  kv_register_type(L, KV_T_THREAD, tm);
  kv_new_module(L, "thread", fns);
  return 0;
}
