/* T2 load test: every .lua file under a directory goes through luaL_loadbuffer (LuaJIT 2.0.5).
 * The game's .lua files are LuaJIT 2.0 bytecode; loading checks header, version and every prototype.
 * Prints failures with their message and a summary line; exit status 1 if any file fails. */
#define _DEFAULT_SOURCE
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
#include "luajit.h"

static int n_ok, n_fail, n_bc, n_src;
static unsigned long bytes;

static char *slurp(const char *path, size_t *len)
{
  FILE *f = fopen(path, "rb");
  char *buf;
  long n;
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  n = ftell(f);
  fseek(f, 0, SEEK_SET);
  buf = malloc(n > 0 ? (size_t)n : 1);
  if (buf && n > 0 && fread(buf, 1, (size_t)n, f) != (size_t)n) { free(buf); buf = NULL; }
  fclose(f);
  *len = (size_t)n;
  return buf;
}

static void load_one(lua_State *L, const char *path, const char *rel)
{
  size_t len;
  char *buf = slurp(path, &len);
  char name[1024];
  if (!buf) { printf("FAIL %s: cannot read\n", rel); n_fail++; return; }
  if (len >= 3 && buf[0] == 0x1b && buf[1] == 'L' && buf[2] == 'J') n_bc++; else n_src++;
  snprintf(name, sizeof name, "@%s", rel);
  if (luaL_loadbuffer(L, buf, len, name) != 0) {
    printf("FAIL %s: %s\n", rel, lua_tostring(L, -1));
    n_fail++;
  } else {
    n_ok++;
  }
  bytes += (unsigned long)len;
  lua_settop(L, 0);
  free(buf);
}

static void walk(lua_State *L, const char *dir, const char *rel)
{
  DIR *d = opendir(dir);
  struct dirent *e;
  if (!d) return;
  while ((e = readdir(d)) != NULL) {
    char path[1024], r[1024];
    struct stat st;
    size_t n;
    if (e->d_name[0] == '.') continue;
    snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
    snprintf(r, sizeof r, "%s%s%s", rel, *rel ? "/" : "", e->d_name);
    if (stat(path, &st) != 0) continue;
    if (S_ISDIR(st.st_mode)) { walk(L, path, r); continue; }
    n = strlen(e->d_name);
    if (n > 4 && strcmp(e->d_name + n - 4, ".lua") == 0) load_one(L, path, r);
  }
  closedir(d);
}

int main(int argc, char **argv)
{
  lua_State *L;
  if (argc < 2) { fprintf(stderr, "usage: %s GAMEDIR\n", argv[0]); return 2; }
  L = luaL_newstate();
  luaL_openlibs(L);
  walk(L, argv[1], "");
  printf("loadtest (%s): %d files (%d bytecode, %d source, %lu bytes): %d loaded, %d failed\n",
         LUAJIT_VERSION, n_ok + n_fail, n_bc, n_src, bytes, n_ok, n_fail);
  lua_close(L);
  return (n_fail == 0 && n_ok > 0) ? 0 : 1;
}
