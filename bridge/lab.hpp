#pragma once
#include "link.h"
#include <sys/eventfd.h>
#include <dirent.h>
static constexpr int W=636,H=360,N=600;
#define VERIFY(x) do{if(!(x)){fprintf(stderr,"CHECK %s:%d %s (errno %d)\n",__FILE__,__LINE__,#x,errno); _exit(80);}}while(0)
struct Rect { int x,y,w,h; };
extern "C" {
BufferHandle *allocateFrame(u32,u32);
void freeFrame(BufferHandle*);
int InitDisplay(u32);
int SetDisplayClientBuffer(u32,const BufferHandle&,int);
int Commit(u32,int&);
int CreateLayer(u32,const int*,u32&);
int SetLayerBuffer(u32,u32,const BufferHandle&,int);
int SetLayerRegion(u32,u32,const Rect&);
int SetLayerCompositionType(u32,u32,int);
int SetLayerColor(u32,u32,const u32&);
int DestroyLayer(u32,u32);
int PrepareDisplayLayers(u32,bool&);
}
static int fdCount() {
    DIR* d=opendir("/proc/self/fd"); VERIFY(d);
    int n=0;
    while(readdir(d)) ++n;
    closedir(d); return n;
}
int drawFrames();
