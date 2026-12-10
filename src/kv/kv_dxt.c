/* DXT5 (BC3) blocks and DDS files: encoder (used offline by tools/mkdxt.c for the Vita's data) and decoder (PC, and
   pixel access on the Vita). Our own code; plain C99, no dependencies.
   Why DXT5: the Vita's GPU samples it natively (sceGxm UBC3) at 1 byte per pixel, a quarter of RGBA8, and the file is the
   GPU's data as is, so loading needs no PNG decode (the PNG decodes ran out of RAM on the world map, 2026-12-09). */
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "kv_dxt.h"

static uint16_t to565(const float c[3])
{
  int r = (int)(c[0] * 31.0f / 255.0f + 0.5f), g = (int)(c[1] * 63.0f / 255.0f + 0.5f), b = (int)(c[2] * 31.0f / 255.0f + 0.5f);
  r = r < 0 ? 0 : r > 31 ? 31 : r; g = g < 0 ? 0 : g > 63 ? 63 : g; b = b < 0 ? 0 : b > 31 ? 31 : b;
  return (uint16_t)((r << 11) | (g << 5) | b);
}

static void from565(uint16_t v, int c[3])
{
  int r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
  c[0] = (r << 3) | (r >> 2); c[1] = (g << 2) | (g >> 4); c[2] = (b << 3) | (b >> 2);
}

static void palette(uint16_t c0, uint16_t c1, int pal[4][3])
{
  int k;
  from565(c0, pal[0]); from565(c1, pal[1]);
  for (k = 0; k < 3; k++) {
    pal[2][k] = (2 * pal[0][k] + pal[1][k]) / 3;
    pal[3][k] = (pal[0][k] + 2 * pal[1][k]) / 3;
  }
}

static int dist2(const uint8_t *p, const int c[3])
{
  int dr = p[0] - c[0], dg = p[1] - c[1], db = p[2] - c[2];
  return dr * dr * 2 + dg * dg * 4 + db * db;   /* rough luminance weights */
}

