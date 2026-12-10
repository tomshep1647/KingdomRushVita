/* PC platform layer: SDL2 window with a desktop GL 2.1 context, input, game controllers, audio, time. */
#include <SDL.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "kv.h"
#include "kv_event.h"
#include "kv_plat.h"

static SDL_Window *win;
static SDL_GLContext ctx;
static SDL_AudioDeviceID audio_dev;
static void (*mix_fn)(int16_t *, int);
static char title[256] = "Untitled";
static Uint64 t0;
static int want_w = 800, want_h = 600, want_resizable;   /* the size the game asked for */

int kv_plat_init(void)
{
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_TIMER) != 0) {
    kv_log("SDL_Init: %s", SDL_GetError());
    return 0;
  }
  SDL_InitSubSystem(SDL_INIT_AUDIO);
  t0 = SDL_GetPerformanceCounter();
  return 1;
}

void kv_plat_controls(const char *path) { (void)path; }   /* PC: SDL handles the pad its own way */

void kv_plat_quit(void)
{
  if (audio_dev) SDL_CloseAudioDevice(audio_dev);
  if (ctx) SDL_GL_DeleteContext(ctx);
  if (win) SDL_DestroyWindow(win);
  SDL_Quit();
}

int kv_plat_set_mode(int w, int h, int fullscreen, int vsync, int msaa, int resizable)
{
  const char *fw = getenv("KV_WINDOW");   /* KV_WINDOW=960x544 forces the window size (Vita-size checks on PC) */
  (void)msaa;
  if (fw && sscanf(fw, "%dx%d", &w, &h) != 2) fw = NULL;
  want_w = w; want_h = h; want_resizable = resizable && !fw;
  if (win) {
    SDL_SetWindowFullscreen(win, fullscreen && !fw ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    SDL_SetWindowResizable(win, want_resizable ? SDL_TRUE : SDL_FALSE);
    SDL_SetWindowSize(win, w, h);
    SDL_GL_SetSwapInterval(vsync ? 1 : 0);
    return 1;
  }
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
  SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
  SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
  win = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h,
                         SDL_WINDOW_OPENGL | (resizable ? SDL_WINDOW_RESIZABLE : 0) |
                         (fullscreen && !fw ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0));
  if (!win) { kv_log("SDL_CreateWindow: %s", SDL_GetError()); return 0; }
  ctx = SDL_GL_CreateContext(win);
  if (!ctx) { kv_log("SDL_GL_CreateContext: %s", SDL_GetError()); return 0; }
  SDL_GL_SetSwapInterval(getenv("KV_NOVSYNC") ? 0 : (vsync ? 1 : 0));
  return 1;
}

