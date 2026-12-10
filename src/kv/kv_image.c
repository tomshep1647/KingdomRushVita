/* love.image: ImageData (RGBA8, decoded with stb_image; safe on the loader threads), or DXT5 blocks when the file is a
   DDS (the Vita's game data: tools/mkdxt.c), uploaded as they are. CompressedImageData itself is not supported. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kv.h"
#include "kv_gfx.h"
#include "kv_dxt.h"

#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"

static void imagedata_destroy(KvObj *o)
{
  KvImageData *d = (KvImageData *)o;
  free(d->px);
  free(d->dxt);
  free(d);
}

uint8_t *kv_imagedata_rgba(KvImageData *d)
{
  if (!d->px && d->dxt) {
    d->px = (uint8_t *)malloc((size_t)d->w * d->h * 4);
    if (!d->px) {
      kv_log("[RAM-bound] out of memory decoding a %dx%d DXT5 image to RGBA (pixel access)", d->w, d->h);
      return NULL;
    }
    kv_dxt5_decode(d->dxt, d->w, d->h, d->px);
  }
  return d->px;
}

static uint8_t *pxof(lua_State *L, KvImageData *d)
{
  uint8_t *p = kv_imagedata_rgba(d);
  if (!p) luaL_error(L, "[RAM-bound] out of memory for the pixels of a %dx%d ImageData", d->w, d->h);
  return p;
}

KvImageData *kv_imagedata_new(int w, int h, const uint8_t *px)
{
  KvImageData *d = (KvImageData *)calloc(1, sizeof *d);
  size_t n = (size_t)w * (size_t)h * 4;
  kv_obj_init(&d->o, KV_T_IMAGEDATA, imagedata_destroy);
  d->w = w; d->h = h;
  d->px = (uint8_t *)malloc(n ? n : 4);
  if (px) memcpy(d->px, px, n); else memset(d->px, 0, n);
  return d;
}

KvImageData *kv_imagedata_decode(const void *bytes, size_t len, char *err, size_t errlen)
{
  int w, h, comp;
  uint8_t *px;
  const uint8_t *blocks;
  KvImageData *d;
  if (kv_dds_parse((const uint8_t *)bytes, len, &w, &h, &blocks)) {   /* DXT5 game data (tools/mkdxt.c) */
    d = (KvImageData *)calloc(1, sizeof *d);
    if (d) {
      d->dxt_size = kv_dxt5_size(w, h);
      d->dxt = (uint8_t *)malloc(d->dxt_size);
    }
    if (!d || !d->dxt) {
      free(d);
      if (err) snprintf(err, errlen, "[RAM-bound] out of memory for a %dx%d DXT5 image", w, h);
      return NULL;
    }
    memcpy(d->dxt, blocks, d->dxt_size);
    kv_obj_init(&d->o, KV_T_IMAGEDATA, imagedata_destroy);
    d->w = w; d->h = h;
    return d;
  }
  px = stbi_load_from_memory((const stbi_uc *)bytes, (int)len, &w, &h, &comp, 4);
  if (!px) {
    const char *why = stbi_failure_reason();
    if (err) snprintf(err, errlen, "%sCould not decode image (%s)", why && strcmp(why, "outofmem") == 0 ? "[RAM-bound] " : "", why);
    return NULL;
  }
  d = (KvImageData *)calloc(1, sizeof *d);
  kv_obj_init(&d->o, KV_T_IMAGEDATA, imagedata_destroy);
  d->w = w; d->h = h; d->px = px;
  return d;
}

char *kv_fs_arg_bytes(lua_State *L, int idx, size_t *len, char *name, size_t namelen);

/* ImageData from an argument: ImageData (borrowed), filename or FileData (new, *owned = 1) */
KvImageData *kv_imagedata_from_arg(lua_State *L, int idx, int *owned)
{
  KvObj *o = kv_to_any(L, idx);
  char err[256], name[300];
  size_t len;
  char *bytes;
  KvImageData *d;
  if (o && o->type == KV_T_IMAGEDATA) { *owned = 0; return (KvImageData *)o; }
  bytes = kv_fs_arg_bytes(L, idx, &len, name, sizeof name);
  d = kv_imagedata_decode(bytes, len, err, sizeof err);
  free(bytes);
  if (!d) { luaL_error(L, "Could not decode file '%s' to ImageData: %s", name, err); return NULL; }
  *owned = 1;
  return d;
}

