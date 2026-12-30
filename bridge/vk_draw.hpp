// Partial Vulkan graphics translator. Only the first qualified draw in a
// compatible one-color pass can be replaced. All other commands stay on LVP.
// This header is included after the OHOS-specific Vulkan entry points.
#pragma once
namespace vdraw {
static void logline(const char *fmt,...){
    char body[320],comm[32]={};
    va_list args;va_start(args,fmt);vsnprintf(body,sizeof body,fmt,args);va_end(args);
    int r=open("/proc/self/comm",O_RDONLY|O_CLOEXEC);
    if(r>=0){read(r,comm,31);close(r);comm[strcspn(comm,"\r\n")]=0;}
    int f=open("/data/log/hr-draw",O_CREAT|O_APPEND|O_WRONLY|O_CLOEXEC,0600);
    if(f>=0){dprintf(f,"VKDRAW %d %.18s %s\n",getpid(),comm,body);close(f);}
}
static u32 hash(const void *ptr,size_t len){
    const u8 *p=(const u8*)ptr;u32 h=2166136261u;
    for(size_t i=0;i<len;i++)h=(h^p[i])*16777619u;
    return h;
}
template<typename Key,typename T> struct Map{
    struct Node {Key k;T v;Node *next;};
    Node *buckets[256];
    Lock mutex;
    T read(Key k,const T *src=nullptr,bool remove=false){
        u32 index=(((u64)k>>4)^((u64)k>>15))&255;
        T result{};
        if(!k)return result;
        mutex.lock();
        Node **slot=&buckets[index];
        while(*slot&&(*slot)->k!=k)slot=&(*slot)->next;
        if(!*slot && src)*slot=(Node*)calloc(1,sizeof(Node));
        if(*slot){
            if(src){(*slot)->k=k;(*slot)->v=*src;}
            result=(*slot)->v;
            if(remove){Node *old=*slot;*slot=old->next;free(old);}
        }
        mutex.unlock();return result;
    }
    void put(Key k,T v){read(k,&v);}
    void erase(Key k){read(k,nullptr,true);}
    void clear(){
        mutex.lock();
        for(Node*&entry:buckets)while(entry){Node*next=entry->next;free(entry);entry=next;}
        mutex.unlock();
    }
};
struct Target {VkImageView view;u32 width,height,layers,count;};
struct Pass {VkRenderPass resume;bool load;};
struct Img {u32 w,h,fmt,usage,mips,samples,layers;};
struct View {VkImage image;u32 fmt,level,layer;};
struct Sampler {u32 mag,min,u,v;};
struct Desc {VkDescriptorBufferInfo buffers[4];VkDescriptorImageInfo tex;};
struct Pipe {u32 vert,frag;};
struct State {
    VkDescriptorSet sets[4];
    VkBuffer vertex;
    VkDeviceSize offset;
    bool eligible;
};
static Map<VkShaderModule,u32> ids;
static Map<VkPipeline,Pipe> pipelines;
static Map<VkFramebuffer,Target> framebuffers;
static Map<VkRenderPass,Pass> passes;
static Map<VkImage,Img> images;
static Map<VkImageView,View> views;
static Map<VkSampler,Sampler> samplers;
static Map<VkDescriptorSet,Desc> descriptors;
static Map<VkCommandBuffer,State> states;
static Map<VkBuffer,u64> sizes;
template<class T> static void pass(VkDevice d,const T *c,VkRenderPass p){
    if(d!=dev0||c->attachmentCount!=1||c->subpassCount!=1)return;
    auto a=c->pAttachments[0];
    auto &sub=c->pSubpasses[0];
    if(a.format!=VK_FORMAT_R8G8B8A8_UNORM||a.samples!=1||(a.loadOp!=VK_ATTACHMENT_LOAD_OP_CLEAR&&a.loadOp!=VK_ATTACHMENT_LOAD_OP_LOAD)||
       a.storeOp!=VK_ATTACHMENT_STORE_OP_STORE||a.initialLayout!=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL||
       a.finalLayout!=a.initialLayout||sub.colorAttachmentCount!=1||sub.pColorAttachments[0].attachment!=0||
       sub.inputAttachmentCount>1||(sub.inputAttachmentCount==1&&sub.pInputAttachments[0].attachment!=0&&sub.pInputAttachments[0].attachment!=VK_ATTACHMENT_UNUSED)||sub.pDepthStencilAttachment||sub.pResolveAttachments)return;
    T alt=*c;alt.pAttachments=&a;a.loadOp=VK_ATTACHMENT_LOAD_OP_LOAD;
    VkRenderPass re{};
    VkResult status;
    if constexpr(__is_same(T,VkRenderPassCreateInfo)) status=D(vkCreateRenderPass)(d,&alt,nullptr,&re);
    else {
        auto make=D(vkCreateRenderPass2);
        if(!make)make=D(vkCreateRenderPass2KHR);
        if(!make)return;
        status=make(d,&alt,nullptr,&re);
    }
    if(!status)passes.put(p,{re,c->pAttachments[0].loadOp==VK_ATTACHMENT_LOAD_OP_LOAD});
}
static void removePass(VkDevice d,VkRenderPass p){
    auto re=passes.read(p,nullptr,true).resume;
    if(re)D(vkDestroyRenderPass)(d,re,nullptr);
}
static void update(u32 n,const VkWriteDescriptorSet*w){
    for(u32 j=0;j<n;j++){
        auto &a=w[j];
        if(!a.descriptorCount||a.dstBinding>3)continue;
        if(a.dstArrayElement||a.descriptorCount!=1){descriptors.erase(a.dstSet);continue;}
        auto d=descriptors.read(a.dstSet);
        if(a.descriptorType>=6&&a.descriptorType<=9&&a.pBufferInfo)d.buffers[a.dstBinding]=a.pBufferInfo[0];
        else if(a.dstBinding==0&&a.descriptorType==VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER)d.tex=a.pImageInfo[0];
        else continue;
        descriptors.put(a.dstSet,d);
    }
}
static void pipe(const VkGraphicsPipelineCreateInfo& ci,VkPipeline p){
    auto vi=ci.pVertexInputState;auto bl=ci.pColorBlendState;
    if(!ci.pStages||ci.stageCount!=2||ci.subpass||!vi||vi->vertexBindingDescriptionCount!=1||
       vi->vertexAttributeDescriptionCount!=1||vi->pVertexBindingDescriptions[0].stride!=4||
       vi->pVertexBindingDescriptions[0].binding||vi->pVertexBindingDescriptions[0].inputRate!=VK_VERTEX_INPUT_RATE_VERTEX||
       vi->pVertexAttributeDescriptions[0].binding||vi->pVertexAttributeDescriptions[0].offset||
       vi->pVertexAttributeDescriptions[0].location||vi->pVertexAttributeDescriptions[0].format!=VK_FORMAT_R32_UINT||
       !ci.pRasterizationState||ci.pRasterizationState->cullMode||ci.pRasterizationState->rasterizerDiscardEnable||
       !ci.pInputAssemblyState||ci.pInputAssemblyState->topology!=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST||
       !bl||bl->attachmentCount!=1||bl->pAttachments[0].colorWriteMask!=15||
       (ci.pDepthStencilState&&(ci.pDepthStencilState->depthTestEnable||ci.pDepthStencilState->stencilTestEnable)))return;
    Pipe a{};
    for(u32 i=0;i<ci.stageCount;i++){
        auto s=ci.pStages[i];u32 key=ids.read(s.module);
        if(s.stage==VK_SHADER_STAGE_VERTEX_BIT)a.vert=key;
        if(s.stage==VK_SHADER_STAGE_FRAGMENT_BIT)a.frag=key;
    }
    const auto &ba=bl->pAttachments[0];
    if(a.vert==0x0fb7119a || a.frag==0xd524d6f5){
        if(!ba.blendEnable||ba.srcColorBlendFactor!=VK_BLEND_FACTOR_ONE||ba.dstColorBlendFactor!=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA||
           ba.srcAlphaBlendFactor!=VK_BLEND_FACTOR_ONE||ba.dstAlphaBlendFactor!=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA||
           ba.colorBlendOp!=VK_BLEND_OP_ADD||ba.alphaBlendOp!=VK_BLEND_OP_ADD)return;
    }else if(ba.blendEnable)return;
    pipelines.put(p,a);
}

// The front end leaves all other draws on the original ICD. The single
// staging slot is reused in submission order on a single Vulkan queue.
static int mode(){
    static const int selected=[](){
        const char *p=getenv("HR_VK_DRAW");
        return p&&p[0]>='1'&&p[0]<='5'?p[0]-'0':0;
    }();
    return selected;
}
#include "draw_policy.hpp"
// These are counts of recorded API calls. Replaying a command buffer can
// run it more than once; report actual Metal completions separately.
static struct Flow {
    u32 seen,eligible,tiny,limited,checks,offered,returned;
    u64 next,holdUntil;
    void sample(){
        if((__atomic_add_fetch(&seen,1,__ATOMIC_RELAXED)&127)!=0)return;
        u64 t=now(),when=__atomic_load_n(&next,__ATOMIC_RELAXED);
        if(t<when||!__atomic_compare_exchange_n(&next,&when,t+1000000000ULL,false,__ATOMIC_RELAXED,__ATOMIC_RELAXED))return;
        auto value=[](u32 *p){return __atomic_load_n(p,__ATOMIC_RELAXED);};
        logline("FLOW mode=%d draw=%u eligible=%u tiny=%u limited=%u check=%u offered=%u returned=%u",mode(),
                value(&seen),value(&eligible),value(&tiny),value(&limited),value(&checks),value(&offered),value(&returned));
    }
} flow;
constexpr unsigned SendLimit=4u<<20,MaxResult=1u<<20,Indirect=SendLimit+MaxResult;
constexpr u32 DrawMagic=0x31445248,ModuleMagic=0x31535248;
struct Job {
    u32 magic,kind,bytes,sw,sh,w,h,iid;
    u32 vertex,base[3],uniform[3],source;
    u8 push[32];
    VkClearColorValue clear;
    u32 compare,x,y,viewport;
};
static_assert(sizeof(Job)==128);
static Lock storage;
struct Module {u32 length;u8 bytes[5120];};
static Module modules[9];
static u32 module(const VkShaderModuleCreateInfo *c){
    if(!mode()||c->codeSize>5120)return 0;
    // DDGR sometimes supplies a specialization map after specialization has
    // already been folded. Only accept modules with no OpSpecConstant* at all.
    if(c->codeSize<20||c->codeSize%4||c->pCode[0]!=0x07230203)return 0;
    for(size_t i=5;i<c->codeSize/4;){
        const u32 word=c->pCode[i],length=word>>16,op=word&65535;
        if(!length||i+length>c->codeSize/4||(op>=48&&op<=52))return 0;
        i+=length;
    }
    static const u32 slots[]={0x164567c4u,0xc359193bu,0x4357c817u,0x7625bc79u,0xc86c4269u,0xd524d6f5u,0x0fb7119au,0x366858e1u,0x14f4cb70u};
    u32 key=hash(c->pCode,c->codeSize);
    for(int i=0;i<9;i++)if(slots[i]==key){
        storage.lock();
        auto &m=modules[i];
        bool valid=!m.length||(m.length==c->codeSize&&!memcmp(m.bytes,c->pCode,m.length));
        if(!m.length){memcpy(m.bytes,c->pCode,c->codeSize);m.length=c->codeSize;}
        storage.unlock();
        return valid?key:0; // The Mac also pins the exact SHA-256 before any translation.
    }
    return 0;
}
static u32 kindOf(Pipe p){
    if(p.vert==0x0fb7119a&&p.frag==0x366858e1)return 5;
    if(p.vert==0x0fb7119a&&p.frag==0x14f4cb70)return 6;
    if(p.vert==0x164567c4&&p.frag==0xc86c4269)return 3;
    if(p.vert==0x164567c4&&p.frag==0xd524d6f5)return 4;
    if(p.vert==0x164567c4&&p.frag==0xc359193b)return 1;
    if(p.vert==0x4357c817&&p.frag==0x7625bc79)return 2;
    return 0;
}
// Batch a strict chain, never an arbitrary sequence of command buffers.
// The first pass is open. The journal holds only the intervening state.
constexpr u32 ChainMagic=0x32425248;
struct ChainHeader {
    u32 magic,n,bytes,outputBytes,check,mask,reserved[2],at[8],out[8],pad[8];
};
static_assert(sizeof(ChainHeader)==128);
struct Step {
    Job job;
    VkImage src,dst;
    VkBuffer buffers[7];
    VkBufferCopy copies[7];
    u32 parts;
    VkRenderPassBeginInfo info;
    VkClearValue clear;
    VkDrawIndirectCommand fallback;
};
struct Chain {
    Step steps[tape::Max];
    u32 n;
    u32 initialClear[tape::Max];
};
struct ChainStats {
    u32 checks,submitted,draws,failed,checkedSteps,matched[2],blocked[2];
    u64 uploaded,downloaded,savedUpload,savedReturn,elapsed;
};
struct Lane;
static void runChain(Lane *l);
static bool gather(VkCommandBuffer c,Job j,VkImage src,VkImage dst,const VkRenderPassBeginInfo& b,VkRenderPass resume,
                   const VkDescriptorBufferInfo *input,const VkBufferCopy *ranges,u32 count);
struct Lane {
    ChainStats batches;
    SourceStore sources;
    ResultCache<8,262144> recent;
    ResultCache<4,1048576> singles;
    u32 batchSerial[2];
    VkDevice device;
    VkBuffer buf;
    VkDeviceMemory mem;
    VkEvent ready,done;
    pthread_t tid;
    int fd,stop,failed;
    bool live,translated[7];
    u32 count[7],confirmed[7],rejected[7],routed[7],recorded[7];
    u8 *ptr,*result;
    bool open(){
        fd=socket(AF_VSOCK,SOCK_STREAM|SOCK_CLOEXEC,0);
        if(fd<0)return false;
        sockaddr_vm addr{};addr.svm_family=AF_VSOCK;addr.svm_cid=VMADDR_CID_HOST;addr.svm_port=5054;
        timeval t{2,0};
        setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&t,sizeof t);setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof t);
        if(connect(fd,(sockaddr*)&addr,sizeof addr))return false;
        VkBufferCreateInfo ci={VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};ci.size=Indirect+tape::Max*sizeof(VkDrawIndirectCommand);
        ci.usage=VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        if(D(vkCreateBuffer)(device,&ci,nullptr,&buf))return false;
        VkMemoryRequirements r;
        D(vkGetBufferMemoryRequirements)(device,buf,&r);
        u32 i=0,flags=VK_MEMORY_PROPERTY_HOST_COHERENT_BIT|VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
        while(i<hrMemory.memoryTypeCount && (!(r.memoryTypeBits&(1u<<i))||
            (hrMemory.memoryTypes[i].propertyFlags&flags)!=flags))i++;
        if(i==hrMemory.memoryTypeCount)return false;
        VkMemoryAllocateInfo ai={VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,nullptr,r.size,i};
        void *mapped=nullptr;
        if(D(vkAllocateMemory)(device,&ai,nullptr,&mem)||D(vkBindBufferMemory)(device,buf,mem,0)||
           D(vkMapMemory)(device,mem,0,VK_WHOLE_SIZE,0,&mapped))return false;
        ptr=(u8*)mapped;
        VkEventCreateInfo ev={VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
        if(D(vkCreateEvent)(device,&ev,nullptr,&ready)||D(vkCreateEvent)(device,&ev,nullptr,&done))return false;
        result=(u8*)malloc(MaxResult);
        if(!result||pthread_create(&tid,nullptr,thread,this))return false;
        live=true;logline("queue connected");return true;
    }
    void finish(){
        if(live){__atomic_store_n(&stop,1,__ATOMIC_RELEASE);pthread_join(tid,nullptr);}
        if(fd>=0)close(fd);
        if(ptr)D(vkUnmapMemory)(device,mem);
        if(buf)D(vkDestroyBuffer)(device,buf,nullptr);
        if(mem)D(vkFreeMemory)(device,mem,nullptr);
        if(ready)D(vkDestroyEvent)(device,ready,nullptr);
        if(done)D(vkDestroyEvent)(device,done,nullptr);
        recent.clear();singles.clear();sources.clear();free(result);
    }
    static void* thread(void *arg){
        auto l=(Lane*)arg;
        int idle=0;
        while(!__atomic_load_n(&l->stop,__ATOMIC_ACQUIRE)){
            if(D(vkGetEventStatus)(l->device,l->ready)!=VK_EVENT_SET){
                if(idle<1000)idle++;
                usleep(idle<200?50:idle<1000?200:1600);
                continue;
            }
            idle=0;
            D(vkResetEvent)(l->device,l->ready);
            l->run();
            D(vkSetEvent)(l->device,l->done);
        }
        return nullptr;
    }
    bool translate(u32 kind){
        if(translated[kind])return true;
        static constexpr int vertex[]={0,0,2,0,0,6,6},fragment[]={0,1,3,4,5,7,8};
        auto &vs=modules[vertex[kind]],&fs=modules[fragment[kind]];
        u32 header[32]={ModuleMagic,kind,vs.length,fs.length,(u32)(mode()>=4&&kind<=3)},ack=0;
        translated[kind]=vs.length&&fs.length&&hrg::transfer(fd,header,sizeof header,true)&&
           hrg::transfer(fd,vs.bytes,vs.length,true)&&hrg::transfer(fd,fs.bytes,fs.length,true)&&
           hrg::transfer(fd,&ack,sizeof ack,false)&&ack==ModuleMagic;
        if(translated[kind])logline("SPIR-V translated pair=%u",kind);
        return translated[kind];
    }
    void run(){
        if(*(const u32*)ptr==ChainMagic){runChain(this);return;}
        Job job;memcpy(&job,ptr,sizeof job);
        u32 kind=job.kind;
        if(job.magic!=DrawMagic||kind<1||kind>6||job.bytes>SendLimit||job.bytes<sizeof job||
           !job.w||!job.h||(u64)job.w*job.h>MaxResult/4)return;
        const size_t bytes=job.w*job.h*4;
        u32 reply[2]={};
        u64 start=now();
        if(__atomic_load_n(&failed,__ATOMIC_ACQUIRE))return;
        if(!job.compare&&!__atomic_load_n(&rejected[kind],__ATOMIC_ACQUIRE)&&
           singles.find(ptr,job.bytes,ptr+SendLimit,bytes)){
            memset(ptr+Indirect,0,sizeof(VkDrawIndirectCommand));
            if(singles.hits==1||!(singles.hits%64))
                logline("CACHE single=%u skipped=%llu",singles.hits,singles.saved);
            return;
        }
        const bool warm=translated[kind];
        if(!translate(kind)||!hrg::transfer(fd,ptr,job.bytes,true)||
           !hrg::transfer(fd,reply,sizeof reply,false)||reply[0]!=DrawMagic||
           !hrg::transfer(fd,result,bytes,false)){
            __atomic_store_n(&failed,1,__ATOMIC_RELEASE);
            logline("draw unavailable pair=%u fallback=original",kind);return;
        }
        u32 us=(now()-start)/1000;
        if((mode()==3||mode()==4) && warm && hrSlowDraw(us)){
            __atomic_store_n(&flow.holdUntil,now()+1000000000ULL,__ATOMIC_RELAXED);
        }
        if(job.compare){
            unsigned bad=0,peak=0,visible=0;
            for(size_t i=0;i<bytes;i++){
                unsigned diff=abs((int)result[i]-ptr[SendLimit+i]);
                if(diff>peak)peak=diff;
                if(diff>2)bad++;
                if((i&3)!=3&&result[i])visible++;
            }
            if(bad&&!__atomic_exchange_n(&rejected[kind],1,__ATOMIC_ACQ_REL))
                logline("mismatch pair=%u max=%u over2=%u fallback=original",kind,peak,bad);
            if(!bad && visible)__atomic_add_fetch(&confirmed[kind],1,__ATOMIC_RELEASE);
            u32 n=++count[kind];
            if(n<=4||!(n&(n-1))||bad||mode()==1||mode()==4)
                logline("compare pair=%u n=%u size=%ux%u rgb=%u max=%u over2=%u gpuUs=%u totalUs=%u",kind,n,job.w,job.h,visible,peak,bad,reply[1],us);
            return;
        }
        if(__atomic_load_n(&rejected[kind],__ATOMIC_ACQUIRE))return;
        // Only a complete host response replaces the original pixels and
        // empties the indirect draw. On failure, the prefilled arguments run.
        singles.put(ptr,job.bytes,result,bytes);
        memcpy(ptr+SendLimit,result,bytes);
        memset(ptr+Indirect,0,sizeof(VkDrawIndirectCommand));
        u32 n=++routed[kind];
        __atomic_add_fetch(&flow.returned,1,__ATOMIC_RELAXED);
        if(n<=2||!(n&(n-1))||n%250==0)
            logline("Apple draw pair=%u n=%u size=%ux%u gpuUs=%u totalUs=%u",kind,n,job.w,job.h,reply[1],us);
    }
};
static Lane *lane;
static bool offline;
static Lane *getLane(){
    storage.lock();
    if(!lane&&!offline){
        auto l=new Lane{};l->device=dev0;
        if(l->open())lane=l;
        else {l->finish();delete l;offline=true;logline("GPU queue unavailable");}
    }
    Lane *l=lane;storage.unlock();return l;
}
static Chain chains[8];
static void runChain(Lane *l){
    ChainHeader h;
    memcpy(&h,l->ptr,sizeof h);
    if(h.magic!=ChainMagic||(h.n!=6&&h.n!=7)||h.bytes>SendLimit||h.outputBytes>MaxResult||h.bytes<sizeof h+sizeof(Job)||
       h.mask>=(1u<<h.n)||!(h.mask&(1u<<(h.n-1)))||(h.check && h.mask!=(1u<<h.n)-1))return;
    if(__atomic_load_n(&l->failed,__ATOMIC_ACQUIRE))return;
    auto &stats=l->batches;
    u32 family=h.n==7;
    u64 t=now(),saved=0;
    u32 received=0;
    Job jobs[8]{};
    for(u32 i=0;i<h.n;i++){
        if(h.at[i]>h.bytes-sizeof(Job))return;
        auto &j=jobs[i];
        memcpy(&j,l->ptr+h.at[i],sizeof j);
        if(j.magic!=DrawMagic||j.kind<1||j.kind>3||!j.w||!j.h||
           j.w*(u64)j.h>MaxResult/4||h.out[i]>MaxResult-4*j.w*j.h)return;
        if(h.mask&(1u<<i))received+=4*j.w*j.h;
        if(!j.sw||!j.sh||j.sw>4096||j.sh>4096||j.source<sizeof j||j.source>h.bytes-h.at[i])return;
        if(i)saved+=4ull*j.sw*j.sh;
        if(!l->translate(j.kind)){
            logline("batch translate failed fallback=original");
            __atomic_store_n(&l->failed,1,__ATOMIC_RELEASE);return;
        }
    }
    if(received!=h.outputBytes)return;
    u32 reply[4]={};
    const bool cached=!h.check&&l->recent.find(l->ptr,h.bytes,l->result,h.outputBytes);
    if(!cached){
        bool reuse=false;
        const u32 first=h.at[0]+jobs[0].source,length=4*jobs[0].sw*jobs[0].sh;
        if(first>h.bytes||length>h.bytes-first)return;
        ChainHeader wire=h;
        // Compare runs exercise texture reuse too. Only whole-result caching
        // must be bypassed when checking every stage against the guest.
        wire.pad[0]=l->sources.identify(l->ptr+first,jobs[0].sw,jobs[0].sh,reuse);
        if(reuse){wire.pad[1]=first;wire.pad[2]=length;}
        // Do not change the original uncompressed key in guest storage.
        memcpy(l->ptr,&wire,sizeof wire);
        bool sent=reuse?hrg::transfer(l->fd,l->ptr,first,true)&&
            hrg::transfer(l->fd,l->ptr+first+length,h.bytes-first-length,true):
            hrg::transfer(l->fd,l->ptr,h.bytes,true);
        memcpy(l->ptr,&h,sizeof h);
        if(!sent||!hrg::transfer(l->fd,reply,sizeof reply,false)||reply[0]!=ChainMagic||
           reply[1]!=h.n||reply[2]!=h.outputBytes||!hrg::transfer(l->fd,l->result,h.outputBytes,false)){
            __atomic_store_n(&l->failed,1,__ATOMIC_RELEASE);
            logline("batch unavailable fallback=original");return;
        }
        if(!h.check)l->recent.put(l->ptr,h.bytes,l->result,h.outputBytes);
        stats.uploaded+=h.bytes-(reuse?length:0);
        stats.downloaded+=h.outputBytes;
        stats.savedUpload+=saved;
    }
    auto us=(now()-t)/1000;
    if(!cached)stats.elapsed+=us;
    if(h.check){
        u32 target=0,all=0,nonzero=0,peak=0,bad=0;
        for(u32 i=0;i<h.n;i++){
            const u32 bytes=jobs[i].w*jobs[i].h*4;
            auto got=l->result+target;auto want=l->ptr+SendLimit+h.out[i];
            for(u32 j=0;j<bytes;j++){
                u32 diff=abs((int)got[j]-want[j]);
                if(diff>peak)peak=diff;
                if(diff>2)bad++;
                if((j&3)!=3&&got[j])nonzero++;
            }
            target+=bytes;all+=bytes;
        }
        stats.checks++;stats.checkedSteps+=h.n;
        if(bad){
            stats.failed++;
            __atomic_store_n(&stats.blocked[family],1,__ATOMIC_RELEASE);
        }else if(nonzero)__atomic_add_fetch(&stats.matched[family],1,__ATOMIC_RELEASE);
        if(stats.checks<=6||!(stats.checks&(stats.checks-1))||(bad&&stats.failed<=5)||mode()==4)
            logline("BATCH check=%u steps=%u samples=%u rgb=%u max=%u over2=%u gpuUs=%u totalUs=%u",
                stats.checks,h.n,all,nonzero,peak,bad,reply[3],(u32)us);
    }else if(!__atomic_load_n(&stats.blocked[family],__ATOMIC_ACQUIRE)){
        u32 offset=0;
        for(u32 i=0;i<h.n;i++){
            u32 bytes=4*jobs[i].w*jobs[i].h;
            if(h.mask&(1u<<i)){
                memcpy(l->ptr+SendLimit+h.out[i],l->result+offset,bytes);
                offset+=bytes;
            }else if(!cached)stats.savedReturn+=bytes;
        }
        // Leave the original, fully populated indirect draws in place until
        // every requested texture has arrived and been copied.
        memset(l->ptr+Indirect,0,h.n*sizeof(VkDrawIndirectCommand));
        if(cached){
            if(l->recent.hits==1||!(l->recent.hits%32))
                logline("BATCH CACHE result=%u skipped=%llu",l->recent.hits,l->recent.saved);
            return;
        }
        stats.submitted++;stats.draws+=h.n;
        __atomic_add_fetch(&flow.returned,h.n,__ATOMIC_RELAXED);
        if(stats.submitted<=4||!(stats.submitted&(stats.submitted-1))||stats.submitted%100==0)
            logline("BATCH Apple batches=%u draws=%u steps=%u mask=%x gpuUs=%u totalUs=%u",
                stats.submitted,stats.draws,h.n,h.mask,reply[3],(u32)us);
    }
    const u32 total=stats.checks+stats.submitted;
    if(!(total&(total-1))||total%100==0){
        logline("BATCH CACHE texture=%u skipped=%llu result=%u resultBytes=%llu",l->sources.hits,l->sources.saved,l->recent.hits,l->recent.saved);
        logline("BATCH IO packets=%u steps=%u failed=%u sent=%llu received=%llu kept=%llu omitted=%llu waitUs=%llu",
                total,stats.draws+stats.checkedSteps,stats.failed,(unsigned long long)stats.uploaded,
                (unsigned long long)stats.downloaded,(unsigned long long)stats.savedUpload,
                (unsigned long long)stats.savedReturn,(unsigned long long)stats.elapsed);
    }
}

