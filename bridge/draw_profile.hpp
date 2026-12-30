// Diagnostic build only. Count application commands, never the translator's
// synthetic replay. Fingerprints are for grouping, never for shader admission.
#pragma once
namespace drawprofile {
using namespace vdraw;
static Map<VkShaderModule,u32> fingerprints;
static Map<VkPipeline,Pipe> pairs;
static void shader(VkShaderModule m,const VkShaderModuleCreateInfo* c) {
    fingerprints.put(m,c->codeSize<=(1u<<20)?hash(c->pCode,c->codeSize):0);
}
static void pipeline(VkPipeline p,const VkGraphicsPipelineCreateInfo& ci) {
    Pipe pair{};
    for(u32 i=0;i<ci.stageCount;i++){
        auto &s=ci.pStages[i];
        if(s.stage==VK_SHADER_STAGE_VERTEX_BIT)pair.vert=fingerprints.read(s.module);
        if(s.stage==VK_SHADER_STAGE_FRAGMENT_BIT)pair.frag=fingerprints.read(s.module);
    }
    pairs.put(p,pair);
}
struct Counts {
    Pipe key;
    u32 count,indexed,six,first,instanced;
};
static Counts rows[128];
static u32 used,total,overflow;
static Lock mutex;
static void record(VkCommandBuffer c,u32 vertices,u32 instances,bool indexed){
    auto key=pairs.read(cmd_of(c).pipe);
    bool first=states.read(c).eligible;
    Counts top[5]{};
    mutex.lock();
    u32 i=0;
    for(;i<used;i++)if(rows[i].key.vert==key.vert&&rows[i].key.frag==key.frag)break;
    if(i==128)overflow++;
    else {
        if(i==used){rows[used++].key=key;}
        auto &r=rows[i];r.count++;r.indexed+=indexed;
        r.six+=!indexed&&vertices==6&&instances==1;
        r.instanced+=instances>1;r.first+=first;
    }
    const u32 at=++total,missed=overflow;
    if(at%8192){mutex.unlock();return;}
    for(u32 k=0;k<used;k++){
        auto item=rows[k];
        for(auto &slot:top)if(item.count>slot.count){
            auto tmp=slot;slot=item;item=tmp;
        }
    }
    mutex.unlock();
    for(auto &r:top)if(r.count)logline(
        "PROFILE at=%u overflow=%u vs=%08x fs=%08x pair=%u calls=%u indexed=%u six=%u first=%u instanced=%u",
        at,missed,r.key.vert,r.key.frag,kindOf(r.key),r.count,r.indexed,r.six,r.first,r.instanced);
}
static void clear(){
    fingerprints.clear();pairs.clear();
    mutex.lock();
    memset(rows,0,sizeof rows);used=total=overflow=0;
    mutex.unlock();
}
}
