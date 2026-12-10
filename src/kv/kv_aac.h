/* KVAA music files (AAC-LC in ADTS, tools/mkaac.py) decoded by the Vita's hardware decoder (kv_aac.c) */
#ifndef KV_AAC_H
#define KV_AAC_H
#include <stddef.h>
#include <stdint.h>

typedef struct KvAac KvAac;
int kv_aac_is_kvaa(const uint8_t *b, size_t len);
/* b must stay alive while the decoder is open; frames = exact length (encoder delay and padding removed) */
KvAac *kv_aac_open(const uint8_t *b, size_t len, int *channels, int *rate, long *frames, char *err, size_t errlen);
int kv_aac_read(KvAac *a, int16_t *out_stereo, int max_frames);   /* interleaved stereo; 0 at the end */
void kv_aac_seek(KvAac *a, long frame);
void kv_aac_close(KvAac *a);
#endif
