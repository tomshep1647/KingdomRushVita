/* klove-vita core: logging, refcounted objects, module tables with logging stubs, the `love` table. */
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kv.h"
#include "kv_plat.h"

/* ------------------------------------------------------------------ logging */
static pthread_mutex_t log_mu = PTHREAD_MUTEX_INITIALIZER;
static char log_path[512];

#ifdef __vita__
#include <psp2/io/fcntl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
/* Vita: sceIo directly (newlib stdio appends lost writes in the Bookworm port). The memory card is slow (about
   3.6 MB/s here) and an open/append/close took ~15-25 ms, so the 10 s perf lines cost 75-99 ms of a frame
   (log_e20, 2026-12-10): lines are queued and a writer thread on another core does the I/O, one open/append/close per
   batch (so a crash keeps everything written so far). The timestamp is taken when the line is logged. */
#define LOG_Q 65536
static char log_q[LOG_Q];
static size_t log_qn, log_dropped;
static pthread_cond_t log_cv = PTHREAD_COND_INITIALIZER;
static int log_thread_up;

static void log_io(const char *buf, size_t n, int trunc)
{
  SceUID fd = sceIoOpen(log_path, SCE_O_WRONLY | SCE_O_CREAT | (trunc ? SCE_O_TRUNC : SCE_O_APPEND), 0666);
  if (fd < 0) return;
  if (n) sceIoWrite(fd, buf, (SceSize)n);
  sceIoClose(fd);
}

static void *log_writer(void *arg)
{
  static char out[LOG_Q + 128];
  (void)arg;
  kv_plat_thread_register("log writer");
  for (;;) {
    size_t n, dropped;
    pthread_mutex_lock(&log_mu);
    while (!log_qn) pthread_cond_wait(&log_cv, &log_mu);
    n = log_qn; memcpy(out, log_q, n); log_qn = 0;
    dropped = log_dropped; log_dropped = 0;
    pthread_mutex_unlock(&log_mu);
    if (dropped) n += (size_t)snprintf(out + n, 128, "[log: %lu bytes of lines dropped, queue full]\n", (unsigned long)dropped);
    log_io(out, n, 0);
  }
  return NULL;
}

/* called with log_mu held */
static void log_file_write(const char *line, int trunc)
{
  char ts[32];
  size_t tn, ln;
  if (trunc) { log_io(NULL, 0, 1); return; }
  if (!log_thread_up) {
    pthread_t th;
    log_thread_up = 1;
    if (pthread_create(&th, NULL, log_writer, NULL) != 0) log_thread_up = -1;
  }
  tn = (size_t)snprintf(ts, sizeof ts, "%9.3f ", sceKernelGetProcessTimeWide() / 1e6);
  ln = strlen(line);
  if (log_thread_up < 0) {   /* no writer thread: write in place, as before */
    char buf[2200];
    size_t n = (size_t)snprintf(buf, sizeof buf, "%s%s\n", ts, line);
    log_io(buf, n < sizeof buf ? n : sizeof buf - 1, 0);
    return;
  }
  if (log_qn + tn + ln + 1 > LOG_Q) { log_dropped += tn + ln + 1; return; }
  memcpy(log_q + log_qn, ts, tn); log_qn += tn;
  memcpy(log_q + log_qn, line, ln); log_qn += ln;
  log_q[log_qn++] = '\n';
  pthread_cond_signal(&log_cv);
}
#else
static void log_file_write(const char *line, int trunc)
{
  FILE *f = fopen(log_path, trunc ? "w" : "a");
  if (!f) return;
  if (line) fprintf(f, "%s\n", line);
  fclose(f);
}
#endif

/* wait (up to 1 s) for queued log lines to reach the file: before a normal exit */
void kv_log_flush(void)
{
#ifdef __vita__
  int i;
  for (i = 0; i < 100; i++) {
    size_t n;
    pthread_mutex_lock(&log_mu);
    n = log_qn;
    pthread_mutex_unlock(&log_mu);
    if (!n) break;
    sceKernelDelayThread(10000);
  }
  sceKernelDelayThread(20000);   /* the batch taken last is being written */
#endif
}

void kv_log_open(const char *path)
{
  snprintf(log_path, sizeof log_path, "%s", path);
  {   /* keep the previous run's log (a relaunch must not wipe the lines of a crash: 2026-12-09) */
    char prev[600];
    snprintf(prev, sizeof prev, "%s.prev", path);
#ifdef __vita__
    sceIoRemove(prev);
    sceIoRename(path, prev);
#else
    rename(path, prev);
#endif
  }
  log_file_write(NULL, 1);  /* truncate per run; open/append/close per line (survives crashes) */
}

