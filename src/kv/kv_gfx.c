/* love.graphics (0.10.2) over OpenGL ES 2-style GL: desktop GL 2.1 on PC, vitaGL on the Vita.
 * Everything is drawn as textured triangles in screen space through one batch; the batch is flushed when the
 * texture, shader, blend mode, scissor, stencil, color mask or render target changes. Colors use LÖVE 0.10's 0..255. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kv.h"
#include "kv_event.h"
#include "kv_gfx.h"
#include "kv_plat.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ------------------------------------------------------------------ matrices */
void kv_mat_identity(KvMat *m) { m->a = 1; m->b = 0; m->c = 0; m->d = 1; m->e = 0; m->f = 0; }

void kv_mat_mul(KvMat *o, const KvMat *l, const KvMat *r)
{
  KvMat t;
  t.a = l->a * r->a + l->c * r->b;
  t.b = l->b * r->a + l->d * r->b;
  t.c = l->a * r->c + l->c * r->d;
  t.d = l->b * r->c + l->d * r->d;
  t.e = l->a * r->e + l->c * r->f + l->e;
  t.f = l->b * r->e + l->d * r->f + l->f;
  *o = t;
}

/* LÖVE's Matrix::setTransformation */
void kv_mat_set_transform(KvMat *m, double x, double y, double r, double sx, double sy,
                          double ox, double oy, double kx, double ky)
{
  double c = cos(r), s = sin(r);
  m->a = (float)(c * sx - ky * s * sy);
  m->b = (float)(s * sx + ky * c * sy);
  m->c = (float)(kx * c * sx - s * sy);
  m->d = (float)(kx * s * sx + c * sy);
  m->e = (float)(x - ox * m->a - oy * m->c);
  m->f = (float)(y - ox * m->b - oy * m->d);
}

/* ------------------------------------------------------------------ state */
enum { BM_ALPHA, BM_ADD, BM_SUBTRACT, BM_MULTIPLY, BM_LIGHTEN, BM_DARKEN, BM_SCREEN, BM_REPLACE };
static const char *blend_names[] = { "alpha", "add", "subtract", "multiply", "lighten", "darken", "screen", "replace", NULL };

typedef struct Shader Shader;

typedef struct {
  float color[4];                 /* 0..255 */
  float bg[4];
  int blend, premul;
  int scissor, sx, sy, sw, sh;
  Shader *shader;
  KvTex *canvas;
  KvObj *font;
  float line_width, point_size;
  int stencil_cmp; int stencil_val; /* stencil_cmp 0 = off */
  int mask[4];
} GState;

#define STACK_MAX 64
static GState gs;
static KvMat mstack[STACK_MAX];
static GState sstack[STACK_MAX];
static int sstack_saved[STACK_MAX];
static int msp;
static KvMat cur;                 /* current transform */
static int def_min_linear = 1, def_mag_linear = 1;
static int win_w, win_h;
static int gl_ready;
static int in_stencil;

/* stats */
static int st_drawcalls, st_canvasswitches, st_shaderswitches, st_images, st_canvases, st_fonts;
static long st_texmem;
long kv_gfx_texmem(void) { return st_texmem; }
void kv_gfx_note_texmem(long delta) { st_texmem += delta; }
void kv_gfx_note_font(int delta) { st_fonts += delta; }

const KvMat *kv_gfx_matrix(void) { return &cur; }
void kv_gfx_default_filter(int *mn, int *mg) { *mn = def_min_linear; *mg = def_mag_linear; }

void kv_gfx_color(uint8_t c[4])
{
  int i;
  for (i = 0; i < 4; i++) c[i] = (uint8_t)KV_CLAMP(gs.color[i] + 0.5f, 0, 255);
}

KvObj *kv_gfx_get_font(void) { return gs.font; }
void kv_gfx_set_font(KvObj *f) { kv_obj_retain(f); kv_obj_release(gs.font); gs.font = f; }

/* ------------------------------------------------------------------ shaders */
struct Shader {
  KvObj o;
  GLuint prog;
  GLint u_proj, u_tex;
  GLint a_pos, a_uv, a_color;
  int nuni;
  struct { char name[64]; GLint loc; GLenum type; GLint size; int unit; } *uni;
  char warnings[256];
};

static Shader *default_shader;
static GLuint white_tex;
static GLuint cur_prog;

#ifdef __vita__
#define GLSL_HEADER ""
#define GLSL_PREC "precision mediump float;\n#define GL_ES 1\n"
#else
#define GLSL_HEADER "#version 120\n"
#define GLSL_PREC ""
#endif

static const char *vs_src =
  GLSL_HEADER
  "attribute vec2 a_pos;\n"
  "attribute vec2 a_uv;\n"
  "attribute vec4 a_color;\n"
  "uniform mat4 u_proj;\n"
  "varying vec2 v_uv;\n"
  "varying vec4 v_color;\n"
  "void main() { v_uv = a_uv; v_color = a_color; gl_Position = u_proj * vec4(a_pos, 0.0, 1.0); }\n";

static const char *fs_default =
  "vec4 effect(vec4 color, Image texture, vec2 texture_coords, vec2 screen_coords)\n"
  "{ return Texel(texture, texture_coords) * color; }\n";

/* LÖVE 0.10 pixel-shader dialect over plain GLSL */
static const char *fs_prelude =
  "#define number float\n"
  "#define Image sampler2D\n"
  "#define extern uniform\n"
  "#define Texel texture2D\n"
  "#define love_Canvases gl_FragData\n"
  "uniform sampler2D u_tex;\n"
  "varying vec2 v_uv;\n"
  "varying vec4 v_color;\n"
  "#line 1\n";

static const char *fs_main =
  "\nvoid main() { gl_FragColor = effect(v_color, u_tex, v_uv, gl_FragCoord.xy); }\n";

static GLuint compile(GLenum type, const char *const *src, int n, char *err, size_t errlen)
{
  GLuint s = glCreateShader(type);
  GLint ok = 0;
  glShaderSource(s, n, src, NULL);
  glCompileShader(s);
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    GLsizei len = 0;
    glGetShaderInfoLog(s, (GLsizei)errlen - 1, &len, err);
    err[len] = 0;
    glDeleteShader(s);
    return 0;
  }
  return s;
}

static void shader_destroy(KvObj *o)
{
  Shader *s = (Shader *)o;
  if (gl_ready && s->prog) glDeleteProgram(s->prog);
  free(s->uni);
  free(s);
}

static Shader *shader_new(const char *effect, char *err, size_t errlen)
{
  const char *fsrc[5];
  const char *vsrc[1];
  GLuint vs, fs, prog;
  GLint ok = 0, n = 0, i;
  Shader *s;
  vsrc[0] = vs_src;
  fsrc[0] = GLSL_HEADER; fsrc[1] = GLSL_PREC; fsrc[2] = fs_prelude; fsrc[3] = effect; fsrc[4] = fs_main;
  vs = compile(GL_VERTEX_SHADER, vsrc, 1, err, errlen);
  if (!vs) return NULL;
  fs = compile(GL_FRAGMENT_SHADER, fsrc, 5, err, errlen);
  if (!fs) { glDeleteShader(vs); return NULL; }
  prog = glCreateProgram();
  glAttachShader(prog, vs);
  glAttachShader(prog, fs);
  glBindAttribLocation(prog, 0, "a_pos");
  glBindAttribLocation(prog, 1, "a_uv");
  glBindAttribLocation(prog, 2, "a_color");
  glLinkProgram(prog);
  glDeleteShader(vs);
  glDeleteShader(fs);
  glGetProgramiv(prog, GL_LINK_STATUS, &ok);
  if (!ok) {
    GLsizei len = 0;
    glGetProgramInfoLog(prog, (GLsizei)errlen - 1, &len, err);
    err[len] = 0;
    glDeleteProgram(prog);
    return NULL;
  }
  s = (Shader *)calloc(1, sizeof *s);
  kv_obj_init(&s->o, KV_T_SHADER, shader_destroy);
  s->prog = prog;
  s->u_proj = glGetUniformLocation(prog, "u_proj");
  s->u_tex = glGetUniformLocation(prog, "u_tex");
  s->a_pos = 0; s->a_uv = 1; s->a_color = 2;
  glGetProgramiv(prog, GL_ACTIVE_UNIFORMS, &n);
  s->uni = calloc((size_t)(n > 0 ? n : 1), sizeof *s->uni);
  for (i = 0; i < n; i++) {
    char name[64];
    GLsizei len = 0;
    GLint size = 0;
    GLenum type = 0;
    char *br;
    glGetActiveUniform(prog, (GLuint)i, sizeof name, &len, &size, &type, name);
    if ((br = strchr(name, '[')) != NULL) *br = 0;
    if (strcmp(name, "u_proj") == 0 || strcmp(name, "u_tex") == 0) continue;
    snprintf(s->uni[s->nuni].name, sizeof s->uni[s->nuni].name, "%s", name);
    s->uni[s->nuni].loc = glGetUniformLocation(prog, name);
    s->uni[s->nuni].type = type;
    s->uni[s->nuni].size = size;
    s->nuni++;
  }
  return s;
}

/* ------------------------------------------------------------------ batch */
#define BATCH_MAX 6144
static KvVert batch[BATCH_MAX];
static int nbatch;
static GLuint batch_tex;
static float proj[16];

/* ---- view zoom state (screen units: screen point s shows unzoomed point s / z + v). Only the zoom/pan numbers live
   here: the game applies them to its own world transform (kv_main.c zoom_lua: game.game_scale / game_ref_origin), so
   only the battlefield zooms, the HUD stays as it is, and the game maps taps itself. Off outside a battle. */
static double view_z = 1, view_x, view_y;
static int view_on;
#define VIEW_MAX_Z 2.0   /* the game's own phone camera allows 2x */

static void view_clamp(void)
{
  double w = win_w > 0 ? win_w : 960, h = win_h > 0 ? win_h : 544, vw, vh;
  if (view_z < 1) view_z = 1;
  if (view_z > VIEW_MAX_Z) view_z = VIEW_MAX_Z;
  vw = w / view_z; vh = h / view_z;
  view_x = KV_CLAMP(view_x, 0, w - vw);
  view_y = KV_CLAMP(view_y, 0, h - vh);
  if (view_z == 1) view_x = view_y = 0;
}
void kv_view_enable(int on) { view_on = on; if (!on) { view_z = 1; view_x = view_y = 0; } }
int kv_view_enabled(void) { return view_on; }
void kv_view_set(double z, double vx, double vy)
{
  view_z = z; view_x = vx; view_y = vy;
  view_clamp();
}
void kv_view_get(double *z, double *vx, double *vy) { *z = view_z; *vx = view_x; *vy = view_y; }
void kv_view_zoom_at(double f, double sx, double sy)
{
  double gx = sx / view_z + view_x, gy = sy / view_z + view_y, z = view_z * f;
  if (!view_on) return;
  if (z < 1) z = 1;
  if (z > VIEW_MAX_Z) z = VIEW_MAX_Z;
  kv_view_set(z, gx - sx / z, gy - sy / z);
}
void kv_view_pan(double sdx, double sdy) { if (view_on) kv_view_set(view_z, view_x - sdx / view_z, view_y - sdy / view_z); }

