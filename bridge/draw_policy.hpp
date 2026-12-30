#pragma once
// Count the clipped output pixels, not the size of the whole framebuffer.
// Tiny passes pay the same two VM crossings and synchronization as large ones.
static inline bool hrLargeDraw(unsigned w,unsigned h){
    return (unsigned long long)w*h>=32768;
}
static inline bool hrSlowDraw(unsigned roundTripUs){return roundTripUs>8000;}
