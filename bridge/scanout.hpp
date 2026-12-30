#pragma once
// Linux Virtio-GPU dumb buffer for an ordinary linear XRGB scanout.
#include <drm/drm.h>
struct Scanout {
    int fd=-1;
    drm_mode_modeinfo mode{};
    drm_mode_create_dumb dumb{};
    drm_mode_fb_cmd fb{};
    u32 *pixels=nullptr;
    void openDisplay(){
        fd=open("/dev/dri/card0",O_RDWR|O_CLOEXEC);
        VERIFY(fd>=0);
        drm_mode_card_res res{};
        u32 conns[32]{},crtcs[32]{};
        res.count_connectors=32; res.count_crtcs=32;
        res.connector_id_ptr=(uintptr_t)conns;res.crtc_id_ptr=(uintptr_t)crtcs;
        VERIFY(!ioctl(fd,DRM_IOCTL_MODE_GETRESOURCES,&res));
        VERIFY(res.count_connectors>0 && res.count_connectors<=32 && res.count_crtcs>0 && res.count_crtcs<=32);
        drm_mode_get_connector con{};
        con.connector_id=conns[0];
        VERIFY(!ioctl(fd,DRM_IOCTL_MODE_GETCONNECTOR,&con));
        drm_mode_modeinfo modes[128]{};
        con.count_modes=128; con.modes_ptr=(uintptr_t)modes;
        con.count_props=0; con.count_encoders=0;
        VERIFY(!ioctl(fd,DRM_IOCTL_MODE_GETCONNECTOR,&con));
        VERIFY(con.count_modes && con.count_modes<=128);
        mode=modes[0];
        for(u32 i=0;i<con.count_modes;i++)
            if(modes[i].hdisplay==(u32)W && modes[i].vdisplay==(u32)H)mode=modes[i];
        printf("virtio-gpu: %u x %u modes=%d\n",mode.hdisplay,mode.vdisplay,con.count_modes);
        VERIFY(mode.hdisplay>=W && mode.vdisplay>=H);
        dumb.width=mode.hdisplay;dumb.height=mode.vdisplay;dumb.bpp=32;
        VERIFY(!ioctl(fd,DRM_IOCTL_MODE_CREATE_DUMB,&dumb));
        fb.width=dumb.width; fb.height=dumb.height; fb.pitch=dumb.pitch;
        fb.bpp=32; fb.depth=24; fb.handle=dumb.handle;
        VERIFY(!ioctl(fd,DRM_IOCTL_MODE_ADDFB,&fb));
        drm_mode_map_dumb map{};
        map.handle=dumb.handle;
        VERIFY(!ioctl(fd,DRM_IOCTL_MODE_MAP_DUMB,&map));
        pixels=(u32*)mmap(nullptr,dumb.size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,map.offset);
        VERIFY(pixels!=MAP_FAILED);
        memset(pixels,0,dumb.size);
        drm_mode_crtc crtc{};
        crtc.crtc_id=crtcs[0];crtc.fb_id=fb.fb_id;
        crtc.set_connectors_ptr=(uintptr_t)conns;crtc.count_connectors=1;
        crtc.mode_valid=1;crtc.mode=mode;
        VERIFY(!ioctl(fd,DRM_IOCTL_MODE_SETCRTC,&crtc));
    }
    void present(const u32 *frame) {
        int scale=(dumb.width>=2*W && dumb.height>=2*H)?2:1;
        int x0=(dumb.width-W*scale)/2,y0=(dumb.height-H*scale)/2;
        for(int y=0;y<H;y++){
            u32 *out=pixels+(y0+scale*y)*dumb.pitch/4+x0;
            for(int x=0;x<W;x++) {
                u32 v=frame[y*W+x];
                u32 rgb=(v&0xff00)|((v&255)<<16)|((v>>16)&255);
                out[x*scale]=rgb;
                if(scale==2)out[x*2+1]=rgb;
            }
            if(scale==2) memcpy(out+dumb.pitch/4,out,W*8);
        }
        drm_mode_fb_dirty_cmd d{};d.fb_id=fb.fb_id;
        VERIFY(!ioctl(fd,DRM_IOCTL_MODE_DIRTYFB,&d));
    }
};
