/* love.event queue and the input state the platform layer feeds (keyboard, mouse, touch, joysticks). */
#ifndef KV_EVENT_H
#define KV_EVENT_H
#include "kv.h"

/* build one event: kv_ev_begin("keypressed"); kv_ev_str("a"); ...; kv_ev_end(); (thread-safe) */
void kv_ev_begin(const char *name);
void kv_ev_num(double v);
void kv_ev_str(const char *s);
void kv_ev_bool(int b);
void kv_ev_obj(KvObj *o);            /* retains */
void kv_ev_end(void);

/* input state + the matching events */
void kv_in_key(const char *key, const char *scancode, int down, int isrepeat);
void kv_in_text(const char *utf8);
void kv_in_mouse_move(double x, double y, double dx, double dy, int istouch);
void kv_in_mouse_button(double x, double y, int button, int down, int istouch);
void kv_in_wheel(double dx, double dy);
void kv_in_tap_game(double x, double y);   /* press+release at a game-coordinate point, ignoring the view zoom */
void kv_in_touch(int64_t id, double x, double y, double dx, double dy, double pressure, int phase); /* 0 down 1 move 2 up */
void kv_in_focus(int on);
void kv_in_resize(int w, int h);
void kv_in_quit(void);

/* View zoom state (kv_gfx.c), z >= 1, (vx, vy) = the unzoomed screen point at the screen's top-left. The game's
   battle applies it to its world transform (kv_main.c zoom_lua), which turns it on (kv_view_enable) while a battle
   runs; the HUD and the game's own tap mapping are untouched. */
void kv_view_enable(int on);   /* off resets to 1x */
int kv_view_enabled(void);
void kv_view_set(double z, double vx, double vy);   /* clamped so the view stays on the screen */
void kv_view_get(double *z, double *vx, double *vy);
void kv_view_zoom_at(double factor, double sx, double sy);   /* multiply z, keeping screen point (sx, sy) fixed */
void kv_view_pan(double sdx, double sdy);   /* move the content by a screen-space delta */

extern double kv_hud_scale;   /* the game's HUD size on screen (544 / GUI_REF_H; kv_main.c sets it) */

/* the button cursor ring, drawn by kv_gfx on top of the frame while on (screen coordinates) */
void kv_pad_cursor_set(int on, double sx, double sy);

/* joysticks: the platform owns ids; axes -1..1, gamepad buttons by LÖVE name */
typedef struct KvJoystick KvJoystick;
KvJoystick *kv_joy_add(int id, const char *name, const char *guid, int is_gamepad, int naxes, int nbuttons, int nhats);
void kv_joy_remove(int id);
void kv_joy_axis(int id, int axis, double v);
void kv_joy_button(int id, int button, int down);
void kv_joy_gp_axis(int id, const char *axis, double v);       /* leftx lefty rightx righty triggerleft triggerright */
void kv_joy_gp_button(int id, const char *button, int down);   /* a b x y back guide start leftstick ... dpup */
void kv_joy_set_vibration_hook(int (*fn)(int id, double l, double r, double dur));

#endif
