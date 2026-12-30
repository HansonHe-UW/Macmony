// Offline diagnostic boot on the pace-test clone only. No mouse clicks.
static void test_pace(void){
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    long long t0=ts.tv_sec*1000000000LL+ts.tv_nsec;
    int count=0;
    printf("MOTION start=%lld\n",t0/1000);
    for(int i=0;i<1440;i++){
        long long t=t0+i*1000000000LL/120;
        ts.tv_sec=t/1000000000LL;ts.tv_nsec=t%1000000000LL;
        while(clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&ts,NULL)==EINTR){}
        int dx=(i/90)%2 ? -4:4,dy=(i/60)%2 ? -2:2;
        count+=move_pointer(dx,dy);
    }
    clock_gettime(CLOCK_MONOTONIC,&ts);
    printf("MOTION end=%lld samples=%d\n",ts.tv_sec*1000000LL+ts.tv_nsec/1000,count);
#ifdef HR_HUD_TEST
    // Optional second workload in a disposable guest without host audio.
    // Only drives HarmonyOS' on-screen volume panel, no Mac input events.
    usleep(500000);
    clock_gettime(CLOCK_MONOTONIC,&ts);
    t0=ts.tv_sec*1000000000LL+ts.tv_nsec;
    printf("HUD start=%lld\n",t0/1000);
    count=0;
    for(int i=0;i<60;i++){
        int k=(i/5)%2?KEY_VOLUMEUP:KEY_VOLUMEDOWN;
        for(int down=1;down>=0;down--){
            long long t=t0+i*200000000LL+(down?0:50000000LL);
            ts.tv_sec=t/1000000000LL;ts.tv_nsec=t%1000000000LL;
            while(clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&ts,NULL)==EINTR){}
            if(emit_event(pipes[2],EV_KEY,k,down)&&emit_event(pipes[2],EV_SYN,SYN_REPORT,0))count++;
        }
    }
    clock_gettime(CLOCK_MONOTONIC,&ts);
    printf("HUD end=%lld samples=%d\n",ts.tv_sec*1000000LL+ts.tv_nsec/1000,count);
#endif
}
