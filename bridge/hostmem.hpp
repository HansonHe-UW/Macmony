// Mesa's software driver consumes an aligned, shared mapping. A memfd is
// never passed to a DMA-BUF-only interface. Keep the mapping live until
// the corresponding Vulkan memory has been released.
struct HrMapping { VkDeviceMemory memory; void *ptr; size_t size; HrMapping *next; };
static Lock hrMappingLock;
static HrMapping *hrMappings;
static constexpr auto hrHandle=VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
static VkResult hrMapping(VkDevice dev,int fd,void**ptr,size_t*len,u32*bits){
    struct stat statbuf{};
    if(fstat(fd,&statbuf)||statbuf.st_size<=0||statbuf.st_size>1024LL*1024*1024)
        return VK_ERROR_INVALID_EXTERNAL_HANDLE;
    *len=(size_t)statbuf.st_size;
    auto get=D(vkGetMemoryHostPointerPropertiesEXT);
    if(!get)return VK_ERROR_EXTENSION_NOT_PRESENT;
    *ptr=mmap(nullptr,*len,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if(*ptr==MAP_FAILED)return VK_ERROR_MEMORY_MAP_FAILED;
    VkMemoryHostPointerPropertiesEXT props{VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT};
    VkResult r=get(dev,hrHandle,*ptr,&props);
    if(r || !props.memoryTypeBits){
        munmap(*ptr,*len);
        return r?r:VK_ERROR_INVALID_EXTERNAL_HANDLE;
    }
    *bits=props.memoryTypeBits;
    return VK_SUCCESS;
}
static u32 fd_types(VkDevice d,int fd){
    void *mapped;size_t size;u32 bits;
    VkResult r=hrMapping(d,fd,&mapped,&size,&bits);
    if(r){hrnote("query host memory",r);return 0;}
    munmap(mapped,size);return bits;
}
static VkResult import(VkDevice d,const BufferHandle*h,const void*next,VkDeviceMemory*out){
    void *mapped;size_t size;u32 bits;
    VkResult r=hrMapping(d,h->fd,&mapped,&size,&bits);
    if(r)return r;
    auto *entry=(HrMapping*)malloc(sizeof(HrMapping));
    if(!entry){munmap(mapped,size);return VK_ERROR_OUT_OF_HOST_MEMORY;}
    VkImportMemoryHostPointerInfoEXT host{VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT,next,hrHandle,mapped};
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,&host,size,(u32)__builtin_ctz(bits)};
    r=D(vkAllocateMemory)(d,&alloc,nullptr,out);
    hrnote("import host memory",r);
    if(r){munmap(mapped,size);free(entry);return r;}
    hrMappingLock.lock();
    *entry={*out,mapped,size,hrMappings};hrMappings=entry;
    hrMappingLock.unlock();
    return VK_SUCCESS;
}
API void x_vkFreeMemory(VkDevice d,VkDeviceMemory mem,const VkAllocationCallbacks*c){
    HrMapping *found=nullptr;
    hrMappingLock.lock();
    for(auto link=&hrMappings;*link;link=&(*link)->next){
        if((*link)->memory==mem){found=*link;*link=found->next;break;}
    }
    hrMappingLock.unlock();
    D(vkFreeMemory)(d,mem,c);
    if(found){munmap(found->ptr,found->size);free(found);}
}
