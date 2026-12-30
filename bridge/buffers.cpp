#include "display/gralloc.cc"
static Buffers allocator;
extern "C" BufferHandle *allocateFrame(u32 width,u32 height) {
    BufferHandle *h=nullptr;
    if(allocator.AllocMem({width,height,0x540,12,0},h)) return nullptr;
    return h;
}
extern "C" void freeFrame(BufferHandle *h) { allocator.FreeMem(*h); }
