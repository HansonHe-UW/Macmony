// Synchronous, sync-fd-only path for software rendering. No physical GPU / DRM fence support.
// Only return -1 for an already-completed payload. Unsupported handle types fail.
static constexpr u64 hrWaitNs=2000000000ULL;
API VkResult x_vkCreateSemaphore(VkDevice d,const VkSemaphoreCreateInfo*in,const VkAllocationCallbacks*a,VkSemaphore*out){
    auto c=*in;
    if(auto *e=(const VkExportSemaphoreCreateInfo*)find(in->pNext,VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO)){
        if(e!=in->pNext || e->handleTypes!=VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT)return VK_ERROR_FEATURE_NOT_PRESENT;
        c.pNext=e->pNext;
    }
    return D(vkCreateSemaphore)(d,&c,a,out);
}
API VkResult x_vkCreateFence(VkDevice d,const VkFenceCreateInfo*in,const VkAllocationCallbacks*a,VkFence*out){
    auto c=*in;
    if(auto *e=(const VkExportFenceCreateInfo*)find(in->pNext,VK_STRUCTURE_TYPE_EXPORT_FENCE_CREATE_INFO)){
        if(e!=in->pNext || e->handleTypes!=VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT)return VK_ERROR_FEATURE_NOT_PRESENT;
        c.pNext=e->pNext;
    }
    return D(vkCreateFence)(d,&c,a,out);
}
API VkResult x_vkGetFenceFdKHR(VkDevice d,const VkFenceGetFdInfoKHR*i,int*out){
    if(i->handleType!=VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT)return VK_ERROR_INVALID_EXTERNAL_HANDLE;
    VkResult rc=D(vkWaitForFences)(d,1,&i->fence,VK_TRUE,hrWaitNs);
    if(rc)return rc;
    *out=-1;return D(vkResetFences)(d,1,&i->fence);
}
API VkResult x_vkGetSemaphoreFdKHR(VkDevice d,const VkSemaphoreGetFdInfoKHR*i,int*out){
    if(i->handleType!=VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT)return VK_ERROR_INVALID_EXTERNAL_HANDLE;
    VkQueue q;D(vkGetDeviceQueue)(d,hrQueueFamily,0,&q);
    VkPipelineStageFlags stage=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo submit={VK_STRUCTURE_TYPE_SUBMIT_INFO,nullptr,1,&i->semaphore,&stage};
    VkFenceCreateInfo create={VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence f;VkResult rc=D(vkCreateFence)(d,&create,nullptr,&f);if(rc)return rc;
    rc=D(vkQueueSubmit)(q,1,&submit,f);
    if(!rc)rc=D(vkWaitForFences)(d,1,&f,VK_TRUE,hrWaitNs);
    if(rc==VK_TIMEOUT)return VK_ERROR_DEVICE_LOST;
    D(vkDestroyFence)(d,f,nullptr);
    if(!rc){*out=-1;acq_clear(i->semaphore);}
    return rc;
}
API VkResult x_vkImportFenceFdKHR(VkDevice d,const VkImportFenceFdInfoKHR*i){
    if(i->handleType!=VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT)return VK_ERROR_INVALID_EXTERNAL_HANDLE;
    return x_vkAcquireImageOHOS(d,VK_NULL_HANDLE,i->fd,VK_NULL_HANDLE,i->fence);
}
API VkResult x_vkImportSemaphoreFdKHR(VkDevice d,const VkImportSemaphoreFdInfoKHR*i){
    if(i->handleType!=VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT)return VK_ERROR_INVALID_EXTERNAL_HANDLE;
    return x_vkAcquireImageOHOS(d,VK_NULL_HANDLE,i->fd,i->semaphore,VK_NULL_HANDLE);
}
API void x_vkGetPhysicalDeviceExternalSemaphoreProperties(VkPhysicalDevice p,const VkPhysicalDeviceExternalSemaphoreInfo*i,VkExternalSemaphoreProperties*o){
    if(i->handleType!=VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT){
        I(vkGetPhysicalDeviceExternalSemaphoreProperties)(p,i,o);return;
    }
    o->compatibleHandleTypes=i->handleType;o->exportFromImportedHandleTypes=0;
    o->externalSemaphoreFeatures=VK_EXTERNAL_SEMAPHORE_FEATURE_IMPORTABLE_BIT|VK_EXTERNAL_SEMAPHORE_FEATURE_EXPORTABLE_BIT;
}
API void x_vkGetPhysicalDeviceExternalFenceProperties(VkPhysicalDevice p,const VkPhysicalDeviceExternalFenceInfo*i,VkExternalFenceProperties*o){
    if(i->handleType!=VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT){
        I(vkGetPhysicalDeviceExternalFenceProperties)(p,i,o);return;
    }
    o->compatibleHandleTypes=i->handleType;o->exportFromImportedHandleTypes=0;
    o->externalFenceFeatures=VK_EXTERNAL_FENCE_FEATURE_IMPORTABLE_BIT|VK_EXTERNAL_FENCE_FEATURE_EXPORTABLE_BIT;
}
