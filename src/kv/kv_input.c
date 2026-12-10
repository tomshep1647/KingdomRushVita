/* love.mouse, love.keyboard, love.touch, love.joystick: state kept here, fed by the platform layer through kv_in_*. */
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include "kv.h"
#include "kv_event.h"
#include "kv_plat.h"

/* ------------------------------------------------------------------ keyboard */
#define MAXKEYS 32
static char keys_down[MAXKEYS][24];
static char scans_down[MAXKEYS][24];
static int key_repeat, text_input = 1;

static void set_down(char arr[][24], const char *k, int down)
{
  int i, free_i = -1;
  for (i = 0; i < MAXKEYS; i++) {
    if (arr[i][0] && strcmp(arr[i], k) == 0) { if (!down) arr[i][0] = 0; return; }
    if (!arr[i][0] && free_i < 0) free_i = i;
  }
  if (down && free_i >= 0) strncpy(arr[free_i], k, 23);
}

static int is_down(char arr[][24], const char *k)
{
  int i;
  for (i = 0; i < MAXKEYS; i++) if (arr[i][0] && strcmp(arr[i], k) == 0) return 1;
  return 0;
}

void kv_in_key(const char *key, const char *scancode, int down, int isrepeat)
{
  if (isrepeat && !key_repeat) return;
  set_down(keys_down, key, down);
  set_down(scans_down, scancode, down);
  kv_ev_begin(down ? "keypressed" : "keyreleased");
  kv_ev_str(key);
  kv_ev_str(scancode);
  if (down) kv_ev_bool(isrepeat);
  kv_ev_end();
}

void kv_in_text(const char *utf8)
{
  if (!text_input) return;
  kv_ev_begin("textinput"); kv_ev_str(utf8); kv_ev_end();
}

static int kb_isDown(lua_State *L)
{
  int i, n = lua_gettop(L);
  if (n == 1 && lua_istable(L, 1)) {
    int len = (int)lua_objlen(L, 1);
    for (i = 1; i <= len; i++) {
      lua_rawgeti(L, 1, i);
      if (is_down(keys_down, lua_tostring(L, -1))) { lua_pushboolean(L, 1); return 1; }
      lua_pop(L, 1);
    }
  } else {
    for (i = 1; i <= n; i++) if (is_down(keys_down, luaL_checkstring(L, i))) { lua_pushboolean(L, 1); return 1; }
  }
  lua_pushboolean(L, 0);
  return 1;
}
static int kb_isScancodeDown(lua_State *L)
{
  int i, n = lua_gettop(L);
  for (i = 1; i <= n; i++) if (is_down(scans_down, luaL_checkstring(L, i))) { lua_pushboolean(L, 1); return 1; }
  lua_pushboolean(L, 0);
  return 1;
}
static int kb_setKeyRepeat(lua_State *L) { key_repeat = lua_toboolean(L, 1); return 0; }
static int kb_hasKeyRepeat(lua_State *L) { lua_pushboolean(L, key_repeat); return 1; }
static int kb_setTextInput(lua_State *L) { text_input = lua_toboolean(L, 1); return 0; }
static int kb_hasTextInput(lua_State *L) { lua_pushboolean(L, text_input); return 1; }
static int kb_identity(lua_State *L) { lua_pushvalue(L, 1); return 1; }
static int kb_hasScreenKeyboard(lua_State *L) { lua_pushboolean(L, 0); return 1; }

int kv_open_keyboard(lua_State *L)
{
  static const luaL_Reg fns[] = {
    { "isDown", kb_isDown }, { "isScancodeDown", kb_isScancodeDown }, { "setKeyRepeat", kb_setKeyRepeat },
    { "hasKeyRepeat", kb_hasKeyRepeat }, { "setTextInput", kb_setTextInput }, { "hasTextInput", kb_hasTextInput },
    { "getKeyFromScancode", kb_identity }, { "getScancodeFromKey", kb_identity },
    { "hasScreenKeyboard", kb_hasScreenKeyboard }, { NULL, NULL }
  };
  kv_new_module(L, "keyboard", fns);
  return 0;
}

