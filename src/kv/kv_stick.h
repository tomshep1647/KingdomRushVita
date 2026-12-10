#ifndef KV_STICK_H
#define KV_STICK_H
#include <stdlib.h>
typedef struct {
  double cx, cy;            /* learned rest position (raw 0..255) */
  int have, hold_x, hold_y, recal;
  unsigned long long hold_since;
  double deadzone;          /* fraction of full travel, round */
} KvStick;
void kv_stick_init(KvStick *s, double deadzone);
/* raw 0..255 per axis + timestamp in us -> filtered -1..1 (0 inside the dead zone) */
void kv_stick_update(KvStick *s, int rx, int ry, unsigned long long ts, double *ox, double *oy);
#endif
