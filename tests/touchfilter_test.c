/* unit test for src/kv/kv_touchfilter.c */
#include <stdio.h>
#include "../src/kv/kv_touchfilter.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

int main(void)
{
  KvTouchFilter f;
  KvTouchPt in[4], out[KV_TF_MAX];
  KvTfOut o;
  unsigned long long t = 0;
  int i, n, cancels = 0, ghosts = 0;
  kv_tf_init(&f, 1);
  /* 1: a ghost at (200,270) that never moves: delivered at first, cancelled once at 1.5 s, then dropped */
  for (i = 0; i < 180; i++, t += 16667) {
    in[0].id = 5; in[0].x = 200; in[0].y = 270;
    n = kv_tf_filter(&f, in, 1, t, out, &o);
    cancels += o.ncancel; ghosts += o.nnew_ghosts;
    if (t >= 1600000) CHECK(n == 0, "ghost still delivered at t=%llu", t);
  }
  CHECK(cancels == 1 && ghosts == 1, "ghost cancel %d found %d", cancels, ghosts);
  /* 2: with the ghost still there, a real finger elsewhere comes through alone (no pinch) */
  for (i = 0; i < 10; i++, t += 16667) {
    in[0].id = 5; in[0].x = 200; in[0].y = 270;
    in[1].id = 6; in[1].x = 600 + (i & 1); in[1].y = 300;
    n = kv_tf_filter(&f, in, 2, t, out, &o);
    CHECK(n == 1 && out[0].id == 6, "real finger with ghost: n=%d", n);
  }
  in[0].id = 5; kv_tf_filter(&f, in, 1, t, out, &o); t += 16667;   /* finger up */
  kv_tf_filter(&f, in, 0, t, out, &o); t += 16667;                  /* ghost gone too */
  /* 3: the ghost comes back at the same spot: held back at once, never delivered, no tap when it lifts late */
  for (i = 0; i < 120; i++, t += 16667) {
    in[0].id = 7; in[0].x = 201; in[0].y = 271;
    n = kv_tf_filter(&f, in, 1, t, out, &o);
    CHECK(n == 0 && o.ncancel == 0, "returning ghost delivered: i=%d n=%d", i, n);
  }
  n = kv_tf_filter(&f, in, 0, t, out, &o); t += 16667;
  CHECK(o.ntaps == 0, "late-lifting ghost became a tap");
  /* 4: a real quick tap on the ghost spot is passed on as a tap when it lifts */
  for (i = 0; i < 6; i++, t += 16667) { in[0].id = 8; in[0].x = 199; in[0].y = 270; kv_tf_filter(&f, in, 1, t, out, &o); }
  kv_tf_filter(&f, in, 0, t, out, &o); t += 16667;
  CHECK(o.ntaps == 1 && o.taps[0].x == 199, "quick tap on ghost spot lost: %d", o.ntaps);
  /* 5: a normal tap elsewhere is delivered straight away; a drag is delivered all along */
  in[0].id = 9; in[0].x = 700; in[0].y = 100;
  n = kv_tf_filter(&f, in, 1, t, out, &o); t += 16667;
  CHECK(n == 1, "normal tap not delivered");
  for (i = 0; i < 120; i++, t += 16667) { in[0].x = 700 + i; n = kv_tf_filter(&f, in, 1, t, out, &o); CHECK(n == 1, "drag dropped at %d", i); }
  kv_tf_filter(&f, in, 0, t, out, &o);
  /* 6: switched off: everything passes */
  kv_tf_init(&f, 0);
  for (i = 0; i < 200; i++) { in[0].id = 1; in[0].x = 200; in[0].y = 270; n = kv_tf_filter(&f, in, 1, i * 16667ULL, out, &o); }
  CHECK(n == 1, "disabled filter dropped a touch");
  printf(fails ? "touch filter test FAILED\n" : "touch filter test passed\n");
  return fails != 0;
}
