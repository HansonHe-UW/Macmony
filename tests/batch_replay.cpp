#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include "result_cache.hpp"

using u32 = uint32_t;
using u8 = uint8_t;
static std::vector<std::string> events;
static std::vector<u32> instances;
struct Recorder {
    const char *name;
    template<class... A> void operator()(VkCommandBuffer, A...) const { events.emplace_back(name); }
    void operator()(VkCommandBuffer, int v, int n, int f, u32 iid) const {
        assert(v==6 && n==1 && f==0);
        instances.push_back(iid);
        events.emplace_back(name);
    }
    void operator()(VkCommandBuffer, VkRenderPassBeginInfo *b, VkSubpassContents) const {
        assert(b->pClearValues[0].color.float32[0]==1.f);
        events.emplace_back(name);
    }
    void operator()(VkCommandBuffer, VkPipelineLayout, u32, u32, u32 n, const u8 *p) const {
        assert(n==3 && p[0]==7 && p[1]==8 && p[2]==9);
        events.emplace_back(name);
    }
};
#define D(name) Recorder{#name}
#include "draw_tape.hpp"

static void start(VkCommandBuffer c){
    auto *t=tape::open(c);
    assert(t && t==tape::get(c));
    t->append(tape::DRAW)->a=17;
}
static void replay(){
    auto c=reinterpret_cast<VkCommandBuffer>(1);
    start(c);
    tape::end(c);
    VkImageMemoryBarrier m{};
    m.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    m.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    m.oldLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    m.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    auto barrier=[&]{tape::barrier(c,1,1,0,0,nullptr,0,nullptr,1,&m);};
    barrier();
    std::swap(m.newLayout,m.oldLayout);
    barrier();
    VkClearValue color{};
    color.color.float32[0]=1;
    VkRenderPassBeginInfo b{};
    b.clearValueCount=1;b.pClearValues=&color;
    tape::begin(c,&b,VK_SUBPASS_CONTENTS_INLINE);
    color.color.float32[0]=0;
    VkViewport view{};
    tape::viewport(c,0,1,&view);
    u8 bytes[]={7,8,9};
    auto push=[&]{tape::push(c,nullptr,1,0,3,bytes);};
    VkDescriptorSet desc{};
    auto set=[&]{tape::set(c,VK_PIPELINE_BIND_POINT_GRAPHICS,nullptr,0,1,&desc,0,nullptr);};
    push();set();tape::bind(c,VK_PIPELINE_BIND_POINT_GRAPHICS,nullptr);
    set();set();push();push();
    bytes[0]=100;
    VkRect2D rect{};
    tape::scissor(c,0,1,&rect);
    VkBuffer buffer{};
    VkDeviceSize offset=8;
    tape::vertex(c,0,1,&buffer,&offset);
    assert(tape::get(c) && events.empty());
    tape::get(c)->append(tape::DRAW)->a=23;
    tape::cancel(c);
    const std::vector<std::string> sequence={
        "vkCmdDraw","vkCmdEndRenderPass","vkCmdPipelineBarrier","vkCmdPipelineBarrier",
        "vkCmdBeginRenderPass","vkCmdSetViewport","vkCmdPushConstants","vkCmdBindDescriptorSets",
        "vkCmdBindPipeline","vkCmdBindDescriptorSets","vkCmdBindDescriptorSets","vkCmdPushConstants",
        "vkCmdPushConstants","vkCmdSetScissor","vkCmdBindVertexBuffers","vkCmdDraw"};
    assert(events==sequence && instances==std::vector<u32>({17,23}));
    for(int i=0;i<2;i++){
        events.clear();
        start(c);tape::end(c);
        m.oldLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        m.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        m.dstQueueFamilyIndex=i;
        m.pNext=i?nullptr:&color;
        barrier();
        assert(!tape::get(c) && events==std::vector<std::string>(sequence.begin(),sequence.begin()+3));
    }
    events.clear();
    for(uintptr_t i=1;i<=8;i++)start(reinterpret_cast<VkCommandBuffer>(i));
    assert(!tape::open(reinterpret_cast<VkCommandBuffer>(9)));
    for(uintptr_t i=1;i<=8;i++)tape::discard(reinterpret_cast<VkCommandBuffer>(i));
    assert(!tape::active && events.empty());
}

static void cache(){
    ResultCache<2,8> results;
    u32 src=3,dst=123,out=0;
    results.put(&src,4,&dst,4);
    assert(results.find(&src,4,&out,4) && out==dst);
    assert(!results.find(&src,4,&out,3) && !results.find(&src,3,&out,4));
    for(u32 i=4;i<=5;i++){
        assert(!results.find(&i,4,&out,4));
        results.put(&i,4,&dst,4);
    }
    assert(!results.find(&src,4,&out,4));
    results.put(&src,4,&dst,5);
    assert(results.saved==8 && results.hits==1 && results.hand==3);
    results.clear();
    SourceStore store;
    bool same=true;
    u32 pixels[]={1,2};
    assert(store.identify(pixels,2,1,same)==1 && !same);
    assert(store.identify(pixels,2,1,same)==1 && same);
    assert(store.identify(pixels,1,2,same)==2 && !same);
    pixels[1]=3;
    assert(store.identify(pixels,2,1,same)==3 && !same);
    assert(store.identify(pixels,4096,4096,same)==0 && !same);
    store.clear();
    assert(store.identify(pixels,2,1,same)==4 && !same);
    store.clear();
}
int main(){
    cache();
    replay();
    puts("PASS replay order, argument lifetime, command boundaries, slot exhaustion and cache identity");
}
