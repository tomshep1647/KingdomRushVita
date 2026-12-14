/* First-launch setup for the tester package (docs/tester_package.md).
 *
 * The tester copies their own, unmodified "Kingdom Rush.exe" (the desktop build, a fused LOVE exe: the game is a zip
 * appended to it) to ux0:data/kingdomrush/. On a launch with no data.txt, this reads that zip in place and writes the
 * Vita's game folder, ux0:data/kingdomrush/game/:
 *   - the "ipad" image atlases as DXT5 DDS under their .png names (as tools/mkdxt.c does on the PC),
 *   - the music (Music*.ogg and any .ogg over 300 KB) as KVAA, hardware AAC (as tools/mkaac.py does with ffmpeg),
 *   - everything else as it is, except the Full HD image set (the Vita uses the "ipad" set; the launcher's
 *     screen_settings art is kept),
 * on all cores, with a progress screen. Each file is written as NAME.part and renamed when complete, so an interrupted
 * setup carries on where it stopped. Then it writes data.txt ("game") and the settings seed, and offers to delete the
 * exe. It only reads the exe: the build check is a version check (version.lua), not a DRM or crack check.
 * Nothing here contains game data; the game's files only pass through on the tester's own console. */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "kv.h"
#include "kv_dxt.h"
#include "kv_gfx.h"
#include "kv_plat.h"
#include "stb_image.h"
#define STB_VORBIS_HEADER_ONLY
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#include "stb_vorbis.c"
#include "voAAC.h"
#include "cmnMemory.h"

#ifdef __vita__
#include <psp2/appmgr.h>
#include <psp2/ctrl.h>
#include <psp2/io/devctl.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#else
#include <fcntl.h>
#include <sys/statvfs.h>
#include <unistd.h>
#endif

#define EXE_NAME "Kingdom Rush.exe"
static const char *SUPPORTED[] = { "5.6.12", NULL };   /* kr1-desktop builds tested with this port */
#define AAC_PRIMING 1600   /* vo-aacenc's encoder delay: 1024 + 576 samples (measured with an impulse, 2026-12-10) */

enum { K_COPY, K_DXT, K_MUSIC };
typedef struct {
  char *name;
  uint32_t method, csize, usize, lho;
  int kind;
  double cost;   /* estimated seconds on the Vita, for the progress bar */
} Job;

static struct {
  char root[256], exe[512], out[512];
  long long base;           /* where the zip's offsets start in the exe */
#ifdef __vita__
  SceUID fd;
#else
  int fd;
#endif
  Job *jobs;
  int njobs, next, done, skipped, failed, untested;
  Job atlas_job;            /* the Full HD menu atlas (not copied; read for the LiveArea art) */
  Job logo_job;             /* its second page: the menu's hanging logo, settled frame */
  double total_cost, done_cost;
  char version[64], err[300];
  pthread_mutex_t mu;
} S;

/* ------------------------------------------------------------------ file helpers */
static int pread_all(void *buf, size_t n, long long off)
{
  size_t got = 0;
  while (got < n) {
    size_t want = n - got > 1024 * 1024 ? 1024 * 1024 : n - got;
#ifdef __vita__
    int r = sceIoPread(S.fd, (char *)buf + got, (SceSize)want, (SceOff)(off + (long long)got));
#else
    ssize_t r = pread(S.fd, (char *)buf + got, want, (off_t)(off + (long long)got));
#endif
    if (r <= 0) return 0;
    got += (size_t)r;
  }
  return 1;
}

static long long file_size(const char *path)
{
  struct stat st;
  return stat(path, &st) == 0 ? (long long)st.st_size : -1;
}

static void mkdirs(const char *path)
{
  char p[600], *s;
  snprintf(p, sizeof p, "%s", path);
  for (s = p + 1; *s; s++) {   /* existing folders just fail */
    if (*s != '/') continue;
    *s = 0;
    mkdir(p, 0777);
    *s = '/';
  }
}

/* write NAME.part, then rename: a file that exists is complete */
static int write_out(const char *path, const void *a, size_t alen, const void *b, size_t blen)
{
  char part[620];
  FILE *f;
  int ok;
  snprintf(part, sizeof part, "%s.part", path);
  mkdirs(path);
  remove(part);
  if (!(f = fopen(part, "wb"))) return 0;
  setvbuf(f, NULL, _IONBF, 0);
  ok = (!alen || fwrite(a, 1, alen, f) == alen) && (!blen || fwrite(b, 1, blen, f) == blen);
  ok = fclose(f) == 0 && ok;
  if (ok) { remove(path); ok = rename(part, path) == 0; }
  if (!ok) remove(part);
  return ok;
}

static long long free_space(void)
{
#ifdef __vita__
  struct { SceOff max_size, free_size; SceSize cluster_size; void *unk; } info;
  uint64_t mx = 0, fr = 0;
  memset(&info, 0, sizeof info);
  if (sceIoDevctl("ux0:", 0x3001, NULL, 0, &info, sizeof info) >= 0 && info.free_size > 0) return (long long)info.free_size;
  /* the devctl failed on the owner's Vita (SD card adapter as ux0:, 2026-12-10); the app manager's figure works there */
  if (sceAppMgrGetDevInfo("ux0:", &mx, &fr) >= 0 && fr > 0) return (long long)fr;
  return -1;
#else
  struct statvfs v;
  if (statvfs(S.root, &v) != 0) return -1;
  return (long long)v.f_bavail * (long long)v.f_frsize;
#endif
}

/* ------------------------------------------------------------------ the zip inside the exe */
static uint32_t rd16(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | (rd16(p + 2) << 16); }

static int ends_with(const char *s, const char *e) { size_t a = strlen(s), b = strlen(e); return a >= b && strcmp(s + a - b, e) == 0; }

static int classify(const char *name, uint32_t usize)
{
  static const char IPAD[] = "_assets/kr1-desktop/images/ipad/", FHD[] = "_assets/kr1-desktop/images/fullhd/",
                    SND[] = "_assets/kr1-desktop/sounds/files/";
  if (strncmp(name, FHD, sizeof FHD - 1) == 0 && strncmp(name + sizeof FHD - 1, "screen_settings", 15) != 0) return -1;
  if (strncmp(name, IPAD, sizeof IPAD - 1) == 0 && !strchr(name + sizeof IPAD - 1, '/') && ends_with(name, ".png"))
    return K_DXT;
  if (strncmp(name, SND, sizeof SND - 1) == 0 && !strchr(name + sizeof SND - 1, '/') && ends_with(name, ".ogg") &&
      (strncmp(name + sizeof SND - 1, "Music", 5) == 0 || usize > 300 * 1024))
    return K_MUSIC;
  return K_COPY;
}

static int cmp_cost(const void *a, const void *b)
{
  double x = ((const Job *)a)->cost, y = ((const Job *)b)->cost;
  return x < y ? 1 : x > y ? -1 : 0;
}

