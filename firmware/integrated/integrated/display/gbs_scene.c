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
enum { X=240, Y=72, W=240, H=192,
#ifdef HUB_MOSAICO
       LARGE=344*344, TALL=146*374,
#else
       LARGE=0, TALL=0,
#endif
       SMALL=160*160, SHORT=66*170,
       PIXELS=LARGE+TALL+SMALL+SHORT };
/* Camera and lighting are interpolated together. A new move always departs
 * from the last rendered pose, including an interrupted zoom or a partial pan. */
typedef struct {
    float x,y,h,gx,gy,gh;
    float reading,base,dial;
} pose_t;
static const pose_t wide={249,106,138,402,81,162,0,0,0},
    paddle={159,19,345,700,-4,378,0,0,0},
    whole={259,76,181,540,50,210,0,0,0},
    focus={172,142,93,324,84,169,1,0,0},
    pair={245,119,126,403,100,145,0,0,0},
    idle={267,79,174,470,146,90,0,1,0},
    gauge={164,143,91,331.5f,106,137,0,0,1};
typedef enum { INTRO, OVERVIEW, READING, SYNCING, WAITING, TRANSFER, DIAL } shot_t;
static struct {
    lv_obj_t *view;
    lv_img_dsc_t image;
    uint16_t *pixels,*light,*art;
    shot_t shot;
    gbs_scene_t requested;
    pose_t start,pose;
    uint32_t since,next,confirmed_at,ring_start,hidden_at;
    int delta_um10;
    bool active,opened,segment_start,new_segment,apply_seen,slow;
    int first_row;
} scene;

#ifdef HUB_AMOLED_175
enum { VIEW_X=238, VIEW_Y=98, VIEW_W=200, VIEW_H=160 };
#else
#ifdef HUB_AMOLED_216
enum { VIEW_X=X, VIEW_Y=Y, SCALE=1 };
#else
enum { VIEW_X=120, VIEW_Y=43, SCALE=2 };
#endif
enum { VIEW_W=W/SCALE, VIEW_H=H/SCALE };
#endif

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
    const size_t bytes=(W*H*2+PIXELS+(VIEW_W==(int)W?0:VIEW_W*VIEW_H))*sizeof(uint16_t);
#ifdef ESP_PLATFORM
    if((uintptr_t)image_end-(uintptr_t)image_start!=PIXELS*2) return false;
    uint16_t *buf=heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!buf) return false;
    memcpy(buf+W*H*2,image_start,PIXELS*2);
#else
    uint16_t *buf=malloc(bytes);
    if(!buf) return false;
    FILE *f=fopen(GBS_ART_PATH,"rb");
#ifndef HUB_MOSAICO
    if(f && fseek(f, (344*344+146*374)*2, SEEK_SET)) { fclose(f); free(buf); return false; }
#endif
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
    scene.image=(lv_img_dsc_t){.header={.w=VIEW_W,.h=VIEW_H,.cf=LV_IMG_CF_TRUE_COLOR},
        .data_size=VIEW_W*VIEW_H*2,.data=(const uint8_t *)(VIEW_W==(int)W?scene.pixels:scene.art+PIXELS)};
    return true;
}

static void shadow(int x,int y,int width,int radius,unsigned opacity)
{
    int x0=limit(x-width-X,W),x1=limit(x+width-X,W);
    int xscale=1048576/(width*width),yscale=1048576/(radius*radius);
    int y0=limit(y-radius-Y,H);
    if(y0<scene.first_row) y0=scene.first_row;
    for(int j=y0;j<limit(y+radius+1-Y,H);++j) {
        uint16_t *row=scene.pixels+j*W;
        int dy=j+Y-y, level=1048576-dy*dy*yscale;
        for(int i=x0;i<x1;++i) {
            int dx=i+X-x;
            int fall=(level-dx*dx*xscale)>>12;
            if(fall<=0) continue;
            unsigned a=(unsigned)(fall*fall*limit(H-j-1,9)*limit(i,12))>>18;
            row[i]=mix(row[i],0x0022,(a*opacity)>>5);
        }
    }
}

