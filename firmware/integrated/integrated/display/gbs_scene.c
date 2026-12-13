#include "gbs_scene.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
extern const uint8_t image_start[] asm("_binary_mosaico_rgb_start");
extern const uint8_t image_end[] asm("_binary_mosaico_rgb_end");
#else
#include <stdio.h>
#endif

/* Only the area behind the two machines changes. Pixels are native RGB565;
 * zero in a cutout is transparent. The real panel handles rotation. */
enum { X=240, Y=72, W=240, H=192, MS=1120,
       LARGE=344*344, SMALL=160*160, TALL=146*374, SHORT=66*170,
       PIXELS=LARGE+TALL+SMALL+SHORT };
typedef struct { float x,y,h,gx,gy,gh; } pose_t;
static const pose_t wide={249,106,138,402,81,162}, chute={-124,-3,285,289,-79,373},
    recipe={247,101,143,408,79,165}, whole={259,76,181,540,50,210},
    paddle={159,19,345,700,-4,378}, receipt={253,114,132,408,90,153};
static struct {
    lv_obj_t *view;
    lv_img_dsc_t image;
    uint16_t *pixels,*light,*art;
    gbs_scene_t stage;
    pose_t start,pose;
    uint32_t since,next;
    bool active,opened,intro,segment_start,new_segment;
} scene;

static inline uint16_t mix(uint16_t a,uint16_t b,unsigned alpha)
{
    if(!alpha) return a;
    if(alpha>=32) return b;
    uint32_t x=((uint32_t)a|(uint32_t)a<<16)&0x07e0f81f;
    uint32_t y=((uint32_t)b|(uint32_t)b<<16)&0x07e0f81f;
    uint32_t z=(x+(((y-x)*alpha)>>5))&0x07e0f81f;
    return (uint16_t)(z|(z>>16));
}

static int limit(int i,int high) { return i<0 ? 0 : i>high ? high : i; }
static float falloff(int dx,int dy,int rx,int ry)
{
    float a=(float)dx/rx,b=(float)dy/ry;
    float s=1-a*a-b*b;
    return s>0 ? s*s : 0;
}

static bool prepare(void)
{
    if(scene.pixels) return true;
    const size_t bytes=(W*H*2+PIXELS)*sizeof(uint16_t);
#ifdef ESP_PLATFORM
    if((uintptr_t)image_end-(uintptr_t)image_start!=PIXELS*2) return false;
    uint16_t *buf=heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!buf) return false;
    memcpy(buf+W*H*2,image_start,PIXELS*2);
#else
    uint16_t *buf=malloc(bytes);
    if(!buf) return false;
    FILE *f=fopen(GBS_ART_PATH,"rb");
    bool ok=f && fread(buf+W*H*2,2,PIXELS,f)==PIXELS && fgetc(f)==EOF;
    if(f) fclose(f);
    if(!ok) { free(buf); return false; }
#endif
    scene.pixels=buf; scene.light=buf+W*H; scene.art=buf+W*H*2;
    /* Precompute the soft blue light with ordered dithering to prevent bands. */
    static const int dither[4][4]={{0,8,2,10},{12,4,14,6},{3,11,1,9},{15,7,13,5}};
    for(int j=0;j<H;++j) for(int i=0;i<W;++i) {
        int x=X+i,y=Y+j;
        float light=0.78f*falloff(x-367,y-167,158,110)+
            0.37f*falloff(x-362,y-221,151,48)+0.32f*falloff(x-362,y-238,129,17);
        light*=limit(j,15)*limit(H-1-j,15)*limit(i,30)/6750.f;
        int d=dither[y%4][x%4];
        int r=1+(int)(light*6.7f+d/16.f),g=4+(int)(light*20.2f+d/16.f),b=4+(int)(light*15.f+d/16.f);
        scene.light[j*W+i]=(uint16_t)((r<<11)|(g<<5)|b);
    }
    scene.image=(lv_img_dsc_t){.header={.w=W,.h=H,.cf=LV_IMG_CF_TRUE_COLOR},
        .data_size=W*H*2,.data=(const uint8_t *)scene.pixels};
    return true;
}