static void set_proj(int w, int h, int flip)
{
  memset(proj, 0, sizeof proj);
  proj[0] = 2.0f / (float)w;
  proj[5] = flip ? -2.0f / (float)h : 2.0f / (float)h;
  proj[10] = -1;
  proj[12] = -1;
  proj[13] = flip ? 1 : -1;
  proj[15] = 1;
}

static void use_program(Shader *s)
{
  if (cur_prog != s->prog) {
    glUseProgram(s->prog);
    cur_prog = s->prog;
    st_shaderswitches++;
  }
  glUniformMatrix4fv(s->u_proj, 1, GL_FALSE, proj);
  glUniform1i(s->u_tex, 0);
}

void kv_gfx_flush(void)
{
  Shader *s;
  double t0;
  extern int kv_font_pending;
  void kv_font_upload_pending(void);
  if (kv_font_pending && gl_ready) kv_font_upload_pending();   /* this batch's new glyphs, one upload per atlas */
  if (!nbatch || !gl_ready) { nbatch = 0; return; }
  t0 = kv_time();
  s = gs.shader ? gs.shader : default_shader;
  use_program(s);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, batch_tex);
  glEnableVertexAttribArray(0);
  glEnableVertexAttribArray(1);
  glEnableVertexAttribArray(2);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(KvVert), &batch[0].x);
  glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(KvVert), &batch[0].u);
  glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(KvVert), &batch[0].r);
  glDrawArrays(GL_TRIANGLES, 0, nbatch);
  st_drawcalls++;
  kv_prof[KV_PROF_SUBMIT] += kv_time() - t0;
  kv_prof[KV_PROF_VERTS] += nbatch;
  kv_prof[KV_PROF_DRAWS] += 1;
  nbatch = 0;
}

void kv_gfx_tris(GLuint tex, const KvVert *v, int n)
{
  if (!gl_ready) return;
  if (tex != batch_tex || nbatch + n > BATCH_MAX) {
    kv_gfx_flush();
    batch_tex = tex;
  }
  while (n > BATCH_MAX) {   /* huge submissions (big sprite batches): in whole-triangle chunks */
    int chunk = BATCH_MAX - BATCH_MAX % 3;
    memcpy(batch, v, (size_t)chunk * sizeof *v);
    nbatch = chunk;
    kv_gfx_flush();
    v += chunk;
    n -= chunk;
  }
  memcpy(batch + nbatch, v, (size_t)n * sizeof *v);
  nbatch += n;
}

GLuint kv_gfx_white(void) { return white_tex; }

/* ------------------------------------------------------------------ GL state application */
static void apply_blend(void)
{
  GLenum func = GL_FUNC_ADD, srcRGB = GL_ONE, srcA = GL_ONE, dstRGB = GL_ZERO, dstA = GL_ZERO;
  switch (gs.blend) {
  case BM_ALPHA: srcRGB = srcA = GL_ONE; dstRGB = dstA = GL_ONE_MINUS_SRC_ALPHA; break;
  case BM_ADD: srcRGB = srcA = GL_ONE; dstRGB = dstA = GL_ONE; break;
  case BM_SUBTRACT: func = GL_FUNC_REVERSE_SUBTRACT; srcRGB = srcA = GL_ONE; dstRGB = dstA = GL_ONE; break;
  case BM_MULTIPLY: srcRGB = srcA = GL_DST_COLOR; dstRGB = dstA = GL_ZERO; break;
  case BM_LIGHTEN: func = GL_MAX; srcRGB = srcA = dstRGB = dstA = GL_ONE; break;
  case BM_DARKEN: func = GL_MIN; srcRGB = srcA = dstRGB = dstA = GL_ONE; break;
  case BM_SCREEN: srcRGB = srcA = GL_ONE; dstRGB = dstA = GL_ONE_MINUS_SRC_COLOR; break;
  case BM_REPLACE: default: srcRGB = srcA = GL_ONE; dstRGB = dstA = GL_ZERO; break;
  }
  if (srcRGB == GL_ONE && !gs.premul) srcRGB = GL_SRC_ALPHA;   /* "alphamultiply" (LÖVE 0.10.2 rule) */
  glEnable(GL_BLEND);
  glBlendEquation(func);
  glBlendFuncSeparate(srcRGB, dstRGB, srcA, dstA);
}

static int target_h(void) { return gs.canvas ? gs.canvas->h : win_h; }

static void apply_scissor(void)
{
  if (gs.scissor) {
    int sx = gs.sx, sy = gs.sy, sw = gs.sw, sh = gs.sh, y;
    y = gs.canvas ? sy : win_h - (sy + sh);
    glEnable(GL_SCISSOR_TEST);
    glScissor(sx, y, sw < 0 ? 0 : sw, sh < 0 ? 0 : sh);
  } else {
    glDisable(GL_SCISSOR_TEST);
  }
}

static GLenum stencil_glcmp(int c)
{
  /* LÖVE's compare is "stencil value <cmp> reference"; GL compares the reference against the stored value */
  switch (c) {
  case 1: return GL_EQUAL;
  case 2: return GL_NOTEQUAL;
  case 3: return GL_GREATER;   /* less */
  case 4: return GL_GEQUAL;    /* lequal */
  case 5: return GL_LEQUAL;    /* gequal */
  case 6: return GL_LESS;      /* greater */
  default: return GL_ALWAYS;
  }
}

static void apply_stencil(void)
{
  if (in_stencil) return;
  /* LÖVE 0.10 gives a canvas no stencil buffer until love.graphics.stencil is drawn into it, and GL passes the
     stencil test on a target without one. Ours always have one (cleared to 0), so a test left on from the screen
     (a button's mask, "greater 0") hid everything drawn into a canvas: the victory screen's glow labels CONTINUE /
     RESTART were blank (owner's report, 2026-12-11). Such a canvas ignores the test, as in LÖVE. */
  if (gs.stencil_cmp && !(gs.canvas && !gs.canvas->stencil_used)) {
    glEnable(GL_STENCIL_TEST);
    glStencilFunc(stencil_glcmp(gs.stencil_cmp), gs.stencil_val, 0xFF);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
  } else {
    glDisable(GL_STENCIL_TEST);
  }
}

/* Canvas framebuffers are made on demand and at most MAX_LIVE_FBO stay alive (least recently bound go first; the
   canvas texture and its pixels stay). On the Vita every framebuffer holds a GXM render target and GXM has a fixed
   number of them: the game keeps dozens of small text canvases, so at about 50 the next one failed
   (SCE_GXM_ERROR_OUT_OF_RENDER_TARGETS) and vitaGL wrote through a NULL uniform buffer: The owner's Settings crash,
   2026-12-09, psp2core-1796811919. */
#define MAX_LIVE_FBO 16
static KvTex *live_fbo[MAX_LIVE_FBO];
static int nlive_fbo;
static unsigned bind_seq;

static void canvas_drop_fbo(KvTex *t)
{
  int i;
  if (!t->fbo) return;
  kv_gfx_flush();
  glDeleteFramebuffers(1, &t->fbo);
  if (t->stencil) glDeleteRenderbuffers(1, &t->stencil);
  t->fbo = t->stencil = 0;
  for (i = 0; i < nlive_fbo; i++) if (live_fbo[i] == t) { live_fbo[i] = live_fbo[--nlive_fbo]; break; }
}

/* the canvas's framebuffer, made (and an old one dropped) if needed; 0 if it could not be made */
static GLuint canvas_fbo(KvTex *t)
{
  GLenum st;
  t->last_bound = ++bind_seq;
  if (t->fbo) return t->fbo;
  if (nlive_fbo >= MAX_LIVE_FBO) {
    int i, old = -1;
    for (i = 0; i < nlive_fbo; i++)
      if (live_fbo[i] != gs.canvas && (old < 0 || live_fbo[i]->last_bound < live_fbo[old]->last_bound)) old = i;
    if (old >= 0) {
      static int told;
      if (!told++) kv_log("canvases: more than %d framebuffers wanted at once; the least recently used are dropped "
                          "and remade on demand (GXM render-target limit)", MAX_LIVE_FBO);
      canvas_drop_fbo(live_fbo[old]);
    }
  }
  kv_gfx_flush();
  glGenFramebuffers(1, &t->fbo);
  glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->tex, 0);
  glGenRenderbuffers(1, &t->stencil);
  glBindRenderbuffer(GL_RENDERBUFFER, t->stencil);
  glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, t->w, t->h);
#ifdef __vita__
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, t->stencil);
#else
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, t->stencil);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, t->stencil);
#endif
  st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
  if (st != GL_FRAMEBUFFER_COMPLETE) kv_log("[GPU-bound] canvas %dx%d: framebuffer incomplete (0x%x)", t->w, t->h, st);
  if (nlive_fbo < MAX_LIVE_FBO) live_fbo[nlive_fbo++] = t;
  return t->fbo;
}

static void apply_target(void)
{
  if (gs.canvas) {
    glBindFramebuffer(GL_FRAMEBUFFER, canvas_fbo(gs.canvas));
    glViewport(0, 0, gs.canvas->w, gs.canvas->h);
    set_proj(gs.canvas->w, gs.canvas->h, 0);
  } else {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, win_w, win_h);
    set_proj(win_w, win_h, 1);
  }
}

static void apply_all(void)
{
  apply_target();
  apply_blend();
  apply_scissor();
  apply_stencil();
  glColorMask((GLboolean)gs.mask[0], (GLboolean)gs.mask[1], (GLboolean)gs.mask[2], (GLboolean)gs.mask[3]);
}

/* ------------------------------------------------------------------ init */
static void reset_state(void)
{
  int i;
  kv_obj_release(gs.font);
  kv_obj_release((KvObj *)gs.canvas);
  kv_obj_release((KvObj *)gs.shader);
  memset(&gs, 0, sizeof gs);
  for (i = 0; i < 4; i++) { gs.color[i] = 255; gs.mask[i] = 1; }
  gs.bg[3] = 255;
  gs.line_width = 1;
  gs.point_size = 1;
  gs.blend = BM_ALPHA;
  kv_mat_identity(&cur);
  msp = 0;
}

int kv_gfx_init_gl(void)
{
  char err[1024];
  static const uint8_t white[4] = { 255, 255, 255, 255 };
  if (gl_ready) return 1;
  kv_plat_get_size(&win_w, &win_h);
  glGenTextures(1, &white_tex);
  glBindTexture(GL_TEXTURE_2D, white_tex);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  gl_ready = 1;
  default_shader = shader_new(fs_default, err, sizeof err);
  if (!default_shader) {
    kv_log("[GPU-bound] default shader failed: %s", err);
    gl_ready = 0;
    return 0;
  }
  reset_state();
  apply_all();
  kv_log("graphics: %s / %s / %s, window %dx%d", (const char *)glGetString(GL_VENDOR),
         (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION), win_w, win_h);
  return 1;
}

