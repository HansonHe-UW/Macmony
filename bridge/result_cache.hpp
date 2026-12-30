// Guest-side, per-device cache. A full byte comparison (not object handles,
// checksums or buffer positions) is required for every hit. No files.
#pragma once
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
template<size_t Count,size_t Limit> struct ResultCache {
    struct Entry {
        unsigned char *data;
        size_t keyBytes,resultBytes;
    } slots[Count]{};
    size_t hand=0;
    unsigned long long saved=0;
    unsigned hits=0,misses=0;
    bool find(const void *key,size_t n,void *dst,size_t size){
        for(auto &entry:slots){
            if(entry.data&&entry.keyBytes==n&&entry.resultBytes==size&&!memcmp(entry.data,key,n)){
                memcpy(dst,entry.data+n,size);hits++;saved+=n+size;return true;
            }
        }
        misses++;return false;
    }
    void put(const void *key,size_t n,const void *src,size_t size){
        if(!n||!size||n>Limit||size>Limit-n)return;
        auto &entry=slots[hand++%Count];
        auto *mem=(unsigned char*)realloc(entry.data,n+size);
        if(!mem)return;
        memcpy(mem,key,n);
        memcpy(mem+n,src,size);
        entry={mem,n,size};
    }
    void clear(){
        for(auto &entry:slots){free(entry.data);entry={};}
    }
};

struct SourceStore {
    struct Slot {unsigned char *ptr;unsigned w,h;} old[4]{};
    unsigned hand=0, hits=0;
    unsigned long long saved=0;
    // Returns a 1-based host slot. No digest is sufficient to establish equality.
    unsigned identify(const void *src,unsigned w,unsigned h,bool& same){
        same=false;
        if(!w||!h||w>4096||h>4096||w*h>262144)return 0;
        size_t len=w*h*4;
        for(unsigned i=0;i<4;i++){
            auto &s=old[i];
            if(s.ptr&&s.w==w&&s.h==h&&!memcmp(s.ptr,src,len)){
                same=true;hits++;saved+=len;return i+1;
            }
        }
        unsigned at=hand++%4;
        auto &s=old[at];
        auto *p=(unsigned char*)realloc(s.ptr,len);if(!p)return 0;
        s={p,w,h};memcpy(p,src,len);return at+1;
    }
    void clear(){for(auto &s:old){free(s.ptr);s={};}}
};
