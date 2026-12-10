/* love.audio + love.sound: OGG Vorbis through stb_vorbis (and on the Vita, KVAA music through the hardware AAC
 * decoder: kv_aac.c), a small software mixer (44.1 kHz stereo s16) pulled by the platform's audio thread.
 * "static" sources share fully decoded PCM; "stream" sources decode as they play.
 * Mixing works in blocks: a source at its own rate (pitch 1, 44.1 kHz: nearly all of them) is added a block at a
 * time (NEON on the Vita); only pitched or other-rate sources go sample by sample. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <pthread.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

#include "kv.h"
#include "kv_plat.h"
#include "kv_aac.h"

#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#include "stb_vorbis.c"
#undef L   /* stb_vorbis leaves these channel macros defined; they clash with lua_State *L */
#undef C
#undef R

#define DEV_RATE 44100
#define MAX_PLAYING 64
#define CHUNK 4096

char *kv_fs_arg_bytes(lua_State *L, int idx, size_t *len, char *name, size_t namelen);

/* ------------------------------------------------------------------ SoundData (PCM s16 interleaved) */
typedef struct { KvObj o; int16_t *pcm; long frames; int channels, rate; } SoundData;
static void sounddata_destroy(KvObj *o) { SoundData *s = (SoundData *)o; free(s->pcm); free(s); }

static SoundData *sounddata_decode(const unsigned char *bytes, size_t len, char *err, size_t errlen)
{
  int ch = 0, rate = 0;
  short *out = NULL;
  int frames;
  SoundData *s;
  if (kv_aac_is_kvaa(bytes, len)) {   /* KVAA as a static sound: decode it all with the hardware decoder */
    long total;
    KvAac *a = kv_aac_open(bytes, len, &ch, &rate, &total, err, errlen);
    if (!a) return NULL;
    out = (short *)malloc((size_t)total * 2 * sizeof(short));
    if (!out) { kv_aac_close(a); snprintf(err, errlen, "[RAM-bound] out of memory for %ld frames of audio", total); return NULL; }
    frames = kv_aac_read(a, out, (int)total);
    kv_aac_close(a);
    ch = 2;   /* kv_aac_read hands out stereo */
  } else
    frames = stb_vorbis_decode_memory(bytes, (int)len, &ch, &rate, &out);
  if (frames < 0 || !out) { snprintf(err, errlen, "Could not decode audio (not Ogg Vorbis?)"); return NULL; }
  s = (SoundData *)calloc(1, sizeof *s);
  kv_obj_init(&s->o, KV_T_SOUNDDATA, sounddata_destroy);
  s->pcm = out; s->frames = frames; s->channels = ch; s->rate = rate;
  return s;
}

/* ------------------------------------------------------------------ Source */
enum { ST_STOPPED, ST_PLAYING, ST_PAUSED };
typedef struct {
  KvObj o;
  int is_stream;
  SoundData *sd;                 /* static */
  unsigned char *file; size_t file_len;   /* stream: the compressed bytes (shared by clones via copy) */
  stb_vorbis *vorb;
  KvAac *aac;                    /* stream: KVAA music (Vita hardware decoder) instead of Vorbis */
  int16_t chunk[CHUNK * 2];      /* stream: the streamer thread's decode buffer */
  long chunk_base, chunk_len;    /* frames */
  /* stream ring (stereo frames), filled ahead by the streamer thread, read by the mixer: the mixer never decodes.
     wr/rd count frames (wr written by the streamer, rd by the mixer). A seek/stop asks for a new start (req_frame,
     gen++); the streamer rebuilds the ring and sets ring_gen = gen; until then the mixer plays nothing of it. */
  int16_t *ring;
  volatile uint32_t wr, rd;
  volatile int eof, gen, ring_gen;
  long req_frame, ring_start;
  double frac;
  int channels, rate;
  long total_frames;
  double pos;                    /* in source frames */
  float volume, pitch, vmin, vmax;
  int looping, state;
  char name[128];
} Source;

