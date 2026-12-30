// Keep just system package installation errors in tmpfs. No app payload,
// credentials, raw user logs or syscall stream leaves the guest.
static pid_t bundle_monitor(void){
    int fds[2];
    if(pipe2(fds,O_CLOEXEC))return -1;
    pid_t p=fork();
    if(p!=0){close(fds[0]);close(fds[1]);return p;}
    int source=fork();
    if(!source){
        alarm(69);
        program_environment();
        dup2(fds[1],1);
        int nullfd=open("/dev/null",O_WRONLY);if(nullfd>=0)dup2(nullfd,2);
        close(fds[0]);close(fds[1]);
        execl(RUNTIME,"msh",ROOT,"/system/bin/hilog","hilog","-t","core","-T","BMSInstaller,BMS,BMSInstalld,BundleMgrService",(char*)NULL);
        _exit(127);
    }
    close(fds[1]);
    FILE *readlog=fdopen(fds[0],"r"),*out=fopen("/tmp/bundlelog","w");
    if(!readlog||!out)_exit(1);
    char line[2400];int count=0;
    while(fgets(line,sizeof line,readlog)){
        if(count>=80000||strcasestr(line,"token")||strcasestr(line,"account_info")||strcasestr(line,"password")||strstr(line,"key:"))continue;
        if(!(strstr(line,"/BMSInstaller:")||strstr(line,"/BMSService:")||strstr(line,"/BMS:")||strstr(line," E ")||strstr(line," F ")||strcasestr(line,"hwstartupguide")||strcasestr(line,"sceneboard")))continue;
        if(!(strcasestr(line,"BMS")||strcasestr(line,"/installs/")||strcasestr(line,"hwstartupguide")||strcasestr(line,"sceneboard")||strcasestr(line,"hishell")))continue;
        if(strstr(line,"BMSHelper")||strstr(line,"BMSQuery")||strstr(line,"OpenUuidFile")||strstr(line,"BMSCommon: bundle not exist")||
           strstr(line,"BMSInstaller: del ")||strstr(line,"QueryData failed")||strstr(line,"preInstall bundleInfo failed"))continue;
        fprintf(out,"%.460s",line);if((++count%32)==0)fflush(out);
    }
    fclose(out);fclose(readlog);wait_child(source);_exit(0);
}
static void bundle_report(void){
    FILE *f=fopen("/tmp/bundlelog","r");
    if(!f)return;
    char b[520],last[90][208]={0};int shown=0,id=0,cap=0;
    int samples=0;
    while(fgets(b,sizeof b,f)){
        b[strcspn(b,"\r\n")]=0;
        if(samples++<2)printf("BMS log %.130s\n",b);
        char *ptr=strstr(b,"/BMS");if(!ptr)ptr=b;
        char *m=strstr(ptr,"]");if(m)m++;else m=ptr;
        if(strstr(ptr,"/BMS")&&(strstr(ptr,"install failed")||strstr(ptr,"Install failed")||strstr(ptr,"install bundle failed")||
           strstr(ptr,"InstallBundle failed")||strstr(ptr,"ret = ")||strstr(ptr,"ret: ")||strstr(ptr,"errCode")||strstr(ptr,"error code"))){
             static int retlines; if(retlines++<24)printf("INSTALLERR %.178s\n",ptr);
        }
        static char context[25][210]; static int pos,done;
        if(strstr(ptr,"/BMS") && !strstr(ptr,"BMSQuery") && !strstr(ptr,"BMSCommon")){
            snprintf(context[pos++%25],210,"%.209s",ptr);
            if(!done && strstr(ptr,"DeleteBundleInfo") && (strcasestr(ptr,"settingsdata")||strcasestr(ptr,"hishell")||strcasestr(ptr,"sceneboard"))){
                done=1;
                for(int j=pos>25?pos-25:0;j<pos;j++)printf("CONTEXT %s\n",context[j%25]);
            }
        }
        int focus=strcasestr(m,"sceneboard")||strcasestr(m,"hwstartupguide")||strcasestr(m,"hishell")||strcasestr(m,"settingsdata");
        if(focus&&strstr(b," E ")&&cap++<15)printf("TARGET %.220s\n",ptr);
        if(!strstr(b,"/BMS")||!strstr(b," E ")||strstr(b,"BMSCommon: del ")||strstr(b,"delete")||strstr(b,"DeleteDirFast"))continue;
        int duplicate=0;
        for(int i=0;i<id;i++)if(!strncmp(last[i],m,21)){duplicate=1;break;}
        if(duplicate||id>=90)continue;
        snprintf(last[id++],208,"%.207s",m);
        if(shown++<52)printf("SETUP %.196s\n",ptr);
    }
    fclose(f);
    printf("SETUP categories=%d targetErrors=%d\n",id,cap);
}