static int im_newImageData(lua_State *L)
{
  KvImageData *d;
  int owned;
  if (lua_isnumber(L, 1)) {
    int w = (int)luaL_checknumber(L, 1), h = (int)luaL_checknumber(L, 2);
    if (w <= 0 || h <= 0) return luaL_error(L, "Invalid image size.");
    d = kv_imagedata_new(w, h, NULL);
    if (lua_isstring(L, 3)) {
      size_t len;
      const char *s = lua_tolstring(L, 3, &len);
      memcpy(d->px, s, KV_MIN(len, (size_t)w * h * 4));
    }
  } else {
    d = kv_imagedata_from_arg(L, 1, &owned);
    if (!owned) kv_obj_retain(&d->o);
  }
  kv_push_obj(L, &d->o);
  return 1;
}

static int im_newCompressedData(lua_State *L)
{
  return luaL_error(L, "Compressed image data is not supported (%s)", luaL_optstring(L, 1, "?"));
}
static int im_isCompressed(lua_State *L) { lua_pushboolean(L, 0); return 1; }

#define ID(L) ((KvImageData *)kv_check_obj(L, 1, KV_T_IMAGEDATA))
static int id_getWidth(lua_State *L) { lua_pushinteger(L, ID(L)->w); return 1; }
static int id_getHeight(lua_State *L) { lua_pushinteger(L, ID(L)->h); return 1; }
static int id_getDimensions(lua_State *L) { KvImageData *d = ID(L); lua_pushinteger(L, d->w); lua_pushinteger(L, d->h); return 2; }
static int id_getString(lua_State *L) { KvImageData *d = ID(L); lua_pushlstring(L, (const char *)pxof(L, d), (size_t)d->w * d->h * 4); return 1; }
static int id_getSize(lua_State *L) { KvImageData *d = ID(L); lua_pushnumber(L, (double)d->w * d->h * 4); return 1; }
static int id_getPixel(lua_State *L)
{
  KvImageData *d = ID(L);
  int x = (int)luaL_checknumber(L, 2), y = (int)luaL_checknumber(L, 3), i;
  const uint8_t *p;
  if (x < 0 || y < 0 || x >= d->w || y >= d->h) return luaL_error(L, "Attempt to get out-of-range pixel!");
  p = pxof(L, d) + ((size_t)y * d->w + x) * 4;
  for (i = 0; i < 4; i++) lua_pushinteger(L, p[i]);
  return 4;
}
static int id_setPixel(lua_State *L)
{
  KvImageData *d = ID(L);
  int x = (int)luaL_checknumber(L, 2), y = (int)luaL_checknumber(L, 3), i;
  uint8_t *p;
  if (x < 0 || y < 0 || x >= d->w || y >= d->h) return luaL_error(L, "Attempt to set out-of-range pixel!");
  p = pxof(L, d) + ((size_t)y * d->w + x) * 4;
  for (i = 0; i < 4; i++) {
    double v = i == 3 ? luaL_optnumber(L, 4 + i, 255) : luaL_checknumber(L, 4 + i);
    p[i] = (uint8_t)KV_CLAMP(v, 0, 255);
  }
  return 0;
}
static int id_mapPixel(lua_State *L)
{
  KvImageData *d = ID(L);
  int x0 = (int)luaL_optnumber(L, 3, 0), y0 = (int)luaL_optnumber(L, 4, 0);
  int w = (int)luaL_optnumber(L, 5, d->w), h = (int)luaL_optnumber(L, 6, d->h), x, y, i;
  luaL_checktype(L, 2, LUA_TFUNCTION);
  for (y = y0; y < y0 + h && y < d->h; y++) {
    for (x = x0; x < x0 + w && x < d->w; x++) {
      uint8_t *p = pxof(L, d) + ((size_t)y * d->w + x) * 4;
      lua_pushvalue(L, 2);
      lua_pushinteger(L, x); lua_pushinteger(L, y);
      for (i = 0; i < 4; i++) lua_pushinteger(L, p[i]);
      lua_call(L, 6, 4);
      for (i = 0; i < 4; i++) p[i] = (uint8_t)KV_CLAMP(lua_tonumber(L, -4 + i), 0, 255);
      lua_pop(L, 4);
    }
  }
  return 0;
}
static int id_paste(lua_State *L)
{
  KvImageData *d = ID(L);
  KvImageData *s = (KvImageData *)kv_check_obj(L, 2, KV_T_IMAGEDATA);
  int dx = (int)luaL_checknumber(L, 3), dy = (int)luaL_checknumber(L, 4);
  int sx = (int)luaL_optnumber(L, 5, 0), sy = (int)luaL_optnumber(L, 6, 0);
  int sw = (int)luaL_optnumber(L, 7, s->w), sh = (int)luaL_optnumber(L, 8, s->h), y;
  if (dx < 0) { sw += dx; sx -= dx; dx = 0; }
  if (dy < 0) { sh += dy; sy -= dy; dy = 0; }
  if (sx < 0) { sw += sx; dx -= sx; sx = 0; }
  if (sy < 0) { sh += sy; dy -= sy; sy = 0; }
  sw = KV_MIN(sw, KV_MIN(d->w - dx, s->w - sx));
  sh = KV_MIN(sh, KV_MIN(d->h - dy, s->h - sy));
  for (y = 0; y < sh && sw > 0; y++)
    memmove(pxof(L, d) + ((size_t)(dy + y) * d->w + dx) * 4, pxof(L, s) + ((size_t)(sy + y) * s->w + sx) * 4, (size_t)sw * 4);
  return 0;
}