static void cutout(float x,float y,float h,bool grinder,unsigned opacity)
{
    float w=grinder ? h*(187.f/480.f) : h;
    int x0=limit((int)x-X,W),x1=limit((int)(x+w+1)-X,W);
    int y0=limit((int)y-Y,H),y1=limit((int)(y+h+1)-Y,H);
    if(y0<scene.first_row)y0=scene.first_row;
    if(x0>=x1 || y0>=y1) return;
    bool large=LARGE!=0 && h>206;
    int sw=grinder?(large?146:66):(large?344:160);
    int sh=grinder?(large?374:170):sw;
    const uint16_t *src=scene.art+(grinder?(large?LARGE:LARGE+TALL+SMALL):(large?0:LARGE+TALL));
    shadow((int)(x+w*0.5f),(int)(y+h*0.972f),(int)(w*0.60f),(int)(h*0.094f),opacity);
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
            dst[i]=mix(bg,mix(top,bot,vy&31),(fade*edge[i]*opacity)>>10);
        }
    }
}

static const float tau=6.28318530718f;
#define COLD 0x8ed5ffu
#define ICE  0xc1eeffu
#define WARM 0xffbf73u
#define HOT  0xffeac3u
static float sat(float v){return v<0?0:v>1?1:v;}

static float smooth(float x){x=sat(x); return x*x*(3-2*x);}

static float glide(float x){x=sat(x);return x*x*x*(x*(x*6.f-15.f)+10.f);}

static float wavy(float x){return .5f-.5f*cosf(tau*x);}

static pose_t move(pose_t a,pose_t b,float t) {
    if(t>=1) return b;
    float q=glide(t);
    return (pose_t){a.x+(b.x-a.x)*q,a.y+(b.y-a.y)*q,a.h+(b.h-a.h)*q,
                    a.gx+(b.gx-a.gx)*q,a.gy+(b.gy-a.gy)*q,a.gh+(b.gh-a.gh)*q,
                    a.reading+(b.reading-a.reading)*q,a.base+(b.base-a.base)*q,a.dial+(b.dial-a.dial)*q};
}

static void ink(int x,int y,uint32_t col,float a) {
    x-=X; y-=Y;
    if((unsigned)x>=W||(unsigned)y>=H||a<.016f)return;
    uint16_t *d=&scene.pixels[y*W+x];
    static const int grid[]={0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5};
    float amount=32.f*sat(a)+grid[4*(y&3)+(x&3)]/16.f;
    *d=mix(*d,lv_color_hex(col).full,(unsigned)amount);
}

static void dot(float x,float y,float r,uint32_t col,float a) {
    if(a<=0)return;
    int pad=(int)r+2;
    for(int j=(int)y-pad;j<=(int)y+pad;++j) for(int i=(int)x-pad;i<=(int)x+pad;++i) {
        float dx=i-x,dy=j-y;
        ink(i,j,col,a*sat(r+.5f-sqrtf(dx*dx+dy*dy)));
    }
}

static void aura(float x,float y,float rx,float ry,uint32_t c,float opacity) {
    if(opacity<=.01f)return;
    int i0=fmaxf(X,x-rx), i1=fminf(X+W,x+rx), j0=fmaxf(Y,y-ry), j1=fminf(Y+H,y+ry);
    float invx=1.f/rx,invy=1.f/ry;
    for(int j=j0;j<j1;j++)for(int i=i0;i<i1;i++) {
        float u=(i-x)*invx,v=(j-y)*invy,b=1.f-u*u-v*v;
        if(b>0)ink(i,j,c,opacity*b*b*sat((i-X)/12.f)*sat((X+W-1-i)/10.f)*sat((Y+H-j)/10.f)*sat((j-Y)/9.f));
    }
}

