// Self-contained link and Vulkan probe for a disposable copy of an instance.
#include <stdio.h>
#include <unistd.h>
#include <string.h>
#include <stdlib.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>

#define PASS(f) do {VkResult rc=(f);if(rc!=VK_SUCCESS){printf("VK FAIL %s=%d\n",#f,rc);return 21;}}while(0)
#define INSTANCE(name) PFN_##name name=(PFN_##name)gipa(instance,#name); if(!name){printf("Missing %s\n",#name);return 22;}
#define DEVICE(name) PFN_##name name=(PFN_##name)vkGetDeviceProcAddr(device,#name); if(!name){printf("Missing %s\n",#name);return 23;}

static int run(void *lib, int direct) {
    PFN_vkGetInstanceProcAddr gipa=(PFN_vkGetInstanceProcAddr)dlsym(lib,direct?"vk_icdGetInstanceProcAddr":"vkGetInstanceProcAddr");
    if(!gipa){puts("No proc resolver");return 20;}
    VkInstance instance=NULL;
    INSTANCE(vkCreateInstance)
    VkApplicationInfo app={.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO,.pApplicationName="HRProbe",.apiVersion=VK_API_VERSION_1_1};
    VkInstanceCreateInfo info={.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,.pApplicationInfo=&app};
    PASS(vkCreateInstance(&info,NULL,&instance));
    INSTANCE(vkEnumeratePhysicalDevices)
    INSTANCE(vkGetPhysicalDeviceProperties)
    INSTANCE(vkEnumerateDeviceExtensionProperties)
    INSTANCE(vkGetPhysicalDeviceMemoryProperties)
    INSTANCE(vkCreateDevice)
    INSTANCE(vkGetDeviceProcAddr)
    uint32_t count=1;
    VkPhysicalDevice pd;
    PASS(vkEnumeratePhysicalDevices(instance,&count,&pd));
    if(!count)return 24;
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(pd,&props);
    printf("GPU %s\n",props.deviceName);
    VkExtensionProperties ext[512];count=512;
    PASS(vkEnumerateDeviceExtensionProperties(pd,NULL,&count,ext));
    const char*need[]={"VK_OHOS_native_buffer","VK_OHOS_external_memory"};
    for(unsigned j=0;j<2;j++){
        int seen=0;
        for(uint32_t i=0;i<count;i++) if(!strcmp(need[j],ext[i].extensionName))seen++;
        printf("%s=%d\n",need[j],seen);
        if(!seen)return 25;
    }
    float priority=1;
    VkDeviceQueueCreateInfo qi={VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,NULL,0,0,1,&priority};
    VkDeviceCreateInfo di={VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,NULL,0,1,&qi,0,NULL,2,need};
    VkDevice device;
    PASS(vkCreateDevice(pd,&di,NULL,&device));
    DEVICE(vkGetDeviceQueue)
    DEVICE(vkCreateCommandPool)
    DEVICE(vkAllocateCommandBuffers)
    DEVICE(vkCreateImage)
    DEVICE(vkGetImageMemoryRequirements)
    DEVICE(vkAllocateMemory)
    DEVICE(vkBindImageMemory)
    DEVICE(vkBeginCommandBuffer)
    DEVICE(vkCmdPipelineBarrier)
    DEVICE(vkCmdClearColorImage)
    DEVICE(vkEndCommandBuffer)
    DEVICE(vkQueueSubmit)
    DEVICE(vkQueueWaitIdle)
    DEVICE(vkMapMemory)
    DEVICE(vkGetImageSubresourceLayout)
    VkQueue queue;vkGetDeviceQueue(device,0,0,&queue);
    VkImageCreateInfo imageInfo={VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,NULL,0,VK_IMAGE_TYPE_2D,VK_FORMAT_R8G8B8A8_UNORM,
        {64,64,1},1,1,VK_SAMPLE_COUNT_1_BIT,VK_IMAGE_TILING_LINEAR,VK_IMAGE_USAGE_TRANSFER_DST_BIT,VK_SHARING_MODE_EXCLUSIVE};
    VkImage image;
    PASS(vkCreateImage(device,&imageInfo,NULL,&image));
    VkMemoryRequirements mr;
    vkGetImageMemoryRequirements(device,image,&mr);
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(pd,&mp);
    unsigned idx, flags=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    for(idx=0;idx<mp.memoryTypeCount;++idx)
        if((mr.memoryTypeBits&(1u<<idx))&&(mp.memoryTypes[idx].propertyFlags&flags)==flags) break;
    if(idx==mp.memoryTypeCount)return 26;
    VkMemoryAllocateInfo mai={VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,NULL,mr.size,idx};
    VkDeviceMemory mem;
    PASS(vkAllocateMemory(device,&mai,NULL,&mem));
    PASS(vkBindImageMemory(device,image,mem,0));
    VkCommandPoolCreateInfo pi={VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,NULL,0,0};
    VkCommandPool pool;
    PASS(vkCreateCommandPool(device,&pi,NULL,&pool));
    VkCommandBufferAllocateInfo cai={VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,NULL,pool,VK_COMMAND_BUFFER_LEVEL_PRIMARY,1};
    VkCommandBuffer cb;
    PASS(vkAllocateCommandBuffers(device,&cai,&cb));
    VkCommandBufferBeginInfo begin={VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    PASS(vkBeginCommandBuffer(cb,&begin));
    VkImageMemoryBarrier bar={VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,NULL,0,VK_ACCESS_TRANSFER_WRITE_BIT,VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_GENERAL,VK_QUEUE_FAMILY_IGNORED,VK_QUEUE_FAMILY_IGNORED,image,{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
    vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,NULL,0,NULL,1,&bar);
    VkClearColorValue color={{1,0,1,1}};
    vkCmdClearColorImage(cb,image,VK_IMAGE_LAYOUT_GENERAL,&color,1,&bar.subresourceRange);
    bar.oldLayout=bar.newLayout;bar.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;bar.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,NULL,0,NULL,1,&bar);
    PASS(vkEndCommandBuffer(cb));
    VkSubmitInfo sub={VK_STRUCTURE_TYPE_SUBMIT_INFO,NULL,0,NULL,NULL,1,&cb};
    PASS(vkQueueSubmit(queue,1,&sub,NULL));
    PASS(vkQueueWaitIdle(queue));
    void *data;
    PASS(vkMapMemory(device,mem,0,VK_WHOLE_SIZE,0,&data));
    VkImageSubresource sr={VK_IMAGE_ASPECT_COLOR_BIT,0,0};
    VkSubresourceLayout layout;
    vkGetImageSubresourceLayout(device,image,&sr,&layout);
    for(int y=0;y<64;y++)for(int x=0;x<64;x++){
        if(*(unsigned*)((char*)data+layout.offset+y*layout.rowPitch+x*4)!=0xffff00ff)return 27;
    }
    puts("PASS 4096 RGBA8 pixels");
    return 0;
}
#ifdef HR_NET_TEST
#include "network_probe.h"
#endif
#ifdef HR_AUDIO_TEST
#include "audio_probe.h"
#endif
int main(int argc,char**argv){
    setbuf(stdout,NULL); setbuf(stderr,NULL);
    puts("ELF main reached");
    char cwd[1024];if(getcwd(cwd,sizeof cwd))printf("Guest working directory: %s\n",cwd);
    if(argc<2)return 0;
#ifdef HR_AUDIO_TEST
    if(!strcmp(argv[1],"audio"))return ohos_audio();
#endif
#ifdef HR_NET_TEST
    if(!strcmp(argv[1],"network"))return ohos_network(argc>2 && !strcmp(argv[2],"https"));
#endif
    if(strstr(argv[1],"libace_compatible")){
        void *interface=dlopen("/system/lib64/platformsdk/libace_napi.z.so",RTLD_NOW|RTLD_GLOBAL);
        if(!interface){puts("missing ace napi");return 13;}
        puts("NAPI ready");
    }
    void *h=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);
    if(!h){printf("dlopen %s: %s\n",argv[1],dlerror());return 12;}
    printf("dlopen ok: %s\n",argv[1]);
    if(argc<3)return 0;
    return run(h,!strcmp(argv[2],"direct"));
}