static void log_write(const char *prefix, const char *fmt, va_list ap)
{
  char line[2048];
  int n = 0;
  if (prefix) n = snprintf(line, sizeof line, "%s", prefix);
  if (n < 0) n = 0;
  vsnprintf(line + n, sizeof line - (size_t)n, fmt, ap);
  pthread_mutex_lock(&log_mu);
#ifndef __vita__
  fprintf(stderr, "%s\n", line);
#endif
  if (log_path[0]) log_file_write(line, 0);
  pthread_mutex_unlock(&log_mu);
}

void kv_log(const char *fmt, ...)
{
  va_list ap;
  va_start(ap, fmt);
  log_write(NULL, fmt, ap);
  va_end(ap);
}

const char *kv_err_tag(const char *msg)
{
  if (!msg) return "[CPU-bound] ";
  if (strstr(msg, "-bound]")) return "";
  if (strstr(msg, "outofmem") || strstr(msg, "out of memory") || strstr(msg, "not enough memory")) return "[RAM-bound] ";
  if (strstr(msg, "GPU memory")) return "[VMEM-bound] ";
  return "[CPU-bound] ";
}

static void caller_where(lua_State *L, char *buf, size_t n)
{
  lua_Debug ar;
  int level;
  buf[0] = 0;
  /* the first Lua (not C) frame above us */
  for (level = 1; lua_getstack(L, level, &ar); level++) {
    if (lua_getinfo(L, "Sl", &ar) && ar.currentline > 0) {
      snprintf(buf, n, "%s:%d: ", ar.short_src, ar.currentline);
      return;
    }
  }
}

void kv_logl(lua_State *L, const char *fmt, ...)
{
  char where[300];
  va_list ap;
  caller_where(L, where, sizeof where);
  va_start(ap, fmt);
  log_write(where, fmt, ap);
  va_end(ap);
}

/* a small set of "name@file:line" strings already logged */
static char **stub_seen;
static int stub_n, stub_cap;

void kv_stub_once(lua_State *L, const char *name)
{
  char where[300], key[512];
  int i;
  caller_where(L, where, sizeof where);
  snprintf(key, sizeof key, "%s@%s", name, where);
  pthread_mutex_lock(&log_mu);
  for (i = 0; i < stub_n; i++)
    if (strcmp(stub_seen[i], key) == 0) { pthread_mutex_unlock(&log_mu); return; }
  if (stub_n == stub_cap) {
    stub_cap = stub_cap ? stub_cap * 2 : 64;
    stub_seen = realloc(stub_seen, (size_t)stub_cap * sizeof *stub_seen);
  }
  stub_seen[stub_n++] = strdup(key);
  pthread_mutex_unlock(&log_mu);
  kv_log("%s[stub] %s (not implemented, called once here)", where, name);
}

/* ------------------------------------------------------------------ objects */
static const char *type_names[KV_T_COUNT] = {
  "Object", "Image", "Canvas", "Quad", "Font", "SpriteBatch", "ParticleSystem", "Shader",
  "ImageData", "CompressedImageData", "FileData", "Source", "SoundData", "Thread", "Channel",
  "Joystick", "Cursor", "RandomGenerator", "BezierCurve", "File", "Text", "Mesh", "Video"
};

/* supertypes for typeOf() */
static int type_of(int type, const char *name)
{
  if (strcmp(name, "Object") == 0) return 1;
  if (strcmp(name, type_names[type]) == 0) return 1;
  if (strcmp(name, "Drawable") == 0)
    return type == KV_T_IMAGE || type == KV_T_CANVAS || type == KV_T_SPRITEBATCH || type == KV_T_PARTICLES ||
           type == KV_T_TEXT || type == KV_T_MESH || type == KV_T_VIDEO;
  if (strcmp(name, "Texture") == 0) return type == KV_T_IMAGE || type == KV_T_CANVAS;
  if (strcmp(name, "Data") == 0)
    return type == KV_T_IMAGEDATA || type == KV_T_COMPRESSEDDATA || type == KV_T_FILEDATA || type == KV_T_SOUNDDATA;
  return 0;
}

const char *kv_type_name(int type) { return (type >= 0 && type < KV_T_COUNT) ? type_names[type] : "?"; }

void kv_obj_init(KvObj *o, int type, void (*destroy)(KvObj *))
{
  o->type = type;
  o->refs = 1;
  o->destroy = destroy;
}

