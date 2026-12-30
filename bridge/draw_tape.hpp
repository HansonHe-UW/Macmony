// A bounded look-ahead for the exact single-attachment filter sequence.
// The normal wrappers still update their shadow state. Only the underlying
// driver calls are held. On any unexpected operation, replay them in order.
#pragma once
namespace tape {
enum Op { END, SAMPLE, TARGET, BEGIN, VIEW, PC, SET, PIPE, SET2, SET3, PC2, PC3, SCISSOR, VERTEX, DRAW };
struct Record {
    Op op;
    u32 a,b,d;
    VkPipelineLayout layout;
    union {
        VkImageMemoryBarrier image;
        struct { VkRenderPassBeginInfo info;VkClearValue color; } begin;
        VkViewport viewport;
        VkRect2D rect;
        u8 bytes[64];
        VkDescriptorSet set;
        VkPipeline pipe;
        struct {VkBuffer buffer;VkDeviceSize offset;} vertex;
    };
    void issue(VkCommandBuffer c)const{
        switch(op){
        case END:D(vkCmdEndRenderPass)(c);break;
        case SAMPLE:case TARGET:D(vkCmdPipelineBarrier)(c,a,b,d,0,nullptr,0,nullptr,1,&image);break;
        case BEGIN:{auto info=begin.info;info.pClearValues=&begin.color;D(vkCmdBeginRenderPass)(c,&info,VK_SUBPASS_CONTENTS_INLINE);break;}
        case VIEW:D(vkCmdSetViewport)(c,0,1,&viewport);break;
        case SCISSOR:D(vkCmdSetScissor)(c,0,1,&rect);break;
        case PIPE:D(vkCmdBindPipeline)(c,VK_PIPELINE_BIND_POINT_GRAPHICS,pipe);break;
        case SET:case SET2:case SET3:D(vkCmdBindDescriptorSets)(c,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,a,1,&set,0,nullptr);break;
        case PC:case PC2:case PC3:D(vkCmdPushConstants)(c,layout,a,b,d,bytes);break;
        case VERTEX:D(vkCmdBindVertexBuffers)(c,0,1,&vertex.buffer,&vertex.offset);break;
        case DRAW:D(vkCmdDraw)(c,6,1,0,a);break;
        }
    }
};
constexpr u32 Max=8;
static u32 active;
struct Tape {
    VkCommandBuffer owner;
    Record calls[Max*15];
    u32 used;
    Record* append(Op op){
        if(used==Max*15||op!=used%15)return nullptr;
        Record *p=calls+used++;p->op=op;return p;
    }
    void release(){
        used=0;__atomic_store_n(&owner,VK_NULL_HANDLE,__ATOMIC_RELEASE);
        __atomic_sub_fetch(&active,1,__ATOMIC_RELAXED);
    }
    void replay(VkCommandBuffer c){
        calls[14].issue(c);
        for(u32 i=15;i<used;i++)calls[i].issue(c);
        release();
    }
};
static Tape slots[8];
static Tape *get(VkCommandBuffer c){
    if(!__atomic_load_n(&active,__ATOMIC_RELAXED))return nullptr;
    for(auto &t:slots)if(__atomic_load_n(&t.owner,__ATOMIC_ACQUIRE)==c)return &t;
    return nullptr;
}
static Tape *open(VkCommandBuffer c){
    for(auto &t:slots){
        VkCommandBuffer nil=VK_NULL_HANDLE;
        if(__atomic_compare_exchange_n(&t.owner,&nil,c,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)){
            __atomic_add_fetch(&active,1,__ATOMIC_RELAXED);
            t.used=14;return &t;
        }
    }
    return nullptr;
}
static void discard(VkCommandBuffer c){if(auto *t=get(c))t->release();}
static void cancel(VkCommandBuffer c){if(auto *t=get(c))t->replay(c);}
static Record *hold(VkCommandBuffer c,Op op,bool valid=true){
    if(auto *t=get(c)){
        if(valid)if(auto *rec=t->append(op))return rec;
        t->replay(c);
    }
    return nullptr;
}
static void end(VkCommandBuffer c){
    if(!hold(c,END))D(vkCmdEndRenderPass)(c);
}
static void barrier(VkCommandBuffer c,VkPipelineStageFlags a,VkPipelineStageFlags b,VkDependencyFlags flags,
                    u32 nm,const VkMemoryBarrier *m,u32 nb,const VkBufferMemoryBarrier *buf,u32 ni,const VkImageMemoryBarrier *im){
    bool valid=!nm&&!nb&&ni==1&&!im->pNext&&im->srcQueueFamilyIndex==im->dstQueueFamilyIndex&&
        (im->srcQueueFamilyIndex==0||im->srcQueueFamilyIndex==VK_QUEUE_FAMILY_IGNORED)&&im->subresourceRange.aspectMask==VK_IMAGE_ASPECT_COLOR_BIT&&
        im->subresourceRange.baseMipLevel==0&&im->subresourceRange.baseArrayLayer==0;
    const bool sample=valid&&im->oldLayout==VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL&&im->newLayout==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    const bool target=valid&&im->newLayout==VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL&&
        (im->oldLayout==VK_IMAGE_LAYOUT_UNDEFINED||im->oldLayout==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if(auto *r=hold(c,sample?SAMPLE:TARGET,sample||target)){r->image=*im;r->a=a;r->b=b;r->d=flags;return;}
    D(vkCmdPipelineBarrier)(c,a,b,flags,nm,m,nb,buf,ni,im);
}
static void begin(VkCommandBuffer c,const VkRenderPassBeginInfo *info,VkSubpassContents contents){
    if(auto *r=hold(c,BEGIN,contents==VK_SUBPASS_CONTENTS_INLINE&&!info->pNext&&info->clearValueCount==1&&info->pClearValues)){
        r->begin.info=*info;r->begin.info.pClearValues=nullptr;r->begin.color=info->pClearValues[0];return;
    }
    D(vkCmdBeginRenderPass)(c,info,contents);
}
static void bind(VkCommandBuffer c,VkPipelineBindPoint b,VkPipeline pipeline){
    if(auto *r=hold(c,PIPE,b==VK_PIPELINE_BIND_POINT_GRAPHICS)){r->pipe=pipeline;return;}
    D(vkCmdBindPipeline)(c,b,pipeline);
}
static void set(VkCommandBuffer c,VkPipelineBindPoint b,VkPipelineLayout layout,u32 start,u32 n,const VkDescriptorSet *sets,u32 k,const u32 *off){
    auto *t=get(c);u32 at=t?t->used%15:0;
    if(auto *r=hold(c,at==SET2?SET2:at==SET3?SET3:SET,n==1&&!k&&b==VK_PIPELINE_BIND_POINT_GRAPHICS)){
        r->a=start;r->layout=layout;r->set=*sets;return;
    }
    D(vkCmdBindDescriptorSets)(c,b,layout,start,n,sets,k,off);
}
static void vertex(VkCommandBuffer c,u32 start,u32 count,const VkBuffer *buf,const VkDeviceSize *off){
    if(auto *r=hold(c,VERTEX,!start&&count==1)){r->vertex={*buf,*off};return;}
    D(vkCmdBindVertexBuffers)(c,start,count,buf,off);
}
static void viewport(VkCommandBuffer c,u32 start,u32 count,const VkViewport *v){
    if(auto *r=hold(c,VIEW,!start&&count==1)){r->viewport=*v;return;}
    D(vkCmdSetViewport)(c,start,count,v);
}
static void scissor(VkCommandBuffer c,u32 start,u32 count,const VkRect2D *v){
    if(auto *r=hold(c,SCISSOR,!start&&count==1)){r->rect=*v;return;}
    D(vkCmdSetScissor)(c,start,count,v);
}
static void push(VkCommandBuffer c,VkPipelineLayout layout,VkShaderStageFlags stage,u32 off,u32 n,const void *p){
    auto *t=get(c);u32 at=t?t->used%15:0;
    if(auto *r=hold(c,at==PC2?PC2:at==PC3?PC3:PC,n<=64)){
        r->a=stage;r->b=off;r->d=n;r->layout=layout;memcpy(r->bytes,p,n);return;
    }
    D(vkCmdPushConstants)(c,layout,stage,off,n,p);
}
}
