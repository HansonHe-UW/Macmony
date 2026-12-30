#include "input_map.h"
#include <assert.h>
#include <stdio.h>
static int clamp(int n,int span){return n<0?0:n>=span?span-1:n;}
int main(void){
    const int spans[]={600,720,800,950,960,1280,1512,1536,1900,1964,2400,3024,3840};
    for(size_t s=0;s<sizeof(spans)/sizeof(spans[0]);s++){
        int span=spans[s];
        int seen[3840]={0};
        int last=0;
        for(int v=-10;v<32778;v++){
            int value=screen_position(v,0,32767,span);
            assert(value>=last && value<=last+1 && value<span);
            seen[value]=1;last=value;
        }
        for(int v=0;v<span;v++)assert(seen[v]);
        int origin=0,guest=span/2;
        unsigned r=123;
        for(int i=0;i<12000;i++){
            r=r*1664525u+1013904223u;
            int to=i%50==0?(i%100==0?span-1:0):(int)(r%(unsigned)span);
            guest=clamp(guest+screen_delta(origin,to,span),span);
            assert(guest==to);
            origin=to;
        }
        assert(screen_position(17,17,17,span)==0);
        assert(screen_position(500,100,900,span)==span/2);
    }
    printf("PASS absolute coordinate coverage, edges and %zu deltas\n",12000*sizeof(spans)/sizeof(spans[0]));
}
