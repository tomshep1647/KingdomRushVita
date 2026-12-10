/* love.filesystem (0.10.2): the game's files from the source directory (build/game on PC, ux0:data/kingdomrush/game on the
 * Vita) plus mounted directories, and a writable save directory that is searched first, as LÖVE does. */
#define _DEFAULT_SOURCE
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "kv.h"

#define MAX_MOUNTS 16
static char source_dir[512] = ".";
static char save_root[512] = "build/save";   /* KV_SAVE_ROOT overrides; the identity is appended */
static char identity[128] = "lovegame";
static char save_dir[700];
static char require_path[512] = "?.lua;?/init.lua";
static struct { char real[512]; char point[256]; } mounts[MAX_MOUNTS];
static int n_mounts;

/* ------------------------------------------------------------------ read-only zip source (stored entries only)
 * The game folder can be one uncompressed .zip (one upload to the Vita, one open file); its entries appear under the
 * zip's own path, e.g. "ux0:data/kingdomrush/game.zip/main.lua". PNG/OGG are already compressed, so "store" costs nothing. */
#include <pthread.h>
typedef struct { char *name; uint32_t hash; long off; long size; int is_dir; } ZEnt;
static FILE *zip_f;
static char zip_path[512];
static size_t zip_plen;
static ZEnt *zents;
static uint32_t zcap, zcount;
static pthread_mutex_t zip_mu = PTHREAD_MUTEX_INITIALIZER;

static uint32_t zhash(const char *s) { uint32_t h = 2166136261u; while (*s) { h ^= (uint8_t)*s++; h *= 16777619u; } return h; }

static ZEnt *zfind(const char *name)
{
  uint32_t h, i;
  if (!zcap) return NULL;
  h = zhash(name);
  for (i = h & (zcap - 1); zents[i].name; i = (i + 1) & (zcap - 1))
    if (zents[i].hash == h && strcmp(zents[i].name, name) == 0) return &zents[i];
  return NULL;
}

static void zadd(const char *name, long off, long size, int is_dir)
{
  uint32_t h = zhash(name), i;
  if (zfind(name)) return;
  for (i = h & (zcap - 1); zents[i].name; i = (i + 1) & (zcap - 1)) {}
  zents[i].name = strdup(name); zents[i].hash = h; zents[i].off = off; zents[i].size = size; zents[i].is_dir = is_dir;
  zcount++;
}

static uint32_t rd16(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | (rd16(p + 2) << 16); }

static int zip_open(const char *path)
{
  uint8_t tail[65557], *cd = NULL;
  long fsize, tlen, i;
  uint32_t n, cdsize, cdoff, k, pos = 0;
  if (!(zip_f = fopen(path, "rb"))) { kv_log("zip %s: cannot open", path); return 0; }
  fseek(zip_f, 0, SEEK_END); fsize = ftell(zip_f);
  tlen = fsize < (long)sizeof tail ? fsize : (long)sizeof tail;
  fseek(zip_f, fsize - tlen, SEEK_SET);
  if (fread(tail, 1, (size_t)tlen, zip_f) != (size_t)tlen) return 0;
  for (i = tlen - 22; i >= 0 && rd32(tail + i) != 0x06054b50; i--) {}
  if (i < 0) { kv_log("zip %s: no end of central directory", path); return 0; }
  n = rd16(tail + i + 10); cdsize = rd32(tail + i + 12); cdoff = rd32(tail + i + 16);
  for (zcap = 16; zcap < n * 4; zcap <<= 1) {}
  zents = (ZEnt *)calloc(zcap, sizeof *zents);
  cd = (uint8_t *)malloc(cdsize);
  fseek(zip_f, (long)cdoff, SEEK_SET);
  if (fread(cd, 1, cdsize, zip_f) != cdsize) { free(cd); return 0; }
  for (k = 0; k < n && pos + 46 <= cdsize; k++) {
    uint8_t *e = cd + pos, lh[30];
    uint32_t method = rd16(e + 10), csize = rd32(e + 20), usize = rd32(e + 24);
    uint32_t nl = rd16(e + 28), xl = rd16(e + 30), cl = rd16(e + 32), lho = rd32(e + 42);
    char name[512], *s;
    snprintf(name, sizeof name, "%.*s", (int)nl, (const char *)e + 46);
    pos += 46 + nl + xl + cl;
    if (name[0] && name[strlen(name) - 1] == '/') { name[strlen(name) - 1] = 0; zadd(name, 0, 0, 1); continue; }
    if (method != 0 || csize != usize) { kv_log("zip %s: %s is compressed (method %u); repack with zip -0", path, name, method); continue; }
    fseek(zip_f, (long)lho, SEEK_SET);
    if (fread(lh, 1, 30, zip_f) != 30 || rd32(lh) != 0x04034b50) continue;
    zadd(name, (long)lho + 30 + rd16(lh + 26) + rd16(lh + 28), (long)usize, 0);
    for (s = strrchr(name, '/'); s; s = strrchr(name, '/')) { *s = 0; zadd(name, 0, 0, 1); }   /* parent dirs */
  }
  free(cd);
  snprintf(zip_path, sizeof zip_path, "%s", path);
  zip_plen = strlen(zip_path);
  kv_log("zip %s: %u entries", path, zcount);
  return 1;
}