static int open_exe(void)
{
  uint8_t tail[65557], *cd;
  long long size = file_size(S.exe), tlen, i;
  uint32_t n, cdsize, cdoff, k, pos = 0;
#ifdef __vita__
  S.fd = sceIoOpen(S.exe, SCE_O_RDONLY, 0);
#else
  S.fd = open(S.exe, O_RDONLY);
#endif
  if (S.fd < 0 || size < 22) { snprintf(S.err, sizeof S.err, "CANNOT OPEN %s", EXE_NAME); return 0; }
  tlen = size < (long long)sizeof tail ? size : (long long)sizeof tail;
  if (!pread_all(tail, (size_t)tlen, size - tlen)) { snprintf(S.err, sizeof S.err, "CANNOT READ %s", EXE_NAME); return 0; }
  for (i = tlen - 22; i >= 0 && rd32(tail + i) != 0x06054b50; i--) {}
  if (i < 0) { snprintf(S.err, sizeof S.err, "%s HAS NO GAME DATA IN IT (NOT A LOVE GAME EXE)", EXE_NAME); return 0; }
  n = rd16(tail + i + 10); cdsize = rd32(tail + i + 12); cdoff = rd32(tail + i + 16);
  S.base = (size - tlen + i) - (long long)cdsize - (long long)cdoff;   /* the exe part before the zip */
  if (S.base < 0 || !(cd = (uint8_t *)malloc(cdsize))) { snprintf(S.err, sizeof S.err, "BROKEN GAME DATA IN %s", EXE_NAME); return 0; }
  if (!pread_all(cd, cdsize, S.base + cdoff)) { free(cd); snprintf(S.err, sizeof S.err, "CANNOT READ %s", EXE_NAME); return 0; }
  S.jobs = (Job *)calloc(n ? n : 1, sizeof *S.jobs);
  for (k = 0; k < n && pos + 46 <= cdsize; k++) {
    uint8_t *e = cd + pos;
    uint32_t nl = rd16(e + 28), xl = rd16(e + 30), cl = rd16(e + 32);
    Job j;
    memset(&j, 0, sizeof j);
    j.method = rd16(e + 10); j.csize = rd32(e + 20); j.usize = rd32(e + 24); j.lho = rd32(e + 42);
    j.name = (char *)malloc(nl + 1);
    memcpy(j.name, e + 46, nl); j.name[nl] = 0;
    pos += 46 + nl + xl + cl;
    if (strcmp(j.name, "_assets/kr1-desktop/images/fullhd/screen_slots-1.png") == 0 && (j.method == 0 || j.method == 8)) {
      S.atlas_job = j;
      S.atlas_job.name = strdup(j.name);
    }
    if (strcmp(j.name, "_assets/kr1-desktop/images/fullhd/screen_slots-2.png") == 0 && (j.method == 0 || j.method == 8)) {
      S.logo_job = j;
      S.logo_job.name = strdup(j.name);
    }
    if (!nl || j.name[nl - 1] == '/' || (j.method != 0 && j.method != 8) || (j.kind = classify(j.name, j.usize)) < 0) {
      free(j.name);
      continue;
    }
    j.cost = j.kind == K_DXT ? j.usize * 1.6e-6 : j.kind == K_MUSIC ? j.usize * 8.7e-6 : 0.02 + j.usize * 0.1e-6;
    S.jobs[S.njobs++] = j;
  }
  free(cd);
  qsort(S.jobs, (size_t)S.njobs, sizeof *S.jobs, cmp_cost);   /* longest first: the cores finish together */
  return 1;
}

/* the entry's bytes, inflated; NULL on error */
static uint8_t *read_entry(const Job *j)
{
  uint8_t lh[30], *c, *u;
  long long off = S.base + j->lho;
  if (!pread_all(lh, 30, off) || rd32(lh) != 0x04034b50) return NULL;
  off += 30 + rd16(lh + 26) + rd16(lh + 28);
  if (!(c = (uint8_t *)malloc(j->csize ? j->csize : 1))) return NULL;
  if (j->csize && !pread_all(c, j->csize, off)) { free(c); return NULL; }
  if (j->method == 0) return c;
  u = (uint8_t *)malloc(j->usize ? j->usize : 1);
  if (u && stbi_zlib_decode_noheader_buffer((char *)u, (int)j->usize, (const char *)c, (int)j->csize) != (int)j->usize) {
    free(u);
    u = NULL;
  }
  free(c);
  return u;
}

static const Job *find_job(const char *name)
{
  int i;
  for (i = 0; i < S.njobs; i++) if (strcmp(S.jobs[i].name, name) == 0) return &S.jobs[i];
  return NULL;
}

/* "kr1-desktop-5.6.12" in version.lua (LuaJIT bytecode keeps the string as it is) */
static int check_version(void)
{
  const Job *j = find_job("version.lua");
  uint8_t *b;
  size_t i;
  int k;
  if (!j || !find_job("main.lua") || !find_job("conf.lua")) {
    snprintf(S.err, sizeof S.err, "THIS EXE IS NOT KINGDOM RUSH (DESKTOP). NEEDED: THE GOG OR STEAM KINGDOM RUSH.EXE");
    return 0;
  }
  if (!(b = read_entry(j))) { snprintf(S.err, sizeof S.err, "CANNOT READ VERSION.LUA FROM THE EXE"); return 0; }
  for (i = 0; i + 12 < j->usize; i++)
    if (memcmp(b + i, "kr1-desktop-", 12) == 0) {
      size_t e = i + 12;
      while (e < j->usize && e - i - 12 < sizeof S.version - 1 && ((b[e] >= '0' && b[e] <= '9') || b[e] == '.')) e++;
      snprintf(S.version, sizeof S.version, "%.*s", (int)(e - i - 12), (const char *)b + i + 12);
      break;
    }
  free(b);
#ifndef __vita__
  if (getenv("KV_SETUP_FAKE_VERSION")) {   /* PC test of the version paths without another copy of the game */
    snprintf(S.version, sizeof S.version, "%s", getenv("KV_SETUP_FAKE_VERSION"));
    kv_log("setup: version replaced by KV_SETUP_FAKE_VERSION (PC test): %s", S.version);
  }
#endif
  {   /* diagnostics for reports (names and counts only, no game content): the script format and the files by type.
         The port runs LuaJIT 2.0 bytecode (header 1B 4C 4A 01); 2.1 bytecode (version byte 02) cannot load at all. */
    const Job *m = find_job("main.lua");
    uint8_t *h = m ? read_entry(m) : NULL;
    int nlua = 0, nimg = 0, nsnd = 0, noth = 0, bcver = -1;
    if (h && m->usize >= 4 && memcmp(h, "\x1bLJ", 3) == 0) bcver = h[3];
    free(h);
    for (k = 0; k < S.njobs; k++) {
      const char *x = strrchr(S.jobs[k].name, '.');
      if (x && strcmp(x, ".lua") == 0) nlua++;
      else if (x && (strcmp(x, ".png") == 0 || strcmp(x, ".jpg") == 0)) nimg++;
      else if (x && (strcmp(x, ".ogg") == 0 || strcmp(x, ".wav") == 0)) nsnd++;
      else noth++;
    }
    kv_log("setup: game %s: scripts %s, %d .lua, %d images, %d sounds, %d other files", S.version[0] ? S.version : "UNKNOWN",
           bcver == 1 ? "LuaJIT 2.0 bytecode" : bcver == 2 ? "LuaJIT 2.1 bytecode" : bcver < 0 ? "source or unknown format" : "LuaJIT bytecode (unknown version)",
           nlua, nimg, nsnd, noth);
    if (bcver >= 2) {
      snprintf(S.err, sizeof S.err, "FOUND KINGDOM RUSH DESKTOP VERSION %s.|ITS SCRIPTS ARE A NEWER LUAJIT FORMAT (2.1)|"
               "THAT THIS PORT CANNOT RUN.|USE THE GOG VERSION (TESTED: %s).", S.version[0] ? S.version : "UNKNOWN", SUPPORTED[0]);
      kv_log("setup: [compat] stopped: LuaJIT bytecode version %d, this port runs version 1 (LuaJIT 2.0)", bcver);
      return 0;
    }
  }
  for (k = 0; SUPPORTED[k]; k++) if (strcmp(S.version, SUPPORTED[k]) == 0) return 1;
  if (strncmp(S.version, "5.", 2) == 0) {   /* another 5.x desktop build: allowed, with a warning (reported from the log) */
    S.untested = 1;
    kv_log("setup: [compat] Kingdom Rush desktop %s is untested (tested: %s); continuing", S.version, SUPPORTED[0]);
    return 1;
  }
  {   /* experimental opt-in (owner's call, 2026-12-14): a file try_any_version.txt in the data folder lets any other
         version through, marked untested, at the player's own risk (Steam's 6.x has never been run with this port) */
    char opt[600];
    FILE *f;
    snprintf(opt, sizeof opt, "%s/try_any_version.txt", S.root);
    if ((f = fopen(opt, "r")) != NULL) {
      fclose(f);
      S.untested = 2;
      kv_log("setup: [compat] Kingdom Rush desktop %s is not a 5.x build; continuing because try_any_version.txt is "
             "present (experimental, tested: %s)", S.version[0] ? S.version : "UNKNOWN", SUPPORTED[0]);
      return 1;
    }
  }
  /* Steam ships 6.4.46 (a tester's report, 2026-12-13); 6.x is not supported yet: say which copy works */
  snprintf(S.err, sizeof S.err, "FOUND KINGDOM RUSH DESKTOP VERSION %s.|THIS PORT NEEDS A 5.X BUILD: THE GOG VERSION|"
           "(TESTED: %s).|STEAM'S CURRENT 6.X BUILD IS NOT SUPPORTED YET.|SEE THE README FOR DETAILS.",
           S.version[0] ? S.version : "UNKNOWN", SUPPORTED[0]);
  return 0;
}