int kv_plat_has_window(void) { return win != NULL; }
void kv_plat_get_size(int *w, int *h)
{
  if (!win) { *w = 800; *h = 600; return; }
  if (!want_resizable && !(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN_DESKTOP)) { *w = want_w; *h = want_h; return; }
  SDL_GL_GetDrawableSize(win, w, h);
}
void kv_plat_desktop_size(int *w, int *h)
{
  SDL_DisplayMode m;
  if (SDL_GetDesktopDisplayMode(0, &m) == 0) { *w = m.w; *h = m.h; } else { *w = 1920; *h = 1080; }
}
void kv_plat_set_title(const char *t) { snprintf(title, sizeof title, "%s", t); if (win) SDL_SetWindowTitle(win, title); }
const char *kv_plat_get_title(void) { return title; }
void kv_plat_mem_line(char *buf, size_t n) { snprintf(buf, n, "(PC: see /usr/bin/time for RSS)"); }
void kv_plat_thread_register(const char *name) { (void)name; }
void kv_plat_cpu_line(char *buf, size_t n) { if (n) buf[0] = 0; }
void kv_plat_swap(void) { if (win) SDL_GL_SwapWindow(win); }
void kv_plat_mouse_visible(int on) { SDL_ShowCursor(on ? SDL_ENABLE : SDL_DISABLE); }
void kv_plat_mouse_set_pos(int x, int y) { if (win) SDL_WarpMouseInWindow(win, x, y); }
void kv_plat_mouse_relative(int on) { SDL_SetRelativeMouseMode(on ? SDL_TRUE : SDL_FALSE); }
void kv_plat_mouse_grab(int on) { if (win) SDL_SetWindowGrab(win, on ? SDL_TRUE : SDL_FALSE); }
int kv_plat_show_message(const char *t, const char *m) { (void)t; (void)m; return 1; }   /* logged by the caller */
const char *kv_plat_os(void) { return "Windows"; }   /* what the GOG build reports; the game's paths depend on it */
int kv_plat_cpu_count(void) { return SDL_GetCPUCount(); }
size_t kv_plat_vram_free(void) { return (size_t)-1; }
uint64_t kv_plat_thread_cpu_us(void)
{
  struct timespec ts;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
  return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

double kv_time(void) { return (double)(SDL_GetPerformanceCounter() - t0) / (double)SDL_GetPerformanceFrequency(); }
void kv_sleep(double s)
{
  struct timespec ts;
  if (s <= 0) return;
  ts.tv_sec = (time_t)s;
  ts.tv_nsec = (long)((s - (double)ts.tv_sec) * 1e9);
  nanosleep(&ts, NULL);
}

/* ---- audio */
static void audio_cb(void *ud, Uint8 *stream, int len)
{
  (void)ud;
  mix_fn((int16_t *)stream, len / 4);
}

int kv_plat_audio_open(int rate, void (*mix)(int16_t *, int))
{
  SDL_AudioSpec want, have;
  if (getenv("KV_NOAUDIO")) return 0;
  memset(&want, 0, sizeof want);
  want.freq = rate;
  want.format = AUDIO_S16SYS;
  want.channels = 2;
  want.samples = 1024;
  want.callback = audio_cb;
  mix_fn = mix;
  audio_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
  if (!audio_dev) { kv_log("SDL audio: %s", SDL_GetError()); return 0; }
  SDL_PauseAudioDevice(audio_dev, 0);
  return 1;
}
void kv_plat_audio_lock(void) { if (audio_dev) SDL_LockAudioDevice(audio_dev); }
void kv_plat_audio_unlock(void) { if (audio_dev) SDL_UnlockAudioDevice(audio_dev); }

/* ---- keys: LÖVE 0.10 key constants from SDL keycodes */
static const char *love_key(SDL_Keycode k, char *buf, size_t n)
{
  switch (k) {
  case SDLK_RETURN: return "return";
  case SDLK_ESCAPE: return "escape";
  case SDLK_BACKSPACE: return "backspace";
  case SDLK_TAB: return "tab";
  case SDLK_SPACE: return "space";
  case SDLK_UP: return "up";
  case SDLK_DOWN: return "down";
  case SDLK_LEFT: return "left";
  case SDLK_RIGHT: return "right";
  case SDLK_LSHIFT: return "lshift";
  case SDLK_RSHIFT: return "rshift";
  case SDLK_LCTRL: return "lctrl";
  case SDLK_RCTRL: return "rctrl";
  case SDLK_LALT: return "lalt";
  case SDLK_RALT: return "ralt";
  case SDLK_LGUI: return "lgui";
  case SDLK_RGUI: return "rgui";
  case SDLK_DELETE: return "delete";
  case SDLK_INSERT: return "insert";
  case SDLK_HOME: return "home";
  case SDLK_END: return "end";
  case SDLK_PAGEUP: return "pageup";
  case SDLK_PAGEDOWN: return "pagedown";
  case SDLK_KP_ENTER: return "kpenter";
  case SDLK_CAPSLOCK: return "capslock";
  default: break;
  }
  if (k >= SDLK_F1 && k <= SDLK_F12) { snprintf(buf, n, "f%d", (int)(k - SDLK_F1 + 1)); return buf; }
  if (k >= SDLK_KP_1 && k <= SDLK_KP_9) { snprintf(buf, n, "kp%d", (int)(k - SDLK_KP_1 + 1)); return buf; }
  if (k == SDLK_KP_0) return "kp0";
  if (k < 128) { buf[0] = (char)tolower((int)k); buf[1] = 0; return buf; }
  {
    size_t i;
    snprintf(buf, n, "%s", SDL_GetKeyName(k));
    for (i = 0; buf[i]; i++) buf[i] = (char)tolower((unsigned char)buf[i]);
    if (!buf[0]) snprintf(buf, n, "unknown");
    return buf;
  }
}

static void controller_added(int index)
{
  SDL_GameController *gc;
  SDL_Joystick *js;
  char guid[64];
  if (!SDL_IsGameController(index)) return;
  gc = SDL_GameControllerOpen(index);
  if (!gc) return;
  js = SDL_GameControllerGetJoystick(gc);
  SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(js), guid, sizeof guid);
  kv_joy_add(SDL_JoystickInstanceID(js), SDL_GameControllerName(gc) ? SDL_GameControllerName(gc) : "Controller", guid, 1,
             SDL_JoystickNumAxes(js), SDL_JoystickNumButtons(js), SDL_JoystickNumHats(js));
}

