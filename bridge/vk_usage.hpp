// HR_VK_USAGE=1: what a program asks of Vulkan, to size the work of drawing it elsewhere. Counts and state only.
// Every function handed out by the two GetProcAddr calls goes through a small stub that counts the call and
// jumps on. Shader modules are noted by a hash of their code and its length, graphics pipelines by the state
// they are built with, draws by pipeline. Every two seconds the changes go to /data/log/hr-vk-usage:
//   VKU time pid name  function:calls,...      (#passPixels and #pass_WxH: the areas render passes cover)
//   VKS time pid name  hash=.. bytes=..        (a shader module not seen before)
//   VKP time pid name  id=N <state>            (a pipeline state not seen before)
//   VKD time pid name  id:draws:instanced:vertices,...
// Statistics only. This path never exports shader bytecode or image data.
#pragma once
extern "C" {
__attribute__((used)) unsigned long long hr_usage_count[1024];
__attribute__((used)) void *hr_usage_target[1024];
extern const char hr_usage_stubs[];
}
// A stub knows its number by where it stands. x9, x10, x16 and x17 carry nothing into a call.
__asm__(R"(
    .pushsection .text.hr_usage,"ax",%progbits
    .balign 8
    .globl hr_usage_stubs
    .hidden hr_usage_stubs
hr_usage_stubs:
    .rept 1024
    adr x17, .
    b 1f
    .endr
1:  adrp x16, hr_usage_stubs
    add x16, x16, :lo12:hr_usage_stubs
    sub x17, x17, x16
    adrp x16, hr_usage_count
    add x16, x16, :lo12:hr_usage_count
    add x16, x16, x17
2:  ldxr x9, [x16]
    add x9, x9, #1
    stxr w10, x9, [x16]
    cbnz w10, 2b
    adrp x16, hr_usage_target
    add x16, x16, :lo12:hr_usage_target
    add x16, x16, x17
    ldar x16, [x16]
    br x16
    .popsection
)");
namespace hrusage {
constexpr u32 Names=1024,States=768,Sizes=48;
static char names[Names][60];
static u32 used;
static Lock mutex;
static int level(){
    static const int enabled=[](){
        const char *value=getenv("HR_VK_USAGE");
        return value && !strcmp(value,"1");
    }();
    return enabled;
}
static PFN_vkVoidFunction counted(const char *n,PFN_vkVoidFunction f,int device){
    if(!f||!level())return f;
    char key[60]={};
    snprintf(key,sizeof key,"%s%s",n,device?"":"@instance");
    mutex.lock();
    u32 i=0;
    while(i<used&&strcmp(names[i],key))i++;
    if(i==Names){mutex.unlock();return f;}
    if(i==used){memcpy(names[i],key,sizeof key);__atomic_store_n(&used,i+1,__ATOMIC_RELEASE);}
    __atomic_store_n(&hr_usage_target[i],(void*)f,__ATOMIC_RELEASE);
    mutex.unlock();
    return (PFN_vkVoidFunction)(hr_usage_stubs+8*i);
}
static void line(const char *kind,const char *text){
    char comm[32]={},out[1700];
    int f=open("/proc/self/comm",O_RDONLY|O_CLOEXEC);
    if(f>=0){read(f,comm,sizeof comm-1);close(f);comm[strcspn(comm,"\r\n")]=0;}
    for(char *c=comm;*c;c++)if(*c==' ')*c='_';
    int n=snprintf(out,sizeof out,"%s %llu %d %s %s\n",kind,(unsigned long long)(now()/1000),getpid(),comm,text);
    int log=open("/data/log/hr-vk-usage",O_CREAT|O_APPEND|O_WRONLY|O_CLOEXEC,0600);
    if(log<0)return;
    write(log,out,n<(int)sizeof out?n:(int)sizeof out-1);
    close(log);
}
static vdraw::Map<VkShaderModule,u32> modules;
static u32 seen[4096],nseen;
static void code(const VkShaderModuleCreateInfo *c,u32 key){
    mutex.lock();
    u32 i=0;
    while(i<nseen&&seen[i]!=key)i++;
    bool fresh=i==nseen&&nseen<4096;
    if(fresh)seen[nseen++]=key;
    mutex.unlock();
    if(!fresh)return;
    char text[96];
    snprintf(text,sizeof text,"hash=%08x bytes=%zu",key,c->codeSize);
    line("VKS",text);
}
static void shader(VkShaderModule m,const VkShaderModuleCreateInfo *c){
    if(!level()||!c||!c->pCode||c->codeSize>(4u<<20))return;
    u32 key=vdraw::hash(c->pCode,c->codeSize);
    modules.put(m,key?key:1);
    code(c,key);
}
struct State {u32 key;u64 draws,instanced,vertices,told[3];};
static State states[States];
static u32 nstates;
static vdraw::Map<VkPipeline,u32> pipelines;
static void pipeline(VkPipeline p,const VkGraphicsPipelineCreateInfo& ci){
    if(!level())return;
    char text[1536];
    u32 vs=0,fs=0,other=0;
    for(u32 i=0;i<ci.stageCount&&ci.pStages;i++){
        auto &s=ci.pStages[i];
        u32 key=modules.read(s.module);
        if(!s.module)if(auto *in=(const VkShaderModuleCreateInfo*)find(s.pNext,VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO)){
            key=vdraw::hash(in->pCode,in->codeSize);code(in,key);
        }
        if(s.stage==VK_SHADER_STAGE_VERTEX_BIT)vs=key;
        else if(s.stage==VK_SHADER_STAGE_FRAGMENT_BIT)fs=key;
        else other++;
    }
    int at=snprintf(text,sizeof text,"vs=%08x fs=%08x other=%u topo=%d",vs,fs,other,
                    ci.pInputAssemblyState?(int)ci.pInputAssemblyState->topology:-1);
    if(auto v=ci.pVertexInputState){
        at+=snprintf(text+at,sizeof text-at," bindings=%u",v->vertexBindingDescriptionCount);
        for(u32 i=0;i<v->vertexBindingDescriptionCount&&i<4;i++)
            at+=snprintf(text+at,sizeof text-at,"%c%u/%d",i?',':':',v->pVertexBindingDescriptions[i].stride,(int)v->pVertexBindingDescriptions[i].inputRate);
        at+=snprintf(text+at,sizeof text-at," attrs=%u",v->vertexAttributeDescriptionCount);
        for(u32 i=0;i<v->vertexAttributeDescriptionCount&&i<8;i++)
            at+=snprintf(text+at,sizeof text-at,"%c%d",i?',':':',(int)v->pVertexAttributeDescriptions[i].format);
    }else at+=snprintf(text+at,sizeof text-at," bindings=none");
    if(auto b=ci.pColorBlendState){
        at+=snprintf(text+at,sizeof text-at," targets=%u logic=%d",b->attachmentCount,(int)b->logicOpEnable);
        for(u32 i=0;i<b->attachmentCount&&i<2&&b->pAttachments;i++){
            auto &a=b->pAttachments[i];
            at+=snprintf(text+at,sizeof text-at," blend=%d:%d,%d,%d/%d,%d,%d mask=%x",(int)a.blendEnable,(int)a.srcColorBlendFactor,
                         (int)a.dstColorBlendFactor,(int)a.colorBlendOp,(int)a.srcAlphaBlendFactor,(int)a.dstAlphaBlendFactor,(int)a.alphaBlendOp,a.colorWriteMask);
        }
    }
    if(auto d=ci.pDepthStencilState)
        at+=snprintf(text+at,sizeof text-at," depth=%d%d stencil=%d",(int)d->depthTestEnable,(int)d->depthWriteEnable,(int)d->stencilTestEnable);
    if(auto r=ci.pRasterizationState)
        at+=snprintf(text+at,sizeof text-at," cull=%d poly=%d discard=%d",(int)r->cullMode,(int)r->polygonMode,(int)r->rasterizerDiscardEnable);
    if(auto m=ci.pMultisampleState)at+=snprintf(text+at,sizeof text-at," samples=%d",(int)m->rasterizationSamples);
    if(auto d=ci.pDynamicState){
        at+=snprintf(text+at,sizeof text-at," dynamic");
        for(u32 i=0;i<d->dynamicStateCount&&i<12;i++)at+=snprintf(text+at,sizeof text-at,"%c%d",i?',':'=',(int)d->pDynamicStates[i]);
    }
    at+=snprintf(text+at,sizeof text-at," renderpass=%d subpass=%u",ci.renderPass?1:0,ci.subpass);
    u32 key=vdraw::hash(text,(size_t)at);
    mutex.lock();
    u32 i=0;
    while(i<nstates&&states[i].key!=key)i++;
    bool fresh=i==nstates&&nstates<States;
    if(fresh && nstates<States-1)states[nstates++].key=key;
    mutex.unlock();
    if(i>=States-1)return;
    pipelines.put(p,i+1);
    if(!fresh)return;
    char full[1580];
    snprintf(full,sizeof full,"id=%u %s",i,text);
    line("VKP",full);
}
static inline void draw(VkCommandBuffer c,u32 vertices,u32 instances,bool){
    if(!level())return;
    u32 i=pipelines.read(cmd_of(c).pipe);
    auto &s=states[i?i-1:States-1]; // the last row: a pipeline made some other way
    __atomic_add_fetch(&s.draws,1,__ATOMIC_RELAXED);
    if(instances>1)__atomic_add_fetch(&s.instanced,1,__ATOMIC_RELAXED);
    __atomic_add_fetch(&s.vertices,(u64)vertices*instances,__ATOMIC_RELAXED);
}
static u64 passPixels,toldPixels;
static struct Size {u32 w,h;u64 n,told;} sizes[Sizes];
static inline void pass(const VkRenderPassBeginInfo *b){
    if(!level()||!b)return;
    u32 w=b->renderArea.extent.width,h=b->renderArea.extent.height;
    __atomic_add_fetch(&passPixels,(u64)w*h,__ATOMIC_RELAXED);
    mutex.lock();
    for(auto &s:sizes){
        if(!s.n){s.w=w;s.h=h;}
        if(s.w==w&&s.h==h){s.n++;break;}
    }
    mutex.unlock();
}
static void tick(){
    static u64 next,told[Names];
    if(!level())return;
    u64 t=now(),due=__atomic_load_n(&next,__ATOMIC_RELAXED);
    if(t<due||!__atomic_compare_exchange_n(&next,&due,t+2000000000ULL,false,__ATOMIC_RELAXED,__ATOMIC_RELAXED))return;
    char text[1000];int at=0;
    auto item=[&](const char *kind,const char *fmt,auto... v){
        at+=snprintf(text+at,sizeof text-at,fmt,v...);
        if(at>880){line(kind,text);at=0;}
        else text[at++]=',',text[at]=0;
    };
    auto flush=[&](const char *kind){if(at){text[at-1]=0;line(kind,text);at=0;}};
    u32 n=__atomic_load_n(&used,__ATOMIC_ACQUIRE);
    for(u32 i=0;i<n;i++){
        u64 v=__atomic_load_n(&hr_usage_count[i],__ATOMIC_RELAXED);
        if(v!=told[i]){item("VKU","%s:%llu",names[i],(unsigned long long)(v-told[i]));told[i]=v;}
    }
    u64 px=__atomic_load_n(&passPixels,__ATOMIC_RELAXED);
    if(px!=toldPixels){item("VKU","#passPixels:%llu",(unsigned long long)(px-toldPixels));toldPixels=px;}
    Size current[Sizes];
    mutex.lock();
    memcpy(current,sizes,sizeof sizes);
    for(auto &s:sizes)s.told=s.n;
    mutex.unlock();
    for(auto &s:current)if(s.n!=s.told){item("VKU","#pass_%ux%u:%llu",s.w,s.h,(unsigned long long)(s.n-s.told));s.told=s.n;}
    flush("VKU");
    for(u32 i=0;i<States;i++){
        auto &s=states[i];
        auto draws=__atomic_load_n(&s.draws,__ATOMIC_RELAXED);
        if(draws==s.told[0])continue;
        auto instanced=__atomic_load_n(&s.instanced,__ATOMIC_RELAXED);
        auto vertices=__atomic_load_n(&s.vertices,__ATOMIC_RELAXED);
        item("VKD","%u:%llu:%llu:%llu",i,(unsigned long long)(draws-s.told[0]),(unsigned long long)(instanced-s.told[1]),
             (unsigned long long)(vertices-s.told[2]));
        s.told[0]=draws;s.told[1]=instanced;s.told[2]=vertices;
    }
    flush("VKD");
}
}
