// hr.work=1, on a disposable copy of the post-setup seed at 1512 x 950 only: the same use of the desktop on
// every run, so that two runs can be compared. Unlocks the passwordless test user, opens Settings, then twice
// over drags its window in a circle, scrolls the page and opens four pages. WORK lines mark each step with
// CLOCK_MONOTONIC in microseconds, the clock of the PACE and PROF lines.
static int work_x,work_y;
static long long work_now(void){
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return ts.tv_sec*1000000LL+ts.tv_nsec/1000;
}
static void work_mark(const char *what){dprintf(1,"WORK %s %lld\n",what,work_now());}
// hr.capture=1: ask the renderer to keep the next large render pass (bridge/pass_capture.hpp).
static int work_captures=-1;
static void work_capture(const char *what){
    char path[96];
    if(work_captures<0)return;
    snprintf(path,sizeof path,ROOT "/data/log/hr-capture-%d",++work_captures);
    int f=open(path,O_CREAT|O_WRONLY|O_CLOEXEC,0644);
    if(f>=0)close(f);
    dprintf(1,"WORK-capture %d %s %lld\n",work_captures,what,work_now());
}
static void work_to(int x,int y){ // one report, straight there
    if(x!=work_x||y!=work_y)move_pointer(x-work_x,y-work_y);
    work_x=x;work_y=y;
}
static void work_glide(int x,int y,int ms){ // as a hand moves: 120 reports a second
    int steps=ms*120/1000,fx=work_x,fy=work_y;
    for(int i=1;i<=steps;i++){
        work_to(fx+(x-fx)*i/steps,fy+(y-fy)*i/steps);
        usleep(8333);
    }
    work_to(x,y);
}
static void work_button(int down){
    emit_event(pipes[3],EV_KEY,BTN_LEFT,down);emit_event(pipes[3],EV_SYN,SYN_REPORT,0);
}
static void work_click(int x,int y){
    work_glide(x,y,250);usleep(80000);
    work_button(1);usleep(60000);work_button(0);
}
static void work_pass(const char *n){
    char name[32];
    // The title bar, round a circle of 120 pixels twice, and back to where it was taken.
    snprintf(name,sizeof name,"drag%s",n);
    work_glide(858,86,300);usleep(100000);
    work_mark(name);
    work_button(1);usleep(150000);
    for(int i=1;i<=480;i++){
        // sine and cosine by table-free integer steps: a 48-sided figure is round enough for a window
        static const short ring[48][2]={{0,0},{16,1},{31,4},{46,9},{60,16},{73,25},{85,35},{95,47},{104,60},{111,74},{116,89},{119,104},
            {120,120},{119,136},{116,151},{111,166},{104,180},{95,193},{85,205},{73,215},{60,224},{46,231},{31,236},{16,239},
            {0,240},{-16,239},{-31,236},{-46,231},{-60,224},{-73,215},{-85,205},{-95,193},{-104,180},{-111,166},{-116,151},{-119,136},
            {-120,120},{-119,104},{-116,89},{-111,74},{-104,60},{-95,47},{-85,35},{-73,25},{-60,16},{-46,9},{-31,4},{-16,1}};
        const short *a=ring[(i/5)%48],*b=ring[(i/5+1)%48];
        work_to(858+a[0]+(b[0]-a[0])*(i%5)/5,86+a[1]+(b[1]-a[1])*(i%5)/5);
        usleep(8333);
        if(i==200&&n[0]=='1')work_capture("dragging a window");
    }
    work_to(858,86);usleep(150000);
    work_button(0);
    snprintf(name,sizeof name,"scroll%s",n);
    usleep(1000000);
    work_glide(951,476,300);
    work_mark(name);
    for(int i=0;i<60;i++){
        emit_event(pipes[3],EV_REL,REL_WHEEL,i<30?-1:1);emit_event(pipes[3],EV_SYN,SYN_REPORT,0);
        usleep(50000);
    }
    snprintf(name,sizeof name,"pages%s",n);
    usleep(1000000);
    work_mark(name);
    static const short rows[4]={424,646,692,738}; // Bluetooth, Display, Sound, Notifications
    for(int i=0;i<4;i++){
        work_click(434,rows[i]);
        if(n[0]=='1'&&i<2){usleep(250000);work_capture(i?"a second page opening":"a page opening");usleep(1250000);}
        else usleep(1500000);
    }
    work_click(434,300); // back to the page it opened on
    usleep(1500000);
}
static void test_work(void){
    move_pointer(-30000,-30000);work_x=work_y=0;
    usleep(200000);
    {
        char line[2048]={0};
        int fd=open("/proc/cmdline",O_RDONLY|O_CLOEXEC);
        ssize_t got=fd<0?0:read(fd,line,sizeof line-1);
        if(fd>=0)close(fd);
        if(got>0&&strstr(line," hr.capture=1")){
            work_captures=0;
            for(int i=1;i<=8;i++){char path[96];snprintf(path,sizeof path,ROOT "/data/log/hr-capture-%d",i);unlink(path);}
        }
    }
    work_mark("unlock");
    work_click(755,686);
    usleep(5000000);work_capture("the desktop at rest");usleep(3000000);
    work_mark("open");
    work_click(1047,920);
    usleep(1200000);work_capture("a window opening");usleep(6800000);
    work_pass("1");
    work_pass("2");
    work_mark("end");
}
