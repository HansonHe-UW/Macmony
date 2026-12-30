// Apple Silicon desktop compositor. The guest can only map the BAR of our
// custom Virtio device. Descriptors go over a per-VM socket, never in the BAR.
#pragma once
#include <dirent.h>
#include <linux/vm_sockets.h>
#include <sys/time.h>
namespace metal {
constexpr u32 MAGIC=0x3752484d, CAP=64u<<20;
struct Layer {
    u32 word,pitch,width,height;
    int dst[4],crop[4];
    u32 opaque,opacity,color,solid;
};
struct Frame { u32 magic,sequence,count,reserved; Layer layers[D_MAXL]; };
struct Reply { u32 magic,sequence,nonblack,check,us,outputW,outputH,shown; };
static_assert(sizeof(Frame)==784 && sizeof(Reply)==32);
static int link=-1;
static u8 *bar;
static bool read_id(int dir,const char *name,const char *expected){
    int f=openat(dir,name,O_RDONLY|O_CLOEXEC);
    char s[32]={};
    if(f<0)return false;
    ssize_t n=read(f,s,sizeof s-1);close(f);
    return n>=6 && !strncmp(s,expected,6);
}
static u8 *region(){
    DIR *dir=opendir("/sys/bus/pci/devices");
    if(!dir)return nullptr;
    u8 *mapped=nullptr;
    while(auto e=readdir(dir)){
        if(e->d_name[0]=='.')continue;
        int d=openat(dirfd(dir),e->d_name,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
        if(d<0)continue;
        if(read_id(d,"vendor","0x1af4") && read_id(d,"device","0x10bf")){
            int f=openat(d,"resource4",O_RDWR|O_CLOEXEC);
            struct stat st{};
            if(f>=0 && !fstat(f,&st) && st.st_size==CAP){
                auto p=(u8*)mmap(nullptr,CAP,PROT_READ|PROT_WRITE,MAP_SHARED,f,0);
                if(p!=MAP_FAILED){
                    if(*(volatile u32*)p==MAGIC)mapped=p;
                    else munmap(p,CAP);
                }
            }
            if(f>=0)close(f);
        }
        close(d);
        if(mapped)break;
    }
    closedir(dir);
    return mapped;
}
static void fallback(const char *why){
    if(link>=0)close(link);
    if(bar)munmap(bar,CAP);
    bar=nullptr;link=-1;
    printf("METAL fallback %s\n",why);
}
static void start(){
    char line[2048]={};
    int file=open("/proc/cmdline",O_RDONLY|O_CLOEXEC);
    if(file<0)return;
    ssize_t n=read(file,line,sizeof line-1);close(file);
    if(n<=0||!strstr(line," hr.metal=1"))return;
    bar=region();
    if(!bar)return fallback("no shared region");
    link=socket(AF_VSOCK,SOCK_STREAM|SOCK_CLOEXEC,0);
    if(link<0)return fallback("socket");
    timeval limit{4,0};
    setsockopt(link,SOL_SOCKET,SO_SNDTIMEO,&limit,sizeof limit);
    setsockopt(link,SOL_SOCKET,SO_RCVTIMEO,&limit,sizeof limit);
    sockaddr_vm addr{};
    addr.svm_family=AF_VSOCK;addr.svm_cid=VMADDR_CID_HOST;addr.svm_port=5052;
    if(connect(link,(sockaddr*)&addr,sizeof addr))return fallback("connect");
    puts("METAL shared=64MiB transport=virtio");
}
static bool submit(const DMsg& m,Reply& result){
    if(link<0)return false;
    Frame frame{MAGIC,(u32)countFrames+1,m.n,0,{}};
    size_t pos=4096;
    for(u32 i=0;i<m.n;i++){
        auto &in=m.l[i];auto &out=frame.layers[i];
        memcpy(out.dst,in.dst,sizeof out.dst);
        memcpy(out.crop,in.crop,sizeof out.crop);
        out.solid=in.flags&1;out.opacity=hr_opacity(in.alpha);out.color=in.color;
        out.opaque=(in.flags&2)||out.solid;
        if(out.solid)continue;
        Buf *b=nullptr;
        for(auto &s:pool)if(s.ino&&s.ino==in.ino){b=&s;break;}
        if(!b||(b->fmt!=11 && b->fmt!=12)||b->w<1||b->h<1||b->step%4||
            b->step<4ull*b->w||b->step*(u64)b->h>b->capacity){
            fallback("unsupported surface");return false;
        }
        size_t bytes=(size_t)b->step*b->h;
        if(bytes>CAP-pos){fallback("layer capacity");return false;}
        out.word=pos/4;out.pitch=b->step/4;out.width=b->w;out.height=b->h;
        if(b->fmt==11)out.opaque=1;
        memcpy(bar+pos,b->ptr,bytes);
        pos=(pos+bytes+4095)&~(size_t)4095;
    }
    // A single frame in flight. The driver keeps its buffer until D_DONE.
    __asm__ volatile("dmb sy":::"memory");
    if(!audio::send_all(link,&frame,sizeof frame)||
       recv(link,&result,sizeof result,MSG_WAITALL)!=(ssize_t)sizeof result ||
       result.magic!=MAGIC||result.sequence!=frame.sequence||result.nonblack>(u32)(W*H)){
        fallback("host error or timeout");return false;
    }
    __asm__ volatile("dmb sy":::"memory");
    if(result.check){
        // Diagnostic mode only: compare the GPU result, before spatial
        // upscaling, against the previous compositor for this exact frame.
        memset(pixels,0,(size_t)W*H*4);
        for(u32 i=0;i<m.n;i++)layer(m.l[i]);
        auto bgra=(const u32*)(bar+4096);
        unsigned bad=0;
        for(int i=0;i<W*H;i++){
            u32 v=bgra[i];
            u32 rgb=(v&0xff00)|((v&255)<<16)|((v>>16)&255);
            bad+=(pixels[i]&0xffffff)!=rgb;
        }
        printf("METAL compare frame=%u pixels=%d different=%u visible=%u\n",frame.sequence,W*H,bad,result.nonblack);
        if(bad){fallback("pixel mismatch");return false;}
    }
    if(frame.sequence<=2||result.check||frame.sequence%120==0||result.shown==1)
        printf("METAL complete frame=%u layers=%u output=%ux%u gpuUs=%u presented=%u\n",
               frame.sequence,m.n,result.outputW,result.outputH,result.us,result.shown);
    return true;
}
}
