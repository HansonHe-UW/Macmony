// Only built into the disposable compatibility VM, never the install or lab VM.
#include <sys/resource.h>
#include <stdarg.h>
#include <sys/time.h>
static void mkpath(const char *rel){
    char b[500]; snprintf(b,sizeof b,ROOT "/%s",rel);
    for(char *p=b+strlen(ROOT)+1;*p;p++)if(*p=='/'){*p=0;mkdir(b,0755);*p='/';}
    mkdir(b,0755);
}
static void write_text(const char*path,const char*fmt,...) {
    int fd=open(path,O_CREAT|O_WRONLY|O_TRUNC|O_NOFOLLOW,0644);
    if(fd<0)return;
    va_list ap;va_start(ap,fmt);vdprintf(fd,fmt,ap);va_end(ap);close(fd);
}
static int pipes[4]={-1,-1,-1,-1};
static void make_input(int id,const char *name,const char*attrs){
    char path[500],dest[500],src[500];
    snprintf(path,sizeof path,"sys/devices/virtual/input/input%d/event%d",id,id);mkpath(path);
    snprintf(path,sizeof path,ROOT "/sys/devices/virtual/input/input%d/name",id);
    write_text(path,"%s\n",name);
    snprintf(path,sizeof path,ROOT "/sys/devices/virtual/input/input%d/uevent",id);
    write_text(path,"PRODUCT=6/1/1/1\nNAME=\"%s\"\nPHYS=\"msh/input%d\"\n%s",name,id,attrs);
    snprintf(path,sizeof path,ROOT "/sys/devices/virtual/input/input%d/event%d/uevent",id,id);
    write_text(path,"MAJOR=13\nMINOR=%d\nDEVNAME=input/event%d\n",64+id,id);
    snprintf(path,sizeof path,ROOT "/sys/devices/virtual/input/input%d/subsystem",id);
    symlink("../../../../../class/input",path);
    snprintf(path,sizeof path,ROOT "/sys/devices/virtual/input/input%d/event%d/subsystem",id,id);
    symlink("../../../../../../class/input",path);
    snprintf(src,sizeof src,"../../devices/virtual/input/input%d",id);
    snprintf(dest,sizeof dest,ROOT "/sys/class/input/input%d",id);symlink(src,dest);
    snprintf(src,sizeof src,"../../devices/virtual/input/input%d/event%d",id,id);
    snprintf(dest,sizeof dest,ROOT "/sys/class/input/event%d",id);symlink(src,dest);
    snprintf(dest,sizeof dest,ROOT "/sys/dev/char/13:%d",64+id);symlink(src,dest);
    snprintf(path,sizeof path,ROOT "/dev/input/event%d",id);
    mkfifo(path,0600);chmod(path,01660|id);
    int hold=open(path,O_RDWR|O_NONBLOCK|O_CLOEXEC);
    if(hold<0)perror("input pipe"); else pipes[id]=hold;
}
#ifdef HR_PRELOAD_TEST
// Diagnostic copy only. Use the image's own appspawn loader for ArkUI.
static void test_preload(void) {
    const char *path=ROOT "/system/etc/appspawn/appspawn_preload.json";
    char data[8192]={0};
    int fd=open(path,O_RDONLY|O_NOFOLLOW);
    if(fd<0)return;
    ssize_t n=read(fd,data,sizeof(data)-1);
    close(fd);
    char *pos=strstr(data,"\"animator\",");
    if(n>0 && n<(ssize_t)sizeof(data)-1 && pos && !strstr(data,"\"curves\"")){
        write_text(path,"%.*s\"curves\", %s",(int)(pos-data),data,pos);
        puts("DIAG: requested stock curves preloading");
    }
}
#endif
#include "size.h"
static int screen_w=1280,screen_h=720; // hr_size() at the start of a session
#include "network.h"
#include "panel.h"
// The Mac's time zone, as the host puts it on the kernel's command line (macos/Machine.swift): a plain
// zone name such as Asia/Shanghai. Upstream takes Android's the same way. UTC when there is none.
static void host_zone(char zone[64]){
    strcpy(zone,"UTC");
    char line[2048]={0};
    int fd=open("/proc/cmdline",O_RDONLY|O_CLOEXEC);
    if(fd<0)return;
    ssize_t n=read(fd,line,sizeof line-1);close(fd);
    if(n<=0)return;
    char *p=strstr(line," hr.zone=");
    if(!p)return;
    p+=9;
    size_t l=strspn(p,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789/_+-");
    if(l && l<64 && (p[l]==' '||p[l]=='\n'||!p[l])){memcpy(zone,p,l);zone[l]=0;}
}
static void setup_pc(void) {
    char zone[64];host_zone(zone);
    printf("PANEL size %dx%d\n",screen_w,screen_h);
    panel_config();
#ifdef HR_PRELOAD_TEST
    test_preload();
#endif
    const char* dirs[]={"log","mnt/sandbox","mnt/data","updater","eng_system","eng_chipset","module_update",
        "dev/unix/socket","dev/memcg","dev/cpuset","dev/cpuctl","dev/__parameters__","dev/input","dev/msh",
        "storage","config","cust","data","tmp","sys","sys/class/input","sys/dev/char","sys/class/power_supply/battery",
        "sys/class/power_supply/usb",".fake/proc/dsmm",NULL};
    for(int j=0;dirs[j];j++)mkpath(dirs[j]);
    mkpath("data/service/el1/public/profiles/debug");
    mkpath("data/service/el1/public/profiles/release");
    // Mirror the stock library, unchanged, for services whose Linux cwd is
    // the chipset view. Keep the original protection and validation routines.
    mkpath("mnt/sandbox/chipset/system/lib64");
    const char *metadata="/system/lib64/libcode_crypto_metadata_process_utils.z.so";
    char original[320],local[320];
    snprintf(original,sizeof original,"%s%s",ROOT,metadata);
    snprintf(local,sizeof local,"%s/mnt/sandbox/chipset%s",ROOT,metadata);
    if(access(local,F_OK)&&link(original,local))perror("system library link");
    char serial[40]={0}; FILE *conf=fopen("/data/pc/config","r");
    if(conf){char line[320];while(fgets(line,sizeof line,conf))
        if(sscanf(line,"device.serial=%39[A-Za-z0-9]",serial)==1)break;
        fclose(conf);}
    if(!serial[0]){puts("Missing instance settings");_exit(1);}
    write_text(ROOT "/.fake/proc/cmdline","ohos.boot.hardware=msh ohos.boot.mode=normal ohos.boot.reboot_reason=AP_S_COLDBOOT ohos.boot.root_package=true devmodel=HAD-W24 certifiedModel=HAD-W24 vendorcountry=hw/cn oemSn=%s ohos.boot.msh_zone=%s ohos.boot.sn=%s quiet\n",serial,zone,serial);
    // The PC base package has neither the separate external custom nor preload
    // payloads. Match Main.identity() in the upstream Android host.
    if(access(ROOT "/preload/etc/param/meta.para",F_OK)!=0)
        write_text(ROOT "/sys_prod/etc/xml/compose_package_content.xml",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<tag><contain_custom_package>no</contain_custom_package>"
            "<contain_preload_package>no</contain_preload_package></tag>\n");
    // Main.cable() upstream: the setup guide without the pages of the anti-theft lock and the
    // recovery keys. They ask Huawei's own trusted apps, which this system does not have, so
    // they cannot be passed here. HwStartupGuide reads etc/oobe/oobe_page.json and knows these keys.
    mkpath("sys_prod/etc/oobe");
    write_text(ROOT "/sys_prod/etc/oobe/oobe_page.json","%s",
        "[{\"key\":\"activation_lock\",\"action\":\"delete\"},{\"key\":\"activation_lock_fail\",\"action\":\"delete\"},"
        "{\"key\":\"recover_key\",\"action\":\"delete\"},{\"key\":\"recovery_key_cloud\",\"action\":\"delete\"}]\n");
    printf("OOBE page overrides written=%d\n",access(ROOT "/sys_prod/etc/oobe/oobe_page.json",R_OK)==0);
    // Firmware takes the first value of a const.* parameter.
    write_text(ROOT "/.fake/proc/dsmm/dsl","%s",
               reduced_material() ? "const.hds.immersive_material_level=2\n" : "");
    write_text(ROOT "/dev/msh/zone","%s\n",zone);
    printf("ZONE %s\n",zone);
    write_text(ROOT "/sys/class/power_supply/battery/type","Battery\n");
    write_text(ROOT "/sys/class/power_supply/battery/capacity","90\n");
    write_text(ROOT "/sys/class/power_supply/battery/status","Charging\n");
    write_text(ROOT "/sys/class/power_supply/battery/present","1\n");
    write_text(ROOT "/sys/class/power_supply/usb/online","1\n");
    make_input(0,"msh touch screen","PROP=2\nEV=b\nKEY=400 0 0 0 0 0 0 0\nABS=260800000000003\n");
    write_text(ROOT "/sys/devices/virtual/input/input0/size","%d %d\n",screen_w,screen_h);
    make_input(1,"msh keys","PROP=0\nEV=3\nKEY=40000000 1e000000000000 0\n");
    make_input(2,"msh keyboard","PROP=0\nEV=100003\nKEY=1ffffffffffffff ffffffffffffffff ffffffffffffffff fffffffffffffffe\n");
    make_input(3,"msh mouse","PROP=0\nEV=7\nKEY=1f0000 0 0 0 0\nREL=1943\n");
}
static void log_redirect(const char*path){
    int f=open(path,O_WRONLY|O_CREAT|O_TRUNC,0600);if(f<0)_exit(4);
    dup2(f,1);dup2(f,2);close(f);
}
static int tail_log(const char *path,int limit,int only_errors){
    enum { MAX_LINES=60 };
    if(limit<=0)return 0;
    if(limit>MAX_LINES)limit=MAX_LINES;
    FILE *f=fopen(path,"r");if(!f)return 0;
    char buf[1600],lines[MAX_LINES][250];
    int n=0;
    while(fgets(buf,sizeof buf,f)){
        if(strstr(buf,"HiLogBase:")||strstr(buf,"HiLog:"))continue;
        if(only_errors && !strstr(buf,"crash")&&!strstr(buf,"exit")&&!strstr(buf,"[Error")&&!strstr(buf,"failed")&&!strstr(buf,"not found")&&!strstr(buf,"[FATAL"))continue;
        if(strstr(buf,"serial")||strstr(buf,"oemSn")||strstr(buf,"ohos.boot.sn"))continue;
        buf[strcspn(buf,"\r\n")]=0;
        if(*buf){snprintf(lines[n%limit],250,"%.249s",buf);n++;}
    }
    fclose(f);
    printf("--%s (%d)--\n",path,n);
    for(int k=n>limit?n-limit:0;k<n;k++)puts(lines[k%limit]);
    return n;
}
static int report_progress(int sec){
    DIR *procs=opendir("/proc");if(!procs)return -1;
    int running=0;
    char path[320],name[80];struct dirent*entry;int count=0;
    printf("BOOT %ds ",sec);
    while((entry=readdir(procs))){
        if(entry->d_name[0]<'1'||entry->d_name[0]>'9')continue;
        snprintf(path,sizeof path,"/proc/%s/comm",entry->d_name);
        FILE *f=fopen(path,"r");if(!f)continue;
        if(fgets(name,sizeof name,f)){
            name[strcspn(name,"\r\n")]=0; count++;
            if(!strcmp(name,"render_service") || !strcmp(name,"samgr") || !strcmp(name,"appspawn") ||
               !strcmp(name,"composer_host") || !strcmp(name,"hilogd"))running++;
            if(strstr(name,"render")||strstr(name,"compose")||strstr(name,"alloc")||strstr(name,"shell")||strstr(name,"Shell")||strstr(name,"sceneboard")||strstr(name,"appspawn")||strstr(name,"systemui")||strstr(name,"hilog")||strstr(name,"samgr")||strstr(name,"init"))
                printf("%s ",name);
        }
        fclose(f);
    }
    closedir(procs);
    printf("count=%d frame=%d\n",count,access("/tmp/frame",F_OK)==0);
    return running;
}
#include "load.h"
#include "input.h"
#ifdef HR_PACE_TEST
#include "pace.h"
#endif
static long long clock_ms(void){
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (long long)t.tv_sec*1000+t.tv_nsec/1000000;
}
#include "status.h"
#include "prof.h"
#include "work.h"
#include "trial.h"
#ifdef HR_NET_TEST
#include "network_test.h"
#endif
#include "diag.h"
#include "renderlog.h"
#include "bundlelog.h"
#include "shutdown.h"
#include "sign.h"
#include "package.h"
// The software driver turns every shader into machine code with LLVM before it can draw with it, on the thread
// that runs the drawing commands: in a scripted session that was three quarters of that thread's running time.
// Mesa can keep the compiled code on disk and find it again, in this session and after a restart. The probes
// switch that off to start from nothing each time (program_environment); the desktop keeps it, in the instance's
// own data. hr.shadercache=0 on the kernel's command line is the old behaviour, for comparison.
#define SHADER_CACHE "/data/local/hr-shader-cache"
static void empty_folder(const char *path,int depth){
    DIR *d=opendir(path);
    if(!d)return;
    struct dirent *e;
    while((e=readdir(d))){
        if(!strcmp(e->d_name,".")||!strcmp(e->d_name,".."))continue;
        char child[512];struct stat st;
        snprintf(child,sizeof child,"%s/%s",path,e->d_name);
        if(lstat(child,&st))continue;
        if(S_ISDIR(st.st_mode)){if(depth<4){empty_folder(child,depth+1);rmdir(child);}}
        else unlink(child);
    }
    closedir(d);
}
static void shader_cache(void){
    char line[2048]={0};
    int fd=open("/proc/cmdline",O_RDONLY|O_CLOEXEC);
    ssize_t n=fd<0?0:read(fd,line,sizeof line-1);
    if(fd>=0)close(fd);
    if(n>0&&strstr(line," hr.shadercache=0"))return;
    if(n>0&&strstr(line," hr.shadercache=clear"))empty_folder(ROOT SHADER_CACHE,0); // a first run, for comparison
    // The cache holds machine code that the renderer will run. Only the renderer's own user ("graphics", 1003 in
    // the firmware's passwd) may write there; anything else that draws with Vulkan finds it closed and compiles
    // as before.
    if(mkdir(ROOT SHADER_CACHE,0700)&&errno!=EEXIST)return;
    if(chown(ROOT SHADER_CACHE,1003,1003)||chmod(ROOT SHADER_CACHE,0700))return;
    unsetenv("MESA_SHADER_CACHE_DISABLE");
    setenv("MESA_SHADER_CACHE_DIR",SHADER_CACHE,1);
    setenv("MESA_SHADER_CACHE_MAX_SIZE","256M",1);
}
static int start_desktop(int control){
    const int interactive=control>=0;
    hr_size(&screen_w,&screen_h);
    // Guest service sockets and input handles have a boot lifetime.
    // On a repeated diagnostic boot use fresh directories in the copy.
    const char *volatile_dirs[]={"dev/unix","dev/__parameters__","dev/input",NULL};
    for(int j=0;volatile_dirs[j];j++){
        char path[256],old[256];
        snprintf(path,sizeof path,ROOT "/%s",volatile_dirs[j]);
        snprintf(old,sizeof old,ROOT "/%s.old-%d",volatile_dirs[j],(int)time(NULL));
        if(!access(path,F_OK))rename(path,old);
    }
    // Each diagnostic run starts with fresh counters even on a warm disk copy.
    start_clock=time(NULL);
    int warm=access("/data/pc/run/kmsg",F_OK)==0;
    unlink("/data/pc/run/kmsg");
    unlink(ROOT "/data/log/hr-vk");
    unlink(ROOT "/data/log/hr-draw");
#ifdef HR_VK_EFFECTS
    unlink(ROOT "/data/log/hr-vk-effects");
#endif
#ifdef HR_VK_STATS
    unlink(ROOT "/data/log/hr-vk-stats");
#endif
    unlink(ROOT "/data/log/hr-rows");
    unlink(ROOT "/data/log/hr-images");
    unlink(ROOT "/data/log/hr-shader");
    setup_pc();
    sideload_trust();
    int release[2];
    if(pipe2(release,O_NONBLOCK|O_CLOEXEC))return 113;
    int input_worker=fork();
    if(!input_worker){close(release[1]);input_loop(release[0]);_exit(0);}
    close(release[0]);
    if(input_worker<0){close(release[1]);return 113;}
    pid_t service=fork();
    if(!service){
        execl("/opt/hr/desktop-display","desktop-display",interactive?"window":"probe",(char*)NULL);_exit(127);
    }
    if(service<0)return 109;
    usleep(100000);
    pid_t core=fork();
    if(!core){
        log_redirect("/tmp/init.log");
        program_environment();
        shader_cache();
        if(interactive){
            char cmdline[2048]={};
            int args=open("/proc/cmdline",O_RDONLY|O_CLOEXEC);
            if(args>=0){
                ssize_t length=read(args,cmdline,sizeof cmdline-1);close(args);
                if(length>0){
#ifdef HR_VK_EFFECTS
                    if(strstr(cmdline," hr.draw=1"))setenv("HR_VK_DRAW","1",1);
                    if(strstr(cmdline," hr.draw=2"))setenv("HR_VK_DRAW","2",1);
                    if(strstr(cmdline," hr.draw=3"))setenv("HR_VK_DRAW","3",1);
                    if(strstr(cmdline," hr.draw=4"))setenv("HR_VK_DRAW","4",1);
                    if(strstr(cmdline," hr.draw=5"))setenv("HR_VK_DRAW","5",1);
                    if(strstr(cmdline," hr.effects=1"))setenv("HR_VK_EFFECTS","1",1);
#endif
                    if(strstr(cmdline," hr.prof=1"))setenv("HR_PROF","1",1); // bridge/pc_prof.hpp
                    if(strstr(cmdline," hr.vkusage=1"))setenv("HR_VK_USAGE","1",1); // bridge/vk_usage.hpp
                    if(strstr(cmdline," hr.vkusage=2"))setenv("HR_VK_USAGE","2",1);
                    if(strstr(cmdline," hr.capture=1"))setenv("HR_PASS_CAPTURE","1",1); // bridge/pass_capture.hpp
                    const char *workers=strstr(cmdline," hr.workers=");
                    if(workers && workers[12]>='1' && workers[12]<='6'){
                        char value[2]={workers[12],0};setenv("LP_NUM_THREADS",value,1);
                        printf("RASTER workers=%s\n",value);
                    }
                }
            }
        }
        struct rlimit nofiles={32768,32768};
        setrlimit(RLIMIT_NOFILE,&nofiles);
        execl(RUNTIME,"msh","1" ROOT,"/system/bin/init","/bin/init","--second-stage","0",(char*)NULL);
        _exit(127);
    }
    if(core<0)return 110;
    int status,ended=0,active=0,empty=0;
    off_t offset=0;
    int complete=0,save=0,clean=0;
    long long next_tick=clock_ms()+1000;
#ifdef HR_PACE_TEST
    int pace=0;
#endif
    pid_t prof_worker=0;
    int work=0,trial=0;
    int hold=82; // seconds an unattended warm boot is watched; hr.hold=N (82 to 600) for a later look
#ifdef HR_AUDIO_TEST
    int test_sound=0;
#endif
    {
        char line[2048]={0};
        int fd=open("/proc/cmdline",O_RDONLY|O_CLOEXEC);
        if(fd>=0){
            ssize_t n=read(fd,line,sizeof line-1);close(fd);
            const char *at=n>0?strstr(line," hr.hold="):NULL;
            int v=at?atoi(at+9):0;
            if(v>=82 && v<=600)hold=v;
            work=n>0&&strstr(line," hr.work=1")!=NULL; // guest/runtime/work.h
            trial=n>0&&strstr(line," hr.trial=1")!=NULL; // guest/runtime/trial.h
            if(n>0&&strstr(line," hr.prof=1")){ // guest/runtime/prof.h
                prof_worker=fork();
                if(!prof_worker){profile_threads();_exit(0);}
            }
#ifdef HR_PACE_TEST
            pace=n>0&&strstr(line," hr.pace=1")!=NULL;
#endif
#ifdef HR_AUDIO_TEST
            test_sound=n>0 && strstr(line," hr.audiotest=1")!=NULL;
#endif
        }
    }
    for(int k=1;interactive || k<=(warm?hold:390);k++){
        if(interactive){
            struct pollfd signal_fd={control,POLLIN,0};
            long long delay=next_tick-clock_ms();
            int polled=delay>0?poll(&signal_fd,1,(int)delay):0;
            if(polled<0 && errno==EINTR){k--;continue;}
            if(polled!=0){
                char c=0;
                if(polled>0 && read(control,&c,1)==1){
                    if(c=='F'||c=='W'||c=='w'){ // input worker: let go of held keys; scroll as the Mac does, or as a wheel
                        (void)write(release[1],&c,1);
                        k--;continue;
                    }
                    if(c=='H'){
                        // A package while the desktop runs, as upstream installs them: 'H', its size in digits,
                        // a line feed, the bytes. install_package() below takes it once HarmonyOS has started.
                        char size[16]={0};size_t at=0;int whole=0;
                        while(at<sizeof size-1){
                            struct pollfd more={control,POLLIN,0};
                            if(poll(&more,1,5000)<=0||read(control,size+at,1)!=1)break;
                            if(size[at]=='\n'){size[at]=0;whole=1;break;}
                            at++;
                        }
                        if(!whole)puts("HAP refused: no size came with it");
                        else (void)stage_package(control,size,1);
                        next_tick=clock_ms()+1000;
                        k--;continue;
                    }
                    if(c=='0'||c=='1'){
                        // Simulate an Ethernet link event only. The Linux
                        // transport is still NAT-connected during this test.
                        if(publish_network(&lease,c=='1' && lease.connected))perror("link event");
                        k--;continue;
                    }
                    if(c=='S' && hap_worker>0){
                        puts("SHUTDOWN pending package");
                        save=1;
                        break;
                    }
                    if(c=='S'){
                        save=1;
                        if(complete && !ended)clean=shutdown_desktop(core)==0;
                        printf("SHUTDOWN harmony=%d\n",clean);
                        break;
                    }
                    if(c=='Q')puts("SESSION stop requested");
                    else puts("SESSION unexpected command");
                }else puts("SESSION control closed");
                break;
            }
            next_tick=clock_ms()+1000;
        }else sleep(1);
        pid_t stopped;
        while((stopped=waitpid(-1,&status,WNOHANG))>0){
            if(stopped==hap_worker)package_finished(status);
            if(stopped==core||stopped==service){ended=1;printf("BOOT stopped %s status=%d\n",stopped==core?"init":"display",status);}
        }
        if(k==1 || k%((interactive && k>300)?30:5)==0 || ended){
            int running=report_progress(k);
            if(!interactive || k<=300)sample_load();
            if(running>=4)active=1;
            if(active && running==0)empty++;
            else empty=0;
            if(empty>=3){puts("SESSION services stopped");break;}
        }
#ifdef HR_NET_TEST
        if(!interactive && warm)test_network(k);
#endif
#ifdef HR_AUDIO_TEST
        if(test_sound && interactive && warm && complete && k==complete+5){
            pid_t probe=fork();
            if(!probe){
                alarm(8);program_environment();
                execl(RUNTIME,"msh",ROOT,PROBE,"hr-probe","audio",(char*)NULL);
                _exit(127);
            }
            printf("AUDIOPROBE exit=%d\n",probe<0?-1:wait_child(probe));
        }
#endif
#ifdef HR_INPUT_TEST
        if(warm && k==49){
            puts("INPUT pointer");
            emit_event(pipes[3],EV_REL,REL_X,154);emit_event(pipes[3],EV_REL,REL_Y,48);emit_event(pipes[3],EV_SYN,SYN_REPORT,0);
        }
        if(warm && k==56){
            puts("INPUT tab");
            emit_event(pipes[2],EV_KEY,KEY_TAB,1);emit_event(pipes[2],EV_SYN,SYN_REPORT,0);
            usleep(40000);
            emit_event(pipes[2],EV_KEY,KEY_TAB,0);emit_event(pipes[2],EV_SYN,SYN_REPORT,0);
        }
#endif
        if(interactive && complete && k>=complete+2)install_package();
#ifdef HR_PACE_TEST
        if(interactive && warm && complete && pace && k==26){
            if(fork()==0){test_pace();_exit(0);}
        }
#endif
        // On a still desktop, or with the scripted use of it going on at the same time.
        if(interactive && warm && complete && trial && k==(work?58:40)){
            if(fork()==0){test_trial();_exit(0);}
        }
        if(interactive && warm && complete && work && k==50){
            if(fork()==0){test_work();_exit(0);}
        }
        if(k==20){inspect_status(8);inspect_status(9);inspect_status(10);}
        if(!interactive && k==13)bundle_monitor();
        if(!interactive && k==25)observe_services();
        if(!interactive && (k==30||k==120)){inspect_spawner();for(int w=4;w<=7;w++)inspect_status(w);}
        if(!interactive && (k==45||k==75))inspect_drivers();
        if(k%15==0 && k<=390)report_bundles(k);
        if(!interactive && (k==65 || k==150 || k==220 || k==300))inspect_status(0);
        if(!interactive && (k==11 || k==13 || k==15 || k==18 || k==22 || k==28 || k==39 || k==60 || k==100 || (k>=155 && k<=185 && k%3==0)))sample_renderlog();
        if(!interactive && (k==18 || k==24 || k==35))tail_log(ROOT "/data/log/hr-shader",30,0);
        if(k==20 || k==40 || k==60 || k==120)tail_log(ROOT "/data/log/hr-vk",4,0);
#ifdef HR_VK_STATS
        if(k==12||k==18||k==24||k==40||k==65)tail_log(ROOT "/data/log/hr-vk-stats",32,0);
#endif
#ifdef HR_VK_EFFECTS
        if(k==16||k==20||k==24||k==40||k==65||k==120||k%300==0)tail_log(ROOT "/data/log/hr-draw",40,0);
        if(k==18||k==24||k==40||k==65||k==120)tail_log(ROOT "/data/log/hr-vk-effects",12,0);
#endif
        if(k==30 || k==75 || k==150 || k==300)tail_log(ROOT "/data/log/hr-rows",40,0); // row lengths: buffer against driver (bridge/rows.hpp)
        if(k>=12 && k%4==0) {
            FILE *kf=fopen("/data/pc/run/kmsg","r");
            if(kf){
                char *record=NULL;size_t z=0;
                if(fseeko(kf,0,SEEK_END)==0 && ftello(kf)<offset)offset=0;
                if(fseeko(kf,offset,SEEK_SET)==0){
                    while(getline(&record,&z,kf)>0){
                        if(!complete && strstr(record,"All boot events are fired")){complete=k;puts("SESSION boot complete");}
                        if(strstr(record,"Child process render_service(pid ")){puts("SESSION renderer stopped");ended=1;break;}
                        if(strstr(record,"SceneBoard exits")||strstr(record,"critical service crashed")){puts("SESSION services stopped");ended=1;break;}
                    }
                    off_t pos=ftello(kf);if(pos>=0)offset=pos;
                }
                free(record);fclose(kf);
            }
        }
        if(ended || (!interactive && !warm && complete && k-complete>=50))break;
    }
    if(hap_worker>0){kill(hap_worker,SIGKILL);wait_child(hap_worker);}
    clear_package();
    if(!interactive || ended){
        tail_log(ROOT "/data/log/hr-images",26,0);
        bundle_report();
        package_state();
        observe_services();
        sample_renderlog();
        diagnose_guest();
        tail_log("/tmp/init.log",5,0);
        tail_log("/data/pc/run/rt.log",8,0);
        tail_log(ROOT "/data/log/mesa.log",6,0);
    }
    // This PID 1 owns only the disposable VM. Stop only the matching guest runtime.
    DIR *procs=opendir("/proc");
    if(procs){
        struct dirent *e;
        while((e=readdir(procs))){
            int pid=atoi(e->d_name);if(pid<=1)continue;
            char path[80],exe[256];snprintf(path,sizeof path,"/proc/%d/exe",pid);
            ssize_t len=readlink(path,exe,sizeof(exe)-1);if(len<0)continue;exe[len]=0;
            if(!strcmp(exe,RUNTIME)||!strcmp(exe,"/opt/hr/desktop-display"))kill(pid,SIGKILL);
        }
        closedir(procs);
    }
    close(release[1]);
    if(input_worker>0)kill(input_worker,SIGTERM);
    if(prof_worker>0)kill(prof_worker,SIGKILL);
    for(int j=0;j<4;j++)if(pipes[j]>=0)close(pipes[j]);
    usleep(250000);while(waitpid(-1,&status,WNOHANG)>0){}
    if(save){
        sync();
        int unmounted=0;
        for(int i=0;i<40;i++){
            if(umount("/data")==0){unmounted=1;break;}
            if(errno!=EBUSY)break;
            usleep(50000);
        }
        printf("SHUTDOWN unmounted=%d\n",unmounted);
        if(!clean||!unmounted)return 116;
    }
    return access("/tmp/frame",R_OK)==0 ? 0:115;
}