void kv_plat_pump(void)
{
  SDL_Event e;
  char kb[32], sb[32];
  while (SDL_PollEvent(&e)) {
    switch (e.type) {
    case SDL_QUIT: kv_in_quit(); break;
    case SDL_KEYDOWN:
    case SDL_KEYUP: {
      const char *k = love_key(e.key.keysym.sym, kb, sizeof kb);
      const char *s = love_key(SDL_GetKeyFromScancode(e.key.keysym.scancode), sb, sizeof sb);
      kv_in_key(k, s, e.type == SDL_KEYDOWN, e.key.repeat != 0);
      break;
    }
    case SDL_TEXTINPUT: kv_in_text(e.text.text); break;
    case SDL_MOUSEMOTION:
      kv_in_mouse_move(e.motion.x, e.motion.y, e.motion.xrel, e.motion.yrel, e.motion.which == SDL_TOUCH_MOUSEID);
      break;
    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP: {
      int b = e.button.button == SDL_BUTTON_RIGHT ? 2 : e.button.button == SDL_BUTTON_MIDDLE ? 3 : e.button.button;
      kv_in_mouse_button(e.button.x, e.button.y, b, e.type == SDL_MOUSEBUTTONDOWN, e.button.which == SDL_TOUCH_MOUSEID);
      break;
    }
    case SDL_MOUSEWHEEL: kv_in_wheel(e.wheel.x, e.wheel.y); break;
    case SDL_WINDOWEVENT:
      if (e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) kv_in_focus(1);
      else if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) kv_in_focus(0);
      else if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED && !want_resizable &&
               !(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN_DESKTOP)) {
        /* the game asked for a fixed size: undo window-manager resizes (WSLg does this), tell the game nothing */
        if (e.window.data1 != want_w || e.window.data2 != want_h) {
          kv_log("window manager resized the window to %dx%d; restoring %dx%d", e.window.data1, e.window.data2, want_w, want_h);
          SDL_SetWindowSize(win, want_w, want_h);
        }
      } else if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
        void kv_gfx_resized(void);
        kv_gfx_resized();
        kv_in_resize(e.window.data1, e.window.data2);
      }
      break;
    case SDL_CONTROLLERDEVICEADDED: controller_added(e.cdevice.which); break;
    case SDL_CONTROLLERDEVICEREMOVED: kv_joy_remove(e.cdevice.which); break;
    case SDL_CONTROLLERAXISMOTION: {
      double v = e.caxis.value / 32767.0;
      kv_joy_gp_axis(e.caxis.which, SDL_GameControllerGetStringForAxis((SDL_GameControllerAxis)e.caxis.axis), v < -1 ? -1 : v);
      break;
    }
    case SDL_CONTROLLERBUTTONDOWN:
    case SDL_CONTROLLERBUTTONUP:
      kv_joy_gp_button(e.cbutton.which, SDL_GameControllerGetStringForButton((SDL_GameControllerButton)e.cbutton.button),
                       e.type == SDL_CONTROLLERBUTTONDOWN);
      break;
    default: break;
    }
  }
}
