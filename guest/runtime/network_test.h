static void test_network(int k){
    if(k==25||k==48||k==65){
        pid_t p=fork();
        if(!p){
            alarm(13);program_environment();
            int quiet=open("/dev/null",O_WRONLY);
            if(quiet>=0){dup2(quiet,2);close(quiet);}
            execl(RUNTIME,"msh",ROOT,PROBE,"hr-probe","network",k==25?"https":"state",(char*)NULL);
            _exit(127);
        }
        printf("NETPROBE tick=%d exit=%d\n",k,wait_child(p));
    }
    if(k==40 && lease.connected)publish_network(&lease,0);
    if(k==55 && lease.connected)publish_network(&lease,1);
}
