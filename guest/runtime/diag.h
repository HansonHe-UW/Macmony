static time_t start_clock;
static void diagnose_guest(void){
    FILE *f=fopen("/data/pc/run/kmsg","r");
    if(f){
        char *k=malloc(8<<20);int n=0,count=0;
        while((n=fgetc(f))!=EOF && count<(8<<20)-1)k[count++]=(char)n;
        k[count]=0;fclose(f);
        char *line=strtok(k,"<\r\n");int seen=0,appcount=0;
        while(line){
            if ((strstr(line,"ServiceLaunch name: bootevent.")||strstr(line,"ServiceStart started info foundation")||
                strstr(line,"SceneBoard")||strstr(line,"com.ohos.")||strstr(line,"HiShell")||strstr(line,"LaunchAbility")||
                strstr(line,"foundation(pid")||strstr(line,"installs(pid")||strstr(line,"accountmgr(pid")) && appcount++<35)
                printf("SVC %.170s\n",line);
            if(strstr(line,"key: bootevent.")||strstr(line,"All boot events are fired"))printf("EVENT %.175s\n",line);
            if((strstr(line,"Child process ")&&(strstr(line,"render_service")||strstr(line,"composer_host")||strstr(line,"allocator_host")||strstr(line,"samgr")||strstr(line,"appspawn")))||
               strstr(line,"critical")||strstr(line,"reboot reason")||strstr(line,"bootevent.boot.completed")){
                if(seen++<25)printf("BOOTLOG %.180s\n",line);
            }
            if(strstr(line,"SceneBoard exits") || strstr(line,"ServiceReap error critical") || strstr(line,"reboot reason")||
               strstr(line,"[BOOT_FAIL]") || strstr(line,"boot failed") || strstr(line,"restart system") ||
               strstr(line,"reboot system") || strstr(line,"panic reboot"))
                printf("EXIT cause %.200s\n",line);
            if(strstr(line,"StopAllServices"))break;
            line=strtok(NULL,"<\r\n");
        }
        free(k);
    }
    const char *crashes=ROOT "/data/log/faultlog/faultlogger";
    DIR *d=opendir(crashes);int shown=0;
    if(d){
        struct dirent *e;
        while((e=readdir(d))){
            if(!strstr(e->d_name,"render_service")&&!strstr(e->d_name,"composer_host")&&!strstr(e->d_name,"allocator_host")&&!strcasestr(e->d_name,"sceneboard")&&!strcasestr(e->d_name,"hishell")&&!strcasestr(e->d_name,"startupguide"))continue;
            struct stat st;
            if(fstatat(dirfd(d),e->d_name,&st,AT_SYMLINK_NOFOLLOW) || st.st_mtime+1<start_clock)continue;
            if(++shown>5)break;
            char path[500];snprintf(path,sizeof path,"%s/%s",crashes,e->d_name);
            FILE *log=fopen(path,"r");
            if(!log)continue;
            char b[1200];int frames=0,extra=0;printf("fault: %.65s\n",e->d_name);
            // Whole report of the first SceneBoard native crash: the short excerpt below hid the
            // loader's own CFI message, the crashing thread's name and the memory map.
            static int whole;
            if(!whole && strcasestr(e->d_name,"cppcrash") && strcasestr(e->d_name,"sceneboard")){
                whole=1;int lines=0;
                while(fgets(b,sizeof b,log) && lines<6000){
                    if(strcasestr(b,"token")||strcasestr(b,"serial")||strcasestr(b,"password")||strcasestr(b,"oemSn"))continue;
                    b[strcspn(b,"\r\n")]=0;printf("FULL %.600s\n",b);lines++;
                }
                printf("FULL END lines=%d\n",lines);rewind(log);
            }
            while(fgets(b,sizeof b,log)){
                if(strstr(b,"[CFI]")){static int cfi;if(cfi++<40)printf("CFI %.400s",b);}
                if(extra<12 && !strcasestr(b,"token") && !strcasestr(b,"serial") && !strcasestr(b,"password") &&
                    (strcasestr(b,"error message")||strcasestr(b,"error name")||strcasestr(b,"fatal message")||
                     strcasestr(b,"signal:")||strcasestr(b,"TypeError:")||strcasestr(b,".ets:")||strcasestr(b,".js:")||
                     strcasestr(b," at ")||strcasestr(b,"dlopen")||strcasestr(b,"not defined"))){
                    printf("FAULT DETAIL %.225s\n",b);extra++;}
                if(frames>=10)continue;
                if(!strncmp(b,"Reason:",7)||!strncmp(b,"#0",2)||!strncmp(b,"LastFatalMessage:",17)||!strncmp(b,"Message:",8)){
                    printf("%.170s\n",b);frames++;
                }
            }
            fclose(log);
        }
        closedir(d);
    }
    tail_log(ROOT "/data/log/hr-vk",26,0);
    tail_log(ROOT "/data/log/hr-rows",60,0);
}