/* the entry name for a real path inside the zip, or NULL */
static const char *zip_rel(const char *real)
{
  if (!zip_f || strncmp(real, zip_path, zip_plen) != 0) return NULL;
  if (real[zip_plen] == 0) return "";
  return real[zip_plen] == '/' ? real + zip_plen + 1 : NULL;
}

/* stat() over real paths and zip entries: 1 if it exists */
static int vstat(const char *real, int *is_dir, long *size, long *mtime)
{
  struct stat st;
  const char *rel = zip_rel(real);
  if (rel) {
    ZEnt *z = rel[0] ? zfind(rel) : NULL;
    if (!rel[0]) { if (is_dir) *is_dir = 1; if (size) *size = 0; if (mtime) *mtime = 0; return 1; }
    if (!z) return 0;
    if (is_dir) *is_dir = z->is_dir;
    if (size) *size = z->size;
    if (mtime) *mtime = 0;
    return 1;
  }
  if (stat(real, &st) != 0) return 0;
  if (is_dir) *is_dir = S_ISDIR(st.st_mode);
  if (size) *size = (long)st.st_size;
  if (mtime) *mtime = (long)st.st_mtime;
  return 1;
}

static pthread_t main_tid;   /* set in kv_fs_set_source (main thread) */

#ifdef __vita__
/* Reads through newlib stdio measured 3.6 MB/s on the Vita (log_e20: a 4 MB atlas in 1.1 s; slower still when two
   threads read). Straight sceIo calls in big blocks, and sceIoPread for the zip (an offset per call: no shared file
   position, so no lock between the loader threads). */
#include <psp2/io/fcntl.h>
#define IO_CHUNK (1024 * 1024)
static SceUID zip_fd = -1;
static int io_read_all(SceUID fd, char *buf, size_t n, SceOff off, int pread)
{
  size_t got = 0;
  while (got < n) {
    size_t want = n - got > IO_CHUNK ? IO_CHUNK : n - got;
    int r = pread ? sceIoPread(fd, buf + got, (SceSize)want, off + (SceOff)got) : sceIoRead(fd, buf + got, (SceSize)want);
    if (r <= 0) return 0;
    got += (size_t)r;
  }
  return 1;
}
#endif

static char *zip_read(const char *rel, size_t *len)
{
  ZEnt *z = zfind(rel);
  char *buf;
  if (!z || z->is_dir) return NULL;
  buf = (char *)malloc((size_t)z->size + 1);
  if (!buf) return NULL;
#ifdef __vita__
  if (zip_fd < 0) zip_fd = sceIoOpen(zip_path, SCE_O_RDONLY, 0);
  if (zip_fd >= 0) {
    if (z->size > 0 && !io_read_all(zip_fd, buf, (size_t)z->size, (SceOff)z->off, 1)) { free(buf); return NULL; }
    buf[z->size] = 0;
    if (len) *len = (size_t)z->size;
    return buf;
  }
#endif
  pthread_mutex_lock(&zip_mu);
  fseek(zip_f, z->off, SEEK_SET);
  if (z->size > 0 && fread(buf, 1, (size_t)z->size, zip_f) != (size_t)z->size) { free(buf); buf = NULL; }
  pthread_mutex_unlock(&zip_mu);
  if (buf) { buf[z->size] = 0; if (len) *len = (size_t)z->size; }
  return buf;
}

void kv_fs_set_source(const char *dir)
{
  size_t n = strlen(dir);
  main_tid = pthread_self();
  snprintf(source_dir, sizeof source_dir, "%s", dir);
  if (n > 4 && strcmp(dir + n - 4, ".zip") == 0 && !zip_open(dir)) kv_log("error: game zip %s unusable, nothing will load", dir);
}
/* a folder whose files take priority over the source's files of the same path (only files: listings come from the
   source). The Vita's data updates go there, so a changed file is not a new 280 MB zip upload. */
/* Several may be set; the first set wins (the LuaJIT 2.1 build puts its converted bytecode before the data updates). */
#define MAX_OVERLAYS 4
static char overlay_dirs[MAX_OVERLAYS][512];
static int n_overlays;
void kv_fs_set_overlay(const char *dir)
{
  struct stat st;
  if (n_overlays < MAX_OVERLAYS && stat(dir, &st) == 0 && S_ISDIR(st.st_mode)) {
    snprintf(overlay_dirs[n_overlays++], sizeof overlay_dirs[0], "%s", dir);
    kv_log("overlay %s: its files replace the game's", dir);
  }
}
const char *kv_fs_source(void) { return source_dir; }
const char *kv_fs_save_dir(void) { return save_dir; }

void kv_fs_set_save_root(const char *dir) { snprintf(save_root, sizeof save_root, "%s", dir); }

static void mkdirs(const char *path)
{
  char tmp[1024];
  char *p;
  snprintf(tmp, sizeof tmp, "%s", path);
  for (p = tmp + 1; *p; p++) {
    if (*p == '/') {
      if (p > tmp && p[-1] == ':') continue;   /* "ux0:/" */
      *p = 0;
      mkdir(tmp, 0777);
      *p = '/';
    }
  }
  mkdir(tmp, 0777);
}

static void update_save_dir(void)
{
  snprintf(save_dir, sizeof save_dir, "%s/%s", save_root, identity);
}