void kv_gfx_resized(void)
{
  kv_plat_get_size(&win_w, &win_h);
  if (gl_ready) { kv_gfx_flush(); apply_all(); }
}

/* ------------------------------------------------------------------ textures */
void kv_tex_apply_filter(KvTex *t)
{
  glBindTexture(GL_TEXTURE_2D, t->tex);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                  t->mipmaps ? (t->linear_min ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_NEAREST)
                             : (t->linear_min ? GL_LINEAR : GL_NEAREST));
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, t->linear_mag ? GL_LINEAR : GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, t->wrap_s_repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, t->wrap_t_repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
  batch_tex = (GLuint)-1;   /* force a rebind on the next flush */
}

static void tex_destroy(KvObj *o)
{
  KvTex *t = (KvTex *)o;
  if (gl_ready) {
    if (batch_tex == t->tex) kv_gfx_flush();
    canvas_drop_fbo(t);
    if (t->tex) glDeleteTextures(1, &t->tex);
  }
  st_texmem -= (long)t->bytes;
  if (o->type == KV_T_CANVAS) st_canvases--; else st_images--;
  kv_obj_release(t->data);
  free(t);
}

/* after a texture upload: GL errors are logged with the memory left; uploads of 2 MB or more are logged anyway
   (the Vita's VMEM is 112 MB and the game's atlases are 16 MB each in RGBA) */
static void tex_upload_check(const char *what, int w, int h, size_t bytes)
{
  GLenum e = glGetError();
  char mem[256];
  if (e == GL_NO_ERROR && bytes < (2u << 20)) return;
  kv_plat_mem_line(mem, sizeof mem);
  /* no size_t format (percent-z): the Vita's newlib printf does not know it and shifts every later argument (crash, 2026-12-09) */
  unsigned long kb = (unsigned long)(bytes / 1024);
  if (e == GL_OUT_OF_MEMORY)
    kv_log("[VMEM-bound] texture upload FAILED, out of GPU memory: %s %dx%d (%lu KB), all textures %ld KB; %s",
           what, w, h, kb, st_texmem / 1024, mem);
  else if (e != GL_NO_ERROR)
    kv_log("[GPU-bound] texture upload FAILED, GL error 0x%04x: %s %dx%d (%lu KB); %s", (unsigned)e, what, w, h, kb, mem);
  else
    kv_log("texture %s %dx%d (%lu KB), all textures %ld KB; %s", what, w, h, kb, st_texmem / 1024, mem);
}

KvTex *kv_tex_from_rgba(const uint8_t *rgba, int w, int h, int linear, int mipmaps)
{
  KvTex *t = (KvTex *)calloc(1, sizeof *t);
  kv_obj_init(&t->o, KV_T_IMAGE, tex_destroy);
  t->w = w; t->h = h;
  t->linear_min = linear >= 0 ? linear : def_min_linear;
  t->linear_mag = linear >= 0 ? linear : def_mag_linear;
  t->mipmaps = mipmaps;
  kv_gfx_flush();
  glGenTextures(1, &t->tex);
  glBindTexture(GL_TEXTURE_2D, t->tex);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  while (glGetError() != GL_NO_ERROR) {}
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
  if (mipmaps) glGenerateMipmap(GL_TEXTURE_2D);
  kv_tex_apply_filter(t);
  t->bytes = (size_t)w * (size_t)h * 4 * (mipmaps ? 4 : 3) / 3;
  st_texmem += (long)t->bytes;
  st_images++;
  tex_upload_check("image", w, h, t->bytes);
  return t;
}

#ifdef __vita__
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT5_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT 0x83F3
#endif
/* DXT5 blocks straight to the GPU (vitaGL swizzles them); 1 byte per texel instead of 4. No mipmaps (2D game,
   drawn at about 1:1). */
static KvTex *tex_from_dxt5(KvImageData *d, int linear)
{
  KvTex *t = (KvTex *)calloc(1, sizeof *t);
  kv_obj_init(&t->o, KV_T_IMAGE, tex_destroy);
  t->w = d->w; t->h = d->h;
  t->linear_min = linear >= 0 ? linear : def_min_linear;
  t->linear_mag = linear >= 0 ? linear : def_mag_linear;
  kv_gfx_flush();
  while (glGetError() != GL_NO_ERROR) {}
  glGenTextures(1, &t->tex);
  glBindTexture(GL_TEXTURE_2D, t->tex);
  {
    double t0 = kv_time(), ms;
    glCompressedTexImage2D(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, d->w, d->h, 0, (GLsizei)d->dxt_size, d->dxt);
    ms = (kv_time() - t0) * 1000;
    if (ms > 30) kv_log("[CPU-bound] texture upload took %.0f ms on the main thread (vitaGL copies and swizzles a %dx%d DXT5)",
                        ms, d->w, d->h);
  }
  kv_tex_apply_filter(t);
  t->bytes = d->dxt_size;
  st_texmem += (long)t->bytes;
  st_images++;
  tex_upload_check("dxt5", d->w, d->h, t->bytes);
  return t;
}
#endif

void kv_tex_update(KvTex *t, const uint8_t *rgba)
{
  kv_gfx_flush();
  glBindTexture(GL_TEXTURE_2D, t->tex);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, t->w, t->h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
  if (t->mipmaps) glGenerateMipmap(GL_TEXTURE_2D);
  batch_tex = (GLuint)-1;
}

KvTex *kv_check_texture(lua_State *L, int idx)
{
  KvObj *o = kv_to_any(L, idx);
  if (!o || (o->type != KV_T_IMAGE && o->type != KV_T_CANVAS)) {
    luaL_typerror(L, idx, "Texture");
    return NULL;
  }
  return (KvTex *)o;
}

static KvTex *canvas_new(int w, int h, int linear)
{
  /* where a new canvas's time goes (popups make 15-33 at once, 150-170 ms on the Vita, log_ldD): logged every 32 */
  static double c_flush, c_tex, c_fbo, c_clear, c_rest;
  static long c_n, c_px;
  KvTex *t = (KvTex *)calloc(1, sizeof *t);
  double t0 = kv_time(), t1, t2, t3, t4;
  kv_obj_init(&t->o, KV_T_CANVAS, tex_destroy);
  t->w = w; t->h = h;
  t->linear_min = linear >= 0 ? linear : def_min_linear;
  t->linear_mag = linear >= 0 ? linear : def_mag_linear;
  kv_gfx_flush();
  while (glGetError() != GL_NO_ERROR) {}
  t1 = kv_time();
  glGenTextures(1, &t->tex);
  glBindTexture(GL_TEXTURE_2D, t->tex);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
  kv_tex_apply_filter(t);
  t2 = kv_time();
  glBindFramebuffer(GL_FRAMEBUFFER, canvas_fbo(t));
  t3 = kv_time();
  glClearColor(0, 0, 0, 0);
  glClearStencil(0);
  glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
  t4 = kv_time();
  t->bytes = (size_t)w * (size_t)h * 8;
  st_texmem += (long)t->bytes;
  st_canvases++;
  tex_upload_check("canvas", w, h, t->bytes);
  apply_target();
  kv_prof[KV_PROF_CANVAS] += kv_time() - t0;   /* hitch log: "new canvases" */
  c_flush += t1 - t0; c_tex += t2 - t1; c_fbo += t3 - t2; c_clear += t4 - t3; c_rest += kv_time() - t4;
  c_px += (long)w * h;
  if (++c_n % 32 == 0) {
    double all = c_flush + c_tex + c_fbo + c_clear + c_rest;
    kv_log("[%s] canvases: %ld made, avg %.2f ms each (flush %.2f, texture %.2f, framebuffer %.2f, clear %.2f, "
           "other %.2f), avg %ld KB of pixels",
           c_fbo + c_clear > c_tex + c_flush ? "GPU-bound" : "CPU-bound", c_n, all * 1000 / 32, c_flush * 1000 / 32,
           c_tex * 1000 / 32, c_fbo * 1000 / 32, c_clear * 1000 / 32, c_rest * 1000 / 32, c_px * 4 / 32 / 1024);
    c_flush = c_tex = c_fbo = c_clear = c_rest = 0; c_px = 0;
  }
  return t;
}

/* ------------------------------------------------------------------ drawing helpers */
static void xf(const KvMat *m, float x, float y, float *ox, float *oy)
{
  *ox = m->a * x + m->c * y + m->e;
  *oy = m->b * x + m->d * y + m->f;
}

static void emit_quad(GLuint tex, const KvMat *m, float x0, float y0, float x1, float y1,
                      float u0, float v0, float u1, float v1, const uint8_t c[4])
{
  KvVert v[6];
  float px[4], py[4];
  int i;
  static const int idx[6] = { 0, 1, 2, 2, 1, 3 };
  float lx[4], ly[4], lu[4], lv[4];
  lx[0] = x0; ly[0] = y0; lu[0] = u0; lv[0] = v0;
  lx[1] = x1; ly[1] = y0; lu[1] = u1; lv[1] = v0;
  lx[2] = x0; ly[2] = y1; lu[2] = u0; lv[2] = v1;
  lx[3] = x1; ly[3] = y1; lu[3] = u1; lv[3] = v1;
  for (i = 0; i < 4; i++) xf(m, lx[i], ly[i], &px[i], &py[i]);
  for (i = 0; i < 6; i++) {
    int k = idx[i];
    v[i].x = px[k]; v[i].y = py[k]; v[i].u = lu[k]; v[i].v = lv[k];
    v[i].r = c[0]; v[i].g = c[1]; v[i].b = c[2]; v[i].a = c[3];
  }
  kv_gfx_tris(tex, v, 6);
}

void kv_gfx_arg_transform(lua_State *L, int idx, KvMat *out)
{
  KvMat local;
  double sx = luaL_optnumber(L, idx + 3, 1);
  kv_mat_set_transform(&local, luaL_optnumber(L, idx, 0), luaL_optnumber(L, idx + 1, 0), luaL_optnumber(L, idx + 2, 0),
                       sx, luaL_optnumber(L, idx + 4, sx), luaL_optnumber(L, idx + 5, 0), luaL_optnumber(L, idx + 6, 0),
                       luaL_optnumber(L, idx + 7, 0), luaL_optnumber(L, idx + 8, 0));
  kv_mat_mul(out, &cur, &local);
}

/* untextured triangles from local-space points */
static void emit_poly_tris(const float *pts, int n, const uint8_t c[4])
{
  /* triangle list given as n points (n multiple of 3) */
  KvVert v[96];
  int i, k = 0;
  for (i = 0; i < n; i++) {
    xf(&cur, pts[i * 2], pts[i * 2 + 1], &v[k].x, &v[k].y);
    v[k].u = 0; v[k].v = 0;
    v[k].r = c[0]; v[k].g = c[1]; v[k].b = c[2]; v[k].a = c[3];
    if (++k == 96) { kv_gfx_tris(white_tex, v, k); k = 0; }
  }
  if (k) kv_gfx_tris(white_tex, v, k);
}

