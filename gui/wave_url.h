#ifndef HMH_WAVE_URL_H
#define HMH_WAVE_URL_H

#include <stddef.h>
#define WAVE_URL 2048
enum WaveOrigin { W_BAD, W_BUILTIN, W_LOCAL, W_HTTP, W_HTTPS };
enum WaveKind { W_PAGE, W_IMAGE, W_VIDEO, W_AUDIO };

int wave_origin(const char *url);
int wave_resolve(char out[WAVE_URL], const char *base, const char *ref);
int wave_address(char out[WAVE_URL], const char *typed);
int wave_kind(const char *url);
int wave_decode_path(char *dst, size_t cap, const char *src);
int wave_file_url(char out[WAVE_URL], const char *path);
int wave_same_origin(const char *a,const char *b);
int wave_same_page(const char *a, const char *b);
int wave_urlsafe(const char *s);
#endif
