// Only Linux devices attached to this VM. No global input hooks on macOS.
#include <linux/input.h>
#include <sys/ioctl.h>
#include <poll.h>
#include <time.h>
#include "input_map.h"
static int emit_event(int output,int type,int code,int value){
    struct input_event e={0};struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    e.input_event_sec=ts.tv_sec;e.input_event_usec=ts.tv_nsec/1000;
    e.type=type;e.code=code;e.value=value;
    for(;;){
        if(write(output,&e,sizeof e)==sizeof e)return 1;
        if(errno==EINTR)continue;
        if(errno==EAGAIN){
            struct pollfd p={output,POLLOUT,0};
            if(poll(&p,1,40)>0 && (p.revents&POLLOUT))continue;
        }
        return 0;
    }
}
struct hr_input {
    struct input_absinfo ax,ay;
    int x,y,known,cx,cy,dirty,dropped;
    int start_x,start_y;
    unsigned char held[BTN_TASK+1];
    struct input_event pending[64];
    size_t count;
};
static void reset_input(struct hr_input *s) {
    int keys=0,mouse=0;
    for(int k=1;k<=BTN_TASK;k++)if(s->held[k]){
        int pointer=k>=BTN_LEFT;
        if(emit_event(pipes[pointer?3:2],EV_KEY,k,0))s->held[k]=0;
        if(pointer)mouse++;else keys++;
    }
    if(keys)emit_event(pipes[2],EV_SYN,SYN_REPORT,0);
    if(mouse)emit_event(pipes[3],EV_SYN,SYN_REPORT,0);
    s->count=0;s->dirty=0;s->known=0;
}
static int in_bounds(int k){return (k>0&&k<256)||(k>=BTN_LEFT&&k<=BTN_TASK);}
static int move_pointer(int x,int y){
    // One complete evdev report per FIFO write, so input readers never see
    // just one axis when a fast move and a click arrive back to back.
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC,&now);
    struct input_event ev[3]={0};
    for(int i=0;i<3;i++){
        ev[i].input_event_sec=now.tv_sec;
        ev[i].input_event_usec=now.tv_nsec/1000;
    }
    ev[0].type=EV_REL;ev[0].code=REL_X;ev[0].value=x;
    ev[1].type=EV_REL;ev[1].code=REL_Y;ev[1].value=y;
    ev[2].type=EV_SYN;ev[2].code=SYN_REPORT;
    ssize_t n;
    do {n=write(pipes[3],ev,sizeof ev);}while(n<0&&errno==EINTR);
    return n==(ssize_t)sizeof ev;
}
static void flush_input(struct hr_input *s){
    // Deliver coordinates in a separate report BEFORE the matching button.
    // USB devices may report the button first or split a report between reads.
    if(s->dirty){
        // Re-anchor after focus loss or a discontinuous host warp, never
        // during a held-button drag. Normal motion still sends direct deltas.
        int held=0;
        for(int k=BTN_LEFT;k<=BTN_TASK;k++)held |= s->held[k];
        int discontinuity=abs(s->x-s->cx)>96 || abs(s->y-s->cy)>96;
        if(!s->known || (!held && discontinuity)){
            if(!move_pointer(-30000,-30000))goto lost;
            s->cx=s->cy=0;s->known=1;
        }
        int dx=screen_delta(s->cx,s->x,screen_w),dy=screen_delta(s->cy,s->y,screen_h);
        if((dx||dy) && !move_pointer(dx,dy))goto lost;
        s->cx=s->x;s->cy=s->y;s->dirty=0;
    }
    int keys=0,mouse=0;
    for(size_t i=0;i<s->count;i++){
        const struct input_event *e=&s->pending[i];
        int iskey=e->type==EV_KEY;
        int pointer=!iskey||e->code>=BTN_LEFT;
        if(iskey && !!e->value==s->held[e->code])continue;
        if(!emit_event(pipes[pointer?3:2],e->type,e->code,e->value))goto lost;
        if(iskey)s->held[e->code]=!!e->value;
        if(iskey && e->code==BTN_LEFT){
            if(e->value){s->start_x=s->cx;s->start_y=s->cy;}
            else if(abs(s->cx-s->start_x)>4 || abs(s->cy-s->start_y)>4)
                printf("VIRTIO drag delta=%d,%d\n",s->cx-s->start_x,s->cy-s->start_y);
        }
        if(pointer)mouse=1;else keys=1;
    }
    if(keys)emit_event(pipes[2],EV_SYN,SYN_REPORT,0);
    if(mouse)emit_event(pipes[3],EV_SYN,SYN_REPORT,0);
    s->count=0;
    return;
lost:
    reset_input(s);
}
// macOS scrolls the page with the fingers ("natural scrolling"); HarmonyOS reads a mouse wheel the other
// way round. With `mac_scroll` both wheel axes are turned around on their way in, so two fingers do in
// HarmonyOS what they do on the Mac. Set at the start by the kernel's command line (hr.scroll=mac), and
// while the desktop runs by the host's control bytes 'W' and 'w'.
static int mac_scroll;
static int scroll_from_cmdline(void){
    char line[2048]={0};
    int fd=open("/proc/cmdline",O_RDONLY|O_CLOEXEC);
    if(fd<0)return 0;
    ssize_t n=read(fd,line,sizeof line-1);close(fd);
    return n>0 && strstr(line," hr.scroll=mac")!=NULL;
}
static void handle_input(struct hr_input *s,int fd,struct input_event e){
    if(mac_scroll && e.type==EV_REL && (e.code==REL_WHEEL||e.code==REL_HWHEEL||e.code==REL_WHEEL_HI_RES||e.code==REL_HWHEEL_HI_RES))
        e.value=-e.value;
    if(e.type==EV_SYN && e.code==SYN_DROPPED){reset_input(s);s->dropped=1;return;}
    if(e.type==EV_SYN && e.code==SYN_REPORT){
        if(s->dropped){
            // One axis may have changed inside the dropped report. Without a
            // snapshot the next single-axis move reuses stale coordinates.
            if(s->ax.maximum>s->ax.minimum && s->ay.maximum>s->ay.minimum &&
               !ioctl(fd,EVIOCGABS(ABS_X),&s->ax) && !ioctl(fd,EVIOCGABS(ABS_Y),&s->ay)){
                s->x=screen_position(s->ax.value,s->ax.minimum,s->ax.maximum,screen_w);
                s->y=screen_position(s->ay.value,s->ay.minimum,s->ay.maximum,screen_h);
                s->dirty=1;
                puts("VIRTIO pointer resynced after dropped report");
            }
        }
        flush_input(s);
        s->dropped=0;return;
    }
    if(s->dropped)return;
    if(e.type==EV_ABS && e.code==ABS_X){
        s->x=screen_position(e.value,s->ax.minimum,s->ax.maximum,screen_w);s->dirty=1;
    }else if(e.type==EV_ABS && e.code==ABS_Y){
        s->y=screen_position(e.value,s->ay.minimum,s->ay.maximum,screen_h);s->dirty=1;
    }else if(e.type==EV_REL || (e.type==EV_KEY && in_bounds(e.code) && (e.value==0||e.value==1))){
        if(s->count==sizeof s->pending/sizeof s->pending[0]){reset_input(s);s->dropped=1;return;}
        s->pending[s->count++]=e;
        if(e.type==EV_KEY && e.code>=BTN_LEFT && s->ax.maximum>s->ax.minimum)s->dirty=1;
    }
}
static void input_loop(int control){
    struct pollfd input[17]={0};
    struct hr_input state[16]={0};
    int found=0;
    for(int k=0;k<16;k++){
        char path[100];snprintf(path,sizeof path,"/dev/input/event%d",k);
        int f=open(path,O_RDONLY|O_NONBLOCK|O_CLOEXEC);input[k]=(struct pollfd){f,POLLIN,0};
        if(f<0)continue;
        int clock=CLOCK_MONOTONIC;ioctl(f,EVIOCSCLOCKID,&clock);
        struct hr_input *s=&state[k];
        ioctl(f,EVIOCGABS(ABS_X),&s->ax);ioctl(f,EVIOCGABS(ABS_Y),&s->ay);
        s->x=screen_position(s->ax.value,s->ax.minimum,s->ax.maximum,screen_w);
        s->y=screen_position(s->ay.value,s->ay.minimum,s->ay.maximum,screen_h);
        found++;
    }
    input[16]=(struct pollfd){control,POLLIN,0};
    mac_scroll=scroll_from_cmdline();
    printf("VIRTIO input devices=%d scroll=%s\n",found,mac_scroll?"mac":"wheel");
    for(;;){
        if(poll(input,17,-1)<0){if(errno==EINTR)continue;return;}
        for(int k=0;k<16;k++){
            if(input[k].revents&(POLLHUP|POLLERR|POLLNVAL)){
                reset_input(&state[k]);close(input[k].fd);input[k].fd=-1;continue;
            }
            if(!(input[k].revents&POLLIN))continue;
            struct input_event batch[32];
            ssize_t n=read(input[k].fd,batch,sizeof batch);
            for(int i=0;i<n/(ssize_t)sizeof(batch[0]);i++)handle_input(&state[k],input[k].fd,batch[i]);
        }
        if(input[16].revents){
            char said[64];
            ssize_t got=read(control,said,sizeof said);
            if(got<=0)return;
            int reset=0;
            for(ssize_t i=0;i<got;i++){
                if(said[i]=='W'||said[i]=='w'){mac_scroll=said[i]=='W';printf("VIRTIO scroll=%s\n",mac_scroll?"mac":"wheel");}
                else reset=1;
            }
            if(reset){
                for(int k=0;k<16;k++)reset_input(&state[k]);
                puts("VIRTIO input focus reset");
            }
        }
    }
}