static void fill_convex(const float *pts, int n)
{
  uint8_t c[4];
  int i;
  float tri[6];
  kv_gfx_color(c);
  for (i = 1; i + 1 < n; i++) {
    tri[0] = pts[0]; tri[1] = pts[1];
    tri[2] = pts[i * 2]; tri[3] = pts[i * 2 + 1];
    tri[4] = pts[i * 2 + 2]; tri[5] = pts[i * 2 + 3];
    emit_poly_tris(tri, 3, c);
  }
}

static void stroke(const float *pts, int n, int closed)
{
  uint8_t c[4];
  float hw = gs.line_width * 0.5f;
  int i, segs = closed ? n : n - 1;
  kv_gfx_color(c);
  for (i = 0; i < segs; i++) {
    float x0 = pts[i * 2], y0 = pts[i * 2 + 1];
    float x1 = pts[((i + 1) % n) * 2], y1 = pts[((i + 1) % n) * 2 + 1];
    float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy), nx, ny;
    float q[12];
    if (len <= 0) continue;
    nx = -dy / len * hw; ny = dx / len * hw;
    /* extend each segment by half the width so joints overlap */
    x0 -= dx / len * hw * (i > 0 || closed); y0 -= dy / len * hw * (i > 0 || closed);
    q[0] = x0 + nx; q[1] = y0 + ny; q[2] = x1 + nx; q[3] = y1 + ny; q[4] = x0 - nx; q[5] = y0 - ny;
    q[6] = x0 - nx; q[7] = y0 - ny; q[8] = x1 + nx; q[9] = y1 + ny; q[10] = x1 - nx; q[11] = y1 - ny;
    emit_poly_tris(q, 6, c);
  }
}

static int is_fill(lua_State *L, int idx)
{
  const char *m = luaL_checkstring(L, idx);
  if (strcmp(m, "fill") == 0) return 1;
  if (strcmp(m, "line") == 0) return 0;
  return luaL_error(L, "Invalid draw mode: %s", m);
}

/* ------------------------------------------------------------------ love.graphics: drawing */
static int g_draw(lua_State *L)
{
  KvObj *o = kv_to_any(L, 1);
  KvQuad *q = NULL, qv;
  KvMat m;
  uint8_t c[4];
  int argi = 2;
  if (!o) return luaL_typerror(L, 1, "Drawable");
  if (kv_to_quad(L, 2, &qv)) { q = &qv; argi = 3; }
  kv_gfx_arg_transform(L, argi, &m);
  switch (o->type) {
  case KV_T_IMAGE:
  case KV_T_CANVAS: {
    KvTex *t = (KvTex *)o;
    kv_gfx_color(c);
    if (o->type == KV_T_CANVAS && t == gs.canvas) return luaL_error(L, "Cannot render a Canvas to itself!");
    if (q) {
      emit_quad(t->tex, &m, 0, 0, (float)q->w, (float)q->h, (float)(q->x / q->sw), (float)(q->y / q->sh),
                (float)((q->x + q->w) / q->sw), (float)((q->y + q->h) / q->sh), c);
    } else {
      emit_quad(t->tex, &m, 0, 0, (float)t->w, (float)t->h, 0, 0, 1, 1, c);
    }
    return 0;
  }
  case KV_T_SPRITEBATCH:
  case KV_T_PARTICLES:
    return kv_batch_draw(L, o, &m);
  default:
    kv_stub_once(L, "love.graphics.draw(unsupported drawable)");
    return 0;
  }
}

static int g_rectangle(lua_State *L)
{
  int fill = is_fill(L, 1);
  float x = (float)luaL_checknumber(L, 2), y = (float)luaL_checknumber(L, 3);
  float w = (float)luaL_checknumber(L, 4), h = (float)luaL_checknumber(L, 5);
  float rx = (float)luaL_optnumber(L, 6, 0), ry = (float)luaL_optnumber(L, 7, rx);
  float pts[2 * 4 * 17 + 4];
  int n = 0;
  if (rx > 0 || ry > 0) {
    int seg = (int)luaL_optnumber(L, 8, 8), i, k;
    static const float cx[4] = { 1, 0, 0, 1 }, cy[4] = { 1, 1, 0, 0 };
    if (seg < 1) seg = 1;
    if (seg > 16) seg = 16;
    rx = KV_MIN(rx, w / 2); ry = KV_MIN(ry, h / 2);
    for (k = 0; k < 4; k++) {   /* corners: bottom-right, bottom-left, top-left, top-right */
      float ox = x + (cx[k] ? w - rx : rx), oy = y + (cy[k] ? h - ry : ry);
      for (i = 0; i <= seg; i++) {
        double a = (k * 0.5 + (double)i / seg * 0.5) * M_PI;
        pts[n * 2] = ox + (float)cos(a) * rx;
        pts[n * 2 + 1] = oy + (float)sin(a) * ry;
        n++;
      }
    }
  } else {
    pts[0] = x; pts[1] = y; pts[2] = x + w; pts[3] = y; pts[4] = x + w; pts[5] = y + h; pts[6] = x; pts[7] = y + h;
    n = 4;
  }
  if (fill) fill_convex(pts, n); else stroke(pts, n, 1);
  return 0;
}

static void ellipse_pts(float x, float y, float a, float b, int seg, float *pts)
{
  int i;
  for (i = 0; i < seg; i++) {
    double t = 2 * M_PI * i / seg;
    pts[i * 2] = x + (float)cos(t) * a;
    pts[i * 2 + 1] = y + (float)sin(t) * b;
  }
}

static int auto_segments(float r) { int s = (int)(r * 0.5f); return KV_CLAMP(s, 10, 128); }

static int g_circle(lua_State *L)
{
  int fill = is_fill(L, 1);
  float x = (float)luaL_checknumber(L, 2), y = (float)luaL_checknumber(L, 3), r = (float)luaL_checknumber(L, 4);
  int seg = (int)luaL_optnumber(L, 5, auto_segments(r));
  float *pts;
  if (seg < 3) seg = 3;
  pts = (float *)malloc(sizeof(float) * 2 * (size_t)seg);
  ellipse_pts(x, y, r, r, seg, pts);
  if (fill) fill_convex(pts, seg); else stroke(pts, seg, 1);
  free(pts);
  return 0;
}

static int g_ellipse(lua_State *L)
{
  int fill = is_fill(L, 1);
  float x = (float)luaL_checknumber(L, 2), y = (float)luaL_checknumber(L, 3);
  float a = (float)luaL_checknumber(L, 4), b = (float)luaL_checknumber(L, 5);
  int seg = (int)luaL_optnumber(L, 6, auto_segments(KV_MAX(a, b)));
  float *pts;
  if (seg < 3) seg = 3;
  pts = (float *)malloc(sizeof(float) * 2 * (size_t)seg);
  ellipse_pts(x, y, a, b, seg, pts);
  if (fill) fill_convex(pts, seg); else stroke(pts, seg, 1);
  free(pts);
  return 0;
}

static int g_arc(lua_State *L)
{
  int fill = is_fill(L, 1), i = 2, seg, k, n = 0;
  const char *type = "pie";
  float x, y, r, a1, a2, *pts;
  if (lua_type(L, 2) == LUA_TSTRING) { type = lua_tostring(L, 2); i = 3; }
  x = (float)luaL_checknumber(L, i); y = (float)luaL_checknumber(L, i + 1); r = (float)luaL_checknumber(L, i + 2);
  a1 = (float)luaL_checknumber(L, i + 3); a2 = (float)luaL_checknumber(L, i + 4);
  seg = (int)luaL_optnumber(L, i + 5, auto_segments(r));
  if (seg < 1) seg = 1;
  pts = (float *)malloc(sizeof(float) * 2 * (size_t)(seg + 2));
  if (strcmp(type, "pie") == 0) { pts[0] = x; pts[1] = y; n = 1; }
  for (k = 0; k <= seg; k++) {
    double a = a1 + (a2 - a1) * k / seg;
    pts[n * 2] = x + (float)cos(a) * r;
    pts[n * 2 + 1] = y + (float)sin(a) * r;
    n++;
  }
  if (fill) fill_convex(pts, n); else stroke(pts, n, strcmp(type, "open") != 0);
  free(pts);
  return 0;
}

/* points from varargs or one table */
static float *get_points(lua_State *L, int idx, int *np)
{
  int n, i;
  float *pts;
  if (lua_istable(L, idx)) {
    n = (int)lua_objlen(L, idx);
    pts = (float *)malloc(sizeof(float) * (size_t)(n + 2));
    for (i = 0; i < n; i++) { lua_rawgeti(L, idx, i + 1); pts[i] = (float)lua_tonumber(L, -1); lua_pop(L, 1); }
  } else {
    n = lua_gettop(L) - idx + 1;
    pts = (float *)malloc(sizeof(float) * (size_t)(n + 2));
    for (i = 0; i < n; i++) pts[i] = (float)luaL_checknumber(L, idx + i);
  }
  *np = n / 2;
  return pts;
}

static int g_line(lua_State *L)
{
  int n;
  float *pts = get_points(L, 1, &n);
  if (n >= 2) stroke(pts, n, 0);
  free(pts);
  return 0;
}

static int g_polygon(lua_State *L)
{
  int fill = is_fill(L, 1), n;
  float *pts = get_points(L, 2, &n);
  if (n >= 3) { if (fill) fill_convex(pts, n); else stroke(pts, n, 1); }
  free(pts);
  return 0;
}

static int g_points(lua_State *L)
{
  int n, i;
  float *pts = get_points(L, 1, &n), h = gs.point_size * 0.5f;
  uint8_t c[4];
  kv_gfx_color(c);
  for (i = 0; i < n; i++)
    emit_quad(white_tex, &cur, pts[i * 2] - h, pts[i * 2 + 1] - h, pts[i * 2] + h, pts[i * 2 + 1] + h, 0, 0, 1, 1, c);
  free(pts);
  return 0;
}

static void read_color(lua_State *L, int idx, float out[4])
{
  int i;
  if (lua_istable(L, idx)) {
    for (i = 0; i < 4; i++) {
      lua_rawgeti(L, idx, i + 1);
      out[i] = (float)(lua_isnumber(L, -1) ? lua_tonumber(L, -1) : (i == 3 ? 255 : 0));
      lua_pop(L, 1);
    }
  } else {
    for (i = 0; i < 3; i++) out[i] = (float)luaL_checknumber(L, idx + i);
    out[3] = (float)luaL_optnumber(L, idx + 3, 255);
  }
}

