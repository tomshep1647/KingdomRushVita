/* __kv_gcinfo(): LuaJIT's collector state, for the GC stall log (which phase a slow collectgarbage("step") was in).
 * Reads the VM's own structs (lj_obj.h), so it is built against the same LuaJIT as the rest (2.0 or 2.1). */
#include "lj_obj.h"
#include "lauxlib.h"
#include "luajit.h"

static const char *const gc_state_name[] = { "pause", "propagate", "atomic", "sweepstring", "sweep", "finalize" };

static int kv_gcinfo(lua_State *L)
{
  global_State *g = G(L);
  int s = g->gc.state;
  lua_pushstring(L, s >= 0 && s < (int)(sizeof gc_state_name / sizeof *gc_state_name) ? gc_state_name[s] : "?");
#if LUAJIT_VERSION_NUM < 20100
  lua_pushnumber(L, (lua_Number)g->strnum);   /* interned strings (the atomic phase and the string sweep walk them) */
#else
  lua_pushnumber(L, (lua_Number)g->str.num);
#endif
  lua_pushnumber(L, (lua_Number)g->gc.total / 1024);
  lua_pushnumber(L, (lua_Number)g->gc.debt / 1024);
  lua_pushnumber(L, (lua_Number)g->gc.stepmul);
  lua_pushnumber(L, (lua_Number)g->gc.pause);
  return 6;
}

/* Filled only by a diagnostic LuaJIT build (lj_gc.c timing the atomic phase); absent (NULL) in normal builds. */
extern double kvd_at[6] __attribute__((weak));
extern int kvd_cnt[4] __attribute__((weak));
extern int kvd_seq __attribute__((weak));
extern double kvd_st[6] __attribute__((weak));
extern int kvd_n[6] __attribute__((weak));

/* __kv_gcstates(): ms spent and steps taken in each collector state so far (diagnostic LuaJIT only) */
static int kv_gcstates(lua_State *L)
{
  int i;
  if (&kvd_n == NULL) return 0;
  lua_createtable(L, 12, 0);
  for (i = 0; i < 6; i++) {
    lua_pushnumber(L, kvd_st[i]); lua_rawseti(L, -2, i * 2 + 1);
    lua_pushnumber(L, kvd_n[i]); lua_rawseti(L, -2, i * 2 + 2);
  }
  return 1;
}

/* __kv_gcatomic(): seq, total ms, then the parts (uv+gray, weak+roots, grayagain, udata, clearweak) and counts */
static int kv_gcatomic(lua_State *L)
{
  int i;
  if (&kvd_seq == NULL) return 0;
  lua_pushinteger(L, kvd_seq);
  for (i = 0; i < 6; i++) lua_pushnumber(L, kvd_at[i]);
  for (i = 0; i < 3; i++) lua_pushinteger(L, kvd_cnt[i]);
  return 10;
}

/* __kv_tabsize(t): allocated array and hash slots (the collector walks all of them, used or not) */
static int kv_tabsize(lua_State *L)
{
  GCtab *t;
  luaL_checktype(L, 1, LUA_TTABLE);
  t = tabV(L->base);
  lua_pushnumber(L, (lua_Number)t->asize);
  lua_pushnumber(L, (lua_Number)(t->hmask ? t->hmask + 1 : 0));
  return 2;
}

void kv_gcinfo_open(lua_State *L)
{
  lua_pushcfunction(L, kv_tabsize);
  lua_setglobal(L, "__kv_tabsize");
  lua_pushcfunction(L, kv_gcatomic);
  lua_setglobal(L, "__kv_gcatomic");
  lua_pushcfunction(L, kv_gcstates);
  lua_setglobal(L, "__kv_gcstates");
  lua_pushcfunction(L, kv_gcinfo);
  lua_setglobal(L, "__kv_gcinfo");
}
