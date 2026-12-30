// One render pass as the guest's renderer asked for it, with everything it read and what the software driver
// made of it. Written by bridge/pass_capture.hpp in the guest, read by tests/PassReplay.cpp on the Mac.
// Numbers are Vulkan's own (formats, descriptor types, blend factors). Handles are kept only as names that
// tie the records together. Offsets ("at") count from the start of the data that follows the records.
#pragma once
#include <stdint.h>
enum {HRP_MAGIC=0x32505248,HRP_DEPTH_LOADED=1,HRP_MIPPED=2};
struct HrpHeader {
    uint32_t magic,size,flags,number;
    uint32_t shaders,setLayouts,pipeLayouts,pipelines,buffers,images,samplers,sets,draws,entries;
    uint32_t conversions,privateNext; // privateNext: the type of a structure chained to the pass, if any
    uint32_t width,height,area[4];
    uint32_t colorFormat,colorLoad,depthFormat,depthLoad,inputs,reserved;
    float clearColor[4],clearDepth;
    uint32_t clearStencil;
    uint64_t before,after,bytes; // the colour attachment before (unless the pass cleared it) and after; all the data
};
struct HrpShader {uint32_t key,bytes;uint64_t at;};
struct HrpBinding {uint32_t binding,type,count,stages,flags,reserved;uint64_t immutable;};
struct HrpSetLayout {uint64_t id;uint32_t n,reserved;HrpBinding b[64];};
struct HrpPipeLayout {uint64_t id;uint32_t sets,ranges;uint64_t set[8];struct {uint32_t stages,offset,size;} push[4];};
struct HrpSpec {uint32_t n,bytes;struct {uint32_t id,offset,size;} e[16];uint8_t data[160];};
struct HrpPipeline {
    uint64_t id,layout;
    uint32_t vs,fs,topology,restart;
    uint32_t bindings,attributes;
    struct {uint32_t binding,stride,rate;} bind[4];
    struct {uint32_t location,binding,format,offset;} attr[8];
    uint32_t cull,front,polygon,depthClamp,depthBias,depthTest,depthWrite,depthOp,stencilTest;
    float bias[3];
    uint32_t stencil[2][7];
    uint32_t targets,logic;
    struct {uint32_t enable,srcColor,dstColor,opColor,srcAlpha,dstAlpha,opAlpha,mask;} blend[2];
    float blendConstants[4];
    HrpSpec spec[2];
    char entry[2][32];
};
struct HrpBuffer {uint64_t id,size,at;};
// levels: how many are kept, one after another from the given one, each half the size of the one before.
struct HrpImage {uint64_t id;uint32_t format,w,h,level,layer,mips,bytes,levels;uint64_t at;};
// A picture in two planes (format 1000156003) is kept as its first plane and then its second.
// conversion: 0, or one more than the place of the sampler's colour conversion in the list.
struct HrpConversion {uint64_t id;uint32_t format,model,range,swizzle,xOffset,yOffset,filter,forceExplicit;};
struct HrpSampler {uint64_t id;uint32_t mag,min,mip,u,v,w,anisotropy,compare,compareOp,border,unnormalized,conversion;float bias,maxAnisotropy,minLod,maxLod;};
struct HrpEntry {uint32_t binding,element,type,layout;uint64_t a,b,offset,range;uint32_t format,level,layer,swizzle;};
struct HrpSet {uint64_t id,layout;uint32_t n,first;}; // its entries: n of them from the first on, in the list of entries
struct HrpDraw {
    uint32_t kind,sets; // 0 draw, 1 indexed draw, 2 clear of a rectangle
    uint64_t pipeline,vertex[4],vertexAt[4],index,indexAt,set[8];
    uint32_t indexType,dynamics[8],dynamic[8][4];
    uint8_t push[256];
    float viewport[6];
    int32_t scissor[4];
    uint32_t count,instances,first,firstInstance;
    int32_t vertexOffset;
    uint32_t aspect;
    float clear[4];
};
