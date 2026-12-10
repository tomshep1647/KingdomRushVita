/* mkdxt: PNG -> DXT5 DDS for the Vita's game data (our own tool; the outputs are game data and stay in build/).
   usage: mkdxt SRC_ROOT OUT_ROOT REL... : reads SRC_ROOT/REL, writes OUT_ROOT/REL (same name: the game asks for .png,
   klove recognises the DDS by its content). Prints one line per file with the error (PSNR) against the PNG. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/stat.h>
#include <errno.h>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include "stb_image.h"
#include "../src/kv/kv_dxt.h"

static void mkdirs(char *path)
{
  char *p;
  for (p = path + 1; *p; p++)
    if (*p == '/') { *p = 0; mkdir(path, 0755); *p = '/'; }
}

int main(int argc, char **argv)
{
  int i, fails = 0;
  if (argc < 4) { fprintf(stderr, "usage: mkdxt SRC_ROOT OUT_ROOT REL...\n"); return 2; }
  for (i = 3; i < argc; i++) {
    char src[4096], dst[4096];
    int w, h, c, k;
    uint8_t *px, *blk, *back, hdr[KV_DDS_HEADER];
    size_t n, j;
    double se = 0, cnt = 0, psnr;
    FILE *f;
    snprintf(src, sizeof src, "%s/%s", argv[1], argv[i]);
    snprintf(dst, sizeof dst, "%s/%s", argv[2], argv[i]);
    px = stbi_load(src, &w, &h, &c, 4);
    if (!px) { fprintf(stderr, "mkdxt: %s: %s\n", src, stbi_failure_reason()); fails++; continue; }
    n = kv_dxt5_size(w, h);
    blk = malloc(n); back = malloc((size_t)w * h * 4);
    kv_dxt5_encode(px, w, h, blk);
    kv_dxt5_decode(blk, w, h, back);
    for (j = 0; j < (size_t)w * h; j++) {   /* colour error only where the texel is visible, weighted by alpha */
      double a = px[j * 4 + 3] / 255.0;
      for (k = 0; k < 3; k++) { double d = (double)px[j * 4 + k] - back[j * 4 + k]; se += d * d * a; }
      { double d = (double)px[j * 4 + 3] - back[j * 4 + 3]; se += d * d; }
      cnt += 3 * a + 1;
    }
    psnr = se > 0 ? 10 * log10(255.0 * 255.0 / (se / cnt)) : 99;
    kv_dds_header(hdr, w, h);
    mkdirs(dst);
    f = fopen(dst, "wb");
    if (!f || fwrite(hdr, 1, sizeof hdr, f) != sizeof hdr || fwrite(blk, 1, n, f) != n || fclose(f) != 0) {
      fprintf(stderr, "mkdxt: %s: write failed: %s\n", dst, strerror(errno)); fails++;
    } else
      printf("%s %dx%d rgba %lu KB -> dxt5 %lu KB, psnr %.1f dB\n", argv[i], w, h,
             (unsigned long)((size_t)w * h * 4 / 1024), (unsigned long)(n / 1024), psnr);
    stbi_image_free(px); free(blk); free(back);
  }
  return fails ? 1 : 0;
}
