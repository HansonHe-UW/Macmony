// One output per D_AUDIO connection. Do not block the compositor or share
// SESSION's command socket. All packet lengths and counters are in frames.
#pragma once
#include <linux/futex.h>
#include <linux/vm_sockets.h>
#include <pthread.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include "audio_samples.h"

namespace audio {
static int workers;
static bool enabled(){
    char line[2048]={};
    int fd=open("/proc/cmdline",O_RDONLY|O_CLOEXEC);
    if(fd<0)return false;
    ssize_t n=read(fd,line,sizeof(line)-1);
    close(fd);
    return n>0 && strstr(line," hr.audio=1");
}
static bool send_all(int fd,const void *data,size_t length){
    const u8 *p=(const u8*)data;
    while(length){
        ssize_t n=send(fd,p,length,MSG_NOSIGNAL);
        if(n<0&&errno==EINTR)continue;
        if(n<=0)return false;
        p+=n;length-=n;
    }
    return true;
}
static int connect_mac(u32 rate){
    int fd=socket(AF_VSOCK,SOCK_STREAM|SOCK_CLOEXEC,0);
    if(fd<0)return -1;
    sockaddr_vm addr{};
    addr.svm_family=AF_VSOCK;addr.svm_cid=VMADDR_CID_HOST;addr.svm_port=5051;
    timeval timeout{1,0};
    setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof timeout);
    const u32 hello[]={0x31415248,rate}; // "HRA1" + Hz, little endian
    if(!connect(fd,(sockaddr*)&addr,sizeof addr)&&send_all(fd,hello,sizeof hello))return fd;
    close(fd);return -1;
}
static void wake(DRing *r){
    __atomic_add_fetch(&r->tick,1,__ATOMIC_RELEASE);
    syscall(SYS_futex,&r->tick,FUTEX_WAKE,1,nullptr,nullptr,0);
}
struct Output {
    int driver;
    u32 rate,channels,fmt,period;
    // Keep authoritative sizes outside memory shared with the driver.
    void run(){
        u32 capacity=1024;
        while(capacity<rate/4)capacity*=2;
        size_t length=4096+(size_t)capacity*channels*audio_bytes(fmt);
        int file=memfd_create("hr-output",MFD_CLOEXEC|MFD_ALLOW_SEALING);
        if(file<0)return;
        if(ftruncate(file,length)||fcntl(file,F_ADD_SEALS,F_SEAL_SHRINK|F_SEAL_GROW|F_SEAL_SEAL)){
            close(file);return;
        }
        auto ring=(DRing*)mmap(nullptr,length,PROT_READ|PROT_WRITE,MAP_SHARED,file,0);
        if(ring==MAP_FAILED){close(file);return;}
        ring->cap=capacity;
        ring->fill=period*3;
        DMsg answer{};answer.type=D_AUDIO;answer.size=length;
        bool ok=d_send(driver,answer,D_HEAD,&file,1);
        close(file);
        if(ok){
            printf("AUDIO open rate=%u channels=%u fmt=%u period=%u\n",rate,channels,fmt,period);
            pump(ring,capacity);
        }
        __atomic_store_n(&ring->dead,1,__ATOMIC_RELEASE);
        wake(ring);
        munmap(ring,length);
    }
    void pump(DRing *ring,u32 capacity){
        int mac=connect_mac(rate);
        if(mac<0){puts("AUDIO Mac connection unavailable");return;}
        const u8 *data=(const u8*)ring+4096;
        u32 cursor=0,read=0,skips=0,head=0,count=0;
        struct Block {u32 frames;bool signal;} pending[3]{};
        struct Packet {u32 frames;int16_t samples[2*3840];} packet;
        unsigned long long rendered=0,signal=0;
        u64 deadline=0;
        while(true){
            u32 generation=__atomic_load_n(&ring->skips,__ATOMIC_ACQUIRE);
            if(generation!=skips){
                // Flush also discards packets already scheduled at the other end.
                skips=generation;
                u32 skip=__atomic_load_n(&ring->skip,__ATOMIC_ACQUIRE);
                if(skip-read>capacity)break;
                read=cursor=skip;head=count=0;
                __atomic_store_n(&ring->rd,read,__ATOMIC_RELEASE);
                wake(ring);
                close(mac);mac=connect_mac(rate);
                if(mac<0)break;
            }
            u32 written=__atomic_load_n(&ring->wr,__ATOMIC_ACQUIRE);
            if(written-read>capacity||written-cursor>capacity)break;
            u32 available=written-cursor;
            bool last=__atomic_load_n(&ring->last,__ATOMIC_ACQUIRE);
            if(count<3 && (available>=period||(last&&available))){
                u32 n=available<period?available:period;
                packet.frames=n;
                audio_stereo(packet.samples,data,capacity,cursor,n,channels,fmt);
                bool audible=false;
                for(u32 i=0;i<2*n;i++)if(packet.samples[i]){audible=true;break;}
                if(!send_all(mac,&packet,4+4*n))break;
                if(!count)deadline=now()+1500000000ULL;
                pending[(head+count)%3]={n,audible};
                cursor+=n;count++;
                continue;
            }
            // pcm.h only signals readers on close. Poll briefly for more shared
            // data, or sleep on the render confirmation once the queue is full.
            pollfd fds[]={{driver,POLLIN,0},{mac,POLLIN,0}};
            int rc=poll(fds,2,count==3?50:4);
            if(rc<0&&errno==EINTR)continue;
            if(rc<0||fds[0].revents)break;
            if(count&&now()>deadline){puts("AUDIO render timeout");break;}
            if(!fds[1].revents)continue;
            u8 ack=0;
            if(recv(mac,&ack,1,0)!=1||ack!='A'||!count)break;
            Block b=pending[head];head=(head+1)%3;count--;
            read+=b.frames;rendered+=b.frames;
            if(b.signal){
                if(!signal)puts("AUDIO Mac rendered nonzero PCM");
                signal+=b.frames;
            }
            deadline=now()+1500000000ULL;
            __atomic_store_n(&ring->rd,read,__ATOMIC_RELEASE);
            wake(ring);
        }
        if(mac>=0)close(mac);
        printf("AUDIO close rendered=%llu framesInNonzeroBlocks=%llu\n",rendered,signal);
    }
};
static void *serve(void *ctx){
    auto out=(Output*)ctx;
    out->run();
    close(out->driver);
    delete out;
    __atomic_sub_fetch(&workers,1,__ATOMIC_RELAXED);
    return nullptr;
}
static bool start(int fd,const DMsg& m){
    unsigned bytes=audio_bytes(m.fmt);
    if(!bytes||m.w<8000||m.w>192000||m.h<1||m.h>2||m.stride!=m.h*bytes||
       m.n!=(u32)m.w/50||__atomic_load_n(&workers,__ATOMIC_RELAXED)>=4)return false;
    auto out=new Output{fd,(u32)m.w,(u32)m.h,m.fmt,m.n};
    __atomic_add_fetch(&workers,1,__ATOMIC_RELAXED);
    pthread_t worker;
    if(!pthread_create(&worker,nullptr,serve,out)){
        pthread_detach(worker);
        return true;
    }
    __atomic_sub_fetch(&workers,1,__ATOMIC_RELAXED);
    delete out;
    return false;
}
}