static int g_clear(lua_State *L)
{
  float c[4];
  kv_gfx_flush();
  if (lua_gettop(L) == 0) c[0] = c[1] = c[2] = c[3] = 0;   /* 0.10.x: no args = transparent black, not the bg */
  else read_color(L, 1, c);
  glDisable(GL_SCISSOR_TEST);
  if (gs.scissor) apply_scissor();   /* LÖVE clears only inside the scissor */
  glColorMask(1, 1, 1, 1);
  glClearColor(c[0] / 255.f, c[1] / 255.f, c[2] / 255.f, c[3] / 255.f);
  glClearStencil(0);
  glStencilMask(0xFF);
  glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
  glColorMask((GLboolean)gs.mask[0], (GLboolean)gs.mask[1], (GLboolean)gs.mask[2], (GLboolean)gs.mask[3]);
  return 0;
}

void kv_main_before_present(void);   /* kv_main.c: screenshots for the test harness */
void kv_main_after_present(void);    /* kv_main.c: frame stats, scripted input */

/* ---- the button cursor (kv_pad_cursor_set, driven by the Vita's d-pad / left stick): a ring drawn by us on top of
   the game's frame, in screen coordinates (not zoomed), only while it is in use. */
static int pad_cur_on;
static double pad_cur_x, pad_cur_y;
void kv_pad_cursor_set(int on, double sx, double sy) { pad_cur_on = on; pad_cur_x = sx; pad_cur_y = sy; }

static void draw_pad_cursor(void)
{
  KvVert v[12 * 24];
  const double TAU = 6.283185307179586;
  int i, n = 0;
  Shader *saved_shader = gs.shader;
  if (!pad_cur_on || gs.canvas) return;
  kv_gfx_flush();
  glDisable(GL_SCISSOR_TEST);
  glDisable(GL_STENCIL_TEST);
  glColorMask(1, 1, 1, 1);
  glEnable(GL_BLEND);
  glBlendEquation(GL_FUNC_ADD);
  glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  set_proj(win_w, win_h, 1);
  gs.shader = NULL;
  for (i = 0; i < 24; i++) {   /* white ring (r 9..13) with a dark outer ring (13..15) */
    double a0 = i * TAU / 24, a1 = (i + 1) * TAU / 24;
    int ring;
    for (ring = 0; ring < 2; ring++) {
      double r0 = ring ? 13 : 9, r1 = ring ? 15 : 13;
      uint8_t c = ring ? 30 : 255, al = ring ? 160 : 235;
      KvVert q[4] = {
        { (float)(pad_cur_x + cos(a0) * r0), (float)(pad_cur_y + sin(a0) * r0), 0, 0, c, c, c, al },
        { (float)(pad_cur_x + cos(a0) * r1), (float)(pad_cur_y + sin(a0) * r1), 0, 0, c, c, c, al },
        { (float)(pad_cur_x + cos(a1) * r1), (float)(pad_cur_y + sin(a1) * r1), 0, 0, c, c, c, al },
        { (float)(pad_cur_x + cos(a1) * r0), (float)(pad_cur_y + sin(a1) * r0), 0, 0, c, c, c, al } };
      if (n + 6 > (int)(sizeof v / sizeof v[0])) break;
      v[n++] = q[0]; v[n++] = q[1]; v[n++] = q[2]; v[n++] = q[0]; v[n++] = q[2]; v[n++] = q[3];
    }
  }
  kv_gfx_tris(white_tex, v, n);
  kv_gfx_flush();
  gs.shader = saved_shader;
  apply_all();
}

static int g_present(lua_State *L)
{
  (void)L;
  double t0;
  kv_gfx_flush();
  draw_pad_cursor();
  kv_main_before_present();
  t0 = kv_time();
  kv_plat_swap();
  kv_prof[KV_PROF_SWAP] += kv_time() - t0;
  kv_main_after_present();
  st_drawcalls = 0; st_canvasswitches = 0; st_shaderswitches = 0;
  return 0;
}

/* ------------------------------------------------------------------ state setters */
static int g_setColor(lua_State *L) { read_color(L, 1, gs.color); return 0; }
static int g_getColor(lua_State *L) { int i; for (i = 0; i < 4; i++) lua_pushnumber(L, gs.color[i]); return 4; }
static int g_setBackgroundColor(lua_State *L) { read_color(L, 1, gs.bg); return 0; }
static int g_getBackgroundColor(lua_State *L) { int i; for (i = 0; i < 4; i++) lua_pushnumber(L, gs.bg[i]); return 4; }
static int g_setColorMask(lua_State *L)
{
  int i;
  kv_gfx_flush();
  for (i = 0; i < 4; i++) gs.mask[i] = lua_gettop(L) == 0 ? 1 : lua_toboolean(L, i + 1);
  glColorMask((GLboolean)gs.mask[0], (GLboolean)gs.mask[1], (GLboolean)gs.mask[2], (GLboolean)gs.mask[3]);
  return 0;
}
static int g_getColorMask(lua_State *L) { int i; for (i = 0; i < 4; i++) lua_pushboolean(L, gs.mask[i]); return 4; }

static int g_setBlendMode(lua_State *L)
{
  const char *m = luaL_checkstring(L, 1);
  const char *am = luaL_optstring(L, 2, "alphamultiply");
  int i;
  for (i = 0; blend_names[i]; i++) if (strcmp(blend_names[i], m) == 0) break;
  if (!blend_names[i]) return luaL_error(L, "Invalid blend mode: %s", m);
  kv_gfx_flush();
  gs.blend = i;
  gs.premul = strcmp(am, "premultiplied") == 0;
  apply_blend();
  return 0;
}
static int g_getBlendMode(lua_State *L)
{
  lua_pushstring(L, blend_names[gs.blend]);
  lua_pushstring(L, gs.premul ? "premultiplied" : "alphamultiply");
  return 2;
}

static int g_setScissor(lua_State *L)
{
  kv_gfx_flush();
  if (lua_gettop(L) == 0 || lua_isnil(L, 1)) {
    gs.scissor = 0;
  } else {
    gs.scissor = 1;
    gs.sx = (int)luaL_checknumber(L, 1); gs.sy = (int)luaL_checknumber(L, 2);
    gs.sw = (int)luaL_checknumber(L, 3); gs.sh = (int)luaL_checknumber(L, 4);
  }
  apply_scissor();
  return 0;
}
static int g_intersectScissor(lua_State *L)
{
  int x = (int)luaL_checknumber(L, 1), y = (int)luaL_checknumber(L, 2);
  int w = (int)luaL_checknumber(L, 3), h = (int)luaL_checknumber(L, 4);
  kv_gfx_flush();
  if (gs.scissor) {
    int x1 = KV_MAX(x, gs.sx), y1 = KV_MAX(y, gs.sy);
    int x2 = KV_MIN(x + w, gs.sx + gs.sw), y2 = KV_MIN(y + h, gs.sy + gs.sh);
    x = x1; y = y1; w = KV_MAX(0, x2 - x1); h = KV_MAX(0, y2 - y1);
  }
  gs.scissor = 1; gs.sx = x; gs.sy = y; gs.sw = w; gs.sh = h;
  apply_scissor();
  return 0;
}
static int g_getScissor(lua_State *L)
{
  if (!gs.scissor) return 0;
  lua_pushinteger(L, gs.sx); lua_pushinteger(L, gs.sy); lua_pushinteger(L, gs.sw); lua_pushinteger(L, gs.sh);
  return 4;
}

static int g_setLineWidth(lua_State *L) { gs.line_width = (float)luaL_checknumber(L, 1); return 0; }
static int g_getLineWidth(lua_State *L) { lua_pushnumber(L, gs.line_width); return 1; }
static int g_setPointSize(lua_State *L) { gs.point_size = (float)luaL_checknumber(L, 1); return 0; }
static int g_getPointSize(lua_State *L) { lua_pushnumber(L, gs.point_size); return 1; }
static int g_noop(lua_State *L) { (void)L; return 0; }

static int filter_linear(lua_State *L, const char *s)
{
  if (strcmp(s, "linear") == 0) return 1;
  if (strcmp(s, "nearest") == 0) return 0;
  return luaL_error(L, "Invalid filter mode: %s", s);
}
static int g_setDefaultFilter(lua_State *L)
{
  def_min_linear = filter_linear(L, luaL_checkstring(L, 1));
  def_mag_linear = filter_linear(L, luaL_optstring(L, 2, lua_tostring(L, 1)));
  return 0;
}
static int g_getDefaultFilter(lua_State *L)
{
  lua_pushstring(L, def_min_linear ? "linear" : "nearest");
  lua_pushstring(L, def_mag_linear ? "linear" : "nearest");
  lua_pushnumber(L, 1);
  return 3;
}

/* ---- stencil */
static int stencil_action(const char *a)
{
  if (strcmp(a, "replace") == 0) return GL_REPLACE;
  if (strcmp(a, "increment") == 0) return GL_INCR;
  if (strcmp(a, "decrement") == 0) return GL_DECR;
  if (strcmp(a, "incrementwrap") == 0) return GL_INCR_WRAP;
  if (strcmp(a, "decrementwrap") == 0) return GL_DECR_WRAP;
  if (strcmp(a, "invert") == 0) return GL_INVERT;
  return GL_REPLACE;
}

static int g_stencil(lua_State *L)
{
  int action = stencil_action(luaL_optstring(L, 2, "replace"));
  int value = (int)luaL_optnumber(L, 3, 1);
  int keep = lua_toboolean(L, 4);
  luaL_checktype(L, 1, LUA_TFUNCTION);
  kv_gfx_flush();
  if (gs.canvas) gs.canvas->stencil_used = 1;
  if (!keep) { glDisable(GL_SCISSOR_TEST); apply_scissor(); glStencilMask(0xFF); glClearStencil(0); glClear(GL_STENCIL_BUFFER_BIT); }
  in_stencil = 1;
  glEnable(GL_STENCIL_TEST);
  glStencilFunc(GL_ALWAYS, value, 0xFF);
  glStencilOp(GL_KEEP, GL_KEEP, (GLenum)action);
  glColorMask(0, 0, 0, 0);
  lua_pushvalue(L, 1);
  if (lua_pcall(L, 0, 0, 0) != 0) {
    in_stencil = 0;
    glColorMask((GLboolean)gs.mask[0], (GLboolean)gs.mask[1], (GLboolean)gs.mask[2], (GLboolean)gs.mask[3]);
    apply_stencil();
    return lua_error(L);
  }
  kv_gfx_flush();
  in_stencil = 0;
  glColorMask((GLboolean)gs.mask[0], (GLboolean)gs.mask[1], (GLboolean)gs.mask[2], (GLboolean)gs.mask[3]);
  apply_stencil();
  return 0;
}

static int g_setStencilTest(lua_State *L)
{
  static const char *names[] = { "", "equal", "notequal", "less", "lequal", "gequal", "greater", NULL };
  kv_gfx_flush();
  if (lua_gettop(L) == 0 || lua_isnil(L, 1)) {
    gs.stencil_cmp = 0;
  } else {
    const char *c = luaL_checkstring(L, 1);
    int i;
    for (i = 1; names[i]; i++) if (strcmp(names[i], c) == 0) break;
    if (!names[i]) return luaL_error(L, "Invalid compare mode: %s", c);
    gs.stencil_cmp = i;
    gs.stencil_val = (int)luaL_checknumber(L, 2);
  }
  apply_stencil();
  return 0;
}
static int g_getStencilTest(lua_State *L)
{
  static const char *names[] = { "always", "equal", "notequal", "less", "lequal", "gequal", "greater" };
  lua_pushstring(L, names[gs.stencil_cmp]);
  lua_pushinteger(L, gs.stencil_val);
  return 2;
}

