#include "installer_trace.h"
// Obtain a bounded, guest-only sample of the renderer's own public log.
static void sample_renderlog(void) {
    pid_t p=fork();
    if(!p){
        alarm(3);
        program_environment();
        log_redirect("/tmp/graphics-log");
        struct rlimit cap={16777216,16777216};
        setrlimit(RLIMIT_FSIZE,&cap);
        execl(RUNTIME,"msh",ROOT,"/system/bin/hilog","hilog","-x",(char*)NULL);
        _exit(127);
    }
    if(p<=0)return;
    int r=wait_child(p);
    FILE *f=fopen("/tmp/graphics-log","r");
    if(!f)return;
    char line[2048];int n=0,total=0,related=0;
    struct { char name[48];int count; } tags[512]={0};
    int used=0;
    while(fgets(line,sizeof line,f)){
        char *end=strstr(line,": ");
        if(end && end-line<135){
            char *tag=end;
            while(tag>line && tag[-1]!='/' && tag[-1]!=' ')--tag;
            size_t length=end-tag;
            if(length && length<48 && strspn(tag,"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_-.")==length){
                int i=0;
                for(;i<used;i++)if(strlen(tags[i].name)==length && !strncmp(tag,tags[i].name,length))break;
                if(i<512){
                    if(i==used){memcpy(tags[i].name,tag,length);used++;}
                    tags[i].count++;
                }
            }
        }
        total++;
        if(strstr(line,"[CFI]")||strstr(line,"export objects of native so")){static int cfi;if(cfi++<60)printf("CFILOG %.400s",line);}
        // appspawn's own account of preloading the ArkUI engine into the VM that apps are forked from.
        if(strstr(line,"LoadExtendLib")||strstr(line,"Load ace module")||strstr(line,"heckpoint")||strstr(line,"prelink")||
           strstr(line,"preload too long")||strstr(line,"PreloadAce")||strstr(line,"preload js enums")||strstr(line,"requireNativeModule")||
           (strstr(line,"/appspawn/")&&(strstr(line," E ")||strstr(line," F ")||strstr(line," W ")))){
            static int spawn;if(spawn++<220)printf("SPAWN %.420s",line);}
        if(strstr(line,"lavapipe")||strstr(line,"Found no drivers")||strstr(line,"ZINK")||strstr(line,"[Vulkan Loader] ERROR")){
            static int loads;if(loads++<40)printf("VKLOAD %.300s",line);}
        // ArkUI's own messages, from any process: the short crash excerpt holds none of them.
        if((strstr(line,"/Ace")||strstr(line,"ArkUI")||strstr(line,"C039"))&&(strstr(line," E ")||strstr(line," F ")||strstr(line," W ")||strcasestr(line,"preload"))){
            static int ace;if(ace++<160)printf("ACE %.420s",line);}
        if(strcasestr(line,"sceneboard") && (strstr(line," E ")||strstr(line," F ")) &&
           !strcasestr(line,"token") && !strstr(line,"OpenUuidFile")){
            static int issues;
            if(issues++<25)printf("SCENE %.230s",line);
        }
        if((strcasestr(line,"curves")||strcasestr(line,"libace_compat")||strcasestr(line,"libace_napi")||
            (strcasestr(line,"NAPI")&&strcasestr(line,"appspawn")&&strstr(line," E "))) && !strcasestr(line,"token")&&!strcasestr(line,"password")){
            static int details;
            if(details++<25)printf("ARKUI %.210s",line);
        }
        inspect_package_error(line);
        if(strstr(line,"OpenUuidFile")||strstr(line,"HiLogBase:")||strstr(line,"HiLog:"))continue;
        if((strcasestr(line,"sceneboard")||strcasestr(line,"hishell")||strcasestr(line,"oobe")||
            strcasestr(line,"launcher")||strcasestr(line,"startup")||strcasestr(line,"bundlemgr")||
            strcasestr(line,"appspawn")||strcasestr(line,"accountmgr")||strcasestr(line,"windowmanager")) &&
           !strstr(line,".key") && !strcasestr(line,"token") && related++<3) printf("SHELL %.175s\n",line);
        if(!strcasestr(line,"vulkan")&&!strcasestr(line,"vkCreate")&&!strcasestr(line,"ddgr")&&!strcasestr(line,"vkGet")&&!strcasestr(line,"egl_init")&&!strcasestr(line,"vkdevice")&&!strcasestr(line,"vkcontext")) continue;
        if(n++<4){line[strcspn(line,"\r\n")]=0;printf("Graphics: %.235s\n",line);}
    }
    for(int i=0;i<used;i++)if(tags[i].count>total/10)printf("LOG VOLUME %s count=%d\n",tags[i].name,tags[i].count);
    fclose(f);printf("hilog: status=%d total=%d graphics=%d\n",r,total,n);
}
