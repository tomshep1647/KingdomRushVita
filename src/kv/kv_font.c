/* Fonts for love.graphics: TrueType/OpenType through stb_truetype (glyphs rasterized on demand into atlas textures),
 * ImageFonts (glyphs cut from an image at separator-colored columns), print/printf with wrapping, alignment,
 * colored text and fallbacks. Metrics follow LÖVE 0.10.2's TrueTypeRasterizer as closely as stb allows. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kv.h"
#include "kv_gfx.h"
#include "kv_plat.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

#define ATLAS 512
#define MAX_ATLAS 16
#define MAX_FALLBACK 4
#define GHASH 1024

typedef struct {
  int cp;
  int tex;                  /* index into the font's atlases, -1 = empty glyph (space) */
  float u0, v0, u1, v1;
  float x0, y0, w, h;       /* placement relative to the pen at the text's top */
  float adv;
  void *owner;              /* font the glyph came from (fallbacks) */
} Glyph;

typedef struct Font Font;
struct Font {
  KvObj o;
  int is_image;
  /* TrueType */
  unsigned char *ttf;
  int ttf_shared;           /* ttf belongs to the font file cache */
  stbtt_fontinfo info;
  float scale;
  float size;
  /* ImageFont */
  KvTex *img;
  float extraspacing;
  /* common */
  float ascent, descent, height, line_height;
  int linear_min, linear_mag;
  GLuint atlas[MAX_ATLAS];
  int natlas, pen_x, pen_y, row_h;
  Glyph *glyphs[GHASH];
  int nglyphs[GHASH], capglyphs[GHASH];
  Font *fallback[MAX_FALLBACK];
  int nfallback;
  /* New glyphs are not uploaded one by one: each glTexSubImage2D into an atlas the GPU has used this frame makes
     vitaGL copy the whole 1 MB texture (~1 ms on the Vita; 12-90 new glyphs in one frame were 12-90 ms hitches,
     log_t20). They go into an alpha copy of the atlas being filled and are uploaded as one rectangle when the batch
     is drawn (kv_font_upload_pending, called from kv_gfx_flush). */
  uint8_t *shadow;          /* alpha of atlas natlas-1, ATLAS x ATLAS, made on the first glyph */
  int dirty, dx0, dy0, dx1, dy1;
  unsigned last_use;        /* idle pre-drawing (kv_font_idle): when the font last drew a glyph, how far warmed */
  int warm_i;
};

static Font *live_fonts[256];
static int nlive;
static unsigned font_clock = 1;
static void font_register(Font *f) { if (nlive < 256) live_fonts[nlive++] = f; }
static void font_unregister(Font *f)
{
  int i;
  for (i = 0; i < nlive; i++) if (live_fonts[i] == f) { live_fonts[i] = live_fonts[--nlive]; break; }
}

static Font *pending_fonts[64];
static int npending;
int kv_font_pending;        /* read by kv_gfx_flush */

