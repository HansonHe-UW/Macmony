// Shared integer reference for the Vulkan compute stage and CPU comparator.
uint calibration(int x,int y,int frame) {
    int dx=x-318, dy=y-180;
    int d=dx*dx+dy*dy;
    int t=frame%240;
    int ax=dx+(t<120?t:240-t)-60;
    int r=ax*ax+dy*dy;
    int ring=abs((r-frame*74+64000)%3200-1600);
    int b=18+y/24+((x%32==0 && y%32==0)?35:0);
    int glow=max(0,110-d/240);
    int red=b-7+glow/9, green=b-2+glow/3, blue=b+8+glow/2;
    if(d<16900 && r<24900 && ring<125+glow){
        red=65+(y*140)/360; green=135+glow; blue=253;
    }
    if(r<170) {red=241; green=254; blue=255;}
    if(abs(d-16900)<180) {red=69;green=106;blue=168;}
    if(y>=335 && y<339 && x>=28 && x<608){
        bool filled=(x-28)*600<580*frame;
        red=filled?81:41;green=filled?226:56;blue=filled?192:82;
    }
    if(y>=22 && y<31 && x>=27 && x<147 && x%12<8 && (frame&(1<<((x-27)/12)))!=0){
        red=171;green=225;blue=245;
    }
    if(x==0&&y==0) return 0xff000000u|uint(frame);
    return uint(red)|(uint(green)<<8)|(uint(blue)<<16)|0xff000000u;
}
