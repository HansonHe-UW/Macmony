// Keep the firmware's logical desktop consistent with the emulated display.
// Only applied to the per-session disk, never the original install.
#include <math.h>
static int reduced_material(void){
    char line[2048]={0};
    int fd=open("/proc/cmdline",O_RDONLY|O_CLOEXEC);
    if(fd<0)return 0;
    ssize_t n=read(fd,line,sizeof line-1);
    close(fd);
    if(n<=0)return 0;
    char *save=NULL;
    for(char *s=strtok_r(line," \r\n",&save);s;s=strtok_r(NULL," \r\n",&save))
        if(!strcmp(s,"hr.material=2"))return 1;
    return 0;
}
static int field(const char *path,const char *key,const char* stop,const char *value){
    char buf[65536];
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);if(fd<0)return -1;
    ssize_t n=read(fd,buf,sizeof(buf)-1);close(fd);
    if(n<=0 || n>=((ssize_t)sizeof(buf))-1)return -1;
    buf[n]=0;
    char *mark=strstr(buf,key);
    if(!mark)return -1;
    char *at=mark+strlen(key),*end=strpbrk(at,stop);
    if(!end || end-at>1000)return -1;
    char tmp[400];
    snprintf(tmp,sizeof tmp,"%s.hr-tmp",path);
    FILE *out=fopen(tmp,"wx");if(!out)return -1;
    int result=fprintf(out,"%.*s%s%s",(int)(at-buf),buf,value,end);
    if(fclose(out)||result<0||rename(tmp,path)){unlink(tmp);return -1;}
    return 0;
}
static void panel_config(void){
    const char *config=ROOT "/sys_prod/etc/window/resources/display_manager_config.xml";
    int density=hr_dpi();
    char dots[16];snprintf(dots,sizeof dots,"%d",density);
    int dpi=field(config,"<dpi>","<",dots);
    // Experiments: hr.offppi=N sets the pixel density below which the firmware renders off screen (190 as shipped),
    // hr.offscreen=0 turns that support off.
    {
        char line[2048]={0},value[16]={0};
        int fd=open("/proc/cmdline",O_RDONLY|O_CLOEXEC);
        if(fd>=0){
            ssize_t n=read(fd,line,sizeof line-1);close(fd);
            const char *at=n>0?strstr(line," hr.offppi="):NULL;
            int v=at?atoi(at+11):0;
            if(v>=80 && v<=4000){
                snprintf(value,sizeof value,"%d",v);
                printf("PANEL offscreen threshold=%s rc=%d\n",value,field(config,"<offScreenPPIThreshold>","<",value));
            }
            if(n>0 && strstr(line," hr.offscreen=0"))
                printf("PANEL offscreen support=false rc=%d\n",field(config,"<isSupportOffScreenRendering enable=\"","\"","false"));
        }
    }
    char ref[32]; // Device's millimetre sizes are rounded down by the composer.
    snprintf(ref,sizeof ref,"%.4f",hypot(screen_w,screen_h)*25.4/hypot(screen_w*254/(density*10),screen_h*254/(density*10)));
    // macOS already accelerates motion before the tablet reports absolute coordinates.
    const char *curves=ROOT "/system/etc/multimodalinput/pointer_motion_acceleration_config.json";
    if(copy_binary("/opt/hr/pointer.json",curves))perror("mouse curves");
    int mouse=field(ROOT "/system/etc/multimodalinput/pointer_motion_acceleration_config.json",
        "\"standard_ppi\": ",",} \r\n",ref);
    write_text(ROOT "/sys_prod/etc/param/msh.para",
        "const.graphics.rgba_1010108_supported=false\npersist.sys.graphic.hdrimage.enabled=0\npersist.sys.graphic.hdrvideo.enabled=0\n%s",
        reduced_material() ? "rosen.partialrender.enabled=0\nrosen.uni.partialrender.enabled=0\n" : "");
    printf("PANEL config dpi=%d mouse=%d ppi=%s density=%d\n",dpi,mouse,ref,density);
}
