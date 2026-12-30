// hr.prof=1: where the time goes while the desktop is in use. Reads /proc only: thread names and CPU time.
// PROF, for each 50 ms slice in which the renderer or the display service ran: their busiest threads.
// PROC, every half second: the busiest processes. Times are in milliseconds, the stamp is CLOCK_MONOTONIC in
// microseconds, the same clock as the display service's PACE lines.
#include <dirent.h>
struct prof_row {int tid,live;unsigned long long ns;char name[20];};
struct prof_set {const char *want;int pid,used,primed;struct prof_row rows[256];};
struct prof_top {char name[20];unsigned long long ns;};
static unsigned long long prof_ticks(int dir,const char *name){ // utime+stime of /proc/<pid>/stat, in nanoseconds
    char path[64],b[512];
    snprintf(path,sizeof path,"%s/stat",name);
    int f=openat(dir,path,O_RDONLY|O_CLOEXEC);
    if(f<0)return 0;
    ssize_t n=read(f,b,sizeof b-1);close(f);
    if(n<=0)return 0;
    b[n]=0;
    char *p=strrchr(b,')');
    if(!p)return 0;
    unsigned long long user=0,sys=0;
    // After the name: state, then ten numbers, then utime and stime.
    if(sscanf(p+1," %*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu",&user,&sys)!=2)return 0;
    return (user+sys)*10000000ULL;
}
static unsigned long long prof_ran(int dir,const char *tid){ // time on a processor, in nanoseconds
    char path[64],b[96];
    snprintf(path,sizeof path,"%s/schedstat",tid);
    int f=openat(dir,path,O_RDONLY|O_CLOEXEC);
    if(f<0)return prof_ticks(dir,tid);
    ssize_t n=read(f,b,sizeof b-1);close(f);
    if(n<=0)return 0;
    b[n]=0;
    return strtoull(b,NULL,10);
}
static void prof_name(int dir,const char *id,char *out,size_t size){
    char path[64];
    snprintf(path,sizeof path,"%s/comm",id);
    out[0]=0;
    int f=openat(dir,path,O_RDONLY|O_CLOEXEC);
    if(f<0)return;
    ssize_t n=read(f,out,size-1);close(f);
    if(n<0)n=0;
    out[n]=0;out[strcspn(out,"\n")]=0;
    for(char *c=out;*c;c++)if(*c==' '||*c==','||*c==':')*c='_';
}
static int prof_find(const char *want){
    DIR *d=opendir("/proc");
    if(!d)return 0;
    struct dirent *e;int found=0;
    while(!found&&(e=readdir(d))){
        if(e->d_name[0]<'0'||e->d_name[0]>'9')continue;
        char name[20];
        prof_name(dirfd(d),e->d_name,name,sizeof name);
        if(!strcmp(name,want))found=atoi(e->d_name);
    }
    closedir(d);return found;
}
static void prof_keep(struct prof_top *top,int n,const char *name,unsigned long long ns){
    for(int i=0;i<n;i++)if(ns>top[i].ns){
        memmove(top+i+1,top+i,(size_t)(n-1-i)*sizeof *top);
        snprintf(top[i].name,sizeof top[i].name,"%s",name);top[i].ns=ns;return;
    }
}
// One pass over a process's threads. Returns the time all of them ran since the last pass.
static unsigned long long prof_threads(struct prof_set *s,struct prof_top *top,int n){
    char path[64];
    memset(top,0,(size_t)n*sizeof *top);
    if(!s->pid){s->pid=prof_find(s->want);s->used=0;s->primed=0;}
    if(!s->pid)return 0;
    snprintf(path,sizeof path,"/proc/%d/task",s->pid);
    DIR *d=opendir(path);
    if(!d){s->pid=0;return 0;}
    for(int i=0;i<s->used;i++)s->rows[i].live=0;
    unsigned long long all=0;
    struct dirent *e;
    while((e=readdir(d))){
        if(e->d_name[0]<'0'||e->d_name[0]>'9')continue;
        int tid=atoi(e->d_name),at=0;
        unsigned long long ns=prof_ran(dirfd(d),e->d_name),ran=0;
        while(at<s->used&&s->rows[at].tid!=tid)at++;
        if(at==s->used){
            if(at==(int)(sizeof s->rows/sizeof s->rows[0]))continue;
            s->used++;s->rows[at].tid=tid;
            prof_name(dirfd(d),e->d_name,s->rows[at].name,sizeof s->rows[at].name);
            ran=s->primed?ns:0; // a thread born since the last pass has only run in this slice
        }else if(ns>s->rows[at].ns)ran=ns-s->rows[at].ns;
        s->rows[at].ns=ns;s->rows[at].live=1;
        all+=ran;
        if(ran)prof_keep(top,n,s->rows[at].name,ran);
    }
    closedir(d);
    int kept=0;
    for(int i=0;i<s->used;i++)if(s->rows[i].live)s->rows[kept++]=s->rows[i];
    s->used=kept;s->primed=1;
    return all;
}
static int prof_list(char *out,size_t size,const struct prof_top *top,int n){
    int at=0;
    for(int i=0;i<n&&top[i].ns>=500000&&at<(int)size-40;i++)
        at+=snprintf(out+at,size-(size_t)at,"%s%s:%llu.%llu",i?",":"",top[i].name,top[i].ns/1000000,top[i].ns/100000%10);
    out[at]=0;return at;
}
// PROU: for each of the renderer's threads that ran 20 ms or more in the last half second, how much of it
// was its own code and how much the kernel's (10 ms steps, from /proc/<pid>/task/<tid>/stat).
static void prof_split(int pid,long long stamp){
    static struct {int tid;unsigned long long user,sys;} seen[256];
    static int used;
    char path[64],line[600];
    if(!pid)return;
    snprintf(path,sizeof path,"/proc/%d/task",pid);
    DIR *d=opendir(path);
    if(!d)return;
    int at=snprintf(line,sizeof line,"PROU %lld",stamp),some=0;
    struct dirent *e;
    while((e=readdir(d))){
        if(e->d_name[0]<'0'||e->d_name[0]>'9')continue;
        char file[64],b[512];
        snprintf(file,sizeof file,"%s/stat",e->d_name);
        int f=openat(dirfd(d),file,O_RDONLY|O_CLOEXEC);
        if(f<0)continue;
        ssize_t n=read(f,b,sizeof b-1);close(f);
        if(n<=0)continue;
        b[n]=0;
        char *p=strrchr(b,')');
        unsigned long long user=0,sys=0;
        if(!p||sscanf(p+1," %*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu",&user,&sys)!=2)continue;
        int tid=atoi(e->d_name),k=0;
        while(k<used&&seen[k].tid!=tid)k++;
        if(k==used){
            if(used==(int)(sizeof seen/sizeof seen[0]))continue;
            seen[used].tid=tid;seen[used].user=user;seen[used].sys=sys;used++;continue;
        }
        unsigned long long du=user-seen[k].user,ds=sys-seen[k].sys;
        seen[k].user=user;seen[k].sys=sys;
        if(du+ds<2||at>(int)sizeof line-60)continue;
        char name[20];
        prof_name(dirfd(d),e->d_name,name,sizeof name);
        at+=snprintf(line+at,sizeof line-(size_t)at," %s/%d:%llu+%llu",name,tid,du*10,ds*10);some=1;
    }
    closedir(d);
    if(some){line[at++]='\n';(void)!write(1,line,(size_t)at);}
}
static void prof_tree(const char *path,int depth,unsigned long long *files,unsigned long long *bytes){
    DIR *d=opendir(path);
    if(!d)return;
    struct dirent *e;
    while((e=readdir(d))){
        if(!strcmp(e->d_name,".")||!strcmp(e->d_name,".."))continue;
        char child[512];struct stat st;
        snprintf(child,sizeof child,"%s/%s",path,e->d_name);
        if(lstat(child,&st))continue;
        if(S_ISDIR(st.st_mode)){if(depth<4)prof_tree(child,depth+1,files,bytes);}
        else {(*files)++;*bytes+=(unsigned long long)st.st_blocks*512;}
    }
    closedir(d);
}
static void profile_threads(void){
    static struct prof_set render={.want="render_service"},display={.want="desktop-display"};
    static struct prof_row procs[1024];
    int known=0,slice=0;
    static const char *const logs[3]={ROOT "/data/log/hr-pc",ROOT "/data/log/hr-vk-usage",ROOT "/data/log/hr-capture.log"}; // pc_prof.hpp, vk_usage.hpp, pass_capture.hpp
    off_t passed[3]={0,0,0};
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    long long t=ts.tv_sec*1000000000LL+ts.tv_nsec;
    prctl(PR_SET_PDEATHSIG,SIGKILL);
    unlink(ROOT "/data/log/hr-pc"); // on a kept disk: only this session's samples
    unlink(ROOT "/data/log/hr-vk-usage");
    unlink(ROOT "/data/log/hr-capture.log");
    for(;;slice++){
        t+=50000000LL;
        ts.tv_sec=t/1000000000LL;ts.tv_nsec=t%1000000000LL;
        while(clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&ts,NULL)==EINTR){}
        struct prof_top top[8],shown[4];
        char a[512],b[256];
        unsigned long long r=prof_threads(&render,top,8),d=prof_threads(&display,shown,4);
        if(r+d>=4000000){
            prof_list(a,sizeof a,top,8);prof_list(b,sizeof b,shown,4);
            dprintf(1,"PROF %lld rs=%llu.%llu dd=%llu.%llu top=%s dtop=%s\n",t/1000,r/1000000,r/100000%10,d/1000000,d/100000%10,a,b);
        }
        if(slice%10!=9)continue;
        prof_split(render.pid,t/1000);
        if(slice%200==199){
            unsigned long long files=0,bytes=0;
            prof_tree(ROOT "/data/local/hr-shader-cache",0,&files,&bytes);
            dprintf(1,"SHADERCACHE %lld files=%llu kB=%llu\n",t/1000,files,bytes/1024);
        }
        for(int i=0;i<3;i++){
            int file=open(logs[i],O_RDONLY|O_CLOEXEC);
            if(file<0)continue;
            char part[8192];ssize_t got;
            // Whole lines, one write each time: other lines on the console then fall between them, not inside.
            while((got=pread(file,part,sizeof part,passed[i]))>0){
                ssize_t end=got;
                while(end>0&&part[end-1]!='\n')end--;
                if(!end){if(got<(ssize_t)sizeof part)break;end=got;}
                passed[i]+=end;(void)!write(1,part,(size_t)end);
            }
            close(file);
        }
        DIR *dir=opendir("/proc");
        if(!dir)continue;
        struct prof_top busy[6];
        memset(busy,0,sizeof busy);
        for(int i=0;i<known;i++)procs[i].live=0;
        unsigned long long all=0;
        struct dirent *e;
        while((e=readdir(dir))){
            if(e->d_name[0]<'0'||e->d_name[0]>'9')continue;
            int pid=atoi(e->d_name),at=0;
            unsigned long long ns=prof_ticks(dirfd(dir),e->d_name),ran=0;
            while(at<known&&procs[at].tid!=pid)at++;
            if(at==known){
                if(at==(int)(sizeof procs/sizeof procs[0]))continue;
                known++;procs[at].tid=pid;
                prof_name(dirfd(dir),e->d_name,procs[at].name,sizeof procs[at].name);
            }else if(ns>procs[at].ns)ran=ns-procs[at].ns;
            procs[at].ns=ns;procs[at].live=1;
            all+=ran;
            if(ran)prof_keep(busy,6,procs[at].name,ran);
        }
        closedir(dir);
        int kept=0;
        for(int i=0;i<known;i++)if(procs[i].live)procs[kept++]=procs[i];
        known=kept;
        if(all>=50000000){
            prof_list(a,sizeof a,busy,6);
            dprintf(1,"PROC %lld all=%llu top=%s\n",t/1000,all/1000000,a);
        }
    }
}
