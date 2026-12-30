#pragma once
#include <stdint.h>

// Compositor buffers are premultiplied RGBA. Solid colors and RGBX have
// no pixel alpha. Global opacity applies even to layers with blending off.
static inline uint32_t hr_opacity(float alpha){
    if(!(alpha>0))return 0;
    return alpha>=1?255:(uint32_t)(alpha*255.f+.5f);
}
static inline uint32_t hr_over(uint32_t source,uint32_t background,uint32_t opacity,bool opaque){
    const uint32_t a=opaque?255:source>>24;
    if(!a||!opacity)return background;
    if(a==255&&opacity==255)return source|0xff000000U;
    const uint32_t remaining=255-(a*opacity+127)/255;
    uint32_t out=0xff000000U;
    for(int k=0;k<24;k+=8){
        const uint32_t channel=(((source>>k)&255)*opacity+((background>>k)&255)*remaining+127)/255;
        out|=(channel>255?255:channel)<<k;
    }
    return out;
}
