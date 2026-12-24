/* One-time cold-boot setup for HMH's RAM-backed /run.
 * Touch playback only, leave configured levels and all capture controls alone.
 * A typical HDA controller powers up at the minimum level with mute asserted. */
#include <alsa/asoundlib.h>
#include <stdio.h>
#include <string.h>

static int playback_control(const char *name)
{
    static const char *const names[]={"Master","PCM","Front","Speaker","Headphone","Line Out",NULL};
    for(int i=0;names[i];i++) if(!strcmp(name,names[i])) return 1;
    return 0;
}
static void initialize(snd_mixer_elem_t *elem)
{
    const char *name=snd_mixer_selem_get_name(elem);
    if(!snd_mixer_selem_is_active(elem) || !playback_control(name) ||
       snd_mixer_selem_has_common_volume(elem) || snd_mixer_selem_has_common_switch(elem))
        return;
    int vol=snd_mixer_selem_has_playback_volume(elem);
    int on=snd_mixer_selem_has_playback_switch(elem);
    if(!vol && !on) return;
    long lo=0,hi=0;
    if(vol && snd_mixer_selem_get_playback_volume_range(elem,&lo,&hi)<0) return;
    for(int c=0;c<=SND_MIXER_SCHN_LAST;c++) {
        if(!snd_mixer_selem_has_playback_channel(elem,c)) continue;
        int open=0;
        long level=lo;
        if(on && (snd_mixer_selem_get_playback_switch(elem,c,&open)<0 || open)) return;
        if(vol && (snd_mixer_selem_get_playback_volume(elem,c,&level)<0 || level!=lo)) return;
    }
    /* Apply a conservative output level before opening the switch. */
    if(vol && hi>lo) {
        long db_min,db_max;
        int rc=-1;
        if(snd_mixer_selem_get_playback_dB_range(elem,&db_min,&db_max)>=0 &&
           db_min<=-1200 && db_max>=-1200) {
            rc=snd_mixer_selem_set_playback_dB_all(elem,-1200,-1);
        }
        if(rc<0) rc=snd_mixer_selem_set_playback_volume_all(elem,lo+(hi-lo)*2/3);
        if(rc<0) return;
    }
    if(on) snd_mixer_selem_set_playback_switch_all(elem,1);
}
int main(void)
{
    int index=-1;
    while(snd_card_next(&index)>=0 && index>=0) {
        char dev[32];
        snprintf(dev,sizeof dev,"hw:%d",index);
        snd_mixer_t *mix=NULL;
        if(snd_mixer_open(&mix,0)<0) continue;
        if(snd_mixer_attach(mix,dev)>=0 && snd_mixer_selem_register(mix,NULL,NULL)>=0 &&
           snd_mixer_load(mix)>=0)
            for(snd_mixer_elem_t *e=snd_mixer_first_elem(mix);e;e=snd_mixer_elem_next(e))
                initialize(e);
        snd_mixer_close(mix);
    }
    return 0;
}
