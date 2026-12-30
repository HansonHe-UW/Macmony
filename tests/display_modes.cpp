#include "size.h"
#include "layer.hpp"
#include "draw_policy.hpp"
#include <cassert>
#include <cmath>
int main(){
    assert(!hrLargeDraw(45,45) && !hrLargeDraw(160,92) && !hrLargeDraw(378,17));
    assert(!hrLargeDraw(32767,1) && hrLargeDraw(256,128) && hrLargeDraw(426,152));
    assert(!hrSlowDraw(8000) && hrSlowDraw(8001));
    assert(hr_rate("console=hvc0")==30);
    assert(hr_rate("x hr.hz=0")==30);
    assert(hr_rate("x hr.hz=60oops")==30);
    assert(hr_rate("x hr.hz=30")==30);
    assert(hr_rate("x hr.hz=60 hr.zone=UTC")==60);
    assert(hr_rate("x hr.hz=90\n")==90);
    assert(hr_rate("x hr.hz=120")==120);
    assert(hr_rate("x hr.hz=240")==30);
    assert(hr_opacity(NAN)==0 && hr_opacity(-1)==0 && hr_opacity(2)==255);
    for(int i=0;i<256;i++)assert(hr_opacity(float(i)/255)==(unsigned)i);
    constexpr uint32_t blue=0xff0000ff;
    assert(hr_over(0x00ff0000,blue,255,true)==0xffff0000);
    assert(hr_over(0x00ff0000,blue,255,false)==blue);
    assert(hr_over(0xffff0000,blue,0,true)==blue);
    assert(hr_over(0x00ff0000,blue,128,true)==0xff80007f);
    assert(hr_over(0x80800000,blue,255,false)==0xff80007f);
    assert(hr_over(0x80800000,blue,128,false)==0xff4000bf);
    puts("PASS refresh selection, RGBX, premultiplied RGBA and global opacity");
}
