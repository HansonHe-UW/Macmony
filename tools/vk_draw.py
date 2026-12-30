"""Wrap the guest ICD's Vulkan entry points after the existing OHOS adaptations."""
from pathlib import Path
import os
import sys
folder=Path('build/adapted')
src=Path(sys.argv[1]).read_text()
src=src.replace('#include "blur.h"',Path('upstream/Droidmony/drivers/vulkan/blur.h').read_text())
from batch_frontend import batch_frontend,guard_commands
src=batch_frontend(src)
marker='static const Ent mine[]={'
assert src.count(marker)==1
functions=[]
entries=[]
profile=os.environ.get("HR_VK_PROFILE")=="1"
profile_pre={
    "CmdDraw":"drawprofile::record(c,v,n,false);",
    "CmdDrawIndexed":"drawprofile::record(c,n,i,true);",
    "DestroyShaderModule":"drawprofile::fingerprints.erase(x);",
    "DestroyPipeline":"drawprofile::pairs.erase(x);",
    "DestroyDevice":"drawprofile::clear();"
}
profile_post={
    "CreateShaderModule":"drawprofile::shader(*o,c);",
    "CreateGraphicsPipelines":"for(u32 k=0;k<n;k++)drawprofile::pipeline(o[k],ci[k]);"
}
# bridge/vk_usage.hpp, off unless HR_VK_USAGE is set
usage_pre={"CmdDraw":"hrusage::draw(c,v,n,false);","CmdDrawIndexed":"hrusage::draw(c,n,i,true);","DestroyPipeline":"hrusage::pipelines.erase(x);",
           "DestroyShaderModule":"hrusage::modules.erase(x);"}
usage_post={"CreateShaderModule":"hrusage::shader(*o,c);","CreateGraphicsPipelines":"for(u32 k=0;k<n;k++)hrusage::pipeline(o[k],ci[k]);",
            "CmdBeginRenderPass":"hrusage::pass(b);","CmdBeginRenderPass2":"hrusage::pass(b);"}
# bridge/pass_capture.hpp, off unless HR_PASS_CAPTURE is set
cap_pre={"CmdDraw":"hrcap::draw(c,0,v,n,f,i,0);","CmdDrawIndexed":"hrcap::draw(c,1,n,i,f,first,o);","CmdBeginRenderPass":"hrcap::begin(c,b);",
         "CmdBeginRenderPass2":"hrcap::stop(c,\"a second-form render pass\");",
         "CmdBindVertexBuffers":"hrcap::vertex(c,f,n,b,o);","CmdBindDescriptorSets":"hrcap::bind(c,b,s,n,a,nd,dyn);",
         "UpdateDescriptorSets":"hrcap::update(n,w,k,b);","CmdPushConstants":"hrcap::push(c,o,n,v);","CmdBindIndexBuffer":"hrcap::index(c,b,o,t);",
         "CmdClearAttachments":"hrcap::clear(c,n,a,nr,r);","CmdDrawImageEffectHUAWEI":"hrcap::stop(c,\"a Huawei image effect\");",
         "BeginCommandBuffer":"hrcap::reset(c);","DestroyImageView":"if(hrcap::on())hrcap::views.erase(x);",
         "DestroyFramebuffer":"if(hrcap::on())hrcap::frames.erase(x);","DestroyImage":"if(hrcap::on())hrcap::images.erase(x);",
         "DestroyBuffer":"if(hrcap::on())hrcap::sizes.erase(x);","DestroyPipeline":"hrcap::drop(hrcap::pipes,x);",
         "DestroySampler":"hrcap::drop(hrcap::samplers,x);","DestroyShaderModule":"if(hrcap::on())hrcap::modules.erase(x);"}
cap_post={"CreateShaderModule":"hrcap::shader(*o,c);","CreateGraphicsPipelines":"for(u32 k=0;k<n;k++)hrcap::pipeline(o[k],ci[k]);",
          "CreateRenderPass":"hrcap::pass(*o,c);","CreateFramebuffer":"hrcap::frame(*o,c);","CreateImage":"hrcap::image(*o,c);",
          "CreateImageView":"hrcap::view(*o,c);","CreateSampler":"hrcap::sampler(*o,c);","CreateBuffer":"hrcap::buffer(*o,c);",
          "AllocateDescriptorSets":"hrcap::allocate(c,o);","CreateDescriptorSetLayout":"hrcap::setLayout(*o,c);",
          "CreatePipelineLayout":"hrcap::pipeLayout(*o,c);","CreateSamplerYcbcrConversion":"hrcap::conversion(*o,c);","CmdEndRenderPass":"hrcap::end(c);"}