/* normalize a LÖVE path: no leading '/', no "./" parts, no trailing '/' */
static void norm(const char *in, char *out, size_t n)
{
  size_t o = 0;
  while (*in == '/') in++;
  while (*in && o + 1 < n) {
    if (in[0] == '.' && (in[1] == '/' || in[1] == 0) && (o == 0 || out[o - 1] == '/')) {
      in += in[1] ? 2 : 1;
      continue;
    }
    if (in[0] == '/' && o > 0 && out[o - 1] == '/') { in++; continue; }
    out[o++] = *in++;
  }
  while (o > 0 && out[o - 1] == '/') o--;
  out[o] = 0;
}

/* Find the real path of a virtual path; returns 1 and fills real, is_dir. Order: save dir, source, mounts. */
static int resolve(const char *vpath, char *real, size_t n, int *is_dir)
{
  char p[700];
  int i;
  norm(vpath, p, sizeof p);
  if (save_dir[0]) {
    snprintf(real, n, "%s%s%s", save_dir, p[0] ? "/" : "", p);
    if (vstat(real, is_dir, NULL, NULL)) return 1;
  }
  for (i = 0; p[0] && i < n_overlays; i++) {   /* loose files that replace the source's (data updates without a new zip) */
    int d = 0;
    snprintf(real, n, "%s/%s", overlay_dirs[i], p);
    if (vstat(real, &d, NULL, NULL) && !d) { if (is_dir) *is_dir = 0; return 1; }
  }
  snprintf(real, n, "%s%s%s", source_dir, p[0] ? "/" : "", p);
  if (vstat(real, is_dir, NULL, NULL)) return 1;
  for (i = 0; i < n_mounts; i++) {
    size_t pl = strlen(mounts[i].point);
    const char *rest;
    if (pl && strncmp(p, mounts[i].point, pl) != 0) continue;
    if (pl && p[pl] != 0 && p[pl] != '/') continue;
    rest = p + pl;
    while (*rest == '/') rest++;
    snprintf(real, n, "%s%s%s", mounts[i].real, rest[0] ? "/" : "", rest);
    if (vstat(real, is_dir, NULL, NULL)) return 1;
  }
  return 0;
}

int kv_fs_exists(const char *path, int *is_dir)
{
  char real[1024];
  return resolve(path, real, sizeof real, is_dir);
}

/* a slow read (memory card speed) is logged: loading stalls are mostly big texture files */
static void note_read(const char *what, size_t n, double t0)
{
  double ms = (kv_time() - t0) * 1000;
  if (ms > 40)
    kv_log("[bandwidth-bound] storage read: %s, %lu KB in %.0f ms (%.1f MB/s)%s", what, (unsigned long)(n / 1024), ms,
           n / 1048576.0 / (ms / 1000), pthread_equal(pthread_self(), main_tid) ? " on the main thread" : " (loader thread)");
}

static char *read_real(const char *real, size_t *len)
{
  FILE *f;
  char *buf;
  long n;
  double t0 = kv_time();
  const char *rel = zip_rel(real);
  if (rel) {
    buf = zip_read(rel, len);
    if (buf && len) note_read(rel, *len, t0);
    return buf;
  }
#ifdef __vita__
  {
    SceUID fd = sceIoOpen(real, SCE_O_RDONLY, 0);
    SceOff sz;
    if (fd < 0) return NULL;
    sz = sceIoLseek(fd, 0, SCE_SEEK_END);
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    buf = sz >= 0 ? (char *)malloc((size_t)sz + 1) : NULL;
    if (buf && sz > 0 && !io_read_all(fd, buf, (size_t)sz, 0, 0)) { free(buf); buf = NULL; }
    sceIoClose(fd);
    if (buf) { buf[sz] = 0; if (len) *len = (size_t)sz; note_read(real, (size_t)sz, t0); }
    return buf;
  }
#endif
  if (!(f = fopen(real, "rb"))) return NULL;
  fseek(f, 0, SEEK_END);
  n = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (n < 0) { fclose(f); return NULL; }
  if (n > 65536) setvbuf(f, NULL, _IONBF, 0);   /* big files: one read straight into our buffer, no 1 KB stdio steps */
  buf = (char *)malloc((size_t)n + 1);
  if (buf && n > 0 && fread(buf, 1, (size_t)n, f) != (size_t)n) { free(buf); buf = NULL; }
  fclose(f);
  if (buf) { buf[n] = 0; if (len) *len = (size_t)n; note_read(real, (size_t)n, t0); }
  return buf;
}

char *kv_fs_read(const char *path, size_t *len)
{
  char real[1024];
  int dir = 0;
  if (!resolve(path, real, sizeof real, &dir) || dir) return NULL;
  return read_real(real, len);
}

/* ------------------------------------------------------------------ FileData */
typedef struct { KvObj o; char *data; size_t len; char name[256]; } FileData;

static void filedata_destroy(KvObj *o) { FileData *f = (FileData *)o; free(f->data); free(f); }

void *kv_filedata_new(const char *data, size_t len, const char *name)
{
  FileData *f = (FileData *)calloc(1, sizeof *f);
  kv_obj_init(&f->o, KV_T_FILEDATA, filedata_destroy);
  f->data = (char *)malloc(len + 1);
  memcpy(f->data, data, len);
  f->data[len] = 0;
  f->len = len;
  snprintf(f->name, sizeof f->name, "%s", name ? name : "");
  return f;
}