/* ------------------------------------------------------------------ conversions */
static int do_dxt(const Job *j, const uint8_t *png, const char *out)
{
  int w, h, c, ok;
  uint8_t *px = stbi_load_from_memory(png, (int)j->usize, &w, &h, &c, 4), *blk, hdr[KV_DDS_HEADER];
  size_t n;
  if (!px) return 0;
  n = kv_dxt5_size(w, h);
  if (!(blk = (uint8_t *)malloc(n))) { stbi_image_free(px); return 0; }
  kv_dxt5_encode(px, w, h, blk);
  stbi_image_free(px);
  kv_dds_header(hdr, w, h);
  ok = write_out(out, hdr, sizeof hdr, blk, n);
  free(blk);
  return ok;
}

/* Ogg Vorbis -> "KVAA" (kv_aac.c): 24-byte header (total frames, priming) + ADTS AAC-LC, 160 kb/s stereo, 96 mono */
static int do_music(const Job *j, const uint8_t *ogg, const char *out)
{
  short *pcm = NULL, *padded;
  int ch = 0, rate = 0, n, frames, i, ok = 0;
  size_t cap, len = 24;
  uint8_t *aac, obuf[20480];
  VO_AUDIO_CODECAPI api;
  VO_MEM_OPERATOR mem;
  VO_CODEC_INIT_USERDATA ud;
  VO_HANDLE h = NULL;
  AACENC_PARAM prm;
  n = stb_vorbis_decode_memory(ogg, (int)j->usize, &ch, &rate, &pcm);
  if (n <= 0 || !pcm || ch < 1 || ch > 2) { free(pcm); return 0; }
  frames = (n + AAC_PRIMING + 1023) / 1024 + 1;   /* every sample, plus the delay, out of the encoder */
  padded = (short *)calloc((size_t)frames * 1024 * ch, sizeof *padded);
  cap = (size_t)frames * 1024 * ch / 2 + 65536;
  aac = (uint8_t *)malloc(cap);
  if (!padded || !aac) { free(pcm); free(padded); free(aac); return 0; }
  memcpy(padded, pcm, (size_t)n * ch * sizeof *pcm);
  free(pcm);
  memset(&api, 0, sizeof api); memset(&mem, 0, sizeof mem); memset(&ud, 0, sizeof ud); memset(&prm, 0, sizeof prm);
  voGetAACEncAPI(&api);
  mem.Alloc = cmnMemAlloc; mem.Copy = cmnMemCopy; mem.Free = cmnMemFree; mem.Set = cmnMemSet; mem.Check = cmnMemCheck;
  ud.memflag = VO_IMF_USERMEMOPERATOR; ud.memData = &mem;
  if (api.Init(&h, VO_AUDIO_CodingAAC, &ud) == VO_ERR_NONE) {
    prm.sampleRate = rate; prm.bitRate = ch == 2 ? 160000 : 96000; prm.nChannels = ch; prm.adtsUsed = 1;
    ok = api.SetParam(h, VO_PID_AAC_ENCPARAM, &prm) == VO_ERR_NONE;
    for (i = 0; ok && i < frames; i++) {
      VO_CODECBUFFER in, o;
      VO_AUDIO_OUTPUTINFO oi;
      memset(&in, 0, sizeof in); memset(&o, 0, sizeof o); memset(&oi, 0, sizeof oi);
      in.Buffer = (uint8_t *)(padded + (size_t)i * 1024 * ch); in.Length = 1024 * ch * 2;
      api.SetInputData(h, &in);
      o.Buffer = obuf; o.Length = sizeof obuf;
      if (api.GetOutputData(h, &o, &oi) != VO_ERR_NONE) { ok = 0; break; }
      if (len + o.Length > cap) { ok = 0; break; }
      memcpy(aac + len, obuf, o.Length);
      len += o.Length;
    }
    api.Uninit(h);
  }
  free(padded);
  if (ok) {
    uint32_t hd[5] = { 1, (uint32_t)n, AAC_PRIMING, (uint32_t)rate, (uint32_t)ch };
    int k;
    memcpy(aac, "KVAA", 4);
    for (k = 0; k < 5; k++) { aac[4 + k * 4] = hd[k] & 255; aac[5 + k * 4] = (hd[k] >> 8) & 255;
                              aac[6 + k * 4] = (hd[k] >> 16) & 255; aac[7 + k * 4] = (hd[k] >> 24) & 255; }
    ok = write_out(out, aac, len, NULL, 0);
  }
  free(aac);
  return ok;
}

static void *worker(void *arg)
{
  (void)arg;
  kv_plat_thread_register("setup worker");
  for (;;) {
    Job *j;
    char out[700];
    uint8_t *b;
    int ok = 1, skip;
    long long have;
    pthread_mutex_lock(&S.mu);
    if (S.next >= S.njobs || S.err[0]) { pthread_mutex_unlock(&S.mu); break; }
    j = &S.jobs[S.next++];
    pthread_mutex_unlock(&S.mu);
    snprintf(out, sizeof out, "%s/%s", S.out, j->name);
    have = file_size(out);
    skip = j->kind == K_COPY ? have == (long long)j->usize : have > 0;   /* resumed: done before */
    if (!skip) {
      b = read_entry(j);
      if (!b) ok = 0;
      else {
        ok = j->kind == K_DXT ? do_dxt(j, b, out) : j->kind == K_MUSIC ? do_music(j, b, out)
                                                  : write_out(out, b, j->usize, NULL, 0);
        free(b);
      }
    }
    pthread_mutex_lock(&S.mu);
    S.done++;
    S.done_cost += j->cost;
    if (skip) S.skipped++;
    if (!ok) {
      S.failed++;
      if (!S.err[0]) snprintf(S.err, sizeof S.err, "COULD NOT CONVERT %s (OUT OF SPACE?)", j->name);
      kv_log("setup: [storage] failed on %s", j->name);
    }
    pthread_mutex_unlock(&S.mu);
  }
  return NULL;
}

