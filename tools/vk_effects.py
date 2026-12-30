"""Optionally split the two filter passes of the pinned HPS implementation."""
from pathlib import Path
import sys
folder = Path("build/adapted")
src = Path(sys.argv[1]).read_text()
src = src.replace('#include "blur.h"',Path("upstream/Droidmony/drivers/vulkan/blur.h").read_text())
def change(old, new):
    global src
    if src.count(old)!=1:
        raise ValueError("unexpected ICD: "+old[:80])
    src=src.replace(old,new)
change('API void x_vkCmdDrawImageEffectHUAWEI(', '#include "gpu_blur.hpp"\nAPI void x_vkCmdDrawImageEffectHUAWEI(')
change('if(!dev0)dev0=*o;', 'if(!dev0){dev0=*o;hrOneQueue=k.queueCreateInfoCount==1&&k.pQueueCreateInfos[0].queueCount==1;}')
change('API VkResult x_vkCreateDevice(', 'static bool hrOneQueue;\nAPI VkResult x_vkCreateDevice(')
change('c.usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_STORAGE_BIT;', 'c.usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_STORAGE_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;')
across,=[line for line in src.splitlines() if 'VK_PIPELINE_BIND_POINT_COMPUTE,b->across)' in line]
change(across, 'if(!hrg::record(b->d,c,im,u)){\n'+across+'\n}')
change('static const Ent mine[]={','static const Ent mine[]={E(vkDestroyDevice),')
(folder/'effects.cc').write_text(src)