/* ------------------------------------------------------------------ mouse */
static double mx, my;
static int mbuttons, mvisible = 1, mgrab, mrel;

void kv_in_mouse_move(double x, double y, double dx, double dy, int istouch)
{
  mx = x; my = y;
  kv_ev_begin("mousemoved"); kv_ev_num(x); kv_ev_num(y); kv_ev_num(dx); kv_ev_num(dy); kv_ev_bool(istouch); kv_ev_end();
}

void kv_in_mouse_button(double x, double y, int button, int down, int istouch)
{
  mx = x; my = y;
  if (button >= 1 && button <= 16) {
    if (down) mbuttons |= 1 << button; else mbuttons &= ~(1 << button);
  }
  kv_ev_begin(down ? "mousepressed" : "mousereleased");
  kv_ev_num(x); kv_ev_num(y); kv_ev_num(button); kv_ev_bool(istouch);
  kv_ev_end();
}

/* a click at a point in GAME coordinates (no view mapping): buttons that press a fixed HUD spot */
void kv_in_tap_game(double x, double y)
{
  mx = x; my = y;
  kv_ev_begin("mousemoved"); kv_ev_num(x); kv_ev_num(y); kv_ev_num(0); kv_ev_num(0); kv_ev_bool(0); kv_ev_end();
  kv_ev_begin("mousepressed"); kv_ev_num(x); kv_ev_num(y); kv_ev_num(1); kv_ev_bool(0); kv_ev_end();
  kv_ev_begin("mousereleased"); kv_ev_num(x); kv_ev_num(y); kv_ev_num(1); kv_ev_bool(0); kv_ev_end();
}

void kv_in_wheel(double dx, double dy) { kv_ev_begin("wheelmoved"); kv_ev_num(dx); kv_ev_num(dy); kv_ev_end(); }
void kv_in_focus(int on) { kv_ev_begin("focus"); kv_ev_bool(on); kv_ev_end(); }
void kv_in_resize(int w, int h) { kv_ev_begin("resize"); kv_ev_num(w); kv_ev_num(h); kv_ev_end(); }
void kv_in_quit(void) { kv_ev_begin("quit"); kv_ev_end(); }

static int ms_getPosition(lua_State *L) { lua_pushnumber(L, mx); lua_pushnumber(L, my); return 2; }
static int ms_getX(lua_State *L) { lua_pushnumber(L, mx); return 1; }
static int ms_getY(lua_State *L) { lua_pushnumber(L, my); return 1; }
static int ms_setPosition(lua_State *L)
{
  mx = luaL_checknumber(L, 1); my = luaL_checknumber(L, 2);
  kv_plat_mouse_set_pos((int)mx, (int)my);
  return 0;
}
static int ms_setX(lua_State *L) { mx = luaL_checknumber(L, 1); kv_plat_mouse_set_pos((int)mx, (int)my); return 0; }
static int ms_setY(lua_State *L) { my = luaL_checknumber(L, 1); kv_plat_mouse_set_pos((int)mx, (int)my); return 0; }
static int ms_isDown(lua_State *L)
{
  int i, n = lua_gettop(L);
  for (i = 1; i <= n; i++) {
    int b = (int)luaL_checknumber(L, i);
    if (b >= 1 && b <= 16 && (mbuttons & (1 << b))) { lua_pushboolean(L, 1); return 1; }
  }
  lua_pushboolean(L, 0);
  return 1;
}
static int ms_setVisible(lua_State *L) { mvisible = lua_toboolean(L, 1); kv_plat_mouse_visible(mvisible); return 0; }
static int ms_isVisible(lua_State *L) { lua_pushboolean(L, mvisible); return 1; }
static int ms_setGrabbed(lua_State *L) { mgrab = lua_toboolean(L, 1); kv_plat_mouse_grab(mgrab); return 0; }
static int ms_isGrabbed(lua_State *L) { lua_pushboolean(L, mgrab); return 1; }
static int ms_setRelativeMode(lua_State *L) { mrel = lua_toboolean(L, 1); kv_plat_mouse_relative(mrel); return 0; }
static int ms_getRelativeMode(lua_State *L) { lua_pushboolean(L, mrel); return 1; }
static int ms_hasCursor(lua_State *L) { lua_pushboolean(L, 1); return 1; }
static int ms_isCursorSupported(lua_State *L) { lua_pushboolean(L, 1); return 1; }

