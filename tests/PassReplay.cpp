// Draw a render pass kept by the guest (bridge/pass_capture.hpp) again on this Mac, through a Vulkan driver given
// by its ICD file, and compare the result with what the guest's software driver made of it, pixel by pixel.
//   pass-replay PASS.bin LOADER.dylib ICD.json OUT-PREFIX [RUNS]
// With RUNS (40 if not given) the pass is drawn that many times, each from the same starting picture, and timed:
// how long recording its commands takes, and how long from handing them over until the driver has finished.
// Writes OUT-PREFIX-{guest,replay,diff}.rgba (width x height, 4 bytes a pixel; the diff is eight times the distance).
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include "../bridge/pass_format.h"
#include "../bridge/spirv.hpp"
#include <dlfcn.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <tuple>
#include <vector>
static PFN_vkGetInstanceProcAddr gipa;
static PFN_vkGetDeviceProcAddr gdpa;
static VkInstance instance;
static VkDevice device;
static VkPhysicalDevice gpu;
static VkPhysicalDeviceMemoryProperties memory;
#define I(n) ((PFN_##n)gipa(instance,#n))
#define D(n) ((PFN_##n)gdpa(device,#n))
#define OK(x) do{VkResult r_=(x);if(r_){fprintf(stderr,"%s: %d (line %d)\n",#x,(int)r_,__LINE__);exit(2);}}while(0)
static void fail(const char *what){fprintf(stderr,"cannot replay: %s\n",what);exit(3);}
static VkDeviceMemory backing(VkMemoryRequirements r,VkMemoryPropertyFlags want){
    for(uint32_t i=0;i<memory.memoryTypeCount;i++)if((r.memoryTypeBits&(1u<<i))&&(memory.memoryTypes[i].propertyFlags&want)==want){
        VkMemoryAllocateInfo a={VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,nullptr,r.size,i};
        VkDeviceMemory m;OK(D(vkAllocateMemory)(device,&a,nullptr,&m));return m;
    }
    fail("no memory type");return VK_NULL_HANDLE;
}
static VkBuffer makeBuffer(uint64_t size,VkBufferUsageFlags usage,bool visible,void **mapped=nullptr){
    VkBufferCreateInfo c={VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    c.size=size?size:16;c.usage=usage;
    VkBuffer b;OK(D(vkCreateBuffer)(device,&c,nullptr,&b));
    VkMemoryRequirements r;D(vkGetBufferMemoryRequirements)(device,b,&r);
    auto m=backing(r,visible?VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT:VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    OK(D(vkBindBufferMemory)(device,b,m,0));
    if(mapped)OK(D(vkMapMemory)(device,m,0,VK_WHOLE_SIZE,0,mapped));
    return b;
}
static VkImage makeImage(VkFormat f,uint32_t w,uint32_t h,VkImageUsageFlags usage,VkImageCreateFlags flags,uint32_t levels=1){
    VkImageCreateInfo c={VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    c.flags=flags;c.imageType=VK_IMAGE_TYPE_2D;c.format=f;c.extent={w,h,1};c.mipLevels=levels;c.arrayLayers=1;
    c.samples=VK_SAMPLE_COUNT_1_BIT;c.tiling=VK_IMAGE_TILING_OPTIMAL;c.usage=usage;
    VkImage i;OK(D(vkCreateImage)(device,&c,nullptr,&i));
    VkMemoryRequirements r;D(vkGetImageMemoryRequirements)(device,i,&r);
    OK(D(vkBindImageMemory)(device,i,backing(r,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),0));
    return i;
}
static uint32_t bytesOf(uint32_t f){
    switch(f){
        case 9:return 1;case 16:case 4:case 5:case 76:return 2;
        case 37:case 38:case 43:case 44:case 45:case 50:case 64:case 83:case 100:return 4;
        case 97:return 8;case 109:return 16;default:return 0;
    }
}
static void move(VkCommandBuffer c,VkImage i,VkImageAspectFlags aspect,VkImageLayout from,VkImageLayout to){
    VkImageMemoryBarrier b={VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask=b.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;b.oldLayout=from;b.newLayout=to;
    b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;b.image=i;b.subresourceRange={aspect,0,VK_REMAINING_MIP_LEVELS,0,1};
    D(vkCmdPipelineBarrier)(c,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,1,&b);
}
static VkComponentMapping mapping(uint32_t s){
    return {(VkComponentSwizzle)(s&255),(VkComponentSwizzle)(s>>8&255),(VkComponentSwizzle)(s>>16&255),(VkComponentSwizzle)(s>>24)};
}
template<class T> static const T *take(const uint8_t *&at,uint32_t n){auto *p=(const T*)at;at+=(size_t)n*sizeof(T);return p;}
int main(int argc,char **argv){
    if(argc!=5&&argc!=6){fprintf(stderr,"usage: pass-replay PASS.bin LOADER.dylib ICD.json OUT-PREFIX [RUNS]\n");return 1;}
    const int runs=argc==6?std::max(1,atoi(argv[5])):40;
    auto clock=[]{return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();};
    FILE *in=fopen(argv[1],"rb");
    if(!in)fail("no such file");
    fseek(in,0,SEEK_END);long length=ftell(in);fseek(in,0,SEEK_SET);
    std::vector<uint8_t> file((size_t)length);
    if(fread(file.data(),1,file.size(),in)!=file.size())fail("short read");
    fclose(in);
    auto &h=*(const HrpHeader*)file.data();
    if(file.size()<sizeof h||h.magic!=HRP_MAGIC||h.size+h.bytes!=file.size())fail("not a pass file of this version");
    const uint8_t *at=file.data()+sizeof h;
    auto *shaders=take<HrpShader>(at,h.shaders);auto *setLayouts=take<HrpSetLayout>(at,h.setLayouts);
    auto *pipeLayouts=take<HrpPipeLayout>(at,h.pipeLayouts);auto *pipelines=take<HrpPipeline>(at,h.pipelines);
    auto *buffers=take<HrpBuffer>(at,h.buffers);auto *images=take<HrpImage>(at,h.images);
    auto *conversions=take<HrpConversion>(at,h.conversions);auto *samplers=take<HrpSampler>(at,h.samplers);
    auto *sets=take<HrpSet>(at,h.sets);auto *entries=take<HrpEntry>(at,h.entries);auto *draws=take<HrpDraw>(at,h.draws);
    const uint8_t *data=file.data()+h.size;
    if(at!=data)fail("records do not add up");
    const uint32_t W=h.width,H=h.height;
    const bool loaded=h.before!=~0ull;
    printf("pass %u: %ux%u, %u draws, %u pipelines, %u shaders, %u sets, %u buffers, %u images; colour %s, depth format %u%s%s\n",h.number,W,H,
           h.draws,h.pipelines,h.shaders,h.sets,h.buffers,h.images,loaded?"loaded":"cleared",h.depthFormat,
           h.flags&HRP_MIPPED?"; some images are viewed from a smaller level, and only that one was kept":"",h.flags&HRP_DEPTH_LOADED?"; depth was loaded, not kept":"");

    setenv("VK_DRIVER_FILES",argv[3],1);setenv("VK_ICD_FILENAMES",argv[3],1);
    void *loader=dlopen(argv[2],RTLD_NOW);
    if(!loader)fail(dlerror());
    gipa=(PFN_vkGetInstanceProcAddr)dlsym(loader,"vkGetInstanceProcAddr");
    if(!gipa)fail("no vkGetInstanceProcAddr");
    uint32_t n=0;
    I(vkEnumerateInstanceExtensionProperties)(nullptr,&n,nullptr);
    std::vector<VkExtensionProperties> have(n);
    I(vkEnumerateInstanceExtensionProperties)(nullptr,&n,have.data());
    std::vector<const char*> wanted;
    VkInstanceCreateInfo ic={VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    for(auto &e:have)if(!strcmp(e.extensionName,"VK_KHR_portability_enumeration")){wanted.push_back("VK_KHR_portability_enumeration");ic.flags|=VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;}
    VkApplicationInfo app={VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion=VK_API_VERSION_1_2;
    ic.pApplicationInfo=&app;ic.enabledExtensionCount=(uint32_t)wanted.size();ic.ppEnabledExtensionNames=wanted.data();
    OK(I(vkCreateInstance)(&ic,nullptr,&instance));
    n=1;I(vkEnumeratePhysicalDevices)(instance,&n,&gpu);
    if(!gpu)fail("no device");
    VkPhysicalDeviceProperties props;I(vkGetPhysicalDeviceProperties)(gpu,&props);
    I(vkGetPhysicalDeviceMemoryProperties)(gpu,&memory);
    printf("driver: %s (Vulkan %u.%u.%u)\n",props.deviceName,VK_VERSION_MAJOR(props.apiVersion),VK_VERSION_MINOR(props.apiVersion),VK_VERSION_PATCH(props.apiVersion));
    VkPhysicalDeviceVulkan12Features f12={VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceVulkan11Features f11={VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES,&f12};
    VkPhysicalDeviceFeatures2 features={VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,&f11};
    I(vkGetPhysicalDeviceFeatures2)(gpu,&features);
    n=0;I(vkEnumerateDeviceExtensionProperties)(gpu,nullptr,&n,nullptr);
    have.resize(n);I(vkEnumerateDeviceExtensionProperties)(gpu,nullptr,&n,have.data());
    wanted.clear();
    for(auto &e:have)if(!strcmp(e.extensionName,"VK_KHR_portability_subset"))wanted.push_back("VK_KHR_portability_subset");
    float priority=1;
    VkDeviceQueueCreateInfo qc={VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,nullptr,0,0,1,&priority};
    VkDeviceCreateInfo dc={VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,&features};
    dc.queueCreateInfoCount=1;dc.pQueueCreateInfos=&qc;dc.enabledExtensionCount=(uint32_t)wanted.size();dc.ppEnabledExtensionNames=wanted.data();
    OK(I(vkCreateDevice)(gpu,&dc,nullptr,&device));
    gdpa=I(vkGetDeviceProcAddr);
    VkQueue queue;D(vkGetDeviceQueue)(device,0,0,&queue);
    VkCommandPoolCreateInfo pc={VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,nullptr,VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT};
    VkCommandPool pool;OK(D(vkCreateCommandPool)(device,&pc,nullptr,&pool));
    VkCommandBufferAllocateInfo ca={VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,nullptr,pool,VK_COMMAND_BUFFER_LEVEL_PRIMARY,1};
    VkCommandBuffer c;OK(D(vkAllocateCommandBuffers)(device,&ca,&c));
    VkCommandBufferBeginInfo cb={VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    OK(D(vkBeginCommandBuffer)(c,&cb));

    // Everything the pass read, in one buffer, to copy from.
    void *mapped=nullptr;
    VkBuffer source=makeBuffer(h.bytes,VK_BUFFER_USAGE_TRANSFER_SRC_BIT,true,&mapped);
    memcpy(mapped,data,h.bytes);
    std::map<uint64_t,VkBuffer> buffer;
    for(uint32_t i=0;i<h.buffers;i++){
        auto &b=buffers[i];
        buffer[b.id]=makeBuffer(b.size,VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT|VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT|
                                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT,false);
        VkBufferCopy r={b.at,0,b.size};
        D(vkCmdCopyBuffer)(c,source,buffer[b.id],1,&r);
    }
    const VkFormat twoPlanes=VK_FORMAT_G8_B8R8_2PLANE_420_UNORM;
    std::map<uint64_t,VkImage> image;
    std::map<uint64_t,const HrpImage*> imageInfo;
    for(uint32_t i=0;i<h.images;i++){
        auto &p=images[i];
        VkFormatProperties fp;I(vkGetPhysicalDeviceFormatProperties)(gpu,(VkFormat)p.format,&fp);
        if(!(fp.optimalTilingFeatures&VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT)){fprintf(stderr,"format %u cannot be sampled on this driver\n",p.format);exit(3);}
        const bool planes=(VkFormat)p.format==twoPlanes;
        image[p.id]=makeImage((VkFormat)p.format,p.w,p.h,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT,planes?0:VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT,p.levels);
        imageInfo[p.id]=&p;
        move(c,image[p.id],VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy r[2]{};
        r[0].bufferOffset=p.at;r[0].imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};r[0].imageExtent={p.w,p.h,1};
        if(planes){
            r[0].imageSubresource.aspectMask=VK_IMAGE_ASPECT_PLANE_0_BIT;
            r[1]=r[0];r[1].bufferOffset=p.at+(uint64_t)p.w*p.h;r[1].imageSubresource.aspectMask=VK_IMAGE_ASPECT_PLANE_1_BIT;r[1].imageExtent={(p.w+1)/2,(p.h+1)/2,1};
        }
        D(vkCmdCopyBufferToImage)(c,source,image[p.id],VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,planes?2:1,r);
        uint64_t place=p.at+(uint64_t)p.w*p.h*bytesOf(p.format);
        for(uint32_t l=1;l<p.levels;l++){
            uint32_t w=(p.w>>l)?(p.w>>l):1,hh=(p.h>>l)?(p.h>>l):1;
            VkBufferImageCopy small{};
            small.bufferOffset=place;small.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,l,0,1};small.imageExtent={w,hh,1};
            D(vkCmdCopyBufferToImage)(c,source,image[p.id],VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&small);
            place+=(uint64_t)w*hh*bytesOf(p.format);
        }
        move(c,image[p.id],VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    std::vector<VkSamplerYcbcrConversion> conversion(h.conversions);
    for(uint32_t i=0;i<h.conversions;i++){
        auto &v=conversions[i];
        VkSamplerYcbcrConversionCreateInfo ci={VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_CREATE_INFO};
        ci.format=(VkFormat)v.format;ci.ycbcrModel=(VkSamplerYcbcrModelConversion)v.model;ci.ycbcrRange=(VkSamplerYcbcrRange)v.range;
        ci.components=mapping(v.swizzle);ci.xChromaOffset=(VkChromaLocation)v.xOffset;ci.yChromaOffset=(VkChromaLocation)v.yOffset;
        ci.chromaFilter=(VkFilter)v.filter;ci.forceExplicitReconstruction=v.forceExplicit;
        OK(D(vkCreateSamplerYcbcrConversion)(device,&ci,nullptr,&conversion[i]));
    }
    std::map<uint64_t,VkSampler> sampler;
    std::map<uint64_t,uint32_t> samplerConversion;
    for(uint32_t i=0;i<h.samplers;i++){
        auto &s=samplers[i];
        VkSamplerYcbcrConversionInfo link={VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_INFO};
        VkSamplerCreateInfo ci={VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        if(s.conversion){link.conversion=conversion[s.conversion-1];ci.pNext=&link;}
        ci.magFilter=(VkFilter)s.mag;ci.minFilter=(VkFilter)s.min;ci.mipmapMode=(VkSamplerMipmapMode)s.mip;
        ci.addressModeU=(VkSamplerAddressMode)s.u;ci.addressModeV=(VkSamplerAddressMode)s.v;ci.addressModeW=(VkSamplerAddressMode)s.w;
        ci.mipLodBias=s.bias;ci.anisotropyEnable=s.anisotropy&&features.features.samplerAnisotropy;ci.maxAnisotropy=s.maxAnisotropy;
        ci.compareEnable=s.compare;ci.compareOp=(VkCompareOp)s.compareOp;ci.minLod=s.minLod;ci.maxLod=s.maxLod;
        ci.borderColor=(VkBorderColor)s.border;ci.unnormalizedCoordinates=s.unnormalized;
        OK(D(vkCreateSampler)(device,&ci,nullptr,&sampler[s.id]));
        samplerConversion[s.id]=s.conversion;
    }
    std::map<uint64_t,VkDescriptorSetLayout> setLayout;
    std::map<uint64_t,const HrpSetLayout*> setLayoutInfo;
    for(uint32_t i=0;i<h.setLayouts;i++){
        auto &l=setLayouts[i];
        std::vector<VkDescriptorSetLayoutBinding> b(l.n);
        std::vector<VkDescriptorBindingFlags> flags(l.n);
        std::vector<std::vector<VkSampler>> fixed(l.n);
        for(uint32_t k=0;k<l.n;k++){
            b[k]={l.b[k].binding,(VkDescriptorType)l.b[k].type,l.b[k].count,l.b[k].stages,nullptr};
            if(l.b[k].immutable){fixed[k].assign(l.b[k].count,sampler[l.b[k].immutable]);b[k].pImmutableSamplers=fixed[k].data();}
            // Lists of pictures are filled only as far as they are used.
            flags[k]=l.b[k].count>1&&f12.descriptorBindingPartiallyBound?VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT:0;
        }
        VkDescriptorSetLayoutBindingFlagsCreateInfo bf={VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO,nullptr,l.n,flags.data()};
        VkDescriptorSetLayoutCreateInfo ci={VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,&bf,0,l.n,b.data()};
        OK(D(vkCreateDescriptorSetLayout)(device,&ci,nullptr,&setLayout[l.id]));
        setLayoutInfo[l.id]=&l;
    }
    std::map<uint64_t,VkPipelineLayout> pipeLayout;
    std::map<uint64_t,const HrpPipeLayout*> pipeLayoutInfo;
    for(uint32_t i=0;i<h.pipeLayouts;i++){
        auto &l=pipeLayouts[i];
        std::vector<VkDescriptorSetLayout> s;
        for(uint32_t k=0;k<l.sets;k++){if(!setLayout.count(l.set[k]))fail("a pipeline layout names a set layout that was not kept");s.push_back(setLayout[l.set[k]]);}
        std::vector<VkPushConstantRange> ranges;
        for(uint32_t k=0;k<l.ranges;k++)ranges.push_back({l.push[k].stages,l.push[k].offset,l.push[k].size});
        VkPipelineLayoutCreateInfo ci={VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,nullptr,0,(uint32_t)s.size(),s.data(),(uint32_t)ranges.size(),ranges.data()};
        OK(D(vkCreatePipelineLayout)(device,&ci,nullptr,&pipeLayout[l.id]));
        pipeLayoutInfo[l.id]=&l;
    }

    // The target, and a pass around it like the guest's.
    VkFormat depthFormat=(VkFormat)h.depthFormat;
    if(depthFormat){
        VkFormatProperties fp;I(vkGetPhysicalDeviceFormatProperties)(gpu,depthFormat,&fp);
        if(!(fp.optimalTilingFeatures&VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)){
            printf("depth format %u is not offered here; using %u\n",h.depthFormat,(unsigned)VK_FORMAT_D32_SFLOAT_S8_UINT);
            depthFormat=VK_FORMAT_D32_SFLOAT_S8_UINT;
        }
    }
    const VkImageLayout colorLayout=h.inputs?VK_IMAGE_LAYOUT_GENERAL:VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkImage color=makeImage(VK_FORMAT_R8G8B8A8_UNORM,W,H,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|
                            VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT,0);
    VkImageViewCreateInfo vc={VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vc.image=color;vc.viewType=VK_IMAGE_VIEW_TYPE_2D;vc.format=VK_FORMAT_R8G8B8A8_UNORM;vc.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    VkImageView views[2]{};
    OK(D(vkCreateImageView)(device,&vc,nullptr,&views[0]));
    move(c,color,VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if(loaded){
        VkBufferImageCopy r{};
        r.bufferOffset=h.before;r.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};r.imageExtent={W,H,1};
        D(vkCmdCopyBufferToImage)(c,source,color,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&r);
    }
    move(c,color,VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,colorLayout);
    VkAttachmentDescription attachments[2]{};
    attachments[0]={0,VK_FORMAT_R8G8B8A8_UNORM,VK_SAMPLE_COUNT_1_BIT,loaded?VK_ATTACHMENT_LOAD_OP_LOAD:(VkAttachmentLoadOp)h.colorLoad,VK_ATTACHMENT_STORE_OP_STORE,
                    VK_ATTACHMENT_LOAD_OP_DONT_CARE,VK_ATTACHMENT_STORE_OP_DONT_CARE,colorLayout,colorLayout};
    VkAttachmentReference colorRef={0,colorLayout},depthRef={1,VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;sub.colorAttachmentCount=1;sub.pColorAttachments=&colorRef;
    if(h.inputs){sub.inputAttachmentCount=1;sub.pInputAttachments=&colorRef;}
    if(depthFormat){
        VkImage depth=makeImage(depthFormat,W,H,VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,0);
        vc.image=depth;vc.format=depthFormat;vc.subresourceRange.aspectMask=VK_IMAGE_ASPECT_DEPTH_BIT|VK_IMAGE_ASPECT_STENCIL_BIT;
        OK(D(vkCreateImageView)(device,&vc,nullptr,&views[1]));
        // What depth held before a pass that loads it was not kept: such a pass starts from the cleared value here.
        attachments[1]={0,depthFormat,VK_SAMPLE_COUNT_1_BIT,VK_ATTACHMENT_LOAD_OP_CLEAR,VK_ATTACHMENT_STORE_OP_DONT_CARE,VK_ATTACHMENT_LOAD_OP_CLEAR,
                        VK_ATTACHMENT_STORE_OP_DONT_CARE,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        sub.pDepthStencilAttachment=&depthRef;
    }
    VkSubpassDependency self={0,0,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                              VK_ACCESS_INPUT_ATTACHMENT_READ_BIT,VK_DEPENDENCY_BY_REGION_BIT};
    VkRenderPassCreateInfo rc={VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,nullptr,0,depthFormat?2u:1u,attachments,1,&sub,h.inputs?1u:0u,&self};
    VkRenderPass pass;OK(D(vkCreateRenderPass)(device,&rc,nullptr,&pass));
    VkFramebufferCreateInfo fc={VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,nullptr,0,pass,depthFormat?2u:1u,views,W,H,1};
    VkFramebuffer frame;OK(D(vkCreateFramebuffer)(device,&fc,nullptr,&frame));

    std::map<uint32_t,VkShaderModule> module;
    for(uint32_t i=0;i<h.shaders;i++){
        // The renderer's shaders carry "ArrayStride 0" decorations that Mesa refuses. The guest's driver layer takes
        // them out before the software driver sees the code (bridge/spirv.hpp); so does this.
        HrShaderCode fixed((const uint32_t*)(data+shaders[i].at),shaders[i].bytes);
        VkShaderModuleCreateInfo ci={VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,nullptr,0,shaders[i].bytes,(const uint32_t*)(data+shaders[i].at)};
        if(fixed.words){ci.codeSize=fixed.count*4;ci.pCode=fixed.words;}
        OK(D(vkCreateShaderModule)(device,&ci,nullptr,&module[shaders[i].key]));
    }
    std::map<uint64_t,VkPipeline> pipeline;
    std::map<uint64_t,const HrpPipeline*> pipelineInfo;
    const double pipelinesFrom=clock();
    for(uint32_t i=0;i<h.pipelines;i++){
        auto &p=pipelines[i];
        VkSpecializationInfo spec[2]{};
        std::vector<VkSpecializationMapEntry> map[2];
        VkPipelineShaderStageCreateInfo stages[2]{};
        for(int k=0;k<2;k++){
            for(uint32_t e=0;e<p.spec[k].n;e++)map[k].push_back({p.spec[k].e[e].id,p.spec[k].e[e].offset,p.spec[k].e[e].size});
            spec[k]={(uint32_t)map[k].size(),map[k].data(),p.spec[k].bytes,p.spec[k].data};
            stages[k]={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,k?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT,
                       module[k?p.fs:p.vs],p.entry[k],p.spec[k].n?&spec[k]:nullptr};
        }
        std::vector<VkVertexInputBindingDescription> vb;
        std::vector<VkVertexInputAttributeDescription> va;
        for(uint32_t k=0;k<p.bindings;k++)vb.push_back({p.bind[k].binding,p.bind[k].stride,(VkVertexInputRate)p.bind[k].rate});
        for(uint32_t k=0;k<p.attributes;k++)va.push_back({p.attr[k].location,p.attr[k].binding,(VkFormat)p.attr[k].format,p.attr[k].offset});
        VkPipelineVertexInputStateCreateInfo vi={VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,nullptr,0,(uint32_t)vb.size(),vb.data(),(uint32_t)va.size(),va.data()};
        VkPipelineInputAssemblyStateCreateInfo ia={VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,nullptr,0,(VkPrimitiveTopology)p.topology,p.restart};
        VkPipelineViewportStateCreateInfo vp={VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,nullptr,0,1,nullptr,1,nullptr};
        VkPipelineRasterizationStateCreateInfo rs={VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.depthClampEnable=p.depthClamp&&features.features.depthClamp;rs.polygonMode=(VkPolygonMode)p.polygon;rs.cullMode=p.cull;rs.frontFace=(VkFrontFace)p.front;
        rs.depthBiasEnable=p.depthBias;rs.depthBiasConstantFactor=p.bias[0];rs.depthBiasClamp=p.bias[1];rs.depthBiasSlopeFactor=p.bias[2];rs.lineWidth=1;
        VkPipelineMultisampleStateCreateInfo ms={VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo ds={VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        ds.depthTestEnable=p.depthTest;ds.depthWriteEnable=p.depthWrite;ds.depthCompareOp=(VkCompareOp)p.depthOp;ds.stencilTestEnable=p.stencilTest;ds.maxDepthBounds=1;
        VkStencilOpState *side[2]={&ds.front,&ds.back};
        for(int k=0;k<2;k++){
            auto &s=p.stencil[k];
            *side[k]={(VkStencilOp)s[0],(VkStencilOp)s[1],(VkStencilOp)s[2],(VkCompareOp)s[3],s[4],s[5],s[6]};
        }
        VkPipelineColorBlendAttachmentState ba={p.blend[0].enable,(VkBlendFactor)p.blend[0].srcColor,(VkBlendFactor)p.blend[0].dstColor,(VkBlendOp)p.blend[0].opColor,
            (VkBlendFactor)p.blend[0].srcAlpha,(VkBlendFactor)p.blend[0].dstAlpha,(VkBlendOp)p.blend[0].opAlpha,p.blend[0].mask};
        VkPipelineColorBlendStateCreateInfo bs={VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,nullptr,0,VK_FALSE,VK_LOGIC_OP_COPY,1,&ba};
        memcpy(bs.blendConstants,p.blendConstants,16);
        VkDynamicState dynamic[2]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dy={VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,nullptr,0,2,dynamic};
        VkGraphicsPipelineCreateInfo ci={VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        ci.stageCount=2;ci.pStages=stages;ci.pVertexInputState=&vi;ci.pInputAssemblyState=&ia;ci.pViewportState=&vp;ci.pRasterizationState=&rs;
        ci.pMultisampleState=&ms;ci.pDepthStencilState=depthFormat?&ds:nullptr;ci.pColorBlendState=&bs;ci.pDynamicState=&dy;
        if(!pipeLayout.count(p.layout))fail("a pipeline names a layout that was not kept");
        ci.layout=pipeLayout[p.layout];ci.renderPass=pass;
        VkResult made=D(vkCreateGraphicsPipelines)(device,VK_NULL_HANDLE,1,&ci,nullptr,&pipeline[p.id]);
        if(made){fprintf(stderr,"pipeline %u (shaders %08x %08x) was refused: %d\n",i,p.vs,p.fs,(int)made);exit(4);}
        pipelineInfo[p.id]=&p;
    }
    const double pipelinesTook=clock()-pipelinesFrom;

    std::map<int,uint32_t> perType;
    for(uint32_t i=0;i<h.setLayouts;i++)for(uint32_t k=0;k<setLayouts[i].n;k++)perType[(int)setLayouts[i].b[k].type]+=setLayouts[i].b[k].count*(h.sets+1);
    std::vector<VkDescriptorPoolSize> sizes;
    for(auto &t:perType)sizes.push_back({(VkDescriptorType)t.first,t.second});
    VkDescriptorPoolCreateInfo dp={VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,nullptr,0,h.sets+1,(uint32_t)sizes.size(),sizes.data()};
    VkDescriptorPool descriptors=VK_NULL_HANDLE;
    if(h.sets)OK(D(vkCreateDescriptorPool)(device,&dp,nullptr,&descriptors));
    std::map<std::tuple<uint64_t,uint32_t,uint32_t,uint32_t>,VkImageView> pictureView;
    std::vector<VkDescriptorSet> set(h.sets);
    for(uint32_t i=0;i<h.sets;i++){
        auto &s=sets[i];
        if(!setLayout.count(s.layout))fail("a set names a layout that was not kept");
        VkDescriptorSetAllocateInfo ai={VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,nullptr,descriptors,1,&setLayout[s.layout]};
        OK(D(vkAllocateDescriptorSets)(device,&ai,&set[i]));
        for(uint32_t k=0;k<s.n;k++){
            auto &e=entries[s.first+k];
            VkWriteDescriptorSet w={VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,nullptr,set[i],e.binding,e.element,1,(VkDescriptorType)e.type};
            VkDescriptorBufferInfo bi{};VkDescriptorImageInfo ii{};
            if(e.type>=6&&e.type<=9){
                if(!e.a)continue;
                bi={buffer[e.a],e.offset,e.range};w.pBufferInfo=&bi;
            }else if(e.type==10){
                ii={VK_NULL_HANDLE,views[0],VK_IMAGE_LAYOUT_GENERAL};w.pImageInfo=&ii;
            }else {
                uint32_t conv=0;
                // A sampler fixed in the layout decides the colour conversion; so does one given with the picture.
                for(uint32_t b=0;b<setLayoutInfo[s.layout]->n;b++){
                    auto &lb=setLayoutInfo[s.layout]->b[b];
                    if(lb.binding==e.binding&&lb.immutable)conv=samplerConversion[lb.immutable];
                }
                if(e.b&&samplerConversion.count(e.b)&&samplerConversion[e.b])conv=samplerConversion[e.b];
                if(e.a){
                    if(!image.count(e.a))fail("a set names a picture that was not kept");
                    auto *info=imageInfo[e.a];
                    const bool planes=(VkFormat)info->format==twoPlanes;
                    uint32_t format=planes||!e.format?info->format:e.format;
                    auto key=std::make_tuple(e.a,format,e.swizzle,conv);
                    if(!pictureView.count(key)){
                        VkSamplerYcbcrConversionInfo link={VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_INFO};
                        VkImageViewCreateInfo pv={VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
                        if(conv){link.conversion=conversion[conv-1];pv.pNext=&link;}
                        pv.image=image[e.a];pv.viewType=VK_IMAGE_VIEW_TYPE_2D;pv.format=(VkFormat)format;pv.components=conv?VkComponentMapping{}:mapping(e.swizzle);
                        pv.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,VK_REMAINING_MIP_LEVELS,0,1};
                        OK(D(vkCreateImageView)(device,&pv,nullptr,&pictureView[key]));
                    }
                    ii.imageView=pictureView[key];ii.imageLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                }else if(e.type!=0)continue;
                if(e.b){if(!sampler.count(e.b))fail("a set names a sampler that was not kept");ii.sampler=sampler[e.b];}
                w.pImageInfo=&ii;
            }
            D(vkUpdateDescriptorSets)(device,1,&w,0,nullptr);
        }
    }

    VkClearValue clears[2]{};
    memcpy(clears[0].color.float32,h.clearColor,16);
    clears[1].depthStencil={h.clearDepth,h.clearStencil};
    VkRenderPassBeginInfo begin={VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,nullptr,pass,frame,{{(int32_t)h.area[0],(int32_t)h.area[1]},{h.area[2],h.area[3]}},2,clears};
    // Everything is in place: hand over the copies, then draw the pass by itself.
    VkSubmitInfo si={VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount=1;si.pCommandBuffers=&c;
    auto run=[&]{OK(D(vkEndCommandBuffer)(c));OK(D(vkQueueSubmit)(queue,1,&si,VK_NULL_HANDLE));OK(D(vkQueueWaitIdle)(queue));};
    run();
    std::vector<double> recording,running;
    uint32_t drawn=0,cleared=0;
    for(int turn=0;turn<runs;turn++){
        if(turn&&loaded){ // the same starting picture every time
            OK(D(vkBeginCommandBuffer)(c,&cb));
            move(c,color,VK_IMAGE_ASPECT_COLOR_BIT,colorLayout,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkBufferImageCopy r{};
            r.bufferOffset=h.before;r.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};r.imageExtent={W,H,1};
            D(vkCmdCopyBufferToImage)(c,source,color,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&r);
            move(c,color,VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,colorLayout);
            run();
        }
        drawn=cleared=0;
        const double t0=clock();
        OK(D(vkBeginCommandBuffer)(c,&cb));
        D(vkCmdBeginRenderPass)(c,&begin,VK_SUBPASS_CONTENTS_INLINE);
        for(uint32_t i=0;i<h.draws;i++){
            auto &d=draws[i];
            if(d.kind==2){
                VkClearAttachment a{};
                a.aspectMask=d.aspect;
                if(d.aspect&VK_IMAGE_ASPECT_COLOR_BIT)memcpy(a.clearValue.color.float32,d.clear,16);
                else a.clearValue.depthStencil={d.clear[0],(uint32_t)d.clear[1]};
                if(!(d.aspect&VK_IMAGE_ASPECT_COLOR_BIT)&&!depthFormat)continue;
                VkClearRect r={{{d.scissor[0],d.scissor[1]},{(uint32_t)d.scissor[2],(uint32_t)d.scissor[3]}},0,1};
                D(vkCmdClearAttachments)(c,1,&a,1,&r);cleared++;
                continue;
            }
            auto *p=pipelineInfo[d.pipeline];auto *l=pipeLayoutInfo[p->layout];
            D(vkCmdBindPipeline)(c,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline[d.pipeline]);
            VkViewport vp={d.viewport[0],d.viewport[1],d.viewport[2],d.viewport[3],d.viewport[4],d.viewport[5]};
            VkRect2D sc={{d.scissor[0],d.scissor[1]},{(uint32_t)d.scissor[2],(uint32_t)d.scissor[3]}};
            D(vkCmdSetViewport)(c,0,1,&vp);D(vkCmdSetScissor)(c,0,1,&sc);
            for(uint32_t k=0;k<p->bindings;k++){
                uint32_t b=p->bind[k].binding;
                D(vkCmdBindVertexBuffers)(c,b,1,&buffer[d.vertex[b]],&d.vertexAt[b]);
            }
            if(d.kind==1)D(vkCmdBindIndexBuffer)(c,buffer[d.index],d.indexAt,(VkIndexType)d.indexType);
            for(uint32_t k=0;k<l->sets&&k<8;k++)if(d.set[k])
                D(vkCmdBindDescriptorSets)(c,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeLayout[p->layout],k,1,&set[d.set[k]-1],d.dynamics[k]<4?d.dynamics[k]:4,d.dynamic[k]);
            for(uint32_t k=0;k<l->ranges;k++)if(l->push[k].offset+l->push[k].size<=256)
                D(vkCmdPushConstants)(c,pipeLayout[p->layout],l->push[k].stages,l->push[k].offset,l->push[k].size,d.push+l->push[k].offset);
            if(d.kind==1)D(vkCmdDrawIndexed)(c,d.count,d.instances,d.first,d.vertexOffset,d.firstInstance);
            else D(vkCmdDraw)(c,d.count,d.instances,d.first,d.firstInstance);
            drawn++;
        }
        D(vkCmdEndRenderPass)(c);
        OK(D(vkEndCommandBuffer)(c));
        const double t1=clock();
        OK(D(vkQueueSubmit)(queue,1,&si,VK_NULL_HANDLE));
        OK(D(vkQueueWaitIdle)(queue));
        recording.push_back(t1-t0);running.push_back(clock()-t1);
    }
    void *result=nullptr;
    VkBuffer back=makeBuffer(4ull*W*H,VK_BUFFER_USAGE_TRANSFER_DST_BIT,true,&result);
    OK(D(vkBeginCommandBuffer)(c,&cb));
    move(c,color,VK_IMAGE_ASPECT_COLOR_BIT,colorLayout,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy whole{};
    whole.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};whole.imageExtent={W,H,1};
    D(vkCmdCopyImageToBuffer)(c,color,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,back,1,&whole);
    run();
    printf("replayed %u draws and %u clears\n",drawn,cleared);
    {
        // The first runs carry one-off work (shaders made ready on first use); they are told apart from the rest.
        auto middle=[](std::vector<double> v,double part){std::sort(v.begin(),v.end());return v[(size_t)(part*(v.size()-1))];};
        std::vector<double> later(running.begin()+(running.size()>8?4:0),running.end()),whole;
        for(size_t k=running.size()>8?4:0;k<running.size();k++)whole.push_back(recording[k]+running[k]);
        printf("timing: %u pipelines made in %.1f ms; first run %.2f ms; then over %zu runs: recording %.3f ms, running %.3f ms (95th %.3f), both %.3f ms (95th %.3f)\n",
               h.pipelines,pipelinesTook,recording[0]+running[0],later.size(),middle(std::vector<double>(recording.begin()+(recording.size()>8?4:0),recording.end()),.5),
               middle(later,.5),middle(later,.95),middle(whole,.5),middle(whole,.95));
    }
    const uint8_t *guest=data+h.after,*mine=(const uint8_t*)result,*before=loaded?data+h.before:nullptr;
    uint64_t pixels=(uint64_t)W*H,differ=0,over2=0,over8=0,over32=0,total=0,changed=0,peak=0;
    std::vector<uint8_t> diff(pixels*4);
    for(uint64_t i=0;i<pixels;i++){
        unsigned worst=0;
        for(int k=0;k<4;k++){
            unsigned d=(unsigned)abs((int)guest[4*i+k]-(int)mine[4*i+k]);
            if(d>worst)worst=d;
            total+=d;diff[4*i+k]=k==3?255:(uint8_t)(d*8>255?255:d*8);
        }
        differ+=worst>0;over2+=worst>2;over8+=worst>8;over32+=worst>32;
        if(worst>peak)peak=worst;
        if(before)changed+=memcmp(before+4*i,guest+4*i,4)!=0;
    }
    if(before)printf("the pass itself changed %llu of %llu pixels (%.1f%%)\n",(unsigned long long)changed,(unsigned long long)pixels,100.0*changed/pixels);
    printf("compared with the guest: %llu pixels differ at all (%.3f%%), %llu by more than 2 (%.3f%%), %llu by more than 8 (%.3f%%), %llu by more than 32 (%.3f%%); largest %llu; mean %.4f per channel\n",
           (unsigned long long)differ,100.0*differ/pixels,(unsigned long long)over2,100.0*over2/pixels,(unsigned long long)over8,100.0*over8/pixels,
           (unsigned long long)over32,100.0*over32/pixels,(unsigned long long)peak,(double)total/(pixels*4));
    const char *names[3]={"guest","replay","diff"};
    const uint8_t *planes[3]={guest,mine,diff.data()};
    for(int k=0;k<3;k++){
        std::string path=std::string(argv[4])+"-"+names[k]+".rgba";
        FILE *out=fopen(path.c_str(),"wb");
        if(out){fwrite(planes[k],1,pixels*4,out);fclose(out);}
    }
    return 0;
}
