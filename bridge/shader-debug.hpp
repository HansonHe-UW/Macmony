// Diagnostic guest only. Collect SPIR-V validation messages and capabilities,
// never the shader source or contents of application resources.
#ifdef HR_VK_DIAG
static void hrShaderNote(const char* message) {
    int fd=open("/data/log/hr-shader",O_CREAT|O_APPEND|O_WRONLY,0600);
    if(fd<0)return;
    dprintf(fd,"SHADER %d %.440s\n",getpid(),message);
    close(fd);
}
static VKAPI_ATTR VkBool32 VKAPI_CALL hrDebugMessage(VkDebugUtilsMessageSeverityFlagBitsEXT,
    VkDebugUtilsMessageTypeFlagsEXT,const VkDebugUtilsMessengerCallbackDataEXT*msg,void*){
    static int count;
    if(msg && msg->pMessage && __atomic_fetch_add(&count,1,__ATOMIC_RELAXED)<55)hrShaderNote(msg->pMessage);
    return VK_FALSE;
}
static void hrDebugInstance(VkInstance instance) {
    auto add=(PFN_vkCreateDebugUtilsMessengerEXT)tu_gipa(instance,"vkCreateDebugUtilsMessengerEXT");
    if(!add)return;
    VkDebugUtilsMessengerCreateInfoEXT d{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    d.messageSeverity=VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    d.messageType=VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    d.pfnUserCallback=hrDebugMessage;
    VkDebugUtilsMessengerEXT messenger{};
    if(add(instance,&d,nullptr,&messenger)==VK_SUCCESS)hrShaderNote("debug attached");
}
static void hrShaderInfo(const VkShaderModuleCreateInfo* c){
    static unsigned char known[65536];
    if(!c||!c->pCode||c->codeSize<20)return;
    auto p=c->pCode;
    for(size_t i=5;i<c->codeSize/4;){
        u32 len=p[i]>>16,op=p[i]&65535;
        if(!len||i+len>c->codeSize/4)return;
        if(op==17&&len==2){
            u32 cap=p[i+1];
            if(!__atomic_exchange_n(known+(cap&65535),1,__ATOMIC_RELAXED)){
                char buf[128];snprintf(buf,sizeof buf,"capability=%u version=%x",cap,p[1]);hrShaderNote(buf);
            }
        }
        if(op==14)break;
        i+=len;
    }
}
#endif
static VkResult hrInstance(const VkInstanceCreateInfo*c,const VkAllocationCallbacks*a,VkInstance*o){
    auto create=(PFN_vkCreateInstance)tu_gipa(nullptr,"vkCreateInstance");
#ifdef HR_VK_DIAG
    const char *extensions[96];
    auto tmp=*c;
    if(tmp.enabledExtensionCount>=95)return create(c,a,o);
    bool found=false;
    for(u32 i=0;i<tmp.enabledExtensionCount;i++){
        extensions[i]=c->ppEnabledExtensionNames[i];
        if(!strcmp(extensions[i],"VK_EXT_debug_utils"))found=true;
    }
    if(!found)extensions[tmp.enabledExtensionCount++]="VK_EXT_debug_utils";
    tmp.ppEnabledExtensionNames=extensions;
    auto result=create(&tmp,a,o);
    if(result==VK_ERROR_EXTENSION_NOT_PRESENT)return create(c,a,o);
    if(!result)hrDebugInstance(*o);
    return result;
#else
    return create(c,a,o);
#endif
}