const char *kv_filedata_get(KvObj *o, size_t *len, const char **name)
{
  FileData *f = (FileData *)o;
  if (len) *len = f->len;
  if (name) *name = f->name;
  return f->data;
}

static int fd_getString(lua_State *L) { FileData *f = (FileData *)kv_check_obj(L, 1, KV_T_FILEDATA); lua_pushlstring(L, f->data, f->len); return 1; }
static int fd_getSize(lua_State *L) { FileData *f = (FileData *)kv_check_obj(L, 1, KV_T_FILEDATA); lua_pushnumber(L, (lua_Number)f->len); return 1; }
static int fd_getFilename(lua_State *L) { FileData *f = (FileData *)kv_check_obj(L, 1, KV_T_FILEDATA); lua_pushstring(L, f->name); return 1; }
static int fd_getExtension(lua_State *L)
{
  FileData *f = (FileData *)kv_check_obj(L, 1, KV_T_FILEDATA);
  const char *dot = strrchr(f->name, '.');
  lua_pushstring(L, dot ? dot + 1 : "");
  return 1;
}

/* Get bytes from a filename or a FileData argument (used by image, audio, font loaders). Pushes nothing. */
char *kv_fs_arg_bytes(lua_State *L, int idx, size_t *len, char *name, size_t namelen)
{
  KvObj *o = kv_to_any(L, idx);
  if (o && o->type == KV_T_FILEDATA) {
    FileData *f = (FileData *)o;
    char *copy = (char *)malloc(f->len + 1);
    memcpy(copy, f->data, f->len + 1);
    *len = f->len;
    if (name) snprintf(name, namelen, "%s", f->name);
    return copy;
  } else {
    const char *path = luaL_checkstring(L, idx);
    char *d = kv_fs_read(path, len);
    if (name) snprintf(name, namelen, "%s", path);
    if (!d) luaL_error(L, "Could not open file %s. Does not exist.", path);
    return d;
  }
}

/* ------------------------------------------------------------------ File (newFile) */
typedef struct { KvObj o; FILE *f; char path[700]; char mode; char *mem; } File;   /* mem: zip entry bytes */

static void file_close(File *f) { if (f->f) fclose(f->f); f->f = NULL; free(f->mem); f->mem = NULL; }
static void file_destroy(KvObj *o) { File *f = (File *)o; file_close(f); free(f); }

static int file_open(File *f, const char *mode)
{
  char real[1024];
  int dir;
  file_close(f);
  f->mode = mode[0];
  if (mode[0] == 'r') {
    const char *rel;
    if (!resolve(f->path, real, sizeof real, &dir) || dir) return 0;
    if ((rel = zip_rel(real)) != NULL) {
      size_t len = 0;
      if (!(f->mem = zip_read(rel, &len))) return 0;
      f->f = fmemopen(f->mem, len ? len : 1, "rb");
    } else f->f = fopen(real, "rb");
  } else if (mode[0] == 'w' || mode[0] == 'a') {
    char p[700];
    norm(f->path, p, sizeof p);
    snprintf(real, sizeof real, "%s/%s", save_dir, p);
    mkdirs(save_dir);
    f->f = fopen(real, mode[0] == 'w' ? "wb" : "ab");
  }
  return f->f != NULL;
}

static int f_open(lua_State *L) { File *f = (File *)kv_check_obj(L, 1, KV_T_FILE); lua_pushboolean(L, file_open(f, luaL_checkstring(L, 2))); return 1; }
static int f_close(lua_State *L) { File *f = (File *)kv_check_obj(L, 1, KV_T_FILE); file_close(f); f->mode = 'c'; lua_pushboolean(L, 1); return 1; }
static int f_isOpen(lua_State *L) { File *f = (File *)kv_check_obj(L, 1, KV_T_FILE); lua_pushboolean(L, f->f != NULL); return 1; }
static int f_read(lua_State *L)
{
  File *f = (File *)kv_check_obj(L, 1, KV_T_FILE);
  long cur, end;
  size_t want;
  char *buf;
  size_t got;
  if (!f->f && !file_open(f, "r")) return luaL_error(L, "Could not open file %s", f->path);
  cur = ftell(f->f); fseek(f->f, 0, SEEK_END); end = ftell(f->f); fseek(f->f, cur, SEEK_SET);
  want = (size_t)(end - cur);
  if (lua_isnumber(L, 2) && (size_t)lua_tonumber(L, 2) < want) want = (size_t)lua_tonumber(L, 2);
  buf = (char *)malloc(want + 1);
  got = fread(buf, 1, want, f->f);
  lua_pushlstring(L, buf, got);
  lua_pushnumber(L, (lua_Number)got);
  free(buf);
  return 2;
}
static int f_write(lua_State *L)
{
  File *f = (File *)kv_check_obj(L, 1, KV_T_FILE);
  size_t len;
  const char *s = luaL_checklstring(L, 2, &len);
  if (!f->f || f->mode == 'r') return luaL_error(L, "File is not opened for writing.");
  lua_pushboolean(L, fwrite(s, 1, len, f->f) == len);
  return 1;
}
static int f_getSize(lua_State *L)
{
  File *f = (File *)kv_check_obj(L, 1, KV_T_FILE);
  char real[1024]; int dir; long size = 0;
  if (resolve(f->path, real, sizeof real, &dir)) vstat(real, NULL, &size, NULL);
  lua_pushnumber(L, (lua_Number)size);
  return 1;
}
static int f_isEOF(lua_State *L)
{
  File *f = (File *)kv_check_obj(L, 1, KV_T_FILE);
  int c;
  if (!f->f) { lua_pushboolean(L, 1); return 1; }
  c = fgetc(f->f);
  if (c != EOF) ungetc(c, f->f);
  lua_pushboolean(L, c == EOF);
  return 1;
}
static int f_getFilename(lua_State *L) { File *f = (File *)kv_check_obj(L, 1, KV_T_FILE); lua_pushstring(L, f->path); return 1; }
static int f_getMode(lua_State *L)
{
  File *f = (File *)kv_check_obj(L, 1, KV_T_FILE);
  lua_pushstring(L, !f->f ? "c" : f->mode == 'r' ? "r" : f->mode == 'w' ? "w" : "a");
  return 1;
}
static int f_flush(lua_State *L) { File *f = (File *)kv_check_obj(L, 1, KV_T_FILE); if (f->f) fflush(f->f); lua_pushboolean(L, 1); return 1; }
static int f_seek(lua_State *L) { File *f = (File *)kv_check_obj(L, 1, KV_T_FILE); lua_pushboolean(L, f->f && fseek(f->f, (long)luaL_checknumber(L, 2), SEEK_SET) == 0); return 1; }
static int f_tell(lua_State *L) { File *f = (File *)kv_check_obj(L, 1, KV_T_FILE); lua_pushnumber(L, f->f ? (lua_Number)ftell(f->f) : -1); return 1; }

