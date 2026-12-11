/* klove-vita platform layer: window + GL context, events, audio device, time.
 * PC: kv_plat_sdl.c (SDL2 + desktop GL 2.1). Vita: kv_plat_vita.c (vitaGL, SceCtrl, SceTouch, SceAudio). */
#ifndef KV_PLAT_H
#define KV_PLAT_H
#include <stddef.h>
#include <stdint.h>

int  kv_plat_init(void);
void kv_plat_quit(void);
void kv_plat_controls(const char *path);   /* controls.txt: "deadzone 0.25", "cursor 0|1" (Vita; no-op on PC) */
/* create or resize the window (on the Vita the size is always 960x544) */
int  kv_plat_set_mode(int w, int h, int fullscreen, int vsync, int msaa, int resizable);
int  kv_plat_has_window(void);
void kv_plat_get_size(int *w, int *h);
void kv_plat_desktop_size(int *w, int *h);
void kv_plat_set_title(const char *title);
const char *kv_plat_get_title(void);
void kv_plat_swap(void);
void kv_plat_pump(void);                 /* turns OS input into love events (kv_event.h) */
void kv_plat_mouse_visible(int on);
void kv_plat_mouse_set_pos(int x, int y);
void kv_plat_mouse_relative(int on);
void kv_plat_mouse_grab(int on);
int  kv_plat_show_message(const char *title, const char *msg);
/* audio: the device pulls interleaved stereo s16 frames from mix() on its own thread */
int  kv_plat_audio_open(int rate, void (*mix)(int16_t *out, int frames));
void kv_plat_audio_lock(void);
void kv_plat_audio_unlock(void);
const char *kv_plat_os(void);           /* love.system.getOS */
void kv_plat_mem_line(char *buf, size_t n);   /* memory figures for the perf log */
void kv_plat_thread_register(const char *name);   /* call at the start of each of our threads (per-core load line) */
void kv_plat_cpu_line(char *buf, size_t n);   /* CPU time per registered thread since the last call, and its core */
int  kv_plat_cpu_count(void);
size_t kv_plat_vram_free(void);   /* GPU memory free for textures (PC: SIZE_MAX, no limit) */
/* below this much free VMEM (plus the texture's size) a new texture runs a full Lua GC first (last resort; was 24 MB:
   see g_newImage_ in kv_gfx.c) */
#define KV_VRAM_RESERVE (3u * 1024 * 1024)
uint64_t kv_plat_thread_cpu_us(void);   /* CPU time used by the calling thread (not wall time), microseconds */
/* per-frame profile, summed over the perf period and logged by kv_main.c (seconds, or counts) */
enum { KV_PROF_UPDATE, KV_PROF_DRAW, KV_PROF_SUBMIT, KV_PROF_SWAP, KV_PROF_SLEEP, KV_PROF_DRAWS, KV_PROF_VERTS,
       KV_PROF_AUDIOWAIT, KV_PROF_PARTICLES, KV_PROF_NPART, KV_PROF_GC, KV_PROF_GLYPH, KV_PROF_CANVAS, KV_PROF_IMAGE, KV_PROF_SETCANVAS,
       KV_PROF_GFXC, KV_PROF_GFXN,   /* measurement only (gfxprof): time in our love.graphics C functions, and calls */
       KV_PROF_COUNT };
extern double kv_prof[KV_PROF_COUNT];
/* kv_audio.c, for the platform's audio log line: the music streamer's CPU time, and mixer underruns so far */
void kv_audio_stats(uint64_t *streamer_cpu_us, uint32_t *underruns);

#endif
