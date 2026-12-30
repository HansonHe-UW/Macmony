// HR_PASS_CAPTURE=1, a measurement: keep one whole render pass as the renderer asked for it, to draw it again
// on the Mac and compare (bridge/pass_format.h, tests/PassReplay.cpp).
// While it is on, this follows what shaders, layouts, pipelines, images, views, samplers, buffers and
// descriptor sets exist and what each command buffer has bound. When /data/log/hr-capture-N appears, the next
// large pass with one RGBA8 colour target is the N-th capture: its draws are noted as they are recorded, and
// commands added after it copy every buffer and image it read, and its result, into one staging buffer. Once
// the driver has run them, /data/log/hr-pass-N.bin is written. PASSCAP lines in /data/log/hr-capture.log say
// what was kept or why a pass was let go.
#pragma once
#include "pass_format.h"
#include <pthread.h>
namespace hrcap {
static int on(){static int v=-1;if(v<0)v=getenv("HR_PASS_CAPTURE")!=nullptr;return v;}
static void note(const char *fmt,...){
    char text[400],out[460];
    va_list args;va_start(args,fmt);vsnprintf(text,sizeof text,fmt,args);va_end(args);
    int n=snprintf(out,sizeof out,"PASSCAP %llu %s\n",(unsigned long long)(now()/1000),text);
    int log=open("/data/log/hr-capture.log",O_CREAT|O_APPEND|O_WRONLY|O_CLOEXEC,0600);
    if(log>=0){write(log,out,n);close(log);}
}
struct Code {u32 key,bytes;u32 *words;};
static Code codes[2048];
static u32 ncodes;
static Lock gate;
static vdraw::Map<VkShaderModule,u32> modules;
static u32 keep(const u32 *words,size_t bytes){
    u32 key=vdraw::hash(words,bytes);
    if(!key)key=1;
    gate.lock();
    u32 i=0;
    while(i<ncodes&&codes[i].key!=key)i++;
    if(i==ncodes&&ncodes<2048){
        auto *copy=(u32*)malloc(bytes);
        if(copy){memcpy(copy,words,bytes);codes[ncodes++]={key,(u32)bytes,copy};}
    }
    gate.unlock();
    return key;
}
static void shader(VkShaderModule m,const VkShaderModuleCreateInfo *c){
    if(!on()||!c->pCode||c->codeSize>(4u<<20))return;
    modules.put(m,keep(c->pCode,c->codeSize));
}
template<class K,class T> static void store(vdraw::Map<K,T*>& map,K key,T *value){
    if(auto old=map.read(key))free(old);
    map.put(key,value);
}
template<class K,class T> static void drop(vdraw::Map<K,T*>& map,K key){
    if(!on())return;
    if(auto old=map.read(key)){free(old);map.erase(key);}
}
static vdraw::Map<VkDescriptorSetLayout,HrpSetLayout*> setLayouts;
static void setLayout(VkDescriptorSetLayout l,const VkDescriptorSetLayoutCreateInfo *c){
    if(!on())return;
    auto *r=(HrpSetLayout*)calloc(1,sizeof(HrpSetLayout));
    if(!r)return;
    r->id=(u64)l;r->reserved=c->bindingCount>64;
    auto *flags=(const VkDescriptorSetLayoutBindingFlagsCreateInfo*)find(c->pNext,VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO);
    for(u32 i=0;i<c->bindingCount&&r->n<64;i++){
        auto &b=c->pBindings[i];auto &o=r->b[r->n++];
        o.binding=b.binding;o.type=b.descriptorType;o.count=b.descriptorCount;o.stages=b.stageFlags;
        o.flags=flags&&i<flags->bindingCount?flags->pBindingFlags[i]:0;
        o.immutable=b.pImmutableSamplers&&b.descriptorCount&&b.descriptorType<=1?(u64)b.pImmutableSamplers[0]:0;
    }
    store(setLayouts,l,r);
}
static vdraw::Map<VkPipelineLayout,HrpPipeLayout*> pipeLayouts;
static void pipeLayout(VkPipelineLayout l,const VkPipelineLayoutCreateInfo *c){
    if(!on())return;
    auto *r=(HrpPipeLayout*)calloc(1,sizeof(HrpPipeLayout));
    if(!r)return;
    r->id=(u64)l;r->sets=c->setLayoutCount;r->ranges=c->pushConstantRangeCount;
    for(u32 i=0;i<c->setLayoutCount&&i<8;i++)r->set[i]=(u64)c->pSetLayouts[i];
    for(u32 i=0;i<c->pushConstantRangeCount&&i<4;i++)
        r->push[i]={c->pPushConstantRanges[i].stageFlags,c->pPushConstantRanges[i].offset,c->pPushConstantRanges[i].size};
    store(pipeLayouts,l,r);
}
static vdraw::Map<VkPipeline,HrpPipeline*> pipes;
static void pipeline(VkPipeline p,const VkGraphicsPipelineCreateInfo& ci){
    if(!on())return;
    auto *r=(HrpPipeline*)calloc(1,sizeof(HrpPipeline));
    if(!r)return;
    r->id=(u64)p;r->layout=(u64)ci.layout;
    for(u32 i=0;i<ci.stageCount&&ci.pStages;i++){
        auto &s=ci.pStages[i];
        int at=s.stage==VK_SHADER_STAGE_VERTEX_BIT?0:s.stage==VK_SHADER_STAGE_FRAGMENT_BIT?1:-1;
        if(at<0){r->topology=~0u;continue;} // a stage this trial does not carry
        u32 key=modules.read(s.module);
        if(!s.module)if(auto *in=(const VkShaderModuleCreateInfo*)find(s.pNext,VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO))
            key=keep(in->pCode,in->codeSize);
        (at?r->fs:r->vs)=key;
        snprintf(r->entry[at],sizeof r->entry[at],"%s",s.pName?s.pName:"main");
        if(auto sp=s.pSpecializationInfo){
            auto &o=r->spec[at];
            o.n=sp->mapEntryCount;o.bytes=(u32)sp->dataSize;
            for(u32 k=0;k<sp->mapEntryCount&&k<16;k++)
                o.e[k]={sp->pMapEntries[k].constantID,sp->pMapEntries[k].offset,(u32)sp->pMapEntries[k].size};
            if(sp->pData)memcpy(o.data,sp->pData,sp->dataSize<sizeof o.data?sp->dataSize:sizeof o.data);
        }
    }
    if(r->topology!=~0u&&ci.pInputAssemblyState){r->topology=ci.pInputAssemblyState->topology;r->restart=ci.pInputAssemblyState->primitiveRestartEnable;}
    if(auto v=ci.pVertexInputState){
        r->bindings=v->vertexBindingDescriptionCount;r->attributes=v->vertexAttributeDescriptionCount;
        for(u32 i=0;i<r->bindings&&i<4;i++){auto &b=v->pVertexBindingDescriptions[i];r->bind[i]={b.binding,b.stride,(u32)b.inputRate};}
        for(u32 i=0;i<r->attributes&&i<8;i++){auto &a=v->pVertexAttributeDescriptions[i];r->attr[i]={a.location,a.binding,(u32)a.format,a.offset};}
    }
    if(auto s=ci.pRasterizationState){
        r->cull=s->cullMode;r->front=s->frontFace;r->polygon=s->polygonMode;r->depthClamp=s->depthClampEnable;r->depthBias=s->depthBiasEnable;
        r->bias[0]=s->depthBiasConstantFactor;r->bias[1]=s->depthBiasClamp;r->bias[2]=s->depthBiasSlopeFactor;
    }
    if(auto d=ci.pDepthStencilState){
        r->depthTest=d->depthTestEnable;r->depthWrite=d->depthWriteEnable;r->depthOp=d->depthCompareOp;r->stencilTest=d->stencilTestEnable;
        const VkStencilOpState *side[2]={&d->front,&d->back};
        for(int k=0;k<2;k++){
            auto &o=*side[k];
            u32 v[7]={(u32)o.failOp,(u32)o.passOp,(u32)o.depthFailOp,(u32)o.compareOp,o.compareMask,o.writeMask,o.reference};
            memcpy(r->stencil[k],v,sizeof v);
        }
    }
    if(auto b=ci.pColorBlendState){
        r->targets=b->attachmentCount;r->logic=b->logicOpEnable;memcpy(r->blendConstants,b->blendConstants,16);
        for(u32 i=0;i<b->attachmentCount&&i<2&&b->pAttachments;i++){
            auto &a=b->pAttachments[i];
            r->blend[i]={a.blendEnable,(u32)a.srcColorBlendFactor,(u32)a.dstColorBlendFactor,(u32)a.colorBlendOp,
                         (u32)a.srcAlphaBlendFactor,(u32)a.dstAlphaBlendFactor,(u32)a.alphaBlendOp,a.colorWriteMask};
        }
    }
    store(pipes,p,r);
}
struct PassInfo {u32 n,colors,inputs;int color,depth,input;VkAttachmentDescription a[4];};
static vdraw::Map<VkRenderPass,PassInfo*> passInfos;
static void pass(VkRenderPass p,const VkRenderPassCreateInfo *c){
    if(!on())return;
    auto *r=(PassInfo*)calloc(1,sizeof(PassInfo));
    if(!r)return;
    r->n=c->attachmentCount;r->color=r->depth=r->input=-1;
    for(u32 i=0;i<c->attachmentCount&&i<4;i++)r->a[i]=c->pAttachments[i];
    if(c->subpassCount==1){
        auto &s=c->pSubpasses[0];
        r->colors=s.colorAttachmentCount;r->inputs=s.inputAttachmentCount;
        if(s.colorAttachmentCount&&s.pColorAttachments[0].attachment<4)r->color=(int)s.pColorAttachments[0].attachment;
        if(s.pDepthStencilAttachment&&s.pDepthStencilAttachment->attachment<4)r->depth=(int)s.pDepthStencilAttachment->attachment;
        // The renderer's passes name their own colour target as an input, for the few shaders that read it back.
        if(s.inputAttachmentCount==1&&s.pInputAttachments[0].attachment<4)r->input=(int)s.pInputAttachments[0].attachment;
        if(s.pResolveAttachments)r->colors=99;
    }else r->colors=99;
    store(passInfos,p,r);
}
struct Frame {VkImageView v[4];u32 n,w,h;};
struct Img {u32 fmt,w,h,mips,layers,samples;};
struct View {VkImage image;u32 fmt,level,layer,swizzle;};
static vdraw::Map<VkFramebuffer,Frame> frames;
static vdraw::Map<VkImage,Img> images;
static vdraw::Map<VkImageView,View> views;
static vdraw::Map<VkBuffer,u64> sizes;
static vdraw::Map<VkSampler,HrpSampler*> samplers;
static void frame(VkFramebuffer f,const VkFramebufferCreateInfo *c){
    if(!on())return;
    Frame r{};r.n=c->attachmentCount;r.w=c->width;r.h=c->height;
    for(u32 i=0;i<c->attachmentCount&&i<4&&c->pAttachments;i++)r.v[i]=c->pAttachments[i];
    frames.put(f,r);
}
static void image(VkImage i,const VkImageCreateInfo *c){
    if(!on())return;
    // A picture shared by another program comes without a format of Vulkan's own; the buffer's says which it is.
    u32 format=c->format==VK_FORMAT_UNDEFINED?(u32)vkfmt(ext_of(c->pNext)):(u32)c->format;
    images.put(i,{format,c->extent.width,c->extent.height,c->mipLevels,c->arrayLayers,(u32)c->samples});
}
static void view(VkImageView v,const VkImageViewCreateInfo *c){
    if(!on())return;
    u32 swizzle=(u32)c->components.r|(u32)c->components.g<<8|(u32)c->components.b<<16|(u32)c->components.a<<24;
    views.put(v,{c->image,(u32)c->format,c->subresourceRange.baseMipLevel,c->subresourceRange.baseArrayLayer,swizzle});
}
static void buffer(VkBuffer b,const VkBufferCreateInfo *c){if(on())sizes.put(b,c->size);}
static vdraw::Map<VkSamplerYcbcrConversion,HrpConversion*> conversions;
static vdraw::Map<VkSampler,u64> converted;
static void conversion(VkSamplerYcbcrConversion v,const VkSamplerYcbcrConversionCreateInfo *c){
    if(!on())return;
    auto *r=(HrpConversion*)calloc(1,sizeof(HrpConversion));
    if(!r)return;
    // As the driver layer makes it (x_vkCreateSamplerYcbcrConversion): the buffer's own format when Vulkan's is not
    // given, and red and blue changed over for the two formats that keep their colour samples the other way round.
    int e=ext_of(c->pNext);
    u32 format=c->format==VK_FORMAT_UNDEFINED?(u32)vkfmt(e?e:24):(u32)c->format;
    auto parts=c->components;
    if(e==25||e==36){parts.r=VK_COMPONENT_SWIZZLE_B;parts.b=VK_COMPONENT_SWIZZLE_R;}
    *r={(u64)v,format,(u32)c->ycbcrModel,(u32)c->ycbcrRange,(u32)parts.r|(u32)parts.g<<8|(u32)parts.b<<16|(u32)parts.a<<24,
        (u32)c->xChromaOffset,(u32)c->yChromaOffset,(u32)c->chromaFilter,c->forceExplicitReconstruction};
    store(conversions,v,r);
}
static void sampler(VkSampler s,const VkSamplerCreateInfo *c){
    if(!on())return;
    if(auto *y=(const VkSamplerYcbcrConversionInfo*)find(c->pNext,VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_INFO))converted.put(s,(u64)y->conversion);
    else converted.erase(s);
    auto *r=(HrpSampler*)calloc(1,sizeof(HrpSampler));
    if(!r)return;
    *r={(u64)s,(u32)c->magFilter,(u32)c->minFilter,(u32)c->mipmapMode,(u32)c->addressModeU,(u32)c->addressModeV,(u32)c->addressModeW,
        c->anisotropyEnable,c->compareEnable,(u32)c->compareOp,(u32)c->borderColor,c->unnormalizedCoordinates,0,
        c->mipLodBias,c->maxAnisotropy,c->minLod,c->maxLod};
    store(samplers,s,r);
}
struct SetRec {u64 layout;u32 n,cap,version,bad;HrpEntry *e;}; // bad: written in a way not followed
static vdraw::Map<VkDescriptorSet,SetRec*> setRecs;
static void allocate(const VkDescriptorSetAllocateInfo *c,const VkDescriptorSet *o){
    if(!on())return;
    for(u32 i=0;i<c->descriptorSetCount;i++){
        auto *r=setRecs.read(o[i]);
        if(!r){r=(SetRec*)calloc(1,sizeof(SetRec));if(!r)continue;setRecs.put(o[i],r);}
        r->layout=(u64)c->pSetLayouts[i];r->n=0;r->bad=0;r->version++;
    }
}
static void update(u32 n,const VkWriteDescriptorSet *w,u32 copies,const VkCopyDescriptorSet *copy){
    if(!on())return;
    for(u32 i=0;i<n;i++){
        auto &a=w[i];auto *r=setRecs.read(a.dstSet);
        if(!r)continue;
        r->version++;
        for(u32 j=0;j<a.descriptorCount;j++){
            HrpEntry e{};
            e.binding=a.dstBinding;e.element=a.dstArrayElement+j;e.type=a.descriptorType;
            if(a.descriptorType>=6&&a.descriptorType<=9&&a.pBufferInfo){
                e.a=(u64)a.pBufferInfo[j].buffer;e.offset=a.pBufferInfo[j].offset;e.range=a.pBufferInfo[j].range;
            }else if((a.descriptorType<=3||a.descriptorType==10)&&a.pImageInfo){
                auto v=views.read(a.pImageInfo[j].imageView);
                e.a=(u64)v.image;e.b=(u64)a.pImageInfo[j].sampler;e.layout=a.pImageInfo[j].imageLayout;
                e.format=v.fmt;e.level=v.level;e.layer=v.layer;e.swizzle=v.swizzle;
            }else {r->bad=3;continue;}
            u32 k=0;
            while(k<r->n&&(r->e[k].binding!=e.binding||r->e[k].element!=e.element))k++;
            if(k==r->cap){
                u32 more=r->cap?r->cap*2:16;
                auto *grown=more<=4096?(HrpEntry*)realloc(r->e,more*sizeof(HrpEntry)):nullptr;
                if(!grown){r->bad=1;continue;}
                r->e=grown;r->cap=more;
            }
            if(k==r->n)r->n++;
            r->e[k]=e;
        }
    }
    for(u32 i=0;i<copies;i++)if(auto *r=setRecs.read(copy[i].dstSet)){r->bad=2;r->version++;}
}
struct Bound {VkBuffer vertex[4];u64 vertexAt[4];VkBuffer index;u64 indexAt;u32 indexType;VkDescriptorSet set[8];u32 dynamics[8],dynamic[8][4];u8 push[256];};
static vdraw::Map<VkCommandBuffer,Bound*> bounds;
static Bound *state(VkCommandBuffer c){
    auto *b=bounds.read(c);
    if(!b){b=(Bound*)calloc(1,sizeof(Bound));if(b)bounds.put(c,b);}
    return b;
}
static void vertex(VkCommandBuffer c,u32 first,u32 n,const VkBuffer *b,const VkDeviceSize *o){
    if(!on())return;
    if(auto *s=state(c))for(u32 i=0;i<n&&first+i<4;i++){s->vertex[first+i]=b[i];s->vertexAt[first+i]=o[i];}
}
static void index(VkCommandBuffer c,VkBuffer b,VkDeviceSize o,VkIndexType t){
    if(!on())return;
    if(auto *s=state(c)){s->index=b;s->indexAt=o;s->indexType=t;}
}
static void bind(VkCommandBuffer c,VkPipelineBindPoint point,u32 first,u32 n,const VkDescriptorSet *sets,u32 nd,const u32 *dyn){
    if(!on()||point!=VK_PIPELINE_BIND_POINT_GRAPHICS)return;
    auto *s=state(c);
    if(!s)return;
    u32 used=0;
    for(u32 i=0;i<n&&first+i<8;i++){
        u32 at=first+i,want=0;
        s->set[at]=sets[i];
        if(auto *r=setRecs.read(sets[i]))if(auto *l=setLayouts.read((VkDescriptorSetLayout)r->layout))
            for(u32 k=0;k<l->n;k++)if(l->b[k].type==8||l->b[k].type==9)want+=l->b[k].count;
        s->dynamics[at]=want;
        for(u32 k=0;k<want&&used<nd;k++,used++)if(k<4)s->dynamic[at][k]=dyn[used];
    }
}
static void push(VkCommandBuffer c,u32 offset,u32 size,const void *values){
    if(!on()||offset>256||size>256-offset)return;
    if(auto *s=state(c))memcpy(s->push+offset,values,size);
}
constexpr u64 Stage=224ull<<20;
static VkBuffer stageBuffer;
static VkDeviceMemory stageMemory;
static u8 *staged;
static VkEvent stageDone;
static bool stage(){
    if(staged)return true;
    VkBufferCreateInfo ci={VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    ci.size=Stage;ci.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if(D(vkCreateBuffer)(dev0,&ci,nullptr,&stageBuffer))return false;
    VkMemoryRequirements r;
    D(vkGetBufferMemoryRequirements)(dev0,stageBuffer,&r);
    u32 i=0,flags=VK_MEMORY_PROPERTY_HOST_COHERENT_BIT|VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    while(i<hrMemory.memoryTypeCount&&(!(r.memoryTypeBits&(1u<<i))||(hrMemory.memoryTypes[i].propertyFlags&flags)!=flags))i++;
    if(i==hrMemory.memoryTypeCount)return false;
    VkMemoryAllocateInfo ai={VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,nullptr,r.size,i};
    VkEventCreateInfo ev={VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
    void *mapped=nullptr;
    if(D(vkAllocateMemory)(dev0,&ai,nullptr,&stageMemory)||D(vkBindBufferMemory)(dev0,stageBuffer,stageMemory,0)||
       D(vkMapMemory)(dev0,stageMemory,0,VK_WHOLE_SIZE,0,&mapped)||D(vkCreateEvent)(dev0,&ev,nullptr,&stageDone))return false;
    staged=(u8*)mapped;
    return true;
}
template<class T,u32 N> struct List {
    T items[N];u32 n;bool full;
    T *add(u64 id){
        for(u32 i=0;i<n;i++)if(*(u64*)&items[i]==id)return nullptr;
        if(n==N){full=true;return nullptr;}
        return &items[n++];
    }
};
struct Recording {
    VkCommandBuffer c;VkImage color;HrpHeader h;const char *abort;u64 used;
    u32 ndraws,nsnaps,nentries;HrpDraw *draws;HrpSet *snaps;HrpEntry *entries;
    struct {VkDescriptorSet set;u32 version;} from[384];
    List<HrpPipeline,256> pipelines;List<HrpPipeLayout,64> pipeLayouts;List<HrpSetLayout,128> layouts;
    List<HrpBuffer,256> buffers;List<HrpImage,1024> pictures;List<HrpSampler,64> samplerList;List<HrpConversion,16> conversionList;
    HrpShader shaders[512];u32 nshaders;
};
static Recording *active;
static u32 done,passed;
constexpr u32 Entries=65536;
static void release(Recording *r){free(r->draws);free(r->snaps);free(r->entries);free(r);__atomic_store_n(&active,(Recording*)nullptr,__ATOMIC_RELEASE);}
constexpr u32 TwoPlanes=1000156003; // VK_FORMAT_G8_B8R8_2PLANE_420_UNORM, what decoded video comes as
static void grab(VkCommandBuffer c,VkImage image,u32 level,u32 layer,u32 w,u32 h,u64 at,u32 format=37){
    VkBufferImageCopy r[2]{};
    r[0].bufferOffset=at;r[0].imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,level,layer,1};r[0].imageExtent={w,h,1};
    if(format==TwoPlanes){
        r[0].imageSubresource.aspectMask=VK_IMAGE_ASPECT_PLANE_0_BIT;
        r[1]=r[0];r[1].bufferOffset=at+(u64)w*h;r[1].imageSubresource.aspectMask=VK_IMAGE_ASPECT_PLANE_1_BIT;r[1].imageExtent={(w+1)/2,(h+1)/2,1};
    }
    D(vkCmdCopyImageToBuffer)(c,image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,stageBuffer,format==TwoPlanes?2:1,r);
}
static u32 pixelBytes(u32 f){
    switch(f){
        case 9:return 1;case 16:case 4:case 5:case 76:return 2;
        case 37:case 38:case 43:case 44:case 45:case 50:case 64:case 83:case 100:return 4;
        case 97:return 8;case 109:return 16;default:return 0;
    }
}
static void reset(VkCommandBuffer c){
    if(!on())return;
    if(auto *b=bounds.read(c))memset(b,0,sizeof *b);
    gate.lock();
    auto *r=active;
    if(r&&r->c==c&&!r->used){note("capture %u dropped: the command buffer was begun again",r->h.number);release(r);}
    gate.unlock();
}
static void begin(VkCommandBuffer c,const VkRenderPassBeginInfo *b){
    if(!on()||!b||__atomic_load_n(&active,__ATOMIC_ACQUIRE))return;
    auto f=frames.read(b->framebuffer);auto *p=passInfos.read(b->renderPass);
    if(!p||!f.n||(u64)f.w*f.h<400000)return;
    char path[64];
    snprintf(path,sizeof path,"/data/log/hr-capture-%u",done+1);
    if(access(path,F_OK))return;
    auto cv=p->color>=0&&(u32)p->color<f.n?views.read(f.v[p->color]):View{};
    auto ci=images.read(cv.image);
    if(p->colors!=1||p->inputs>1||(p->input>=0&&p->input!=p->color)||!cv.image||cv.fmt!=37||ci.samples!=1||cv.level){
        if(passed++<6)note("pass %ux%u let go: colours=%u colour=%d inputs=%u/%d image=%d format=%u/%u samples=%u level=%u next=%d",f.w,f.h,p->colors,p->color,p->inputs,p->input,
                           cv.image?1:0,cv.fmt,ci.fmt,ci.samples,cv.level,b->pNext?(int)((const VkBaseInStructure*)b->pNext)->sType:0);
        return;
    }
    if(!stage()){note("no staging buffer");return;}
    auto *r=(Recording*)calloc(1,sizeof(Recording));
    if(!r)return;
    r->draws=(HrpDraw*)calloc(512,sizeof(HrpDraw));r->snaps=(HrpSet*)calloc(384,sizeof(HrpSet));
    r->entries=(HrpEntry*)calloc(Entries,sizeof(HrpEntry));
    if(!r->draws||!r->snaps||!r->entries){free(r->draws);free(r->snaps);free(r->entries);free(r);return;}
    r->c=c;r->color=cv.image;
    auto &h=r->h;
    h.magic=HRP_MAGIC;h.number=done+1;h.width=f.w;h.height=f.h;
    h.area[0]=(u32)b->renderArea.offset.x;h.area[1]=(u32)b->renderArea.offset.y;h.area[2]=b->renderArea.extent.width;h.area[3]=b->renderArea.extent.height;
    h.colorFormat=cv.fmt;h.colorLoad=p->a[p->color].loadOp;h.before=~0ull;h.inputs=p->inputs;
    // Most of the renderer's passes carry a structure of a private type (0x7ffffff8) here. The software driver passes over it,
    // and so does the replay; its type is kept to say that it was there.
    h.privateNext=b->pNext?(u32)((const VkBaseInStructure*)b->pNext)->sType:0;
    if(b->pClearValues&&b->clearValueCount>(u32)p->color)memcpy(h.clearColor,b->pClearValues[p->color].color.float32,16);
    if(p->depth>=0&&(u32)p->depth<f.n){
        h.depthFormat=p->a[p->depth].format;h.depthLoad=p->a[p->depth].loadOp;
        if(h.depthLoad==VK_ATTACHMENT_LOAD_OP_LOAD)h.flags|=HRP_DEPTH_LOADED;
        if(b->pClearValues&&b->clearValueCount>(u32)p->depth){
            h.clearDepth=b->pClearValues[p->depth].depthStencil.depth;h.clearStencil=b->pClearValues[p->depth].depthStencil.stencil;
        }
    }
    gate.lock();
    if(active){gate.unlock();free(r->draws);free(r->snaps);free(r->entries);free(r);return;}
    // A pass that does not care what was there still leaves it where it does not draw.
    if(h.colorLoad!=VK_ATTACHMENT_LOAD_OP_CLEAR){h.before=0;grab(c,cv.image,0,cv.layer,f.w,f.h,0);}
    __atomic_store_n(&active,r,__ATOMIC_RELEASE);
    gate.unlock();
}
static void stop(VkCommandBuffer c,const char *why){
    auto *r=__atomic_load_n(&active,__ATOMIC_ACQUIRE);
    if(r&&r->c==c&&!r->used&&!r->abort)r->abort=why;
}
static void draw(VkCommandBuffer c,u32 kind,u32 count,u32 instances,u32 first,u32 firstInstance,int vertexOffset){
    auto *r=__atomic_load_n(&active,__ATOMIC_ACQUIRE);
    if(!r||r->c!=c||r->abort||r->used)return;
    if(r->ndraws==512){r->abort="more than 512 draws";return;}
    auto *s=state(c);auto &ctx=cmd_of(c);
    auto *p=pipes.read(ctx.pipe);
    auto *l=p?pipeLayouts.read((VkPipelineLayout)p->layout):nullptr;
    if(!s||!p||!l){r->abort="a pipeline or layout made before the capture began";return;}
    auto &d=r->draws[r->ndraws];
    d.kind=kind;d.pipeline=(u64)ctx.pipe;d.sets=l->sets;
    for(int i=0;i<4;i++){d.vertex[i]=(u64)s->vertex[i];d.vertexAt[i]=s->vertexAt[i];}
    d.index=(u64)s->index;d.indexAt=s->indexAt;d.indexType=s->indexType;
    for(u32 i=0;i<l->sets&&i<8;i++){
        auto *rec=s->set[i]?setRecs.read(s->set[i]):nullptr;
        if(!rec){if(l->set[i]&&setLayouts.read((VkDescriptorSetLayout)l->set[i])&&setLayouts.read((VkDescriptorSetLayout)l->set[i])->n){r->abort="a descriptor set that was not followed";return;}continue;}
        if(rec->bad){r->abort=rec->bad==1?"a descriptor set with more than 4096 entries":"a descriptor set written in a way not followed";return;}
        u32 k=0;
        while(k<r->nsnaps&&(r->from[k].set!=s->set[i]||r->from[k].version!=rec->version))k++;
        if(k==r->nsnaps){
            if(k==384||rec->n>Entries-r->nentries){r->abort="more descriptor sets or entries than there is room for";return;}
            r->snaps[k]={(u64)(k+1),rec->layout,rec->n,r->nentries};
            if(rec->n)memcpy(r->entries+r->nentries,rec->e,rec->n*sizeof(HrpEntry));
            r->nentries+=rec->n;r->from[k]={s->set[i],rec->version};r->nsnaps++;
        }
        d.set[i]=k+1;d.dynamics[i]=s->dynamics[i];memcpy(d.dynamic[i],s->dynamic[i],16);
    }
    memcpy(d.push,s->push,256);
    float vp[6]={ctx.vp.x,ctx.vp.y,ctx.vp.width,ctx.vp.height,ctx.vp.minDepth,ctx.vp.maxDepth};
    memcpy(d.viewport,vp,sizeof vp);
    int sc[4]={ctx.sc.offset.x,ctx.sc.offset.y,(int)ctx.sc.extent.width,(int)ctx.sc.extent.height};
    memcpy(d.scissor,sc,sizeof sc);
    d.count=count;d.instances=instances;d.first=first;d.firstInstance=firstInstance;d.vertexOffset=vertexOffset;
    r->ndraws++;
}
static void clear(VkCommandBuffer c,u32 n,const VkClearAttachment *a,u32 nr,const VkClearRect *rects){
    auto *r=__atomic_load_n(&active,__ATOMIC_ACQUIRE);
    if(!r||r->c!=c||r->abort||r->used)return;
    for(u32 i=0;i<n;i++)for(u32 k=0;k<nr;k++){
        if(r->ndraws==512){r->abort="more than 512 draws";return;}
        auto &d=r->draws[r->ndraws++];
        d.kind=2;d.aspect=a[i].aspectMask;
        if(a[i].aspectMask&VK_IMAGE_ASPECT_COLOR_BIT)memcpy(d.clear,a[i].clearValue.color.float32,16);
        else {d.clear[0]=a[i].clearValue.depthStencil.depth;d.clear[1]=(float)a[i].clearValue.depthStencil.stencil;}
        int sc[4]={rects[k].rect.offset.x,rects[k].rect.offset.y,(int)rects[k].rect.extent.width,(int)rects[k].rect.extent.height};
        memcpy(d.scissor,sc,sizeof sc);
    }
}
static void *writer(void *arg){
    auto *r=(Recording*)arg;
    bool ran=false;
    for(int i=0;i<1600&&!ran;i++){
        ran=D(vkGetEventStatus)(dev0,stageDone)==VK_EVENT_SET;
        if(!ran)usleep(5000);
    }
    if(!ran){note("capture %u dropped: its commands did not run within 8 s",r->h.number);release(r);return nullptr;}
    D(vkResetEvent)(dev0,stageDone);
    auto &h=r->h;
    u64 extra=0;
    for(u32 i=0;i<r->nshaders;i++){r->shaders[i].at=r->used+extra;extra+=r->shaders[i].bytes;}
    h.shaders=r->nshaders;h.setLayouts=r->layouts.n;h.pipeLayouts=r->pipeLayouts.n;h.pipelines=r->pipelines.n;h.buffers=r->buffers.n;
    h.images=r->pictures.n;h.samplers=r->samplerList.n;h.conversions=r->conversionList.n;h.sets=r->nsnaps;h.draws=r->ndraws;h.entries=r->nentries;h.bytes=r->used+extra;
    h.size=(u32)(sizeof h+h.shaders*sizeof(HrpShader)+h.setLayouts*sizeof(HrpSetLayout)+h.pipeLayouts*sizeof(HrpPipeLayout)+
        h.pipelines*sizeof(HrpPipeline)+h.buffers*sizeof(HrpBuffer)+h.images*sizeof(HrpImage)+h.conversions*sizeof(HrpConversion)+h.samplers*sizeof(HrpSampler)+
        h.sets*sizeof(HrpSet)+h.entries*sizeof(HrpEntry)+h.draws*sizeof(HrpDraw));
    char path[64];
    snprintf(path,sizeof path,"/data/log/hr-pass-%u.bin",h.number);
    int f=open(path,O_CREAT|O_TRUNC|O_WRONLY|O_CLOEXEC,0600);
    bool ok=f>=0;
    auto put=[&](const void *p,u64 n){
        const u8 *at=(const u8*)p;
        while(ok&&n){ssize_t w=write(f,at,n>(8u<<20)?(8u<<20):n);if(w<=0)ok=false;else {at+=w;n-=(u64)w;}}
    };
    put(&h,sizeof h);put(r->shaders,h.shaders*sizeof(HrpShader));put(r->layouts.items,h.setLayouts*sizeof(HrpSetLayout));
    put(r->pipeLayouts.items,h.pipeLayouts*sizeof(HrpPipeLayout));put(r->pipelines.items,h.pipelines*sizeof(HrpPipeline));
    put(r->buffers.items,h.buffers*sizeof(HrpBuffer));put(r->pictures.items,h.images*sizeof(HrpImage));
    put(r->conversionList.items,h.conversions*sizeof(HrpConversion));put(r->samplerList.items,h.samplers*sizeof(HrpSampler));put(r->snaps,h.sets*sizeof(HrpSet));put(r->entries,(u64)h.entries*sizeof(HrpEntry));put(r->draws,h.draws*sizeof(HrpDraw));
    put(staged,r->used);
    for(u32 i=0;i<r->nshaders;i++){
        gate.lock();
        const u32 *words=nullptr;
        for(u32 k=0;k<ncodes;k++)if(codes[k].key==r->shaders[i].key)words=codes[k].words;
        gate.unlock();
        put(words,words?r->shaders[i].bytes:0);
        if(!words)ok=false;
    }
    if(f>=0)close(f);
    note("capture %u %s: %ux%u load=%u depth=%u/%u draws=%u pipelines=%u shaders=%u sets=%u entries=%u buffers=%u images=%u samplers=%u bytes=%llu flags=%u",
         h.number,ok?"written":"not written",h.width,h.height,h.colorLoad,h.depthFormat,h.depthLoad,h.draws,h.pipelines,h.shaders,h.sets,h.entries,h.buffers,h.images,
         h.samplers,(unsigned long long)h.bytes,h.flags);
    __atomic_add_fetch(&done,1,__ATOMIC_RELEASE);
    release(r);
    return nullptr;
}
static void end(VkCommandBuffer c){
    auto *r=__atomic_load_n(&active,__ATOMIC_ACQUIRE);
    if(!r||r->c!=c||r->used)return;
    auto fail=[&](const char *why){note("capture %u let go after %u draws: %s",r->h.number,r->ndraws,why);release(r);};
    if(r->abort)return fail(r->abort);
    if(r->ndraws<8)return fail("fewer than eight draws");
    auto code=[&](u32 key)->bool{
        for(u32 i=0;i<r->nshaders;i++)if(r->shaders[i].key==key)return true;
        if(r->nshaders==512)return false;
        gate.lock();
        u32 bytes=0;
        for(u32 k=0;k<ncodes;k++)if(codes[k].key==key)bytes=codes[k].bytes;
        gate.unlock();
        if(!bytes)return false;
        r->shaders[r->nshaders++]={key,bytes,0};
        return true;
    };
    auto wantBuffer=[&](u64 id)->bool{
        if(!id)return false;
        if(auto *o=r->buffers.add(id)){o->id=id;o->size=sizes.read((VkBuffer)id);if(!o->size||o->size>(32u<<20))return false;}
        return !r->buffers.full;
    };
    auto keepSampler=[&](u64 id)->bool{
        auto *sm=samplers.read((VkSampler)id);
        if(!sm)return false;
        auto *o=r->samplerList.add(id);
        if(!o)return !r->samplerList.full;
        *o=*sm;
        if(u64 v=converted.read((VkSampler)id)){
            auto *cv=conversions.read((VkSamplerYcbcrConversion)v);
            if(!cv)return false;
            if(auto *slot=r->conversionList.add(v))*slot=*cv;
            for(u32 k=0;k<r->conversionList.n;k++)if(r->conversionList.items[k].id==v)o->conversion=k+1;
            if(!o->conversion)return false;
        }
        return true;
    };
    for(u32 i=0;i<r->ndraws;i++){
        auto &d=r->draws[i];
        if(d.kind==2)continue;
        auto *p=pipes.read((VkPipeline)d.pipeline);
        if(!p||p->topology==~0u||p->bindings>4||p->attributes>8||p->targets!=1||!p->vs||!p->fs||p->spec[0].n>16||p->spec[1].n>16||
           p->spec[0].bytes>160||p->spec[1].bytes>160)return fail("a pipeline of a shape not carried");
        if(auto *o=r->pipelines.add(d.pipeline))*o=*p;
        auto *l=pipeLayouts.read((VkPipelineLayout)p->layout);
        if(!l||l->sets>8||l->ranges>4)return fail("a pipeline layout of a shape not carried");
        if(auto *o=r->pipeLayouts.add(p->layout))*o=*l;
        for(u32 k=0;k<l->sets;k++){
            if(!l->set[k])continue;
            auto *sl=setLayouts.read((VkDescriptorSetLayout)l->set[k]);
            if(!sl||sl->reserved){
                static char why[96];
                snprintf(why,sizeof why,"set %u of a pipeline layout: %s",k,sl?"more than 64 bindings":"a layout not followed");
                return fail(why);
            }
            if(auto *o=r->layouts.add(l->set[k]))*o=*sl;
            for(u32 b=0;b<sl->n;b++)if(sl->b[b].immutable&&!keepSampler(sl->b[b].immutable))return fail("a sampler not followed");
        }
        if(!code(p->vs)||!code(p->fs))return fail("shader code not kept");
        for(u32 k=0;k<p->bindings;k++)if(p->bind[k].binding>3||!wantBuffer(d.vertex[p->bind[k].binding]))return fail("a vertex buffer missing or over 32 MiB");
        if(d.kind==1&&!wantBuffer(d.index))return fail("an index buffer missing or over 32 MiB");
    }
    for(u32 k=0;k<r->nentries;k++){
        auto &e=r->entries[k];
        if(e.type>=6&&e.type<=9){if(e.a&&!wantBuffer(e.a))return fail("a uniform buffer missing or over 32 MiB");continue;}
        if(e.type==3)return fail("a storage image");
        // The pass's own target, bound for the few shaders that read what is already drawn. Nothing to keep: the replay binds its own.
        if(e.type==10){if((VkImage)e.a!=r->color)return fail("an input attachment that is not the pass's own target");continue;}
        if(e.b&&!keepSampler(e.b))return fail("a sampler not followed");
        if(!e.a)continue;
        if((VkImage)e.a==r->color)return fail("the pass samples its own target");
        auto info=images.read((VkImage)e.a);
        const bool planes=info.fmt==TwoPlanes;
        u32 bytes=planes?1:pixelBytes(info.fmt);
        if(!bytes||!info.w||info.samples!=1||(!planes&&e.format&&pixelBytes(e.format)!=bytes)||(planes&&e.level)){
            static char why[128];
            snprintf(why,sizeof why,"a sampled image not carried: type=%u view format=%u image format=%u %ux%u samples=%u",e.type,e.format,info.fmt,info.w,info.h,info.samples);
            return fail(why);
        }
        // One record for an image, whatever view of it is bound: the level and layer of the first one met.
        if(auto *o=r->pictures.add(e.a)){
            u32 w=info.w>>e.level,h=info.h>>e.level;
            *o={e.a,info.fmt,w?w:1,h?h:1,e.level,e.layer,info.mips,0,1,0};
            if(planes)o->bytes=o->w*o->h+2*((o->w+1)/2)*((o->h+1)/2);
            else {
                // Smaller copies of a picture, for drawing it small: all of them, when the view starts at the largest.
                if(!e.level&&info.mips>1)o->levels=info.mips;
                else if(info.mips>1)r->h.flags|=HRP_MIPPED;
                for(u32 l=0;l<o->levels;l++)o->bytes+=((o->w>>l)?(o->w>>l):1)*((o->h>>l)?(o->h>>l):1)*bytes;
            }
        }
    }
    if(r->pipelines.full||r->pipeLayouts.full||r->layouts.full||r->buffers.full||r->pictures.full||r->samplerList.full)return fail("too many objects");
    u64 at=r->h.before==0?4ull*r->h.width*r->h.height:0;
    for(u32 i=0;i<r->buffers.n;i++){r->buffers.items[i].at=at;at+=(r->buffers.items[i].size+15)&~15ull;}
    for(u32 i=0;i<r->pictures.n;i++){r->pictures.items[i].at=at;at+=(r->pictures.items[i].bytes+15)&~15ull;}
    r->h.after=at;at+=4ull*r->h.width*r->h.height;
    if(at>Stage)return fail("more than the staging buffer holds");
    for(u32 i=0;i<r->buffers.n;i++){
        VkBufferCopy range={0,r->buffers.items[i].at,r->buffers.items[i].size};
        D(vkCmdCopyBuffer)(c,(VkBuffer)r->buffers.items[i].id,stageBuffer,1,&range);
    }
    for(u32 i=0;i<r->pictures.n;i++){
        auto &p=r->pictures.items[i];
        u64 place=p.at;
        for(u32 l=0;l<p.levels;l++){
            u32 w=(p.w>>l)?(p.w>>l):1,h=(p.h>>l)?(p.h>>l):1;
            grab(c,(VkImage)p.id,p.level+l,p.layer,w,h,place,p.format);
            place+=(u64)w*h*pixelBytes(p.format);
        }
    }
    grab(c,r->color,0,0,r->h.width,r->h.height,r->h.after);
    D(vkCmdSetEvent)(c,stageDone,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    r->used=at;
    pthread_t worker;pthread_attr_t attr;
    pthread_attr_init(&attr);pthread_attr_setdetachstate(&attr,PTHREAD_CREATE_DETACHED);
    if(pthread_create(&worker,&attr,writer,r))fail("no thread");
    pthread_attr_destroy(&attr);
}
}
