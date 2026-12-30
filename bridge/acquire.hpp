// CPU fallback for a linear image. Wait on any input fd locally;
// submit an empty batch to signal real Vulkan synchronization objects.
static u32 hrQueueFamily;
API VkResult x_vkAcquireImageOHOS(VkDevice dev,VkImage,int fd,VkSemaphore sm,VkFence done) {
    if(fd>=0){
        pollfd p={fd,POLLIN,0};int r;
        do r=poll(&p,1,2500);while(r<0 && errno==EINTR);
        close(fd);
        if(r<=0 || !(p.revents&POLLIN))return VK_TIMEOUT;
    }
    if(!sm&&!done)return VK_SUCCESS;
    VkQueue queue;
    D(vkGetDeviceQueue)(dev,hrQueueFamily,0,&queue);
    VkSubmitInfo sub={VK_STRUCTURE_TYPE_SUBMIT_INFO};
    if(sm){sub.signalSemaphoreCount=1;sub.pSignalSemaphores=&sm;}
    VkResult r=D(vkQueueSubmit)(queue,1,&sub,done);
    if(!r && sm)acq_set(sm);
    return r;
}
