#include "icd.cc"
#include "lab.hpp"
#include "pattern.h"
#define VKTEST(x) do{VkResult res=(x); if(res){fprintf(stderr,"vk error %d %s line %d\n",res,#x,__LINE__);_exit(84);}}while(0)

int drawFrames(){
    BufferHandle *buf[2]={allocateFrame(W,H),allocateFrame(W,H)};
    VERIFY(buf[0]&&buf[1] && buf[0]->stride>W*4);
    VERIFY(!InitDisplay(0));
    VkApplicationInfo app={VK_STRUCTURE_TYPE_APPLICATION_INFO,nullptr,"Runner",1,nullptr,0,VK_API_VERSION_1_1};
    VkInstanceCreateInfo ic={VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,nullptr,0,&app};
    VkInstance instance;
    VKTEST(x_vkCreateInstance(&ic,nullptr,&instance));
    u32 count=1;
    VkPhysicalDevice pd;
    VKTEST(I(vkEnumeratePhysicalDevices)(instance,&count,&pd));
    VkPhysicalDeviceProperties properties;
    I(vkGetPhysicalDeviceProperties)(pd,&properties);
    printf("Vulkan %s stride=%d\n",properties.deviceName,buf[0]->stride);
    VERIFY(properties.deviceType==VK_PHYSICAL_DEVICE_TYPE_CPU);
    VkExtensionProperties ext[512]; u32 n=512;
    VKTEST(I(vkEnumerateDeviceExtensionProperties)(pd,nullptr,&n,ext));
    for(auto name:need){
        bool found=false;
        for(u32 j=0;j<n;j++) if(!strcmp(ext[j].extensionName,name))found=true;
        printf("%s=%s\n",name,found?"yes":"no");
    }
    float priority=1;
    VkDeviceQueueCreateInfo qi={VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,nullptr,0,0,1,&priority};
    const char* extensions[]={"VK_OHOS_native_buffer","VK_OHOS_external_memory"};
    VkDeviceCreateInfo di={VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,nullptr,0,1,&qi,0,nullptr,2,extensions};
    VkDevice dev;
    VKTEST(x_vkCreateDevice(pd,&di,nullptr,&dev));
    VkQueue q; D(vkGetDeviceQueue)(dev,0,0,&q);
    VkImage images[2];
    for(int k=0;k<2;k++){
        VkNativeBufferOHOS nb={(VkStructureType)ST_NATIVE_BUFFER,nullptr,buf[k]};
        VkImageCreateInfo create={VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,&nb,0,VK_IMAGE_TYPE_2D,
            VK_FORMAT_R8G8B8A8_UNORM,{W,H,1},1,1,VK_SAMPLE_COUNT_1_BIT,VK_IMAGE_TILING_LINEAR,
            VK_IMAGE_USAGE_TRANSFER_DST_BIT,VK_SHARING_MODE_EXCLUSIVE};
        VKTEST(x_vkCreateImage(dev,&create,nullptr,&images[k]));
    }

    VkBuffer raw;
    VkBufferCreateInfo bi={VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,nullptr,0,W*H*4,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT,VK_SHARING_MODE_EXCLUSIVE};
    VKTEST(D(vkCreateBuffer)(dev,&bi,nullptr,&raw));
    VkMemoryRequirements req;
    D(vkGetBufferMemoryRequirements)(dev,raw,&req);
    VERIFY(req.memoryTypeBits);
    VkMemoryAllocateInfo ai={VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,nullptr,req.size,(u32)__builtin_ctz(req.memoryTypeBits)};
    VkDeviceMemory mem;
    VKTEST(D(vkAllocateMemory)(dev,&ai,nullptr,&mem));
    VKTEST(D(vkBindBufferMemory)(dev,raw,mem,0));

    VkDescriptorSetLayoutBinding binding={0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT};
    VkDescriptorSetLayoutCreateInfo li={VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,nullptr,0,1,&binding};
    VkDescriptorSetLayout setLayout;
    VKTEST(D(vkCreateDescriptorSetLayout)(dev,&li,nullptr,&setLayout));
    VkPushConstantRange pc={VK_SHADER_STAGE_COMPUTE_BIT,0,4};
    VkPipelineLayoutCreateInfo pli={VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,nullptr,0,1,&setLayout,1,&pc};
    VkPipelineLayout pipelineLayout;
    VKTEST(D(vkCreatePipelineLayout)(dev,&pli,nullptr,&pipelineLayout));
    VkShaderModuleCreateInfo sci={VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,nullptr,0,sizeof(pattern),pattern};
    VkShaderModule shader;
    VKTEST(D(vkCreateShaderModule)(dev,&sci,nullptr,&shader));
    VkComputePipelineCreateInfo ci={VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,nullptr,0,
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_COMPUTE_BIT,shader,"main"},pipelineLayout};
    VkPipeline pipeline;
    VKTEST(D(vkCreateComputePipelines)(dev,VK_NULL_HANDLE,1,&ci,nullptr,&pipeline));
    VkDescriptorPoolSize size={VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1};
    VkDescriptorPoolCreateInfo dpi={VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,nullptr,0,1,1,&size};
    VkDescriptorPool pool;
    VKTEST(D(vkCreateDescriptorPool)(dev,&dpi,nullptr,&pool));
    VkDescriptorSetAllocateInfo sai={VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,nullptr,pool,1,&setLayout};
    VkDescriptorSet set;
    VKTEST(D(vkAllocateDescriptorSets)(dev,&sai,&set));
    VkDescriptorBufferInfo dbi={raw,0,VK_WHOLE_SIZE};
    VkWriteDescriptorSet writeSet={VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,nullptr,set,0,0,1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,nullptr,&dbi};
    D(vkUpdateDescriptorSets)(dev,1,&writeSet,0,nullptr);
    VkCommandPoolCreateInfo cpi={VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,nullptr,VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,0};
    VkCommandPool cp;
    VKTEST(D(vkCreateCommandPool)(dev,&cpi,nullptr,&cp));
    VkCommandBufferAllocateInfo cai={VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,nullptr,cp,VK_COMMAND_BUFFER_LEVEL_PRIMARY,1};
    VkCommandBuffer cb;
    VKTEST(D(vkAllocateCommandBuffers)(dev,&cai,&cb));
    u32 mainLayer,overlay;
    VERIFY(!CreateLayer(0,nullptr,mainLayer));
    VERIFY(!SetLayerRegion(0,mainLayer,{0,0,W,H}));
    int baseline=-1;
    for(int frame=1;frame<=N;frame++){
        const int k=(frame-1)%2;
        VkImage dst=images[k];
        VKTEST(x_vkAcquireImageOHOS(dev,dst,-1,VK_NULL_HANDLE,VK_NULL_HANDLE));
        VkCommandBufferBeginInfo begin={VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        VKTEST(D(vkBeginCommandBuffer)(cb,&begin));
        D(vkCmdBindPipeline)(cb,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);
        D(vkCmdBindDescriptorSets)(cb,VK_PIPELINE_BIND_POINT_COMPUTE,pipelineLayout,0,1,&set,0,nullptr);
        D(vkCmdPushConstants)(cb,pipelineLayout,VK_SHADER_STAGE_COMPUTE_BIT,0,4,&frame);
        D(vkCmdDispatch)(cb,(W+15)/16,(H+7)/8,1);
        VkMemoryBarrier mb={VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT};
        VkImageMemoryBarrier bar={VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,nullptr,0,VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_QUEUE_FAMILY_IGNORED,VK_QUEUE_FAMILY_IGNORED,dst,
            {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
        D(vkCmdPipelineBarrier)(cb,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&mb,0,nullptr,1,&bar);
        VkBufferImageCopy cpRect={0,0,0,{VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},{0,0,0},{W,H,1}};
        D(vkCmdCopyBufferToImage)(cb,raw,dst,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&cpRect);
        bar.oldLayout=bar.newLayout; bar.newLayout=VK_IMAGE_LAYOUT_GENERAL;
        bar.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT; bar.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        D(vkCmdPipelineBarrier)(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,0,nullptr,1,&bar);
        VKTEST(D(vkEndCommandBuffer)(cb));
        VkSubmitInfo sub={VK_STRUCTURE_TYPE_SUBMIT_INFO,nullptr,0,nullptr,nullptr,1,&cb};
        VKTEST(D(vkQueueSubmit)(q,1,&sub,VK_NULL_HANDLE));
        int fd=-1;
        VKTEST(x_vkQueueSignalReleaseImageOHOS(q,0,nullptr,dst,&fd));
        int delay=-1;
        if(frame==151) { delay=eventfd(0,EFD_CLOEXEC); VERIFY(delay>=0); fd=dup(delay); }
        VERIFY(!SetLayerBuffer(0,mainLayer,*buf[k],fd));
        if(frame==201) {
            VERIFY(!CreateLayer(0,nullptr,overlay));
            VERIFY(!SetLayerCompositionType(0,overlay,7));
            VERIFY(!SetLayerRegion(0,overlay,{545,22,64,9}));
            VERIFY(!SetLayerColor(0,overlay,0xff88ddffu));
        }
        if(frame==401) VERIFY(!DestroyLayer(0,overlay));
        bool flush=true;
        VERIFY(!PrepareDisplayLayers(0,flush) && !flush);
        int release=-1;
        VERIFY(!Commit(0,release) && release>=0);
        pollfd ready={release,POLLIN,0};
        if(delay>=0){
            VERIFY(poll(&ready,1,85)==0);
            VERIFY(eventfd_write(delay,1)==0);
            close(delay);
        }
        VERIFY(poll(&ready,1,3000)==1 && (ready.revents&POLLIN));
        close(release);
        if(frame==60) baseline=fdCount();
        if(frame==N) {
            printf("renderer: descriptors %d -> %d\n",baseline,fdCount());
            VERIFY(fdCount()<=baseline);
        }
    }
    VERIFY(!DestroyLayer(0,mainLayer));
    for(int k=0;k<2;k++){x_vkDestroyImage(dev,images[k],nullptr);freeFrame(buf[k]);}
    D(vkDestroyCommandPool)(dev,cp,nullptr);
    D(vkDestroyDescriptorPool)(dev,pool,nullptr);
    D(vkDestroyPipeline)(dev,pipeline,nullptr);
    D(vkDestroyShaderModule)(dev,shader,nullptr);
    D(vkDestroyPipelineLayout)(dev,pipelineLayout,nullptr);
    D(vkDestroyDescriptorSetLayout)(dev,setLayout,nullptr);
    D(vkDestroyBuffer)(dev,raw,nullptr); D(vkFreeMemory)(dev,mem,nullptr);
    D(vkDestroyDevice)(dev,nullptr); I(vkDestroyInstance)(instance,nullptr);
    return 0;
}
