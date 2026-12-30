"""Instrument the already checksum-verified desktop ICD in a throwaway build."""
from pathlib import Path
import re

folder = Path("build/adapted")
src = (folder/"icd.cc").read_text()
blur = Path("upstream/Droidmony/drivers/vulkan/blur.h").read_text()
src = src.replace('#include "blur.h"', blur)

def counter(name, code):
    global src
    src, count = re.subn(r'(API (?:void|VkResult) x_vk'+name+r'\([^{}]*?\)\s*\{)',r'\1 '+code,src)
    assert count==1, name

for command, field in [('CmdBlitImage','blits'),('CmdBlitImage2','blits'),('CreateGraphicsPipelines','pipelines'),
                       ('CmdDrawImageEffectHUAWEI','blurs'),('CreateShaderModule','shaders'),
                       ('CmdBeginRenderPass','passes'),('CmdBeginRenderPass2','passes')]:
    counter(command,'hrstat::inc(hrstat::'+field+');')
for name in ['QueueSubmit','QueueSubmit2']:
    counter(name,'hrstat::report();')
src = src.replace('#include "sync.hpp"', '#include "sync.hpp"\n#include "vk_stats.hpp"')
src = src.replace('static const Ent mine[]={','static const Ent mine[]={E(vkCmdDraw),E(vkCmdDrawIndexed),E(vkCmdDispatch),E(vkCmdCopyImage),E(vkCmdClearColorImage),')
(folder/"stats.cc").write_text(src)