def wrap(name,args,post='',pre='',ret='void',orig=False):
    # Call the existing translation layer, or the real driver for a new entry.
    names=','.join(x.split()[-1].lstrip('*') for x in args.split(','))
    symbol='vk'+name
    if orig:
        target='hrBefore'+name
    else:
        target='D('+symbol+')'
        entries.append('{"'+symbol+'",(PFN_vkVoidFunction)x_'+symbol+'},')
    target={'CmdBindVertexBuffers':'tape::vertex','CmdBindDescriptorSets':'tape::set',
            'CmdEndRenderPass':'tape::end','CmdPipelineBarrier':'tape::barrier'}.get(name,target)
    # Hooks that run whatever the draw policy is: bridge/pc_prof.hpp, vk_usage.hpp, pass_capture.hpp.
    first=usage_pre.get(name,'')+cap_pre.get(name,'')
    last=usage_post.get(name,'')+cap_post.get(name,'')
    if name=='BeginCommandBuffer':first='hrprof::tick();hrusage::tick();'+first
    if profile:
        pre=profile_pre.get(name,'')+pre
        post+=profile_post.get(name,'')
    call=target+'('+names+');'
    if ret!='void':
        body=first+'if(!vdraw::mode()){auto result='+call+'if(result==VK_SUCCESS){'+last+'}return result;}'
        body+=pre+'auto result='+call+'if(result==VK_SUCCESS){'+post+last+'}return result;'
    else:
        body=first+'if(!vdraw::mode()){'+call+last+'return;}'+pre+call+post+last
    functions.append((orig,symbol,'API '+ret+' x_'+symbol+'('+args+'){'+body+'}'))
def create(name,post,orig=False,pre=''):
    wrap('Create'+name,'VkDevice d,const Vk'+name+'CreateInfo *c,const VkAllocationCallbacks *a,Vk'+name+' *o',post,pre,'VkResult',orig)
def drop(name,what,orig=False):
    wrap('Destroy'+name,'VkDevice d,Vk'+name+' x,const VkAllocationCallbacks *a','',what+'.erase(x);',orig=orig)