static Source *playing[MAX_PLAYING];
static int nplaying;
static float master = 1.0f;
static int audio_ok;

#define RING 16384               /* frames per stream ring: 370 ms ahead */
#define MAX_STREAMS 64
static Source *streams[MAX_STREAMS];   /* every live stream source (the streamer's work list) */
static int nstreams;
static pthread_mutex_t st_mu = PTHREAD_MUTEX_INITIALIZER;
static volatile int streamer_run;
static pthread_t streamer_th;
/* statistics for the platform's audio log line (kv_audio_stats) */
static volatile uint64_t st_cpu_us;     /* streamer CPU time */
static volatile uint32_t st_underruns;  /* mixer found a playing stream's ring empty */

static void source_destroy(KvObj *o)
{
  Source *s = (Source *)o;
  int i;
  if (s->is_stream) {
    pthread_mutex_lock(&st_mu);   /* the streamer only works on sources it holds a reference to */
    for (i = 0; i < nstreams; i++) if (streams[i] == s) { streams[i] = streams[--nstreams]; break; }
    pthread_mutex_unlock(&st_mu);
  }
  if (s->vorb) stb_vorbis_close(s->vorb);
  kv_aac_close(s->aac);
  free(s->ring);
  free(s->file);
  kv_obj_release(&s->sd->o);
  free(s);
}

/* ---- streamer side (its own thread): decoding, never under the mixer's lock */
static void dec_seek(Source *s, long frame)
{
  if (frame < 0) frame = 0;
  if (s->aac) kv_aac_seek(s->aac, frame);
  else if (s->vorb) stb_vorbis_seek(s->vorb, (unsigned int)frame);
}

static int dec_read(Source *s, int16_t *out, int frames)
{
  if (s->aac) return kv_aac_read(s->aac, out, frames);
  if (s->vorb) return stb_vorbis_get_samples_short_interleaved(s->vorb, 2, out, frames * 2);
  return 0;
}

static void stream_service(Source *s)
{
  int g = s->gen, loops = 0;
  if (s->ring_gen != g) {   /* a seek / stop / first play: start the ring again */
    long f = s->req_frame;
    dec_seek(s, f);
    kv_plat_audio_lock();
    s->wr = s->rd = 0; s->eof = 0; s->ring_start = f; s->frac = 0;
    if (s->gen == g) s->ring_gen = g;   /* else another request came meanwhile: next round */
    kv_plat_audio_unlock();
    if (s->ring_gen != g) return;
  }
  if (s->state == ST_STOPPED) return;
  while (!s->eof && RING - (s->wr - s->rd) >= CHUNK) {
    int got = dec_read(s, s->chunk, CHUNK), first;
    if (got <= 0) {
      if (s->looping && s->total_frames > 0 && loops++ < 2) { dec_seek(s, 0); continue; }
      s->eof = 1;
      break;
    }
    first = (int)(RING - s->wr % RING);
    if (first > got) first = got;
    memcpy(s->ring + (s->wr % RING) * 2, s->chunk, (size_t)first * 4);
    if (got > first) memcpy(s->ring, s->chunk + first * 2, (size_t)(got - first) * 4);
    __sync_synchronize();   /* the frames before the count */
    s->wr += (uint32_t)got;
    if (s->gen != g) break;
  }
}

static void *streamer_main(void *arg)
{
  (void)arg;
  kv_plat_thread_register("music decode");
  while (streamer_run) {
    Source *work[MAX_STREAMS];
    int n = 0, i;
    uint64_t c0 = kv_plat_thread_cpu_us();
    pthread_mutex_lock(&st_mu);
    for (i = 0; i < nstreams; i++) {
      Source *s = streams[i];
      if (s->o.refs <= 0) continue;   /* being destroyed (it waits for st_mu to leave the list) */
      if (s->state == ST_STOPPED && s->ring_gen == s->gen) continue;
      kv_obj_retain(&s->o);
      work[n++] = s;
    }
    pthread_mutex_unlock(&st_mu);
    for (i = 0; i < n; i++) { stream_service(work[i]); kv_obj_release(&work[i]->o); }
    st_cpu_us += kv_plat_thread_cpu_us() - c0;
    kv_sleep(0.005);
  }
  return NULL;
}

