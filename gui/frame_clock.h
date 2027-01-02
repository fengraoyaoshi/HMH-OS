#ifndef HMH_FRAME_CLOCK_H
#define HMH_FRAME_CLOCK_H
#include <stdint.h>

/* All deadlines are absolute monotonic nanoseconds. A late wakeup should
 * not stretch every frame, or cause a burst of catch-up frames after idle. */
typedef struct { uint64_t next; unsigned hz; } FrameClock;
static inline void frame_issued(FrameClock *clock,uint64_t now,unsigned hz)
{
    uint64_t span=(1000000000ull+hz/2)/hz;
    if(clock->hz!=hz || clock->next>now || now-clock->next>span/2)
        clock->next=now;
    clock->next+=span;
    clock->hz=hz;
}
static inline uint64_t frame_wait(FrameClock clock,uint64_t now,uint64_t timer,int active)
{
    if(!active) return timer;
    if(clock.next<=now) return 0;
    uint64_t delta=clock.next-now;
    return delta<timer?delta:timer;
}
#endif
