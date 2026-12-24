#include "play_clock.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    assert(wave_clock_step(INT_MAX, INT_MIN, 100, 40) == 0);
    assert(wave_clock_step(INT_MIN, INT_MAX, 100, 40) == 0);
    assert(wave_clock_step(500, 100, 100, 40) == 0);
    assert(wave_clock_step(120, 100, 100, 0) == 0);
    assert(wave_clock_step(120, 100, 0, 80) == 0);
    assert(wave_clock_step(120, 100, 100, 201) == 0);
    assert(wave_clock_step(189, 100, 100, 85) == 0);
    assert(wave_clock_step(180, 100, 100, 85) == 0);
    assert(wave_clock_step(240, 100, 100, 85) == 4);
    assert(wave_clock_step(110, 100, 100, 85) == -3);
    /* Feed one minute of synthetic hardware timestamps, without audio.
     * Simulate both clock directions, an initial phase offset and noisy
     * pointer readings. The nominal device queue is 80 real milliseconds. */
    for (int speed=50; speed<=200; speed+=25) {
        for (int drift=-30; drift<=30; drift+=5) {
            int adjust=drift>=0?-45:45;
            for (int i=0; i<=3000; i++) {
                int play=i*20;
                int wall=play + play*drift/1000;
                int queue=80+(i%3-1)*2;
                int t=(wall+adjust)*speed/100;
                int pts=(play+80)*speed/100;
                int step=wave_clock_step(pts,t,speed,queue);
                assert(step>=-3 && step<=4);
                adjust+=step;
                if (i>=32) assert(abs(wall+adjust-play)<=10);
            }
        }
    }
    puts("PASS: PCM clock drift, 91 speed/skew combinations, jitter, discontinuities and bounds");
    return 0;
}