static int lines_iter(lua_State *L)
{
  File *f = (File *)kv_check_obj(L, lua_upvalueindex(1), KV_T_FILE);
  char buf[4096];
  luaL_Buffer b;
  int any = 0;
  if (!f->f) return 0;
  luaL_buffinit(L, &b);
  while (fgets(buf, sizeof buf, f->f)) {
    size_t n = strlen(buf);
    any = 1;
    if (n && buf[n - 1] == '\n') {
      buf[--n] = 0;
      if (n && buf[n - 1] == '\r') buf[--n] = 0;
      luaL_addlstring(&b, buf, n);
      luaL_pushresult(&b);
      return 1;
    }
    luaL_addlstring(&b, buf, n);
  }
  if (!any) { fclose(f->f); f->f = NULL; return 0; }
  luaL_pushresult(&b);
  return 1;
}
static int f_lines(lua_State *L)
{
  File *f = (File *)kv_check_obj(L, 1, KV_T_FILE);
  if (!f->f && !file_open(f, "r")) return luaL_error(L, "Could not open file %s", f->path);
  lua_pushvalue(L, 1);
  lua_pushcclosure(L, lines_iter, 1);
  return 1;
}

static int fs_newFile(lua_State *L)
{
  File *f = (File *)calloc(1, sizeof *f);
  kv_obj_init(&f->o, KV_T_FILE, file_destroy);
  snprintf(f->path, sizeof f->path, "%s", luaL_checkstring(L, 1));
  f->mode = 'c';
  if (lua_isstring(L, 2) && lua_tostring(L, 2)[0] != 'c' && !file_open(f, lua_tostring(L, 2))) {
    kv_obj_release(&f->o);
    lua_pushnil(L);
    lua_pushfstring(L, "Could not open file %s", lua_tostring(L, 1));
    return 2;
  }
  kv_push_obj(L, &f->o);
  return 1;
}

static int fs_lines(lua_State *L)
{
  File *f = (File *)calloc(1, sizeof *f);
  kv_obj_init(&f->o, KV_T_FILE, file_destroy);
  snprintf(f->path, sizeof f->path, "%s", luaL_checkstring(L, 1));
  if (!file_open(f, "r")) {
    kv_obj_release(&f->o);
    return luaL_error(L, "Could not open file %s. Does not exist.", lua_tostring(L, 1));
  }
  kv_push_obj(L, &f->o);
  lua_pushcclosure(L, lines_iter, 1);
  return 1;
}

/* ------------------------------------------------------------------ module functions */
static int fs_init(lua_State *L) { (void)L; return 0; }
static int fs_setIdentity(lua_State *L)
{
  snprintf(identity, sizeof identity, "%s", luaL_checkstring(L, 1));
  update_save_dir();
  mkdirs(save_dir);
  return 0;
}
static int fs_getIdentity(lua_State *L) { lua_pushstring(L, identity); return 1; }
static int fs_setSource(lua_State *L) { kv_fs_set_source(luaL_checkstring(L, 1)); return 0; }
static int fs_getSource(lua_State *L) { lua_pushstring(L, source_dir); return 1; }
static int fs_getSaveDirectory(lua_State *L) { lua_pushstring(L, save_dir); return 1; }
static int fs_getSourceBaseDirectory(lua_State *L)
{
  /* fused game: the directory that holds the executable (and the source archive) */
  char buf[512];
  char *slash;
  snprintf(buf, sizeof buf, "%s", source_dir);
  slash = strrchr(buf, '/');
  if (slash) *slash = 0; else snprintf(buf, sizeof buf, ".");
  lua_pushstring(L, buf);
  return 1;
}
static int fs_getWorkingDirectory(lua_State *L)
{
  char buf[512];
  if (!getcwd(buf, sizeof buf)) snprintf(buf, sizeof buf, ".");
  lua_pushstring(L, buf);
  return 1;
}
static int fs_getUserDirectory(lua_State *L) { lua_pushstring(L, save_root); return 1; }
static int fs_getAppdataDirectory(lua_State *L) { lua_pushstring(L, save_root); return 1; }
static int fs_isFused(lua_State *L) { lua_pushboolean(L, 1); return 1; }   /* the GOG exe is a fused game */
static int fs_exists(lua_State *L) { lua_pushboolean(L, kv_fs_exists(luaL_checkstring(L, 1), NULL)); return 1; }
static int fs_isFile(lua_State *L) { int d = 0; lua_pushboolean(L, kv_fs_exists(luaL_checkstring(L, 1), &d) && !d); return 1; }
static int fs_isDirectory(lua_State *L) { int d = 0; lua_pushboolean(L, kv_fs_exists(luaL_checkstring(L, 1), &d) && d); return 1; }
static int fs_isSymlink(lua_State *L) { lua_pushboolean(L, 0); return 1; }
static int fs_areSymlinksEnabled(lua_State *L) { lua_pushboolean(L, 1); return 1; }
static int fs_setSymlinksEnabled(lua_State *L) { (void)L; return 0; }