static void shadow(int x,int y,int width,int radius)
{
    int x0=limit(x-width-X,W),x1=limit(x+width-X,W);
    int xscale=1048576/(width*width),yscale=1048576/(radius*radius);
    for(int j=limit(y-radius-Y,H);j<limit(y+radius+1-Y,H);++j) {
        uint16_t *row=scene.pixels+j*W;
        int dy=j+Y-y, level=1048576-dy*dy*yscale;
        for(int i=x0;i<x1;++i) {
            int dx=i+X-x;
            int fall=(level-dx*dx*xscale)>>12;
            if(fall<=0) continue;
            unsigned a=(unsigned)(fall*fall*limit(H-j-1,9)*limit(i,12))>>18;
            row[i]=mix(row[i],0x0022,a);
        }
    }
}

static void cutout(float x,float y,float h,bool grinder)
{
    float w=grinder ? h*(187.f/480.f) : h;
    int x0=limit((int)x-X,W),x1=limit((int)(x+w+1)-X,W);
    int y0=limit((int)y-Y,H),y1=limit((int)(y+h+1)-Y,H);
    if(x0>=x1 || y0>=y1) return;
    bool large=h>206;
    int sw=grinder?(large?146:66):(large?344:160);
    int sh=grinder?(large?374:170):sw;
    const uint16_t *src=scene.art+(grinder?(large?LARGE:LARGE+TALL+SMALL):(large?0:LARGE+TALL));
    shadow((int)(x+w*0.5f),(int)(y+h*0.972f),(int)(w*0.60f),(int)(h*0.094f));
    /* Resample from the matching level with fixed-point, subpixel positions.
     * Use a small stack table for the repeated horizontal lookups. */
    uint16_t map[W];
    int dx=(int)((sw-1)*65536.f/w),dy=(int)((sh-1)*65536.f/h);
    int u=(int)((X+x0-x)*dx),v=(int)((Y+y0-y)*dy);
    for(int i=x0;i<x1;++i,u+=dx) map[i]=limit(u>>11,(sw-1)*32-1);
    int fx=large? (int)(14+limit((int)h-205,140)*0.24f):9;
    int fy=large? (int)(15+limit((int)h-206,130)*0.2f):6;
    uint8_t edge[W];
    for(int i=x0;i<x1;++i) edge[i]=limit(i*32/fx,32);
    for(int j=y0;j<y1;++j,v+=dy) {
        unsigned vy=limit(v>>11,(sh-1)*32-1);
        const uint16_t *r=src+(vy>>5)*sw;
        uint16_t *dst=scene.pixels+j*W;
        int fade=limit((j<H-1-j?j:H-1-j)*32/fy,32);
        for(int i=x0;i<x1;++i) {
            unsigned tx=map[i],a=tx&31;
            const uint16_t *p=r+(tx>>5);
            uint16_t tl=p[0],tr=p[1],bl=p[sw],br=p[sw+1];
            if(!(tl|tr|bl|br)) continue;
            uint16_t bg=dst[i];
            uint16_t top=mix(tl?tl:bg,tr?tr:bg,a),bot=mix(bl?bl:bg,br?br:bg,a);
            dst[i]=mix(bg,mix(top,bot,vy&31),(fade*edge[i])>>5);
        }
    }
}

static void transfer(float progress,bool to_grinder)
{
    if(progress<=0 || progress>=1) return;
    float t=progress*progress*(3-2*progress);
    int x=(int)(384+23*(to_grinder?t:1-t))-X;
    int y=(int)(172-12*sinf(3.14159f*t))-Y;
    uint16_t ink=lv_color_hex(to_grinder?0x9ecaff:0xffcf89).full;
    unsigned opacity=limit((int)(192*(progress<0.5f?progress:1-progress)),32);
    for(int j=-15;j<=15;++j) for(int i=-15;i<=15;++i) {
        int u=to_grinder?i:-i;
        bool wing=u>=-8 && u<=9 && abs(j)*2<=9-u && (u>0 || abs(j)*3>=-u);
        unsigned a=wing?opacity:(unsigned)(opacity*0.36f*falloff(i,j,15,15));
        uint16_t *d=&scene.pixels[(y+j)*W+x+i];
        *d=mix(*d,ink,a);
    }
}

