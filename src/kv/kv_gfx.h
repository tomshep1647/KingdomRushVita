/* klove-vita graphics internals shared by kv_gfx.c, kv_font.c, kv_batch.c (SpriteBatch, ParticleSystem). */
#ifndef KV_GFX_H
#define KV_GFX_H
#include "kv.h"

#ifdef __vita__
#include <vitaGL.h>
#ifndef GL_BOOL   /* not in vitaGL's header; values from the GL ES 2 spec */
#define GL_BOOL 0x8B56
#define GL_BOOL_VEC2 0x8B57
#define GL_BOOL_VEC3 0x8B58
#define GL_BOOL_VEC4 0x8B59
#endif
#else
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>
#endif

typedef struct { float x, y, u, v; uint8_t r, g, b, a; } KvVert;

/* Image and Canvas: a texture (canvases also have a framebuffer) */
typedef struct KvTex {
  KvObj o;
  GLuint tex, fbo, stencil;
  int w, h;
  int linear_min, linear_mag, mipmaps;
  int wrap_s_repeat, wrap_t_repeat;
  KvObj *data;          /* Image: the ImageData it came from (kept for getData/refresh), may be NULL */
  size_t bytes;
  unsigned last_bound;  /* Canvas: when its framebuffer was last bound (the live-framebuffer LRU, kv_gfx.c) */
  int stencil_used;     /* Canvas: love.graphics.stencil was drawn into it (until then it acts as having no stencil) */
} KvTex;

typedef struct { double x, y, w, h, sw, sh; } KvQuad;   /* a copy of a Quad (Quads are Lua tables, see kv_gfx.c) */
int kv_to_quad(lua_State *L, int idx, KvQuad *q);       /* 1 and *q filled if the value at idx is a Quad */
int kv_is_quad(lua_State *L, int idx);
void kv_check_quad(lua_State *L, int idx, KvQuad *q);   /* error if not a Quad */

/* 2D affine transform: x' = a*x + c*y + e, y' = b*x + d*y + f */
typedef struct { float a, b, c, d, e, f; } KvMat;

void kv_mat_identity(KvMat *m);
void kv_mat_mul(KvMat *out, const KvMat *l, const KvMat *r);   /* out = l * r */
void kv_mat_set_transform(KvMat *m, double x, double y, double r, double sx, double sy,
                          double ox, double oy, double kx, double ky);
const KvMat *kv_gfx_matrix(void);
/* read the usual (x, y, r, sx, sy, ox, oy, kx, ky) args starting at idx into a matrix, combined with the current one */
void kv_gfx_arg_transform(lua_State *L, int idx, KvMat *out);
/* current color as 0..255 */
void kv_gfx_color(uint8_t c[4]);
/* submit triangles in screen space with a texture (0 = white) */
void kv_gfx_tris(GLuint tex, const KvVert *v, int n);
GLuint kv_gfx_white(void);
void kv_gfx_flush(void);
/* upload RGBA8 pixels into a new texture object (Image) */
KvTex *kv_tex_from_rgba(const uint8_t *rgba, int w, int h, int linear, int mipmaps);
void kv_tex_update(KvTex *t, const uint8_t *rgba);
void kv_tex_apply_filter(KvTex *t);
void kv_gfx_note_texmem(long delta);
void kv_gfx_default_filter(int *min_linear, int *mag_linear);
KvTex *kv_check_texture(lua_State *L, int idx);   /* Image or Canvas */

/* ImageData (kv_image.c) */
/* px: RGBA8, or NULL while the data is DXT5 blocks (dxt, from a DDS file: the Vita's game data, tools/mkdxt.c);
   kv_imagedata_rgba() decodes those on first pixel access */
typedef struct { KvObj o; int w, h; uint8_t *px; uint8_t *dxt; size_t dxt_size; } KvImageData;
uint8_t *kv_imagedata_rgba(KvImageData *d);
KvImageData *kv_imagedata_new(int w, int h, const uint8_t *px);   /* copies px if not NULL, else zeroed */
KvImageData *kv_imagedata_decode(const void *bytes, size_t len, char *err, size_t errlen);

/* modules implemented in separate files, opened by kv_open_graphics */
void kv_open_font(lua_State *L);       /* kv_font.c: newFont, newImageFont, setNewFont, print, printf, Font type */
void kv_open_batch(lua_State *L);      /* kv_batch.c: newSpriteBatch, newParticleSystem */
/* draw a SpriteBatch / ParticleSystem object (called from love.graphics.draw) */
int kv_batch_draw(lua_State *L, KvObj *o, const KvMat *m);
/* fonts: draw text with the current font (used by print/printf) */
int kv_font_draw(lua_State *L, int text_idx, const KvMat *m, double wrap, int align, int formatted);

#endif
