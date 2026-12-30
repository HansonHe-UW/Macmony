// HR_PROF=1: where a thread that records Vulkan commands spends its time, by code module.
// A timer interrupts it every two milliseconds and the handler notes where it was. Every two seconds the
// notes go to /data/log/hr-pc, one PCR line each: the time, the thread, the place and its caller as
// module+offset, and register x8 (the system call's number, if it was in one).
// A thread that waits is found at the same place again and again; those repeats are left out.
// (The thread's own CPU clock would leave the waits out by itself, but this kernel only looks at it a
// hundred times a second.)
#pragma once
#include <dirent.h>
#include <signal.h>
#include <sys/syscall.h>
#include <ucontext.h>
namespace hrprof {
constexpr u32 Slots=1u<<15;
struct Sample {u64 t,pc,lr;u32 tid,call;};
static Sample ring[Slots];
static u32 head;
static unsigned char writing;
static u64 nextDump;
static int threads[8];
struct Range {u64 from,to,file;char name[40];};
static void onTick(int,siginfo_t *info,void *raw){
    auto *uc=(ucontext_t*)raw;
    // Never wait in a signal handler. Drop a sample if a writer or the
    // snapshot reader is active, rather than publishing a partial record.
    if(__atomic_test_and_set(&writing,__ATOMIC_ACQUIRE))return;
    if(head==Slots){__atomic_clear(&writing,__ATOMIC_RELEASE);return;}
    u32 i=head++;
    ring[i].t=now();ring[i].pc=uc->uc_mcontext.pc;ring[i].lr=uc->uc_mcontext.regs[30];
    // x8 is the system call's number while the thread is in one. Each timer carries its thread's id.
    ring[i].call=(u32)uc->uc_mcontext.regs[8];ring[i].tid=(u32)info->si_value.sival_int;
    __atomic_clear(&writing,__ATOMIC_RELEASE);
}
static void arm(int tid){
    struct sigaction sa{};
    sa.sa_sigaction=onTick;sa.sa_flags=SA_SIGINFO|SA_RESTART;sigemptyset(&sa.sa_mask);
    sigaction(SIGPROF,&sa,nullptr);
    struct sigevent ev{};
    ev.sigev_notify=4; // SIGEV_THREAD_ID: this thread alone
    ev.sigev_signo=SIGPROF;ev.sigev_notify_thread_id=tid;ev.sigev_value.sival_int=tid;
    int id=0;
    if(syscall(SYS_timer_create,CLOCK_MONOTONIC,&ev,&id))return;
    struct itimerspec every{{0,2000000},{0,2000000}};
    syscall(SYS_timer_settime,id,0,&every,nullptr);
}
// The executable mappings of this process, read afresh for each report: shaders are compiled as it runs.
static u32 mappings(Range *out,u32 cap){
    int f=open("/proc/self/maps",O_RDONLY|O_CLOEXEC);
    if(f<0)return 0;
    static char text[8192];
    u32 n=0;size_t have=0;
    for(;;){
        ssize_t got=read(f,text+have,sizeof text-1-have);
        if(got<=0)break;
        have+=(size_t)got;text[have]=0;
        char *line=text;
        for(char *end;(end=strchr(line,'\n'));line=end+1){
            *end=0;
            unsigned long long a=0,b=0,off=0;char perms[8]={};int at=0;
            if(sscanf(line,"%llx-%llx %7s %llx %*s %*s %n",&a,&b,perms,&off,&at)<4||perms[2]!='x'||n==cap)continue;
            const char *path=at?line+at:"";
            const char *base=strrchr(path,'/');
            base=base?base+1:path;
            auto &r=out[n++];r.from=a;r.to=b;r.file=off;
            snprintf(r.name,sizeof r.name,"%s",*base?base:"[compiled]");
        }
        have=strlen(line);
        memmove(text,line,have);
    }
    close(f);return n;
}
static void report(u64 t){
    static Range ranges[2048];
    static char out[16384];
    static Sample snapshot[Slots];
    if(__atomic_test_and_set(&writing,__ATOMIC_ACQUIRE))return;
    const u32 last=head;
    memcpy(snapshot,ring,last*sizeof(Sample));
    head=0;
    __atomic_clear(&writing,__ATOMIC_RELEASE);
    if(!last)return;
    u32 n=mappings(ranges,2048),kept=0;
    auto place=[&](u64 pc,char *to,size_t size){
        for(u32 i=0;i<n;i++)if(pc>=ranges[i].from&&pc<ranges[i].to){
            // Compiled shaders have no file to be found in again.
            snprintf(to,size,"%s+%llx",ranges[i].name,ranges[i].name[0]=='['?0ull:(unsigned long long)(pc-ranges[i].from+ranges[i].file));
            return;
        }
        snprintf(to,size,"?");
    };
    int log=open("/data/log/hr-pc",O_CREAT|O_APPEND|O_WRONLY|O_CLOEXEC,0600);
    if(log<0)return;
    size_t at=0;
    struct Prior {u32 tid,same;u64 pc,lr;} prior[8]={};
    for(u32 i=0;i<last;i++){
        auto s=snapshot[i];
        auto &p=prior[s.tid&7];
        p.same=p.tid==s.tid&&s.pc==p.pc&&s.lr==p.lr?p.same+1:0;
        p.tid=s.tid;p.pc=s.pc;p.lr=s.lr;
        if(p.same>=2)continue;
        char here[64],from[64];
        place(s.pc,here,sizeof here);place(s.lr,from,sizeof from);
        at+=snprintf(out+at,sizeof out-at,"PCR %llu %u %s %s %u\n",(unsigned long long)(s.t/1000),s.tid,here,from,s.call);
        kept++;
        if(at>sizeof out-200){write(log,out,at);at=0;}
    }
    at+=snprintf(out+at,sizeof out-at,"PCS %llu %d n=%u kept=%u\n",(unsigned long long)(t/1000),getpid(),last,kept);
    write(log,out,at);
    close(log);
}
// The driver runs the recorded commands on a thread of its own, which never comes through here. It was
// started by the render thread and so bears its name: every thread of that name gets a timer.
static void others(){
    DIR *d=opendir("/proc/self/task");
    if(!d)return;
    while(auto e=readdir(d)){
        if(e->d_name[0]<'0'||e->d_name[0]>'9')continue;
        char path[64],name[32]={};
        snprintf(path,sizeof path,"/proc/self/task/%s/comm",e->d_name);
        int f=open(path,O_RDONLY|O_CLOEXEC);
        if(f<0)continue;
        read(f,name,sizeof name-1);close(f);
        if(strncmp(name,"RSUniRender",11))continue;
        int tid=atoi(e->d_name);
        for(int &slot:threads){
            int seen=__atomic_load_n(&slot,__ATOMIC_ACQUIRE);
            if(seen==tid)break;
            if(!seen){
                int none=0;
                if(__atomic_compare_exchange_n(&slot,&none,tid,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)){arm(tid);break;}
                if(none==tid)break;
            }
        }
    }
    closedir(d);
}
// Called as a command buffer is begun: seldom enough to cost nothing, and on the thread that records.
static inline void tick(){
    static const bool enabled=getenv("HR_PROF")!=nullptr;
    if(!enabled)return;
    int tid=(int)syscall(SYS_gettid);
    for(int &slot:threads){
        int seen=__atomic_load_n(&slot,__ATOMIC_ACQUIRE);
        if(seen==tid)break;
        if(!seen){
            int none=0;
            if(__atomic_compare_exchange_n(&slot,&none,tid,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)){arm(tid);break;}
            if(none==tid)break;
        }
    }
    u64 t=now(),due=__atomic_load_n(&nextDump,__ATOMIC_RELAXED);
    if(t<due||!__atomic_compare_exchange_n(&nextDump,&due,t+2000000000ULL,false,__ATOMIC_RELAXED,__ATOMIC_RELAXED))return;
    static unsigned char reporting;
    if(__atomic_test_and_set(&reporting,__ATOMIC_ACQUIRE))return;
    others();
    report(t);
    __atomic_clear(&reporting,__ATOMIC_RELEASE);
}
}
