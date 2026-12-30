#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/futex.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/reboot.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <linux/vm_sockets.h>
#include <unistd.h>

static void poweroff(void) {
    sync();
    if (umount("/data") && errno != EINVAL) perror("unmount");
    reboot(RB_POWER_OFF);
    for (;;) pause();
}
static void failed(const char *why) {
    perror(why);
    poweroff();
}
static int wait_child(pid_t child) {
    int s;
    if (child <= 0 || waitpid(child,&s,0) < 0) return -1;
    return WIFEXITED(s) ? WEXITSTATUS(s) : -WTERMSIG(s);
}

static void ipc_test(void) {
    int f=memfd_create("hr",MFD_CLOEXEC), pair[2];
    if(f<0 || ftruncate(f,4096) || socketpair(AF_UNIX,SOCK_SEQPACKET,0,pair)) failed("memfd");
    int *word=mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_SHARED,f,0);
    if(word==MAP_FAILED) failed("mmap");
    pid_t child=fork();
    if(!child){
        close(pair[0]);
        if (write(pair[1],"!",1)!=1) _exit(5);
        struct timespec t={2,0};
        long r=syscall(SYS_futex,word,FUTEX_WAIT,0,&t,0,0);
        if(r<0 && errno!=EAGAIN) _exit(3);
        _exit(__atomic_load_n(word,__ATOMIC_ACQUIRE)==7 ? 0 : 4);
    }
    close(pair[1]);
    char ready;
    if(child<0 || read(pair[0],&ready,1)!=1) failed("child");
    __atomic_store_n(word,7,__ATOMIC_RELEASE);
    if(syscall(SYS_futex,word,FUTEX_WAKE,1,0,0,0)<0 || wait_child(child)!=0) failed("futex");
    close(pair[0]); munmap(word,4096); close(f);
}
static int run_msh(void) {
    pid_t pid=fork();
    if(!pid){
        if(prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)) _exit(125);
        execl("/msh","msh","/","/probe","probe",(char*)NULL);
        _exit(126);
    }
    return wait_child(pid);
}
static int read_marker(char marker[65]) {
    int f=open("/data/marker",O_RDONLY);
    if(f<0 && errno==ENOENT){ strcpy(marker,"empty"); return 0; }
    if(f<0) return -1;
    ssize_t n=read(f,marker,64); close(f);
    if(n!=32) return -1;
    marker[n]=0;
    return strspn(marker,"0123456789abcdef")==32 ? 0:-1;
}
static int write_marker(const char *v) {
    if(strlen(v)!=32 || strspn(v,"0123456789abcdef")!=32) return -1;
    int f=open("/data/.pending",O_WRONLY|O_CREAT|O_TRUNC|O_NOFOLLOW,0600);
    if(f<0) return -1;
    int ok=write(f,v,32)==32 && !fsync(f);
    close(f);
    if(!ok || rename("/data/.pending","/data/marker")) return -1;
    int dir=open("/data",O_DIRECTORY|O_RDONLY);
    if(dir<0) return -1;
    ok=!fsync(dir); close(dir);
    return ok?0:-1;
}
static int read_cmd(int fd,char *line,size_t cap) {
    for(size_t i=0;i<cap-1;i++){
        if(read(fd,line+i,1)!=1 || !line[i]) return 0;
        if(line[i]=='\n'){ line[i]=0; return 1; }
    }
    return 0;
}
#ifdef HR_INSTALLER
static int jvm(const char *action) {
    pid_t pid=fork();
    if(!pid){
        setenv("HOME","/tmp",1);
        setenv("LANG","C.UTF-8",1);
        setenv("PATH","/usr/lib/jvm/java-21-openjdk/bin:/opt/hr",1);
        umask(0077);
        execl("/usr/lib/jvm/java-21-openjdk/bin/java","java","-Xmx1536m","-XX:+UseSerialGC",
              "-XX:-UsePerfData","-Djava.awt.headless=true","-Dfile.encoding=UTF-8",
              "-cp","/opt/hr/installer.jar:/opt/hr/kotlin-stdlib.jar","hr.InstallKt",action,
              "/input/update.zip",(char*)NULL);
        perror("java");_exit(127);
    }
    return wait_child(pid);
}
static int installer(const char*cmd){
    if(!strcmp(cmd,"SELFTEST")) return jvm("selftest");
    if(!strcmp(cmd,"VERIFY")) return jvm("verify");
    if(mount("firmware","/input","virtiofs",MS_NODEV|MS_NOSUID|MS_NOEXEC|MS_RDONLY,NULL)){
        perror("input");return 90;
    }
    int r=jvm(!strcmp(cmd,"INSTALL")?"install":"check");
    sync();
    if(umount("/input")) perror("unmount firmware");
    return r;
}
#endif
#ifdef HR_RUNTIME
#include "runtime/check.h"
#endif
int main(void) {
    if(getpid()!=1) return 1;
    mount("devtmpfs","/dev","devtmpfs",0,NULL);
    int console=open("/dev/console",O_RDWR);
    if(console>=0) for(int i=0;i<=2;i++) dup2(console,i);
    setbuf(stdout,NULL); setbuf(stderr,NULL);
    signal(SIGPIPE,SIG_IGN);
    puts("HR guest: init");
    if(mount("proc","/proc","proc",0,NULL) || mount("sysfs","/sys","sysfs",0,NULL) ||
       mount("tmpfs","/run","tmpfs",0,NULL) || mount("tmpfs","/tmp","tmpfs",0,NULL)) failed("mount");
    for(int i=0;access("/dev/vdb",F_OK) && i<150;i++) usleep(20000);
    if(mount("/dev/vdb","/data","ext4",MS_NODEV|MS_NOSUID,NULL)) failed("data");
    FILE *links=fopen("/proc/net/dev","r");
    if(links){
        char line[320],name[32];int count=0;
        while(fgets(line,sizeof line,links)){
            if(strchr(line,':') && sscanf(line," %31[^:]:",name)==1 && strcmp(name,"lo")) {
                char node[80];snprintf(node,sizeof node,"/sys/class/net/%s/device",name);
                if(access(node,F_OK)==0){printf("LINUX interface=%s\n",name);count++;}
            }
        }
        fclose(links);
        printf("LINUX network_devices=%d eth0=%d\n",count,access("/sys/class/net/eth0",F_OK)==0);
    }
    struct utsname u; uname(&u);
    ipc_test();
    int msh=run_msh();
    printf("HR guest: %s %s page=%ld ipc=ok msh=%d\n",u.machine,u.release,sysconf(_SC_PAGESIZE),msh);
    struct sockaddr_vm addr={.svm_family=AF_VSOCK,.svm_cid=VMADDR_CID_ANY,.svm_port=5050};
    int server=socket(AF_VSOCK,SOCK_STREAM|SOCK_CLOEXEC,0);
    if(server<0 || bind(server,(void*)&addr,sizeof addr) || listen(server,2)) failed("vsock");
    for(;;) {
        int fd=accept4(server,NULL,NULL,SOCK_CLOEXEC);
        if(fd<0) continue;
        char cmd[128],marker[65];
        while(read_cmd(fd,cmd,sizeof cmd)) {
            if(!strcmp(cmd,"HELLO")) {
                dprintf(fd,"HR1 %s %ld ipc-ok msh=%d %s\n",u.machine,sysconf(_SC_PAGESIZE),msh,u.release);
#ifdef HR_INSTALLER
            } else if(!strcmp(cmd,"INSTALL") || !strcmp(cmd,"VERIFY") || !strcmp(cmd,"CHECK") || !strcmp(cmd,"SELFTEST")){
                int rc=installer(cmd);
                dprintf(fd,"RESULT %d\n",rc);
#endif
#ifdef HR_RUNTIME
            } else if(!strncmp(cmd,"HAP ",4)){
                if(stage_package(fd,cmd+4,0)){dprintf(fd,"ERR package\n");break;}
            } else if(!strcmp(cmd,"PROBE") || !strcmp(cmd,"BOOT") || !strcmp(cmd,"SESSION")){
                dprintf(fd,"RESULT %d\n",probe_packages(strcmp(cmd,"PROBE")!=0,!strcmp(cmd,"SESSION")?fd:-1));
            } else if(!strcmp(cmd,"FRAME")){
                int pic=open("/tmp/frame",O_RDONLY|O_NOFOLLOW);
                if(pic>=0){
                    char packet[65536]; ssize_t n; struct stat shot; size_t remaining=fstat(pic,&shot)?0:(size_t)shot.st_size;
                    while(remaining && (n=read(pic,packet,remaining<sizeof(packet)?remaining:sizeof(packet)))>0){
                        ssize_t sent=0;while(sent<n){ssize_t r=write(fd,packet+sent,n-sent);if(r<=0)break;sent+=r;}
                        if(sent<n)break;
                        remaining-=n;
                    }
                    close(pic);
                }
#endif
            } else if(!strcmp(cmd,"READ")){
                if(read_marker(marker)) dprintf(fd,"ERR read\n");
                else dprintf(fd,"VALUE %s\n",marker);
            } else if(!strncmp(cmd,"SAVE ",5)){
                dprintf(fd,"%s\n",write_marker(cmd+5)?"ERR write":"SAVED");
            } else if(!strcmp(cmd,"PING")) dprintf(fd,"PONG\n");
            else if(!strcmp(cmd,"DISPLAY")){
                pid_t pid=fork();
                if(!pid) {
                    setenv("XDG_RUNTIME_DIR","/run",1);
                    setenv("HOME","/tmp",1);
                    setenv("MESA_SHADER_CACHE_DISABLE","true",1);
                    setenv("LP_NUM_THREADS","3",1);
                    execl("/display-test","display-test",(char*)NULL);
                    perror("exec display-test"); _exit(126);
                }
                int result=wait_child(pid);
                if(result) dprintf(fd,"ERR display %d\n",result);
                else dprintf(fd,"DISPLAY OK 600\n");
            } else if(!strcmp(cmd,"STOP")){
                dprintf(fd,"BYE\n"); close(fd); close(server); usleep(80000); poweroff();
            } else dprintf(fd,"ERR unknown\n");
        }
        close(fd);
    }
}
