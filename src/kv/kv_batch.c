/* SpriteBatch and ParticleSystem (LÖVE 0.10.2 semantics; the particle update follows ParticleSystem.cpp's algorithm). */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "kv.h"
#include "kv_gfx.h"
#include "kv_plat.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static void put_vert(KvVert *v, const KvMat *m, float x, float y, float u, float vv, const uint8_t c[4])
{
  v->x = m->a * x + m->c * y + m->e;
  v->y = m->b * x + m->d * y + m->f;
  v->u = u; v->v = vv;
  v->r = c[0]; v->g = c[1]; v->b = c[2]; v->a = c[3];
}

static void quad_uv(KvTex *t, KvQuad *q, float *w, float *h, float uv[4])
{
  if (q) {
    *w = (float)q->w; *h = (float)q->h;
    uv[0] = (float)(q->x / q->sw); uv[1] = (float)(q->y / q->sh);
    uv[2] = (float)((q->x + q->w) / q->sw); uv[3] = (float)((q->y + q->h) / q->sh);
  } else {
    *w = (float)t->w; *h = (float)t->h;
    uv[0] = 0; uv[1] = 0; uv[2] = 1; uv[3] = 1;
  }
}

/* ------------------------------------------------------------------ SpriteBatch */
typedef struct { float x[4], y[4], u[4], v[4]; uint8_t c[4]; } Sprite;
typedef struct {
  KvObj o;
  KvTex *tex;
  Sprite *s;
  int n, cap, size;
  uint8_t color[4];
  int range_start, range_count;
} Batch;

static void batch_destroy(KvObj *o)
{
  Batch *b = (Batch *)o;
  kv_obj_release(&b->tex->o);
  free(b->s);
  free(b);
}

static int gb_newSpriteBatch(lua_State *L)
{
  KvTex *t = kv_check_texture(L, 1);
  Batch *b = (Batch *)calloc(1, sizeof *b);
  kv_obj_init(&b->o, KV_T_SPRITEBATCH, batch_destroy);
  kv_obj_retain(&t->o);
  b->tex = t;
  b->size = (int)luaL_optnumber(L, 2, 1000);
  if (b->size < 1) b->size = 1;
  b->cap = b->size;
  b->s = (Sprite *)malloc((size_t)b->cap * sizeof *b->s);
  memset(b->color, 255, 4);
  b->range_count = -1;
  kv_push_obj(L, &b->o);
  return 1;
}

static void sprite_set(lua_State *L, Batch *b, Sprite *s, int argi)
{
  KvQuad *q = NULL, qv;
  KvMat m;
  float w, h, uv[4];
  int i;
  if (kv_to_quad(L, argi, &qv)) { q = &qv; argi++; }
  {
    double sx = luaL_optnumber(L, argi + 3, 1);
    kv_mat_set_transform(&m, luaL_optnumber(L, argi, 0), luaL_optnumber(L, argi + 1, 0), luaL_optnumber(L, argi + 2, 0),
                         sx, luaL_optnumber(L, argi + 4, sx), luaL_optnumber(L, argi + 5, 0), luaL_optnumber(L, argi + 6, 0),
                         luaL_optnumber(L, argi + 7, 0), luaL_optnumber(L, argi + 8, 0));
  }
  quad_uv(b->tex, q, &w, &h, uv);
  {
    float lx[4] = { 0, w, 0, w }, ly[4] = { 0, 0, h, h };
    float lu[4] = { uv[0], uv[2], uv[0], uv[2] }, lv[4] = { uv[1], uv[1], uv[3], uv[3] };
    for (i = 0; i < 4; i++) {
      s->x[i] = m.a * lx[i] + m.c * ly[i] + m.e;
      s->y[i] = m.b * lx[i] + m.d * ly[i] + m.f;
      s->u[i] = lu[i]; s->v[i] = lv[i];
    }
  }
  memcpy(s->c, b->color, 4);
}