/* ---- main thread (with the audio lock held): ask for a new start position */
static void stream_request(Source *s, long frame)
{
  s->req_frame = frame < 0 ? 0 : frame;
  s->gen++;
}

void kv_audio_stats(uint64_t *streamer_cpu_us, uint32_t *underruns)
{
  *streamer_cpu_us = st_cpu_us;
  *underruns = st_underruns;
}

static int static_frame(Source *s, long f, int16_t out[2])
{
  SoundData *d = s->sd;
  if (f >= d->frames) return 0;
  if (d->channels == 1) { out[0] = out[1] = d->pcm[f]; }
  else { out[0] = d->pcm[f * d->channels]; out[1] = d->pcm[f * d->channels + 1]; }
  return 1;
}

#define MIX_MAX 8192
static int16_t mono_tmp[MIX_MAX * 2];

/* up to n contiguous stereo frames of static source s from frame f: *p points at them; 0 at the end */
static int src_block(Source *s, long f, int n, const int16_t **p)
{
  long avail, i;
  SoundData *d = s->sd;
  if (f >= d->frames) return 0;
  avail = d->frames - f;
  if (avail > n) avail = n;
  if (d->channels == 2) { *p = d->pcm + f * 2; return (int)avail; }
  for (i = 0; i < avail; i++) {
    const int16_t *q = d->pcm + (f + i) * d->channels;
    mono_tmp[i * 2] = q[0];
    mono_tmp[i * 2 + 1] = d->channels == 1 ? q[0] : q[1];
  }
  *p = mono_tmp;
  return (int)avail;
}

/* acc[0..n*2) += p * vol >> 8 */
static void acc_add(int32_t *acc, const int16_t *p, int n, int vol)
{
  int i = 0, m = n * 2;
#ifdef __ARM_NEON
  for (; i + 8 <= m; i += 8) {
    int16x8_t v = vld1q_s16(p + i);
    int32x4_t lo = vshrq_n_s32(vmull_n_s16(vget_low_s16(v), (int16_t)vol), 8);
    int32x4_t hi = vshrq_n_s32(vmull_n_s16(vget_high_s16(v), (int16_t)vol), 8);
    vst1q_s32(acc + i, vaddq_s32(vld1q_s32(acc + i), lo));
    vst1q_s32(acc + i + 4, vaddq_s32(vld1q_s32(acc + i + 4), hi));
  }
#endif
  for (; i < m; i++) acc[i] += p[i] * vol >> 8;
}

/* a stream source: frames come from its ring (decoded ahead by the streamer); never decodes here */
static void mix_stream(Source *s, int32_t *acc, int frames, int vol, double step)
{
  uint32_t avail, used = 0;
  int i = 0;
  if (s->ring_gen != s->gen) return;   /* the streamer is starting it (seek / first play): silent for now */
  avail = s->wr - s->rd;
  __sync_synchronize();                /* the count before the frames */
  if (step == 1.0) {
    while (i < frames && used < avail) {
      uint32_t at = (s->rd + used) % RING;
      int n = (int)(avail - used), room = (int)(RING - at);
      if (n > frames - i) n = frames - i;
      if (n > room) n = room;
      if (vol) acc_add(acc + i * 2, s->ring + at * 2, n, vol);
      i += n; used += (uint32_t)n;
    }
  } else {
    for (; i < frames; i++) {
      uint32_t ofs = (uint32_t)s->frac;
      const int16_t *a;
      if (ofs >= avail) break;
      a = s->ring + ((s->rd + ofs) % RING) * 2;
      acc[i * 2] += a[0] * vol >> 8;
      acc[i * 2 + 1] += a[1] * vol >> 8;
      s->frac += step;
    }
    used = (uint32_t)s->frac;
    if (used > avail) used = avail;
    s->frac -= used;
  }
  s->rd += used;
  {
    long played = s->ring_start + (long)s->rd;
    s->pos = (double)(s->total_frames > 0 ? played % s->total_frames : played);
  }
  if (i < frames) {
    if (s->eof && s->wr == s->rd) {    /* played to the end */
      s->state = ST_STOPPED;
      s->pos = 0;
      stream_request(s, 0);
    } else st_underruns++;              /* the streamer fell behind: a gap in this source */
  }
}

