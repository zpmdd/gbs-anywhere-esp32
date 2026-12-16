#include "gbs_round.h"
#include "gbs_device_policy.h"
#include <assert.h>
#include <stdio.h>

static void check_tile(gbs_orientation_t o, gbs_round_tile_t a)
{
    uint16_t src[466*8], dst[466*8];
    for(int i=0;i<a.w*a.h;i++) src[i]=(uint16_t)(i+1);
    gbs_round_tile_t b=gbs_round_rotate(a,o,src,dst);
    const uint16_t *pixels=o==GBS_ORIENTATION_USB_RIGHT?src:dst;
    assert(b.x>=0 && b.y>=0 && b.x+b.w<=466 && b.y+b.h<=466);
    assert(b.w*b.h==a.w*a.h && !(b.x%2 || b.y%2 || b.w%2 || b.h%2));
    for(int i=0;i<b.w*b.h;i++) {
        int px=b.x+i%b.w,py=b.y+i/b.w;
        uint16_t x,y;
        bool hit=gbs_device_map_touch(o,465-px,465-py,&x,&y);
        assert(hit==gbs_round_inside(px,py));
        if(!hit) continue;
        assert(x>=a.x && y>=a.y && x<a.x+a.w && y<a.y+a.h);
        assert(pixels[i]==(y-a.y)*a.w+x-a.x+1);
    }
}

int main(void)
{
    uint16_t x,y;
    assert(!gbs_round_inside(0,0) && !gbs_round_inside(465,465));
    assert(gbs_round_inside(232,0) && gbs_round_inside(465,233));
    for(int o=0;o<4;o++) {
        assert(!gbs_device_map_touch(o,466,233,&x,&y));
        assert(!gbs_device_map_touch(o,232,466,&x,&y));
        assert(!gbs_device_map_touch(o,232,0,NULL,&y));
        for(int row=0;row<466;row+=8)
            check_tile(o,(gbs_round_tile_t){0,row,466,row==464?2:8});
        check_tile(o,(gbs_round_tile_t){114,212,10,6});
    }
    assert(!gbs_device_map_touch(4,233,233,&x,&y));
    puts("Round 466x466 tile and touch mapping passed");
}