#define BATCH(L) ((Batch *)kv_check_obj(L, 1, KV_T_SPRITEBATCH))
static int sb_add(lua_State *L)
{
  Batch *b = BATCH(L);
  if (b->n >= b->size) { lua_pushinteger(L, 0); return 1; }   /* LÖVE 0.10: full batch returns 0 */
  sprite_set(L, b, &b->s[b->n], 2);
  b->n++;
  lua_pushinteger(L, b->n);
  return 1;
}
static int sb_set(lua_State *L)
{
  Batch *b = BATCH(L);
  int id = (int)luaL_checknumber(L, 2);
  if (id < 1 || id > b->n) return luaL_error(L, "Invalid sprite index: %d", id);
  sprite_set(L, b, &b->s[id - 1], 3);
  return 0;
}
static int sb_clear(lua_State *L) { BATCH(L)->n = 0; return 0; }
static int sb_flush(lua_State *L) { (void)BATCH(L); return 0; }
static int sb_setColor(lua_State *L)
{
  Batch *b = BATCH(L);
  int i;
  if (lua_gettop(L) <= 1) { memset(b->color, 255, 4); return 0; }
  if (lua_istable(L, 2)) {
    for (i = 0; i < 4; i++) { lua_rawgeti(L, 2, i + 1); b->color[i] = (uint8_t)KV_CLAMP(luaL_optnumber(L, -1, 255), 0, 255); lua_pop(L, 1); }
  } else {
    for (i = 0; i < 4; i++) b->color[i] = (uint8_t)KV_CLAMP(i == 3 ? luaL_optnumber(L, 5, 255) : luaL_checknumber(L, 2 + i), 0, 255);
  }
  return 0;
}
static int sb_getColor(lua_State *L) { Batch *b = BATCH(L); int i; for (i = 0; i < 4; i++) lua_pushinteger(L, b->color[i]); return 4; }
static int sb_getCount(lua_State *L) { lua_pushinteger(L, BATCH(L)->n); return 1; }
static int sb_getBufferSize(lua_State *L) { lua_pushinteger(L, BATCH(L)->size); return 1; }
static int sb_setBufferSize(lua_State *L)
{
  Batch *b = BATCH(L);
  int sz = (int)luaL_checknumber(L, 2);
  if (sz < 1) return luaL_error(L, "Invalid SpriteBatch size.");
  if (sz > b->cap) { b->s = (Sprite *)realloc(b->s, (size_t)sz * sizeof *b->s); b->cap = sz; }
  b->size = sz;
  if (b->n > sz) b->n = sz;
  return 0;
}
static int sb_getTexture(lua_State *L) { Batch *b = BATCH(L); kv_obj_retain(&b->tex->o); kv_push_obj(L, &b->tex->o); return 1; }
static int sb_setTexture(lua_State *L)
{
  Batch *b = BATCH(L);
  KvTex *t = kv_check_texture(L, 2);
  kv_obj_retain(&t->o);
  kv_obj_release(&b->tex->o);
  b->tex = t;
  return 0;
}
static int sb_setDrawRange(lua_State *L)
{
  Batch *b = BATCH(L);
  if (lua_gettop(L) <= 1) { b->range_count = -1; return 0; }
  b->range_start = (int)luaL_checknumber(L, 2) - 1;
  b->range_count = (int)luaL_checknumber(L, 3);
  return 0;
}

static void batch_draw(Batch *b, const KvMat *m)
{
  static KvVert v[6 * 256];
  uint8_t gc[4], c[4];
  int i, k = 0, first = 0, last = b->n;
  kv_gfx_color(gc);
  if (b->range_count >= 0) {
    first = KV_CLAMP(b->range_start, 0, b->n);
    last = KV_CLAMP(first + b->range_count, 0, b->n);
  }
  for (i = first; i < last; i++) {
    Sprite *s = &b->s[i];
    static const int idx[6] = { 0, 1, 2, 2, 1, 3 };
    int j, ch;
    for (ch = 0; ch < 4; ch++) c[ch] = (uint8_t)((s->c[ch] * gc[ch] + 127) / 255);
    for (j = 0; j < 6; j++) put_vert(&v[k + j], m, s->x[idx[j]], s->y[idx[j]], s->u[idx[j]], s->v[idx[j]], c);
    k += 6;
    if (k == 6 * 256) { kv_gfx_tris(b->tex->tex, v, k); k = 0; }
  }
  if (k) kv_gfx_tris(b->tex->tex, v, k);
}

/* ------------------------------------------------------------------ ParticleSystem */
#define PS_MAXSIZES 8
#define PS_MAXCOLORS 8

