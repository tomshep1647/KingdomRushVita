/* require('utf8'): the Lua 5.3 utf8 API (char, charpattern, codes, codepoint, len, offset) for LuaJIT,
 * as LÖVE 0.10.2 provides it. Positions are 1-based byte indices; negative indices count from the end. */
#include <string.h>

#include "kv.h"

#define MAXUNICODE 0x10FFFF
#define iscont(p) ((*(const unsigned char *)(p) & 0xC0) == 0x80)

/* decode one sequence at s; returns pointer past it, or NULL if invalid */
static const char *decode(const char *s, unsigned *val)
{
  static const unsigned limits[] = { 0xFF, 0x7F, 0x7FF, 0xFFFF };
  unsigned c = (unsigned char)s[0], res = 0;
  if (c < 0x80) res = c;
  else {
    int count = 0;
    for (; c & 0x40; c <<= 1) {
      unsigned cc = (unsigned char)s[++count];
      if ((cc & 0xC0) != 0x80) return NULL;
      res = (res << 6) | (cc & 0x3F);
    }
    res |= ((c & 0x7F) << (count * 5));
    if (count > 3 || res > MAXUNICODE || res <= limits[count]) return NULL;
    s += count;
  }
  if (val) *val = res;
  return s + 1;
}

static lua_Integer posrel(lua_Integer pos, size_t len)
{
  if (pos >= 0) return pos;
  if ((size_t)-pos > len) return 0;
  return (lua_Integer)len + pos + 1;
}

static int u_len(lua_State *L)
{
  size_t len;
  const char *s = luaL_checklstring(L, 1, &len);
  lua_Integer i = posrel(luaL_optinteger(L, 2, 1), len), j = posrel(luaL_optinteger(L, 3, -1), len);
  lua_Integer n = 0;
  luaL_argcheck(L, 1 <= i && --i <= (lua_Integer)len, 2, "initial position out of string");
  luaL_argcheck(L, --j < (lua_Integer)len, 3, "final position out of string");
  while (i <= j) {
    const char *s1 = decode(s + i, NULL);
    if (!s1) { lua_pushnil(L); lua_pushinteger(L, i + 1); return 2; }
    i = s1 - s;
    n++;
  }
  lua_pushinteger(L, n);
  return 1;
}

static int u_codepoint(lua_State *L)
{
  size_t len;
  const char *s = luaL_checklstring(L, 1, &len);
  lua_Integer i = posrel(luaL_optinteger(L, 2, 1), len), j = posrel(luaL_optinteger(L, 3, i), len);
  const char *se;
  int n = 0;
  luaL_argcheck(L, i >= 1, 2, "out of range");
  luaL_argcheck(L, j <= (lua_Integer)len, 3, "out of range");
  if (i > j) return 0;
  luaL_checkstack(L, (int)(j - i + 1), "string slice too long");
  se = s + j;
  for (s += i - 1; s < se;) {
    unsigned code;
    s = decode(s, &code);
    if (!s) return luaL_error(L, "invalid UTF-8 code");
    lua_pushinteger(L, code);
    n++;
  }
  return n;
}

static void pushutfchar(lua_State *L, lua_Integer code)
{
  char buf[8];
  unsigned x = (unsigned)code;
  int n = 0;
  luaL_argcheck(L, code >= 0 && code <= MAXUNICODE, 1, "value out of range");
  if (x < 0x80) buf[n++] = (char)x;
  else if (x < 0x800) { buf[n++] = (char)(0xC0 | (x >> 6)); buf[n++] = (char)(0x80 | (x & 0x3F)); }
  else if (x < 0x10000) {
    buf[n++] = (char)(0xE0 | (x >> 12)); buf[n++] = (char)(0x80 | ((x >> 6) & 0x3F)); buf[n++] = (char)(0x80 | (x & 0x3F));
  } else {
    buf[n++] = (char)(0xF0 | (x >> 18)); buf[n++] = (char)(0x80 | ((x >> 12) & 0x3F));
    buf[n++] = (char)(0x80 | ((x >> 6) & 0x3F)); buf[n++] = (char)(0x80 | (x & 0x3F));
  }
  lua_pushlstring(L, buf, (size_t)n);
}

static int u_char_(lua_State *L)
{
  int n = lua_gettop(L), i;
  luaL_Buffer b;
  if (n == 1) { pushutfchar(L, luaL_checkinteger(L, 1)); return 1; }
  luaL_buffinit(L, &b);
  for (i = 1; i <= n; i++) {
    pushutfchar(L, luaL_checkinteger(L, i));
    luaL_addvalue(&b);
  }
  luaL_pushresult(&b);
  return 1;
}

static int u_offset(lua_State *L)
{
  size_t len;
  const char *s = luaL_checklstring(L, 1, &len);
  lua_Integer n = luaL_checkinteger(L, 2);
  lua_Integer i = (n >= 0) ? 1 : (lua_Integer)len + 1;
  i = posrel(luaL_optinteger(L, 3, i), len);
  luaL_argcheck(L, 1 <= i && --i <= (lua_Integer)len, 3, "position out of range");
  if (n == 0) {
    while (i > 0 && iscont(s + i)) i--;
  } else {
    if (iscont(s + i)) return luaL_error(L, "initial position is a continuation byte");
    if (n < 0) {
      while (n < 0 && i > 0) {
        do { i--; } while (i > 0 && iscont(s + i));
        n++;
      }
    } else {
      n--;
      while (n > 0 && i < (lua_Integer)len) {
        do { i++; } while (iscont(s + i));
        n--;
      }
    }
  }
  if (n == 0) lua_pushinteger(L, i + 1);
  else lua_pushnil(L);
  return 1;
}

static int iter_aux(lua_State *L)
{
  size_t len;
  const char *s = luaL_checklstring(L, 1, &len);
  lua_Integer n = lua_tointeger(L, 2) - 1;
  if (n < 0) n = 0;
  else if (n < (lua_Integer)len) { n++; while (iscont(s + n)) n++; }
  if (n >= (lua_Integer)len) return 0;
  {
    unsigned code;
    const char *next = decode(s + n, &code);
    if (!next || iscont(next)) return luaL_error(L, "invalid UTF-8 code");
    lua_pushinteger(L, n + 1);
    lua_pushinteger(L, code);
    return 2;
  }
}

static int u_codes(lua_State *L)
{
  luaL_argcheck(L, !iscont(luaL_checkstring(L, 1)), 1, "invalid UTF-8 code");
  lua_pushcfunction(L, iter_aux);
  lua_pushvalue(L, 1);
  lua_pushinteger(L, 0);
  return 3;
}

static int luaopen_utf8(lua_State *L)
{
  static const luaL_Reg f[] = {
    { "offset", u_offset }, { "codepoint", u_codepoint }, { "char", u_char_ },
    { "len", u_len }, { "codes", u_codes }, { NULL, NULL } };
  lua_newtable(L);
  luaL_register(L, NULL, f);
  lua_pushlstring(L, "[\0-\x7F\xC2-\xF4][\x80-\xBF]*", 14);
  lua_setfield(L, -2, "charpattern");
  return 1;
}

void kv_preload_utf8(lua_State *L)
{
  lua_getglobal(L, "package");
  lua_getfield(L, -1, "preload");
  lua_pushcfunction(L, luaopen_utf8);
  lua_setfield(L, -2, "utf8");
  lua_pop(L, 2);
}
