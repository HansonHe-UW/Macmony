// The desktop's size in pixels. 1280 x 720 unless the host names another one on the kernel's command
// line (hr.size=WIDTHxHEIGHT, macos/Machine.swift), which also gives the virtual display that size.
// Read by the session (input, panel configuration) and by the display service, each for itself.
#pragma once
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static inline int hr_rate(const char *line){
    const char *at=strstr(line," hr.hz=");
    if(at){
        int hz=0;char extra=0;
        if(sscanf(at+7,"%d%c",&hz,&extra)>=1 && (!extra||extra==' '||extra=='\n') &&
           (hz==30||hz==60||hz==90||hz==120))return hz;
    }
    return 30;
}
static inline int hr_hz(void){
    char line[2048]={0};
    int fd=open("/proc/cmdline",O_RDONLY|O_CLOEXEC);
    if(fd<0)return 30;
    ssize_t n=read(fd,line,sizeof line-1);
    close(fd);
    return n>0?hr_rate(line):30;
}
static inline void hr_size(int *w,int *h){
    *w=1280;*h=720;
    char line[2048]={0};
    int fd=open("/proc/cmdline",O_RDONLY|O_CLOEXEC);
    if(fd<0)return;
    ssize_t n=read(fd,line,sizeof line-1);close(fd);
    if(n<=0)return;
    const char *p=strstr(line," hr.size=");
    int a=0,b=0;
    // Even numbers within what the software renderer can be asked to draw.
    if(p && sscanf(p+9,"%dx%d",&a,&b)==2 && a>=800 && a<=3840 && b>=600 && b<=2400 && !(a&1) && !(b&1)){*w=a;*h=b;}
}
// Dots per inch as HarmonyOS is told: 160 unless the host names another. For a Retina display the host asks for
// twice the pixels each way and 304 dpi, and HarmonyOS draws everything nearly as large as before in finer detail.
// hr.prof=1: per-frame PACE lines from the display service and PROF lines from init (prof.h).
static inline int hr_prof(void){
    char line[2048]={0};
    int fd=open("/proc/cmdline",O_RDONLY|O_CLOEXEC);
    if(fd<0)return 0;
    ssize_t n=read(fd,line,sizeof line-1);close(fd);
    return n>0 && strstr(line," hr.prof=1")!=NULL;
}
static inline int hr_dpi(void){
    char line[2048]={0};
    int fd=open("/proc/cmdline",O_RDONLY|O_CLOEXEC);
    if(fd<0)return 160;
    ssize_t n=read(fd,line,sizeof line-1);close(fd);
    if(n<=0)return 160;
    // hr.dpi=N names the value outright (the real MateBook Pro ships with 304); hr.scale=2 is the older spelling of 320.
    const char *at=strstr(line," hr.dpi=");
    int v=at?atoi(at+8):0;
    if(v>=120 && v<=640)return v;
    return strstr(line," hr.scale=2") ? 320:160;
}
