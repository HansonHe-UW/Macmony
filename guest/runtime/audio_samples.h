#pragma once
#include <stdint.h>
#include <string.h>

// Formats in Droidmony's D_AUDIO. The wire format is always little-endian S16 stereo.
static inline unsigned audio_bytes(unsigned fmt){
    return fmt==1?2:fmt==3?3:fmt==2||fmt==4?4:0;
}
static inline int16_t audio_sample(const uint8_t *p,unsigned fmt){
    if(fmt==2){
        float f;
        memcpy(&f,p,4);
        if(f!=f)return 0;
        if(f>=1)return 32767;
        if(f<=-1)return -32768;
        return (int16_t)(f*32768.f);
    }
    int16_t sample;
    memcpy(&sample,p+audio_bytes(fmt)-2,2);
    return sample;
}
static inline void audio_stereo(int16_t *out,const uint8_t *data,unsigned capacity,
                                unsigned start,unsigned frames,unsigned channels,unsigned fmt){
    unsigned bytes=audio_bytes(fmt);
    for(unsigned i=0;i<frames;i++){
        const uint8_t *p=data+((start+i)%capacity)*channels*bytes;
        out[2*i]=audio_sample(p,fmt);
        out[2*i+1]=channels>1?audio_sample(p+bytes,fmt):out[2*i];
    }
}