/* ------------------------------------------------------------------ screen: 5x7 block letters, our own */
static const struct { char c; uint8_t r[7]; } FONT[] = {
  {'A',{14,17,17,31,17,17,17}},{'B',{30,17,17,30,17,17,30}},{'C',{14,17,16,16,16,17,14}},{'D',{30,17,17,17,17,17,30}},
  {'E',{31,16,16,30,16,16,31}},{'F',{31,16,16,30,16,16,16}},{'G',{14,17,16,23,17,17,15}},{'H',{17,17,17,31,17,17,17}},
  {'I',{14,4,4,4,4,4,14}},{'J',{7,2,2,2,2,18,12}},{'K',{17,18,20,24,20,18,17}},{'L',{16,16,16,16,16,16,31}},
  {'M',{17,27,21,21,17,17,17}},{'N',{17,17,25,21,19,17,17}},{'O',{14,17,17,17,17,17,14}},{'P',{30,17,17,30,16,16,16}},
  {'Q',{14,17,17,17,21,18,13}},{'R',{30,17,17,30,20,18,17}},{'S',{15,16,16,14,1,1,30}},{'T',{31,4,4,4,4,4,4}},
  {'U',{17,17,17,17,17,17,14}},{'V',{17,17,17,17,17,10,4}},{'W',{17,17,17,21,21,21,10}},{'X',{17,17,10,4,10,17,17}},
  {'Y',{17,17,10,4,4,4,4}},{'Z',{31,1,2,4,8,16,31}},{'0',{14,17,19,21,25,17,14}},{'1',{4,12,4,4,4,4,14}},
  {'2',{14,17,1,2,4,8,31}},{'3',{31,2,4,2,1,17,14}},{'4',{2,6,10,18,31,2,2}},{'5',{31,16,30,1,1,17,14}},
  {'6',{6,8,16,30,17,17,14}},{'7',{31,1,2,4,8,8,8}},{'8',{14,17,17,14,17,17,14}},{'9',{14,17,17,15,1,2,12}},
  {'.',{0,0,0,0,0,12,12}},{',',{0,0,0,0,12,4,8}},{':',{0,12,12,0,12,12,0}},{'/',{1,1,2,4,8,16,16}},{'_',{0,0,0,0,0,0,31}},
  {'%',{24,25,2,4,8,19,3}},{'-',{0,0,0,31,0,0,0}},{'(',{2,4,8,8,8,4,2}},{')',{8,4,2,2,2,4,8}},{'!',{4,4,4,4,4,0,4}},
  {'?',{14,17,1,2,4,0,4}},{'\'',{4,4,8,0,0,0,0}},{'_',{0,0,0,0,0,0,31}},{'+',{0,4,4,31,4,4,0}},{'=',{0,0,31,0,31,0,0}},
};
#define MAXQ 16384
static float vbuf[6 * 2 * MAXQ], cbuf[6 * 4 * MAXQ];
static int nv;

static void rect(float x, float y, float w, float h, float r, float g, float b)
{
  static const int ix[6] = { 0, 1, 0, 0, 1, 1 }, iy[6] = { 0, 0, 1, 1, 0, 1 };
  int i;
  if (nv + 6 > 6 * MAXQ) return;
  for (i = 0; i < 6; i++) {
    vbuf[nv * 2] = x + ix[i] * w; vbuf[nv * 2 + 1] = y + iy[i] * h;
    cbuf[nv * 4] = r; cbuf[nv * 4 + 1] = g; cbuf[nv * 4 + 2] = b; cbuf[nv * 4 + 3] = 1;
    nv++;
  }
}

static float text(float x, float y, float s, const char *t, float r, float g, float b)
{
  for (; *t; t++, x += 6 * s) {
    int c = *t >= 'a' && *t <= 'z' ? *t - 32 : *t, k, row, col;
    for (k = 0; k < (int)(sizeof FONT / sizeof *FONT); k++) {
      if (FONT[k].c != c) continue;
      for (row = 0; row < 7; row++)   /* one quad per horizontal run of pixels */
        for (col = 0; col < 5; col++)
          if (FONT[k].r[row] & (16 >> col)) {
            int e = col;
            while (e + 1 < 5 && (FONT[k].r[row] & (16 >> (e + 1)))) e++;
            rect(x + col * s, y + row * s, (e - col + 1) * s, s, r, g, b);
            col = e;
          }
      break;
    }
  }
  return x;
}

static void text_center(float y, float s, const char *t, float r, float g, float b)
{
  text((960 - (float)strlen(t) * 6 * s + s) / 2, y, s, t, r, g, b);
}

/* lines split at '|' and wrapped at ~52 characters, centred from y */
static void para(float y, float s, const char *t, float r, float g, float b)
{
  char line[128];
  const char *p = t;
  while (*p) {
    int n = 0, cut = -1;
    while (p[n] && p[n] != '|' && n < 52) { if (p[n] == ' ') cut = n; n++; }
    if (p[n] && p[n] != '|' && cut > 0) n = cut;
    snprintf(line, sizeof line, "%.*s", n, p);
    text_center(y, s, line, r, g, b);
    y += 10 * s;
    p += n;
    while (*p == ' ' || *p == '|') p++;
  }
}

static void frame_begin(void)
{
  nv = 0;
  rect(0, 0, 960, 544, 0.10f, 0.08f, 0.07f);
  rect(0, 0, 960, 6, 0.75f, 0.55f, 0.20f);
  rect(0, 538, 960, 6, 0.75f, 0.55f, 0.20f);
  text_center(40, 4, "KINGDOM RUSH FOR PS VITA", 0.95f, 0.80f, 0.40f);
#ifndef KV_VERSION
#define KV_VERSION "DEV"
#endif
  text_center(80, 2, "FIRST-LAUNCH SETUP (UNOFFICIAL PORT) V" KV_VERSION, 0.70f, 0.65f, 0.60f);
}

static void frame_end(void)
{
  glViewport(0, 0, 960, 544);
  glDisable(GL_SCISSOR_TEST); glDisable(GL_DEPTH_TEST); glDisable(GL_STENCIL_TEST); glDisable(GL_BLEND);
  glDisable(GL_TEXTURE_2D);
#ifndef __vita__
  glUseProgram(0);
#endif
  glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, 960, 544, 0, -1, 1);
  glMatrixMode(GL_MODELVIEW); glLoadIdentity();
  glClearColor(0, 0, 0, 1);
  glClear(GL_COLOR_BUFFER_BIT);
  glEnableClientState(GL_VERTEX_ARRAY);
  glEnableClientState(GL_COLOR_ARRAY);
  glVertexPointer(2, GL_FLOAT, 0, vbuf);
  glColorPointer(4, GL_FLOAT, 0, cbuf);
  glDrawArrays(GL_TRIANGLES, 0, nv);
  glDisableClientState(GL_VERTEX_ARRAY);
  glDisableClientState(GL_COLOR_ARRAY);
  kv_plat_swap();
#ifdef __vita__
  sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);   /* no sleep or screen-off during the setup */
#else
  kv_plat_pump();
#endif
}

/* buttons pressed since the last call: 1 cross, 2 circle, 4 start */
static int buttons(void)
{
#ifdef __vita__
  static uint32_t prev = ~0u;
  SceCtrlData p;
  uint32_t now, down;
  int r = 0;
  memset(&p, 0, sizeof p);
  sceCtrlPeekBufferPositive(0, &p, 1);
  now = p.buttons;
  down = prev == ~0u ? 0 : now & ~prev;
  prev = now;
  if (down & SCE_CTRL_CROSS) r |= 1;
  if (down & SCE_CTRL_CIRCLE) r |= 2;
  if (down & SCE_CTRL_START) r |= 4;
  return r;
#else
  return 0;
#endif
}

static void show_error(const char *msg)
{
  kv_log("setup: [storage] stopped: %s", msg);
  for (;;) {
    frame_begin();
    para(180, 3, msg, 1.0f, 0.55f, 0.45f);
    text_center(470, 2, "PRESS START TO EXIT", 0.70f, 0.65f, 0.60f);
    frame_end();
    if (buttons() & 4) return;
#ifndef __vita__
    return;
#endif
    kv_sleep(0.05);
  }
}

