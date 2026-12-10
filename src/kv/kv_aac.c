/* AAC music for the Vita: "KVAA" files (tools/mkaac.sh: a 24-byte header + an ADTS AAC-LC stream) decoded by the
 * Vita's hardware audio decoder (SceAudiodec), so streamed music costs next to no CPU (the project's audio budget is
 * 1 ms per frame; Vorbis on the CPU cost 1.4-2.6 ms on the menu, 2026-12-09).
 * Header (little endian u32): "KVAA", version 1, total frames, priming frames (encoder delay, skipped), rate, channels.
 * The PC build cannot decode these (no AAC decoder there): kv_aac_open fails and the source stays silent. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "kv.h"
#include "kv_aac.h"

#define KVAA_HEADER 24

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

int kv_aac_is_kvaa(const uint8_t *b, size_t len) { return len >= KVAA_HEADER && memcmp(b, "KVAA", 4) == 0 && rd32(b + 4) == 1; }

#ifdef __vita__
#include <malloc.h>
#include <psp2/audiodec.h>
#include <psp2/sysmodule.h>
#include <psp2/kernel/threadmgr.h>

struct KvAac {
  const uint8_t *es, *es_end, *pos;   /* ADTS frames (borrowed: the caller keeps the file bytes alive) */
  long total, priming, done;          /* frames: in the file, to skip at the start, handed out so far */
  long skip;                          /* frames still to drop (priming, or after a seek) */
  int ch, rate, open;
  SceAudiodecCtrl ctrl;
  SceAudiodecInfo info;
  uint8_t *esbuf;
  int16_t *pcm;
  int pcm_len, pcm_pos;               /* frames in pcm, next to hand out */
};

static int lib_state;   /* 0 not tried, 1 up, -1 failed */
static SceKernelLwMutexWork lib_mu;

static int lib_init(void)
{
  static int mu_ok;
  if (!mu_ok) { sceKernelCreateLwMutex(&lib_mu, "kv_aac", 0, 0, NULL); mu_ok = 1; }
  sceKernelLockLwMutex(&lib_mu, 1, NULL);
  if (lib_state == 0) {
    SceAudiodecInitParam ip;
    int rc;
    sceSysmoduleLoadModule(SCE_SYSMODULE_AUDIOCODEC);   /* may already be loaded; harmless */
    memset(&ip, 0, sizeof ip);
    ip.aac.size = sizeof ip.aac;
    ip.aac.totalStreams = 8;
    rc = sceAudiodecInitLibrary(SCE_AUDIODEC_TYPE_AAC, &ip);
    lib_state = (rc >= 0 || rc == (int)SCE_AUDIODEC_ERROR_ALREADY_INITIALIZED) ? 1 : -1;
    if (lib_state < 0) kv_log("[CPU-bound] audio: hardware AAC decoder unavailable (sceAudiodecInitLibrary 0x%08x): music stays silent", rc);
    else kv_log("audio: hardware AAC decoder ready (SceAudiodec, up to 8 streams)");
  }
  sceKernelUnlockLwMutex(&lib_mu, 1);
  return lib_state > 0;
}

static int adts_len(const uint8_t *p, const uint8_t *end)
{
  int n;
  if (end - p < 7 || p[0] != 0xFF || (p[1] & 0xF6) != 0xF0) return 0;
  n = ((p[3] & 3) << 11) | (p[4] << 3) | (p[5] >> 5);
  return (n >= 7 && n <= end - p && n <= SCE_AUDIODEC_AAC_MAX_ES_SIZE) ? n : 0;
}

static int dec_open(KvAac *a)
{
  int rc;
  memset(&a->ctrl, 0, sizeof a->ctrl);
  memset(&a->info, 0, sizeof a->info);
  a->info.aac.size = sizeof a->info.aac;
  a->info.aac.isAdts = 1;
  a->info.aac.ch = (SceUInt32)a->ch;
  a->info.aac.samplingRate = (SceUInt32)a->rate;
  a->info.aac.isSbr = 0;
  a->ctrl.size = sizeof a->ctrl;
  a->ctrl.wordLength = SCE_AUDIODEC_WORD_LENGTH_16BITS;
  a->ctrl.pInfo = &a->info;
  rc = sceAudiodecCreateDecoder(&a->ctrl, SCE_AUDIODEC_TYPE_AAC);
  if (rc < 0) {
    kv_log("%saudio: AAC decoder could not be created (0x%08x)", rc == (int)SCE_AUDIODEC_ERROR_ALL_HANDLES_IN_USE ?
           "[CPU-bound] all 8 hardware AAC streams in use: " : "[CPU-bound] ", rc);
    return 0;
  }
  a->open = 1;
  return 1;
}