static void draw(pose_t p,uint32_t ms)
{
    memcpy(scene.pixels,scene.light,W*H*2);
    cutout(p.x,p.y,p.h,false);
    cutout(p.gx,p.gy,p.gh,true);
    if(scene.stage==SCENE_APPLY || scene.stage==SCENE_SEND)
        transfer(((float)ms-MS)/1460.f,scene.stage==SCENE_SEND);
    scene.pose=p;
}

/* EquipmentScene's cubic Bezier (0.42, 0, 0.18, 1), solved in elapsed time. */
static pose_t interpolate(pose_t from,pose_t to,uint32_t time)
{
    if(time>=MS) return to;
    float x=time/(float)MS,l=0,r=1;
    for(int i=0;i<13;++i) {
        float u=(l+r)*0.5f,v=1-u;
        if(1.26f*v*v*u+0.54f*v*u*u+u*u*u<x) l=u;
        else r=u;
    }
    float t=l*l*(3-2*l);
    return (pose_t){from.x+(to.x-from.x)*t,from.y+(to.y-from.y)*t,from.h+(to.h-from.h)*t,
        from.gx+(to.gx-from.gx)*t,from.gy+(to.gy-from.gy)*t,from.gh+(to.gh-from.gh)*t};
}

static pose_t rest(gbs_scene_t s)
{
    switch(s) {
    case SCENE_GRIND:return chute;
    case SCENE_APPLY:return recipe;
    case SCENE_BREW:return whole;
    case SCENE_SEND:case SCENE_RECEIPT:return receipt;
    default:return wide;
    }
}

void gbs_scene_close(void)
{
    scene.active=false;
    scene.view=NULL;
}

void gbs_scene_open(lv_obj_t *screen)
{
    if(!prepare()) return; /* All controls remain available without artwork. */
    bool first=!scene.opened;
    scene.opened=true;
    scene.stage=SCENE_WIDE;
    scene.intro=first;
    scene.start=first?paddle:wide;
    draw(scene.start,0);
    scene.view=lv_img_create(screen);
    lv_img_set_src(scene.view,&scene.image);
    lv_obj_clear_flag(scene.view,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(scene.view,X,Y);
    scene.active=first;
    scene.new_segment=true;
    scene.since=lv_tick_get()+260;
    scene.next=scene.since;
}

void gbs_scene_select(gbs_scene_t s)
{
    if(!scene.view || scene.stage==s) return;
    scene.intro=false;
    scene.stage=s;
    scene.start=scene.pose;
    scene.since=scene.next=lv_tick_get();
    scene.active=true;
    scene.new_segment=true;
}

bool gbs_scene_segment_start(void) {return scene.segment_start;}
bool gbs_scene_active(void) {return scene.active;}
int32_t gbs_scene_wait_ms(void) {return (int32_t)(scene.next-lv_tick_get());}

bool gbs_scene_step(uint32_t now)
{
    if(!scene.active || (int32_t)(now-scene.next)<0) return false;
    uint32_t ms=now-scene.since,end=MS;
    pose_t p=interpolate(scene.start,rest(scene.stage),ms);
    if(scene.intro) {
        end=MS*2+180;
        p=ms<=MS+180?interpolate(paddle,whole,ms):interpolate(whole,wide,ms-MS-180);
    } else if(scene.stage==SCENE_BREW) {
        end=3460+MS;
        if(ms>=3460) p=interpolate(paddle,whole,ms-3460);
        else if(ms>=1700) p=interpolate(whole,paddle,ms-1700);
    } else if(scene.stage==SCENE_SEND || scene.stage==SCENE_APPLY) end=MS+1460;
    scene.segment_start=scene.new_segment;
    scene.new_segment=false;
    draw(p,ms);
    scene.active=ms<end;
    /* Schedule against the original timestamp. Never queue missed frames. */
    const uint32_t target=ms*30/1000+1;
    scene.next=scene.since+(target*1000+29)/30;
    if(scene.intro && ms>=MS && ms<MS+180) {
        scene.next=scene.since+MS+180;
        scene.new_segment=true;
    }
    if(scene.stage==SCENE_BREW) {
        if(ms>=MS && ms<1700) {scene.next=scene.since+1700;scene.new_segment=true;}
        else if(ms>=1700+MS && ms<3460) {scene.next=scene.since+3460;scene.new_segment=true;}
    }
    lv_obj_invalidate(scene.view);
    return true;
}