create('Image','images.put(*o,{c->extent.width,c->extent.height,(u32)c->format,c->usage,c->mipLevels,(u32)c->samples,c->arrayLayers});',True)
create('ImageView','views.put(*o,{c->image,(u32)c->format,c->subresourceRange.baseMipLevel,c->subresourceRange.baseArrayLayer});',True)
create('Framebuffer','framebuffers.put(*o,{c->attachmentCount&&c->pAttachments?c->pAttachments[0]:VK_NULL_HANDLE,c->width,c->height,c->layers,c->attachmentCount});')
create('Buffer','sizes.put(*o,c->size);',False,'auto ci=*c;if(mode()&&(ci.usage&(VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)))ci.usage|=VK_BUFFER_USAGE_TRANSFER_SRC_BIT;c=&ci;')
create('Sampler','samplers.put(*o,{(u32)c->magFilter,(u32)c->minFilter,(u32)c->addressModeU,(u32)c->addressModeV});')
create('ShaderModule','ids.put(*o,module(c));',True)
create('RenderPass','pass(d,c,*o);',True)
wrap('CreateRenderPass2','VkDevice d,const VkRenderPassCreateInfo2 *c,const VkAllocationCallbacks *a,VkRenderPass *o','pass(d,c,*o);','','VkResult',True)
wrap('CreateGraphicsPipelines','VkDevice d,VkPipelineCache pc,u32 n,const VkGraphicsPipelineCreateInfo *ci,const VkAllocationCallbacks *a,VkPipeline *o','for(u32 i=0;i<n;i++)pipe(ci[i],o[i]);','','VkResult',True)
for kind,table,existing in [('Image','images',True),('ImageView','views',True),('ShaderModule','ids',True),('Pipeline','pipelines',False),('Framebuffer','framebuffers',False),('Buffer','sizes',False),('Sampler','samplers',False)]:drop(kind,table,existing)
wrap('DestroyRenderPass','VkDevice d,VkRenderPass x,const VkAllocationCallbacks *a','','removePass(d,x);',orig=True)
wrap('DestroyDevice','VkDevice d,const VkAllocationCallbacks *a','','closeLane(d);',orig=True)
wrap('UpdateDescriptorSets','VkDevice d,u32 n,const VkWriteDescriptorSet *w,u32 k,const VkCopyDescriptorSet *b','','update(n,w);for(u32 j=0;j<k;j++)descriptors.erase(b[j].dstSet);',orig=True)
wrap('AllocateDescriptorSets','VkDevice d,const VkDescriptorSetAllocateInfo *c,VkDescriptorSet *o','for(u32 i=0;i<c->descriptorSetCount;i++)descriptors.erase(o[i]);','','VkResult')
wrap('FreeDescriptorSets','VkDevice d,VkDescriptorPool p,u32 n,const VkDescriptorSet *s','for(u32 i=0;i<n;i++)descriptors.erase(s[i]);','','VkResult')
wrap('CmdEndRenderPass','VkCommandBuffer c')
create('DescriptorSetLayout','')
create('PipelineLayout','')
create('SamplerYcbcrConversion','',True)
wrap('CmdBindIndexBuffer','VkCommandBuffer c,VkBuffer b,VkDeviceSize o,VkIndexType t')
wrap('CmdClearAttachments','VkCommandBuffer c,u32 n,const VkClearAttachment *a,u32 nr,const VkClearRect *r')
wrap('CmdPushConstants','VkCommandBuffer c,VkPipelineLayout l,VkShaderStageFlags s,u32 o,u32 n,const void *v',orig=True)
wrap('CmdDrawImageEffectHUAWEI','VkCommandBuffer c,const HpsInfo *i',orig=True)
wrap('CmdPipelineBarrier','VkCommandBuffer c,VkPipelineStageFlags a,VkPipelineStageFlags b,VkDependencyFlags flags,u32 nm,const VkMemoryBarrier *m,u32 nb,const VkBufferMemoryBarrier *buf,u32 ni,const VkImageMemoryBarrier *im')
wrap('CmdBindVertexBuffers','VkCommandBuffer c,u32 f,u32 n,const VkBuffer *b,const VkDeviceSize *o','if(!f&&n){auto q=states.read(c);q.vertex=b[0];q.offset=o[0];states.put(c,q);}')
wrap('CmdBindDescriptorSets','VkCommandBuffer c,VkPipelineBindPoint b,VkPipelineLayout l,u32 s,u32 n,const VkDescriptorSet *a,u32 nd,const u32 *dyn','if(!b&&s<4){auto q=states.read(c);for(u32 j=0;j<n&&s+j<4;j++)q.sets[s+j]=nd?VK_NULL_HANDLE:a[j];states.put(c,q);}')
wrap('BeginCommandBuffer','VkCommandBuffer c,const VkCommandBufferBeginInfo *b','states.put(c,{});','tape::discard(c);','VkResult',True)
wrap('FreeCommandBuffers','VkDevice d,VkCommandPool p,u32 n,const VkCommandBuffer *b','','for(u32 i=0;i<n;i++){tape::discard(b[i]);states.erase(b[i]);}')
wrap('EndCommandBuffer','VkCommandBuffer c','','tape::cancel(c);states.erase(c);','VkResult',True)
for end,info in [('','VkSubpassContents s'),('2','const VkSubpassBeginInfo *s')]:
    wrap('CmdBeginRenderPass'+end,'VkCommandBuffer c,const VkRenderPassBeginInfo *b,'+info,'auto q=states.read(c);q.eligible=!b->pNext&&'+('s==VK_SUBPASS_CONTENTS_INLINE' if not end else 's->contents==VK_SUBPASS_CONTENTS_INLINE')+';states.put(c,q);',orig=True)
wrap('CmdDraw','VkCommandBuffer c,u32 v,u32 n,u32 f,u32 i','','if(draw(c,v,n,f,i))return;tape::cancel(c);',orig='#include "vk_stats.hpp"' in src)
wrap('CmdDrawIndexed','VkCommandBuffer c,u32 n,u32 i,u32 f,int o,u32 first','','auto q=states.read(c);q.eligible=false;states.put(c,q);',orig='#include "vk_stats.hpp"' in src)
# Keep the existing entrypoint names, including KHR aliases, intact.
macros='\n'.join('#define x_'+n+' hrBefore'+n[2:] for orig,n,_ in functions if orig)
undo='\n'.join('#undef x_'+n for orig,n,_ in functions if orig)
defs='\n'.join(f.replace('{','{using namespace vdraw;',1) for _,_,f in functions)
if profile:defs='#include "draw_profile.hpp"\n'+defs
src='#include <stdarg.h>\n'+macros+'\n'+src
src=src.replace(marker,undo+'\n#include "vk_draw.hpp"\n#include "pc_prof.hpp"\n#include "vk_usage.hpp"\n#include "pass_capture.hpp"\n'+defs+'\n'+marker+''.join(entries))
import re
src,handed=re.subn(r'return tape::checked\(n,(.+?),([01])\);',r'return hrusage::counted(n,tape::checked(n,\1,\2),\2);',guard_commands(src))
assert handed==4,handed
(folder/'draw.cc').write_text(src)
