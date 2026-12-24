#ifndef HMH_GAIN_H
#define HMH_GAIN_H
#include <stdint.h>
#include <stddef.h>
/* Apply integer volume 0..100 to signed PCM16. Return the unsigned peak,
 * including +32768 when an input sample is at the negative limit. */
int pcm_gain(int16_t *samples,size_t count,unsigned volume);
int pcm_reference(int16_t *samples,size_t count,unsigned volume);
#endif
