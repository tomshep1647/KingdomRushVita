/* Analog stick filter, platform-free (unit-tested on PC by tests/stick_test.c).
 * Worn Vita sticks rest off centre ("drift"): on the owner's Vita (2026-12-10) the map and the cursor ring moved with
 * hands off the controls. The old filter dropped only |axis| < 15% per axis, so a drifting stick read as a small push.
 * Now: the rest position is learned (first samples, then whenever the stick holds still near its rest for 1.5 s) and
 * subtracted, a round dead zone (default 25% of full travel) is cut out and the rest rescaled to 0..1. */
#include <math.h>
#include "kv_stick.h"

#define STILL_UNITS 3            /* raw units of wobble that still count as "not moving" */
#define STILL_US 1500000         /* held that long near rest -> that is the new rest */
#define RECAL_MAX 0.45           /* only re-learn rests within this distance of the centre: a real push is not drift */

void kv_stick_init(KvStick *s, double deadzone)
{
  s->cx = s->cy = 128; s->have = 0; s->deadzone = deadzone; s->hold_x = s->hold_y = -1000; s->hold_since = 0;
  s->recal = 0;
}

void kv_stick_update(KvStick *s, int rx, int ry, unsigned long long ts, double *ox, double *oy)
{
  double dx, dy, m, k;
  if (!s->have) {   /* first sample: rest here if near the centre */
    s->have = 1;
    if (fabs(rx - 128.0) < 127 * RECAL_MAX && fabs(ry - 128.0) < 127 * RECAL_MAX) { s->cx = rx; s->cy = ry; }
    s->hold_x = rx; s->hold_y = ry; s->hold_since = ts;
  } else if (abs(rx - s->hold_x) > STILL_UNITS || abs(ry - s->hold_y) > STILL_UNITS) {
    s->hold_x = rx; s->hold_y = ry; s->hold_since = ts;
  } else if (ts - s->hold_since > STILL_US && (rx != (int)s->cx || ry != (int)s->cy) &&
             hypot(rx - 128.0, ry - 128.0) < 127 * RECAL_MAX && hypot(rx - s->cx, ry - s->cy) < 127 * (s->deadzone + 0.25)) {
    s->cx = rx; s->cy = ry; s->recal++;   /* held still close to the old rest: the rest has moved (drift) */
  }
  /* scaled by the travel left on that side of the rest, so a full push still reads 1 with an off-centre rest */
  dx = (rx - s->cx) / (rx > s->cx ? 255 - s->cx : s->cx);
  dy = (ry - s->cy) / (ry > s->cy ? 255 - s->cy : s->cy);
  m = hypot(dx, dy);
  if (m <= s->deadzone) { *ox = *oy = 0; return; }
  k = (m > 1 ? 1 : m);
  k = (k - s->deadzone) / (1 - s->deadzone) / m;
  *ox = dx * k; *oy = dy * k;
  *ox = *ox > 1 ? 1 : *ox < -1 ? -1 : *ox;
  *oy = *oy > 1 ? 1 : *oy < -1 ? -1 : *oy;
}