/* colour part of one block: principal axis of the visible texels, endpoints at the extremes, then one least-squares refit */
static void encode_color(const uint8_t px[16][4], uint8_t out[8])
{
  float mean[3] = {0, 0, 0}, cov[6] = {0}, axis[3] = {1, 1, 1}, lo = 1e9f, hi = -1e9f, e0[3], e1[3];
  int n = 0, i, k, it, pal[4][3], best[16];
  uint16_t c0, c1;
  uint32_t bits = 0;
  for (i = 0; i < 16; i++) if (px[i][3] > 0) { for (k = 0; k < 3; k++) mean[k] += px[i][k]; n++; }
  if (n == 0) { memset(out, 0, 8); return; }
  for (k = 0; k < 3; k++) mean[k] /= n;
  for (i = 0; i < 16; i++) {
    float d[3];
    if (px[i][3] == 0) continue;
    for (k = 0; k < 3; k++) d[k] = px[i][k] - mean[k];
    cov[0] += d[0] * d[0]; cov[1] += d[0] * d[1]; cov[2] += d[0] * d[2];
    cov[3] += d[1] * d[1]; cov[4] += d[1] * d[2]; cov[5] += d[2] * d[2];
  }
  for (it = 0; it < 8; it++) {   /* power iteration */
    float x = cov[0] * axis[0] + cov[1] * axis[1] + cov[2] * axis[2];
    float y = cov[1] * axis[0] + cov[3] * axis[1] + cov[4] * axis[2];
    float z = cov[2] * axis[0] + cov[4] * axis[1] + cov[5] * axis[2];
    float m = fmaxf(fabsf(x), fmaxf(fabsf(y), fabsf(z)));
    if (m < 1e-6f) break;
    axis[0] = x / m; axis[1] = y / m; axis[2] = z / m;
  }
  {
    float l = sqrtf(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    for (k = 0; k < 3; k++) axis[k] /= l;
  }
  for (i = 0; i < 16; i++) {
    float t;
    if (px[i][3] == 0) continue;
    t = (px[i][0] - mean[0]) * axis[0] + (px[i][1] - mean[1]) * axis[1] + (px[i][2] - mean[2]) * axis[2];
    if (t < lo) lo = t;
    if (t > hi) hi = t;
  }
  for (k = 0; k < 3; k++) { e0[k] = mean[k] + axis[k] * hi; e1[k] = mean[k] + axis[k] * lo; }
  for (it = 0; it < 2; it++) {
    c0 = to565(e0); c1 = to565(e1);
    palette(c0, c1, pal);
    for (i = 0; i < 16; i++) {
      int b = 0, bd = 1 << 30, j;
      for (j = 0; j < 4; j++) { int d = dist2(px[i], pal[j]); if (d < bd) { bd = d; b = j; } }
      best[i] = b;
    }
    if (it == 1) break;
    {   /* least squares: texel = a*e0 + b*e1 with (a,b) from its index */
      static const float wa[4] = {1, 0, 2.0f / 3, 1.0f / 3};
      float aa = 0, ab = 0, bb = 0, ax[3] = {0}, bx[3] = {0}, det;
      for (i = 0; i < 16; i++) {
        float a, b;
        if (px[i][3] == 0) continue;
        a = wa[best[i]]; b = 1 - a;
        aa += a * a; ab += a * b; bb += b * b;
        for (k = 0; k < 3; k++) { ax[k] += a * px[i][k]; bx[k] += b * px[i][k]; }
      }
      det = aa * bb - ab * ab;
      if (fabsf(det) < 1e-6f) break;
      for (k = 0; k < 3; k++) {
        e0[k] = (ax[k] * bb - bx[k] * ab) / det;
        e1[k] = (bx[k] * aa - ax[k] * ab) / det;
      }
    }
  }
  c0 = to565(e0); c1 = to565(e1);
  if (c0 == c1) { for (i = 0; i < 16; i++) best[i] = 0; }
  else {
    if (c0 < c1) {   /* 4-colour mode needs c0 > c1: swap, and indices 0<->1, 2<->3 */
      uint16_t t = c0; c0 = c1; c1 = t;
      for (i = 0; i < 16; i++) best[i] ^= 1;
    }
    palette(c0, c1, pal);
    for (i = 0; i < 16; i++) {   /* final pick against the stored palette */
      int b = 0, bd = 1 << 30, j;
      for (j = 0; j < 4; j++) { int d = dist2(px[i], pal[j]); if (d < bd) { bd = d; b = j; } }
      best[i] = b;
    }
  }
  for (i = 15; i >= 0; i--) bits = (bits << 2) | (uint32_t)best[i];
  out[0] = (uint8_t)c0; out[1] = (uint8_t)(c0 >> 8); out[2] = (uint8_t)c1; out[3] = (uint8_t)(c1 >> 8);
  out[4] = (uint8_t)bits; out[5] = (uint8_t)(bits >> 8); out[6] = (uint8_t)(bits >> 16); out[7] = (uint8_t)(bits >> 24);
}

static void alpha_palette(int a0, int a1, int pal[8])
{
  int k;
  pal[0] = a0; pal[1] = a1;
  if (a0 > a1) for (k = 1; k <= 6; k++) pal[k + 1] = ((7 - k) * a0 + k * a1) / 7;
  else { for (k = 1; k <= 4; k++) pal[k + 1] = ((5 - k) * a0 + k * a1) / 5; pal[6] = 0; pal[7] = 255; }
}

/* alpha part: tries the 8-value ramp (min..max) and the 6-value ramp plus exact 0 and 255 (sprite edges), keeps the better */
static void encode_alpha(const uint8_t px[16][4], uint8_t out[8])
{
  int lo = 255, hi = 0, lo2 = 255, hi2 = 0, i, mode, pal[8], idx[2][16], err[2] = {0, 0}, ends[2][2];
  for (i = 0; i < 16; i++) {
    int a = px[i][3];
    if (a < lo) lo = a;
    if (a > hi) hi = a;
    if (a != 0 && a != 255) { if (a < lo2) lo2 = a; if (a > hi2) hi2 = a; }
  }
  if (lo2 > hi2) { lo2 = hi2 = lo; }
  ends[0][0] = hi; ends[0][1] = lo;     /* a0 > a1 (or equal): 8 values */
  ends[1][0] = lo2; ends[1][1] = hi2;   /* a0 <= a1: 6 values + 0 + 255 */
  for (mode = 0; mode < 2; mode++) {
    alpha_palette(ends[mode][0], ends[mode][1], pal);
    if (mode == 0 && ends[0][0] == ends[0][1]) { for (i = 2; i < 8; i++) pal[i] = ends[0][0]; }
    for (i = 0; i < 16; i++) {
      int b = 0, bd = 1 << 30, j, n = 8;
      for (j = 0; j < n; j++) { int d = abs(px[i][3] - pal[j]); if (d < bd) { bd = d; b = j; } }
      idx[mode][i] = b; err[mode] += bd * bd;
    }
  }
  mode = err[1] < err[0] ? 1 : 0;
  {
    uint64_t bits = 0;
    out[0] = (uint8_t)ends[mode][0]; out[1] = (uint8_t)ends[mode][1];
    for (i = 15; i >= 0; i--) bits = (bits << 3) | (uint64_t)idx[mode][i];
    for (i = 0; i < 6; i++) out[2 + i] = (uint8_t)(bits >> (8 * i));
  }
}

size_t kv_dxt5_size(int w, int h) { return (size_t)((w + 3) / 4) * (size_t)((h + 3) / 4) * 16; }

void kv_dxt5_encode(const uint8_t *rgba, int w, int h, uint8_t *out)
{
  int bx, by, x, y, bw = (w + 3) / 4, bh = (h + 3) / 4;
  for (by = 0; by < bh; by++)
    for (bx = 0; bx < bw; bx++) {
      uint8_t px[16][4];
      for (y = 0; y < 4; y++)
        for (x = 0; x < 4; x++) {   /* edge blocks repeat the last row/column */
          int sx = bx * 4 + x, sy = by * 4 + y;
          if (sx >= w) sx = w - 1;
          if (sy >= h) sy = h - 1;
          memcpy(px[y * 4 + x], rgba + ((size_t)sy * w + sx) * 4, 4);
        }
      encode_alpha((const uint8_t (*)[4])px, out);
      encode_color((const uint8_t (*)[4])px, out + 8);
      out += 16;
    }
}

void kv_dxt5_decode(const uint8_t *in, int w, int h, uint8_t *rgba)
{
  int bx, by, x, y, bw = (w + 3) / 4, bh = (h + 3) / 4;
  for (by = 0; by < bh; by++)
    for (bx = 0; bx < bw; bx++) {
      int apal[8], cpal[4][3], i;
      uint64_t abits = 0;
      uint32_t cbits;
      alpha_palette(in[0], in[1], apal);
      for (i = 0; i < 6; i++) abits |= (uint64_t)in[2 + i] << (8 * i);
      palette((uint16_t)(in[8] | in[9] << 8), (uint16_t)(in[10] | in[11] << 8), cpal);
      cbits = (uint32_t)in[12] | (uint32_t)in[13] << 8 | (uint32_t)in[14] << 16 | (uint32_t)in[15] << 24;
      for (y = 0; y < 4; y++)
        for (x = 0; x < 4; x++) {
          int sx = bx * 4 + x, sy = by * 4 + y, k = y * 4 + x;
          uint8_t *p;
          if (sx >= w || sy >= h) continue;
          p = rgba + ((size_t)sy * w + sx) * 4;
          i = (cbits >> (2 * k)) & 3;
          p[0] = (uint8_t)cpal[i][0]; p[1] = (uint8_t)cpal[i][1]; p[2] = (uint8_t)cpal[i][2];
          p[3] = (uint8_t)apal[(abits >> (3 * k)) & 7];
        }
      in += 16;
    }
}

/* DDS: 4-byte magic, 124-byte header (size, flags, height, width, pitch, depth, mips, 11 reserved, pixel format
   {size, flags, fourcc, ...}, caps). Only what we write: one DXT5 level. */
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

void kv_dds_header(uint8_t hdr[KV_DDS_HEADER], int w, int h)
{
  memset(hdr, 0, KV_DDS_HEADER);
  memcpy(hdr, "DDS ", 4);
  put32(hdr + 4, 124);
  put32(hdr + 8, 0x1 | 0x2 | 0x4 | 0x1000 | 0x80000);   /* caps, height, width, pixelformat, linearsize */
  put32(hdr + 12, (uint32_t)h);
  put32(hdr + 16, (uint32_t)w);
  put32(hdr + 20, (uint32_t)kv_dxt5_size(w, h));
  put32(hdr + 76, 32);                                   /* pixel format size */
  put32(hdr + 80, 0x4);                                  /* fourcc */
  memcpy(hdr + 84, "DXT5", 4);
  put32(hdr + 108, 0x1000);                              /* texture */
}

int kv_dds_parse(const uint8_t *b, size_t len, int *w, int *h, const uint8_t **blocks)
{
  if (len < KV_DDS_HEADER || memcmp(b, "DDS ", 4) != 0 || memcmp(b + 84, "DXT5", 4) != 0) return 0;
  *w = (int)get32(b + 16); *h = (int)get32(b + 12);
  if (*w <= 0 || *h <= 0 || *w > 4096 || *h > 4096 || len < KV_DDS_HEADER + kv_dxt5_size(*w, *h)) return 0;
  *blocks = b + KV_DDS_HEADER;
  return 1;
}