static void write_cb(void *ctx, void *data, int size) { luaL_addlstring((luaL_Buffer *)ctx, (const char *)data, (size_t)size); }
static int id_encode(lua_State *L)
{
  KvImageData *d = ID(L);
  const char *fmt = luaL_checkstring(L, 2);
  luaL_Buffer b;
  if (strcmp(fmt, "png") != 0) return luaL_error(L, "Unsupported encoder: %s", fmt);
  luaL_buffinit(L, &b);
  stbi_write_png_to_func(write_cb, &b, d->w, d->h, 4, pxof(L, d), d->w * 4);
  luaL_pushresult(&b);
  if (lua_isstring(L, 3)) {   /* encode(format, filename): write it and return FileData */
    lua_getglobal(L, "love");
    lua_getfield(L, -1, "filesystem");
    lua_getfield(L, -1, "write");
    lua_pushvalue(L, 3);
    lua_pushvalue(L, -5);
    lua_call(L, 2, 0);
    lua_pop(L, 2);
  }
  {
    void *kv_filedata_new(const char *data, size_t len, const char *name);
    size_t len;
    const char *s = lua_tolstring(L, -1, &len);
    kv_push_obj(L, (KvObj *)kv_filedata_new(s, len, luaL_optstring(L, 3, "image.png")));
  }
  return 1;
}

/* PNG file writer for our own screenshots (kv_main.c) */
int kv_write_png(const char *path, int w, int h, const uint8_t *rgba)
{
  int len = 0;
  unsigned char *png = stbi_write_png_to_mem(rgba, w * 4, w, h, 4, &len);
  FILE *f;
  if (!png) return 0;
  f = fopen(path, "wb");
  if (f) { fwrite(png, 1, (size_t)len, f); fclose(f); }
  STBIW_FREE(png);
  return f != NULL;
}

int kv_open_image(lua_State *L)
{
  static const luaL_Reg fns[] = {
    { "newImageData", im_newImageData }, { "newCompressedData", im_newCompressedData },
    { "isCompressed", im_isCompressed }, { NULL, NULL }
  };
  static const luaL_Reg m[] = {
    { "getWidth", id_getWidth }, { "getHeight", id_getHeight }, { "getDimensions", id_getDimensions },
    { "getString", id_getString }, { "getSize", id_getSize }, { "getPixel", id_getPixel }, { "setPixel", id_setPixel },
    { "mapPixel", id_mapPixel }, { "paste", id_paste }, { "encode", id_encode }, { NULL, NULL }
  };
  kv_register_type(L, KV_T_IMAGEDATA, m);
  kv_new_module(L, "image", fns);
  return 0;
}
