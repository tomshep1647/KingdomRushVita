/* Setup benchmark for the tester package (docs/tester_package.md): how long the first-launch setup would take on
   the Vita. For each PNG named in DIR/run.txt (one per line, files in DIR): read, decode (stb_image), DXT5 encode
   (kv_dxt.c) on 1 thread and on NT threads (horizontal strips of whole block rows), and log the times. Writes nothing
   but the log. Started from kv_main when ux0:data/kingdomrush/bench/run.txt exists (PC: KV_BENCH=DIR); the game does
   not start afterwards. */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kv.h"
#include "kv_dxt.h"
#include "kv_plat.h"
#include "stb_image.h"
#define STB_VORBIS_HEADER_ONLY
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#include "stb_vorbis.c"
#include "voAAC.h"
#include "cmnMemory.h"

/* Ogg -> AAC-LC (ADTS) with vo-aacenc: decode and encode times; on PC the AAC is written next to the input
   (NAME.aac) to check it plays. Returns 1 on success. */
static int bench_ogg(const char *dir, const char *name, const unsigned char *buf, long len, double *tdec, double *tenc,
                     double *secs)
{
  short *pcm = NULL;
  int ch = 0, rate = 0, n, i;
  double a = kv_time();
  VO_AUDIO_CODECAPI api;
  VO_MEM_OPERATOR mem;
  VO_CODEC_INIT_USERDATA ud;
  VO_HANDLE h = NULL;
  AACENC_PARAM prm;
  uint8_t outbuf[20480];
  size_t total = 0;
#ifndef __vita__
  char op[1024];
  FILE *of;
  snprintf(op, sizeof op, "%s/%s.aac", dir, name);
  of = fopen(op, "wb");
#else
  (void)dir;
#endif
  n = stb_vorbis_decode_memory(buf, (int)len, &ch, &rate, &pcm);
  *tdec = kv_time() - a;
  if (n <= 0 || !pcm) return 0;
  *secs = (double)n / rate;
  a = kv_time();
  memset(&api, 0, sizeof api); memset(&mem, 0, sizeof mem); memset(&ud, 0, sizeof ud); memset(&prm, 0, sizeof prm);
  voGetAACEncAPI(&api);
  mem.Alloc = cmnMemAlloc; mem.Copy = cmnMemCopy; mem.Free = cmnMemFree; mem.Set = cmnMemSet; mem.Check = cmnMemCheck;
  ud.memflag = VO_IMF_USERMEMOPERATOR; ud.memData = &mem;
  api.Init(&h, VO_AUDIO_CodingAAC, &ud);
  prm.sampleRate = rate; prm.bitRate = ch == 2 ? 160000 : 96000; prm.nChannels = ch; prm.adtsUsed = 1;
  if (api.SetParam(h, VO_PID_AAC_ENCPARAM, &prm) != VO_ERR_NONE) { api.Uninit(h); free(pcm); return 0; }
  for (i = 0; i + 1024 <= n; i += 1024) {
    VO_CODECBUFFER in, out;
    VO_AUDIO_OUTPUTINFO oi;
    memset(&in, 0, sizeof in); memset(&out, 0, sizeof out); memset(&oi, 0, sizeof oi);
    in.Buffer = (uint8_t *)(pcm + (size_t)i * ch); in.Length = 1024 * ch * 2;
    api.SetInputData(h, &in);
    out.Buffer = outbuf; out.Length = sizeof outbuf;
    if (api.GetOutputData(h, &out, &oi) != VO_ERR_NONE) break;
    total += out.Length;
#ifndef __vita__
    if (of) fwrite(outbuf, 1, out.Length, of);
#endif
  }
  api.Uninit(h);
  *tenc = kv_time() - a;
#ifndef __vita__
  if (of) fclose(of);
#endif
  kv_log("bench: %s: %.1f s, %d ch, %d Hz: Vorbis decode %.0f ms (%.0fx real time), AAC encode %.0f ms (%.0fx real "
         "time), %lu KB", name, *secs, ch, rate, *tdec * 1000, *secs / *tdec, *tenc * 1000, *secs / *tenc,
         (unsigned long)(total / 1024));
  free(pcm);
  return 1;
}

typedef struct { const uint8_t *rgba; int w, y0, y1; uint8_t *out; } Strip;

static void *strip_run(void *p)
{
  Strip *s = (Strip *)p;
  int bw = (s->w + 3) / 4;
  kv_dxt5_encode(s->rgba + (size_t)s->y0 * s->w * 4, s->w, s->y1 - s->y0, s->out + (size_t)(s->y0 / 4) * bw * 16);
  return NULL;
}

