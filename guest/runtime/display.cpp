// Guest-local display service. Socket is scoped by Droidmony's arena id.
#include "link.h"
#include <sys/socket.h>
#include <signal.h>
#include <time.h>
#include "size.h"
#include "audio.hpp"
#include "layer.hpp"
static int W=1280,H=720; // hr_size() in main
#define VERIFY(x) do{if(!(x)){fprintf(stderr,"KMS %s:%d failed (%d)\n",__FILE__,__LINE__,errno);_exit(80);}}while(0)
#include "scanout.hpp"
static Scanout panel;
static u32 *pixels; // W x H, one row after the other
static struct Buf {u64 ino;int owner,fd; u8 *ptr; int w,h; u32 step,fmt; size_t capacity;} pool[512];
bool start_video(int,DMsg&,int);
static int countFrames,unmapped;
static bool window,paced;
static void release(Buf& b){
    if(b.ino){munmap(b.ptr,b.capacity);close(b.fd);b={};}
}
static void allocate(int client,DMsg m){
    bool shared=m.type==D_ALLOC;
    size_t n=((m.size+4095)&~4095ULL)+(shared?D_META:0);
    if(!m.size || m.size>(256ULL<<20) || (shared &&
        (!m.stride || m.h<=0 || m.w<=0 || (u64)m.stride*m.h>m.size || (u64)m.w*d_bpp(m.fmt)>m.stride))){
        d_send(client,m,D_HEAD,nullptr,0);return;
    }
    int fd=memfd_create("surface",MFD_CLOEXEC);
    struct stat st{};
    if(fd<0 || ftruncate(fd,n) || fstat(fd,&st)){
        if(fd>=0)close(fd);
        d_send(client,m,D_HEAD,nullptr,0);return;
    }
    if(shared){
        for(auto &b:pool)if(!b.ino){
            auto p=(u8*)mmap(nullptr,n,PROT_READ,MAP_SHARED,fd,0);
            if(p!=MAP_FAILED){
                b={(u64)st.st_ino,client,fd,p,m.w,m.h,m.stride,m.fmt,n};
                if(!d_send(client,m,D_HEAD,&fd,1))release(b);
                return;
            }
            break;
        }
    }
    d_send(client,m,D_HEAD,shared?nullptr:&fd,shared?0:1);close(fd);
}
static int crop(int v,int upper){return v<0?0:v>=upper?upper-1:v;}
static void layer(DLayer const& l){
    Buf* b=nullptr;
    if(!(l.flags&1)){
        for(auto &s:pool)if(s.ino&&s.ino==l.ino){b=&s;break;}
        if(!b || (b->fmt!=12&&b->fmt!=11)) { ++unmapped; return; }
    }
    const u32 opacity=hr_opacity(l.alpha);
    if(!opacity||l.dst[2]<=0||l.dst[3]<=0||l.dst[2]>16384||l.dst[3]>16384)return;
    const bool opaque=!b || (l.flags&2) || b->fmt==11;
    // The usual case, one opaque picture shown as large as it is: whole rows are copied. At Retina sizes the
    // pixel-by-pixel path below took longer than a frame lasts.
    if(b && opaque && opacity==255 && l.crop[2]==l.dst[2] && l.crop[3]==l.dst[3] && l.crop[0]>=0 && l.crop[1]>=0 &&
       l.crop[0]+l.crop[2]<=b->w && l.crop[1]+l.crop[3]<=b->h){
        int x0=l.dst[0]<0?0:l.dst[0],x1=l.dst[0]+l.dst[2]>W?W:l.dst[0]+l.dst[2];
        int y0=l.dst[1]<0?0:l.dst[1],y1=l.dst[1]+l.dst[3]>H?H:l.dst[1]+l.dst[3];
        if(x1>x0)for(int y=y0;y<y1;y++){
            u32 *row=pixels+(size_t)y*W+x0;
            memcpy(row,b->ptr+(size_t)(l.crop[1]+y-l.dst[1])*b->step+4*(size_t)(l.crop[0]+x0-l.dst[0]),4*(size_t)(x1-x0));
            for(int x=0;x<x1-x0;x++)row[x]|=0xff000000U; // opaque, as the path below leaves it
        }
        return;
    }
    for(int y=0;y<H;y++){
        int64_t dy=(int64_t)y-l.dst[1]; if(dy<0||dy>=l.dst[3])continue;
        int sy=b?crop(l.crop[1]+dy*l.crop[3]/l.dst[3],b->h):0;
        for(int x=0;x<W;x++){
            int64_t dx=(int64_t)x-l.dst[0]; if(dx<0||dx>=l.dst[2])continue;
            u32 c=l.color;
            if(b){
                int sx=crop(l.crop[0]+dx*l.crop[2]/l.dst[2],b->w);
                memcpy(&c,b->ptr+(size_t)sy*b->step+4*sx,4);
            }
            auto &dst=pixels[(size_t)y*W+x];
            dst=hr_over(c,dst,opacity,opaque);
        }
    }
}
#include "metal.hpp"
static void present(DMsg &m){
    if(!m.n||m.n>D_MAXL)return;
    const u64 arrival=now();
    metal::Reply reply{};
    bool accelerated=metal::submit(m,reply);
#ifndef HR_PACE_TEST
    if(paced)
#endif
    if(accelerated)printf("PACE %d %llu %llu %u %u\n",countFrames+1,(unsigned long long)(arrival/1000),(unsigned long long)((now()-arrival)/1000),reply.us,reply.nonblack);
    if(!accelerated){
        memset(pixels,0,(size_t)W*H*4);
        for(u32 i=0;i<m.n;i++)layer(m.l[i]);
        panel.present(pixels);
    }
    // Counted for the log and for the first visible frame. In a long window session only now and then.
    static int counted;
    int nonblack=accelerated?(int)reply.nonblack:counted;
    if(!accelerated && (!window || countFrames<600 || countFrames%30==0)){
        nonblack=0;
        for(size_t i=0,n=(size_t)W*H;i<n;i++) if(pixels[i]&0xffffff) nonblack++;
        counted=nonblack;
    }
    static bool hadContent;
    static int prior;static int changes;
    if((nonblack==0)!=(prior==0) || (nonblack!=prior && changes++<4)){
        printf("PRESENT %d pixels=%d layers=%u unknown=%d\n",countFrames+1,nonblack,m.n,unmapped);
    }
    prior=nonblack;
    if(!countFrames||nonblack>0&&!hadContent||countFrames%100==0)
        printf("FRAME %d nonblack=%d fmt=%u flags=%u dst=%dx%d crop=%dx%d\n",
              countFrames+1,nonblack,m.l[0].fmt,m.l[0].flags,m.l[0].dst[2],m.l[0].dst[3],m.l[0].crop[2],m.l[0].crop[3]);
    if(nonblack && !hadContent)puts("VISIBLE FRAME");
    if(nonblack)hadContent=true;
    // The host only fetches raw pixels after a bounded diagnostic BOOT.
    // In the window the scanout is live, so keep just the first-frame marker.
    if(window){
        if(!countFrames){
            int marker=open("/tmp/frame",O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC,0600);
            if(marker>=0)close(marker);
        }
    }else{
        int sig=open("/tmp/.compose",O_CREAT|O_TRUNC|O_WRONLY|O_CLOEXEC,0600);
        if(sig>=0){
            if(write(sig,pixels,(size_t)W*H*4)==(ssize_t)((size_t)W*H*4))rename("/tmp/.compose","/tmp/frame");
            close(sig);
        }
    }
    if(++countFrames==1 || countFrames%120==0)
        printf("DISPLAY frame=%d layers=%u unknown=%d\n",countFrames,m.n,unmapped);
}
int main(int argc,char**argv){
    window=argc==2 && !strcmp(argv[1],"window");
    const bool playAudio=window&&audio::enabled();
    const int hz=hr_hz();
    const u64 period=1000000000ULL/hz;
    hr_size(&W,&H);paced=hr_prof();
    pixels=(u32*)calloc((size_t)W*H,4);
    if(!pixels)return 3;
    setbuf(stdout,nullptr);signal(SIGPIPE,SIG_IGN);
    u64 magic=0;
    int state=open("/data/pc/run/arena",O_RDONLY);
    if(state<0 || read(state,&magic,8)!=8 || !magic) return 1;
    close(state);
    sockaddr_un addr{};addr.sun_family=AF_UNIX;
    addr.sun_path[1]='m';
    for(int i=0;i<8;i++)addr.sun_path[2+i]="0123456789abcdef"[(magic>>(60-i*4))&15];
    memcpy(addr.sun_path+10,MSHDISP,strlen(MSHDISP));
    int s=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0);
    if(s<0||bind(s,(sockaddr*)&addr,2+10+strlen(MSHDISP))||listen(s,64))return 2;
    pollfd clients[384]{};
    for(auto &c:clients)c={-1,POLLIN,0};
    clients[0].fd=s;
    int composer=-1;
    u64 next=now(),sample=next;int allocations=0,priorFrames=0;
    panel.openDisplay();
    if(window)metal::start();
    puts("DISPLAY ready");
    while(true){
        u64 t=now();
        if(t>=next){
            if(composer>=0){
                DMsg pulse{};pulse.type=D_VSYNC;pulse.seq=t;
                send(composer,&pulse,D_HEAD,MSG_DONTWAIT|MSG_NOSIGNAL);
            }
            // Maintain the phase without delivering a burst after a late frame.
            next+=((t-next)/period+1)*period;
            if(t-sample>=5000000000ULL){
                if(countFrames!=priorFrames)
                    printf("DISPLAY submissions=%d elapsedMs=%llu targetHz=%d\n",countFrames-priorFrames,
                           (unsigned long long)((t-sample)/1000000),hz);
                priorFrames=countFrames;sample=t;
            }
        }
        timespec timeout{0,(long)(next-t)};
        int r=ppoll(clients,384,&timeout,nullptr);
        if(r<=0)continue;
        for(auto &c:clients){
            if(c.fd<0||!c.revents)continue;
            if(c.fd==s){
                int fd=accept4(s,nullptr,nullptr,SOCK_CLOEXEC);
                if(fd<0)continue;
                for(auto &v:clients) if(v.fd<0){v.fd=fd;fd=-1;break;}
                if(fd>=0)close(fd);
                continue;
            }
            DMsg m{};
            alignas(8) char ctl[CMSG_SPACE(sizeof(int)*16)]{};
            iovec iov={&m,sizeof m};msghdr msg{};
            msg.msg_iov=&iov;msg.msg_iovlen=1;msg.msg_control=ctl;msg.msg_controllen=sizeof ctl;
            auto bytes=recvmsg(c.fd,&msg,MSG_CMSG_CLOEXEC);
            int media=-1;
            if(bytes>0){
                for(auto q=CMSG_FIRSTHDR(&msg);q;q=CMSG_NXTHDR(&msg,q)){
                    if(q->cmsg_level!=SOL_SOCKET||q->cmsg_type!=SCM_RIGHTS)continue;
                    auto v=(int*)CMSG_DATA(q);
                    for(size_t i=0;i<(q->cmsg_len-CMSG_LEN(0))/sizeof(int);i++){
                        if(m.type==D_VIDEO && media<0){media=v[i];continue;}
                        pollfd evt{v[i],POLLIN,0};poll(&evt,1,500);close(v[i]);
                    }
                }
            }
            if(bytes<(ssize_t)D_HEAD || (msg.msg_flags&(MSG_TRUNC|MSG_CTRUNC))){
                if(media>=0)close(media);
                if(c.fd==composer)composer=-1;
                for(auto &b:pool)if(b.ino && b.owner==c.fd)release(b);
                close(c.fd);c.fd=-1;continue;
            }
            if(m.type==D_VIDEO){
                const bool accepted=start_video(c.fd,m,media);
                if(media>=0)close(media);
                if(!accepted){m.n=1;d_send(c.fd,m,D_HEAD,nullptr,0);close(c.fd);}
                c.fd=-1;continue;
            }
            if(m.type==D_DISPLAY){
                composer=c.fd;m.type=D_HELLO;m.w=W;m.h=H;m.hz=hz;m.dpi=hr_dpi();
                d_send(c.fd,m,D_HEAD,nullptr,0);printf("DISPLAY connected %dx%d at %d Hz, %d dpi\n",W,H,hz,hr_dpi());
            }else if(m.type==D_ALLOC || m.type==D_PLAIN){
                if(allocations++<4)printf("ALLOC type=%u size=%llu\n",m.type,(unsigned long long)m.size);
                allocate(c.fd,m);
            }else if(m.type==D_FREE){
                for(auto &b:pool)if(b.ino&&b.ino==m.seq)release(b);
            }else if(m.type==D_SHOW){
                if(m.n<=D_MAXL && bytes>=(ssize_t)(D_HEAD+sizeof(DLayer)*m.n))present(m);
                m.type=D_DONE;d_send(c.fd,m,D_HEAD,nullptr,0);
            }else if(m.type==D_AUDIO||m.type==D_MIC||m.type==D_CAMERA){
                if(m.type==D_AUDIO && playAudio && audio::start(c.fd,m)){
                    c.fd=-1;continue; // the output worker owns this socket
                }
                // Diagnostics, audio input and camera do not receive a device.
                m.n=0;d_send(c.fd,m,D_HEAD,nullptr,0);
                shutdown(c.fd,SHUT_RDWR);
            }
        }
    }
}
