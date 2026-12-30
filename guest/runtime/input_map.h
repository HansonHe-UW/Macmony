// The host tablet is absolute. The guest mouse reports relative deltas.
// Round once, then use the same integer coordinates for every delta.
#pragma once
#include <stdint.h>
static inline int screen_position(int v,int min,int max,int span) {
    if(max<=min || span<=1 || v<=min)return 0;
    if(v>=max)return span-1;
    int64_t range=(int64_t)max-min;
    return (int)((((int64_t)v-min)*(span-1)+range/2)/range);
}
static inline int screen_delta(int from,int to,int span) {
    if(from==to)return 0;
    // Droidmony Mouse.step: saturate at the edge to correct accumulated drift.
    return to-from+(to==0?1-span:to==span-1?span-1:0);
}