typedef struct {
  float life, lifetime;
  float px, py, ox, oy, vx, vy, lax, lay;
  float radial, tangential, damping;
  float size, size_offset, size_interval;
  float rotation, angle, spin_start, spin_end;
  float color[4];
  int quad;
} Particle;

typedef struct {
  KvObj o;
  KvTex *tex;
  KvQuad *quads;   /* copies (quads are Lua tables) */
  int nquads;
  Particle *p;
  int n, max;
  int active, paused;
  float rate, counter;
  float x, y, prev_x, prev_y;
  int area; float area_dx, area_dy;     /* 0 none 1 uniform 2 normal 3 ellipse */
  float lifetime, life;                 /* emitter */
  float plife_min, plife_max;
  float direction, spread;
  int relative;
  float speed_min, speed_max;
  float lax_min, lay_min, lax_max, lay_max;
  float rad_min, rad_max, tan_min, tan_max, damp_min, damp_max;
  float sizes[PS_MAXSIZES]; int nsizes;
  float size_var;
  float rot_min, rot_max, spin_start, spin_end, spin_var;
  float off_x, off_y;
  float colors[PS_MAXCOLORS][4]; int ncolors;
  int insert;                           /* 0 top 1 bottom 2 random */
  uint32_t rng;
} PSys;

static float rnd(PSys *s)   /* [0,1) */
{
  s->rng ^= s->rng << 13; s->rng ^= s->rng >> 17; s->rng ^= s->rng << 5;
  return (float)(s->rng & 0xFFFFFF) / 16777216.0f;
}
static float rnd_range(PSys *s, float a, float b) { return a + (b - a) * rnd(s); }
static float rnd_normal(PSys *s, float sd)
{
  float u1 = rnd(s) + 1e-7f, u2 = rnd(s);
  return sd * sqrtf(-2.0f * logf(u1)) * cosf(2.0f * (float)M_PI * u2);
}

static void psys_destroy(KvObj *o)
{
  PSys *s = (PSys *)o;
  int i;
  kv_obj_release(&s->tex->o);
  (void)i;
  free(s->quads);
  free(s->p);
  free(s);
}

static PSys *psys_new(KvTex *t, int max)
{
  static uint32_t seed = 0x9E3779B9u;
  PSys *s = (PSys *)calloc(1, sizeof *s);
  kv_obj_init(&s->o, KV_T_PARTICLES, psys_destroy);
  kv_obj_retain(&t->o);
  s->tex = t;
  s->max = max < 1 ? 1 : max;
  s->p = (Particle *)calloc((size_t)s->max, sizeof *s->p);
  s->active = 1;
  s->lifetime = s->life = -1;
  s->spread = 0;
  s->sizes[0] = 1; s->nsizes = 1;
  s->colors[0][0] = s->colors[0][1] = s->colors[0][2] = s->colors[0][3] = 255; s->ncolors = 1;
  s->off_x = t->w * 0.5f; s->off_y = t->h * 0.5f;
  seed = seed * 1664525u + 1013904223u;
  s->rng = seed | 1;
  return s;
}

static float variation(PSys *s, float inner, float outer, float var)
{
  float low = inner - (outer / 2.0f) * var, high = inner + (outer / 2.0f) * var, r = rnd(s);
  return low * (1 - r) + high * r;
}

