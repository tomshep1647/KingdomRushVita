/* unit test for src/kv/kv_stick.c: drift at rest gives exactly 0, a real push still works */
#include <math.h>
#include <stdio.h>
#include "../src/kv/kv_stick.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

int main(void)
{
  KvStick s;
  double x, y;
  unsigned long long t = 0;
  int i;
  /* 1: stick resting at (150,110): 17%/14% off centre, beyond the old 15% axis cut; with jitter +-2 */
  kv_stick_init(&s, 0.25);
  for (i = 0; i < 300; i++, t += 16667) {
    kv_stick_update(&s, 150 + (i % 5) - 2, 110 + (i % 3) - 1, t, &x, &y);
    CHECK(x == 0 && y == 0, "drift at rest moved: %d %f %f", i, x, y);
  }
  /* 2: a full push right from that rest still reads close to 1 */
  kv_stick_update(&s, 255, 110, t, &x, &y);
  CHECK(x > 0.8 && fabs(y) < 0.1, "full push right: %f %f", x, y);
  /* 3: drift appearing later (stick was centred, then rests at 160,128 = 25%) is learned after 1.5 s */
  kv_stick_init(&s, 0.25); t = 0;
  for (i = 0; i < 30; i++, t += 16667) kv_stick_update(&s, 128, 128, t, &x, &y);
  for (i = 0; i < 200; i++, t += 16667) kv_stick_update(&s, 162, 128, t, &x, &y);
  CHECK(x == 0 && y == 0, "late drift not learned: %f %f (rest %f %f)", x, y, s.cx, s.cy);
  /* 4: a deliberate held half push (to 200) is not taken as drift */
  kv_stick_init(&s, 0.25); t = 0;
  for (i = 0; i < 300; i++, t += 16667) kv_stick_update(&s, i < 10 ? 128 : 200, 128, t, &x, &y);
  CHECK(x > 0.3, "held push was swallowed: %f", x);
  /* 5: inside the round dead zone diagonally */
  kv_stick_init(&s, 0.25);
  kv_stick_update(&s, 128, 128, 0, &x, &y);
  kv_stick_update(&s, 128 + 21, 128 + 21, 16667, &x, &y);   /* 0.23 radius */
  CHECK(x == 0 && y == 0, "diagonal inside dead zone: %f %f", x, y);
  printf(fails ? "stick test FAILED\n" : "stick test passed\n");
  return fails != 0;
}