void kv_obj_retain(KvObj *o)
{
  if (o) __sync_fetch_and_add(&o->refs, 1);
}

void kv_obj_release(KvObj *o)
{
  if (o && __sync_sub_and_fetch(&o->refs, 1) == 0) {
    if (o->destroy) o->destroy(o);
    else free(o);
  }
}

static char mt_key[KV_T_COUNT][32];
/* live Lua userdata per object type (main Lua state; each one is walked by the collector's atomic phase) */
int kv_box_count[KV_T_COUNT];

void kv_box_count_line(char *buf, size_t n)
{
  int t, total = 0;
  size_t o = 0;
  for (t = 0; t < KV_T_COUNT; t++) total += kv_box_count[t];
  o += (size_t)snprintf(buf, n, "%d Lua userdata objects:", total);
  for (t = 1; t < KV_T_COUNT && o < n; t++)
    if (kv_box_count[t]) o += (size_t)snprintf(buf + o, n - o, " %s %d", type_names[t], kv_box_count[t]);
}

void kv_push_obj(lua_State *L, KvObj *o)
{
  KvBox *b;
  if (!o) { lua_pushnil(L); return; }
  b = (KvBox *)lua_newuserdata(L, sizeof *b);
  b->o = o;
  kv_box_count[o->type]++;
  luaL_getmetatable(L, mt_key[o->type]);
  lua_setmetatable(L, -2);
}

KvObj *kv_to_any(lua_State *L, int idx)
{
  KvBox *b = (KvBox *)lua_touserdata(L, idx);
  int i;
  if (!b || !lua_getmetatable(L, idx)) return NULL;
  lua_getfield(L, -1, "__kvtype");
  i = (int)lua_tointeger(L, -1);
  lua_pop(L, 2);
  if (i <= 0 || i >= KV_T_COUNT || !b->o) return NULL;
  return b->o;
}

KvObj *kv_test_obj(lua_State *L, int idx, int type)
{
  KvObj *o = kv_to_any(L, idx);
  if (!o) return NULL;
  if (o->type == type) return o;
  return NULL;
}

KvObj *kv_check_obj(lua_State *L, int idx, int type)
{
  KvObj *o = kv_to_any(L, idx);
  if (!o || o->type != type) {
    luaL_typerror(L, idx, type_names[type]);
    return NULL;
  }
  return o;
}

static int obj_gc(lua_State *L)
{
  KvBox *b = (KvBox *)lua_touserdata(L, 1);
  if (b && b->o) { kv_box_count[b->o->type]--; kv_obj_release(b->o); b->o = NULL; }
  return 0;
}

static int obj_type(lua_State *L)
{
  KvObj *o = kv_to_any(L, 1);
  lua_pushstring(L, o ? type_names[o->type] : "Object");
  return 1;
}

static int obj_typeof(lua_State *L)
{
  KvObj *o = kv_to_any(L, 1);
  lua_pushboolean(L, o && type_of(o->type, luaL_checkstring(L, 2)));
  return 1;
}

static int obj_tostring(lua_State *L)
{
  KvObj *o = kv_to_any(L, 1);
  lua_pushfstring(L, "%s: %p", o ? type_names[o->type] : "Object", (void *)o);
  return 1;
}

static int obj_eq(lua_State *L)
{
  lua_pushboolean(L, kv_to_any(L, 1) == kv_to_any(L, 2));
  return 1;
}

/* a missing method: log once per call site, return nothing */
static int stub_call(lua_State *L)
{
  kv_stub_once(L, lua_tostring(L, lua_upvalueindex(1)));
  return 0;
}

static int stub_index(lua_State *L)
{
  /* upvalue 1: prefix ("love.graphics." or "Image:") */
  const char *k = lua_tostring(L, 2);
  if (!k) return 0;
  lua_pushfstring(L, "%s%s", lua_tostring(L, lua_upvalueindex(1)), k);
  lua_pushcclosure(L, stub_call, 1);
  return 1;
}

void kv_set_funcs(lua_State *L, const luaL_Reg *l)
{
  for (; l && l->name; l++) {
    lua_pushcfunction(L, l->func);
    lua_setfield(L, -2, l->name);
  }
}

