// Inspect original declarations before the software driver's descriptor conversion.
// These records are process-local. Only formats, usage bits and counters leave the guest.
#include "usage.hpp"
#ifdef HR_VK_DIAG
namespace hrdiag {
struct Info {
    u64 image;
    u32 width,height,fmt,usage,actual;
    bool bound;
};
struct Entry {
    u64 key;
    Info info;
    Entry *next;
};
struct Index {
    Entry* list[1024];
    Lock mutex;
    Info access(u64 k, const Info *insert=nullptr, bool erase=false, bool bind=false) {
        if(!k)return {};
        u32 hash=(k>>4 ^ k>>14)&1023;
        mutex.lock();
        Entry **l=&list[hash];
        while(*l && (*l)->key!=k) l=&(*l)->next;
        if(*l && bind)(*l)->info.bound=true;
        if(!*l && insert)*l=(Entry*)calloc(1,sizeof(Entry));
        if(*l && insert){ (*l)->key=k; (*l)->info=*insert; }
        Info ret=*l?(*l)->info:Info{};
        if(*l && erase){Entry *gone=*l; *l=gone->next; free(gone);}
        mutex.unlock();
        return ret;
    }
};
static Index images, views;
static void line(const char *type,Info i,int v){
    static int count;
    if(__atomic_fetch_add(&count,1,__ATOMIC_RELAXED)>=70)return;
    int log=open("/data/log/hr-images",O_WRONLY|O_CREAT|O_APPEND,0600);
    if(log<0)return;
    dprintf(log,"IMG pid=%d %s %ux%u fmt=%u usage=%#x mapped=%#x bound=%d value=%d\n",getpid(),type,i.width,i.height,i.fmt,i.usage,i.actual,i.bound,v);
    close(log);
}
static void writes(u32 n,const VkWriteDescriptorSet *ws){
    for(u32 i=0;i<n;i++){
        auto &w=ws[i];
        if(!w.pImageInfo || (w.descriptorType!=VK_DESCRIPTOR_TYPE_STORAGE_IMAGE &&
            w.descriptorType!=VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT))continue;
        for(u32 j=0;j<w.descriptorCount;j++){
            auto h=w.pImageInfo[j].imageView;
            if(!h)continue;
            auto v=views.access((u64)h);
            auto im=images.access(v.image);
            if(!im.image) {line("unknown",v,w.descriptorType);continue;}
            if(!im.bound)line("unbound",im,w.descriptorType);
            if(!(im.actual & (VK_IMAGE_USAGE_STORAGE_BIT|VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT|VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)))
                line("usage",im,w.descriptorType);
        }
    }
}
}
#endif
#include "rows.hpp"
// Does the driver read a shared picture the way its buffer was laid out? Nothing else would tell:
// a different row length only shows as a sheared picture. Logged for the first few, and for every kind that differs.
static void hrCheckRows(VkDevice d,VkImage img,const VkImageCreateInfo*c){
    if(find(c->pNext,ST_NATIVE_BUFFER))return; // copied row by row (linear.hpp)
    auto*ex=(const VkExternalMemoryImageCreateInfo*)find(c->pNext,VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO);
    int ext=ext_of(c->pNext);
    if(!ext&&!(ex&&ex->handleTypes))return;
    if(asked.w!=(int)c->extent.width||asked.h!=(int)c->extent.height||!asked.stride)return;
    VkFormat f=c->format==VK_FORMAT_UNDEFINED?vkfmt(ext):c->format;
    bool two=f==VK_FORMAT_G8_B8R8_2PLANE_420_UNORM||f==VK_FORMAT_G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16;
    VkSubresourceLayout first{},second{};
    VkImageSubresource part={(VkImageAspectFlags)(two?VK_IMAGE_ASPECT_PLANE_0_BIT:VK_IMAGE_ASPECT_COLOR_BIT),0,0};
    D(vkGetImageSubresourceLayout)(d,img,&part,&first);
    u64 uv=(u64)asked.stride*(u32)((asked.h+1)&~1);
    if(two){ part.aspectMask=VK_IMAGE_ASPECT_PLANE_1_BIT; D(vkGetImageSubresourceLayout)(d,img,&part,&second); }
    // The second plane's place is only known once memory is bound: it follows the first, whose size the driver tells now.
    bool same=first.rowPitch==asked.stride&&!first.offset&&(!two||(second.rowPitch==asked.stride&&first.size==uv));
    static int good,bad;
    if(__atomic_add_fetch(same?&good:&bad,1,__ATOMIC_RELAXED)>(same?16:80))return;
    int log=open("/data/log/hr-rows",O_WRONLY|O_CREAT|O_APPEND|O_CLOEXEC,0600);
    if(log<0)return;
    dprintf(log,"ROWS %s pid=%d %ux%u format=%d/%d buffer=%u+%llu driver=%llu+%llu,%llu\n",same?"same":"DIFFER",getpid(),
            c->extent.width,c->extent.height,(int)f,ext,asked.stride,two?(unsigned long long)uv:0ull,
            (unsigned long long)first.rowPitch,two?(unsigned long long)first.size:0ull,(unsigned long long)second.rowPitch);
    close(log);
}
API VkResult x_vkCreateImage(VkDevice d,const VkImageCreateInfo*c,const VkAllocationCallbacks*a,VkImage*o){
    VkImageCreateInfo k=*c;
    if(hrPhysical && k.format!=VK_FORMAT_UNDEFINED && (k.usage & VK_IMAGE_USAGE_SAMPLED_BIT)){
        VkFormatProperties props{};
        I(vkGetPhysicalDeviceFormatProperties)(hrPhysical,k.format,&props);
        bool linear=k.tiling==VK_IMAGE_TILING_LINEAR || find(k.pNext, ST_NATIVE_BUFFER) ||
            find(k.pNext,ST_SWAPCHAIN_IMAGE) || find(k.pNext,VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO);
        k.usage=hrAdapterUsage(k.usage,linear ? props.linearTilingFeatures : props.optimalTilingFeatures);
    }
    VkResult r=hrMakeImage(d,&k,a,o);
    if(!r)hrCheckRows(d,*o,c);
#ifdef HR_VK_DIAG
    hrdiag::Info info={r?0:(u64)*o,c->extent.width,c->extent.height,(u32)c->format,c->usage,k.usage,false};
    if(r)hrdiag::line("create-failed",info,r);
    else {
        Pic p{};
        if(pic_get((u64)*o,&p) && p.own)info.bound=true;
        hrdiag::images.access((u64)*o,&info);
    }
#endif
    return r;
}
API void x_vkDestroyImage(VkDevice d,VkImage i,const VkAllocationCallbacks*a){
#ifdef HR_VK_DIAG
    hrdiag::images.access((u64)i,nullptr,true);
#endif
    hrDropImage(d,i,a);
}
API VkResult x_vkCreateImageView(VkDevice d,const VkImageViewCreateInfo*c,const VkAllocationCallbacks*a,VkImageView*o){

    VkResult r=hrMakeView(d,c,a,o);
#ifdef HR_VK_DIAG
    auto info=hrdiag::images.access((u64)c->image);
    if(!r)hrdiag::views.access((u64)*o,&info);
    else hrdiag::line("view-failed",info,r);
#endif
    return r;
}
API void x_vkDestroyImageView(VkDevice d,VkImageView v,const VkAllocationCallbacks*a){
#ifdef HR_VK_DIAG
    hrdiag::views.access((u64)v,nullptr,true);
#endif
    D(vkDestroyImageView)(d,v,a);
}
API VkResult x_vkBindImageMemory(VkDevice d,VkImage i,VkDeviceMemory m,VkDeviceSize off){
    auto r=D(vkBindImageMemory)(d,i,m,off);
#ifdef HR_VK_DIAG
    auto info=hrdiag::images.access((u64)i,nullptr,false,!r);
    if(r)hrdiag::line("bind-failed",info,r);
#endif
    return r;
}
API VkResult x_vkBindImageMemory2(VkDevice d,u32 n,const VkBindImageMemoryInfo*b){
    auto r=hrBindImages(d,n,b);
#ifdef HR_VK_DIAG
    for(u32 i=0;i<n;i++){
        bool bound=b[i].memory||find(b[i].pNext,ST_NATIVE_BUFFER);
        auto info=hrdiag::images.access((u64)b[i].image,nullptr,false,!r&&bound);
        if(r||!bound)hrdiag::line("bind2",info,r);
    }
#endif
    return r;
}
API void x_vkUpdateDescriptorSets(VkDevice d,u32 n,const VkWriteDescriptorSet*w,u32 k,const VkCopyDescriptorSet*c){
#ifdef HR_VK_DIAG
    hrdiag::writes(n,w);
#endif
    D(vkUpdateDescriptorSets)(d,n,w,k,c);
}
API void x_vkCmdPushDescriptorSetKHR(VkCommandBuffer c,VkPipelineBindPoint b,VkPipelineLayout l,u32 s,u32 n,const VkWriteDescriptorSet*w){
#ifdef HR_VK_DIAG
    hrdiag::writes(n,w);
#endif
    D(vkCmdPushDescriptorSetKHR)(c,b,l,s,n,w);
}
