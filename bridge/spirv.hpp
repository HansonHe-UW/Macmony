#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// DDGR emits OpDecorate %id ArrayStride 0. Mesa rejects this decoration
// before compiling the module. Remove the zero placeholder from a private
// copy. Preserve the original binary and every non-zero explicit stride.
struct HrShaderCode {
    uint32_t *words=nullptr;
    size_t count=0;
    HrShaderCode(const HrShaderCode&)=delete;
    HrShaderCode& operator=(const HrShaderCode&)=delete;
    ~HrShaderCode(){free(words);}
    HrShaderCode(const uint32_t*src,size_t bytes) {
        if(!src || bytes<20 || bytes%4 || src[0]!=0x07230203u)return;
        const size_t end=bytes/4;
        size_t start=0,written=0;
        for(size_t i=5;i<end;){
            const size_t len=src[i]>>16;
            if(!len || len>end-i){free(words);words=nullptr;return;}
            if(src[i]==((4u<<16)|71u) && src[i+2]==6 && !src[i+3]){
                if(!words){words=(uint32_t*)malloc(bytes);if(!words)return;}
                memcpy(words+written,src+start,(i-start)*4);
                written+=i-start;
                start=i+len;
            }
            i+=len;
        }
        if(words){
            memcpy(words+written,src+start,(end-start)*4);
            count=written+end-start;
        }
    }
};