/* ------------------------------------------------------------------ LiveArea from the tester's own copy
 * The shared VPK carries no game art. After the setup, the app's own LiveArea images (its sce_sys folder) are
 * redrawn from the tester's copy: the game's icon, and its menu background with the logo. LiveArea wants 8-bit
 * palette PNGs: median-cut to 256 colours, written with stb_image_write's zlib. The home screen shows them after a
 * LiveArea refresh (VitaShell: Triangle > Refresh LiveArea); nothing outside the app's own folder is written. */
unsigned char *stbi_zlib_compress(unsigned char *data, int data_len, int *out_len, int quality);   /* stb_image_write */

typedef struct { int w, h; uint8_t *px; } Img;   /* RGBA */

static Img img_new(int w, int h) { Img i; i.w = w; i.h = h; i.px = (uint8_t *)calloc((size_t)w * h, 4); return i; }

/* area-average resample of the src rectangle (sx, sy, sw, sh) into w x h (downscaling) */
static Img img_resample(const Img *s, double sx, double sy, double sw, double sh, int w, int h)
{
  Img d = img_new(w, h);
  int x, y, c;
  if (!d.px) return d;
  for (y = 0; y < h; y++) {
    int y0 = (int)(sy + sh * y / h), y1 = (int)(sy + sh * (y + 1) / h);
    if (y1 <= y0) y1 = y0 + 1;
    for (x = 0; x < w; x++) {
      int x0 = (int)(sx + sw * x / w), x1 = (int)(sx + sw * (x + 1) / w), xx, yy;
      double acc[4] = { 0, 0, 0, 0 }, n = 0;
      if (x1 <= x0) x1 = x0 + 1;
      for (yy = y0; yy < y1 && yy < s->h; yy++)
        for (xx = x0; xx < x1 && xx < s->w; xx++) {
          const uint8_t *p = s->px + ((size_t)yy * s->w + xx) * 4;
          double a = p[3] / 255.0;
          for (c = 0; c < 3; c++) acc[c] += p[c] * a;
          acc[3] += p[3]; n++;
        }
      if (n > 0) {
        uint8_t *q = d.px + ((size_t)y * w + x) * 4;
        double a = acc[3] / n;
        for (c = 0; c < 3; c++) q[c] = (uint8_t)(a > 0 ? acc[c] / n / (a / 255.0) + 0.5 > 255 ? 255 : acc[c] / n / (a / 255.0) + 0.5 : 0);
        q[3] = (uint8_t)(a + 0.5);
      }
    }
  }
  return d;
}

/* src scaled to cover w x h (cropped around fx, fy) */
static Img img_cover(const Img *s, int w, int h, double fx, double fy)
{
  double sc = (double)w / s->w > (double)h / s->h ? (double)w / s->w : (double)h / s->h;
  double sw = w / sc, sh = h / sc;
  return img_resample(s, (s->w - sw) * fx, (s->h - sh) * fy, sw, sh, w, h);
}

static void img_over(Img *d, const Img *s, int ox, int oy)
{
  int x, y, c;
  for (y = 0; y < s->h; y++)
    for (x = 0; x < s->w; x++) {
      const uint8_t *p = s->px + ((size_t)y * s->w + x) * 4;
      uint8_t *q;
      if (ox + x < 0 || oy + y < 0 || ox + x >= d->w || oy + y >= d->h || !p[3]) continue;
      q = d->px + ((size_t)(oy + y) * d->w + ox + x) * 4;
      for (c = 0; c < 3; c++) q[c] = (uint8_t)((p[c] * p[3] + q[c] * (255 - p[3])) / 255);
      q[3] = (uint8_t)(p[3] + q[3] * (255 - p[3]) / 255);
    }
}

typedef struct { int lo, hi; } Box;   /* a range of the sample array */
static uint8_t (*qs)[4];
static int qch;
static int cmp_ch(const void *a, const void *b) { return ((const uint8_t *)a)[qch] - ((const uint8_t *)b)[qch]; }

/* median cut over RGBA to n colours */
static int quantize(const Img *im, uint8_t pal[256][4], int n)
{
  int ns = im->w * im->h, step = ns > 65536 ? ns / 65536 : 1, i, nb = 1;
  Box box[256];
  qs = (uint8_t (*)[4])malloc((size_t)(ns / step + 1) * 4);
  if (!qs) return 0;
  for (i = 0, ns = 0; i < im->w * im->h; i += step, ns++) memcpy(qs[ns], im->px + (size_t)i * 4, 4);
  box[0].lo = 0; box[0].hi = ns;
  while (nb < n) {
    int best = -1, bc = 0, br = 0, b, c;
    for (b = 0; b < nb; b++) {
      int mn[4] = { 255, 255, 255, 255 }, mx[4] = { 0, 0, 0, 0 }, k;
      if (box[b].hi - box[b].lo < 2) continue;
      for (k = box[b].lo; k < box[b].hi; k++)
        for (c = 0; c < 4; c++) { if (qs[k][c] < mn[c]) mn[c] = qs[k][c]; if (qs[k][c] > mx[c]) mx[c] = qs[k][c]; }
      for (c = 0; c < 4; c++) if (mx[c] - mn[c] > br) { br = mx[c] - mn[c]; best = b; bc = c; }
    }
    if (best < 0 || br == 0) break;
    qch = bc;
    qsort(qs + box[best].lo, (size_t)(box[best].hi - box[best].lo), 4, cmp_ch);
    box[nb].lo = (box[best].lo + box[best].hi) / 2; box[nb].hi = box[best].hi;
    box[best].hi = box[nb].lo;
    nb++;
  }
  for (i = 0; i < nb; i++) {
    double s[4] = { 0, 0, 0, 0 };
    int k, c, cnt = box[i].hi - box[i].lo;
    for (k = box[i].lo; k < box[i].hi; k++) for (c = 0; c < 4; c++) s[c] += qs[k][c];
    for (c = 0; c < 4; c++) pal[i][c] = (uint8_t)(cnt ? s[c] / cnt + 0.5 : 0);
  }
  free(qs);
  return nb;
}

static uint32_t crc_tab[256];
static uint32_t crc(uint32_t c, const uint8_t *b, size_t n)
{
  size_t i;
  if (!crc_tab[1]) {
    uint32_t k, j, v;
    for (k = 0; k < 256; k++) { v = k; for (j = 0; j < 8; j++) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1; crc_tab[k] = v; }
  }
  c = ~c;
  for (i = 0; i < n; i++) c = crc_tab[(c ^ b[i]) & 255] ^ (c >> 8);
  return ~c;
}

static void chunk(FILE *f, const char *type, const uint8_t *d, uint32_t n)
{
  uint8_t h[8];
  uint32_t c;
  h[0] = n >> 24; h[1] = n >> 16; h[2] = n >> 8; h[3] = n; memcpy(h + 4, type, 4);
  fwrite(h, 1, 8, f);
  if (n) fwrite(d, 1, n, f);
  c = crc(crc(0, h + 4, 4), d, n);
  h[0] = c >> 24; h[1] = c >> 16; h[2] = c >> 8; h[3] = c;
  fwrite(h, 1, 4, f);
}