static void init_particle(PSys *s, Particle *p, float t)
{
  float px = s->prev_x + (s->x - s->prev_x) * t, py = s->prev_y + (s->y - s->prev_y) * t;
  float speed, dir;
  p->life = s->plife_min == s->plife_max ? s->plife_min : rnd_range(s, s->plife_min, s->plife_max);
  p->lifetime = p->life;
  p->px = px; p->py = py;
  switch (s->area) {
  case 1: p->px += rnd_range(s, -s->area_dx, s->area_dx); p->py += rnd_range(s, -s->area_dy, s->area_dy); break;
  case 2: p->px += rnd_normal(s, s->area_dx); p->py += rnd_normal(s, s->area_dy); break;
  case 3: {
    float a = rnd_range(s, 0, 2 * (float)M_PI), r = sqrtf(rnd(s));
    p->px += cosf(a) * s->area_dx * r; p->py += sinf(a) * s->area_dy * r;
    break;
  }
  default: break;
  }
  p->ox = px; p->oy = py;
  speed = rnd_range(s, s->speed_min, s->speed_max);
  dir = rnd_range(s, s->direction - s->spread / 2, s->direction + s->spread / 2);
  p->vx = cosf(dir) * speed; p->vy = sinf(dir) * speed;
  p->lax = rnd_range(s, s->lax_min, s->lax_max);
  p->lay = rnd_range(s, s->lay_min, s->lay_max);
  p->radial = rnd_range(s, s->rad_min, s->rad_max);
  p->tangential = rnd_range(s, s->tan_min, s->tan_max);
  p->damping = rnd_range(s, s->damp_min, s->damp_max);
  p->size_offset = rnd(s) * s->size_var;
  p->size_interval = (1.0f - rnd(s) * s->size_var) - p->size_offset;
  p->size = s->sizes[(int)((p->size_offset - .5f) * (s->nsizes - 1)) < 0 ? 0 : (int)((p->size_offset - .5f) * (s->nsizes - 1))];
  p->spin_start = variation(s, s->spin_start, s->spin_end, s->spin_var);
  p->spin_end = variation(s, s->spin_end, s->spin_start, s->spin_var);
  p->rotation = rnd_range(s, s->rot_min, s->rot_max);
  p->angle = p->rotation;
  if (s->relative) p->angle += atan2f(p->vy, p->vx);
  memcpy(p->color, s->colors[0], sizeof p->color);
  p->quad = 0;
}

static void add_particle(PSys *s, float t)
{
  Particle np;
  int pos;
  if (s->n >= s->max) return;
  init_particle(s, &np, t);
  switch (s->insert) {
  case 1: pos = 0; break;                                    /* bottom: drawn first */
  case 2: pos = (int)(rnd(s) * (s->n + 1)); if (pos > s->n) pos = s->n; break;
  default: pos = s->n; break;                                /* top: drawn last */
  }
  memmove(&s->p[pos + 1], &s->p[pos], (size_t)(s->n - pos) * sizeof np);
  s->p[pos] = np;
  s->n++;
}

static void psys_update(PSys *s, float dt)
{
  int i = 0;
  if (dt == 0) return;
  while (i < s->n) {
    Particle *p = &s->p[i];
    p->life -= dt;
    if (p->life <= 0) {
      memmove(&s->p[i], &s->p[i + 1], (size_t)(s->n - i - 1) * sizeof *p);
      s->n--;
      continue;
    } else {
      float rx = p->px - p->ox, ry = p->py - p->oy, len = sqrtf(rx * rx + ry * ry), tx, ty, t, sz;
      int a, b, k;
      if (len > 0) { rx /= len; ry /= len; }
      tx = -ry; ty = rx;
      rx *= p->radial; ry *= p->radial; tx *= p->tangential; ty *= p->tangential;
      p->vx += (rx + tx + p->lax) * dt;
      p->vy += (ry + ty + p->lay) * dt;
      p->vx *= 1.0f / (1.0f + p->damping * dt);
      p->vy *= 1.0f / (1.0f + p->damping * dt);
      p->px += p->vx * dt;
      p->py += p->vy * dt;
      t = 1.0f - p->life / p->lifetime;
      p->rotation += (p->spin_start * (1.0f - t) + p->spin_end * t) * dt;
      p->angle = p->rotation;
      if (s->relative) p->angle += atan2f(p->vy, p->vx);
      sz = (p->size_offset + t * p->size_interval) * (float)(s->nsizes - 1);
      if (sz < 0) sz = 0;
      a = (int)sz; if (a > s->nsizes - 1) a = s->nsizes - 1;
      b = a == s->nsizes - 1 ? a : a + 1;
      sz -= (float)a;
      p->size = s->sizes[a] * (1.0f - sz) + s->sizes[b] * sz;
      sz = t * (float)(s->ncolors - 1);
      a = (int)sz; if (a > s->ncolors - 1) a = s->ncolors - 1;
      b = a == s->ncolors - 1 ? a : a + 1;
      sz -= (float)a;
      for (k = 0; k < 4; k++) p->color[k] = s->colors[a][k] * (1.0f - sz) + s->colors[b][k] * sz;
      if (s->nquads > 0) {
        float qs = t * (float)s->nquads;
        int qi = qs > 0 ? (int)qs : 0;
        p->quad = qi < s->nquads ? qi : s->nquads - 1;
      }
    }
    i++;
  }
  if (s->active) {
    float rate = 1.0f / s->rate, total;
    s->counter += dt;
    total = s->counter - rate;
    while (s->counter > rate) {
      add_particle(s, 1.0f - (s->counter - rate) / total);
      s->counter -= rate;
    }
    if (s->lifetime != -1 && (s->life -= dt) < 0) {
      s->active = 0;
      s->life = s->lifetime;
      s->counter = 0;
    }
  }
  s->prev_x = s->x; s->prev_y = s->y;
}