KvAac *kv_aac_open(const uint8_t *b, size_t len, int *channels, int *rate, long *frames, char *err, size_t errlen)
{
  KvAac *a;
  if (!kv_aac_is_kvaa(b, len)) { snprintf(err, errlen, "not a KVAA file"); return NULL; }
  if (!lib_init()) { snprintf(err, errlen, "hardware AAC decoder unavailable"); return NULL; }
  a = (KvAac *)calloc(1, sizeof *a);
  if (!a) { snprintf(err, errlen, "[RAM-bound] out of memory"); return NULL; }
  a->total = rd32(b + 8); a->priming = rd32(b + 12); a->rate = (int)rd32(b + 16); a->ch = (int)rd32(b + 20);
  a->es = a->pos = b + KVAA_HEADER; a->es_end = b + len;
  a->skip = a->priming;
  a->esbuf = (uint8_t *)memalign(SCE_AUDIODEC_ALIGNMENT_SIZE, SCE_AUDIODEC_ROUND_UP(SCE_AUDIODEC_AAC_MAX_ES_SIZE));
  a->pcm = (int16_t *)memalign(SCE_AUDIODEC_ALIGNMENT_SIZE, SCE_AUDIODEC_ROUND_UP(SCE_AUDIODEC_AAC_MAX_SAMPLES * 2 * sizeof(int16_t)));
  if (!a->esbuf || !a->pcm || a->ch < 1 || a->ch > 2) {
    snprintf(err, errlen, a->esbuf && a->pcm ? "unsupported channel count %d" : "[RAM-bound] out of memory", a->ch);
    kv_aac_close(a);
    return NULL;
  }
  *channels = a->ch; *rate = a->rate; *frames = a->total;
  return a;   /* the hardware decoder is created on the first read: handles are few (8), sources can be many */
}

/* decode the next ADTS frame into pcm (stereo); 0 at the end of the stream */
static int next_frame(KvAac *a)
{
  int n = adts_len(a->pos, a->es_end), rc, got, i;
  if (!n) return 0;
  if (!a->open && !dec_open(a)) return 0;
  memcpy(a->esbuf, a->pos, (size_t)n);
  a->pos += n;
  a->ctrl.pEs = a->esbuf;
  a->ctrl.pPcm = a->pcm;
  rc = sceAudiodecDecode(&a->ctrl);
  if (rc < 0) { kv_log("[CPU-bound] audio: AAC frame decode failed (0x%08x), frame skipped", rc); a->pcm_len = 0; a->pcm_pos = 0; return 1; }
  got = (int)(a->ctrl.outputPcmSize / (sizeof(int16_t) * (unsigned)a->ch));
  if (a->ch == 1)   /* mono -> stereo, in place from the back */
    for (i = got - 1; i >= 0; i--) { a->pcm[i * 2 + 1] = a->pcm[i]; a->pcm[i * 2] = a->pcm[i]; }
  a->pcm_len = got; a->pcm_pos = 0;
  return 1;
}

int kv_aac_read(KvAac *a, int16_t *out, int max_frames)
{
  int n = 0;
  while (n < max_frames && a->done < a->total) {
    int take;
    if (a->pcm_pos >= a->pcm_len && !next_frame(a)) break;
    if (a->skip > 0) {   /* encoder delay (and seek remainder) */
      int d = (int)(a->skip < a->pcm_len - a->pcm_pos ? a->skip : a->pcm_len - a->pcm_pos);
      a->pcm_pos += d; a->skip -= d;
      continue;
    }
    take = a->pcm_len - a->pcm_pos;
    if (take > max_frames - n) take = max_frames - n;
    if (take > a->total - a->done) take = (int)(a->total - a->done);
    memcpy(out + n * 2, a->pcm + a->pcm_pos * 2, (size_t)take * 2 * sizeof(int16_t));
    a->pcm_pos += take; n += take; a->done += take;
  }
  return n;
}

void kv_aac_seek(KvAac *a, long frame)
{
  long skip_frames;
  if (frame < 0) frame = 0;
  if (frame > a->total) frame = a->total;
  if (a->open) { sceAudiodecDeleteDecoder(&a->ctrl); a->open = 0; }   /* fresh decoder state */
  a->pos = a->es;
  skip_frames = (frame + a->priming) / 1024;   /* AAC-LC: 1024 samples per ADTS frame */
  if (skip_frames > 0) skip_frames--;          /* decode one frame before the target to prime the overlap */
  {
    long passed = 0;   /* samples jumped over */
    while (skip_frames-- > 0) { int n = adts_len(a->pos, a->es_end); if (!n) break; a->pos += n; passed += 1024; }
    a->skip = frame + a->priming - passed;
  }
  a->done = frame;
  a->pcm_len = a->pcm_pos = 0;
}

void kv_aac_close(KvAac *a)
{
  if (!a) return;
  if (a->open) sceAudiodecDeleteDecoder(&a->ctrl);
  free(a->esbuf);
  free(a->pcm);
  free(a);
}

#else   /* PC: no AAC decoder */
KvAac *kv_aac_open(const uint8_t *b, size_t len, int *channels, int *rate, long *frames, char *err, size_t errlen)
{
  (void)b; (void)len; (void)channels; (void)rate; (void)frames;
  snprintf(err, errlen, "KVAA (AAC) audio is Vita data: the PC build has no AAC decoder, use the original game folder");
  return NULL;
}
int kv_aac_read(KvAac *a, int16_t *out, int max_frames) { (void)a; (void)out; (void)max_frames; return 0; }
void kv_aac_seek(KvAac *a, long frame) { (void)a; (void)frame; }
void kv_aac_close(KvAac *a) { (void)a; }
#endif