static void mix(int16_t *out, int frames)
{
  static int32_t acc[MIX_MAX * 2];
  int i, k;
  if (frames > MIX_MAX) frames = MIX_MAX;
  memset(acc, 0, (size_t)frames * 2 * sizeof(int32_t));
  for (k = 0; k < nplaying; k++) {
    Source *s = playing[k];
    double step = (double)s->rate / DEV_RATE * s->pitch;
    int vol = (int)(KV_CLAMP(s->volume, s->vmin, s->vmax) * master * 256);
    if (s->state != ST_PLAYING) continue;
    if (s->is_stream) { mix_stream(s, acc, frames, vol, step); continue; }
    if (step == 1.0) {   /* block path */
      long f = (long)s->pos;
      int restarted = 0;
      i = 0;
      while (i < frames) {
        const int16_t *p;
        int n = src_block(s, f, frames - i, &p);
        if (n <= 0) {
          if (s->looping && !restarted) { f = 0; restarted = 1; continue; }
          s->state = ST_STOPPED;   /* ended (or a looping source with no frames at all) */
          f = 0;
          break;
        }
        restarted = 0;
        if (vol) acc_add(acc + i * 2, p, n, vol);
        i += n; f += n;
      }
      s->pos = (double)f;
      continue;
    }
    for (i = 0; i < frames; i++) {
      int16_t a[2];
      if (!static_frame(s, (long)s->pos, a)) {
        s->pos = 0;
        if (!s->looping || !static_frame(s, 0, a)) { s->state = ST_STOPPED; break; }
      }
      acc[i * 2] += a[0] * vol >> 8;
      acc[i * 2 + 1] += a[1] * vol >> 8;
      s->pos += step;
    }
  }
  for (i = 0; i < frames * 2; i++) out[i] = (int16_t)KV_CLAMP(acc[i], -32768, 32767);
  /* drop finished sources (the mixer held a reference) */
  for (k = 0; k < nplaying;) {
    if (playing[k]->state == ST_STOPPED) {
      kv_obj_release(&playing[k]->o);
      playing[k] = playing[--nplaying];
    } else k++;
  }
}

static void ensure_audio(void)
{
  if (audio_ok) return;
  audio_ok = kv_plat_audio_open(DEV_RATE, mix) ? 1 : -1;
  if (audio_ok < 0) { kv_log("audio: no output device (or KV_NOAUDIO set), mixing skipped, running silent"); return; }
  streamer_run = 1;
  if (pthread_create(&streamer_th, NULL, streamer_main, NULL) != 0) {
    streamer_run = 0;
    kv_log("[CPU-bound] audio: streamer thread could not start: music stays silent");
  }
}

static int is_playing_listed(Source *s)
{
  int i;
  for (i = 0; i < nplaying; i++) if (playing[i] == s) return 1;
  return 0;
}

static void src_play(Source *s)
{
  ensure_audio();
  kv_plat_audio_lock();
  if (s->state != ST_PLAYING) {
    if (!is_playing_listed(s)) {
      if (nplaying < MAX_PLAYING) { kv_obj_retain(&s->o); playing[nplaying++] = s; s->state = ST_PLAYING; }
    } else s->state = ST_PLAYING;
  }
  kv_plat_audio_unlock();
}