void kv_register_type(lua_State *L, int type, const luaL_Reg *methods)
{
  static const luaL_Reg base[] = {
    { "type", obj_type }, { "typeOf", obj_typeof }, { NULL, NULL }
  };
  /* written once (by the main state, before any thread starts): rewriting it from each thread's state raced with
     readers (glibc's snprintf empties the buffer first), so a loader thread could box a Channel with no metatable
     ("attempt to index local 'cin'", then a nil image on the world map: PC, 2026-12-09) */
  if (!mt_key[type][0]) snprintf(mt_key[type], sizeof mt_key[type], "kv.%s", type_names[type]);
  luaL_newmetatable(L, mt_key[type]);
  lua_pushinteger(L, type);
  lua_setfield(L, -2, "__kvtype");
  lua_pushcfunction(L, obj_gc);
  lua_setfield(L, -2, "__gc");
  lua_pushcfunction(L, obj_tostring);
  lua_setfield(L, -2, "__tostring");
  lua_pushcfunction(L, obj_eq);
  lua_setfield(L, -2, "__eq");
  lua_newtable(L);                       /* methods */
  kv_set_funcs(L, base);
  kv_set_funcs(L, methods);
  lua_pushcfunction(L, obj_gc);
  lua_setfield(L, -2, "release");
  lua_newtable(L);                       /* methods' metatable: stubs for anything missing */
  lua_pushfstring(L, "%s:", type_names[type]);
  lua_pushcclosure(L, stub_index, 1);
  lua_setfield(L, -2, "__index");
  lua_setmetatable(L, -2);
  lua_setfield(L, -2, "__index");
  lua_pop(L, 1);
}

void kv_new_module(lua_State *L, const char *name, const luaL_Reg *fns)
{
  /* love table on top */
  lua_newtable(L);
  kv_set_funcs(L, fns);
  lua_newtable(L);
  lua_pushfstring(L, "love.%s.", name);
  lua_pushcclosure(L, stub_index, 1);
  lua_setfield(L, -2, "__index");
  lua_setmetatable(L, -2);
  lua_pushvalue(L, -1);
  lua_setfield(L, -3, name);
  /* also package.loaded["love.<name>"] so require 'love.filesystem' works */
  {
    char full[64];
    snprintf(full, sizeof full, "love.%s", name);
    lua_getglobal(L, "package");
    lua_getfield(L, -1, "loaded");
    lua_pushvalue(L, -3);
    lua_setfield(L, -2, full);
    lua_pop(L, 2);   /* loaded, package */
  }
  lua_pop(L, 1);     /* module */
}

/* ------------------------------------------------------------------ the love table */
static int love_getVersion(lua_State *L)
{
  lua_pushinteger(L, 0);
  lua_pushinteger(L, 10);
  lua_pushinteger(L, 2);
  lua_pushstring(L, "Super Toast");
  return 4;
}

void kv_open_love(lua_State *L, int main_thread)
{
  luaL_openlibs(L);
  lua_getglobal(L, "love");
  if (lua_isnil(L, -1)) {
    lua_pop(L, 1);
    lua_newtable(L);
    lua_pushvalue(L, -1);
    lua_setglobal(L, "love");
  }
  lua_pushcfunction(L, love_getVersion);
  lua_setfield(L, -2, "getVersion");
  lua_pushinteger(L, 0);  lua_setfield(L, -2, "_version_major");
  lua_pushinteger(L, 10); lua_setfield(L, -2, "_version_minor");
  lua_pushinteger(L, 2);  lua_setfield(L, -2, "_version_revision");
  lua_pushstring(L, "0.10.2"); lua_setfield(L, -2, "_version");
  lua_pushstring(L, "Super Toast"); lua_setfield(L, -2, "_version_codename");
  lua_pushstring(L, "Windows"); lua_setfield(L, -2, "_os");   /* what the GOG build saw */
  lua_getglobal(L, "package");
  lua_getfield(L, -1, "loaded");
  lua_pushvalue(L, -3);
  lua_setfield(L, -2, "love");
  lua_pop(L, 2);

  kv_preload_utf8(L);   /* LÖVE bundles Lua 5.3's utf8 library as require('utf8') */

  /* thread-safe modules (also opened in love.thread states) */
  kv_open_filesystem(L);
  kv_open_timer(L);
  kv_open_image(L);
  kv_open_sound(L);
  kv_open_thread(L);
  kv_open_math(L);
  kv_open_system(L);
  kv_open_event(L);
  kv_open_audio(L);   /* the game's sound loader threads call love.audio.newSource */
  if (main_thread) {
    kv_open_window(L);
    kv_open_graphics(L);
    kv_open_mouse(L);
    kv_open_keyboard(L);
    kv_open_joystick(L);
    kv_open_touch(L);
    kv_open_video(L);
  }
  lua_pop(L, 1);
}
