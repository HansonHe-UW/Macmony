// Limit each read-only diagnostic to a few seconds, all inside the VM.
static void inspect_status(int which){
    pid_t pid=fork();
    if(!pid){
        program_environment();
        alarm(5);
        log_redirect("/tmp/status");
        if(which==0)execl(RUNTIME,"msh",ROOT,"/system/bin/param","param","get","bootevent.boot.completed",(char*)NULL);
        if(which==1)execl(RUNTIME,"msh",ROOT,"/system/bin/bm","bm","dump","-a",(char*)NULL);
        if(which==2)execl(RUNTIME,"msh",ROOT,"/system/bin/aa","aa","dump","-a",(char*)NULL);
        if(which==3)execl(RUNTIME,"msh",ROOT,"/system/bin/param","param","get","bootevent",(char*)NULL);
        if(which==4)execl(RUNTIME,"msh",ROOT,"/system/bin/param","param","get","persist.appspawn.preload",(char*)NULL);
        if(which==5)execl(RUNTIME,"msh",ROOT,"/system/bin/param","param","get","persist.appspawn.preloadets",(char*)NULL);
        if(which==6)execl(RUNTIME,"msh",ROOT,"/system/bin/param","param","get","persist.sys.prefork.enable",(char*)NULL);
        if(which==7)execl(RUNTIME,"msh",ROOT,"/system/bin/param","param","get","const.startup.prelink.enable",(char*)NULL);
        if(which==8)execl(RUNTIME,"msh",ROOT,"/system/bin/param","param","get","const.hds.immersive_material_level",(char*)NULL);
        if(which==9)execl(RUNTIME,"msh",ROOT,"/system/bin/param","param","get","rosen.partialrender.enabled",(char*)NULL);
        if(which==10)execl(RUNTIME,"msh",ROOT,"/system/bin/param","param","get","rosen.uni.partialrender.enabled",(char*)NULL);
        _exit(127);
    }
    int rc=wait_child(pid),n=0,apps=0,printed=0;
    FILE *f=fopen("/tmp/status","r");
    if(!f)return;
    char buf[900];
    while(fgets(buf,sizeof buf,f)){
        if(strstr(buf,"HiLogBase")||strstr(buf,"HiLog:"))continue;
        if(strstr(buf,"com."))apps++;
        n++;
        if(printed<12 && (n<=3 || strcasestr(buf,"sceneboard")||strcasestr(buf,"launcher")||strcasestr(buf,"oobe")||strcasestr(buf,"setupwizard")||strcasestr(buf,"com.ohos.settings")||strcasestr(buf,"lockscreen"))){
            buf[strcspn(buf,"\r\n")]=0;
            if(which==8)printf("PANEL material actual=%.32s\n",buf);
            else if(which==9||which==10)printf("PANEL %spartial actual=%.32s\n",which==10?"uni-":"",buf);
            else printf("Status %d: %.140s\n",which,buf);
            printed++;
        }
    }
    fclose(f);printf("status %d result=%d lines=%d packages=%d\n",which,rc,n,apps);
}
static void observe_services(void){
    DIR *d=opendir("/proc");if(!d)return;
    struct dirent *e;
    char path[100],name[180]; int n=0;
    while((e=readdir(d))){
        int pid=atoi(e->d_name);if(pid<=1)continue;
        snprintf(path,sizeof path,"/proc/%d/cmdline",pid);
        FILE *p=fopen(path,"r");if(!p)continue;
        size_t len=fread(name,1,sizeof name-1,p);fclose(p);name[len]=0;
        for(size_t i=0;i<len;i++)if(!name[i])name[i]=' ';
        if(strstr(name,"/system/bin/") && !strstr(name,"hilog") && !strstr(name,".so")) {
            char *c=strstr(name,"/system/bin/")+12;
            c[strcspn(c," /")]=0;
            printf("TASK %s\n",c);
        }
        char comm[80]={0};snprintf(path,sizeof path,"/proc/%d/comm",pid);
        FILE *task=fopen(path,"r");
        if(task){if(fgets(comm,sizeof comm,task))comm[strcspn(comm,"\r\n")]=0;fclose(task);}
        if(!strcmp(comm,"installs")||!strcmp(comm,"foundation")||!strcmp(comm,"render_service")||!strcmp(comm,"accountmgr")||!strcmp(comm,"appspawn")||!strcmp(comm,"samgr")||!strcmp(comm,"init")){
            char cwd[300];snprintf(path,sizeof path,"/proc/%d/cwd",pid);
            ssize_t o=readlink(path,cwd,sizeof cwd-1);
            if(o>0){
                cwd[o]=0;printf("WORKDIR pid=%d %s %s\n",pid,comm,cwd);
                char full[500];
                snprintf(full,sizeof full,"%s/system/lib64/libcode_crypto_metadata_process_utils.z.so",cwd);
                printf("system library relative to %s folder present=%d\n",comm,access(full,R_OK)==0);
            }
        }
        char *c=strstr(name,"com.");
        if(c && n++<28) printf("PACKAGE %.80s\n",c);
    }
    closedir(d);
    const char*roots[]={ROOT "/data/log/faultlog/faultlogger",ROOT "/data/log/faultlog/temp",NULL};
    for(int i=0;roots[i];i++){
        d=opendir(roots[i]);if(!d)continue;
        int hits=0;
        while((e=readdir(d)))if(e->d_name[0]!='.' && hits++<12)printf("CRASH %.80s\n",e->d_name);
        closedir(d);
    }
}

