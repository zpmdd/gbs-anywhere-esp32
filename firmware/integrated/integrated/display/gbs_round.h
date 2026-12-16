#pragma once
#include "gbs_device.h"

enum { GBS_ROUND_SIZE=466, GBS_ROUND_LAST=GBS_ROUND_SIZE-1 };

static inline bool gbs_round_inside(int x,int y)
{
    if ((unsigned)x>=GBS_ROUND_SIZE || (unsigned)y>=GBS_ROUND_SIZE) return false;
    int dx=2*x-GBS_ROUND_LAST, dy=2*y-GBS_ROUND_LAST;
    return dx*dx+dy*dy<=GBS_ROUND_SIZE*GBS_ROUND_SIZE;
}

/* Map a logical LVGL tile into the fixed CO5300 window. Rotate the tile
 * itself as well as its origin. The display driver adds the X gap once. */
typedef struct { int x,y,w,h; } gbs_round_tile_t;
static inline gbs_round_tile_t gbs_round_rotate(gbs_round_tile_t a,gbs_orientation_t o,
                                               const uint16_t *src,uint16_t *dst)
{
    const int n=GBS_ROUND_SIZE,w=a.w,h=a.h;
    switch(o) {
    case GBS_ORIENTATION_USB_BOTTOM:
        for(int y=0;y<h;y++) for(int x=0;x<w;x++) dst[(w-1-x)*h+y]=src[y*w+x];
        return (gbs_round_tile_t){a.y,n-a.x-w,h,w};
    case GBS_ORIENTATION_USB_LEFT:
        for(int i=0;i<w*h;i++) dst[w*h-1-i]=src[i];
        return (gbs_round_tile_t){n-a.x-w,n-a.y-h,w,h};
    case GBS_ORIENTATION_USB_TOP:
        for(int y=0;y<h;y++) for(int x=0;x<w;x++) dst[x*h+h-1-y]=src[y*w+x];
        return (gbs_round_tile_t){n-a.y-h,a.x,h,w};
    default:
        return a; // Caller transmits the original buffer for the native orientation.
    }
}