/* ---- transforms */
static int g_push(lua_State *L)
{
  if (msp >= STACK_MAX) return luaL_error(L, "Maximum stack depth reached (more pushes than pops?)");
  mstack[msp] = cur;
  sstack_saved[msp] = lua_isstring(L, 1) && strcmp(lua_tostring(L, 1), "all") == 0;
  if (sstack_saved[msp]) {
    sstack[msp] = gs;
    kv_obj_retain(gs.font); kv_obj_retain((KvObj *)gs.canvas); kv_obj_retain((KvObj *)gs.shader);
  }
  msp++;
  return 0;
}
static int g_pop(lua_State *L)
{
  if (msp <= 0) return luaL_error(L, "Minimum stack depth reached (more pops than pushes?)");
  msp--;
  cur = mstack[msp];
  if (sstack_saved[msp]) {
    kv_gfx_flush();
    kv_obj_release(gs.font); kv_obj_release((KvObj *)gs.canvas); kv_obj_release((KvObj *)gs.shader);
    gs = sstack[msp];
    apply_all();
  }
  return 0;
}
static int g_origin(lua_State *L) { (void)L; kv_mat_identity(&cur); return 0; }
static int g_translate(lua_State *L)
{
  KvMat t;
  kv_mat_identity(&t);
  t.e = (float)luaL_checknumber(L, 1); t.f = (float)luaL_checknumber(L, 2);
  kv_mat_mul(&cur, &cur, &t);
  return 0;
}
static int g_rotate(lua_State *L)
{
  KvMat t;
  double r = luaL_checknumber(L, 1);
  kv_mat_identity(&t);
  t.a = (float)cos(r); t.b = (float)sin(r); t.c = -t.b; t.d = t.a;
  kv_mat_mul(&cur, &cur, &t);
  return 0;
}
static int g_scale(lua_State *L)
{
  KvMat t;
  double sx = luaL_checknumber(L, 1);
  kv_mat_identity(&t);
  t.a = (float)sx; t.d = (float)luaL_optnumber(L, 2, sx);
  kv_mat_mul(&cur, &cur, &t);
  return 0;
}
static int g_shear(lua_State *L)
{
  KvMat t;
  kv_mat_identity(&t);
  t.c = (float)luaL_checknumber(L, 1); t.b = (float)luaL_optnumber(L, 2, 0);
  kv_mat_mul(&cur, &cur, &t);
  return 0;
}

/* ---- render targets */
static int g_setCanvas(lua_State *L)
{
  KvTex *c = NULL;
  if (lua_istable(L, 1)) { lua_rawgeti(L, 1, 1); lua_replace(L, 1); }
  if (!lua_isnoneornil(L, 1)) c = (KvTex *)kv_check_obj(L, 1, KV_T_CANVAS);
  if (lua_gettop(L) > 1 && !lua_isnil(L, 2)) kv_stub_once(L, "love.graphics.setCanvas(multiple canvases)");
  if (c == gs.canvas) return 0;
  {
    double t0 = kv_time();
    kv_gfx_flush();
    kv_obj_retain((KvObj *)c);
    kv_obj_release((KvObj *)gs.canvas);
    gs.canvas = c;
    st_canvasswitches++;
    apply_target();
    apply_scissor();
    apply_stencil();
    kv_prof[KV_PROF_SETCANVAS] += kv_time() - t0;   /* hitch log: "canvas switches" (flush + render-target change) */
  }
  return 0;
}
static int g_getCanvas(lua_State *L)
{
  if (!gs.canvas) return 0;
  kv_obj_retain((KvObj *)gs.canvas);
  kv_push_obj(L, (KvObj *)gs.canvas);
  return 1;
}

/* ---- shaders */
static int g_newShader(lua_State *L)
{
  const char *code = luaL_checkstring(L, 1);
  char err[2048];
  Shader *s;
  if (lua_isstring(L, 2)) code = lua_tostring(L, 2);   /* (vertex, pixel): we only use the pixel effect */
  if (!strstr(code, "effect") && kv_fs_exists(code, NULL)) {
    size_t len;
    char *d = kv_fs_read(code, &len);
    s = shader_new(d, err, sizeof err);
    free(d);
  } else {
    s = shader_new(code, err, sizeof err);
  }
  if (!s) return luaL_error(L, "Cannot compile pixel shader code:\n%s", err);
  apply_all();
  kv_push_obj(L, &s->o);
  return 1;
}
static int g_setShader(lua_State *L)
{
  Shader *s = lua_isnoneornil(L, 1) ? NULL : (Shader *)kv_check_obj(L, 1, KV_T_SHADER);
  if (s == gs.shader) return 0;
  kv_gfx_flush();
  kv_obj_retain((KvObj *)s);
  kv_obj_release((KvObj *)gs.shader);
  gs.shader = s;
  return 0;
}
static int g_getShader(lua_State *L)
{
  if (!gs.shader) return 0;
  kv_obj_retain((KvObj *)gs.shader);
  kv_push_obj(L, (KvObj *)gs.shader);
  return 1;
}

static int sh_send(lua_State *L)
{
  Shader *s = (Shader *)kv_check_obj(L, 1, KV_T_SHADER);
  const char *name = luaL_checkstring(L, 2);
  int i, n = lua_gettop(L) - 2, comps = 1, isint = 0, k;
  float fv[64];
  GLint iv[64];
  for (i = 0; i < s->nuni; i++) if (strcmp(s->uni[i].name, name) == 0) break;
  if (i == s->nuni) return luaL_error(L, "Shader uniform '%s' does not exist.\nA common error is to define but not use the variable.", name);
  switch (s->uni[i].type) {
  case GL_FLOAT: comps = 1; break;
  case GL_FLOAT_VEC2: comps = 2; break;
  case GL_FLOAT_VEC3: comps = 3; break;
  case GL_FLOAT_VEC4: comps = 4; break;
  case GL_INT: case GL_BOOL: comps = 1; isint = 1; break;
  case GL_INT_VEC2: case GL_BOOL_VEC2: comps = 2; isint = 1; break;
  case GL_INT_VEC3: case GL_BOOL_VEC3: comps = 3; isint = 1; break;
  case GL_INT_VEC4: case GL_BOOL_VEC4: comps = 4; isint = 1; break;
  case GL_SAMPLER_2D: {
    KvTex *t = kv_check_texture(L, 3);
    kv_gfx_flush();
    glUseProgram(s->prog);
    cur_prog = s->prog;
    if (!s->uni[i].unit) s->uni[i].unit = 1 + i % 7;
    glActiveTexture(GL_TEXTURE0 + s->uni[i].unit);
    glBindTexture(GL_TEXTURE_2D, t->tex);
    glActiveTexture(GL_TEXTURE0);
    glUniform1i(s->uni[i].loc, s->uni[i].unit);
    return 0;
  }
  default:
    kv_stub_once(L, "Shader:send (matrix uniform)");
    return 0;
  }
  if (n > s->uni[i].size) n = s->uni[i].size;
  if (n * comps > 64) n = 64 / comps;
  for (k = 0; k < n; k++) {
    int idx = 3 + k, c;
    if (comps == 1) {
      double v = lua_isboolean(L, idx) ? lua_toboolean(L, idx) : luaL_checknumber(L, idx);
      fv[k] = (float)v; iv[k] = (GLint)v;
    } else {
      luaL_checktype(L, idx, LUA_TTABLE);
      for (c = 0; c < comps; c++) {
        double v;
        lua_rawgeti(L, idx, c + 1);
        v = lua_isboolean(L, -1) ? lua_toboolean(L, -1) : lua_tonumber(L, -1);
        lua_pop(L, 1);
        fv[k * comps + c] = (float)v; iv[k * comps + c] = (GLint)v;
      }
    }
  }
  kv_gfx_flush();
  glUseProgram(s->prog);
  cur_prog = s->prog;
  if (isint) {
    if (comps == 1) glUniform1iv(s->uni[i].loc, n, iv);
    else if (comps == 2) glUniform2iv(s->uni[i].loc, n, iv);
    else if (comps == 3) glUniform3iv(s->uni[i].loc, n, iv);
    else glUniform4iv(s->uni[i].loc, n, iv);
  } else {
    if (comps == 1) glUniform1fv(s->uni[i].loc, n, fv);
    else if (comps == 2) glUniform2fv(s->uni[i].loc, n, fv);
    else if (comps == 3) glUniform3fv(s->uni[i].loc, n, fv);
    else glUniform4fv(s->uni[i].loc, n, fv);
  }
  return 0;
}
static int sh_getWarnings(lua_State *L) { lua_pushstring(L, ""); return 1; }
static int sh_hasUniform(lua_State *L)
{
  Shader *s = (Shader *)kv_check_obj(L, 1, KV_T_SHADER);
  const char *name = luaL_checkstring(L, 2);
  int i;
  for (i = 0; i < s->nuni; i++) if (strcmp(s->uni[i].name, name) == 0) { lua_pushboolean(L, 1); return 1; }
  lua_pushboolean(L, 0);
  return 1;
}
static int sh_getExternVariable(lua_State *L)
{
  Shader *s = (Shader *)kv_check_obj(L, 1, KV_T_SHADER);
  const char *name = luaL_checkstring(L, 2);
  int i;
  for (i = 0; i < s->nuni; i++) if (strcmp(s->uni[i].name, name) == 0) {
    lua_pushstring(L, s->uni[i].type == GL_SAMPLER_2D ? "image" : "float");
    lua_pushinteger(L, 1);
    lua_pushinteger(L, s->uni[i].size);
    return 3;
  }
  return 0;
}

/* ---- objects: Image, Canvas, Quad */
KvImageData *kv_imagedata_from_arg(lua_State *L, int idx, int *owned);   /* kv_image.c */

