/* Ghost-touch filter, platform-free (unit-tested on PC by tests/touchfilter_test.c).
 * The owner's Vita reports a touch on the front panel, centre-left, with nothing touching it (2026-12-10; charger
 * noise or the digitizer). With a real finger that makes two touches: the game saw a pinch and the map crept, and
 * taps did nothing. A real finger always wobbles a little; a ghost does not. So: a touch that stays within 3 px of
 * where it started for 1.5 s is a ghost: dropped (the caller releases it off-screen, so nothing is clicked) and its
 * spot remembered. Later touches at a remembered spot are held back while they stay still: if they move they are
 * passed on, if they lift within 1.5 s they are passed on as a tap, if they stay they are ghosts again. */
#include <math.h>
#include <string.h>
#include "kv_touchfilter.h"

#define GHOST_US 1500000ULL
#define STILL_PX 3.0f
#define SPOT_PX 12.0f

void kv_tf_init(KvTouchFilter *f, int enabled)
{
  memset(f, 0, sizeof *f);
  f->enabled = enabled;
}

static int near_ghost_spot(const KvTouchFilter *f, float x, float y)
{
  int i;
  for (i = 0; i < f->nghost_spots; i++) if (hypotf(x - f->gx[i], y - f->gy[i]) < SPOT_PX) return 1;
  return 0;
}

int kv_tf_filter(KvTouchFilter *f, const KvTouchPt *in, int n, unsigned long long ts, KvTouchPt *out, KvTfOut *o)
{
  int i, k, nout = 0;
  memset(o, 0, sizeof *o);
  if (!f->enabled) { for (i = 0; i < n && i < KV_TF_MAX; i++) out[i] = in[i]; return n < KV_TF_MAX ? n : KV_TF_MAX; }
  /* tracks whose touch is gone: a held-back touch that lifted quickly and never moved was a real tap */
  for (k = 0; k < KV_TF_MAX; k++) {
    KvTfTrack *t = &f->tr[k];
    int still = 0;
    if (!t->active) continue;
    for (i = 0; i < n; i++) if (in[i].id == t->id) still = 1;
    if (still) continue;
    if (t->held && !t->ghost && o->ntaps < KV_TF_MAX) { o->taps[o->ntaps].id = t->id; o->taps[o->ntaps].x = t->x; o->taps[o->ntaps].y = t->y; o->ntaps++; }
    t->active = 0;
  }
  for (i = 0; i < n && i < KV_TF_MAX; i++) {
    KvTfTrack *t = NULL;
    for (k = 0; k < KV_TF_MAX; k++) if (f->tr[k].active && f->tr[k].id == in[i].id) t = &f->tr[k];
    if (!t) {   /* a new touch */
      for (k = 0; k < KV_TF_MAX && f->tr[k].active; k++) {}
      if (k == KV_TF_MAX) { out[nout++] = in[i]; continue; }
      t = &f->tr[k];
      memset(t, 0, sizeof *t);
      t->active = 1; t->id = in[i].id; t->x0 = in[i].x; t->y0 = in[i].y; t->t0 = ts;
      t->held = near_ghost_spot(f, in[i].x, in[i].y);
    }
    t->x = in[i].x; t->y = in[i].y;
    if (!t->moved && hypotf(t->x - t->x0, t->y - t->y0) > STILL_PX) {
      t->moved = 1;
      t->held = 0;   /* it moved: a finger. Delivered from now on (the caller sees it as a new touch here) */
    }
    if (!t->moved && !t->ghost && ts - t->t0 >= GHOST_US) {
      t->ghost = 1;
      f->ghosts_found++;
      if (!t->held && o->ncancel < KV_TF_MAX) o->cancel_ids[o->ncancel++] = t->id;
      if (o->nnew_ghosts < KV_TF_MAX) { o->new_ghosts[o->nnew_ghosts].id = t->id; o->new_ghosts[o->nnew_ghosts].x = t->x0;
                                        o->new_ghosts[o->nnew_ghosts].y = t->y0; o->nnew_ghosts++; }
      if (!near_ghost_spot(f, t->x0, t->y0)) {
        int s = f->nghost_spots < 8 ? f->nghost_spots++ : 7;
        f->gx[s] = t->x0; f->gy[s] = t->y0;
      }
    }
    if (t->ghost || t->held) continue;
    out[nout++] = in[i];
  }
  return nout;
}