/* 8-bit palette PNG (tRNS when any colour is not opaque) */
static int write_png8(const char *path, const Img *im)
{
  uint8_t pal[256][4], plte[768], trns[256], ihdr[13], *raw, *z;
  int16_t *cache;
  int n = quantize(im, pal, 256), x, y, k, zl = 0, alpha = 0;
  FILE *f;
  if (!n) return 0;
  raw = (uint8_t *)malloc((size_t)(im->w + 1) * im->h);
  if (!raw) return 0;
  if (!(cache = (int16_t *)malloc(32768 * sizeof *cache))) { free(raw); return 0; }
  memset(cache, 0xff, 32768 * sizeof *cache);   /* opaque colours at 5 bits per channel: nearest entry, -1 unknown */
  for (y = 0; y < im->h; y++) {
    raw[(size_t)y * (im->w + 1)] = 0;
    for (x = 0; x < im->w; x++) {
      const uint8_t *p = im->px + ((size_t)y * im->w + x) * 4;
      int best = 0, bd = 1 << 30, key = p[3] == 255 ? (p[0] >> 3) << 10 | (p[1] >> 3) << 5 | p[2] >> 3 : -1;
      if (key >= 0 && cache[key] >= 0) { raw[(size_t)y * (im->w + 1) + 1 + x] = (uint8_t)cache[key]; continue; }
      for (k = 0; k < n; k++) {
        int d0 = p[0] - pal[k][0], d1 = p[1] - pal[k][1], d2 = p[2] - pal[k][2], d3 = p[3] - pal[k][3];
        int d = d0 * d0 + d1 * d1 + d2 * d2 + d3 * d3 * 2;
        if (d < bd) { bd = d; best = k; }
      }
      if (key >= 0) cache[key] = (int16_t)best;
      raw[(size_t)y * (im->w + 1) + 1 + x] = (uint8_t)best;
    }
  }
  free(cache);
  z = stbi_zlib_compress(raw, (im->w + 1) * im->h, &zl, 8);
  free(raw);
  if (!z) return 0;
  for (k = 0; k < n; k++) { plte[k * 3] = pal[k][0]; plte[k * 3 + 1] = pal[k][1]; plte[k * 3 + 2] = pal[k][2]; trns[k] = pal[k][3];
                            if (pal[k][3] != 255) alpha = 1; }
  ihdr[0] = im->w >> 24; ihdr[1] = im->w >> 16; ihdr[2] = im->w >> 8; ihdr[3] = im->w;
  ihdr[4] = im->h >> 24; ihdr[5] = im->h >> 16; ihdr[6] = im->h >> 8; ihdr[7] = im->h;
  ihdr[8] = 8; ihdr[9] = 3; ihdr[10] = ihdr[11] = ihdr[12] = 0;
  mkdirs(path);
  if (!(f = fopen(path, "wb"))) { kv_log("setup: [storage] cannot write %s", path); free(z); return 0; }
  fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
  chunk(f, "IHDR", ihdr, 13);
  chunk(f, "PLTE", plte, (uint32_t)n * 3);
  if (alpha) chunk(f, "tRNS", trns, (uint32_t)n);
  chunk(f, "IDAT", z, (uint32_t)zl);
  chunk(f, "IEND", NULL, 0);
  free(z);
  return fclose(f) == 0;
}

#ifdef __vita__
#define KV_APP_DIR "app0:"
#else
#define KV_APP_DIR "build/vita-tester/"   /* PC test: the built Vita app (param.sfo there, not in sce_sys) */
#endif

static int copy_file(const char *from, const char *to)
{
  FILE *f = fopen(from, "rb");
  uint8_t *b;
  long n;
  int ok;
  if (!f) { kv_log("setup: [storage] cannot read %s", from); return 0; }
  fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
  b = (uint8_t *)malloc(n > 0 ? (size_t)n : 1);
  ok = b && fread(b, 1, (size_t)n, f) == (size_t)n;
  fclose(f);
  ok = ok && write_out(to, b, (size_t)n, NULL, 0);
  free(b);
  return ok;
}

/* a stored (uncompressed) zip of the files in APP named by NAMES: a VPK the player installs with VitaShell */
static int write_vpk(const char *vpk, const char *app, const char *const *names, int n)
{
  FILE *o;
  uint8_t cd[8192];
  size_t cdl = 0;
  uint32_t off = 0;
  int i, ok = 1;
  char tmp[400];
  snprintf(tmp, sizeof tmp, "%s.part", vpk);
  if (!(o = fopen(tmp, "wb"))) return 0;
#define LE16(p, v) ((p)[0] = (uint8_t)(v), (p)[1] = (uint8_t)((v) >> 8))
#define LE32(p, v) (LE16(p, v), LE16((p) + 2, (v) >> 16))
  for (i = 0; i < n && ok; i++) {
    char p[400];
    FILE *f;
    uint8_t *b, h[30], *c = cd + cdl;
    long len;
    uint32_t cr;
    size_t nl = strlen(names[i]);
    snprintf(p, sizeof p, "%s/%s", app, names[i]);
    if (!(f = fopen(p, "rb"))) { kv_log("setup: [storage] cannot read %s", p); ok = 0; break; }
    fseek(f, 0, SEEK_END); len = ftell(f); fseek(f, 0, SEEK_SET);
    b = (uint8_t *)malloc(len > 0 ? (size_t)len : 1);
    ok = b && fread(b, 1, (size_t)len, f) == (size_t)len;
    fclose(f);
    if (!ok || cdl + 46 + nl > sizeof cd) { free(b); ok = 0; break; }
    cr = crc(0, b, (size_t)len);
    memset(h, 0, sizeof h);
    LE32(h, 0x04034b50u); LE16(h + 4, 10); LE32(h + 14, cr); LE32(h + 18, (uint32_t)len); LE32(h + 22, (uint32_t)len);
    LE16(h + 26, nl); LE16(h + 12, 0x21); LE16(c + 14, 0x21);   /* date 1980-01-01 */
    memset(c, 0, 46);
    LE32(c, 0x02014b50u); LE16(c + 4, 10); LE16(c + 6, 10); LE32(c + 16, cr); LE32(c + 20, (uint32_t)len);
    LE32(c + 24, (uint32_t)len); LE16(c + 28, nl); LE32(c + 42, off);
    memcpy(c + 46, names[i], nl);
    cdl += 46 + nl;
    ok = fwrite(h, 1, 30, o) == 30 && fwrite(names[i], 1, nl, o) == nl && fwrite(b, 1, (size_t)len, o) == (size_t)len;
    off += 30 + (uint32_t)nl + (uint32_t)len;
    free(b);
  }
  if (ok) {
    uint8_t e[22];
    memset(e, 0, sizeof e);
    LE32(e, 0x06054b50u); LE16(e + 8, n); LE16(e + 10, n); LE32(e + 12, (uint32_t)cdl); LE32(e + 16, off);
    ok = fwrite(cd, 1, cdl, o) == cdl && fwrite(e, 1, 22, o) == 22;
  }
#undef LE32
#undef LE16
  ok = fclose(o) == 0 && ok;
  remove(vpk);
  if (ok) ok = rename(tmp, vpk) == 0;
  else remove(tmp);
  return ok;
}