static void layout(VkCommandBuffer c,VkImage img,VkImageLayout from,VkImageLayout to){
    constexpr auto access=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
    VkImageMemoryBarrier m={VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,nullptr,access,access,from,to,
        VK_QUEUE_FAMILY_IGNORED,VK_QUEUE_FAMILY_IGNORED,img,{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
    barrier(c,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,access,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,access,1,&m);
}
static void submit(VkCommandBuffer c, Lane& l){
    D(vkCmdSetEvent)(c,l.ready,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    VkMemoryBarrier mem{VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,VK_ACCESS_HOST_WRITE_BIT,
                       VK_ACCESS_TRANSFER_READ_BIT|VK_ACCESS_INDIRECT_COMMAND_READ_BIT};
    D(vkCmdWaitEvents)(c,1,&l.done,VK_PIPELINE_STAGE_HOST_BIT,
            VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT,1,&mem,0,nullptr,0,nullptr);
    D(vkCmdResetEvent)(c,l.done,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
}
static bool encodeChain(VkCommandBuffer c,Chain& series,tape::Tape& stream){
    auto n=series.n;
    if((n!=6&&n!=7)||stream.used!=n*15)return false;
    u32 family=n==7;
    Lane *l=getLane();
    if(!l||__atomic_load_n(&l->failed,__ATOMIC_ACQUIRE))return false;
    auto &stats=l->batches;
    if(mode()!=5&&__atomic_load_n(&stats.blocked[family],__ATOMIC_ACQUIRE))return false;
    bool check=mode()==5||__atomic_load_n(&stats.matched[family],__ATOMIC_ACQUIRE)<3||
        !(__atomic_add_fetch(&l->batchSerial[family],1,__ATOMIC_RELAXED)%64);
    ChainHeader h{ChainMagic,n,sizeof(ChainHeader),0,(u32)check};
    u32 written=0;
    for(u32 i=0;i<n;i++){
        auto &step=series.steps[i];auto &j=step.job;
        if(j.kind!=(i==n-1?3:i==5?2:1))return false;
        j.compare=check;
        h.at[i]=h.bytes;
        h.out[i]=written;
        h.bytes+=(i==0?j.bytes:j.source);
        h.bytes=(h.bytes+15)&~15u;
        u32 bytes=4*j.w*j.h;
        written+=bytes;
        if(h.bytes>SendLimit||written>MaxResult)return false;
        bool retain=true;
        if(!check)for(u32 k=i+1;k<n;k++)if(series.steps[k].dst==step.dst)retain=false;
        if(retain){h.mask|=1u<<i;h.outputBytes+=bytes;}
    }
    __atomic_add_fetch(check?&flow.checks:&flow.offered,n,__ATOMIC_RELAXED);
    // There are no buffer writes or buffer barriers between the draws.
    // Stage the constants once and only the first image. All later sources
    // are the immediately preceding render targets in this command buffer.
    for(u32 i=0;i<n;i++){
        auto &item=series.steps[i];auto &j=item.job;
        if(i)for(u32 k=15*i;k<15*i+14;k++)stream.calls[k].issue(c);
        if(check)D(vkCmdDraw)(c,6,1,0,j.iid);
        D(vkCmdEndRenderPass)(c);
        if(!i){
            layout(c,item.src,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            D(vkCmdUpdateBuffer)(c,l->buf,0,sizeof h,&h);
            for(u32 k=0;k<n;k++){
                auto &part=series.steps[k];
                D(vkCmdUpdateBuffer)(c,l->buf,h.at[k],sizeof(Job),&part.job);
                for(u32 b=0;b<part.parts;b++){
                    auto range=part.copies[b];range.dstOffset+=h.at[k];
                    D(vkCmdCopyBuffer)(c,part.buffers[b],l->buf,1,&range);
                }
                if(!check){
                    D(vkCmdUpdateBuffer)(c,l->buf,Indirect+k*sizeof(VkDrawIndirectCommand),sizeof(VkDrawIndirectCommand),&part.fallback);
                    D(vkCmdFillBuffer)(c,l->buf,SendLimit+h.out[k],4*part.job.w*part.job.h,series.initialClear[k]);
                }
            }
            VkBufferImageCopy first{};first.bufferOffset=h.at[0]+j.source;
            first.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};first.imageExtent={j.sw,j.sh,1};
            D(vkCmdCopyImageToBuffer)(c,item.src,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,l->buf,1,&first);
            layout(c,item.src,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            if(!check){
                barrier(c,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_HOST_BIT,VK_ACCESS_HOST_READ_BIT|VK_ACCESS_HOST_WRITE_BIT);
                submit(c,*l);
            }
        }
        VkBufferImageCopy copy{};copy.bufferOffset=SendLimit+h.out[i];
        copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={j.w,j.h,1};
        if(check){
            layout(c,item.dst,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            D(vkCmdCopyImageToBuffer)(c,item.dst,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,l->buf,1,&copy);
            layout(c,item.dst,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            if(i==n-1){
                barrier(c,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_HOST_BIT,VK_ACCESS_HOST_READ_BIT);
                submit(c,*l);
            }
        }else{
            layout(c,item.dst,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            D(vkCmdCopyBufferToImage)(c,l->buf,item.dst,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
            layout(c,item.dst,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        }
        auto info=item.info;info.pClearValues=&item.clear;
        D(vkCmdBeginRenderPass)(c,&info,VK_SUBPASS_CONTENTS_INLINE);
        if(!check)D(vkCmdDrawIndirect)(c,l->buf,Indirect+i*sizeof(VkDrawIndirectCommand),1,sizeof(VkDrawIndirectCommand));
    }
    return true;
}

static bool gather(VkCommandBuffer c,Job j,VkImage src,VkImage dst,const VkRenderPassBeginInfo& b,VkRenderPass resume,
                   const VkDescriptorBufferInfo *input,const VkBufferCopy *ranges,u32 count){
    if(hrQueueFamily!=0 || src==dst)return false;
    auto *t=tape::get(c);
    if(!t&&j.kind!=1)return false;
    u32 clear=0;
    for(int i=0;i<4;i++){
        if(j.clear.float32[i]==1.f)clear|=255u<<(8*i);
        else if(j.clear.float32[i]!=0.f)return false;
    }
    if(!t){
        t=tape::open(c);if(!t)return false;
        chains[t-tape::slots].n=0;
    }
    auto &group=chains[t-tape::slots];
    const u32 index=group.n;
    if(index>=7||t->used!=index*15+14)return false;
    if(index){
        auto &previous=group.steps[index-1];auto r=t->calls+15*index;
        if(previous.dst!=src||previous.job.w!=j.sw||previous.job.h!=j.sh||r[tape::SAMPLE].image.image!=src||
           r[tape::TARGET].image.image!=dst||src==dst)return false;
    }
    auto &item=group.steps[index];item.job=j;item.src=src;item.dst=dst;
    item.parts=count;
    for(u32 k=0;k<count;k++){item.buffers[k]=input[k].buffer;item.copies[k]=ranges[k];}
    item.info=b;item.info.renderPass=resume;item.info.pClearValues=nullptr;item.clear=b.pClearValues[0];
    item.fallback={6,1,0,j.iid};
    group.initialClear[index]=clear;
    auto *mark=t->append(tape::DRAW);mark->a=j.iid;
    group.n++;
    if(j.kind==3||group.n==7){
        if(encodeChain(c,group,*t))t->release();else t->replay(c);
    }
    return true;
}
static void closeLane(VkDevice d){
    storage.lock();
    if(lane&&lane->device==d){lane->finish();delete lane;lane=nullptr;}
    if(d==dev0) {
        ids.clear();pipelines.clear();framebuffers.clear();passes.clear();
        images.clear();views.clear();samplers.clear();descriptors.clear();states.clear();sizes.clear();
    }
    storage.unlock();
}
static bool draw(VkCommandBuffer c,u32 v,u32 n,u32 first,u32 instance){
    flow.sample();
    State s=states.read(c);
    if(!s.eligible||!mode())return false;
    s.eligible=false;states.put(c,s);
    auto &ctx=cmd_of(c);
    const u32 kind=kindOf(pipelines.read(ctx.pipe));
    // Pair 4 can drift later in the animation. Retain it only for side-by-side diagnostics.
    if(kind==4&&mode()!=2)return false;
    if(!kind||v!=6||n!=1||first||instance>=4096||!hrOneQueue||!ctx.has_vp||!ctx.has_sc)return false;
    auto &b=ctx.b;
    auto fb=framebuffers.read(b.framebuffer);
    auto rp=passes.read(b.renderPass);
    auto dst=views.read(fb.view);
    auto a=images.read(dst.image);
    auto base=descriptors.read(s.sets[0]);
    auto u=descriptors.read(s.sets[2]);
    auto sample=descriptors.read(s.sets[3]).tex;
    auto texture=views.read(sample.imageView);auto image=images.read(texture.image);
    auto sampler=samplers.read(sample.sampler);
    const bool overlay=kind>=5;
    const u32 w=a.w,h=a.h;
    const u32 rw=ctx.sc.extent.width,rh=ctx.sc.extent.height;
    if(!rp.resume||rp.load!=overlay||!w||!h||b.pNext||(!overlay&&(!b.clearValueCount||!b.pClearValues))||
       a.fmt!=37||dst.fmt!=37||fb.count!=1||fb.layers!=1||fb.width!=w||fb.height!=h||
       b.renderArea.extent.width!=w||b.renderArea.extent.height!=h||b.renderArea.offset.x||b.renderArea.offset.y||
       ctx.sc.offset.x<0||ctx.sc.offset.y<0||!rw||!rh||
       ctx.sc.offset.x+(u64)rw>w||ctx.sc.offset.y+(u64)rh>h||(!overlay&&(rw!=w||rh!=h))||
       ctx.vp.width!=w||ctx.vp.height!=h||ctx.vp.x!=0||ctx.vp.y!=0||
       dst.level||dst.layer||a.layers!=1||a.samples!=1||(a.usage&3)!=3||
       !texture.image||texture.image==dst.image||texture.level||texture.layer||image.samples!=1||
       image.layers!=1||image.fmt!=37||texture.fmt!=37||!(image.usage&1)||
       sample.imageLayout!=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL||
       sampler.min!=1||sampler.mag!=1||sampler.u!=2||sampler.v!=2||
       !image.w||!image.h||image.w>4096||image.h>4096||w>4096||h>4096||rw*rh*4>MaxResult)return false;
    Job j{};j.magic=DrawMagic;j.kind=kind;j.sw=image.w;j.sh=image.h;j.w=rw;j.h=rh;j.iid=instance;
    if(!overlay)j.clear=b.pClearValues[0].color;
    j.x=ctx.sc.offset.x;j.y=ctx.sc.offset.y;j.viewport=w|(h<<16);
    for(int i=0;i<ctx.npush;i++){
        auto &p=ctx.push[i];
        if(p.o<32&&p.n<=32-p.o)memcpy(j.push+p.o,p.v,p.n);
    }
    VkDescriptorBufferInfo inputs[7]={{s.vertex,s.offset,24},base.buffers[0],base.buffers[2],base.buffers[3],
        u.buffers[0],u.buffers[1],u.buffers[2]};
    const u32 required[7]={24,(instance+1)*80,48,48,48,kind==2?48u:kind==1?8u:4u,48};
    const int nb=overlay?5:kind==2?6:7;
    VkBufferCopy ranges[7]{};
    u32 pos=sizeof j;
    for(int i=0;i<nb;i++){
        auto &q=inputs[i];
        auto length=sizes.read(q.buffer);
        if(!length||q.offset>=length||q.offset%4||!q.buffer)return false;
        u64 len=q.range==VK_WHOLE_SIZE?length-q.offset:q.range;
        if(len<required[i]||len>length-q.offset||len>262144||len%4)return false;
        ranges[i]={q.offset,pos,len};
        pos+=(u32(len)+15)&~15u;
    }
    j.vertex=ranges[0].dstOffset;
    for(int i=0;i<3;i++){j.base[i]=ranges[1+i].dstOffset;j.uniform[i]=ranges[4+i].dstOffset;}
    j.source=pos;j.bytes=pos+4*image.w*image.h+(overlay?rw*rh*4:0);
    if(j.bytes>SendLimit)return false;
    __atomic_add_fetch(&flow.eligible,1,__ATOMIC_RELAXED);
    if(mode()>=4){
        if(kind>=1&&kind<=3)return gather(c,j,texture.image,dst.image,b,rp.resume,inputs,ranges,nb);
        tape::cancel(c);
        if(mode()==5)return false;
    }
    if(mode()>=3){
        if(!hrLargeDraw(rw,rh)){
            __atomic_add_fetch(&flow.tiny,1,__ATOMIC_RELAXED);
            return false;
        }
        if(now()<__atomic_load_n(&flow.holdUntil,__ATOMIC_RELAXED)){
            __atomic_add_fetch(&flow.limited,1,__ATOMIC_RELAXED);
            return false;
        }
    }
    Lane *l=getLane();
    if(!l||__atomic_load_n(&l->failed,__ATOMIC_ACQUIRE))return false;
    bool rejected=__atomic_load_n(&l->rejected[kind],__ATOMIC_ACQUIRE);
    if(mode()!=2&&rejected)return false;
    j.compare=mode()==2 || (__atomic_add_fetch(&l->recorded[kind],1,__ATOMIC_RELAXED)%128)==0 ||__atomic_load_n(&l->confirmed[kind],__ATOMIC_ACQUIRE)<3;
    __atomic_add_fetch(j.compare?&flow.checks:&flow.offered,1,__ATOMIC_RELAXED);
    if(j.compare&&!overlay)D(vkCmdDraw)(c,v,n,first,instance);
    D(vkCmdEndRenderPass)(c);
    auto transition=[&](VkImage img,VkImageLayout from,VkImageLayout to){
        VkImageMemoryBarrier t={VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,nullptr,
            VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT,VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT,
            from,to,VK_QUEUE_FAMILY_IGNORED,VK_QUEUE_FAMILY_IGNORED,img,{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
        barrier(c,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT,
               VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT,1,&t);
    };
    transition(texture.image,sample.imageLayout,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    transition(dst.image,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkDrawIndirectCommand original{v,n,first,instance};
    D(vkCmdUpdateBuffer)(c,l->buf,0,sizeof j,&j);
    if(!j.compare)D(vkCmdUpdateBuffer)(c,l->buf,Indirect,sizeof original,&original);
    for(int i=0;i<nb;i++)D(vkCmdCopyBuffer)(c,inputs[i].buffer,l->buf,1,ranges+i);
    VkBufferImageCopy from{};from.bufferOffset=pos;
    from.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};from.imageExtent={image.w,image.h,1};
    D(vkCmdCopyImageToBuffer)(c,texture.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,l->buf,1,&from);
    VkBufferImageCopy to=from;to.bufferOffset=SendLimit;to.imageOffset={(int)j.x,(int)j.y,0};to.imageExtent={rw,rh,1};
    if(overlay) {
        // For LOAD+blend preserve the exact rectangles underneath this draw.
        VkBufferImageCopy previous=to;previous.bufferOffset=pos+4*image.w*image.h;
        D(vkCmdCopyImageToBuffer)(c,dst.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,l->buf,1,&previous);
        if(j.compare){
            transition(dst.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            VkRenderPassBeginInfo originalPass=b;originalPass.renderPass=rp.resume;
            D(vkCmdBeginRenderPass)(c,&originalPass,VK_SUBPASS_CONTENTS_INLINE);
            D(vkCmdDraw)(c,v,n,first,instance);
            D(vkCmdEndRenderPass)(c);
            transition(dst.image,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        }
    }
    D(vkCmdCopyImageToBuffer)(c,dst.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,l->buf,1,&to);
    transition(texture.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,sample.imageLayout);
    barrier(c,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_HOST_BIT,
            VK_ACCESS_HOST_READ_BIT|VK_ACCESS_HOST_WRITE_BIT);
    D(vkCmdSetEvent)(c,l->ready,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    VkMemoryBarrier mem{VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,VK_ACCESS_HOST_WRITE_BIT,
                       VK_ACCESS_TRANSFER_READ_BIT|VK_ACCESS_INDIRECT_COMMAND_READ_BIT};
    D(vkCmdWaitEvents)(c,1,&l->done,VK_PIPELINE_STAGE_HOST_BIT,
            VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT,1,&mem,0,nullptr,0,nullptr);
    D(vkCmdResetEvent)(c,l->done,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    if(!j.compare){
        transition(dst.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        D(vkCmdCopyBufferToImage)(c,l->buf,dst.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&to);
        transition(dst.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    }else transition(dst.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    VkRenderPassBeginInfo next=b;
    next.renderPass=rp.resume;
    D(vkCmdBeginRenderPass)(c,&next,VK_SUBPASS_CONTENTS_INLINE);
    if(!j.compare)D(vkCmdDrawIndirect)(c,l->buf,Indirect,1,sizeof original);
    return true;
}
}