static int fs_read(lua_State *L)
{
  size_t len;
  const char *path = luaL_checkstring(L, 1);
  char *d = kv_fs_read(path, &len);
  if (!d) {
    lua_pushnil(L);
    lua_pushfstring(L, "Could not open file %s. Does not exist.", path);
    return 2;
  }
  if (lua_isnumber(L, 2) && (size_t)lua_tonumber(L, 2) < len) len = (size_t)lua_tonumber(L, 2);
  lua_pushlstring(L, d, len);
  lua_pushnumber(L, (lua_Number)len);
  free(d);
  return 2;
}

static int write_common(lua_State *L, const char *mode)
{
  char p[700], real[1024];
  const char *path = luaL_checkstring(L, 1);
  size_t len;
  const char *data;
  FILE *f;
  KvObj *o = kv_to_any(L, 2);
  if (o && o->type == KV_T_FILEDATA) data = kv_filedata_get(o, &len, NULL);
  else data = luaL_checklstring(L, 2, &len);
  if (lua_isnumber(L, 3) && (size_t)lua_tonumber(L, 3) < len) len = (size_t)lua_tonumber(L, 3);
  norm(path, p, sizeof p);
  snprintf(real, sizeof real, "%s/%s", save_dir, p);
  {
    char dir[1024];
    char *slash;
    snprintf(dir, sizeof dir, "%s", real);
    slash = strrchr(dir, '/');
    if (slash) { *slash = 0; mkdirs(dir); }
  }
  f = fopen(real, mode);
  if (!f) {
    lua_pushboolean(L, 0);
    lua_pushfstring(L, "Could not open file %s (%s)", path, strerror(errno));
    return 2;
  }
  if (fwrite(data, 1, len, f) != len) { fclose(f); lua_pushboolean(L, 0); lua_pushstring(L, "write failed"); return 2; }
  fclose(f);
  lua_pushboolean(L, 1);
  return 1;
}
static int fs_write(lua_State *L) { return write_common(L, "wb"); }
static int fs_append(lua_State *L) { return write_common(L, "ab"); }

static int fs_remove(lua_State *L)
{
  char p[700], real[1024];
  norm(luaL_checkstring(L, 1), p, sizeof p);
  snprintf(real, sizeof real, "%s/%s", save_dir, p);
  lua_pushboolean(L, remove(real) == 0 || rmdir(real) == 0);
  return 1;
}

static int fs_createDirectory(lua_State *L)
{
  char p[700], real[1024];
  norm(luaL_checkstring(L, 1), p, sizeof p);
  snprintf(real, sizeof real, "%s/%s", save_dir, p);
  mkdirs(real);
  lua_pushboolean(L, 1);
  return 1;
}

static void list_add(lua_State *L, const char *name, int *n)
{
  int i;
  for (i = 1; i <= *n; i++) {   /* union of save dir, source and mounts: no duplicates */
    int dup;
    lua_rawgeti(L, -1, i);
    dup = strcmp(lua_tostring(L, -1), name) == 0;
    lua_pop(L, 1);
    if (dup) return;
  }
  lua_pushstring(L, name);
  lua_rawseti(L, -2, ++*n);
}

static void list_dir(lua_State *L, const char *real, int *n)
{
  DIR *d;
  struct dirent *e;
  const char *rel = zip_rel(real);
  if (rel) {
    size_t rl = strlen(rel);
    uint32_t i;
    for (i = 0; i < zcap; i++) {
      const char *nm = zents[i].name;
      if (!nm) continue;
      if (rl) { if (strncmp(nm, rel, rl) != 0 || nm[rl] != '/') continue; nm += rl + 1; }
      if (!*nm || strchr(nm, '/')) continue;   /* direct children only */
      list_add(L, nm, n);
    }
    return;
  }
  if (!(d = opendir(real))) return;
  while ((e = readdir(d)) != NULL) {
    int i, dup = 0;
    if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
    for (i = 1; i <= *n && !dup; i++) {   /* union of save dir, source and mounts: no duplicates */
      lua_rawgeti(L, -1, i);
      dup = strcmp(lua_tostring(L, -1), e->d_name) == 0;
      lua_pop(L, 1);
    }
    if (dup) continue;
    lua_pushstring(L, e->d_name);
    lua_rawseti(L, -2, ++*n);
  }
  closedir(d);
}

