#ifndef WAVE_PLAY_CLOCK_H
#define WAVE_PLAY_CLOCK_H
#include <stdint.h>

/* The next queued sample is at 'pts' in the media timeline. Its device
 * latency is measured in real milliseconds, even during time stretching.
 * Correct the monotonic anchor gradually. The player handles discontinuities,
 * initial buffering, seeks and explicit pauses separately. */
static inline int wave_clock_step(int pts, int clock, int speed, int delay)
{
    if (delay <= 0 || delay > 200 || speed < 50 || speed > 200) return 0;
    int64_t skew = ((int64_t)pts - clock) * 100 / speed - delay;
    if (skew < -150 || skew > 150 || (skew >= -5 && skew <= 5)) return 0;
    int step = (int)(skew / 3);
    return step > 4 ? 4 : step < -3 ? -3 : step;
}
#endif
