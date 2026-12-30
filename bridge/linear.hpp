// Private M1 path for RGBA8 transfer images. One queue, coherent linear
// storage and an explicit copy to the shared, padded OHOS buffer.
static struct Linear {
    VkImage image;
    VkDeviceMemory mem;
    VkSubresourceLayout layout;
    void *src, *dst;
    int width, height, stride, size;
} linearFrames[128];
static VkPhysicalDeviceMemoryProperties hrMemory;
static VkResult hrCreate(VkDevice d, const VkImageCreateInfo* ci, const BufferHandle* h, VkImage* dst) {
    if(!h || (h->format!=12 && h->format!=11) || h->width<=0 || h->height<=0 ||
       ci->extent.width!=(u32)h->width || ci->extent.height!=(u32)h->height ||
       h->stride<h->width*4 || (u64)h->stride*h->height>(u64)h->size)
        return VK_ERROR_FORMAT_NOT_SUPPORTED;
    Linear *slot=nullptr;
    for(auto &p:linearFrames) if(!p.image){slot=&p;break;}
    if(!slot) return VK_ERROR_TOO_MANY_OBJECTS;
    VkImageCreateInfo k=*ci;
    k.pNext=nullptr; if(k.format==VK_FORMAT_UNDEFINED)k.format=VK_FORMAT_R8G8B8A8_UNORM; k.tiling=VK_IMAGE_TILING_LINEAR;
    if(k.format!=VK_FORMAT_R8G8B8A8_UNORM) return VK_ERROR_FORMAT_NOT_SUPPORTED;
    VkResult r=D(vkCreateImage)(d,&k,nullptr,dst);
    if(r) return r;
    VkMemoryRequirements req;
    D(vkGetImageMemoryRequirements)(d,*dst,&req);
    u32 i=0;
    const u32 flags=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    while(i<hrMemory.memoryTypeCount &&
         (!(req.memoryTypeBits&(1u<<i)) || (hrMemory.memoryTypes[i].propertyFlags&flags)!=flags)) ++i;
    VkMemoryAllocateInfo info={VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,nullptr,req.size,i};
    VkDeviceMemory mem=VK_NULL_HANDLE;
    void *from=nullptr, *to=MAP_FAILED;
    if(i==hrMemory.memoryTypeCount) r=VK_ERROR_FEATURE_NOT_PRESENT;
    if(!r) r=D(vkAllocateMemory)(d,&info,nullptr,&mem);
    if(!r) r=D(vkBindImageMemory)(d,*dst,mem,0);
    if(!r) r=D(vkMapMemory)(d,mem,0,VK_WHOLE_SIZE,0,&from);
    if(!r) {
        to=mmap(nullptr,h->size,PROT_READ|PROT_WRITE,MAP_SHARED,h->fd,0);
        if(to==MAP_FAILED) r=VK_ERROR_MEMORY_MAP_FAILED;
    }
    if(r) {
        if(from) D(vkUnmapMemory)(d,mem);
        D(vkDestroyImage)(d,*dst,nullptr);
        if(mem) D(vkFreeMemory)(d,mem,nullptr);
        return r;
    }
    VkImageSubresource sub={VK_IMAGE_ASPECT_COLOR_BIT,0,0};
    VkSubresourceLayout layout;
    D(vkGetImageSubresourceLayout)(d,*dst,&sub,&layout);
    *slot={*dst,mem,layout,from,to,h->width,h->height,h->stride,h->size};
    pic_add((u64)*dst,h->format,mem);
    return VK_SUCCESS;
}
static void hrUnmap(VkDevice d,VkImage img){
    for(auto &p:linearFrames) if(p.image && p.image==img){
        D(vkUnmapMemory)(d,p.mem);
        munmap(p.dst,p.size);
        p={};
    }
}
static VkResult hrRelease(VkQueue q,u32 count,const VkSemaphore *wait,VkImage img,int *fd) {
    if(fd) *fd=-1;
    if(count>16) return VK_ERROR_FEATURE_NOT_PRESENT;
    // Some OHOS callers supply no image on release. They already bound
    // the shared host mapping via vkAllocateMemory. In this case completion
    // of the queue is what makes the memory safe to display.
    if(count) {
        VkPipelineStageFlags stages[16];
        for(auto &s:stages)s=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        VkSubmitInfo sub={VK_STRUCTURE_TYPE_SUBMIT_INFO,nullptr,count,wait,stages};
        VkResult rc=D(vkQueueSubmit)(q,1,&sub,VK_NULL_HANDLE);
        if(rc)return rc;
    }
    VkResult rc=D(vkQueueWaitIdle)(q);
    if(rc)return rc;
    for(auto &p:linearFrames) if(p.image && p.image==img){
        for(int y=0;y<p.height;y++)
            memcpy((u8*)p.dst+y*p.stride,(u8*)p.src+p.layout.offset+y*p.layout.rowPitch,p.width*4);
        break;
    }
    return VK_SUCCESS;
}