static int fs_getDirectoryItems(lua_State *L)
{
  char p[700], real[1024];
  int n = 0, i;
  norm(luaL_checkstring(L, 1), p, sizeof p);
  lua_newtable(L);
  snprintf(real, sizeof real, "%s%s%s", save_dir, p[0] ? "/" : "", p);
  list_dir(L, real, &n);
  snprintf(real, sizeof real, "%s%s%s", source_dir, p[0] ? "/" : "", p);
  list_dir(L, real, &n);
  for (i = 0; i < n_mounts; i++) {
    size_t pl = strlen(mounts[i].point);
    if (pl && strncmp(p, mounts[i].point, pl) != 0) continue;
    snprintf(real, sizeof real, "%s%s%s", mounts[i].real, p[pl] ? "/" : "", p[pl] == '/' ? p + pl + 1 : p + pl);
    list_dir(L, real, &n);
  }
  return 1;
}

static int fs_getLastModified(lua_State *L)
{
  char real[1024]; int dir; long mtime = 0;
  if (!resolve(luaL_checkstring(L, 1), real, sizeof real, &dir) || !vstat(real, NULL, NULL, &mtime)) {
    lua_pushnil(L); lua_pushstring(L, "Could not determine file modification date."); return 2;
  }
  lua_pushnumber(L, (lua_Number)mtime);
  return 1;
}

static int fs_getSize(lua_State *L)
{
  char real[1024]; int dir; long size = 0;
  if (!resolve(luaL_checkstring(L, 1), real, sizeof real, &dir) || !vstat(real, NULL, &size, NULL)) {
    lua_pushnil(L); lua_pushstring(L, "Could not determine file size."); return 2;
  }
  lua_pushnumber(L, (lua_Number)size);
  return 1;
}

static int fs_getRealDirectory(lua_State *L)
{
  char p[700], real[1024];
  int i;
  norm(luaL_checkstring(L, 1), p, sizeof p);
  snprintf(real, sizeof real, "%s/%s", save_dir, p);
  if (vstat(real, NULL, NULL, NULL)) { lua_pushstring(L, save_dir); return 1; }
  snprintf(real, sizeof real, "%s/%s", source_dir, p);
  if (vstat(real, NULL, NULL, NULL)) { lua_pushstring(L, source_dir); return 1; }
  for (i = 0; i < n_mounts; i++) {
    snprintf(real, sizeof real, "%s/%s", mounts[i].real, p);
    if (vstat(real, NULL, NULL, NULL)) { lua_pushstring(L, mounts[i].real); return 1; }
  }
  lua_pushnil(L);
  lua_pushstring(L, "File does not exist");
  return 2;
}

static int fs_load(lua_State *L)
{
  size_t len;
  const char *path = luaL_checkstring(L, 1);
  char *d = kv_fs_read(path, &len);
  char name[600];
  /* LÖVE 0.10.2 returns nil, message (it does not raise) for both a missing file and a syntax error */
  if (!d) { lua_pushnil(L); lua_pushfstring(L, "Could not open file %s. Does not exist.", path); return 2; }
  snprintf(name, sizeof name, "@%s", path);
  if (luaL_loadbuffer(L, d, len, name) != 0) { free(d); lua_pushnil(L); lua_insert(L, -2); return 2; }
  free(d);
  return 1;
}

static int fs_mount(lua_State *L)
{
  const char *archive = luaL_checkstring(L, 1);
  const char *point = luaL_checkstring(L, 2);
  struct stat st;
  char p[256];
  if (n_mounts >= MAX_MOUNTS) { lua_pushboolean(L, 0); return 1; }
  /* only real directories (the game mounts its base directory; .dat archives do not exist in the GOG copy) */
  if (stat(archive, &st) != 0 || !S_ISDIR(st.st_mode)) {
    kv_logl(L, "love.filesystem.mount(%s, %s): not a directory, not mounted", archive, point);
    lua_pushboolean(L, 0);
    return 1;
  }
  norm(point, p, sizeof p);
  snprintf(mounts[n_mounts].real, sizeof mounts[n_mounts].real, "%s", archive);
  snprintf(mounts[n_mounts].point, sizeof mounts[n_mounts].point, "%s", p);
  n_mounts++;
  kv_logl(L, "love.filesystem.mount(%s, \"%s\")", archive, p);
  lua_pushboolean(L, 1);
  return 1;
}

static int fs_unmount(lua_State *L)
{
  const char *archive = luaL_checkstring(L, 1);
  int i;
  for (i = 0; i < n_mounts; i++) {
    if (strcmp(mounts[i].real, archive) == 0) {
      memmove(&mounts[i], &mounts[i + 1], (size_t)(n_mounts - i - 1) * sizeof mounts[0]);
      n_mounts--;
      lua_pushboolean(L, 1);
      return 1;
    }
  }
  lua_pushboolean(L, 0);
  return 1;
}