static void ray(float x,float y,float x1,float y1,float thick,uint32_t c,float a) {
    float vx=x1-x,vy=y1-y,den=vx*vx+vy*vy+.0001f;
    int p=(int)thick+2;
    for(int j=(int)fminf(y,y1)-p;j<(int)fmaxf(y,y1)+p+1;j++)
        for(int i=(int)fminf(x,x1)-p;i<(int)fmaxf(x,x1)+p+1;i++) {
            float t=sat(((i-x)*vx+(j-y)*vy)/den), u=i-x-t*vx,v=j-y-t*vy;
            ink(i,j,c,a*sat(.5f+.5f*thick-sqrtf(u*u+v*v)));
        }
}

static void spark(float x,float y,uint32_t c,float a) {
    aura(x,y,12,12,c,.48f*a); dot(x,y,3.75f,c,.88f*a); dot(x,y,1.9f,0xf8fcffu,a);
}
/* A broad, low frequency base light behind the resting machine. */
static void plinth(float x,float y,float w,float h,float phase,float alpha,uint32_t color) {
    if(alpha<.01f)return;
    float b=wavy(phase);
    aura(x,y-1,w+9,19,color,alpha*(.055f+.14f*b));
    /* Rotate a unit vector by 2 pi / 432. No trig in the oval raster loop. */
    float ca=1,sa=0,c=cosf(phase*tau),sn=sinf(phase*tau);
    for(int i=0;i<432;i++) {

        float wt=(.14f+.28f*b)+.22f*(.5f+.5f*((ca*ca-sa*sa)*c+2*sa*ca*sn));
        float px=x+ca*w,py=y+sa*h,v=alpha*wt;
        int l=(int)px,k=(int)py;
        float u=px-l,f=py-k;
        ink(l,k,color,v*(1-u)*(1-f)); ink(l+1,k,color,v*u*(1-f));
        ink(l,k+1,color,v*(1-u)*f); ink(l+1,k+1,color,v*u*f);
        float next=.99989423f*ca-.01454390f*sa;
        sa=.01454390f*ca+.99989423f*sa; ca=next;
    }
}

static void route(float t,bool returning) {
    const float x0=309,x1=428;
    uint32_t color=returning?COLD:WARM,bright=returning?ICE:HOT;
    float level=smooth(t/.36f)*(1-smooth((t-2.31f)/.55f));
    if(level<=.01f)return;
    float flow=smooth((t-.14f)/2.12f);
    float sx=returning?x0:x1,dx=(returning?1:-1)*(x1-x0);
    for(int i=0;i<=172;i++) {
        float u=i/172.f, v=returning?u:1-u;
        float x=x0+(x1-x0)*v, y=130-30*v-88*v*(1-v);
        float behind=flow-u;
        float a=(.15f+.55f*sat(behind*2+.15f))*level;
        dot(x,y,.74f,color,a);
        if(behind>0&&behind<.29f)dot(x,y,1.35f,color,(1-behind/.29f)*.82f*level);
    }
    for(int i=0;i<2;i++) {
        float x=sx+dx*i, y=x==x0?130:100;
        float flash=wavy(sat((t-i*1.72f)/.91f));
        dot(x,y,5.4f+flash*4,color,level*(.20f+.15f*flash));
        dot(x,y,3,color,level);dot(x,y,1.6f,bright,level);
    }
    float v=returning?flow:1-flow;
    float x=x0+(x1-x0)*v, y=130-30*v-88*v*(1-v);
    float slope=(-118+176*v)/(x1-x0);
    float ex=(returning?1:-1)/sqrtf(1+slope*slope), ey=ex*slope;
    float shown=smooth(t/.40f)*(1.f-smooth((t-2.01f)/.32f));
    aura(x,y,14,14,color,.65f*shown);
    for(int dir=-1;dir<=1;dir+=2)
        ray(x+4*ex,y+4*ey,x-3.5f*ex+dir*ey*5,y-3.5f*ey-dir*ex*5,2.8f,bright,shown);
}

