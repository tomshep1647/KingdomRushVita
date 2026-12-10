#ifndef KV_TOUCHFILTER_H
#define KV_TOUCHFILTER_H
/* Ghost-touch filter for the front panel (kv_touchfilter.c). Coordinates in screen pixels (960x544). */
#define KV_TF_MAX 8
typedef struct { int id; float x, y; } KvTouchPt;
typedef struct {
  int id, active, ghost, held, moved;
  float x0, y0, x, y;
  unsigned long long t0;
} KvTfTrack;
typedef struct {
  int enabled, nghost_spots, ghosts_found;
  float gx[8], gy[8];          /* spots where ghosts were seen: unmoved touches there are held back */
  KvTfTrack tr[KV_TF_MAX];
} KvTouchFilter;
/* what the caller must do besides delivering the filtered list */
typedef struct {
  int cancel_ids[KV_TF_MAX], ncancel;     /* delivered touches now found to be ghosts: release them off-screen */
  KvTouchPt taps[KV_TF_MAX]; int ntaps;   /* held-back touches that lifted quickly: deliver as a tap (down + up) */
  KvTouchPt new_ghosts[KV_TF_MAX]; int nnew_ghosts;   /* for the log */
} KvTfOut;
void kv_tf_init(KvTouchFilter *f, int enabled);
/* in: this sample's reports; out: the reports to deliver (n returned), plus actions in *o */
int kv_tf_filter(KvTouchFilter *f, const KvTouchPt *in, int n, unsigned long long ts_us, KvTouchPt *out, KvTfOut *o);
#endif
