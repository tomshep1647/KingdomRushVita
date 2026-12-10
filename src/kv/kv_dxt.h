/* DXT5 (BC3) encode/decode and single-level DDS files (kv_dxt.c) */
#ifndef KV_DXT_H
#define KV_DXT_H
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#define KV_DDS_HEADER 128
size_t kv_dxt5_size(int w, int h);                                     /* bytes of blocks for w x h */
void kv_dxt5_encode(const uint8_t *rgba, int w, int h, uint8_t *out);  /* rgba: w*h*4 */
void kv_dxt5_decode(const uint8_t *in, int w, int h, uint8_t *rgba);
void kv_dds_header(uint8_t hdr[KV_DDS_HEADER], int w, int h);
/* 1 if b is a DXT5 DDS we can use: sets w, h and blocks (pointing into b) */
int kv_dds_parse(const uint8_t *b, size_t len, int *w, int *h, const uint8_t **blocks);
#endif