static int g_newImage_(lua_State *L)
{
  int owned = 0, mipmaps = 0, linear = -1;
  KvImageData *d;
  KvTex *t;
  KvObj *o = kv_to_any(L, 1);
  if (o && o->type == KV_T_COMPRESSEDDATA) return luaL_error(L, "Compressed images are not supported");
  if (lua_istable(L, 2)) {
    lua_getfield(L, 2, "mipmaps"); mipmaps = lua_toboolean(L, -1); lua_pop(L, 1);
    lua_getfield(L, 2, "linear"); lua_pop(L, 1);   /* sRGB flag: not used (no gamma-correct rendering) */
  }
  d = kv_imagedata_from_arg(L, 1, &owned);
  {   /* Old screens' images are freed only when Lua collects them, so on a stage change old and new could share VMEM
         and run it out (the owner's stage 3 crash, 2026-12-09: 4.5 MB VMEM free). When VMEM is nearly gone, collect
         first. The threshold was 24 MB: then this ran on every stage load and every return to the map and freed 34-66 KB
         in 420-630 ms each time (15 of 15, log_ldA / log_ldB), because the old screen is still referenced at that
         point (the game's own collects a moment later free it). Now it is a last resort only (KV_VRAM_RESERVE). */
    static double no_gain_until;   /* a collection that freed nothing is not repeated for 2 s (it costs a stall) */
    size_t need = d->dxt ? d->dxt_size : (size_t)d->w * d->h * 4, before = kv_plat_vram_free();
    if (before < need + KV_VRAM_RESERVE && kv_time() >= no_gain_until) {
      double t0 = kv_time();
      lua_gc(L, LUA_GCCOLLECT, 0);
      lua_gc(L, LUA_GCCOLLECT, 0);   /* second pass: objects whose __gc ran in the first */
      if (kv_plat_vram_free() < before + need) no_gain_until = kv_time() + 2.0;
      kv_log("[VMEM-bound] VMEM low before a %lu KB texture (%lu KB free): full Lua GC freed %ld KB in %.0f ms",
             (unsigned long)(need / 1024), (unsigned long)(before / 1024),
             ((long)kv_plat_vram_free() - (long)before) / 1024, (kv_time() - t0) * 1000);
    }
  }
#ifdef __vita__
  if (d->dxt && !d->px) t = tex_from_dxt5(d, linear);  /* the GPU samples DXT5 natively: no RGBA copy at all */
  else
#endif
  {
    uint8_t *px = kv_imagedata_rgba(d);   /* PC: DXT5 data is decoded here (and checks the encoder by eye) */
    if (!px) {
      if (owned) kv_obj_release(&d->o);
      return luaL_error(L, "[RAM-bound] Image could not be created: no memory for %dx%d pixels", d->w, d->h);
    }
    t = kv_tex_from_rgba(px, d->w, d->h, linear, mipmaps);
  }
#ifdef __vita__
  /* RAM is the scarce resource: the game never calls Image:getData/refresh, so the decoded pixels are not kept.
   * (An ImageData the game passed in stays alive only as long as the game holds it.) */
  if (owned) kv_obj_release(&d->o);
#else
  t->data = &d->o;                /* keep the pixels for getData / refresh */
  if (!owned) kv_obj_retain(&d->o);
#endif
  kv_push_obj(L, &t->o);
  return 1;
}
static int g_newImage(lua_State *L)   /* timed for the hitch log ("new images": file read, decode, upload) */
{
  double t0 = kv_time();
  int r = g_newImage_(L);
  kv_prof[KV_PROF_IMAGE] += kv_time() - t0;
  return r;
}

static int g_newCanvas(lua_State *L)
{
  int w = (int)luaL_optnumber(L, 1, win_w), h = (int)luaL_optnumber(L, 2, win_h);
  KvTex *t;
  if (w <= 0 || h <= 0) return luaL_error(L, "Invalid canvas size %dx%d", w, h);
  t = canvas_new(w, h, -1);
  kv_push_obj(L, &t->o);
  return 1;
}

/* Quads are plain Lua tables { x, y, w, h, sw, sh } with a shared metatable, not userdata. The game keeps ~6900 of them
 * (one per sprite frame); every userdata is walked by LuaJIT's atomic GC phase, which cannot be split across frames:
 * on the Vita the quads cost ~12 ms of a 25 ms GC pause (a dropped frame every ~10-20 s). A table is marked in the
 * incremental phase instead. A quad holds no C resource, so it needs no finalizer. */
#define QUAD_MT "kv.Quad"

int kv_to_quad(lua_State *L, int idx, KvQuad *q)
{
  int is;
  if (lua_type(L, idx) != LUA_TTABLE || !lua_getmetatable(L, idx)) return 0;
  luaL_getmetatable(L, QUAD_MT);
  is = lua_rawequal(L, -1, -2);
  lua_pop(L, 2);
  if (!is) return 0;
  if (idx < 0 && idx > LUA_REGISTRYINDEX) idx = lua_gettop(L) + idx + 1;
  lua_rawgeti(L, idx, 1); q->x = lua_tonumber(L, -1);
  lua_rawgeti(L, idx, 2); q->y = lua_tonumber(L, -1);
  lua_rawgeti(L, idx, 3); q->w = lua_tonumber(L, -1);
  lua_rawgeti(L, idx, 4); q->h = lua_tonumber(L, -1);
  lua_rawgeti(L, idx, 5); q->sw = lua_tonumber(L, -1);
  lua_rawgeti(L, idx, 6); q->sh = lua_tonumber(L, -1);
  lua_pop(L, 6);
  return 1;
}

int kv_is_quad(lua_State *L, int idx)
{
  KvQuad q;
  return kv_to_quad(L, idx, &q);
}

void kv_check_quad(lua_State *L, int idx, KvQuad *q)
{
  if (!kv_to_quad(L, idx, q)) luaL_typerror(L, idx, "Quad");
}

static int g_newQuad(lua_State *L)
{
  int i;
  lua_createtable(L, 6, 0);
  for (i = 1; i <= 6; i++) { lua_pushnumber(L, luaL_checknumber(L, i)); lua_rawseti(L, -2, i); }
  luaL_getmetatable(L, QUAD_MT);
  lua_setmetatable(L, -2);
  return 1;
}

#define TEX(L) kv_check_texture(L, 1)
static int t_getWidth(lua_State *L) { lua_pushinteger(L, TEX(L)->w); return 1; }
static int t_getHeight(lua_State *L) { lua_pushinteger(L, TEX(L)->h); return 1; }
static int t_getDimensions(lua_State *L) { KvTex *t = TEX(L); lua_pushinteger(L, t->w); lua_pushinteger(L, t->h); return 2; }
static int t_setFilter(lua_State *L)
{
  KvTex *t = TEX(L);
  kv_gfx_flush();
  t->linear_min = filter_linear(L, luaL_checkstring(L, 2));
  t->linear_mag = filter_linear(L, luaL_optstring(L, 3, lua_tostring(L, 2)));
  kv_tex_apply_filter(t);
  return 0;
}
static int t_getFilter(lua_State *L)
{
  KvTex *t = TEX(L);
  lua_pushstring(L, t->linear_min ? "linear" : "nearest");
  lua_pushstring(L, t->linear_mag ? "linear" : "nearest");
  lua_pushnumber(L, 1);
  return 3;
}
static int t_setWrap(lua_State *L)
{
  KvTex *t = TEX(L);
  const char *s = luaL_checkstring(L, 2), *v = luaL_optstring(L, 3, s);
  kv_gfx_flush();
  t->wrap_s_repeat = strcmp(s, "repeat") == 0;
  t->wrap_t_repeat = strcmp(v, "repeat") == 0;
  kv_tex_apply_filter(t);
  return 0;
}
static int t_getWrap(lua_State *L)
{
  KvTex *t = TEX(L);
  lua_pushstring(L, t->wrap_s_repeat ? "repeat" : "clamp");
  lua_pushstring(L, t->wrap_t_repeat ? "repeat" : "clamp");
  return 2;
}
static int t_setMipmapFilter(lua_State *L) { (void)TEX(L); return 0; }
static int t_getMipmapFilter(lua_State *L) { (void)TEX(L); return 0; }
static int img_getData(lua_State *L)
{
  KvTex *t = (KvTex *)kv_check_obj(L, 1, KV_T_IMAGE);
  if (!t->data) return 0;
  kv_obj_retain(t->data);
  kv_push_obj(L, t->data);
  return 1;
}
static int img_refresh(lua_State *L)
{
  KvTex *t = (KvTex *)kv_check_obj(L, 1, KV_T_IMAGE);
  if (t->data) kv_tex_update(t, ((KvImageData *)t->data)->px);
  return 0;
}
static int img_isCompressed(lua_State *L) { lua_pushboolean(L, 0); return 1; }
static int img_getFlags(lua_State *L)
{
  KvTex *t = (KvTex *)kv_check_obj(L, 1, KV_T_IMAGE);
  lua_newtable(L);
  lua_pushboolean(L, t->mipmaps); lua_setfield(L, -2, "mipmaps");
  lua_pushboolean(L, 0); lua_setfield(L, -2, "linear");
  return 1;
}

static int cv_newImageData(lua_State *L)
{
  KvTex *t = (KvTex *)kv_check_obj(L, 1, KV_T_CANVAS);
  KvImageData *d = kv_imagedata_new(t->w, t->h, NULL);
  kv_gfx_flush();
  glBindFramebuffer(GL_FRAMEBUFFER, canvas_fbo(t));
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, t->w, t->h, GL_RGBA, GL_UNSIGNED_BYTE, d->px);
  apply_target();
  kv_push_obj(L, &d->o);
  return 1;
}
static int cv_renderTo(lua_State *L)
{
  KvTex *t = (KvTex *)kv_check_obj(L, 1, KV_T_CANVAS);
  KvTex *prev = gs.canvas;
  int err;
  double t0 = kv_time(), t1;
  luaL_checktype(L, 2, LUA_TFUNCTION);
  kv_gfx_flush();
  kv_obj_retain((KvObj *)prev);
  kv_obj_retain(&t->o);
  gs.canvas = t;
  apply_target(); apply_scissor();
  kv_prof[KV_PROF_SETCANVAS] += kv_time() - t0;
  lua_pushvalue(L, 2);
  err = lua_pcall(L, 0, 0, 0);
  t1 = kv_time();
  kv_gfx_flush();   /* the canvas's draws (render-target scene) */
  kv_obj_release(&t->o);
  gs.canvas = prev;   /* the reference taken above moves back into gs */
  apply_target(); apply_scissor();
  kv_prof[KV_PROF_SETCANVAS] += kv_time() - t1;
  if (err) return lua_error(L);
  return 0;
}
static int cv_getFormat(lua_State *L) { lua_pushstring(L, "normal"); return 1; }
static int cv_getMSAA(lua_State *L) { lua_pushinteger(L, 0); return 1; }

static int q_getViewport(lua_State *L)
{
  KvQuad q;
  kv_check_quad(L, 1, &q);
  lua_pushnumber(L, q.x); lua_pushnumber(L, q.y); lua_pushnumber(L, q.w); lua_pushnumber(L, q.h);
  return 4;
}
static int q_setViewport(lua_State *L)
{
  KvQuad q;
  int i;
  kv_check_quad(L, 1, &q);
  for (i = 1; i <= 4; i++) { lua_pushnumber(L, luaL_checknumber(L, i + 1)); lua_rawseti(L, 1, i); }
  return 0;
}
static int q_getTextureDimensions(lua_State *L)
{
  KvQuad q;
  kv_check_quad(L, 1, &q);
  lua_pushnumber(L, q.sw); lua_pushnumber(L, q.sh);
  return 2;
}
static int q_type(lua_State *L) { lua_pushstring(L, "Quad"); return 1; }
static int q_typeOf(lua_State *L)
{
  const char *n = luaL_checkstring(L, 2);
  lua_pushboolean(L, strcmp(n, "Quad") == 0 || strcmp(n, "Object") == 0);
  return 1;
}
static int q_release(lua_State *L) { lua_pushboolean(L, 1); return 1; }
static int q_tostring(lua_State *L) { lua_pushfstring(L, "Quad: %p", lua_topointer(L, 1)); return 1; }

