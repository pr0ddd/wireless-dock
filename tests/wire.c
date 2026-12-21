#include "DockWire.h"
#include <stdio.h>
#define CHECK(v) do { if (!(v)) {fprintf(stderr,"wire assertion failed at line %d\n",__LINE__);return 1;} } while(0)
int main(void) {
    uint8_t b[WD_HEADER];
    WD_FRAME h={WD_VIDEO,2,WD_KEY,200000,0xffffffff,0x1122334455667788ULL},r;
    CHECK(wd_pack(b,&h) && b[16]==0x11 && b[23]==0x88);
    CHECK(wd_unpack(&r,b) && h.pts==r.pts && h.size==r.size && h.serial==r.serial && r.track==2);
    b[8]=0xff; CHECK(!wd_unpack(&r,b));
    h.track=3; CHECK(!wd_pack(b,&h));
    h.type=WD_AUDIO; h.track=h.flags=0; h.size=5; CHECK(!wd_pack(b,&h));
    h.size=4096; CHECK(wd_pack(b,&h));
    b[0]=0; CHECK(!wd_unpack(&r,b));
    h.type=WD_STOP; CHECK(!wd_pack(b,&h));
    h.size=0; CHECK(wd_pack(b,&h));
    for(int t=WD_BRIGHTNESS_STEP;t<=WD_BRIGHTNESS_STATE;t++){
        h.type=t; h.track=2; h.size=1;
        CHECK(wd_pack(b,&h) && wd_unpack(&r,b) && r.type==t && r.track==2);
        h.track=3; CHECK(!wd_pack(b,&h));
        h.track=1; h.size=0; CHECK(!wd_pack(b,&h));
        h.size=2; CHECK(!wd_pack(b,&h));
        h.size=1; h.flags=WD_KEY; CHECK(!wd_pack(b,&h)); h.flags=0;
    }
    h.type=WD_PANEL;h.track=0;h.size=3000;
    CHECK(wd_pack(b,&h) && wd_unpack(&r,b) && r.type==WD_PANEL);
    h.track=1;CHECK(!wd_pack(b,&h));h.track=0;
    h.size=65537;CHECK(!wd_pack(b,&h));h.size=0;CHECK(!wd_pack(b,&h));
    return 0;
}