static void package_state(){
    const char *dirs[]={"/data/app/el1/bundle/public","/data/app/el1/bundle","/data/service/el1/public/bms",
            "/data/service/el1/public/account","/data/app/el2/100/base","/data/service/el2/100","/data/service/el2/101",
            "/data/app/el2/101/base","/data/log","/data/log/hilog","/data/system",NULL};
    for(int i=0;dirs[i];i++){
        char path[200];
        snprintf(path,sizeof path,ROOT "%s",dirs[i]);
        DIR *d=opendir(path);
        if(!d){printf("DIR %s missing\n",dirs[i]);continue;}
        int count=0;
        struct dirent *e;
        while((e=readdir(d))){
            if(e->d_name[0]=='.')continue;
            count++;
            if((i==0 && count<48) || strcasestr(e->d_name,"sceneboard")||strcasestr(e->d_name,"launcher")||strcasestr(e->d_name,"hishell")||strcasestr(e->d_name,"settings")||strcasestr(e->d_name,"oobe"))
                printf("APPFILE %s/%.65s\n",dirs[i],e->d_name);
        }
        closedir(d); printf("DIR %s %d\n",dirs[i],count);
    }
}

static void report_bundles(int sec){
    DIR*d=opendir(ROOT "/data/app/el1/bundle/public");
    if(!d)return;
    int total=0,scene=0,shell=0,wizard=0,settings=0;
    struct dirent*e;
    while((e=readdir(d))){
        if(e->d_name[0]=='.')continue;
        total++; const char *s=e->d_name;
        scene|=!!strcasestr(s,"sceneboard");shell|=!!strcasestr(s,"hishell");
        wizard|=!!strcasestr(s,"startupguide");settings|=!!strcasestr(s,"settingsdata");
    }
    closedir(d);
    printf("BUNDLES %d s total=%d settingsData=%d scene=%d shell=%d guide=%d\n",sec,total,settings,scene,shell,wizard);
}

static void inspect_spawner(void){
    DIR *d=opendir("/proc");if(!d)return;
    struct dirent *e;
    while((e=readdir(d))){
        int pid=atoi(e->d_name);if(pid<=1)continue;
        char path[120],comm[80]={0};snprintf(path,sizeof path,"/proc/%d/comm",pid);
        FILE *f=fopen(path,"r");if(!f)continue;
        if(fgets(comm,sizeof comm,f))comm[strcspn(comm,"\r\n")]=0;fclose(f);
        if(strcmp(comm,"appspawn"))continue;
        snprintf(path,sizeof path,"/proc/%d/maps",pid);f=fopen(path,"r");
        int lines=0,ace=0,ark=0,stub=0,abc=0,lvp=0,vk=0;char b[700];long anon=0;
        while(f&&fgets(b,sizeof b,f)){lines++;
            unsigned long lo,hi;if(sscanf(b,"%lx-%lx",&lo,&hi)==2&&!strchr(b,'/'))anon+=(hi-lo)>>10;
            ace+=!!strstr(b,"libace_compatible");ark+=!!strstr(b,"libark_jsruntime");stub+=!!strstr(b,"stub.an");
            if(strstr(b,".abc")){abc++;if(abc<=12)printf("SPAWNER %d abc %s",pid,strrchr(b,' ')?strrchr(b,' ')+1:b);}
            lvp+=!!strstr(b,"lavapipe")||!!strstr(b,"libvulkan_lvp")||!!strstr(b,"libLLVM");vk+=!!strstr(b,"libvulkan.so");
        }
        if(f)fclose(f);
        snprintf(path,sizeof path,"/proc/%d/task",pid);DIR *t=opendir(path);int threads=0;struct dirent *te;
        while(t&&(te=readdir(t)))if(te->d_name[0]!='.')threads++;
        if(t)closedir(t);
        snprintf(path,sizeof path,"/proc/%d/cmdline",pid);f=fopen(path,"r");char cl[300]={0};size_t n=f?fread(cl,1,sizeof cl-1,f):0;if(f)fclose(f);
        for(size_t i=0;i<n;i++)if(!cl[i])cl[i]=' ';
        printf("SPAWNER pid=%d maps=%d ace=%d ark=%d stub=%d abc=%d mesa=%d vulkan=%d anon_kb=%ld threads=%d cmd=%.200s\n",pid,lines,ace,ark,stub,abc,lvp,vk,anon,threads,cl);
    }
    closedir(d);
}

// Which processes have the software Vulkan driver mapped. Before /usr/lib was made visible in app
// sandboxes only render_service had it.
static void inspect_drivers(void){
    DIR *d=opendir("/proc");if(!d)return;
    struct dirent *e;int shown=0;
    while((e=readdir(d))){
        int pid=atoi(e->d_name);if(pid<=1)continue;
        char path[120],comm[80]={0};snprintf(path,sizeof path,"/proc/%d/comm",pid);
        FILE *f=fopen(path,"r");if(!f)continue;
        if(fgets(comm,sizeof comm,f))comm[strcspn(comm,"\r\n")]=0;fclose(f);
        snprintf(path,sizeof path,"/proc/%d/maps",pid);f=fopen(path,"r");if(!f)continue;
        int lvp=0,loader=0,egl=0;char b[700];
        while(fgets(b,sizeof b,f)){lvp+=!!strstr(b,"libvulkan_lvp");loader+=!!strstr(b,"/libvulkan.so");egl+=!!strstr(b,"libEGL_impl");}
        fclose(f);
        if((loader||egl||lvp) && shown++<24)printf("DRIVER pid=%d %s loader=%d lavapipe=%d egl=%d\n",pid,comm,!!loader,!!lvp,!!egl);
    }
    closedir(d);
}