/* writes into DIR (an app's sce_sys); 1 if all four images were written */
static int livearea_from_copy(const char *dir)
{
  Img atlas, atlas2, bgsrc, logo;
  char p[600];
  int ok = 0, x, y, x0 = 580, y0 = 512, x1 = 0, y1 = 0;
  /* the menu background and the logo live in the Full HD menu atlas (two pages), which the setup does not copy:
     read them from the exe. Same composition as tools/livearea_personal.py. */
  uint8_t *b = NULL;
  int c;
  atlas.px = atlas2.px = NULL;
  if (S.atlas_job.name && (b = read_entry(&S.atlas_job)))
    atlas.px = stbi_load_from_memory(b, (int)S.atlas_job.usize, &atlas.w, &atlas.h, &c, 4);
  free(b); b = NULL;
  if (S.logo_job.name && (b = read_entry(&S.logo_job)))
    atlas2.px = stbi_load_from_memory(b, (int)S.logo_job.usize, &atlas2.w, &atlas2.h, &c, 4);
  free(b);
  if (!atlas.px || !atlas2.px || atlas.w < 2048 || atlas.h < 2048 || atlas2.w < 580 || atlas2.h < 512) {
    kv_log("setup: LiveArea: art not found in the copy (menu atlas %d, logo page %d)", atlas.px != NULL, atlas2.px != NULL);
    stbi_image_free(atlas.px); stbi_image_free(atlas2.px);
    return 0;
  }
  bgsrc = img_resample(&atlas, 6, 6, 1912, 1070, 1912, 1070);
  stbi_image_free(atlas.px);
  /* the logo: the menu's hanging sign (settled frame, top-left of page 2), cut below its chains */
  for (y = 125; y < 512; y++)
    for (x = 0; x < 580; x++)
      if (atlas2.px[((size_t)y * atlas2.w + x) * 4 + 3]) { if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
  logo = img_resample(&atlas2, x0, y0, x1 - x0 + 1, y1 - y0 + 1, x1 - x0 + 1, y1 - y0 + 1);
  stbi_image_free(atlas2.px);
  {
    /* src 0: the whole background, 1: its left part (sky and castle) for the round icon. The logo is fitted inside
       max_w x max_h: the gate's rounded frame covers the startup image's outer pixels, the bubble is a circle. */
    struct { const char *file; int src, w, h, max_w, max_h, lx, ly; double fx, fy; } outs[4] = {
      { "livearea/contents/bg.png", 0, 840, 500, 840, 190, 420, 120, 0.45, 0.5 },
      { "livearea/contents/startup.png", 0, 280, 158, 236, 120, 140, 80, 0.5, 0.45 },
      { "pic0.png", 0, 960, 544, 960, 230, 480, 150, 0.5, 0.5 },
      { "icon0.png", 1, 128, 128, 112, 84, 64, 66, 0.3, 0.35 } };
    Img left = img_resample(&bgsrc, 0, 0, 1100, 1070, 1100, 1070);
    int k;
    ok = 1;
    for (k = 0; k < 4; k++) {
      Img bg = img_cover(outs[k].src ? &left : &bgsrc, outs[k].w, outs[k].h, outs[k].fx, outs[k].fy);
      double s = (double)outs[k].max_w / logo.w;
      if ((double)outs[k].max_h / logo.h < s) s = (double)outs[k].max_h / logo.h;
      int lw = (int)(logo.w * s + 0.5), lh = (int)(logo.h * s + 0.5);
      Img lg = img_resample(&logo, 0, 0, logo.w, logo.h, lw, lh);
      img_over(&bg, &lg, outs[k].lx - lw / 2, outs[k].ly - lh / 2);
      snprintf(p, sizeof p, "%s/%s", dir, outs[k].file);
      ok = write_png8(p, &bg) && ok;
      free(bg.px); free(lg.px);
    }
    free(left.px);
  }
  free(bgsrc.px); free(logo.px);
  if (ok) {
    static const char TPL[] =
      "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<livearea style=\"psmobile\" format-ver=\"01.00\" content-rev=\"3\">\n"
      "  <livearea-background>\n    <image>bg.png</image>\n  </livearea-background>\n"
      "  <gate>\n    <startup-image>startup.png</startup-image>\n  </gate>\n</livearea>\n";
    snprintf(p, sizeof p, "%s/livearea/contents/template.xml", dir);
    ok = write_out(p, TPL, sizeof TPL - 1, NULL, 0);
  }
  kv_log("setup: LiveArea art from the player's copy %s %s", ok ? "written to" : "could NOT be written to", dir);
  return ok;
}

/* ------------------------------------------------------------------ entry */
/* 1: the game folder is ready (data.txt written), 0: not (the caller exits) */
int kv_setup_run(const char *root)
{
  pthread_t th[8];
  int nt, i, cores, livearea_ok = 0;
  double t0, need = 0;
  long long freeb;
  char line[160];
  memset(&S, 0, sizeof S);
  pthread_mutex_init(&S.mu, NULL);
  snprintf(S.root, sizeof S.root, "%s", root);
  snprintf(S.exe, sizeof S.exe, "%s/%s", root, EXE_NAME);
  snprintf(S.out, sizeof S.out, "%s/game", root);
  kv_plat_set_mode(960, 544, 1, 1, 0, 0);
  /* wait for the exe */
  while (file_size(S.exe) < 0) {
    frame_begin();
    para(160, 3, "COPY YOUR OWN KINGDOM RUSH.EXE (THE GOG OR STEAM DESKTOP GAME) TO|UX0:DATA/KINGDOMRUSH/", 0.95f, 0.90f, 0.85f);
    para(330, 2, "THIS PORT CONTAINS NO GAME DATA. YOU NEED A COPY YOU OWN.|SEE THE README FOR THE STEPS.", 0.70f, 0.65f, 0.60f);
    text_center(470, 2, "WAITING FOR THE FILE... PRESS START TO EXIT", 0.70f, 0.65f, 0.60f);
    frame_end();
#ifndef __vita__
    kv_log("setup: no %s", S.exe);
    return 0;
#endif
    if (buttons() & 4) return 0;
    kv_sleep(0.5);
  }
  frame_begin();
  text_center(240, 3, "READING THE EXE...", 0.95f, 0.90f, 0.85f);
  frame_end();
  if (!open_exe() || !check_version()) { show_error(S.err); return 0; }
  kv_log("setup: %s, Kingdom Rush desktop %s, %d files to write", S.exe, S.version, S.njobs);
  /* free space: what is not written yet, plus 32 MB */
  for (i = 0; i < S.njobs; i++) {
    char out[700];
    const Job *j = &S.jobs[i];
    snprintf(out, sizeof out, "%s/%s", S.out, j->name);
    if (file_size(out) > 0) continue;
    need += j->kind == K_DXT ? j->usize * 1.7 : j->kind == K_MUSIC ? j->usize * 0.7 : j->usize;
  }
  need += 32.0 * 1024 * 1024;
  freeb = free_space();
  if (freeb < 0) kv_log("setup: [storage] free space on ux0: unknown (no check); needs %.0f MB", need / 1048576);
  else kv_log("setup: needs %.0f MB, %.0f MB free on ux0:", need / 1048576, freeb / 1048576.0);
  if (freeb >= 0 && (double)freeb < need) {
    snprintf(line, sizeof line, "NOT ENOUGH SPACE: THE SETUP NEEDS %.0f MB FREE, THERE ARE %.0f MB.|FREE SOME SPACE AND START AGAIN.",
             need / 1048576, freeb / 1048576.0);
    show_error(line);
    return 0;
  }
  for (i = 0; i < S.njobs; i++) S.total_cost += S.jobs[i].cost;
  cores = kv_plat_cpu_count();
  nt = cores >= 4 ? 4 : cores >= 2 ? cores : 2;
  t0 = kv_time();
  {
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 1024 * 1024);   /* the AAC encoder and stb_vorbis use some stack */
    for (i = 0; i < nt; i++) pthread_create(&th[i], &at, worker, NULL);
    pthread_attr_destroy(&at);
  }
  for (;;) {
    int done, n = S.njobs, fin;
    double p, el = kv_time() - t0, left;
    pthread_mutex_lock(&S.mu);
    done = S.done; p = S.total_cost > 0 ? S.done_cost / S.total_cost : 1;
    pthread_mutex_unlock(&S.mu);
    fin = done >= n || S.err[0];
    left = p > 0.03 ? el * (1 - p) / p : -1;
    frame_begin();
    if (S.untested == 2) {
      snprintf(line, sizeof line, "EXPERIMENTAL: VERSION %s IS UNTESTED AND MAY NOT WORK (TESTED: %s)", S.version, SUPPORTED[0]);
      text_center(140, 2, line, 1.0f, 0.55f, 0.35f);
    } else if (S.untested) {
      snprintf(line, sizeof line, "UNTESTED VERSION %s (TESTED: %s): PLEASE REPORT HOW IT RUNS", S.version, SUPPORTED[0]);
      text_center(140, 2, line, 1.0f, 0.75f, 0.35f);
    } else {
      snprintf(line, sizeof line, "KINGDOM RUSH DESKTOP %s FOUND", S.version);
      text_center(140, 2, line, 0.70f, 0.65f, 0.60f);
    }
    text_center(190, 3, "CONVERTING THE GAME FOR THE VITA", 0.95f, 0.90f, 0.85f);
    rect(130, 260, 700, 40, 0.25f, 0.20f, 0.17f);
    rect(134, 264, 692 * (float)p, 32, 0.80f, 0.60f, 0.22f);
    snprintf(line, sizeof line, "%d%%   %d / %d FILES", (int)(p * 100), done, n);
    text_center(320, 2, line, 0.95f, 0.90f, 0.85f);
    if (left >= 0) {
      snprintf(line, sizeof line, "ABOUT %d:%02d LEFT", (int)left / 60, (int)left % 60);
      text_center(350, 2, line, 0.70f, 0.65f, 0.60f);
    }
    snprintf(line, sizeof line, "USING %d CPU CORES. IF THIS IS INTERRUPTED, START AGAIN:", nt);
    text_center(420, 2, line, 0.55f, 0.50f, 0.45f);
    text_center(445, 2, "IT CARRIES ON WHERE IT STOPPED.", 0.55f, 0.50f, 0.45f);
    frame_end();
    if (fin) break;
    kv_sleep(0.1);
  }
  for (i = 0; i < nt; i++) pthread_join(th[i], NULL);
  kv_log("setup: %d files in %.1f s on %d threads (%d already done, %d failed)", S.done, kv_time() - t0, nt, S.skipped,
         S.failed);
  if (S.err[0]) { show_error(S.err); return 0; }
  {   /* the app's LiveArea art from the player's own copy (the VPK ships none). A homebrew app cannot write its own
       * ux0:app/<id>/sce_sys (refused even unsafe, Vita 2026-12-10), so the setup builds a complete app folder in its
       * data folder: this app's eboot.bin and param.sfo plus the art. The player installs it with VitaShell
       * (Triangle > Install folder), which replaces this app with the same one showing the game's icon and LiveArea. */
    char dir[340], app[300], p[360];
    FILE *f = fopen(KV_APP_DIR "sce_sys/icon0.png", "rb");
    if (f) { fclose(f); kv_log("setup: LiveArea art already installed"); }
    else {
      snprintf(app, sizeof app, "%s/livearea_app", S.root);
      snprintf(dir, sizeof dir, "%s/sce_sys", app);
      frame_begin();
      text_center(240, 3, "MAKING THE LIVEAREA ART FROM YOUR COPY...", 0.95f, 0.90f, 0.85f);
      frame_end();
      t0 = kv_time();
      livearea_ok = livearea_from_copy(dir);
      snprintf(p, sizeof p, "%s/eboot.bin", app);
      livearea_ok = livearea_ok && copy_file(KV_APP_DIR "eboot.bin", p);
      snprintf(p, sizeof p, "%s/sce_sys/param.sfo", app);
      livearea_ok = livearea_ok && copy_file(KV_APP_DIR "sce_sys/param.sfo", p);
      {
        static const char *const NAMES[] = { "sce_sys/param.sfo", "eboot.bin", "sce_sys/icon0.png", "sce_sys/pic0.png",
          "sce_sys/livearea/contents/bg.png", "sce_sys/livearea/contents/startup.png",
          "sce_sys/livearea/contents/template.xml" };
        int k;
        snprintf(p, sizeof p, "%s/KingdomRushVita_icon.vpk", S.root);
        livearea_ok = livearea_ok && write_vpk(p, app, NAMES, 7);
        for (k = 0; k < 7; k++) { char q[400]; snprintf(q, sizeof q, "%s/%s", app, NAMES[k]); remove(q); }
      }
      kv_log("setup: %s/KingdomRushVita_icon.vpk (this app + LiveArea art from the player's copy) %s (%.1f s)", S.root,
             livearea_ok ? "ready" : "NOT made", kv_time() - t0);
    }
  }
  {   /* settings seed (960x544, 30 FPS, the "ipad" images), if the player has none yet */
    static const char SEED[] =
      "local obj1 = {\n\t[\"fps\"] = 30;\n\t[\"fullscreen\"] = true;\n\t[\"height\"] = 544;\n\t[\"highdpi\"] = false;\n"
      "\t[\"large_pointer\"] = false;\n\t[\"locale\"] = \"en\";\n\t[\"msaa\"] = 0;\n\t[\"pause_on_switch\"] = false;\n"
      "\t[\"texture_size\"] = \"ipad\";\n\t[\"volume_fx\"] = 1;\n\t[\"volume_music\"] = 0.5;\n\t[\"vsync\"] = true;\n"
      "\t[\"width\"] = 960;\n}\nreturn obj1\n";
    char p[600];
    snprintf(p, sizeof p, "%s/save/kingdom_rush/settings.lua", S.root);
    if (file_size(p) < 0) write_out(p, SEED, sizeof SEED - 1, NULL, 0);
    snprintf(p, sizeof p, "%s/data.txt", S.root);
    if (!write_out(p, "game\n", 5, NULL, 0)) { show_error("COULD NOT WRITE DATA.TXT"); return 0; }
  }
#ifdef __vita__
  sceIoClose(S.fd);
#else
  close(S.fd);
#endif
  {   /* offer to delete the exe (the game no longer reads it) */
    long long ex = file_size(S.exe);
    int ask = 1;
#ifndef __vita__
    ask = 0;
    if (getenv("KV_SETUP_DELETE_EXE")) { remove(S.exe); kv_log("setup: exe deleted (KV_SETUP_DELETE_EXE)"); }
#endif
    while (ask) {
      int b;
      frame_begin();
      text_center(170, 3, "SETUP COMPLETE", 0.55f, 0.90f, 0.45f);
      snprintf(line, sizeof line, "DELETE KINGDOM RUSH.EXE FROM THE VITA TO FREE %.0f MB?", ex / 1048576.0);
      text_center(260, 2, line, 0.95f, 0.90f, 0.85f);
      text_center(290, 2, "THE GAME DOES NOT NEED IT ANY MORE. YOUR PC COPY IS NOT TOUCHED.", 0.70f, 0.65f, 0.60f);
      text_center(370, 3, "CROSS: DELETE     CIRCLE: KEEP", 0.95f, 0.80f, 0.40f);
      if (livearea_ok) {
        char l[200];
        /* The Vita takes in an app's LiveArea only on a fresh install, never on an update (owner's Vita, 2026-12-10) */
        /* at scale 2 a line holds at most 80 characters: keep each under ~75 so nothing runs off the screen */
        text_center(420, 2, "OPTIONAL, FOR THE GAME'S OWN ICON AND LIVEAREA:", 0.55f, 0.50f, 0.45f);
        text_center(443, 2, "DELETE THIS APP'S BUBBLE, THEN INSTALL WITH VITASHELL", 0.55f, 0.50f, 0.45f);
        snprintf(l, sizeof l, "%s/KINGDOMRUSHVITA_ICON.VPK", S.root);
        text_center(466, 2, l, 0.55f, 0.50f, 0.45f);
        text_center(489, 2, "(YOUR SAVES AND THE CONVERTED GAME ARE KEPT.)", 0.55f, 0.50f, 0.45f);
      }
      frame_end();
      b = buttons();
      if (b & 1) { remove(S.exe); kv_log("setup: exe deleted (the player chose to)"); break; }
      if (b & 2) { kv_log("setup: exe kept"); break; }
      kv_sleep(0.05);
    }
  }
  for (i = 0; i < S.njobs; i++) free(S.jobs[i].name);
  free(S.jobs);
  return 1;
}