static void src_stop(Source *s)
{
  kv_plat_audio_lock();
  s->state = ST_STOPPED;
  s->pos = 0;
  if (s->is_stream) stream_request(s, 0);
  kv_plat_audio_unlock();
}

static Source *source_new_static(SoundData *sd)
{
  Source *s = (Source *)calloc(1, sizeof *s);
  kv_obj_init(&s->o, KV_T_SOURCE, source_destroy);
  kv_obj_retain(&sd->o);
  s->sd = sd;
  s->channels = sd->channels; s->rate = sd->rate; s->total_frames = sd->frames;
  s->volume = 1; s->pitch = 1; s->vmin = 0; s->vmax = 1;
  return s;
}

/* a new stream source: its ring, and onto the streamer's list (it starts the ring at frame 0 on its next round) */
static Source *stream_init(Source *s)
{
  s->ring = (int16_t *)malloc((size_t)RING * 2 * sizeof(int16_t));
  if (!s->ring) { kv_log("[RAM-bound] audio: no memory for a stream buffer (%s)", s->name); s->total_frames = 0; return s; }
  s->gen = 1; s->ring_gen = 0; s->req_frame = 0;
  pthread_mutex_lock(&st_mu);
  if (nstreams < MAX_STREAMS) streams[nstreams++] = s;
  else kv_log("[CPU-bound] audio: more than %d stream sources at once; this one stays silent", MAX_STREAMS);
  pthread_mutex_unlock(&st_mu);
  return s;
}

static Source *source_new_stream(unsigned char *bytes, size_t len, char *err, size_t errlen)
{
  int e = 0;
  Source *s;
  stb_vorbis *v;
  stb_vorbis_info inf;
  if (kv_aac_is_kvaa(bytes, len)) {   /* Vita music: hardware AAC; where that fails (the PC), a silent source */
    s = (Source *)calloc(1, sizeof *s);
    kv_obj_init(&s->o, KV_T_SOURCE, source_destroy);
    s->is_stream = 1;
    s->file = bytes; s->file_len = len;
    s->aac = kv_aac_open(bytes, len, &s->channels, &s->rate, &s->total_frames, err, errlen);
    if (!s->aac) {
      static int told;
      if (!told++) kv_log("audio: AAC music not playable here (%s): silent", err);
      s->channels = 2; s->rate = DEV_RATE; s->total_frames = 0;
    } else s->channels = 2;   /* kv_aac_read hands out stereo */
    s->volume = 1; s->pitch = 1; s->vmin = 0; s->vmax = 1;
    return stream_init(s);
  }
  v = stb_vorbis_open_memory(bytes, (int)len, &e, NULL);
  if (!v) { snprintf(err, errlen, "Could not decode audio stream (error %d)", e); return NULL; }
  s = (Source *)calloc(1, sizeof *s);
  kv_obj_init(&s->o, KV_T_SOURCE, source_destroy);
  s->is_stream = 1;
  s->file = bytes; s->file_len = len; s->vorb = v;
  inf = stb_vorbis_get_info(v);
  s->channels = inf.channels; s->rate = (int)inf.sample_rate;
  s->total_frames = (long)stb_vorbis_stream_length_in_samples(v);
  s->volume = 1; s->pitch = 1; s->vmin = 0; s->vmax = 1;
  return stream_init(s);
}

