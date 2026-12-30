// Experimental split of vkCmdDrawImageEffectHUAWEI. The downsample and the
// final color/placement draw stay in the original render pass implementation.
// Only known half-float images and filter parameters cross the VM boundary.
#pragma once
#include <linux/vm_sockets.h>
#include <sys/time.h>
#include <math.h>

#include "result_cache.hpp"
namespace hrg {
struct Shape {u32 magic,w,h,tx,ty;float sx,sy;u32 pad;};
static_assert(sizeof(Shape)==32);
constexpr u32 Magic=0x31425248,MaxPixels=1024*1024;
static Lock lock;
static void note(const char *text,u32 job=0,u32 w=0,u32 h=0,u32 gpu=0,u32 elapsed=0){
    int f=open("/data/log/hr-vk-effects",O_WRONLY|O_CREAT|O_APPEND|O_CLOEXEC,0600);
    if(f>=0){
        char comm[32]={};int r=open("/proc/self/comm",O_RDONLY|O_CLOEXEC);
        if(r>=0){read(r,comm,31);close(r);comm[strcspn(comm,"\r\n")]=0;}
        dprintf(f,"VKEFFECT pid=%d %.19s %s job=%u size=%ux%u gpuUs=%u totalUs=%u\n",getpid(),comm,text,job,w,h,gpu,elapsed);
        close(f);
    }
}
static bool transfer(int s,void *p,size_t n,bool transmit){
    while(n){
        ssize_t k=transmit?send(s,p,n,MSG_NOSIGNAL):recv(s,p,n,0);
        if(k<0 && errno==EINTR)continue;
        if(k<=0)return false;
        n-=k;p=(u8*)p+k;
    }
    return true;
}
struct Pixel {__fp16 c[4];};
// Linear sampling between adjacent Gaussian taps is equivalent to the two
// weighted samples. Recompute locally if a recorded command loses its peer.
static void filter(const Shape& a,const Pixel *src,Pixel *dst,bool vertical){
    int size=vertical?a.h:a.w;
    int step=vertical?a.w:1;
    float sigma=vertical?a.sy:a.sx;
    int taps=vertical?a.ty:a.tx;
    taps+=(taps&1);
    float weights[49]={1},norm=1;
    for(int i=1;i<=taps;i++){weights[i]=expf(-0.5f*i*i/(sigma*sigma));norm+=2*weights[i];}
    for(u32 k=0;k<a.w*a.h;k++){
        int x=vertical?k/a.w:k%a.w;
        float sum[4];
        for(int c=0;c<4;c++)sum[c]=src[k].c[c];
        for(int i=1;i<=taps;i++){
            const Pixel &l=src[k-(x<i?x:i)*step];
            const Pixel &r=src[k+((x+i>=size)?(size-1-x):i)*step];
            for(int c=0;c<4;c++)sum[c]+=weights[i]*((float)l.c[c]+r.c[c]);
        }
        for(int c=0;c<4;c++)dst[k].c[c]=sum[c]/norm;
    }
}
struct Lane {
    VkDevice d;
    VkBuffer buf;
    VkDeviceMemory memory;
    VkEvent ready,done;
    void* map;
    Pixel *temp;
    pthread_t thread;
    int fd,stop,failed;
    u32 jobs;
    ResultCache<16,131072> cache;
    bool started;
    static void* worker(void *p){
        Lane *l=(Lane*)p;
        int idle=0;
        while(!__atomic_load_n(&l->stop,__ATOMIC_ACQUIRE)){
            if(D(vkGetEventStatus)(l->d,l->ready)!=VK_EVENT_SET){
                if(idle<2000)idle++;
                usleep(idle>1000?2000:80);continue;
            }
            idle=0;
            D(vkResetEvent)(l->d,l->ready);
            l->work();
            D(vkSetEvent)(l->d,l->done);
        }
        return nullptr;
    }
    void work(){
        Shape a;memcpy(&a,map,sizeof a);
        if(a.magic!=Magic||!a.w||!a.h||a.w*(u64)a.h>MaxPixels||a.tx>48||a.ty>48)return;
        auto src=(Pixel*)((u8*)map+sizeof a);
        u64 start=now();size_t bytes=a.w*a.h*sizeof(Pixel);
        // Only reuse results from completed, successful device work. Check
        // every byte, including sigma, tap counts and the input image.
        const size_t key=sizeof a+bytes;
        if(cache.find(map,key,temp,bytes)){
            memcpy(src,temp,bytes);
            if(cache.hits==1||!(cache.hits%64)){
                int f=open("/data/log/hr-vk-effects",O_WRONLY|O_CREAT|O_APPEND|O_CLOEXEC,0600);
                if(f>=0){
                    dprintf(f,"VKEFFECT cache hits=%u misses=%u skippedBytes=%llu\n",cache.hits,cache.misses,cache.saved);
                    close(f);
                }
            }
            return;
        }
        u32 reply[2]={};
        bool ok=fd>=0 && transfer(fd,&a,sizeof a,true) && transfer(fd,src,bytes,true) &&
            transfer(fd,reply,sizeof reply,false) && reply[0]==Magic && transfer(fd,temp,bytes,false);
        ++jobs;
        if(ok){
#ifdef HR_VK_STATS
            // No image is logged. Compare the completed Metal result before
            // the original color and placement pass against a scalar filter.
            if((jobs<=2||jobs==40||jobs==80)&&bytes<=(2u<<20)){
                Pixel *cpu=(Pixel*)malloc(2*bytes);
                if(cpu){
                    filter(a,src,cpu,false);filter(a,cpu,cpu+a.w*a.h,true);
                    unsigned bad=0,nonzero=0;
                    float peak=0;
                    for(u32 i=0;i<a.w*a.h;i++)for(int c=0;c<4;c++){
                        float v=temp[i].c[c],ref=cpu[a.w*a.h+i].c[c];
                        float diff=fabsf(v-ref);
                        if(diff>peak)peak=diff;
                        if(!(diff<=0.002f))bad++;
                        if(c<3&&v!=0)nonzero++;
                    }
                    int f=open("/data/log/hr-vk-effects",O_WRONLY|O_CREAT|O_APPEND|O_CLOEXEC,0600);
                    if(f>=0){
                        dprintf(f,"VKCHECK job=%u samples=%u nonzeroRGB=%u maxErrorPPM=%u overTolerance=%u\n",
                          jobs,a.w*a.h*4,nonzero,peak<=1?(u32)(peak*1000000):1000001,bad);
                        close(f);
                    }
                    free(cpu);
                }
            }
#endif
            cache.put(map,key,temp,bytes);
            memcpy(src,temp,bytes);
            if(jobs<=4||jobs%40==0)note("Metal Gaussian",jobs,a.w,a.h,reply[1],(now()-start)/1000);
        }else {
            if(fd>=0){close(fd);fd=-1;note("peer disconnected",jobs,a.w,a.h);}
            __atomic_store_n(&failed,1,__ATOMIC_RELEASE);
            filter(a,src,temp,false);filter(a,temp,src,true);
        }
    }
    bool init(){
        fd=socket(AF_VSOCK,SOCK_STREAM|SOCK_CLOEXEC,0);
        if(fd<0){note("socket error",errno);return false;}
        sockaddr_vm addr{};addr.svm_family=AF_VSOCK;addr.svm_cid=VMADDR_CID_HOST;addr.svm_port=5053;
        timeval limit{1,0};
        setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&limit,sizeof limit);
        setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&limit,sizeof limit);
        if(connect(fd,(sockaddr*)&addr,sizeof addr)){note("connect error",errno);return false;}
        VkBufferCreateInfo bi={VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size=sizeof(Shape)+sizeof(Pixel)*MaxPixels;
        bi.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        if(D(vkCreateBuffer)(d,&bi,nullptr,&buf))return false;
        VkMemoryRequirements req;
        D(vkGetBufferMemoryRequirements)(d,buf,&req);
        u32 i=0,flags=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        for(;i<hrMemory.memoryTypeCount;i++)
            if((req.memoryTypeBits&(1u<<i))&&(hrMemory.memoryTypes[i].propertyFlags&flags)==flags)break;
        if(i==hrMemory.memoryTypeCount)return false;
        VkMemoryAllocateInfo ai={VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,nullptr,req.size,i};
        if(D(vkAllocateMemory)(d,&ai,nullptr,&memory)||D(vkBindBufferMemory)(d,buf,memory,0)||
           D(vkMapMemory)(d,memory,0,VK_WHOLE_SIZE,0,&map))return false;
        VkEventCreateInfo ev={VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
        if(D(vkCreateEvent)(d,&ev,nullptr,&ready)||D(vkCreateEvent)(d,&ev,nullptr,&done))return false;
        temp=(Pixel*)malloc(sizeof(Pixel)*MaxPixels);
        if(!temp||pthread_create(&thread,nullptr,worker,this))return false;
        started=true;note("connected");
        return true;
    }
    void shutdown(){
        if(started){__atomic_store_n(&stop,1,__ATOMIC_RELEASE);pthread_join(thread,nullptr);}
        if(fd>=0)close(fd);
        cache.clear();
        free(temp);
        if(ready)D(vkDestroyEvent)(d,ready,nullptr);
        if(done)D(vkDestroyEvent)(d,done,nullptr);
        if(map)D(vkUnmapMemory)(d,memory);
        if(buf)D(vkDestroyBuffer)(d,buf,nullptr);
        if(memory)D(vkFreeMemory)(d,memory,nullptr);
    }
};
static Lane *lane;
static bool disabled;
// Only a single-queue software device can reuse a staging slot in queue order.
static bool record(VkDevice d,VkCommandBuffer c,VkImage *im,Push& u){
    const char *flag=getenv("HR_VK_EFFECTS");
    if(!flag||*flag!='1'||!hrOneQueue||d!=dev0||u.size[0]<1||u.size[1]<1||
       (u64)u.size[0]*u.size[1]>MaxPixels || !(u.sigma[0]>0) || !(u.sigma[1]>0))return false;
    lock.lock();
    if(!disabled&&!lane){
        auto l=new Lane{};l->d=d;
        if(l->init())lane=l;
        else {l->shutdown();delete l;disabled=true;note("original path");}
    }
    Lane *l=lane;
    lock.unlock();
    if(!l||l->d!=d||__atomic_load_n(&l->failed,__ATOMIC_ACQUIRE))return false;
    Shape a{Magic,(u32)u.size[0],(u32)u.size[1],(u32)u.taps[0],(u32)u.taps[1],u.sigma[0],u.sigma[1],0};
    VkBufferImageCopy copy{};copy.bufferOffset=sizeof a;
    copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
    copy.imageExtent={a.w,a.h,1};
    barrier(c,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_ACCESS_MEMORY_WRITE_BIT|VK_ACCESS_MEMORY_READ_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT|VK_ACCESS_TRANSFER_READ_BIT);
    D(vkCmdUpdateBuffer)(c,l->buf,0,sizeof a,&a);
    D(vkCmdCopyImageToBuffer)(c,im[0],VK_IMAGE_LAYOUT_GENERAL,l->buf,1,&copy);
    barrier(c,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_HOST_BIT,VK_ACCESS_HOST_READ_BIT);
    D(vkCmdSetEvent)(c,l->ready,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,VK_ACCESS_HOST_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT};
    D(vkCmdWaitEvents)(c,1,&l->done,VK_PIPELINE_STAGE_HOST_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,1,&mb,0,nullptr,0,nullptr);
    D(vkCmdCopyBufferToImage)(c,l->buf,im[1],VK_IMAGE_LAYOUT_GENERAL,1,&copy);
    D(vkCmdResetEvent)(c,l->done,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    barrier(c,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT);
    u.taps[1]=0; // both Gaussian passes are complete. Retain the final color transformation.
    return true;
}
}
API void x_vkDestroyDevice(VkDevice d,const VkAllocationCallbacks *a){
    hrg::lock.lock();
    if(hrg::lane&&hrg::lane->d==d){hrg::lane->shutdown();delete hrg::lane;hrg::lane=nullptr;}
    hrg::lock.unlock();
    D(vkDestroyDevice)(d,a);
}
