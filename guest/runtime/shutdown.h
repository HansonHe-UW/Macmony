// Ask HarmonyOS to finish its own shutdown before touching the Linux filesystem.
// This is a guest process. No host power operation is involved.
static int shutdown_desktop(pid_t core){
    pid_t cmd=fork();
    if(!cmd){
        alarm(8);
        log_redirect("/tmp/off.log");
        program_environment();
        execl(RUNTIME,"msh",ROOT,"/system/bin/reboot","reboot","shutdown",(char*)NULL);
        _exit(127);
    }
    if(cmd<0)return -1;
    int rc=-1,st;
    for(int k=0;k<200;k++){
        if(cmd>0 && waitpid(cmd,&st,WNOHANG)==cmd){
            rc=WIFEXITED(st)?WEXITSTATUS(st):-1;
            printf("SHUTDOWN command=%d\n",rc);
            cmd=-1;
        }
        pid_t result=waitpid(core,&st,WNOHANG);
        if(result==core){
            int code=WIFEXITED(st)?WEXITSTATUS(st):-1;
            printf("SHUTDOWN init=%d\n",code);
            // Droidmony runtime/sys.cc maps RB_POWER_OFF to exit status 43.
            return code==43?0:-1;
        }
        if(result<0&&errno!=EINTR)break;
        usleep(100000);
    }
    puts("SHUTDOWN timed out");
    return -1;
}