/* Cursor objects are kept (the game makes hand cursors from images) but the system cursor stays on PC. */
static KvObj *cur_cursor;
static void cursor_destroy(KvObj *o) { free(o); }
static int ms_newCursor(lua_State *L)
{
  KvObj *c = (KvObj *)calloc(1, sizeof *c);
  kv_obj_init(c, KV_T_CURSOR, cursor_destroy);
  kv_stub_once(L, "love.mouse.newCursor (custom cursor image not shown)");
  kv_push_obj(L, c);
  return 1;
}
static int ms_getSystemCursor(lua_State *L) { return ms_newCursor(L); }
static int ms_setCursor(lua_State *L)
{
  KvObj *c = lua_isnoneornil(L, 1) ? NULL : kv_check_obj(L, 1, KV_T_CURSOR);
  kv_obj_retain(c);
  kv_obj_release(cur_cursor);
  cur_cursor = c;
  return 0;
}
static int ms_getCursor(lua_State *L)
{
  if (!cur_cursor) return 0;
  kv_obj_retain(cur_cursor);
  kv_push_obj(L, cur_cursor);
  return 1;
}
static int cursor_getType(lua_State *L) { lua_pushstring(L, "image"); return 1; }

int kv_open_mouse(lua_State *L)
{
  static const luaL_Reg fns[] = {
    { "getPosition", ms_getPosition }, { "getX", ms_getX }, { "getY", ms_getY }, { "setPosition", ms_setPosition },
    { "setX", ms_setX }, { "setY", ms_setY }, { "isDown", ms_isDown }, { "setVisible", ms_setVisible },
    { "isVisible", ms_isVisible }, { "setGrabbed", ms_setGrabbed }, { "isGrabbed", ms_isGrabbed },
    { "setRelativeMode", ms_setRelativeMode }, { "getRelativeMode", ms_getRelativeMode }, { "hasCursor", ms_hasCursor },
    { "isCursorSupported", ms_isCursorSupported }, { "newCursor", ms_newCursor }, { "getSystemCursor", ms_getSystemCursor },
    { "setCursor", ms_setCursor }, { "getCursor", ms_getCursor }, { NULL, NULL }
  };
  static const luaL_Reg cm[] = { { "getType", cursor_getType }, { NULL, NULL } };
  kv_register_type(L, KV_T_CURSOR, cm);
  kv_new_module(L, "mouse", fns);
  return 0;
}

/* ------------------------------------------------------------------ touch */
#define MAXTOUCH 10
static struct { int64_t id; double x, y, p; int on; } touches[MAXTOUCH];

void kv_in_touch(int64_t id, double x, double y, double dx, double dy, double pressure, int phase)
{
  int i, slot = -1;
  for (i = 0; i < MAXTOUCH; i++) if (touches[i].on && touches[i].id == id) slot = i;
  if (slot < 0 && phase == 0)
    for (i = 0; i < MAXTOUCH && slot < 0; i++) if (!touches[i].on) slot = i;
  if (slot >= 0) {
    touches[slot].id = id; touches[slot].x = x; touches[slot].y = y; touches[slot].p = pressure;
    touches[slot].on = phase != 2;
  }
  kv_ev_begin(phase == 0 ? "touchpressed" : phase == 1 ? "touchmoved" : "touchreleased");
  kv_ev_num((double)id); kv_ev_num(x); kv_ev_num(y); kv_ev_num(dx); kv_ev_num(dy); kv_ev_num(pressure);
  kv_ev_end();
}

