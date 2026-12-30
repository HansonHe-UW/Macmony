// The host verifies a known firmware shader pair before calling this translator.
// Emit MSL in memory. Do not put any firmware shader in the application bundle.
#include <spirv_cross/spirv_msl.hpp>
#include <cstring>
#include <cstdlib>
#include <string>

// Match the guest's ARM64 RGBA8 sampler at each axis. Repeated hardware
// bilinear rounding otherwise accumulates a visible bias along filter chains.
// This substitution is limited to known 2D clamp/linear shader pairs.
static bool adjustSampler(std::string& msl){
    const char *helper=R"MSL(
static inline float4 hrLinear(texture2d<float> tex,float2 coord){
    int2 limit=int2(tex.get_width(),tex.get_height())-1;
    int2 sub=int2(rint(clamp(coord,float2(0),float2(1))*float2(limit+1)*256.0f))-128;
    int2 low=clamp(sub>>8,int2(0),limit),high=clamp((sub>>8)+1,int2(0),limit);
    uint2 f=uint2(sub&255);
    uint4 a=uint4(rint(tex.read(uint2(low))*255.0f));
    uint4 b=uint4(rint(tex.read(uint2(high.x,low.y))*255.0f));
    uint4 c=uint4(rint(tex.read(uint2(low.x,high.y))*255.0f));
    uint4 d=uint4(rint(tex.read(uint2(high))*255.0f));
    uint4 top=(a*(256u-f.x)+b*f.x)>>8;
    uint4 bottom=(c*(256u-f.x)+d*f.x)>>8;
    return float4((top*(256u-f.y)+bottom*f.y)>>8)*(1.0f/255.0f);
}
)MSL";
    auto marker=msl.find("using namespace metal;");
    if(marker==std::string::npos)return false;
    size_t edits=0,pos=0;
    while((pos=msl.find(".sample(",pos))!=std::string::npos){
        auto prev=msl.find_last_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_",pos-1);
        auto comma=msl.find(',',pos+8);
        if(prev==std::string::npos||prev+1==pos||comma==std::string::npos)return false;
        std::string replacement="hrLinear("+msl.substr(prev+1,pos-prev-1)+",";
        msl.replace(prev+1,comma-prev,replacement);
        pos=prev+1+replacement.size();edits++;
    }
    if(!edits)return false;
    msl.insert(marker+strlen("using namespace metal;"),helper);
    return true;
}

extern "C" char *hr_translate_stage(const void *bytes, size_t length, int vertex,int fixed) {
    if(!length || length>16384 || length%4)return nullptr;
    try {
        std::vector<uint32_t> words(length/4);
        memcpy(words.data(),bytes,length);
        spirv_cross::CompilerMSL compiler(std::move(words));
        auto options=compiler.get_msl_options();
        options.set_msl_version(2,3);
        compiler.set_msl_options(options);
        auto common=compiler.get_common_options();
        common.vertex.flip_vert_y=vertex!=0;
        compiler.set_common_options(common);
        using namespace spirv_cross;
        auto bind=[&](uint32_t set,uint32_t n,uint32_t slot){
            MSLResourceBinding b{};
            b.stage=vertex?spv::ExecutionModelVertex:spv::ExecutionModelFragment;
            b.desc_set=set;b.binding=n;b.count=1;
            b.msl_buffer=slot;b.msl_texture=0;b.msl_sampler=0;
            compiler.add_msl_resource_binding(b);
        };
        if(vertex) {
            bind(0,0,0);bind(0,2,1);bind(0,3,2);
            bind(kPushConstDescSet,kPushConstBinding,3);
        }
        for(int i=0;i<3;i++)bind(2,i,4+i);
        bind(3,0,0);
        auto msl=compiler.compile();
        if(!vertex && fixed && !adjustSampler(msl))return nullptr;
        return strdup(msl.c_str());
    }catch(...){return nullptr;}
}