static int fs_newFileData(lua_State *L)
{
  if (lua_gettop(L) >= 2 && lua_isstring(L, 2)) {
    size_t len;
    const char *s = luaL_checklstring(L, 1, &len);
    kv_push_obj(L, (KvObj *)kv_filedata_new(s, len, lua_tostring(L, 2)));
    return 1;
  } else {
    size_t len;
    const char *path = luaL_checkstring(L, 1);
    char *d = kv_fs_read(path, &len);
    if (!d) { lua_pushnil(L); lua_pushfstring(L, "Could not open file %s. Does not exist.", path); return 2; }
    kv_push_obj(L, (KvObj *)kv_filedata_new(d, len, path));
    free(d);
    return 1;
  }
}

static int fs_getRequirePath(lua_State *L) { lua_pushstring(L, require_path); return 1; }
static int fs_setRequirePath(lua_State *L) { snprintf(require_path, sizeof require_path, "%s", luaL_checkstring(L, 1)); return 0; }

/* package.loaders entry: modules from the love filesystem through the require path */
static int fs_loader(lua_State *L)
{
  const char *mod = luaL_checkstring(L, 1);
  char name[512], cand[700];
  const char *t = require_path;
  size_t i;
  snprintf(name, sizeof name, "%s", mod);
  for (i = 0; name[i]; i++) if (name[i] == '.') name[i] = '/';
  while (*t) {
    const char *semi = strchr(t, ';');
    size_t tl = semi ? (size_t)(semi - t) : strlen(t);
    size_t o = 0, k;
    for (k = 0; k < tl && o + 1 < sizeof cand; k++) {
      if (t[k] == '?') { o += (size_t)snprintf(cand + o, sizeof cand - o, "%s", name); if (o >= sizeof cand) o = sizeof cand - 1; }
      else cand[o++] = t[k];
    }
    cand[o] = 0;
    {
      size_t len;
      char *d = kv_fs_read(cand, &len);
      if (d) {
        char chunk[800];
        snprintf(chunk, sizeof chunk, "@%s", cand);
        if (luaL_loadbuffer(L, d, len, chunk) != 0) {
          free(d);
          return luaL_error(L, "error loading module '%s' from file '%s':\n\t%s", mod, cand, lua_tostring(L, -1));
        }
        free(d);
        return 1;
      }
    }
    t += tl;
    if (*t == ';') t++;
  }
  lua_pushfstring(L, "\n\tno '%s' in LOVE game directories.", name);
  return 1;
}

int kv_open_filesystem(lua_State *L)
{
  static const luaL_Reg fns[] = {
    { "init", fs_init }, { "setIdentity", fs_setIdentity }, { "getIdentity", fs_getIdentity },
    { "setSource", fs_setSource }, { "getSource", fs_getSource },
    { "getSaveDirectory", fs_getSaveDirectory }, { "getSourceBaseDirectory", fs_getSourceBaseDirectory },
    { "getWorkingDirectory", fs_getWorkingDirectory }, { "getUserDirectory", fs_getUserDirectory },
    { "getAppdataDirectory", fs_getAppdataDirectory }, { "isFused", fs_isFused },
    { "exists", fs_exists }, { "isFile", fs_isFile }, { "isDirectory", fs_isDirectory }, { "isSymlink", fs_isSymlink },
    { "areSymlinksEnabled", fs_areSymlinksEnabled }, { "setSymlinksEnabled", fs_setSymlinksEnabled },
    { "read", fs_read }, { "write", fs_write }, { "append", fs_append }, { "remove", fs_remove },
    { "createDirectory", fs_createDirectory }, { "getDirectoryItems", fs_getDirectoryItems },
    { "getLastModified", fs_getLastModified }, { "getSize", fs_getSize }, { "getRealDirectory", fs_getRealDirectory },
    { "load", fs_load }, { "lines", fs_lines }, { "newFile", fs_newFile }, { "newFileData", fs_newFileData },
    { "mount", fs_mount }, { "unmount", fs_unmount },
    { "getRequirePath", fs_getRequirePath }, { "setRequirePath", fs_setRequirePath },
    { NULL, NULL }
  };
  static const luaL_Reg fd_m[] = {
    { "getString", fd_getString }, { "getSize", fd_getSize }, { "getFilename", fd_getFilename },
    { "getExtension", fd_getExtension }, { "getPointer", fd_getSize }, { NULL, NULL }
  };
  static const luaL_Reg file_m[] = {
    { "open", f_open }, { "close", f_close }, { "isOpen", f_isOpen }, { "read", f_read }, { "write", f_write },
    { "getSize", f_getSize }, { "isEOF", f_isEOF }, { "getFilename", f_getFilename }, { "getMode", f_getMode },
    { "flush", f_flush }, { "seek", f_seek }, { "tell", f_tell }, { "lines", f_lines }, { NULL, NULL }
  };
  const char *env = getenv("KV_SAVE_ROOT");
  if (env && *env) kv_fs_set_save_root(env);
  if (!save_dir[0]) update_save_dir();
  kv_register_type(L, KV_T_FILEDATA, fd_m);
  kv_register_type(L, KV_T_FILE, file_m);
  kv_new_module(L, "filesystem", fns);
  /* require() through the love filesystem, after package.preload (LÖVE puts it second) */
  lua_getglobal(L, "package");
  lua_getfield(L, -1, "loaders");
  {
    int n = (int)lua_objlen(L, -1), i;
    for (i = n; i >= 2; i--) { lua_rawgeti(L, -1, i); lua_rawseti(L, -2, i + 1); }
    lua_pushcfunction(L, fs_loader);
    lua_rawseti(L, -2, 2);
  }
  lua_pop(L, 2);
  return 0;
}