static void read_grinder(float time,float vis) {
    if(vis<.01f)return;
    float u=wavy(time/3.6f);

    plinth(357,241,73,10,time/3.6f,vis,WARM);
    for(int i=0;i<=38;i++) {
        float angle=(i/38.f-.5f)*3.75f;
        float heat=sat(1-fabsf(i/38.f-u)/.32f);
        float len=(i%5==4?8:3.7f)+heat*4;
        float sx=sinf(angle),cy=cosf(angle);
        ray(357+94*sx,170-89*cy,357+(94-len)*sx,170-(89-len)*cy,1.4f,WARM,vis*(.27f+.7f*heat));
    }
}

static void dial(float time,float a,bool locked,float elapsed,int delta) {
    if(a<.01f)return;
    float q=smooth(elapsed/2.45f);
    float breathing=wavy(time/4.5f);
    float range=1000;
    while(abs(delta)>range)range*=2;
    /* Symmetric direction scale in tenths of a micron. Text stays exact. */
    float reach=q*delta/range;
    float turn=locked ? reach : 0;
    float cx=358,cy=170;
    uint32_t col=locked?COLD:0x82b9f5;

    for(int i=-20;i<=20;i++) {
        float pos=i/20.f;
        float k=pos*2.10f;
        float sx=sinf(k),sy=-cosf(k);
        float mark=locked?sat(1-fabsf(turn-pos)/.28f): .09f+.47f*sat(1.f-fabsf(fabsf(pos)-breathing)*2.7f);
        float len=(i%4==0?10:i%2==0?7:4)+mark*2;
        ray(cx+sx*96,cy+sy*88,cx+sx*(96-len),cy+sy*(88-len),i%4==0?2.f:1.3f,col,
            a*(.29f+.62f*mark));
    }
    for(int j=-1;j<=1;j+=2) {
        float x=cx+j*74,y=230;
        float o=a*((locked && j*delta>0)?1:.48f);
        ray(x-4,y,x+4,y,1.85f,col,o);
        if(j==1) ray(x,y-4,x,y+4,1.85f,col,o);
    }
    if(locked) {
        int steps=(int)(fabsf(turn)*180);
        for(int i=0;i<steps;i++) {
            float t=i/(float)steps,theta=t*turn*2.10f;
            dot(cx+sinf(theta)*81,cy-cosf(theta)*73,1.1f,col,.32f+.55f*t);
        }
        float theta=turn*2.10f;
        spark(cx+sinf(theta)*81,cy-cosf(theta)*73,ICE,a*smooth(elapsed/.32f));
    }
}

static void draw(pose_t p)
{
    /* The close-up at boot is intentionally cropped. In a pan the outer
     * machine fades as it moves beyond the edge of the artwork. */
    unsigned left=(unsigned)(32*(1-smooth((p.reading+p.dial)*1.8f))+.5f);
    unsigned right=(unsigned)(32*smooth((452.f-p.gx)/45.f)+.5f);
    if(left) cutout(p.x,p.y,p.h,false,left);
    if(right) cutout(p.gx,p.gy,p.gh,true,right);
    scene.pose=p;
}

static void enter(shot_t shot,uint32_t now)
{
    scene.shot=shot;
    scene.start=scene.pose;
    scene.since=scene.next=now;
    scene.active=scene.new_segment=true;
    scene.slow=false;
    if(shot==READING||shot==WAITING) scene.ring_start=now;
    scene.apply_seen=false;
}

void gbs_scene_close(void)
{
    if(scene.view) scene.hidden_at=lv_tick_get();
    scene.view=NULL;
}

/* Keep the same camera timeline on the 240 x 280 LCD. Average samples
 * in RGB565 before handing a native-size strip to LVGL and the SPI driver. */
