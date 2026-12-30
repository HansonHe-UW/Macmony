// Each VM can stage one locally selected HAP. The host sends only the size
// and the bytes; it cannot choose a guest path or supply a shell command.
static char hap_dir[128],hap_file[160];
static pid_t hap_worker=-1;
static void clear_package(void){
    if(hap_file[0])unlink(hap_file);
    if(hap_dir[0])rmdir(hap_dir);
    hap_file[0]=0;hap_dir[0]=0;
}
// Read and throw away what the host is already sending, so that the bytes after it are commands again.
static void drain_package(int fd,unsigned long long len){
    char buffer[65536];
    while(len){
        struct pollfd wait={fd,POLLIN,0};
        if(poll(&wait,1,10000)<=0)break;
        ssize_t got=read(fd,buffer,len<sizeof buffer?(size_t)len:sizeof buffer);
        if(got<0 && errno==EINTR)continue;
        if(got<=0)break;
        len-=(unsigned long long)got;
    }
}
// `live`: sent while the desktop runs, on the session's own connection. Nothing is answered on it then
// (the host still waits there for the session's result); the serial log says how it went.
static int stage_package(int fd,const char *arg,int live){
    if(!*arg||strspn(arg,"0123456789")!=strlen(arg))return -1;
    unsigned long long len=strtoull(arg,NULL,10);
    if(len<4 || len>512ULL*1024*1024)return -1;
    if(hap_file[0]){
        if(!live)return -1;
        drain_package(fd,len);
        puts("HAP refused: another package is still being installed");
        return -1;
    }
    mkpath("data/local/tmp");
    snprintf(hap_dir,sizeof hap_dir,ROOT "/data/local/tmp/hr-XXXXXX");
    if(!mkdtemp(hap_dir)){hap_dir[0]=0;if(live)drain_package(fd,len);return -1;}
    if(chmod(hap_dir,0755)){clear_package();if(live)drain_package(fd,len);return -1;}
    snprintf(hap_file,sizeof hap_file,"%s/application.hap",hap_dir);
    int file=open(hap_file,O_CREAT|O_EXCL|O_WRONLY|O_NOFOLLOW|O_CLOEXEC,0644);
    if(file<0){clear_package();if(live)drain_package(fd,len);return -1;}
    if(!live)dprintf(fd,"READY\n");
    char buffer[65536];
    unsigned long long remaining=len;
    while(remaining){
        struct pollfd wait={fd,POLLIN,0};
        if(poll(&wait,1,10000)<=0)break;
        ssize_t got=read(fd,buffer,remaining<sizeof buffer?(size_t)remaining:sizeof buffer);
        if(got<0 && errno==EINTR)continue;
        if(got<=0)break;
        ssize_t sent=0;
        while(sent<got){
            ssize_t n=write(file,buffer+sent,(size_t)(got-sent));
            if(n<0 && errno==EINTR)continue;
            if(n<=0)break;
            sent+=n;
        }
        if(sent!=got)break;
        remaining-=(size_t)got;
    }
    int ok=!remaining && !fsync(file);
    if(close(file)||!ok){clear_package();if(live)puts("HAP refused: the package did not arrive whole");return -1;}
    printf("HAP staged bytes=%llu\n",len);
    if(!live)dprintf(fd,"STAGED\n");
    return 0;
}
// Same local developer-shell launch context as Store.prefix in Droidmony.
// Resolve only the registered hdcd service on the booted guest. Never accept
// identities, command lines or paths from an imported application or host.
static int package_context(char *out,size_t capacity){
    const char *path=ROOT "/data/service/el0/access_token/nativetoken.json";
    int f=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    struct stat st;
    if(f<0)return -1;
    if(fstat(f,&st)||!S_ISREG(st.st_mode)||st.st_size<2||st.st_size>(8<<20)){
        close(f);return -1;
    }
    size_t total=(size_t)st.st_size;
    char *data=calloc(1,total+1);
    if(!data){close(f);return -1;}
    size_t count=0;
    while(count<total){
        ssize_t n=read(f,data+count,total-count);
        if(n<0 && errno==EINTR)continue;
        if(n<=0)break;
        count+=(size_t)n;
    }
    close(f);
    int result=-1;
    if(count==total){
        char *save=NULL;
        for(char *entry=strtok_r(data,"}",&save);entry;entry=strtok_r(NULL,"}",&save)){
            char *name=strstr(entry,"\"processName\""),*number=strstr(entry,"\"tokenId\"");
            if(!name||!number)continue;
            char process[64]={0},end=0;
            unsigned long long id=0;
            if(sscanf(name,"\"processName\" : \"%63[^\"]%c",process,&end)!=2 ||
               end!='"'||strcmp(process,"hdcd"))continue;
            if(sscanf(number,"\"tokenId\" : %llu",&id)==1 && id && id<=UINT32_MAX){
                int n=snprintf(out,capacity,"T%llu:%s",id,ROOT);
                if(n>0&&(size_t)n<capacity)result=0;
            }
            break;
        }
    }
    free(data);
    return result;
}
// What bm said: 1 if it installed the package. `code` gets the number of its refusal.
static int bm_result(char code[20]){
    int ok=0;if(code)strcpy(code,"unknown");
    FILE *log=fopen("/tmp/bm-output","r");if(!log)return 0;
    char line[1024];
    while(fgets(line,sizeof line,log)){
        if(strstr(line,"install bundle successfully")||strstr(line,"install successfully"))ok=1;
        char *at=strcasestr(line,"code");
        if(at&&code){at+=4;at+=strspn(at," :=");size_t n=strspn(at,"0123456789");if(n>0&&n<20){memcpy(code,at,n);code[n]=0;}}
    }
    fclose(log);return ok;
}
static int run_bm(const char *context){
    pid_t p=fork();
    if(!p){
        program_environment();
        log_redirect("/tmp/bm-output");
        setenv("HOME","/data/local/tmp",1);
        setenv("TERM","xterm-256color",1);
        execl(RUNTIME,"msh",context,"/system/bin/bm","bm","install","-p",hap_file+strlen(ROOT),(char*)NULL);
        _exit(127);
    }
    return wait_child(p);
}
// The package goes to HarmonyOS' bundle manager as it came. Only if that refuses it, it is signed
// with this instance's own key (sign.h) and offered once more: a package that HarmonyOS trusts keeps
// its publisher's signature.
static void install_package(void){
    if(!hap_file[0]||hap_worker>0)return;
    puts("HAP installing");
    hap_worker=fork();
    if(hap_worker<0){puts("HAP rejected worker");clear_package();return;}
    if(hap_worker==0){
        alarm(480);
        char context[96],code[20];
        if(package_context(context,sizeof context)){
            FILE *note=fopen("/tmp/bm-output","w");
            if(note){fputs("developer service unavailable\n",note);fclose(note);}
            _exit(126);
        }
        int rc=run_bm(context);
        if(!bm_result(code)){
            printf("HAP as published: refused code=%s\n",code);
            if(!sideload_sign(hap_file)){
                puts("HAP signed by this instance, installing again");
                rc=run_bm(context);
            }
        }
        _exit(rc?1:0);
    }
}
static void package_finished(int status){
    int ok=0;char error[20]="unknown";
    const char *reason="unconfirmed";
    FILE *log=fopen("/tmp/bm-output","r");
    if(log){
        char line[1024];
        while(fgets(line,sizeof line,log)){
            if(strstr(line,"install bundle successfully")||strstr(line,"install successfully"))ok=1;
            if(strstr(line,"developer service unavailable"))reason="service";
            else if(strcasestr(line,"permission"))reason="permission";
            else if(strcasestr(line,"signature")||strcasestr(line,"certificate"))reason="signature";
            else if(strcasestr(line,"parse")||strcasestr(line,"invalid")||strcasestr(line,"format"))reason="format";
            else if(strcasestr(line,"exist"))reason="exists";
            else if(strcasestr(line,"failed to install"))reason="install";
            char *code=strcasestr(line,"code");
            if(code){
                code+=4;code+=strspn(code," :=");
                size_t n=strspn(code,"0123456789");
                if(n>0&&n<sizeof error){memcpy(error,code,n);error[n]=0;}
            }
        }
        fclose(log);
    }
    if(ok && WIFEXITED(status) && WEXITSTATUS(status)==0)puts("HAP installed");
    else printf("HAP rejected status=%d code=%s reason=%s\n",status,error,reason);
    unlink("/tmp/bm-output");clear_package();hap_worker=-1;
}