static void psys_draw(PSys *s, const KvMat *m)
{
  static KvVert v[6 * 256];
  uint8_t gc[4], c[4];
  int i, k = 0;
  kv_gfx_color(gc);
  for (i = 0; i < s->n; i++) {
    Particle *p = &s->p[i];
    KvQuad *q = s->nquads ? &s->quads[p->quad] : NULL;
    KvMat local, full;
    float w, h, uv[4];
    static const int idx[6] = { 0, 1, 2, 2, 1, 3 };
    float lx[4], ly[4], lu[4], lv[4];
    int j, ch;
    quad_uv(s->tex, q, &w, &h, uv);
    kv_mat_set_transform(&local, p->px, p->py, p->angle, p->size, p->size, s->off_x, s->off_y, 0, 0);
    kv_mat_mul(&full, m, &local);
    lx[0] = 0; ly[0] = 0; lx[1] = w; ly[1] = 0; lx[2] = 0; ly[2] = h; lx[3] = w; ly[3] = h;
    lu[0] = uv[0]; lv[0] = uv[1]; lu[1] = uv[2]; lv[1] = uv[1]; lu[2] = uv[0]; lv[2] = uv[3]; lu[3] = uv[2]; lv[3] = uv[3];
    for (ch = 0; ch < 4; ch++) c[ch] = (uint8_t)KV_CLAMP(p->color[ch] * gc[ch] / 255.0f + 0.5f, 0, 255);
    for (j = 0; j < 6; j++) put_vert(&v[k + j], &full, lx[idx[j]], ly[idx[j]], lu[idx[j]], lv[idx[j]], c);
    k += 6;
    if (k == 6 * 256) { kv_gfx_tris(s->tex->tex, v, k); k = 0; }
  }
  if (k) kv_gfx_tris(s->tex->tex, v, k);
}

int kv_batch_draw(lua_State *L, KvObj *o, const KvMat *m)
{
  (void)L;
  if (o->type == KV_T_SPRITEBATCH) batch_draw((Batch *)o, m);
  else {
    double t0 = kv_time();
    psys_draw((PSys *)o, m);
    kv_prof[KV_PROF_PARTICLES] += kv_time() - t0;
    kv_prof[KV_PROF_NPART] += ((PSys *)o)->n;
  }
  return 0;
}

static int gp_newParticleSystem(lua_State *L)
{
  KvTex *t = kv_check_texture(L, 1);
  PSys *s = psys_new(t, (int)luaL_optnumber(L, 2, 1000));
  kv_push_obj(L, &s->o);
  return 1;
}