static double encode_mt(const uint8_t *rgba, int w, int h, uint8_t *out, int nt)
{
  pthread_t th[8];
  Strip st[8];
  int i, rows = (h + 3) / 4, per = (rows + nt - 1) / nt;
  double t0 = kv_time();
  for (i = 0; i < nt; i++) {
    st[i].rgba = rgba; st[i].w = w; st[i].out = out;
    st[i].y0 = i * per * 4;
    st[i].y1 = (i + 1) * per * 4 < h ? (i + 1) * per * 4 : h;
    if (st[i].y0 >= h) { st[i].y1 = st[i].y0; continue; }
    if (i) pthread_create(&th[i], NULL, strip_run, &st[i]);
  }
  if (st[0].y1 > st[0].y0) strip_run(&st[0]);
  for (i = 1; i < nt; i++) if (st[i].y0 < h) pthread_join(th[i], NULL);
  return kv_time() - t0;
}

void kv_bench_run(const char *dir, int nt)
{
  char list[512], line[400], path[1024];
  FILE *lf;
  double tr = 0, td = 0, t1 = 0, tn = 0, mpx = 0, atd = 0, ate = 0, asecs = 0;
  int n = 0;
  snprintf(list, sizeof list, "%s/run.txt", dir);
  lf = fopen(list, "r");
  if (!lf) { kv_log("bench: no %s", list); return; }
  if (nt < 1) nt = 1;
  if (nt > 8) nt = 8;
  kv_log("bench: setup cost per image (read, PNG decode, DXT5 encode on 1 and on %d threads)", nt);
  while (fgets(line, sizeof line, lf)) {
    FILE *f;
    long len;
    unsigned char *buf;
    uint8_t *rgba, *out;
    int w, h, c;
    double a, b, d, e1, en;
    line[strcspn(line, "\r\n")] = 0;
    if (!line[0]) continue;
    snprintf(path, sizeof path, "%s/%s", dir, line);
    a = kv_time();
    f = fopen(path, "rb");
    if (!f) { kv_log("bench: cannot open %s", path); continue; }
    fseek(f, 0, SEEK_END); len = ftell(f); fseek(f, 0, SEEK_SET);
    buf = (unsigned char *)malloc((size_t)len);
    if (!buf || fread(buf, 1, (size_t)len, f) != (size_t)len) { fclose(f); free(buf); continue; }
    fclose(f);
    if (strlen(line) > 4 && strcmp(line + strlen(line) - 4, ".ogg") == 0) {
      double dd = 0, de = 0, s = 0;
      if (bench_ogg(dir, line, buf, len, &dd, &de, &s)) { atd += dd; ate += de; asecs += s; }
      free(buf);
      continue;
    }
    b = kv_time();
    rgba = stbi_load_from_memory(buf, (int)len, &w, &h, &c, 4);
    free(buf);
    if (!rgba) { kv_log("bench: decode failed %s", line); continue; }
    d = kv_time() - b;
    td += d; tr += b - a;
    out = (uint8_t *)malloc(kv_dxt5_size(w, h));
    e1 = encode_mt(rgba, w, h, out, 1);
    en = encode_mt(rgba, w, h, out, nt);
    t1 += e1; tn += en;
    mpx += (double)w * h / 1e6;
    n++;
    kv_log("bench: %s %dx%d: read %.0f ms (%ld KB), decode %.0f ms, DXT5 %.0f ms on 1 thread, %.0f ms on %d", line, w, h,
           (b - a) * 1000, len / 1024, d * 1000, e1 * 1000, en * 1000, nt);
    free(out);
    stbi_image_free(rgba);
  }
  fclose(lf);
  if (n && mpx > 0)
    kv_log("bench: %d images, %.1f Mpx: read %.0f ms, decode %.0f ms (%.2f s/100 Mpx), DXT5 %.0f ms on 1 thread "
           "(%.2f s/100 Mpx), %.0f ms on %d (%.2f s/100 Mpx)", n, mpx, tr * 1000, td * 1000, td / mpx * 100, t1 * 1000,
           t1 / mpx * 100, tn * 1000, nt, tn / mpx * 100);
  if (asecs > 0)
    kv_log("bench: music %.0f s: Vorbis decode %.1f s, AAC encode %.1f s on 1 thread (%.0fx real time)", asecs, atd,
           ate, asecs / ate);
  {   /* run once: the next launch starts the game */
    char done[540];
    snprintf(done, sizeof done, "%s.done", list);
    remove(done);
    if (rename(list, done) != 0) kv_log("bench: could not rename %s; remove it to start the game", list);
  }
  kv_log("bench: done");
}