static void register_quad(lua_State *L, const luaL_Reg *methods)
{
  luaL_newmetatable(L, QUAD_MT);
  lua_newtable(L);
  luaL_register(L, NULL, methods);
  lua_pushcfunction(L, q_type); lua_setfield(L, -2, "type");
  lua_pushcfunction(L, q_typeOf); lua_setfield(L, -2, "typeOf");
  lua_pushcfunction(L, q_release); lua_setfield(L, -2, "release");
  lua_setfield(L, -2, "__index");
  lua_pushcfunction(L, q_tostring); lua_setfield(L, -2, "__tostring");
  lua_pop(L, 1);
}

/* ---- info */
static int g_getDimensions(lua_State *L) { lua_pushinteger(L, win_w); lua_pushinteger(L, win_h); return 2; }
static int g_getWidth(lua_State *L) { lua_pushinteger(L, win_w); return 1; }
static int g_getHeight(lua_State *L) { lua_pushinteger(L, win_h); return 1; }
static int g_isCreated(lua_State *L) { lua_pushboolean(L, gl_ready); return 1; }
static int g_isActive(lua_State *L) { lua_pushboolean(L, gl_ready); return 1; }
static int g_isGammaCorrect(lua_State *L) { lua_pushboolean(L, 0); return 1; }
static int g_isWireframe(lua_State *L) { lua_pushboolean(L, 0); return 1; }
static int g_getStats(lua_State *L)
{
  lua_newtable(L);
  lua_pushinteger(L, st_drawcalls); lua_setfield(L, -2, "drawcalls");
  lua_pushinteger(L, st_canvasswitches); lua_setfield(L, -2, "canvasswitches");
  lua_pushinteger(L, st_shaderswitches); lua_setfield(L, -2, "shaderswitches");
  lua_pushnumber(L, (lua_Number)st_texmem); lua_setfield(L, -2, "texturememory");
  lua_pushinteger(L, st_images); lua_setfield(L, -2, "images");
  lua_pushinteger(L, st_canvases); lua_setfield(L, -2, "canvases");
  lua_pushinteger(L, st_fonts); lua_setfield(L, -2, "fonts");
  return 1;
}
static int g_getSystemLimits(lua_State *L)
{
  GLint ts = 2048;
  if (gl_ready) glGetIntegerv(GL_MAX_TEXTURE_SIZE, &ts);
  lua_newtable(L);
  lua_pushnumber(L, 64); lua_setfield(L, -2, "pointsize");
  lua_pushnumber(L, ts); lua_setfield(L, -2, "texturesize");
  lua_pushnumber(L, 1); lua_setfield(L, -2, "multicanvas");
  lua_pushnumber(L, 0); lua_setfield(L, -2, "canvasmsaa");
  lua_pushnumber(L, 1); lua_setfield(L, -2, "anisotropy");
  return 1;
}
static int g_getSupported(lua_State *L)
{
  lua_newtable(L);
  lua_pushboolean(L, 0); lua_setfield(L, -2, "multicanvasformats");
  lua_pushboolean(L, 0); lua_setfield(L, -2, "clampzero");
  lua_pushboolean(L, 1); lua_setfield(L, -2, "lighten");
  lua_pushboolean(L, 1); lua_setfield(L, -2, "fullnpot");
  lua_pushboolean(L, 0); lua_setfield(L, -2, "pixelshaderhighp");
  lua_pushboolean(L, 0); lua_setfield(L, -2, "shaderderivatives");
  lua_pushboolean(L, 0); lua_setfield(L, -2, "glsl3");
  lua_pushboolean(L, 0); lua_setfield(L, -2, "instancing");
  return 1;
}
static int g_getRendererInfo(lua_State *L)
{
  lua_pushstring(L, "OpenGL");
  lua_pushstring(L, gl_ready ? (const char *)glGetString(GL_VERSION) : "");
  lua_pushstring(L, gl_ready ? (const char *)glGetString(GL_VENDOR) : "");
  lua_pushstring(L, gl_ready ? (const char *)glGetString(GL_RENDERER) : "");
  return 4;
}
static int g_getCompressedImageFormats(lua_State *L)
{
  static const char *f[] = { "DXT1", "DXT3", "DXT5", "BC4", "BC5", "ETC1", "ASTC4x4", "PVR1rgb4", NULL };
  int i;
  lua_newtable(L);
  for (i = 0; f[i]; i++) { lua_pushboolean(L, 0); lua_setfield(L, -2, f[i]); }
  return 1;
}
static int g_getCanvasFormats(lua_State *L)
{
  lua_newtable(L);
  lua_pushboolean(L, 1); lua_setfield(L, -2, "normal");
  lua_pushboolean(L, 1); lua_setfield(L, -2, "rgba8");
  return 1;
}
static int g_reset(lua_State *L)
{
  (void)L;
  kv_gfx_flush();
  reset_state();
  apply_all();
  return 0;
}

/* Screenshot of the current screen into an RGBA buffer (top row first); used by our test harness. */
uint8_t *kv_gfx_read_screen(int *w, int *h)
{
  uint8_t *px, *row;
  int y;
  kv_gfx_flush();
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  px = (uint8_t *)malloc((size_t)win_w * win_h * 4);
  row = (uint8_t *)malloc((size_t)win_w * 4);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, win_w, win_h, GL_RGBA, GL_UNSIGNED_BYTE, px);
  for (y = 0; y < win_h / 2; y++) {
    memcpy(row, px + (size_t)y * win_w * 4, (size_t)win_w * 4);
    memcpy(px + (size_t)y * win_w * 4, px + (size_t)(win_h - 1 - y) * win_w * 4, (size_t)win_w * 4);
    memcpy(px + (size_t)(win_h - 1 - y) * win_w * 4, row, (size_t)win_w * 4);
  }
  free(row);
  apply_target();
  *w = win_w; *h = win_h;
  return px;
}

int kv_open_graphics(lua_State *L)
{
  static const luaL_Reg fns[] = {
    { "draw", g_draw }, { "rectangle", g_rectangle }, { "circle", g_circle }, { "ellipse", g_ellipse }, { "arc", g_arc },
    { "line", g_line }, { "polygon", g_polygon }, { "points", g_points }, { "clear", g_clear }, { "present", g_present },
    { "setColor", g_setColor }, { "getColor", g_getColor }, { "setBackgroundColor", g_setBackgroundColor },
    { "getBackgroundColor", g_getBackgroundColor }, { "setColorMask", g_setColorMask }, { "getColorMask", g_getColorMask },
    { "setBlendMode", g_setBlendMode }, { "getBlendMode", g_getBlendMode }, { "setScissor", g_setScissor },
    { "intersectScissor", g_intersectScissor }, { "getScissor", g_getScissor }, { "setLineWidth", g_setLineWidth },
    { "getLineWidth", g_getLineWidth }, { "setLineStyle", g_noop }, { "setLineJoin", g_noop },
    { "setPointSize", g_setPointSize }, { "getPointSize", g_getPointSize },
    { "setDefaultFilter", g_setDefaultFilter }, { "getDefaultFilter", g_getDefaultFilter },
    { "stencil", g_stencil }, { "setStencilTest", g_setStencilTest }, { "getStencilTest", g_getStencilTest },
    { "push", g_push }, { "pop", g_pop }, { "origin", g_origin }, { "translate", g_translate }, { "rotate", g_rotate },
    { "scale", g_scale }, { "shear", g_shear }, { "setCanvas", g_setCanvas }, { "getCanvas", g_getCanvas },
    { "newShader", g_newShader }, { "setShader", g_setShader }, { "getShader", g_getShader },
    { "newImage", g_newImage }, { "newCanvas", g_newCanvas }, { "newQuad", g_newQuad },
    { "getDimensions", g_getDimensions }, { "getWidth", g_getWidth }, { "getHeight", g_getHeight },
    { "isCreated", g_isCreated }, { "isActive", g_isActive }, { "isGammaCorrect", g_isGammaCorrect },
    { "isWireframe", g_isWireframe }, { "setWireframe", g_noop }, { "getStats", g_getStats },
    { "getSystemLimits", g_getSystemLimits }, { "getSupported", g_getSupported }, { "getRendererInfo", g_getRendererInfo },
    { "getCompressedImageFormats", g_getCompressedImageFormats }, { "getCanvasFormats", g_getCanvasFormats },
    { "reset", g_reset }, { "discard", g_noop },
    { NULL, NULL }
  };
  static const luaL_Reg img_m[] = {
    { "getWidth", t_getWidth }, { "getHeight", t_getHeight }, { "getDimensions", t_getDimensions },
    { "setFilter", t_setFilter }, { "getFilter", t_getFilter }, { "setWrap", t_setWrap }, { "getWrap", t_getWrap },
    { "setMipmapFilter", t_setMipmapFilter }, { "getMipmapFilter", t_getMipmapFilter },
    { "getData", img_getData }, { "refresh", img_refresh }, { "isCompressed", img_isCompressed }, { "getFlags", img_getFlags },
    { NULL, NULL }
  };
  static const luaL_Reg cv_m[] = {
    { "getWidth", t_getWidth }, { "getHeight", t_getHeight }, { "getDimensions", t_getDimensions },
    { "setFilter", t_setFilter }, { "getFilter", t_getFilter }, { "setWrap", t_setWrap }, { "getWrap", t_getWrap },
    { "newImageData", cv_newImageData }, { "renderTo", cv_renderTo }, { "getFormat", cv_getFormat },
    { "getMSAA", cv_getMSAA }, { NULL, NULL }
  };
  static const luaL_Reg q_m[] = {
    { "getViewport", q_getViewport }, { "setViewport", q_setViewport },
    { "getTextureDimensions", q_getTextureDimensions }, { NULL, NULL }
  };
  static const luaL_Reg sh_m[] = {
    { "send", sh_send }, { "sendColor", sh_send }, { "getWarnings", sh_getWarnings }, { "hasUniform", sh_hasUniform },
    { "getExternVariable", sh_getExternVariable }, { NULL, NULL }
  };
  kv_register_type(L, KV_T_IMAGE, img_m);
  kv_register_type(L, KV_T_CANVAS, cv_m);
  register_quad(L, q_m);
  kv_register_type(L, KV_T_SHADER, sh_m);
  kv_new_module(L, "graphics", fns);
  lua_getfield(L, -1, "graphics");
  kv_open_font(L);
  kv_open_batch(L);
  lua_pop(L, 1);
  return 0;
}
