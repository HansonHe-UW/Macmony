// A guest sees a virtual adapter with a software rasterizer. Keep the actual
// vendor, driver name and limits; never claim physical GPU acceleration.
API void x_vkGetPhysicalDeviceProperties(VkPhysicalDevice p,VkPhysicalDeviceProperties* props){
    I(vkGetPhysicalDeviceProperties)(p,props);
    hrnote("properties",props->deviceType);
    if(props->deviceType==VK_PHYSICAL_DEVICE_TYPE_CPU)
        props->deviceType=VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU;
}
API void x_vkGetPhysicalDeviceProperties2(VkPhysicalDevice p,VkPhysicalDeviceProperties2* props){
    auto f=I(vkGetPhysicalDeviceProperties2);
    if(f) f(p,props);
    else I(vkGetPhysicalDeviceProperties)(p,&props->properties);
    hrnote("properties2",props->properties.deviceType);
    if(props->properties.deviceType==VK_PHYSICAL_DEVICE_TYPE_CPU)
        props->properties.deviceType=VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU;
}
API void x_vkGetPhysicalDeviceFeatures(VkPhysicalDevice p,VkPhysicalDeviceFeatures* props){
    hrnote("features",0);I(vkGetPhysicalDeviceFeatures)(p,props);
}
API void x_vkGetPhysicalDeviceFeatures2(VkPhysicalDevice p,VkPhysicalDeviceFeatures2* props){
    hrnote("features2",0);
    if(auto f=I(vkGetPhysicalDeviceFeatures2))f(p,props);
    else I(vkGetPhysicalDeviceFeatures)(p,&props->features);
}
API void x_vkGetPhysicalDeviceQueueFamilyProperties(VkPhysicalDevice p,u32*n,VkQueueFamilyProperties*v){
    I(vkGetPhysicalDeviceQueueFamilyProperties)(p,n,v);
    hrnote("queues",*n);
}