static void font_upload(Font *f)
{
  int w = f->dx1 - f->dx0, h = f->dy1 - f->dy0, x, y;
  uint8_t *rgba;
  f->dirty = 0;
  if (w <= 0 || h <= 0 || !f->natlas) return;
  rgba = (uint8_t *)malloc((size_t)w * h * 4);
  if (!rgba) return;
  for (y = 0; y < h; y++) {
    const uint8_t *s = f->shadow + (size_t)(f->dy0 + y) * ATLAS + f->dx0;
    uint8_t *d = rgba + (size_t)y * w * 4;
    for (x = 0; x < w; x++) { d[x * 4] = d[x * 4 + 1] = d[x * 4 + 2] = 255; d[x * 4 + 3] = s[x]; }
  }
  glBindTexture(GL_TEXTURE_2D, f->atlas[f->natlas - 1]);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexSubImage2D(GL_TEXTURE_2D, 0, f->dx0, f->dy0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
  free(rgba);
}

void kv_font_upload_pending(void)
{
  int i;
  for (i = 0; i < npending; i++) if (pending_fonts[i]->dirty) font_upload(pending_fonts[i]);
  npending = 0;
  kv_font_pending = 0;
}

static void font_unpend(Font *f)
{
  int i;
  for (i = 0; i < npending; i++) if (pending_fonts[i] == f) { pending_fonts[i] = pending_fonts[--npending]; break; }
  f->dirty = 0;
}

void kv_gfx_note_font(int delta);
KvObj *kv_gfx_get_font(void);
void kv_gfx_set_font(KvObj *f);
char *kv_fs_arg_bytes(lua_State *L, int idx, size_t *len, char *name, size_t namelen);
KvImageData *kv_imagedata_from_arg(lua_State *L, int idx, int *owned);

static void font_destroy(KvObj *o)
{
  Font *f = (Font *)o;
  int i;
  for (i = 0; i < GHASH; i++) free(f->glyphs[i]);
  font_unpend(f);
  font_unregister(f);
  free(f->shadow);
  if (f->natlas) glDeleteTextures(f->natlas, f->atlas);
  for (i = 0; i < f->nfallback; i++) kv_obj_release(&f->fallback[i]->o);
  kv_obj_release((KvObj *)f->img);
  if (!f->ttf_shared) free(f->ttf);
  kv_gfx_note_font(-1);
  free(f);
}

/* ------------------------------------------------------------------ utf8 */
static int utf8_next(const unsigned char **s, const unsigned char *end)
{
  const unsigned char *p = *s;
  int c = *p++;
  if (c >= 0xF0 && p + 2 < end + 0) { c = ((c & 7) << 18) | ((p[0] & 63) << 12) | ((p[1] & 63) << 6) | (p[2] & 63); p += 3; }
  else if (c >= 0xE0 && p + 1 < end + 0) { c = ((c & 15) << 12) | ((p[0] & 63) << 6) | (p[1] & 63); p += 2; }
  else if (c >= 0xC0 && p < end) { c = ((c & 31) << 6) | (p[0] & 63); p += 1; }
  *s = p;
  return c;
}

/* ------------------------------------------------------------------ glyph cache */
static Glyph *glyph_find(Font *f, int cp)
{
  int b = cp & (GHASH - 1), i;
  for (i = 0; i < f->nglyphs[b]; i++) if (f->glyphs[b][i].cp == cp) return &f->glyphs[b][i];
  return NULL;
}

static Glyph *glyph_add(Font *f, const Glyph *g)
{
  int b = g->cp & (GHASH - 1);
  if (f->nglyphs[b] == f->capglyphs[b]) {
    f->capglyphs[b] = f->capglyphs[b] ? f->capglyphs[b] * 2 : 4;
    f->glyphs[b] = (Glyph *)realloc(f->glyphs[b], (size_t)f->capglyphs[b] * sizeof(Glyph));
  }
  f->glyphs[b][f->nglyphs[b]] = *g;
  return &f->glyphs[b][f->nglyphs[b]++];
}

static void atlas_filter(Font *f, GLuint t)
{
  glBindTexture(GL_TEXTURE_2D, t);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, f->linear_min ? GL_LINEAR : GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, f->linear_mag ? GL_LINEAR : GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

static int atlas_place(Font *f, int w, int h, int *x, int *y)
{
  if (w + 2 > ATLAS || h + 2 > ATLAS) return -1;
  if (f->natlas == 0 || f->pen_x + w + 2 > ATLAS) {
    f->pen_x = 0;
    f->pen_y += f->row_h;
    f->row_h = 0;
  }
  if (f->natlas == 0 || f->pen_y + h + 2 > ATLAS) {
    uint8_t *zero;
    if (f->natlas == MAX_ATLAS) return -1;
    kv_gfx_flush();
    if (f->dirty) { font_upload(f); font_unpend(f); }   /* finish the full atlas before its copy is reused */
    if (f->shadow) memset(f->shadow, 0, ATLAS * ATLAS);
    glGenTextures(1, &f->atlas[f->natlas]);
    zero = (uint8_t *)calloc(ATLAS * ATLAS, 4);
    glBindTexture(GL_TEXTURE_2D, f->atlas[f->natlas]);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, ATLAS, ATLAS, 0, GL_RGBA, GL_UNSIGNED_BYTE, zero);
    free(zero);
    atlas_filter(f, f->atlas[f->natlas]);
    kv_gfx_note_texmem(ATLAS * ATLAS * 4);
    f->natlas++;
    f->pen_x = f->pen_y = f->row_h = 0;
  }
  *x = f->pen_x + 1;
  *y = f->pen_y + 1;
  f->pen_x += w + 2;
  if (h + 2 > f->row_h) f->row_h = h + 2;
  return f->natlas - 1;
}

static Glyph *glyph_rasterize(Font *f, int cp)
{
  Glyph g;
  int adv, lsb, x0, y0, x1, y1, w, h;
  memset(&g, 0, sizeof g);
  g.cp = cp;
  g.tex = -1;
  g.owner = f;
  stbtt_GetCodepointHMetrics(&f->info, cp, &adv, &lsb);
  g.adv = floorf(adv * f->scale + 0.5f);
  stbtt_GetCodepointBitmapBox(&f->info, cp, f->scale, f->scale, &x0, &y0, &x1, &y1);
  w = x1 - x0; h = y1 - y0;
  if (w > 0 && h > 0) {
    int ax, ay, t;
    t = atlas_place(f, w, h, &ax, &ay);
    if (!f->shadow && t >= 0) f->shadow = (uint8_t *)calloc(ATLAS, ATLAS);
    if (t >= 0 && f->shadow) {
      /* straight into the alpha copy; uploaded with the frame's other new glyphs (font_upload) */
      stbtt_MakeCodepointBitmap(&f->info, f->shadow + (size_t)ay * ATLAS + ax, w, h, ATLAS, f->scale, f->scale, cp);
      if (!f->dirty) {
        f->dirty = 1; f->dx0 = ax; f->dy0 = ay; f->dx1 = ax + w; f->dy1 = ay + h;
        if (npending < (int)(sizeof pending_fonts / sizeof *pending_fonts)) pending_fonts[npending++] = f;
        else { font_upload(f); }   /* list full: upload now (never seen; 64 fonts with new glyphs in one batch) */
        kv_font_pending = 1;
      } else {
        if (ax < f->dx0) f->dx0 = ax;
        if (ay < f->dy0) f->dy0 = ay;
        if (ax + w > f->dx1) f->dx1 = ax + w;
        if (ay + h > f->dy1) f->dy1 = ay + h;
      }
      g.tex = t;
      g.u0 = (float)ax / ATLAS; g.v0 = (float)ay / ATLAS;
      g.u1 = (float)(ax + w) / ATLAS; g.v1 = (float)(ay + h) / ATLAS;
      g.x0 = (float)x0; g.y0 = f->ascent + (float)y0; g.w = (float)w; g.h = (float)h;
    }
  }
  return glyph_add(f, &g);
}

static Glyph *get_glyph(Font *f, int cp)
{
  Glyph *g;
  int i;
  f->last_use = font_clock;
  g = glyph_find(f, cp);
  if (g) return g;
  if (f->is_image) return NULL;
  if (cp != ' ' && cp != '\t' && stbtt_FindGlyphIndex(&f->info, cp) == 0) {
    for (i = 0; i < f->nfallback; i++) {
      Font *fb = f->fallback[i];
      if (!fb->is_image && stbtt_FindGlyphIndex(&fb->info, cp) != 0) return get_glyph(fb, cp);
      if (fb->is_image && glyph_find(fb, cp)) return glyph_find(fb, cp);
    }
  }
  if (cp == '\t') {
    Glyph *sp = get_glyph(f, ' ');
    Glyph t = *sp;
    t.cp = '\t'; t.adv = sp->adv * 4; t.tex = -1;
    return glyph_add(f, &t);
  }
  {   /* time spent rasterizing new glyphs (hitch log: "glyphs") */
    double t0 = kv_time();
    Glyph *g = glyph_rasterize(f, cp);
    kv_prof[KV_PROF_GLYPH] += kv_time() - t0;
    return g;
  }
}

/* Spare frame time (the game's frame limiter sleep, kv_event.c) draws the common letters of the fonts in use before
   the game needs them. A new letter costs ~0.7-1 ms on the Vita (stb_truetype at 500 MHz), and the game shows text
   with letters not drawn yet in the middle of a battle (12-40 letters in one frame: 50-100 ms hitches, log_u20).
   Most recently used fonts first; a font never used is not warmed. Returns the seconds spent. */
static const char WARM[] = "0123456789+-.,:%/!?'()xX ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz\"#$&*;<=>@[]_";
double kv_font_idle(double budget)
{
  static int warmed, done_logged;
  static double spent;
  double t0 = kv_time(), now = t0;
  Font *first = NULL;
  font_clock++;
  while (now - t0 < budget) {
    Font *best = NULL;
    int i, cp;
    for (i = 0; i < nlive; i++) {
      Font *f = live_fonts[i];
      if (f->last_use && f->warm_i < (int)sizeof WARM - 1 && (!best || f->last_use > best->last_use)) best = f;
    }
    if (best && first && best != first) break;   /* one font per frame: one atlas upload in the next frame */
    first = best;
    if (!best) {
      if (warmed > done_logged) {
        kv_log("fonts: %d common letters of %d fonts drawn ahead in spare frame time (%.0f ms in all)", warmed, nlive,
               spent * 1000);
        done_logged = warmed;
      }
      break;
    }
    cp = (unsigned char)WARM[best->warm_i++];
    if (!glyph_find(best, cp) && (cp == ' ' || stbtt_FindGlyphIndex(&best->info, cp) != 0)) {
      glyph_rasterize(best, cp);
      warmed++;
    }
    now = kv_time();
  }
  spent += now - t0;
  return now - t0;
}

static float kerning(Font *f, int a, int b)
{
  if (f->is_image || !a) return 0;
  return floorf(stbtt_GetCodepointKernAdvance(&f->info, a, b) * f->scale + 0.5f);
}

/* ------------------------------------------------------------------ construction */
static Font *font_new_ttf(unsigned char *data, float size, char *err, size_t errlen)
{
  Font *f = (Font *)calloc(1, sizeof *f);
  int asc, desc, gap;
  kv_obj_init(&f->o, KV_T_FONT, font_destroy);
  f->ttf = data;
  if (!stbtt_InitFont(&f->info, data, stbtt_GetFontOffsetForIndex(data, 0))) {
    snprintf(err, errlen, "Could not load font (not TrueType/OpenType)");
    free(f);
    return NULL;
  }
  f->size = size;
  f->scale = stbtt_ScaleForMappingEmToPixels(&f->info, size);
  stbtt_GetFontVMetrics(&f->info, &asc, &desc, &gap);
  f->ascent = floorf(asc * f->scale + 0.5f);
  f->descent = floorf(desc * f->scale + 0.5f);
  f->height = floorf((asc - desc + gap) * f->scale + 0.5f);
  f->line_height = 1;
  kv_gfx_default_filter(&f->linear_min, &f->linear_mag);
  font_register(f);
  kv_gfx_note_font(1);
  return f;
}

/* Font file cache: the game makes a new Font for every size and style of the same file (the 2 MB CJK font was read
 * from the card 3 times at boot and again, 160 ms on the main thread, the first time a tower spot was tapped).
 * The bytes of each file named by path are kept after the first read; the game uses a handful of files. */
#define FONT_CACHE 16
static struct { char name[300]; unsigned char *data; size_t len; } font_cache[FONT_CACHE];
static int font_ncache;

static unsigned char *font_cache_get(const char *name)
{
  int i;
  for (i = 0; i < font_ncache; i++) if (strcmp(font_cache[i].name, name) == 0) return font_cache[i].data;
  return NULL;
}

static int load_ttf(lua_State *L, int idx, float size)
{
  char err[256], name[300];
  size_t len;
  unsigned char *data;
  Font *f;
  if (getenv("KV_FONTLOG") && lua_type(L, idx) == LUA_TSTRING) {   /* PC diagnosis: which fonts are made, how often */
    static int nmade;
    if (++nmade <= 400) kv_log("font made #%d: %s size %.1f", nmade, lua_tostring(L, idx), size);
  }
  if (lua_type(L, idx) == LUA_TSTRING && (data = font_cache_get(lua_tostring(L, idx))) != NULL) {
    f = font_new_ttf(data, size, err, sizeof err);
    if (!f) return luaL_error(L, "%s", err);
    f->ttf_shared = 1;
    kv_push_obj(L, &f->o);
    return 1;
  }
  if (lua_isnumber(L, idx) || lua_isnoneornil(L, idx)) {
    /* default font: LÖVE ships Vera Sans; we use the game's own DroidSans from its data */
    size = (float)luaL_optnumber(L, idx, 12);
    data = (unsigned char *)kv_fs_read("_assets/all-desktop/fonts/DroidSans.ttf", &len);
    if (!data) return luaL_error(L, "no default font (DroidSans.ttf missing)");
  } else {
    data = (unsigned char *)kv_fs_arg_bytes(L, idx, &len, name, sizeof name);
  }
  f = font_new_ttf(data, size, err, sizeof err);
  if (!f) { free(data); return luaL_error(L, "%s", err); }
  if (lua_type(L, idx) == LUA_TSTRING && font_ncache < FONT_CACHE) {   /* keep the bytes for the next size */
    snprintf(font_cache[font_ncache].name, sizeof font_cache[0].name, "%s", lua_tostring(L, idx));
    font_cache[font_ncache].data = data;
    font_cache[font_ncache].len = len;
    font_ncache++;
    f->ttf_shared = 1;
  }
  kv_push_obj(L, &f->o);
  return 1;
}

static int gf_newFont(lua_State *L)
{
  if (lua_isnumber(L, 1) || lua_isnoneornil(L, 1)) return load_ttf(L, 1, 12);
  {
    /* filename ending in .png / .fnt -> image font */
    const char *s = lua_tostring(L, 1);
    if (s && strlen(s) > 4 && strcmp(s + strlen(s) - 4, ".fnt") == 0) {
      kv_stub_once(L, "love.graphics.newFont(.fnt BMFont)");
      return load_ttf(L, 3, 12);
    }
  }
  return load_ttf(L, 1, (float)luaL_optnumber(L, 2, 12));
}

static int gf_newImageFont(lua_State *L)
{
  int owned = 0, x, start, i;
  KvImageData *d;
  const unsigned char *gl, *gend;
  size_t glen;
  Font *f;
  uint8_t sep[4];
  KvObj *o = kv_to_any(L, 1);
  if (o && o->type == KV_T_IMAGE && ((KvTex *)o)->data) { d = (KvImageData *)((KvTex *)o)->data; }
  else d = kv_imagedata_from_arg(L, 1, &owned);
  gl = (const unsigned char *)luaL_checklstring(L, 2, &glen);
  gend = gl + glen;
  if (d->dxt)   /* lossy blocks would break the exact separator colour: the data build must leave image fonts as PNG */
    return luaL_error(L, "newImageFont: the image is DXT5 game data; image fonts must stay PNG (mk/vita.mk vita-data)");
  f = (Font *)calloc(1, sizeof *f);
  kv_obj_init(&f->o, KV_T_FONT, font_destroy);
  f->is_image = 1;
  f->extraspacing = (float)luaL_optnumber(L, 3, 0);
  f->height = (float)d->h;
  f->ascent = (float)d->h;
  f->line_height = 1;
  kv_gfx_default_filter(&f->linear_min, &f->linear_mag);
  f->img = kv_tex_from_rgba(d->px, d->w, d->h, -1, 0);
  memcpy(sep, d->px, 4);
  x = 0;
  while (gl < gend) {
    Glyph g;
    int cp = utf8_next(&gl, gend);
    while (x < d->w && memcmp(d->px + (size_t)x * 4, sep, 4) == 0) x++;
    start = x;
    while (x < d->w && memcmp(d->px + (size_t)x * 4, sep, 4) != 0) x++;
    memset(&g, 0, sizeof g);
    g.cp = cp; g.owner = f; g.tex = -2;   /* -2: the image texture */
    g.u0 = (float)start / d->w; g.u1 = (float)x / d->w; g.v0 = 0; g.v1 = 1;
    g.w = (float)(x - start); g.h = (float)d->h;
    g.adv = g.w + f->extraspacing;
    glyph_add(f, &g);
  }
  for (i = 0; i < 4; i++) (void)sep[i];
  if (owned) kv_obj_release(&d->o);
  kv_gfx_note_font(1);
  kv_push_obj(L, &f->o);
  return 1;
}

static Font *cur_font(lua_State *L)
{
  KvObj *o = kv_gfx_get_font();
  if (!o) {
    load_ttf(L, lua_gettop(L) + 1, 12);
    o = kv_to_any(L, -1);
    kv_gfx_set_font(o);
    lua_pop(L, 1);
  }
  return (Font *)o;
}

static int gf_setFont(lua_State *L) { kv_gfx_set_font(kv_check_obj(L, 1, KV_T_FONT)); return 0; }
static int gf_getFont(lua_State *L) { Font *f = cur_font(L); kv_obj_retain(&f->o); kv_push_obj(L, &f->o); return 1; }
static int gf_setNewFont(lua_State *L)
{
  gf_newFont(L);
  kv_gfx_set_font(kv_to_any(L, -1));
  return 1;
}

/* ------------------------------------------------------------------ layout */
typedef struct { int cp; uint8_t c[4]; } TChar;

/* text argument -> array of (codepoint, color); color = current color * per-span color */
static TChar *collect_text(lua_State *L, int idx, int *n)
{
  uint8_t base[4], col[4];
  TChar *out = NULL;
  int cap = 0, cnt = 0;
  kv_gfx_color(base);
  memcpy(col, base, 4);
  if (lua_istable(L, idx)) {
    int len = (int)lua_objlen(L, idx), i;
    for (i = 1; i <= len; i++) {
      lua_rawgeti(L, idx, i);
      if (lua_istable(L, -1)) {
        int k;
        for (k = 0; k < 4; k++) {
          double v;
          lua_rawgeti(L, -1, k + 1);
          v = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : 255;
          lua_pop(L, 1);
          col[k] = (uint8_t)KV_CLAMP(v * base[k] / 255.0 + 0.5, 0, 255);
        }
      } else if (lua_isstring(L, -1)) {
        size_t sl;
        const unsigned char *s = (const unsigned char *)lua_tolstring(L, -1, &sl), *e = s + sl;
        while (s < e) {
          if (cnt == cap) { cap = cap ? cap * 2 : 64; out = (TChar *)realloc(out, (size_t)cap * sizeof *out); }
          out[cnt].cp = utf8_next(&s, e);
          memcpy(out[cnt].c, col, 4);
          cnt++;
        }
      }
      lua_pop(L, 1);
    }
  } else {
    size_t sl;
    const unsigned char *s, *e;
    if (lua_isnumber(L, idx)) lua_tostring(L, idx);   /* numbers print as text */
    s = (const unsigned char *)luaL_checklstring(L, idx, &sl);
    e = s + sl;
    out = (TChar *)malloc((sl + 1) * sizeof *out);
    while (s < e) { out[cnt].cp = utf8_next(&s, e); memcpy(out[cnt].c, col, 4); cnt++; }
  }
  *n = cnt;
  return out;
}

static float char_adv(Font *f, int prev, int cp)
{
  Glyph *g;
  if (f->is_image) { g = glyph_find(f, cp); return g ? g->adv : 0; }
  g = get_glyph(f, cp);
  return (g ? g->adv : 0) + kerning(f, prev, cp);
}

typedef struct { int start, end; float width; } Line;

/* split into lines (on '\n' and, with wrap > 0, at spaces) like Font::getWrap */
static Line *layout(Font *f, const TChar *t, int n, float wrap, int *nlines)
{
  Line *lines = NULL;
  int cap = 0, cnt = 0, i = 0;
  while (i <= n) {
    int start = i, last_space = -1, prev = 0;
    float w = 0, w_at_space = 0;
    Line ln;
    while (i < n && t[i].cp != '\n') {
      float a = char_adv(f, prev, t[i].cp);
      if (wrap > 0 && w + a > wrap && i > start) {
        if (t[i].cp == ' ') { break; }
        if (last_space >= 0) { i = last_space; w = w_at_space; break; }
        break;
      }
      if (t[i].cp == ' ') { last_space = i; w_at_space = w; }
      w += a;
      prev = t[i].cp;
      i++;
    }
    ln.start = start; ln.end = i; ln.width = w;
    /* trailing spaces don't count toward the width */
    while (ln.end > ln.start && t[ln.end - 1].cp == ' ') { ln.end--; ln.width -= char_adv(f, 0, ' '); }
    if (cnt == cap) { cap = cap ? cap * 2 : 8; lines = (Line *)realloc(lines, (size_t)cap * sizeof *lines); }
    lines[cnt++] = ln;
    if (i < n && t[i].cp == '\n') i++;
    else if (i < n && t[i].cp == ' ') { while (i < n && t[i].cp == ' ') i++; }
    else if (i >= n) break;
  }
  *nlines = cnt;
  return lines;
}

static void draw_glyph(Font *f, Glyph *g, const KvMat *m, float x, float y, const uint8_t c[4])
{
  Font *o = (Font *)g->owner;
  GLuint tex;
  KvVert v[6];
  float lx[4], ly[4], lu[4], lv[4];
  static const int idx[6] = { 0, 1, 2, 2, 1, 3 };
  int i;
  if (g->tex == -1) return;
  tex = g->tex == -2 ? o->img->tex : o->atlas[g->tex];
  lx[0] = x + g->x0; ly[0] = y + g->y0; lu[0] = g->u0; lv[0] = g->v0;
  lx[1] = x + g->x0 + g->w; ly[1] = ly[0]; lu[1] = g->u1; lv[1] = g->v0;
  lx[2] = lx[0]; ly[2] = y + g->y0 + g->h; lu[2] = g->u0; lv[2] = g->v1;
  lx[3] = lx[1]; ly[3] = ly[2]; lu[3] = g->u1; lv[3] = g->v1;
  for (i = 0; i < 6; i++) {
    int k = idx[i];
    v[i].x = m->a * lx[k] + m->c * ly[k] + m->e;
    v[i].y = m->b * lx[k] + m->d * ly[k] + m->f;
    v[i].u = lu[k]; v[i].v = lv[k];
    v[i].r = c[0]; v[i].g = c[1]; v[i].b = c[2]; v[i].a = c[3];
  }
  kv_gfx_tris(tex, v, 6);
}

/* align: 0 left, 1 center, 2 right, 3 justify */
int kv_font_draw(lua_State *L, int text_idx, const KvMat *m, double wrap, int align, int formatted)
{
  Font *f = cur_font(L);
  int n, nl, li;
  TChar *t = collect_text(L, text_idx, &n);
  Line *lines = layout(f, t, n, formatted ? (float)wrap : 0, &nl);
  float y = 0, lh = floorf(f->height * f->line_height + 0.5f);
  for (li = 0; li < nl; li++) {
    Line *ln = &lines[li];
    float x = 0, extra = 0;
    int i, prev = 0, spaces = 0;
    if (formatted) {
      if (align == 1) x = floorf(((float)wrap - ln->width) / 2);
      else if (align == 2) x = (float)wrap - ln->width;
      else if (align == 3 && li < nl - 1) {
        for (i = ln->start; i < ln->end; i++) if (t[i].cp == ' ') spaces++;
        if (spaces) extra = ((float)wrap - ln->width) / spaces;
      }
    }
    for (i = ln->start; i < ln->end; i++) {
      Glyph *g = f->is_image ? glyph_find(f, t[i].cp) : get_glyph(f, t[i].cp);
      if (!g) continue;
      x += kerning(f, prev, t[i].cp);
      draw_glyph(f, g, m, x, y, t[i].c);
      x += g->adv;
      if (t[i].cp == ' ') x += extra;
      prev = t[i].cp;
    }
    y += lh;
  }
  free(lines);
  free(t);
  return 0;
}

static int align_of(lua_State *L, int idx)
{
  const char *a = luaL_optstring(L, idx, "left");
  if (strcmp(a, "left") == 0) return 0;
  if (strcmp(a, "center") == 0) return 1;
  if (strcmp(a, "right") == 0) return 2;
  if (strcmp(a, "justify") == 0) return 3;
  return luaL_error(L, "Invalid align mode: %s", a);
}

static int gf_print(lua_State *L)
{
  KvMat m;
  int fi = 2;
  KvObj *fo = NULL;
  if (lua_isuserdata(L, 2)) { fo = kv_check_obj(L, 2, KV_T_FONT); fi = 3; }   /* 11.0 style (text, font, ...) */
  kv_gfx_arg_transform(L, fi, &m);
  if (fo) { KvObj *old = kv_gfx_get_font(); kv_obj_retain(old); kv_gfx_set_font(fo); kv_font_draw(L, 1, &m, 0, 0, 0); kv_gfx_set_font(old); kv_obj_release(old); }
  else kv_font_draw(L, 1, &m, 0, 0, 0);
  return 0;
}

static int gf_printf(lua_State *L)
{
  KvMat local, m;
  double x = luaL_checknumber(L, 2), y = luaL_checknumber(L, 3), limit = luaL_checknumber(L, 4);
  int align = align_of(L, 5);
  double sx = luaL_optnumber(L, 7, 1);
  kv_mat_set_transform(&local, x, y, luaL_optnumber(L, 6, 0), sx, luaL_optnumber(L, 8, sx), luaL_optnumber(L, 9, 0),
                       luaL_optnumber(L, 10, 0), luaL_optnumber(L, 11, 0), luaL_optnumber(L, 12, 0));
  kv_mat_mul(&m, kv_gfx_matrix(), &local);
  kv_font_draw(L, 1, &m, limit, align, 1);
  return 0;
}

/* ------------------------------------------------------------------ Font methods */
#define FONT(L) ((Font *)kv_check_obj(L, 1, KV_T_FONT))
static int ft_getHeight(lua_State *L) { lua_pushnumber(L, FONT(L)->height); return 1; }
static int ft_getAscent(lua_State *L) { lua_pushnumber(L, FONT(L)->ascent); return 1; }
static int ft_getDescent(lua_State *L) { lua_pushnumber(L, FONT(L)->descent); return 1; }
static int ft_getBaseline(lua_State *L) { lua_pushnumber(L, FONT(L)->ascent); return 1; }
static int ft_getLineHeight(lua_State *L) { lua_pushnumber(L, FONT(L)->line_height); return 1; }
static int ft_setLineHeight(lua_State *L) { FONT(L)->line_height = (float)luaL_checknumber(L, 2); return 0; }
static int ft_getWidth(lua_State *L)
{
  Font *f = FONT(L);
  KvObj *old = kv_gfx_get_font();
  int n, nl, i;
  TChar *t;
  Line *lines;
  float w = 0;
  (void)old;
  t = collect_text(L, 2, &n);
  lines = layout(f, t, n, 0, &nl);
  for (i = 0; i < nl; i++) if (lines[i].width > w) w = lines[i].width;
  free(lines); free(t);
  lua_pushnumber(L, w);
  return 1;
}
static int ft_getWrap(lua_State *L)
{
  Font *f = FONT(L);
  int n, nl, i;
  TChar *t = collect_text(L, 2, &n);
  Line *lines = layout(f, t, n, (float)luaL_checknumber(L, 3), &nl);
  float w = 0;
  luaL_Buffer b;
  for (i = 0; i < nl; i++) if (lines[i].width > w) w = lines[i].width;
  lua_pushnumber(L, w);
  lua_newtable(L);
  for (i = 0; i < nl; i++) {
    int k;
    luaL_buffinit(L, &b);
    for (k = lines[i].start; k < lines[i].end; k++) {
      char u[4];
      int cp = t[k].cp, len;
      if (cp < 0x80) { u[0] = (char)cp; len = 1; }
      else if (cp < 0x800) { u[0] = (char)(0xC0 | (cp >> 6)); u[1] = (char)(0x80 | (cp & 63)); len = 2; }
      else if (cp < 0x10000) { u[0] = (char)(0xE0 | (cp >> 12)); u[1] = (char)(0x80 | ((cp >> 6) & 63)); u[2] = (char)(0x80 | (cp & 63)); len = 3; }
      else { u[0] = (char)(0xF0 | (cp >> 18)); u[1] = (char)(0x80 | ((cp >> 12) & 63)); u[2] = (char)(0x80 | ((cp >> 6) & 63)); u[3] = (char)(0x80 | (cp & 63)); len = 4; }
      luaL_addlstring(&b, u, (size_t)len);
    }
    luaL_pushresult(&b);
    lua_rawseti(L, -2, i + 1);
  }
  free(lines); free(t);
  return 2;
}
static int ft_setFilter(lua_State *L)
{
  Font *f = FONT(L);
  int i;
  f->linear_min = strcmp(luaL_checkstring(L, 2), "linear") == 0;
  f->linear_mag = strcmp(luaL_optstring(L, 3, lua_tostring(L, 2)), "linear") == 0;
  kv_gfx_flush();
  for (i = 0; i < f->natlas; i++) atlas_filter(f, f->atlas[i]);
  if (f->img) { f->img->linear_min = f->linear_min; f->img->linear_mag = f->linear_mag; kv_tex_apply_filter(f->img); }
  return 0;
}
static int ft_getFilter(lua_State *L)
{
  Font *f = FONT(L);
  lua_pushstring(L, f->linear_min ? "linear" : "nearest");
  lua_pushstring(L, f->linear_mag ? "linear" : "nearest");
  lua_pushnumber(L, 1);
  return 3;
}
static int ft_hasGlyphs(lua_State *L)
{
  Font *f = FONT(L);
  int i, top = lua_gettop(L);
  for (i = 2; i <= top; i++) {
    if (lua_type(L, i) == LUA_TNUMBER) {
      int cp = (int)lua_tonumber(L, i);
      if (f->is_image ? !glyph_find(f, cp) : !stbtt_FindGlyphIndex(&f->info, cp)) { lua_pushboolean(L, 0); return 1; }
    } else {
      size_t sl;
      const unsigned char *s = (const unsigned char *)luaL_checklstring(L, i, &sl), *e = s + sl;
      while (s < e) {
        int cp = utf8_next(&s, e);
        if (f->is_image ? !glyph_find(f, cp) : !stbtt_FindGlyphIndex(&f->info, cp)) { lua_pushboolean(L, 0); return 1; }
      }
    }
  }
  lua_pushboolean(L, 1);
  return 1;
}
static int ft_setFallbacks(lua_State *L)
{
  Font *f = FONT(L);
  int i, top = lua_gettop(L);
  for (i = 0; i < f->nfallback; i++) kv_obj_release(&f->fallback[i]->o);
  f->nfallback = 0;
  for (i = 2; i <= top && f->nfallback < MAX_FALLBACK; i++) {
    Font *fb = (Font *)kv_check_obj(L, i, KV_T_FONT);
    kv_obj_retain(&fb->o);
    f->fallback[f->nfallback++] = fb;
  }
  return 0;
}

void kv_open_font(lua_State *L)
{
  static const luaL_Reg fns[] = {
    { "newFont", gf_newFont }, { "newImageFont", gf_newImageFont }, { "setFont", gf_setFont }, { "getFont", gf_getFont },
    { "setNewFont", gf_setNewFont }, { "print", gf_print }, { "printf", gf_printf }, { NULL, NULL }
  };
  static const luaL_Reg m[] = {
    { "getHeight", ft_getHeight }, { "getAscent", ft_getAscent }, { "getDescent", ft_getDescent },
    { "getBaseline", ft_getBaseline }, { "getLineHeight", ft_getLineHeight }, { "setLineHeight", ft_setLineHeight },
    { "getWidth", ft_getWidth }, { "getWrap", ft_getWrap }, { "setFilter", ft_setFilter }, { "getFilter", ft_getFilter },
    { "hasGlyphs", ft_hasGlyphs }, { "setFallbacks", ft_setFallbacks }, { NULL, NULL }
  };
  kv_register_type(L, KV_T_FONT, m);
  kv_set_funcs(L, fns);   /* into love.graphics (on top) */
}
