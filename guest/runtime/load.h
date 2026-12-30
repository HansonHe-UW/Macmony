// Per-guest scheduler and memory counters only. Do not record arguments or keystrokes.
static void sample_load(void) {
    FILE *file=fopen("/proc/meminfo","r");
    char line[512],path[128];
    long avail=0;
    if(file){
        while(fgets(line,sizeof line,file))if(sscanf(line,"MemAvailable: %ld",&avail)==1)break;
        fclose(file);
    }
    file=fopen("/proc/loadavg","r");
    if(file){
        if(fgets(line,sizeof line,file))printf("LOAD freeMiB=%ld load=%s",avail/1024,line);
        fclose(file);
    }
    DIR *procs=opendir("/proc");if(!procs)return;
    struct dirent *entry;
    while((entry=readdir(procs))){
        int pid=atoi(entry->d_name); if(pid<=1)continue;
        snprintf(path,sizeof path,"/proc/%d/stat",pid);
        file=fopen(path,"r"); if(!file)continue;
        char *s=fgets(line,sizeof line,file);fclose(file);if(!s)continue;
        if(!strstr(s,"sceneboard")&&!strstr(s,"startupguide")&&!strstr(s,"render_service")&&!strstr(s,"desktop-display")&&!strstr(s,"codec_host"))continue;
        long user=0,kernel=0,rss=0;
        char *end=strrchr(s,')');if(!end)continue; *end=0;
        char *p=end+2;
        for(int k=3;k<=24&&p;k++){
            if(k==14)user=atol(p);
            if(k==15)kernel=atol(p);
            if(k==24)rss=atol(p);
            p=strchr(p,' ');if(p)p++;
        }
        snprintf(path,sizeof path,"/proc/%d/wchan",pid);
        char why[80]="unknown";
        file=fopen(path,"r");if(file){if(!fgets(why,sizeof why,file))why[0]=0;fclose(file);}
        printf("SAMPLE %s) cpu=%ld rssMiB=%ld wait=%s\n",s,user+kernel,rss/256,why);
    }
    closedir(procs);
}
