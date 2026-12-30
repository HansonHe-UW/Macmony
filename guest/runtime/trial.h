// hr.trial=1 (host: HR_FRAME_TRIAL=1), a measurement only: what a frame costs if the guest sends what to draw
// and the Mac draws it (macos/FrameTrial.swift). Each frame is a list of rectangles, 512 bytes each as a
// serialized draw with its constants would be, and for some frames 256 KiB of atlas pixels. They go over the
// socket or into the compositor's shared region; the host draws and, in a window, shows them, and answers.
// TRIAL lines: the round trip as this side sees it, the host's own share of it and the GPU's time, microseconds.
#define TRIAL_MAGIC 0x31545248u
#define TRIAL_REGION (64u<<20)
#define TRIAL_AT (40u<<20)
#define TRIAL_RECORD 512
#define TRIAL_DRAWS 8192
#define TRIAL_SLOT (TRIAL_DRAWS*TRIAL_RECORD+(1u<<20))
static int trial_id(int dir,const char *name,const char *expected){
    char s[32]={0};
    int f=openat(dir,name,O_RDONLY|O_CLOEXEC);
    if(f<0)return 0;
    ssize_t n=read(f,s,sizeof s-1);close(f);
    return n>=6&&!strncmp(s,expected,6);
}
static unsigned char *trial_region(void){ // as the display service finds it (metal.hpp)
    DIR *dir=opendir("/sys/bus/pci/devices");
    if(!dir)return NULL;
    unsigned char *mapped=NULL;
    struct dirent *e;
    while(!mapped&&(e=readdir(dir))){
        if(e->d_name[0]=='.')continue;
        int d=openat(dirfd(dir),e->d_name,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
        if(d<0)continue;
        if(trial_id(d,"vendor","0x1af4")&&trial_id(d,"device","0x10bf")){
            int f=openat(d,"resource4",O_RDWR|O_CLOEXEC);
            struct stat st;
            if(f>=0&&!fstat(f,&st)&&st.st_size==(off_t)TRIAL_REGION){
                void *p=mmap(NULL,TRIAL_REGION,PROT_READ|PROT_WRITE,MAP_SHARED,f,0);
                if(p!=MAP_FAILED)mapped=p;
            }
            if(f>=0)close(f);
        }
        close(d);
    }
    closedir(dir);
    return mapped;
}
static int trial_all(int fd,void *data,size_t n,int out){
    char *p=data;
    while(n){
        ssize_t r=out?send(fd,p,n,MSG_NOSIGNAL):recv(fd,p,n,0);
        if(r<0&&errno==EINTR)continue;
        if(r<=0)return 0;
        p+=r;n-=(size_t)r;
    }
    return 1;
}
static long long trial_now(void){
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return ts.tv_sec*1000000000LL+ts.tv_nsec;
}
static int trial_order(const void *a,const void *b){
    unsigned x=*(const unsigned*)a,y=*(const unsigned*)b;
    return x<y?-1:x>y;
}
// A window's worth: the whole screen four times over, some panels, the rest glyph-sized pieces of the atlas.
static void trial_fill(unsigned *records,int draws,int w,int h,unsigned frame){
    unsigned seed=frame*2654435761u+12345u;
    for(int i=0;i<draws;i++){
        unsigned *r=records+(size_t)i*(TRIAL_RECORD/4);
        seed=seed*1664525u+1013904223u;
        unsigned a=seed>>8;
        seed=seed*1664525u+1013904223u;
        unsigned b=seed>>8;
        int x,y,rw,rh;
        r[5]=0;
        if(i<4){x=0;y=0;rw=w;rh=h;r[4]=i?0x10100c08u:0xff281c10u;}
        else if(i<4+draws/20){rw=300;rh=200;x=(int)(a%(unsigned)w)-150;y=(int)(b%(unsigned)h)-100;r[4]=0x40302010u+(a&0x0f0f0f);}
        else {
            rw=16;rh=24;x=(int)(a%(unsigned)w);y=(int)(b%(unsigned)h);
            unsigned cx=(a>>12)%64*16,cy=(b>>12)%42*24;
            r[2]=cx|cy<<16;r[3]=(cx+16)|(cy+24)<<16;r[4]=0xffffffffu;r[5]=1;
        }
        r[0]=((unsigned)x&0xffffu)|((unsigned)y&0xffffu)<<16;
        r[1]=(unsigned)rw|(unsigned)rh<<16;
    }
}
static void trial_run(int fd,unsigned char *region,unsigned char *own,int shared,int async,int draws,int upload){
    enum {FRAMES=240};
    static unsigned trip[FRAMES],host[FRAMES],gpu[FRAMES],made[FRAMES];
    int shown=0,done=0;
    long long start=trial_now();
    for(int f=0;f<FRAMES;f++){
        struct timespec at;
        long long due=start+f*(1000000000LL/120);
        at.tv_sec=due/1000000000LL;at.tv_nsec=due%1000000000LL;
        if(trial_now()<due)while(clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&at,NULL)==EINTR){}
        unsigned place=(unsigned)f%3;
        unsigned char *base=shared?region+TRIAL_AT+place*TRIAL_SLOT:own;
        long long t1=trial_now();
        trial_fill((unsigned*)base,draws,screen_w,screen_h,(unsigned)f);
        if(upload)memset(base+TRIAL_DRAWS*TRIAL_RECORD,0x40+(f&63),(size_t)upload);
        __asm__ volatile("dmb sy":::"memory");
        long long t2=trial_now();
        unsigned head[8]={TRIAL_MAGIC,(unsigned)f+1,(unsigned)draws,(unsigned)upload,(unsigned)shared,(unsigned)async,place,
                          (unsigned)screen_w|(unsigned)screen_h<<16},reply[8]={0};
        if(!trial_all(fd,head,sizeof head,1)||
           (!shared&&(!trial_all(fd,base,(size_t)draws*TRIAL_RECORD,1)||
                      (upload&&!trial_all(fd,base+TRIAL_DRAWS*TRIAL_RECORD,(size_t)upload,1))))||
           !trial_all(fd,reply,sizeof reply,0)||reply[0]!=TRIAL_MAGIC||reply[1]!=head[1])break;
        long long t3=trial_now();
        made[f]=(unsigned)((t2-t1)/1000);trip[f]=(unsigned)((t3-t2)/1000);
        gpu[f]=reply[2];host[f]=reply[3];shown+=reply[4]!=0;done++;
    }
    long long span=trial_now()-start;
    if(done<FRAMES){dprintf(1,"TRIAL stopped after %d frames\n",done);return;}
    qsort(trip,FRAMES,sizeof trip[0],trial_order);qsort(host,FRAMES,sizeof host[0],trial_order);
    qsort(gpu,FRAMES,sizeof gpu[0],trial_order);qsort(made,FRAMES,sizeof made[0],trial_order);
    dprintf(1,"TRIAL data=%s reply=%s draws=%d uploadKiB=%d frames=%d spanMs=%lld fillUs=%u tripUs=%u/%u/%u hostUs=%u/%u gpuUs=%u/%u shown=%d\n",
            shared?"shared":"socket",async?"committed":"finished",draws,upload/1024,done,span/1000000,made[FRAMES/2],
            trip[FRAMES/2],trip[FRAMES*95/100],trip[FRAMES-1],host[FRAMES/2],host[FRAMES*95/100],gpu[FRAMES/2],gpu[FRAMES*95/100],shown);
}
static void test_trial(void){
    static const int counts[3]={100,1000,4000};
    unsigned char *region=trial_region();
    unsigned char *own=mmap(NULL,TRIAL_SLOT,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    int fd=socket(AF_VSOCK,SOCK_STREAM|SOCK_CLOEXEC,0);
    struct sockaddr_vm addr={0};
    addr.svm_family=AF_VSOCK;addr.svm_cid=VMADDR_CID_HOST;addr.svm_port=5055;
    struct timeval limit={4,0};
    if(fd<0||own==MAP_FAILED){dprintf(1,"TRIAL unavailable\n");return;}
    setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&limit,sizeof limit);setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&limit,sizeof limit);
    if(connect(fd,(struct sockaddr*)&addr,sizeof addr)){dprintf(1,"TRIAL no host service\n");close(fd);return;}
    dprintf(1,"TRIAL start %lld shared=%d size=%dx%d\n",trial_now()/1000,region!=NULL,screen_w,screen_h);
    for(int shared=0;shared<=(region?1:0);shared++){
        for(int async=0;async<2;async++)
            for(int i=0;i<3;i++)trial_run(fd,region,own,shared,async,counts[i],0);
        trial_run(fd,region,own,shared,0,1000,262144);
    }
    dprintf(1,"TRIAL end %lld\n",trial_now()/1000);
    close(fd);
}