static int tc_getTouches(lua_State *L)
{
  int i, n = 0;
  lua_newtable(L);
  for (i = 0; i < MAXTOUCH; i++) if (touches[i].on) { lua_pushnumber(L, (double)touches[i].id); lua_rawseti(L, -2, ++n); }
  return 1;
}
static int tc_find(lua_State *L)
{
  double id = luaL_checknumber(L, 1);
  int i;
  for (i = 0; i < MAXTOUCH; i++) if (touches[i].on && (double)touches[i].id == id) return i;
  return luaL_error(L, "Invalid active touch ID.");
}
static int tc_getPosition(lua_State *L) { int i = tc_find(L); lua_pushnumber(L, touches[i].x); lua_pushnumber(L, touches[i].y); return 2; }
static int tc_getPressure(lua_State *L) { int i = tc_find(L); lua_pushnumber(L, touches[i].p); return 1; }

int kv_open_touch(lua_State *L)
{
  static const luaL_Reg fns[] = {
    { "getTouches", tc_getTouches }, { "getPosition", tc_getPosition }, { "getPressure", tc_getPressure }, { NULL, NULL }
  };
  kv_new_module(L, "touch", fns);
  return 0;
}

/* ------------------------------------------------------------------ joystick */
#define MAXJOY 4
#define JAXES 8
#define JBUTTONS 32
static const char *gp_axis_names[] = { "leftx", "lefty", "rightx", "righty", "triggerleft", "triggerright", NULL };
static const char *gp_button_names[] = {
  "a", "b", "x", "y", "back", "guide", "start", "leftstick", "rightstick", "leftshoulder", "rightshoulder",
  "dpup", "dpdown", "dpleft", "dpright", NULL
};
struct KvJoystick {
  KvObj o;
  int id, connected, gamepad, naxes, nbuttons, nhats;
  char name[64], guid[64];
  double axes[JAXES], gp_axes[6];
  int buttons[JBUTTONS], gp_buttons[16];
  double vib_l, vib_r;
};
static KvJoystick *joys[MAXJOY];
static int (*vib_hook)(int, double, double, double);

static void joy_destroy(KvObj *o) { free(o); }
void kv_joy_set_vibration_hook(int (*fn)(int, double, double, double)) { vib_hook = fn; }

static KvJoystick *joy_by_id(int id)
{
  int i;
  for (i = 0; i < MAXJOY; i++) if (joys[i] && joys[i]->id == id && joys[i]->connected) return joys[i];
  return NULL;
}

KvJoystick *kv_joy_add(int id, const char *name, const char *guid, int is_gamepad, int naxes, int nbuttons, int nhats)
{
  int i;
  KvJoystick *j = NULL;
  for (i = 0; i < MAXJOY && !j; i++) if (joys[i] && strcmp(joys[i]->guid, guid) == 0 && !joys[i]->connected) j = joys[i];
  for (i = 0; i < MAXJOY && !j; i++) if (!joys[i]) {
    j = joys[i] = (KvJoystick *)calloc(1, sizeof *j);
    kv_obj_init(&j->o, KV_T_JOYSTICK, joy_destroy);
  }
  if (!j) return NULL;
  j->id = id; j->connected = 1; j->gamepad = is_gamepad;
  j->naxes = naxes; j->nbuttons = nbuttons; j->nhats = nhats;
  snprintf(j->name, sizeof j->name, "%s", name);
  snprintf(j->guid, sizeof j->guid, "%s", guid);
  kv_ev_begin("joystickadded"); kv_ev_obj(&j->o); kv_ev_end();
  return j;
}

void kv_joy_remove(int id)
{
  KvJoystick *j = joy_by_id(id);
  if (!j) return;
  j->connected = 0;
  kv_ev_begin("joystickremoved"); kv_ev_obj(&j->o); kv_ev_end();
}

void kv_joy_axis(int id, int axis, double v)
{
  KvJoystick *j = joy_by_id(id);
  if (!j || axis < 0 || axis >= JAXES) return;
  j->axes[axis] = v;
  kv_ev_begin("joystickaxis"); kv_ev_obj(&j->o); kv_ev_num(axis + 1); kv_ev_num(v); kv_ev_end();
}