static int au_newSource(lua_State *L)
{
  KvObj *o = kv_to_any(L, 1);
  const char *type = luaL_optstring(L, 2, "stream");
  char err[256], name[300];
  Source *s;
  if (o && o->type == KV_T_SOUNDDATA) {
    s = source_new_static((SoundData *)o);
  } else {
    size_t len;
    unsigned char *bytes = (unsigned char *)kv_fs_arg_bytes(L, 1, &len, name, sizeof name);
    if (strcmp(type, "static") == 0) {
      SoundData *sd = sounddata_decode(bytes, len, err, sizeof err);
      free(bytes);
      if (!sd) return luaL_error(L, "%s: %s", name, err);
      s = source_new_static(sd);
      kv_obj_release(&sd->o);
    } else {
      s = source_new_stream(bytes, len, err, sizeof err);
      if (!s) { free(bytes); return luaL_error(L, "%s: %s", name, err); }
    }
    snprintf(s->name, sizeof s->name, "%s", name);
  }
  kv_push_obj(L, &s->o);
  return 1;
}

#define SRC(L) ((Source *)kv_check_obj(L, 1, KV_T_SOURCE))
static int sr_play(lua_State *L) { src_play(SRC(L)); lua_pushboolean(L, 1); return 1; }
static int sr_stop(lua_State *L) { src_stop(SRC(L)); return 0; }
static int sr_pause(lua_State *L) { Source *s = SRC(L); kv_plat_audio_lock(); if (s->state == ST_PLAYING) s->state = ST_PAUSED; kv_plat_audio_unlock(); return 0; }
static int sr_resume(lua_State *L) { Source *s = SRC(L); if (s->state == ST_PAUSED) src_play(s); return 0; }
static int sr_rewind(lua_State *L) { Source *s = SRC(L); kv_plat_audio_lock(); s->pos = 0; if (s->is_stream) stream_request(s, 0); kv_plat_audio_unlock(); return 0; }
static int sr_isPlaying(lua_State *L) { lua_pushboolean(L, SRC(L)->state == ST_PLAYING); return 1; }
static int sr_isStopped(lua_State *L) { lua_pushboolean(L, SRC(L)->state == ST_STOPPED); return 1; }
static int sr_isPaused(lua_State *L) { lua_pushboolean(L, SRC(L)->state == ST_PAUSED); return 1; }
static int sr_setVolume(lua_State *L) { SRC(L)->volume = (float)luaL_checknumber(L, 2); return 0; }
static int sr_getVolume(lua_State *L) { lua_pushnumber(L, SRC(L)->volume); return 1; }
static int sr_setVolumeLimits(lua_State *L) { Source *s = SRC(L); s->vmin = (float)luaL_checknumber(L, 2); s->vmax = (float)luaL_checknumber(L, 3); return 0; }
static int sr_setPitch(lua_State *L) { float p = (float)luaL_checknumber(L, 2); SRC(L)->pitch = p > 0 ? p : 0.0001f; return 0; }
static int sr_getPitch(lua_State *L) { lua_pushnumber(L, SRC(L)->pitch); return 1; }
static int sr_setLooping(lua_State *L) { SRC(L)->looping = lua_toboolean(L, 2); return 0; }
static int sr_isLooping(lua_State *L) { lua_pushboolean(L, SRC(L)->looping); return 1; }
static int samples_unit(lua_State *L, int idx) { return strcmp(luaL_optstring(L, idx, "seconds"), "samples") == 0; }
static int sr_seek(lua_State *L)
{
  Source *s = SRC(L);
  double v = luaL_checknumber(L, 2);
  long f = (long)(samples_unit(L, 3) ? v : v * s->rate);
  kv_plat_audio_lock();
  s->pos = (double)f;
  if (s->is_stream) stream_request(s, f);
  kv_plat_audio_unlock();
  return 0;
}
static int sr_tell(lua_State *L)
{
  Source *s = SRC(L);
  lua_pushnumber(L, samples_unit(L, 2) ? floor(s->pos) : s->pos / s->rate);
  return 1;
}
static int sr_getDuration(lua_State *L)
{
  Source *s = SRC(L);
  lua_pushnumber(L, samples_unit(L, 2) ? (double)s->total_frames : (double)s->total_frames / s->rate);
  return 1;
}
static int sr_getChannels(lua_State *L) { lua_pushinteger(L, SRC(L)->channels); return 1; }
static int sr_getType(lua_State *L) { lua_pushstring(L, SRC(L)->is_stream ? "stream" : "static"); return 1; }
static int sr_clone(lua_State *L)
{
  Source *s = SRC(L), *c;
  char err[128];
  if (s->is_stream) {
    unsigned char *copy = (unsigned char *)malloc(s->file_len);
    memcpy(copy, s->file, s->file_len);
    c = source_new_stream(copy, s->file_len, err, sizeof err);
    if (!c) { free(copy); return luaL_error(L, "%s", err); }
  } else {
    c = source_new_static(s->sd);
  }
  c->volume = s->volume; c->pitch = s->pitch; c->looping = s->looping; c->vmin = s->vmin; c->vmax = s->vmax;
  memcpy(c->name, s->name, sizeof c->name);
  kv_push_obj(L, &c->o);
  return 1;
}
static int sr_noop(lua_State *L) { (void)L; return 0; }