static void compose_view(void)
{
#ifdef HUB_AMOLED_175
    // Keep the original camera path. Filter 6 source pixels into 5 native pixels.
    uint16_t *dst=scene.art+PIXELS;
    for(int j=scene.first_row*VIEW_H/H;j<VIEW_H;j++) {
        const uint16_t *row=scene.pixels+(j*6/5)*W;
        unsigned fy=(j%5)*6+3;
        for(int i=0;i<VIEW_W;i++) {
            const uint16_t *a=row+i*6/5;
            unsigned fx=(i%5)*6+3;
            dst[j*VIEW_W+i]=mix(mix(a[0],a[1],fx),mix(a[W],a[W+1],fx),fy);
        }
    }
#elif !defined(HUB_AMOLED_216)
    uint16_t *dst=scene.art+PIXELS;
    for(int j=scene.first_row/SCALE;j<VIEW_H;++j) {
        const uint16_t *row=scene.pixels+j*SCALE*W;
        for(int i=0;i<VIEW_W;++i) {
            const uint16_t *a=row+i*SCALE;
            uint16_t top=mix(a[0],a[1],16),bottom=mix(a[W],a[W+1],16);
            dst[j*VIEW_W+i]=mix(top,bottom,16);
        }
    }
#endif
}

void gbs_scene_open(lv_obj_t *screen)
{
    if(!prepare()) return;
    uint32_t now=lv_tick_get();
    if(!scene.opened) {
        scene.opened=true;
        scene.requested=SCENE_WIDE;
        memcpy(scene.pixels,scene.light,W*H*sizeof(uint16_t));
        draw(paddle);
        enter(INTRO,now+260);
    } else if(scene.active) {
        /* Keep the last frame across navigation. Only the camera clock
         * pauses. The next UI refresh can still redirect a pending move. */
        uint32_t gap=now-scene.hidden_at;
        scene.since+=gap;
        scene.next+=gap;
        scene.ring_start+=gap;
        scene.confirmed_at+=gap;
        scene.new_segment=true;
    }
    compose_view();
    scene.view=lv_img_create(screen);
    lv_img_set_src(scene.view,&scene.image);
    lv_obj_clear_flag(scene.view,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(scene.view,VIEW_X,VIEW_Y);
}

static bool receipt(gbs_scene_t s)
{
    return s==SCENE_CHECKING || s==SCENE_CONFIRMED || s==SCENE_UNKNOWN;
}

/* Only presentation time is buffered. Labels, input and protocol deadlines
 * are owned elsewhere. No extraction-start event is inferred from a timer. */
static void advance(uint32_t now)
{
    uint32_t ms=now-scene.since;
    switch(scene.requested) {
    case SCENE_WIDE:
        if(scene.shot!=OVERVIEW && scene.shot!=INTRO) enter(OVERVIEW,now);
        break;
    case SCENE_GRIND:
        if(scene.shot!=READING) enter(READING,now);
        break;
    case SCENE_APPLY:
    case SCENE_WAIT:
        if(scene.shot==READING && ms<2370) return;
        if(scene.requested==SCENE_APPLY || scene.apply_seen) {
            if(scene.shot!=SYNCING) enter(SYNCING,now);
        } else if(scene.shot!=WAITING && (scene.shot!=SYNCING || ms>=4100)) {
            enter(WAITING,now);
        }
        break;
    case SCENE_CHECKING:
    case SCENE_CONFIRMED:
    case SCENE_UNKNOWN:
        if(scene.shot==TRANSFER && ms<4100) return;
        if(scene.requested==SCENE_UNKNOWN) {
            if(scene.shot!=OVERVIEW) enter(OVERVIEW,now);
        } else if(scene.shot!=DIAL) enter(DIAL,now);
        break;
    }
}

void gbs_scene_select(gbs_scene_t s,int delta_um10)
{
    if(!scene.view || (scene.requested==s && scene.delta_um10==delta_um10)) return;
    uint32_t now=lv_tick_get();
    bool first_receipt=receipt(s) && !receipt(scene.requested);
    scene.requested=s;
    scene.delta_um10=delta_um10;
    if(s==SCENE_CONFIRMED) scene.confirmed_at=now;
    if(s==SCENE_APPLY && scene.shot==READING) scene.apply_seen=true;
    /* A fast successful delivery may never publish a pending state. Start
     * the return arc exactly once on the receipt, even in that case. */
    if(first_receipt) enter(TRANSFER,now);
    else advance(now);
    if(scene.shot==DIAL && s==SCENE_CONFIRMED) {
        scene.active=scene.new_segment=true;
        scene.next=now;
    }
}

bool gbs_scene_segment_start(void) {return scene.segment_start;}
bool gbs_scene_active(void) {return scene.view && scene.active;}
int32_t gbs_scene_wait_ms(void) {return (int32_t)(scene.next-lv_tick_get());}

bool gbs_scene_step(uint32_t now)
{
    if(!gbs_scene_active() || (int32_t)(now-scene.next)<0) return false;
    advance(now);
    uint32_t ms=now-scene.since;
    float t=ms*.001f;
    pose_t p;
    bool slow=false,locked=false;
    float elapsed=0;
    switch(scene.shot) {
    case INTRO:
        p=ms<1300?move(paddle,whole,t/1.12f):move(whole,wide,(t-1.30f)/1.12f);
        if(ms>=2420) scene.active=false;
        break;
    case READING:
        p=move(scene.start,focus,t/1.36f);
        slow=ms>=1400;
        break;
    case SYNCING:
    case TRANSFER:
        p=move(scene.start,pair,t/1.42f);
        if(scene.shot==SYNCING && ms>=4100) scene.active=false;
        break;
    case WAITING:
        p=move(scene.start,idle,t/1.64f);
        slow=ms>=1700;
        break;
    case DIAL:
        p=move(scene.start,gauge,t/1.54f);
        locked=scene.requested==SCENE_CONFIRMED && ms>=1540;
        if(locked) {
            uint32_t age=now-scene.confirmed_at;
            if(age>ms-1540) age=ms-1540;
            elapsed=age*.001f;
            if(age>=2750) scene.active=false;
        } else slow=ms>=1540;
        break;
    case OVERVIEW:
    default:
        p=move(scene.start,wide,t/1.48f);
        if(ms>=1480) scene.active=false;
        break;
    }

    /* After settling, only the base light changes. Repaint its 52 rows
     * behind the machine, avoiding a full artwork transfer on every breath. */
    scene.first_row=(scene.shot==WAITING && scene.slow && slow)?H-52:0;
    size_t offset=(size_t)scene.first_row*W;
    memcpy(scene.pixels+offset,scene.light+offset,(W*H-offset)*sizeof(uint16_t));
    float phase=(now-scene.ring_start)*.001f;
    read_grinder(phase,p.reading);
    plinth(354,236,102,14,(phase-1.10f)/4.5f,p.base,COLD);
    dial(t,p.dial,locked,elapsed,scene.delta_um10);
    draw(p);
    if(scene.shot==SYNCING || scene.shot==TRANSFER)
        route(t-(scene.shot==TRANSFER?1.16f:1.23f),scene.shot==TRANSFER);

    scene.segment_start=scene.new_segment || scene.slow!=slow;
    scene.new_segment=false;
    scene.slow=slow;
    unsigned fps=slow?10:30;
    scene.next=scene.since+((ms*fps/1000+1)*1000+fps-1)/fps;
    compose_view();
    lv_area_t area={VIEW_X,VIEW_Y+scene.first_row*VIEW_H/H,VIEW_X+VIEW_W-1,VIEW_Y+VIEW_H-1};
    lv_obj_invalidate_area(scene.view,&area);
    return true;
}
