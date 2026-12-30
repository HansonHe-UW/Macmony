#include <assert.h>
#include <limits.h>
#include <math.h>
#include "audio_samples.h"

int main(){
    assert(!audio_bytes(0) && !audio_bytes(5) && audio_bytes(2)==4);
    int16_t result[8]{};
    // Two channels, physical wrap and a wrapping 32-bit read counter.
    const int16_t samples[]={1,2,3,4,5,6,-32768,32767};
    audio_stereo(result,(const uint8_t*)samples,4,UINT32_MAX,3,2,1);
    const int16_t expected[]={-32768,32767,1,2,3,4};
    assert(!memcmp(result,expected,sizeof expected));
    const uint8_t mono24[]={0xff,0xff,0x7f,0,0,0x80};
    audio_stereo(result,mono24,2,0,2,1,3);
    assert(result[0]==32767 && result[1]==32767 && result[2]==-32768 && result[3]==-32768);
    const int32_t pcm32[]={INT_MIN,INT_MAX};
    audio_stereo(result,(const uint8_t*)pcm32,1,0,1,2,4);
    assert(result[0]==-32768 && result[1]==32767);
    const float fp[]={-1.25f,-0.5f,0.5f,1,INFINITY,NAN,0,0};
    audio_stereo(result,(const uint8_t*)fp,4,0,4,2,2);
    const int16_t floats[]={-32768,-16384,16384,32767,32767,0,0,0};
    assert(!memcmp(result,floats,sizeof floats));
}
