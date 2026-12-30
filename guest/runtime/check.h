// All operations below happen in the isolated VM on a cloned instance.
// Only the desktop VM has NAT. Neither runtime mode has a shared folder.
#include <dirent.h>
#include <sys/sendfile.h>
#define ROOT "/data/pc/root"
#define RUNTIME "/opt/hr/runtime"
#define PROBE "/system/bin/hr-probe"
static int copy_binary(const char* src,const char*dst){
    int f=open(src,O_RDONLY|O_CLOEXEC);
    if(f<0) return -1;
    int t=open(dst,O_CREAT|O_TRUNC|O_WRONLY|O_CLOEXEC|O_NOFOLLOW,0755);
    if(t<0){close(f);return -1;}
    ssize_t n;
    do {n=sendfile(t,f,NULL,1<<20);}while(n>0 || (n<0&&errno==EINTR));
    int r=close(t);
    close(f);
    return n<0 || r!=0 ? -1:0;
}
static void program_environment(void) {
    if(prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)) _exit(125);
    clearenv();
    setenv("PATH","/system/bin:/bin",1);
    setenv("HOME","/tmp",1);
    setenv("MESA_SHADER_CACHE_DISABLE","true",1);
    setenv("LP_NUM_THREADS","1",1);
    setenv("LD_LIBRARY_PATH","/usr/lib:/vendor/lib64/passthrough:/system/lib64:/system/lib64/ndk",1);
}
static int run_probe(const char *library,const char *mode) {
    printf("BEGIN %s %s\n",library?library:"dynamic ELF",mode?mode:"");
    pid_t pid=fork();
    if(!pid){
        alarm(18);program_environment();
        int log=open("/tmp/link.log",O_RDWR|O_CREAT|O_TRUNC,0600);
        if(log>=0){dup2(log,2);close(log);}
        execl(RUNTIME,"msh",ROOT,PROBE,"hr-probe",library,mode,(char*)NULL);
        _exit(127);
    }
    int r=wait_child(pid);
    FILE *log=fopen("/tmp/link.log","r");
    if(log){char buf[512];int shown=0;
        while(shown<8 && fgets(buf,sizeof buf,log)){
            if(strstr(buf,"HiLogBase:")||strstr(buf,"HiLog:"))continue;
            printf("guest %s",buf);shown++;
        }
        fclose(log);
    }
    printf("END result=%d\n",r);
    return r;
}
#include "desktop.h"
// Droidmony sends every FD of a transaction via a separate SCM_RIGHTS
// datagram before making the transaction visible to the receiving thread.
// A queue shorter than the batch stalls both ends. Set the guest limit
// before any Binder sockets are created. This is the Linux VM's own procfs.
static int binder_capacity(void) {
    const char *path="/proc/sys/net/unix/max_dgram_qlen";
    const int capacity=1024; // matches the per-process inbound table in binder.cc
    int before=0,after=0;
    FILE *f=fopen(path,"r");if(!f)return -1;
    int got=fscanf(f,"%d",&before);fclose(f);if(got!=1)return -1;
    if(before<capacity){
        f=fopen(path,"w");if(!f)return -1;
        int n=fprintf(f,"%d\n",capacity);
        if(fclose(f)||n<0)return -1;
    }
    f=fopen(path,"r");if(!f)return -1;
    got=fscanf(f,"%d",&after);fclose(f);
    printf("BINDER datagram queue before=%d after=%d\n",before,after);
    return got==1 && after>=capacity ? 0:-1;
}
static int probe_packages(int boot,int control) {
    if(boot && binder_capacity()){perror("Binder queue");return 111;}
    if(access(ROOT "/system/bin/init",X_OK)) {perror("system");return 101;}
    mkdir("/data/pc/run",0700);
    mkdir(ROOT "/dev/unix",0700);mkdir(ROOT "/dev/unix/socket",0700);
    mkdir(ROOT "/dev/__parameters__",0700);
    // Independent staging area for the Mesa dependencies.
    if(mkdir(ROOT "/usr/lib",0755) && errno!=EEXIST) {perror("usr/lib");return 102;}
    DIR* libs=opendir("/usr/lib");
    if(!libs)return 103;
    struct dirent *e;
    while((e=readdir(libs))){
        if(strncmp(e->d_name,"lib",3)||!strstr(e->d_name,".so"))continue;
        char src[400],dst[400];
        snprintf(src,sizeof src,"/usr/lib/%s",e->d_name);
        snprintf(dst,sizeof dst,ROOT "/usr/lib/%s",e->d_name);
        if(access(dst,F_OK)==0)continue;
        if(copy_binary(src,dst)){perror(src);closedir(libs);return 104;}
    }
    closedir(libs);
    if(copy_binary("/opt/hr/hr-probe",ROOT PROBE) ||
       copy_binary("/opt/hr/vulkan.msh.so",ROOT "/vendor/lib64/passthrough/vulkan.msh.so")){
        perror("deploy");return 105;
    }
    symlink("/system/lib/ld-musl-aarch64.so.1",ROOT "/usr/lib/libc.musl-aarch64.so.1");
    if(boot && (copy_binary("/opt/hr/libdisplay_buffer_vdi_impl.z.so",ROOT "/vendor/lib64/passthrough/indirect/libdisplay_buffer_vdi_impl.z.so")||
                copy_binary("/opt/hr/libdisplay_composer_vdi_impl.z.so",ROOT "/vendor/lib64/libdisplay_composer_vdi_impl.z.so"))){
        perror("display drivers");return 108;
    }
    if(boot && prepare_network()){perror("desktop network");return 112;}
    pid_t daemon_pid=fork();
    if(!daemon_pid){
        program_environment();
        execl(RUNTIME,"msh","-d",ROOT,(char*)NULL);
        _exit(127);
    }
    if(daemon_pid<0)return 106;
    usleep(400000);
    if(boot) return start_desktop(control);
    int result=run_probe(NULL,NULL);
    if(result==0){
        run_probe("/system/lib64/libvulkan.so",NULL);
#ifdef HR_PRELOAD_TEST
        run_probe("/system/lib64/platformsdk/libace_napi.z.so",NULL);
        run_probe("/system/lib64/platformsdk/libace_compatible.z.so",NULL);
#endif
        run_probe("/usr/lib/libhr-lavapipe.so",NULL);
        int direct=run_probe("/vendor/lib64/passthrough/vulkan.msh.so","direct");
        result=run_probe("/system/lib64/libvulkan.so","system");
        if(!result)result=direct;
    }
    kill(daemon_pid,SIGTERM);
    wait_child(daemon_pid);
    return result;
}