void kv_joy_button(int id, int button, int down)
{
  KvJoystick *j = joy_by_id(id);
  if (!j || button < 0 || button >= JBUTTONS) return;
  j->buttons[button] = down;
  kv_ev_begin(down ? "joystickpressed" : "joystickreleased"); kv_ev_obj(&j->o); kv_ev_num(button + 1); kv_ev_end();
}

static int name_index(const char **names, const char *n)
{
  int i;
  for (i = 0; names[i]; i++) if (strcmp(names[i], n) == 0) return i;
  return -1;
}

void kv_joy_gp_axis(int id, const char *axis, double v)
{
  KvJoystick *j = joy_by_id(id);
  int i = name_index(gp_axis_names, axis);
  if (!j || i < 0) return;
  j->gp_axes[i] = v;
  kv_ev_begin("gamepadaxis"); kv_ev_obj(&j->o); kv_ev_str(axis); kv_ev_num(v); kv_ev_end();
}

void kv_joy_gp_button(int id, const char *button, int down)
{
  KvJoystick *j = joy_by_id(id);
  int i = name_index(gp_button_names, button);
  if (!j || i < 0) return;
  j->gp_buttons[i] = down;
  kv_ev_begin(down ? "gamepadpressed" : "gamepadreleased"); kv_ev_obj(&j->o); kv_ev_str(button); kv_ev_end();
}

/* one userdata per joystick, so the game can use them as table keys */
void kv_joy_push(lua_State *L, KvObj *o)
{
  lua_getfield(L, LUA_REGISTRYINDEX, "kv.joycache");
  if (lua_isnil(L, -1)) {
    lua_pop(L, 1);
    lua_newtable(L);
    lua_pushvalue(L, -1);
    lua_setfield(L, LUA_REGISTRYINDEX, "kv.joycache");
  }
  lua_pushlightuserdata(L, o);
  lua_rawget(L, -2);
  if (lua_isnil(L, -1)) {
    lua_pop(L, 1);
    kv_obj_retain(o);
    kv_push_obj(L, o);
    lua_pushlightuserdata(L, o);
    lua_pushvalue(L, -2);
    lua_rawset(L, -4);
  }
  lua_remove(L, -2);
}

