from pathlib import Path
# Keep the front-end state live, delaying only the underlying driver writes.
# Any unsupported command is a boundary. Wrap only resolved function pointers;
# never advertise commands or extensions missing from the underlying driver.
import re
def batch_frontend(src):
    pre,tail=src.split('static const VkBaseInStructure*find',1)
    src=pre+'#include "draw_tape.hpp"\nstatic const VkBaseInStructure*find'+tail
    for cmd,call in [('CmdBeginRenderPass','begin'),('CmdSetViewport','viewport'),('CmdBindPipeline','bind'),
                     ('CmdSetScissor','scissor'),('CmdPushConstants','push')]:
        # Only the app-facing command, not commands used inside HPS.
        # Use the next API boundary so that nested bodies and wrapped lines survive.
        start=src.index('API void x_vk'+cmd+'(')
        offset=src.index('D(vk'+cmd+')(',start)
        if 'API ' in src[start+4:offset]:raise ValueError(cmd)
        src=src[:offset]+'tape::'+call+'('+src[offset+len('D(vk'+cmd+')('):]
    src=src.replace('API void x_vkCmdDrawImageEffectHUAWEI(VkCommandBuffer c,const HpsInfo*i){','API void x_vkCmdDrawImageEffectHUAWEI(VkCommandBuffer c,const HpsInfo*i){tape::cancel(c);')
    return src

def guard_commands(src):
    header=Path('upstream/Vulkan-Headers/include/vulkan/vulkan_core.h').read_text()
    handled={'vkCmd'+name for name in ('BeginRenderPass','EndRenderPass','SetViewport','SetScissor',
        'BindPipeline','BindDescriptorSets','BindVertexBuffers','PushConstants','PipelineBarrier','Draw')}
    body=r'''
namespace tape {
template<int ID,typename P>struct Gate;
template<int ID,typename Return,typename... Args> struct Gate<ID,Return(*)(VkCommandBuffer,Args...)> {
    using Fn=Return(*)(VkCommandBuffer,Args...);
    inline static Fn entry[2];
    template<int Side> static Return execute(VkCommandBuffer c,Args...args){
        cancel(c);
        return __atomic_load_n(&entry[Side],__ATOMIC_ACQUIRE)(c,args...);
    }
    static PFN_vkVoidFunction guard(PFN_vkVoidFunction f,int side){
        __atomic_store_n(&entry[side],(Fn)f,__ATOMIC_RELEASE);
        return side?(PFN_vkVoidFunction)execute<1>:(PFN_vkVoidFunction)execute<0>;
    }
};
static PFN_vkVoidFunction checked(const char *name,PFN_vkVoidFunction f,int side){
    if(!f||strncmp(name,"vkCmd",5)||vdraw::mode()<4)return f;
    #define PROTECT(vk) if(!strcmp(name,#vk))return Gate<__LINE__,PFN_##vk>::guard(f,side);
'''
    for cmd in sorted(set(re.findall(r'PFN_(vkCmd\w+)\)\(VkCommandBuffer',header))-handled):
        if 'AMDX' not in cmd and 'CUDA' not in cmd:body+='    PROTECT('+cmd+')\n'
    for cmd,alias in re.findall(r'typedef PFN_(vkCmd\w+) PFN_(vkCmd\w+);',header):
        if cmd!='vkCmdSetCheckpointNV':body+='    PROTECT('+alias+')\n'
    body+=r'''
    #undef PROTECT
    return f;
}
}
'''
    pos=src.index('static PFN_vkVoidFunction look(')
    src=src[:pos]+body+src[pos:]
    src=src.replace('return f; return tu_gipa(i,n);','return tape::checked(n,f,0); return tape::checked(n,tu_gipa(i,n),0);')
    src=src.replace('return f; if(!tu_gdpa)','return tape::checked(n,f,1); if(!tu_gdpa)').replace('return tu_gdpa(d,n);','return tape::checked(n,tu_gdpa(d,n),1);')
    return src