#define PS(L) ((PSys *)kv_check_obj(L, 1, KV_T_PARTICLES))
#define NUM(i) ((float)luaL_checknumber(L, i))
#define OPT(i, d) ((float)luaL_optnumber(L, i, d))
static int ps_update(lua_State *L)
{
  double t0 = kv_time();
  psys_update(PS(L), NUM(2));
  kv_prof[KV_PROF_PARTICLES] += kv_time() - t0;
  return 0;
}
static int ps_start(lua_State *L) { PSys *s = PS(L); s->active = 1; s->paused = 0; return 0; }
static int ps_stop(lua_State *L) { PSys *s = PS(L); s->active = 0; s->paused = 0; s->life = s->lifetime; s->counter = 0; return 0; }
static int ps_pause(lua_State *L) { PSys *s = PS(L); if (s->active) { s->active = 0; s->paused = 1; } return 0; }
static int ps_reset(lua_State *L) { PSys *s = PS(L); s->n = 0; s->life = s->lifetime; s->counter = 0; return 0; }
static int ps_emit(lua_State *L)
{
  PSys *s = PS(L);
  int n = (int)luaL_checknumber(L, 2);
  if (!s->active) return 0;
  if (n > s->max - s->n) n = s->max - s->n;
  while (n-- > 0) add_particle(s, 1.0f);
  return 0;
}
static int ps_isActive(lua_State *L) { lua_pushboolean(L, PS(L)->active); return 1; }
static int ps_isPaused(lua_State *L) { lua_pushboolean(L, PS(L)->paused); return 1; }
static int ps_isStopped(lua_State *L) { PSys *s = PS(L); lua_pushboolean(L, !s->active && !s->paused); return 1; }
static int ps_getCount(lua_State *L) { lua_pushinteger(L, PS(L)->n); return 1; }
static int ps_getBufferSize(lua_State *L) { lua_pushinteger(L, PS(L)->max); return 1; }
static int ps_setBufferSize(lua_State *L)
{
  PSys *s = PS(L);
  int n = (int)luaL_checknumber(L, 2);
  if (n < 1) return luaL_error(L, "Invalid buffer size");
  s->p = (Particle *)realloc(s->p, (size_t)n * sizeof *s->p);
  s->max = n;
  if (s->n > n) s->n = n;
  return 0;
}
static int ps_setEmissionRate(lua_State *L) { PS(L)->rate = NUM(2); return 0; }
static int ps_getEmissionRate(lua_State *L) { lua_pushnumber(L, PS(L)->rate); return 1; }
static int ps_setEmitterLifetime(lua_State *L) { PSys *s = PS(L); s->lifetime = s->life = NUM(2); return 0; }
static int ps_getEmitterLifetime(lua_State *L) { lua_pushnumber(L, PS(L)->lifetime); return 1; }
static int ps_setParticleLifetime(lua_State *L) { PSys *s = PS(L); s->plife_min = NUM(2); s->plife_max = OPT(3, s->plife_min); return 0; }
static int ps_getParticleLifetime(lua_State *L) { PSys *s = PS(L); lua_pushnumber(L, s->plife_min); lua_pushnumber(L, s->plife_max); return 2; }
static int ps_setPosition(lua_State *L) { PSys *s = PS(L); s->x = s->prev_x = NUM(2); s->y = s->prev_y = NUM(3); return 0; }
static int ps_getPosition(lua_State *L) { PSys *s = PS(L); lua_pushnumber(L, s->x); lua_pushnumber(L, s->y); return 2; }
static int ps_moveTo(lua_State *L) { PSys *s = PS(L); s->x = NUM(2); s->y = NUM(3); return 0; }
static int ps_setDirection(lua_State *L) { PS(L)->direction = NUM(2); return 0; }
static int ps_getDirection(lua_State *L) { lua_pushnumber(L, PS(L)->direction); return 1; }
static int ps_setSpread(lua_State *L) { PS(L)->spread = NUM(2); return 0; }
static int ps_getSpread(lua_State *L) { lua_pushnumber(L, PS(L)->spread); return 1; }
static int ps_setSpeed(lua_State *L) { PSys *s = PS(L); s->speed_min = NUM(2); s->speed_max = OPT(3, s->speed_min); return 0; }
static int ps_getSpeed(lua_State *L) { PSys *s = PS(L); lua_pushnumber(L, s->speed_min); lua_pushnumber(L, s->speed_max); return 2; }
static int ps_setLinearAcceleration(lua_State *L)
{
  PSys *s = PS(L);
  s->lax_min = NUM(2); s->lay_min = OPT(3, 0); s->lax_max = OPT(4, s->lax_min); s->lay_max = OPT(5, s->lay_min);
  return 0;
}
static int ps_setRadialAcceleration(lua_State *L) { PSys *s = PS(L); s->rad_min = NUM(2); s->rad_max = OPT(3, s->rad_min); return 0; }
static int ps_setTangentialAcceleration(lua_State *L) { PSys *s = PS(L); s->tan_min = NUM(2); s->tan_max = OPT(3, s->tan_min); return 0; }
static int ps_setLinearDamping(lua_State *L) { PSys *s = PS(L); s->damp_min = NUM(2); s->damp_max = OPT(3, s->damp_min); return 0; }
static int ps_setSizes(lua_State *L)
{
  PSys *s = PS(L);
  int i, n = lua_gettop(L) - 1;
  if (n < 1) return luaL_error(L, "At least one size must be specified");
  if (n > PS_MAXSIZES) n = PS_MAXSIZES;
  for (i = 0; i < n; i++) s->sizes[i] = NUM(2 + i);
  s->nsizes = n;
  return 0;
}
static int ps_getSizes(lua_State *L) { PSys *s = PS(L); int i; for (i = 0; i < s->nsizes; i++) lua_pushnumber(L, s->sizes[i]); return s->nsizes; }
static int ps_setSizeVariation(lua_State *L) { PS(L)->size_var = NUM(2); return 0; }
static int ps_setRotation(lua_State *L) { PSys *s = PS(L); s->rot_min = NUM(2); s->rot_max = OPT(3, s->rot_min); return 0; }
static int ps_setSpin(lua_State *L) { PSys *s = PS(L); s->spin_start = NUM(2); s->spin_end = OPT(3, s->spin_start); return 0; }
static int ps_setSpinVariation(lua_State *L) { PS(L)->spin_var = NUM(2); return 0; }
static int ps_setRelativeRotation(lua_State *L) { PS(L)->relative = lua_toboolean(L, 2); return 0; }
static int ps_setOffset(lua_State *L) { PSys *s = PS(L); s->off_x = NUM(2); s->off_y = NUM(3); return 0; }
static int ps_getOffset(lua_State *L) { PSys *s = PS(L); lua_pushnumber(L, s->off_x); lua_pushnumber(L, s->off_y); return 2; }
static int ps_setColors(lua_State *L)
{
  PSys *s = PS(L);
  int n = 0, i, k;
  if (lua_istable(L, 2)) {
    int top = lua_gettop(L);
    for (i = 2; i <= top && n < PS_MAXCOLORS; i++, n++)
      for (k = 0; k < 4; k++) {
        lua_rawgeti(L, i, k + 1);
        s->colors[n][k] = (float)luaL_optnumber(L, -1, 255);
        lua_pop(L, 1);
      }
  } else {
    int args = lua_gettop(L) - 1;
    if (args % 4 != 0) return luaL_error(L, "Expected red, green, blue, and alpha. Only got %d of 4 components.", args % 4);
    for (i = 0; i + 3 < args + 0 + 1 && n < PS_MAXCOLORS; i += 4, n++)
      for (k = 0; k < 4; k++) s->colors[n][k] = NUM(2 + i + k);
  }
  if (n == 0) { n = 1; s->colors[0][0] = s->colors[0][1] = s->colors[0][2] = s->colors[0][3] = 255; }
  s->ncolors = n;
  return 0;
}
static int ps_setQuads(lua_State *L)
{
  PSys *s = PS(L);
  int i, n, top = lua_gettop(L), tbl = lua_istable(L, 2);
  tbl = tbl && !kv_is_quad(L, 2);   /* a table argument is a list of quads, a quad itself is one */
  n = tbl ? (int)lua_objlen(L, 2) : top - 1;
  s->quads = (KvQuad *)realloc(s->quads, (size_t)(n ? n : 1) * sizeof *s->quads);
  for (i = 0; i < n; i++) {
    if (tbl) { lua_rawgeti(L, 2, i + 1); kv_check_quad(L, lua_gettop(L), &s->quads[i]); lua_pop(L, 1); }
    else kv_check_quad(L, 2 + i, &s->quads[i]);
  }
  s->nquads = n;
  return 0;
}
static int ps_setAreaSpread(lua_State *L)
{
  PSys *s = PS(L);
  const char *d = luaL_optstring(L, 2, "none");
  s->area = strcmp(d, "uniform") == 0 ? 1 : strcmp(d, "normal") == 0 ? 2 : strcmp(d, "ellipse") == 0 ? 3 : 0;
  s->area_dx = OPT(3, 0); s->area_dy = OPT(4, 0);
  return 0;
}
static int ps_setInsertMode(lua_State *L)
{
  const char *m = luaL_checkstring(L, 2);
  PS(L)->insert = strcmp(m, "bottom") == 0 ? 1 : strcmp(m, "random") == 0 ? 2 : 0;
  return 0;
}
static int ps_setTexture(lua_State *L)
{
  PSys *s = PS(L);
  KvTex *t = kv_check_texture(L, 2);
  kv_obj_retain(&t->o);
  kv_obj_release(&s->tex->o);
  s->tex = t;
  return 0;
}
static int ps_getTexture(lua_State *L) { PSys *s = PS(L); kv_obj_retain(&s->tex->o); kv_push_obj(L, &s->tex->o); return 1; }
static int ps_clone(lua_State *L)
{
  PSys *s = PS(L), *c = psys_new(s->tex, s->max);
  int i;
  Particle *keep = c->p;
  KvObj hdr = c->o;
  uint32_t rng = c->rng;
  *c = *s;
  c->o = hdr;
  c->rng = rng;
  c->p = keep;
  c->n = 0;
  c->active = 1;
  c->life = c->lifetime;
  c->counter = 0;
  /* psys_new already holds a reference to the same texture */
  c->quads = (KvQuad *)malloc((size_t)(s->nquads ? s->nquads : 1) * sizeof *c->quads);
  for (i = 0; i < s->nquads; i++) c->quads[i] = s->quads[i];
  kv_push_obj(L, &c->o);
  return 1;
}

