/* klove-vita: a LÖVE 0.10.2-compatible runtime for the owner's Kingdom Rush (GOG), PC and PS Vita.
 * (Our C sources live in src/kv/ and use the kv_ prefix, to keep them apart from the game's own lib/klove Lua files.)
 *
 * Shared declarations: logging, object headers, module registration. */
#ifndef KV_H
#define KV_H

#include <stddef.h>
#include <stdint.h>
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"

/* ---- logging (kv_log.c) ----
 * Every perf/error line names what is bound, per the project rules: kv_log_tag("[CPU-bound] main-thread stall", ...). */
void kv_log_open(const char *path);
void kv_log(const char *fmt, ...);
void kv_log_flush(void);   /* Vita: wait for the log writer thread to drain its queue (before exit) */
void kv_logl(lua_State *L, const char *fmt, ...);   /* prefixed with the Lua caller's file:line */
/* The bound tag for an error message: "" if it already carries one, "[RAM-bound] " for out-of-memory messages,
   "[VMEM-bound] " for GPU memory, else "[CPU-bound] " (a script error on the CPU, not a performance limit). */
const char *kv_err_tag(const char *msg);
/* Log once per (name, call site): for stubs and unimplemented options. */
void kv_stub_once(lua_State *L, const char *name);

/* ---- objects ----
 * Every LÖVE object is a refcounted C struct starting with KvObj; Lua holds it in a userdata box (KvBox).
 * Refcounts let objects cross threads through Channels (ImageData from the loader threads). */
enum {
  KV_T_NONE, KV_T_IMAGE, KV_T_CANVAS, KV_T_QUAD, KV_T_FONT, KV_T_SPRITEBATCH, KV_T_PARTICLES, KV_T_SHADER,
  KV_T_IMAGEDATA, KV_T_COMPRESSEDDATA, KV_T_FILEDATA, KV_T_SOURCE, KV_T_SOUNDDATA, KV_T_THREAD, KV_T_CHANNEL,
  KV_T_JOYSTICK, KV_T_CURSOR, KV_T_RNG, KV_T_BEZIER, KV_T_FILE, KV_T_TEXT, KV_T_MESH, KV_T_VIDEO, KV_T_COUNT
};

typedef struct KvObj KvObj;
struct KvObj {
  int type;
  volatile int refs;
  void (*destroy)(KvObj *o);
};

typedef struct { KvObj *o; } KvBox;

void kv_obj_init(KvObj *o, int type, void (*destroy)(KvObj *));
void kv_obj_retain(KvObj *o);
void kv_obj_release(KvObj *o);
/* Push a new userdata box holding o (takes one reference). */
void kv_push_obj(lua_State *L, KvObj *o);
/* Check argument idx is an object of type t (or one of the texture types if t == KV_T_IMAGE and allow_canvas). */
KvObj *kv_check_obj(lua_State *L, int idx, int type);
KvObj *kv_test_obj(lua_State *L, int idx, int type);
KvObj *kv_to_any(lua_State *L, int idx);        /* any kv object or NULL */
const char *kv_type_name(int type);
void kv_box_count_line(char *buf, size_t n);   /* live userdata per type, for the perf log */
/* Register the metatable of a type: methods + standard type()/typeOf()/release()/__gc/__tostring. */
void kv_register_type(lua_State *L, int type, const luaL_Reg *methods);

/* ---- modules ---- each opens love.<name> into the table on top of the stack (the love table) */
int kv_open_filesystem(lua_State *L);
int kv_open_timer(lua_State *L);
int kv_open_event(lua_State *L);
int kv_open_window(lua_State *L);
int kv_open_graphics(lua_State *L);
int kv_open_image(lua_State *L);
int kv_open_audio(lua_State *L);
int kv_open_sound(lua_State *L);
int kv_open_mouse(lua_State *L);
int kv_open_keyboard(lua_State *L);
int kv_open_joystick(lua_State *L);
int kv_open_touch(lua_State *L);
int kv_open_thread(lua_State *L);
int kv_open_math(lua_State *L);
int kv_open_system(lua_State *L);
int kv_open_video(lua_State *L);

/* Make a module table: functions + an __index that returns a logging stub for anything missing. */
void kv_new_module(lua_State *L, const char *name, const luaL_Reg *fns);

/* Install `love` (with the thread-safe modules) into a fresh state: used by the main state and by love.thread. */
void kv_open_love(lua_State *L, int main_thread);
void kv_preload_utf8(lua_State *L);   /* kv_utf8.c */

/* ---- filesystem (kv_fs.c) ---- */
void kv_fs_set_source(const char *dir);
void kv_fs_set_overlay(const char *dir);   /* files there replace the source's (ignored if the folder is missing) */
const char *kv_fs_source(void);
const char *kv_fs_save_dir(void);
/* Read a file through the virtual filesystem (save dir first, then source, then mounts). malloc'ed, NUL-terminated. */
char *kv_fs_read(const char *path, size_t *len);
int kv_fs_exists(const char *path, int *is_dir);

/* ---- time (platform) ---- */
double kv_time(void);
void kv_sleep(double s);

/* ---- utilities ---- */
#define KV_MIN(a, b) ((a) < (b) ? (a) : (b))
#define KV_MAX(a, b) ((a) > (b) ? (a) : (b))
#define KV_CLAMP(x, a, b) ((x) < (a) ? (a) : (x) > (b) ? (b) : (x))
void kv_set_funcs(lua_State *L, const luaL_Reg *l);  /* luaL_setfuncs for 5.1 */

#endif