#define JOY(L) ((KvJoystick *)kv_check_obj(L, 1, KV_T_JOYSTICK))
static int js_getName(lua_State *L) { lua_pushstring(L, JOY(L)->name); return 1; }
static int js_getID(lua_State *L) { KvJoystick *j = JOY(L); lua_pushinteger(L, j->id + 1); lua_pushinteger(L, j->id + 1); return 2; }
static int js_getGUID(lua_State *L) { lua_pushstring(L, JOY(L)->guid); return 1; }
static int js_isConnected(lua_State *L) { lua_pushboolean(L, JOY(L)->connected); return 1; }
static int js_isGamepad(lua_State *L) { lua_pushboolean(L, JOY(L)->gamepad); return 1; }
static int js_getAxisCount(lua_State *L) { lua_pushinteger(L, JOY(L)->naxes); return 1; }
static int js_getButtonCount(lua_State *L) { lua_pushinteger(L, JOY(L)->nbuttons); return 1; }
static int js_getHatCount(lua_State *L) { lua_pushinteger(L, JOY(L)->nhats); return 1; }
static int js_getAxis(lua_State *L)
{
  KvJoystick *j = JOY(L);
  int a = (int)luaL_checknumber(L, 2) - 1;
  lua_pushnumber(L, (a >= 0 && a < JAXES) ? j->axes[a] : 0);
  return 1;
}
static int js_getAxes(lua_State *L)
{
  KvJoystick *j = JOY(L);
  int i;
  for (i = 0; i < j->naxes && i < JAXES; i++) lua_pushnumber(L, j->axes[i]);
  return i;
}
static int js_isDown(lua_State *L)
{
  KvJoystick *j = JOY(L);
  int i, n = lua_gettop(L);
  for (i = 2; i <= n; i++) {
    int b = (int)luaL_checknumber(L, i) - 1;
    if (b >= 0 && b < JBUTTONS && j->buttons[b]) { lua_pushboolean(L, 1); return 1; }
  }
  lua_pushboolean(L, 0);
  return 1;
}
static int js_getHat(lua_State *L) { lua_pushstring(L, "c"); return 1; }
static int js_getGamepadAxis(lua_State *L)
{
  KvJoystick *j = JOY(L);
  int i = name_index(gp_axis_names, luaL_checkstring(L, 2));
  lua_pushnumber(L, i >= 0 ? j->gp_axes[i] : 0);
  return 1;
}
static int js_isGamepadDown(lua_State *L)
{
  KvJoystick *j = JOY(L);
  int i, n = lua_gettop(L);
  for (i = 2; i <= n; i++) {
    int b = name_index(gp_button_names, luaL_checkstring(L, i));
    if (b >= 0 && j->gp_buttons[b]) { lua_pushboolean(L, 1); return 1; }
  }
  lua_pushboolean(L, 0);
  return 1;
}
static int js_isVibrationSupported(lua_State *L) { (void)JOY(L); lua_pushboolean(L, vib_hook != NULL); return 1; }
static int js_setVibration(lua_State *L)
{
  KvJoystick *j = JOY(L);
  j->vib_l = luaL_optnumber(L, 2, 0);
  j->vib_r = luaL_optnumber(L, 3, j->vib_l);
  lua_pushboolean(L, vib_hook ? vib_hook(j->id, j->vib_l, j->vib_r, luaL_optnumber(L, 4, -1)) : 0);
  return 1;
}
static int js_getVibration(lua_State *L) { KvJoystick *j = JOY(L); lua_pushnumber(L, j->vib_l); lua_pushnumber(L, j->vib_r); return 2; }

static int jm_getJoysticks(lua_State *L)
{
  int i, n = 0;
  lua_newtable(L);
  for (i = 0; i < MAXJOY; i++) if (joys[i] && joys[i]->connected) { kv_joy_push(L, &joys[i]->o); lua_rawseti(L, -2, ++n); }
  return 1;
}
static int jm_getJoystickCount(lua_State *L)
{
  int i, n = 0;
  for (i = 0; i < MAXJOY; i++) if (joys[i] && joys[i]->connected) n++;
  lua_pushinteger(L, n);
  return 1;
}
static int jm_true(lua_State *L) { lua_pushboolean(L, 1); return 1; }
static int jm_saveGamepadMappings(lua_State *L) { lua_pushstring(L, ""); return 1; }

int kv_open_joystick(lua_State *L)
{
  static const luaL_Reg fns[] = {
    { "getJoysticks", jm_getJoysticks }, { "getJoystickCount", jm_getJoystickCount },
    { "loadGamepadMappings", jm_true }, { "setGamepadMapping", jm_true }, { "saveGamepadMappings", jm_saveGamepadMappings },
    { NULL, NULL }
  };
  static const luaL_Reg jm[] = {
    { "getName", js_getName }, { "getID", js_getID }, { "getGUID", js_getGUID }, { "isConnected", js_isConnected },
    { "isGamepad", js_isGamepad }, { "getAxisCount", js_getAxisCount }, { "getButtonCount", js_getButtonCount },
    { "getHatCount", js_getHatCount }, { "getAxis", js_getAxis }, { "getAxes", js_getAxes }, { "isDown", js_isDown },
    { "getHat", js_getHat }, { "getGamepadAxis", js_getGamepadAxis }, { "isGamepadDown", js_isGamepadDown },
    { "isVibrationSupported", js_isVibrationSupported }, { "setVibration", js_setVibration },
    { "getVibration", js_getVibration }, { NULL, NULL }
  };
  kv_register_type(L, KV_T_JOYSTICK, jm);
  kv_new_module(L, "joystick", fns);
  return 0;
}
