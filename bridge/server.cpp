#include <sys/prctl.h>
// The Linux half of the display protocol. The test is isolated to its VM.
#include "lab.hpp"
#include <drm/drm.h>
#include <sys/wait.h>
#include <signal.h>
#include <stdarg.h>
void* operator new(size_t n) { return calloc(1,n); }
void operator delete(void*p) noexcept { free(p); }
void operator delete(void*p,size_t) noexcept { free(p); }
extern "C" int HiLogPrint(int,int level,unsigned,const char*tag,const char*fmt,...){
    if(level>=6) fprintf(stderr,"%s: %s\n",tag,fmt);
    return 0;
}
using uint=unsigned;
static int max(int a,int b){return a>b?a:b;}
#include "pattern.inc"

#include "scanout.hpp"
struct Shared {int fd;u64 ino;u8* ptr;int stride;size_t bytes;};
static Shared shared[2];
static void send(int fd,u32 type,u64 seq=0){
    DMsg m{};m.type=type;m.seq=seq;m.w=W;m.h=H;m.hz=60;m.dpi=120;
    VERIFY(d_send(fd,m,D_HEAD,nullptr,0));
}
static int receive(int fd,DMsg& m,u32 type){
    pollfd ev={fd,POLLIN,0};
    VERIFY(poll(&ev,1,7000)>0);
    int fence=-1;
    VERIFY(d_recv(fd,m,&fence) && m.type==type);
    return fence;
}
static void allocate(int fd,Shared &slot){
    DMsg m{};
    VERIFY(receive(fd,m,D_ALLOC)==-1);
    VERIFY(m.w==W&&m.h==H&&m.fmt==12&&m.stride==d_row(W*4,4)&&m.size==H*m.stride);
    slot.fd=memfd_create("HR-frame",MFD_CLOEXEC);
    slot.bytes=((m.size+4095)&~4095ull)+D_META;
    slot.stride=m.stride;
    VERIFY(slot.fd>=0 && !ftruncate(slot.fd,slot.bytes));
    struct stat st{}; VERIFY(!fstat(slot.fd,&st));
    slot.ino=st.st_ino;
    slot.ptr=(u8*)mmap(nullptr,slot.bytes,PROT_READ|PROT_WRITE,MAP_SHARED,slot.fd,0);
    VERIFY(slot.ptr!=MAP_FAILED);
    memset(slot.ptr,0x6d,m.size);
    VERIFY(d_send(fd,m,D_HEAD,&slot.fd,1));
}
static u32 composited[W*H];
static void compare(const DMsg&m,int seq){
    Shared &s=shared[(seq-1)%2];
    bool overlay=seq>200 && seq<=400;
    VERIFY(m.seq==(u64)seq && m.l[0].ino==s.ino && m.n==(overlay?2u:1u));
    VERIFY(m.l[0].dst[2]==W && m.l[0].dst[3]==H);
    for(int y=0;y<H;y++){
        const u8 *row=s.ptr+y*s.stride;
        memcpy(composited+y*W,row,W*4);
        for(int x=W*4;x<s.stride;x++) VERIFY(row[x]==0x6d);
    }
    if(overlay){
        const DLayer& l=m.l[1];
        VERIFY(l.flags&1);
        VERIFY(l.dst[0]>=0 && l.dst[1]>=0 && l.dst[0]+l.dst[2]<=W && l.dst[1]+l.dst[3]<=H);
        for(int y=0;y<l.dst[3];y++) for(int x=0;x<l.dst[2];x++)
            composited[(y+l.dst[1])*W+x+l.dst[0]]=l.color;
    }
    for(int y=0;y<H;y++) for(int x=0;x<W;x++){
        u32 expected=(overlay && x>=545&&x<609&&y>=22&&y<31)?0xff88ddffu:calibration(x,y,seq);
        if(composited[y*W+x]!=expected){
            fprintf(stderr,"bad frame %d at (%d,%d): %x expected %x\n",seq,x,y,composited[y*W+x],expected);
            _exit(82);
        }
    }
}
int main(){
    setbuf(stdout,nullptr); setbuf(stderr,nullptr);
    alarm(50);
    mkdir("/dev/unix",0700);mkdir("/dev/unix/socket",0700);
    unlink(MSHDISP);
    int sock=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0);
    sockaddr_un addr{};addr.sun_family=AF_UNIX;strcpy(addr.sun_path,MSHDISP);
    VERIFY(!bind(sock,(sockaddr*)&addr,sizeof addr) && !listen(sock,4));
    int child=fork(); VERIFY(child>=0);
    if(!child){prctl(PR_SET_PDEATHSIG,SIGKILL);close(sock);_exit(drawFrames());}
    Scanout screen;
    screen.openDisplay();
    int alloc=accept(sock,nullptr,nullptr);VERIFY(alloc>=0);
    for(auto &s:shared)allocate(alloc,s);
    int display=accept(sock,nullptr,nullptr);VERIFY(display>=0);
    DMsg m{};
    VERIFY(receive(display,m,D_DISPLAY)<0);
    send(display,D_HELLO);
    u64 start=now(),next=start;
    int baseline=fdCount();
    for(int i=1;i<=N;i++){
        int fence=receive(display,m,D_SHOW);
        if(i==151) {
            VERIFY(fence>=0 && m.l[0].fence==0);
            pollfd ev={fence,POLLIN,0};
            VERIFY(poll(&ev,1,2000)>0 && (ev.revents&POLLIN));
            close(fence);
        } else VERIFY(fence==-1);
        compare(m,i);
        screen.present(composited);
        next+=16666667;
        u64 current=now();
        if(current<next)usleep((next-current)/1000);else next=current;
        send(display,D_VSYNC,now());send(display,D_DONE,i);
        if(!(i%100)) printf("frames=%d fd=%d\n",i,fdCount());
        VERIFY(fdCount()==baseline);
    }
    for(auto &s:shared){
        VERIFY(receive(alloc,m,D_FREE)==-1 && m.seq==s.ino);
        munmap(s.ptr,s.bytes);
        close(s.fd);
    }
    int status=0;
    VERIFY(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==0);
    printf("PASS display frames=%d pixels=%d overlay=200 delayed=1 time_ms=%llu\n",N,N*W*H,(unsigned long long)((now()-start)/1000000));
    usleep(300000);
    return 0;
}