void kv_open_batch(lua_State *L)
{
  static const luaL_Reg fns[] = {
    { "newSpriteBatch", gb_newSpriteBatch }, { "newParticleSystem", gp_newParticleSystem }, { NULL, NULL }
  };
  static const luaL_Reg sb[] = {
    { "add", sb_add }, { "set", sb_set }, { "clear", sb_clear }, { "flush", sb_flush }, { "setColor", sb_setColor },
    { "getColor", sb_getColor }, { "getCount", sb_getCount }, { "getBufferSize", sb_getBufferSize },
    { "setBufferSize", sb_setBufferSize }, { "getTexture", sb_getTexture }, { "setTexture", sb_setTexture },
    { "getImage", sb_getTexture }, { "setImage", sb_setTexture }, { "setDrawRange", sb_setDrawRange }, { NULL, NULL }
  };
  static const luaL_Reg ps[] = {
    { "update", ps_update }, { "start", ps_start }, { "stop", ps_stop }, { "pause", ps_pause }, { "reset", ps_reset },
    { "emit", ps_emit }, { "isActive", ps_isActive }, { "isPaused", ps_isPaused }, { "isStopped", ps_isStopped },
    { "getCount", ps_getCount }, { "getBufferSize", ps_getBufferSize }, { "setBufferSize", ps_setBufferSize },
    { "setEmissionRate", ps_setEmissionRate }, { "getEmissionRate", ps_getEmissionRate },
    { "setEmitterLifetime", ps_setEmitterLifetime }, { "getEmitterLifetime", ps_getEmitterLifetime },
    { "setParticleLifetime", ps_setParticleLifetime }, { "getParticleLifetime", ps_getParticleLifetime },
    { "setPosition", ps_setPosition }, { "getPosition", ps_getPosition }, { "moveTo", ps_moveTo },
    { "setDirection", ps_setDirection }, { "getDirection", ps_getDirection }, { "setSpread", ps_setSpread },
    { "getSpread", ps_getSpread }, { "setSpeed", ps_setSpeed }, { "getSpeed", ps_getSpeed },
    { "setLinearAcceleration", ps_setLinearAcceleration }, { "setRadialAcceleration", ps_setRadialAcceleration },
    { "setTangentialAcceleration", ps_setTangentialAcceleration }, { "setLinearDamping", ps_setLinearDamping },
    { "setSizes", ps_setSizes }, { "getSizes", ps_getSizes }, { "setSizeVariation", ps_setSizeVariation },
    { "setRotation", ps_setRotation }, { "setSpin", ps_setSpin }, { "setSpinVariation", ps_setSpinVariation },
    { "setRelativeRotation", ps_setRelativeRotation }, { "setOffset", ps_setOffset }, { "getOffset", ps_getOffset },
    { "setColors", ps_setColors }, { "setQuads", ps_setQuads }, { "setAreaSpread", ps_setAreaSpread },
    { "setInsertMode", ps_setInsertMode }, { "setTexture", ps_setTexture }, { "getTexture", ps_getTexture },
    { "setImage", ps_setTexture }, { "getImage", ps_getTexture }, { "clone", ps_clone }, { NULL, NULL }
  };
  kv_register_type(L, KV_T_SPRITEBATCH, sb);
  kv_register_type(L, KV_T_PARTICLES, ps);
  kv_set_funcs(L, fns);
}