/* love.audio.play/stop/pause/resume with a source, several sources, or none (all) */
static int au_each(lua_State *L, void (*fn)(Source *), int all_state)
{
  int i, top = lua_gettop(L);
  if (top == 0) {
    kv_plat_audio_lock();
    for (i = 0; i < nplaying; i++) {
      if (all_state == ST_STOPPED) { playing[i]->state = ST_STOPPED; playing[i]->pos = 0; if (playing[i]->is_stream) stream_request(playing[i], 0); }
      else if (all_state == ST_PAUSED && playing[i]->state == ST_PLAYING) playing[i]->state = ST_PAUSED;
      else if (all_state == ST_PLAYING && playing[i]->state == ST_PAUSED) playing[i]->state = ST_PLAYING;
    }
    kv_plat_audio_unlock();
    return 0;
  }
  for (i = 1; i <= top; i++) {
    if (lua_istable(L, i)) {
      int n = (int)lua_objlen(L, i), k;
      for (k = 1; k <= n; k++) { lua_rawgeti(L, i, k); fn((Source *)kv_check_obj(L, -1, KV_T_SOURCE)); lua_pop(L, 1); }
    } else fn((Source *)kv_check_obj(L, i, KV_T_SOURCE));
  }
  return 0;
}
static void f_pause(Source *s) { kv_plat_audio_lock(); if (s->state == ST_PLAYING) s->state = ST_PAUSED; kv_plat_audio_unlock(); }
static void f_resume(Source *s) { if (s->state == ST_PAUSED) src_play(s); }
static int au_play(lua_State *L) { au_each(L, src_play, ST_PLAYING); lua_pushboolean(L, 1); return 1; }
static int au_stop(lua_State *L) { return au_each(L, src_stop, ST_STOPPED); }
static int au_pause(lua_State *L) { return au_each(L, f_pause, ST_PAUSED); }
static int au_resume(lua_State *L) { return au_each(L, f_resume, ST_PLAYING); }
static int au_setVolume(lua_State *L) { master = (float)luaL_checknumber(L, 1); return 0; }
static int au_getVolume(lua_State *L) { lua_pushnumber(L, master); return 1; }
static int au_getSourceCount(lua_State *L) { lua_pushinteger(L, nplaying); return 1; }
static int au_noop(lua_State *L) { (void)L; return 0; }

