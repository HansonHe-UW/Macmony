// Optional, counters only. No draws, buffer contents or shaders are stored.
namespace hrstat {
static u32 draws,indexed,dispatch,blits,copies,clears,blurs,shaders,pipelines,submit,passes;
static inline u32 inc(u32& n,u32 add=1){return __atomic_add_fetch(&n,add,__ATOMIC_RELAXED);}
static inline u32 get(u32& n){return __atomic_load_n(&n,__ATOMIC_RELAXED);}
static void report(){
    u32 n=inc(submit);
    if(n!=1 && n!=5 && n!=10 && n!=25 && n%50)return;
    int fd=open("/data/log/hr-vk-stats",O_CREAT|O_WRONLY|O_APPEND|O_CLOEXEC,0600);
    if(fd<0)return;
    const char* lp=getenv("LP_NUM_THREADS");
    char comm[32]={};
    int file=open("/proc/self/comm",O_RDONLY|O_CLOEXEC);
    if(file>=0){read(file,comm,sizeof comm-1);close(file);comm[strcspn(comm,"\r\n")]=0;}
    dprintf(fd,"VKSTAT pid=%d %.18s lp=%d submit=%u pass=%u draw=%u indexed=%u dispatch=%u blit=%u copy=%u clear=%u blur=%u shader=%u pipelines=%u\n",
            getpid(),comm,lp?atoi(lp):-1,n,get(passes),get(draws),get(indexed),get(dispatch),get(blits),get(copies),get(clears),get(blurs),get(shaders),get(pipelines));
    close(fd);
}
}
API void x_vkCmdDraw(VkCommandBuffer c,u32 v,u32 n,u32 f,u32 i){
    hrstat::inc(hrstat::draws);D(vkCmdDraw)(c,v,n,f,i);
}
API void x_vkCmdDrawIndexed(VkCommandBuffer c,u32 a,u32 b,u32 d,int e,u32 f){
    hrstat::inc(hrstat::indexed);D(vkCmdDrawIndexed)(c,a,b,d,e,f);
}
API void x_vkCmdDispatch(VkCommandBuffer c,u32 a,u32 b,u32 d){
    hrstat::inc(hrstat::dispatch);D(vkCmdDispatch)(c,a,b,d);
}
API void x_vkCmdCopyImage(VkCommandBuffer c,VkImage a,VkImageLayout al,VkImage b,VkImageLayout bl,u32 n,const VkImageCopy*r){
    hrstat::inc(hrstat::copies,n);D(vkCmdCopyImage)(c,a,al,b,bl,n,r);
}
API void x_vkCmdClearColorImage(VkCommandBuffer c,VkImage i,VkImageLayout l,const VkClearColorValue*v,u32 n,const VkImageSubresourceRange*r){
    hrstat::inc(hrstat::clears,n);D(vkCmdClearColorImage)(c,i,l,v,n,r);
}