int kv_open_audio(lua_State *L)
{
  static const luaL_Reg fns[] = {
    { "newSource", au_newSource }, { "play", au_play }, { "stop", au_stop }, { "pause", au_pause },
    { "resume", au_resume }, { "rewind", au_noop }, { "setVolume", au_setVolume }, { "getVolume", au_getVolume },
    { "getSourceCount", au_getSourceCount }, { "getActiveSourceCount", au_getSourceCount },
    { "setDistanceModel", au_noop }, { "setPosition", au_noop }, { "setOrientation", au_noop },
    { "setVelocity", au_noop }, { "setDopplerScale", au_noop }, { NULL, NULL }
  };
  static const luaL_Reg m[] = {
    { "play", sr_play }, { "stop", sr_stop }, { "pause", sr_pause }, { "resume", sr_resume }, { "rewind", sr_rewind },
    { "isPlaying", sr_isPlaying }, { "isStopped", sr_isStopped }, { "isPaused", sr_isPaused },
    { "setVolume", sr_setVolume }, { "getVolume", sr_getVolume }, { "setVolumeLimits", sr_setVolumeLimits },
    { "setPitch", sr_setPitch }, { "getPitch", sr_getPitch }, { "setLooping", sr_setLooping },
    { "isLooping", sr_isLooping }, { "seek", sr_seek }, { "tell", sr_tell }, { "getDuration", sr_getDuration },
    { "getChannels", sr_getChannels }, { "getType", sr_getType }, { "clone", sr_clone },
    { "setPosition", sr_noop }, { "setVelocity", sr_noop }, { "setDirection", sr_noop },
    { "setRelative", sr_noop }, { "setAttenuationDistances", sr_noop }, { "setRolloff", sr_noop }, { NULL, NULL }
  };
  kv_register_type(L, KV_T_SOURCE, m);
  kv_new_module(L, "audio", fns);
  return 0;
}

/* ------------------------------------------------------------------ love.sound */
static int sd_getDuration(lua_State *L) { SoundData *s = (SoundData *)kv_check_obj(L, 1, KV_T_SOUNDDATA); lua_pushnumber(L, (double)s->frames / s->rate); return 1; }
static int sd_getSampleCount(lua_State *L) { SoundData *s = (SoundData *)kv_check_obj(L, 1, KV_T_SOUNDDATA); lua_pushnumber(L, (double)s->frames); return 1; }
static int sd_getSampleRate(lua_State *L) { lua_pushinteger(L, ((SoundData *)kv_check_obj(L, 1, KV_T_SOUNDDATA))->rate); return 1; }
static int sd_getChannels(lua_State *L) { lua_pushinteger(L, ((SoundData *)kv_check_obj(L, 1, KV_T_SOUNDDATA))->channels); return 1; }

static int so_newSoundData(lua_State *L)
{
  SoundData *s;
  if (lua_isnumber(L, 1)) {
    long frames = (long)luaL_checknumber(L, 1);
    s = (SoundData *)calloc(1, sizeof *s);
    kv_obj_init(&s->o, KV_T_SOUNDDATA, sounddata_destroy);
    s->rate = (int)luaL_optnumber(L, 2, 44100);
    s->channels = (int)luaL_optnumber(L, 4, 2);
    s->frames = frames;
    s->pcm = (int16_t *)calloc((size_t)frames * s->channels, sizeof(int16_t));
  } else {
    char err[256], name[300];
    size_t len;
    unsigned char *bytes = (unsigned char *)kv_fs_arg_bytes(L, 1, &len, name, sizeof name);
    s = sounddata_decode(bytes, len, err, sizeof err);
    free(bytes);
    if (!s) return luaL_error(L, "%s: %s", name, err);
  }
  kv_push_obj(L, &s->o);
  return 1;
}

int kv_open_sound(lua_State *L)
{
  static const luaL_Reg fns[] = { { "newSoundData", so_newSoundData }, { NULL, NULL } };
  static const luaL_Reg m[] = {
    { "getDuration", sd_getDuration }, { "getSampleCount", sd_getSampleCount }, { "getSampleRate", sd_getSampleRate },
    { "getChannels", sd_getChannels }, { NULL, NULL }
  };
  kv_register_type(L, KV_T_SOUNDDATA, m);
  kv_new_module(L, "sound", fns);
  return 0;
}
