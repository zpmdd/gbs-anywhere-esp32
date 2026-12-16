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
       PIXELS=LARGE+TALL+SMALL+SHORT,
       /* At the settled pose this box includes both pools of warm light. */
       CUP_X=312, CUP_Y=156, CUP_W=112, CUP_H=92 };
_Static_assert(CUP_X>=X && CUP_X+CUP_W<=X+W && CUP_Y>=Y && CUP_Y+CUP_H<=Y+H,
               "Cup redraw must fit the equipment view");
/* Camera and lighting are interpolated together. A new move always departs
 * from the last rendered pose, including an interrupted zoom or a partial pan. */
typedef struct {
    float x,y,h,gx,gy,gh;
    float reading,dial;
} pose_t;
static const pose_t wide={249,106,138,402,81,162,0,0},
    paddle={159,19,345,700,-4,378,0,0},
    whole={259,76,181,540,50,210,0,0},
    focus={172,142,93,324,84,169,1,0},
    pair={245,119,126,403,100,145,0,0},
    /* Medium framing keeps both spouts, the cup and the drip tray visible. */
    brew_head={224,49,240,620,50,210,0,0},
    gauge={164,143,91,331.5f,106,137,0,1};
typedef enum { INTRO, OVERVIEW, READING, SYNCING, WAITING, PULLBACK, TRANSFER, DIAL } shot_t;
static struct {
    lv_obj_t *view;
    lv_img_dsc_t image;
    uint16_t *pixels,*light,*art,*cup_background;
    float cup_alpha,cup_from,cup_age;
    bool settled;
    shot_t shot;
    gbs_scene_t requested;
    pose_t start,pose;
    uint32_t since,next,confirmed_at,ring_start,hidden_at;
    int delta_um10;
    bool active,opened,segment_start,new_segment,apply_seen,slow;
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
    const size_t scaled_pixels=VIEW_W==(int)W?0:VIEW_W*VIEW_H;
    const size_t bytes=(W*H*2+PIXELS+scaled_pixels+CUP_W*CUP_H)*sizeof(uint16_t);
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
    scene.cup_background=scene.art+PIXELS+scaled_pixels;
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
                    a.reading+(b.reading-a.reading)*q,a.dial+(b.dial-a.dial)*q};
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
    /* Fade the outer machine as it pans beyond the artwork. */
    unsigned left=(unsigned)(32*(1-smooth((p.reading+p.dial)*1.8f))+.5f);
    unsigned right=(unsigned)(32*smooth((452.f-p.gx)/45.f)+.5f);
    if(left) cutout(p.x,p.y,p.h,false,left);
    if(right) cutout(p.gx,p.gy,p.gh,true,right);
    scene.pose=p;
}

/* Decorative waiting animation in a 240-unit machine frame. The scene
 * clock is independent of the brew timer, machine data and receipt state. */
static uint32_t brew_color(int r,int g,int b) {
    return (limit(r,255)<<16)|(limit(g,255)<<8)|limit(b,255);
}
static inline float rim(float x,float y,float a,float b) {
    return (x*x)/(a*a)+(y*y)/(b*b);
}
static void draw_jet(float x, float top,float floor_y,float start,float t,float scale,float strength,float offset) {
    float elapsed=t-start, fall=floor_y-top;
    if(elapsed<=0 || strength<.01f) return;
    float wet=glide(elapsed/.22f);
    if(elapsed<.69f) {
        float dt=fmodf(elapsed,.34f),v=sat((dt-.14f)/.20f);
        float drop=top+v*v*fall;
        float r=1.50f*scale*(.52f+.55f*smooth(dt/.14f));
        if(v>.01f)ray(x,drop,x,drop-v*r*1.6f,r*1.25f,0x6e2809,strength);
        dot(x,drop,r+.12f,0x6e2707,strength*wet);
        dot(x-.3f*r,drop-.4f*r,.70f*scale,0xffbe58,strength*wet);
        return;
    }
    float head=sat((elapsed-.69f)/.24f);
    float tail=sat((elapsed-5.45f)/.30f);
    float y0=top+fall*tail*tail,y1=top+fall*head*head;
    float glow=.5f+.5f*sinf(t*5+offset);
    if(tail>=1.f)return;
    float w=scale*(2.7f+.25f*glow);
    ray(x,y0,x,y1,w+.4f,0x612100,strength);
    ray(x+.1f*scale,y0+.2f,x+.1f*scale,y1,w*.70f,0xc45d12,strength);
    ray(x-.24f*scale,y0+.3f,x-.24f*scale,y1,w*.29f,0xffbe50,strength*(.75f+.21f*glow));
    float h=fmodf(t*2.6f+offset,1.f);
    if(head>=1 && tail==0) {
        ray(x-.28f*scale,y0+h*fall,x-.28f*scale,y0+(h+.17f*(1-h))*fall,.84f*scale,0xffdd91,strength*.88f);
        dot(x,y1,1.5f*scale,0x8d3907,strength);
        dot(x-.24f*scale,y1,.75f*scale,0xfca83b,strength);
    }
}
static void draw_cup(pose_t p,float t,float opacity)
{
    const float scale=p.h/240.f,cx=p.x+143.f*scale,cy=p.y+160.5f*scale;
    if(opacity<=.01f)return;
    float time=t-6.f;
    /* The stream pauses between cycles. Keep the crema in the cup. */
    float cycle=time>0.f?fmodf(time,8.7f):time;
    float coffee=smooth((time-.30f)/1.44f);
    float pulse=smooth(cycle/.5f)*(1-smooth((cycle-5.62f)/.42f));
    float lit=.37f+.32f*wavy((t-.30f)/2.9f)+.28f*coffee;
    float beats=.5f+.5f*sinf(time*5.6f);
    aura(cx,cy-scale*10,scale*50,scale*39,0xffbb61,opacity*lit*.32f);
    aura(cx,cy+scale*18,scale*49,scale*15,0xffb053,opacity*lit*.38f);
    // Keep the rim, liquid and foot level as the camera moves.
    for(int j=(int)(cy-8*scale);j<cy+31*scale;j++) {
        float y=(j+.5f-cy)/scale;
        float w=22.7f-.06f*y-.007f*y*y;
        float warmth=lit*sat(1-y/18.f);
        for(int i=(int)(cx-39*scale);i<cx+34*scale;i++) {
            float x=(i+.5f-cx)/scale;
            float dusk=1.f-rim(x-2,y-23,30,7);
            if(dusk>0)ink(i,j,0x0e1420,opacity*sat(dusk*1.35f)*.91f);
            float h=x<-12 && y<18 ? sqrtf(rim(x+24,y-7.6f,8.6f,7.6f)) : 2.f;
            float handle=sat((1.21f-h)*8)*sat((h-.60f)*7);
            if(handle>0){
                int shade=limit((int)(211-y*1.8f+28*cosf((h-.98f)*7)),253);
                ink(i,j,brew_color(shade,shade+3,shade+6),opacity*handle);
            }
            float foot=rim(x,y-21.1f,13.7f,3.38f);
            if(foot<1.25f) ink(i,j,y>22.f?0x9dabbc:0xe4e6eb,opacity*sat((1.24f-foot)*2.9f));
            float u=x/w, edge=fabsf(u);
            float xx=x*x/(21.f*21.f);
            float end=21.95f-8.7f*xx*xx;
            if(y>=0 && y<end+.7f && edge<1.07f){
                float gloss=expf(-((u+.52f)*(u+.52f))*77)*15+expf(-((u-.86f)*(u-.86f))*148)*21;
                float shade=226-44*u-54*u*u-22*smooth((y-12.f)/9.f)+gloss;
                float warm=warmth*sat(1-u*u);
                ink(i,j,brew_color(shade+39*warm,shade+4+14*warm,shade+12-20*warm),opacity*sat((1.f-edge)*scale*w+.5f)*sat(end-y+.5f));
            }
            if(fabsf(y)>7.f || fabsf(x)>26.f) continue;
            float rr=sqrtf(rim(x,y,22.75f,5.92f));
            if(rr<1.13f) {
                float f=opacity*sat((1.10f-rr)*5.6f);
                ink(i,j,y>0 ? 0xfff6df:0xf7fbff,f);
                float interior=sat((.885f-rr)*10.f);
                float q=162+57*y/6.f+24*rr;
                ink(i,j,brew_color(q+26,q+15,q-2),f*interior);
                float k=rim(x,y-.22f,19.6f,4.76f);
                if(k<1.2f && coffee>.001f) {
                    float dx=fabsf(x)-10.f,dy=y-.6f;
                    float wave=sqrtf(dx*dx+dy*dy*7.f);
                    float a=.5f+.5f*sinf(wave*1.9f-15*time);
                    float crema=31*sat(k)+17*sinf(.27f*x+.6f*y+time*3.4f)+22*beats+18*a;
                    float shine=sat((a-.79f)*5.f)*sat(1-wave/10.f)*pulse;
                    ink(i,j,brew_color(152+crema+65*shine,64+crema*.85f+52*shine,9+crema*.40f+35*shine),
                           f*coffee*interior*sat((1.1f-k)*5.f));
                }
            }
        }
    }
    float alpha=opacity*(1-smooth((cycle-5.6f)/.18f));
    draw_jet(cx-10.f*scale,p.y+141.4f*scale,cy+.6f*scale,0,cycle,scale,alpha,.4f);
    draw_jet(cx+10.f*scale,p.y+137.3f*scale,cy+.6f*scale,.13f,cycle,scale,alpha,1.8f);
}

/* Save a clean RGB565 patch once at the end of the push. This avoids
 * resampling the entire machine or accumulating light over previous frames. */
static void cup_patch(bool restore)
{
    for(int y=0;y<CUP_H;y++) {
        uint16_t *view=scene.pixels+(CUP_Y-Y+y)*W+(CUP_X-X);
        uint16_t *saved=scene.cup_background+y*CUP_W;
        if(restore) memcpy(view,saved,CUP_W*sizeof(*view));
        else memcpy(saved,view,CUP_W*sizeof(*view));
    }
}

static void enter(shot_t shot,uint32_t now)
{
    scene.shot=shot;
    scene.start=scene.pose;
    scene.cup_from=scene.cup_alpha;
    scene.settled=false;
    scene.since=scene.next=now;
    scene.active=scene.new_segment=true;
    scene.slow=false;
    if(shot==READING) scene.ring_start=now;
    scene.apply_seen=false;
}

void gbs_scene_close(void)
{
    if(scene.view) scene.hidden_at=lv_tick_get();
    scene.view=NULL;
}

/* Scale the same dirty rectangle for the native buffer and LVGL. Round
 * outwards to cover all filtered pixels along the edges of the cup. */
static lv_area_t compose_view(bool patch)
{
    int x0=patch?(CUP_X-X)*VIEW_W/W:0, y0=patch?(CUP_Y-Y)*VIEW_H/H:0;
    int x1=patch?((CUP_X+CUP_W-X)*VIEW_W+W-1)/W:VIEW_W;
    int y1=patch?((CUP_Y+CUP_H-Y)*VIEW_H+H-1)/H:VIEW_H;
#ifdef HUB_AMOLED_175
    // Keep the original camera path. Filter 6 source pixels into 5 native pixels.
    uint16_t *dst=scene.art+PIXELS;
    for(int j=y0;j<y1;j++) {
        const uint16_t *row=scene.pixels+(j*6/5)*W;
        unsigned fy=(j%5)*6+3;
        for(int i=x0;i<x1;i++) {
            const uint16_t *a=row+i*6/5;
            unsigned fx=(i%5)*6+3;
            dst[j*VIEW_W+i]=mix(mix(a[0],a[1],fx),mix(a[W],a[W+1],fx),fy);
        }
    }
#elif !defined(HUB_AMOLED_216)
    uint16_t *dst=scene.art+PIXELS;
    for(int j=y0;j<y1;++j) {
        const uint16_t *row=scene.pixels+j*SCALE*W;
        for(int i=x0;i<x1;++i) {
            const uint16_t *a=row+i*SCALE;
            uint16_t top=mix(a[0],a[1],16),bottom=mix(a[W],a[W+1],16);
            dst[j*VIEW_W+i]=mix(top,bottom,16);
        }
    }
#endif
    return (lv_area_t){VIEW_X+x0,VIEW_Y+y0,VIEW_X+x1-1,VIEW_Y+y1-1};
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
    compose_view(false);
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
    case SCENE_SENDING:
        if(scene.shot!=PULLBACK) enter(PULLBACK,now);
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
        p=move(scene.start,brew_head,t/3.20f);
        break;
    case PULLBACK:
        p=move(scene.start,whole,t/1.42f);
        if(ms>=1420) scene.active=false;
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

    bool patch_only=scene.settled;
    if(patch_only) {
        cup_patch(true);
    } else {
        memcpy(scene.pixels,scene.light,W*H*sizeof(uint16_t));
        float phase=(now-scene.ring_start)*.001f;
        read_grinder(phase,p.reading);
        dial(t,p.dial,locked,elapsed,scene.delta_um10);
        draw(p);
        if(scene.shot==WAITING && ms>=3200) {
            cup_patch(false);
            scene.settled=true;
        }
    }
    if(scene.shot==WAITING) {
        scene.cup_age=t;
        scene.cup_alpha=scene.cup_from+(1.f-scene.cup_from)*smooth((t-.45f)/1.50f);
    } else {
        // Fade from the last rendered cup even when a receipt skips sending.
        scene.cup_alpha=scene.cup_from*(1.f-smooth((t-.05f)/.43f));
    }
    draw_cup(p,scene.cup_age,scene.cup_alpha);
    if(scene.shot==SYNCING || scene.shot==TRANSFER)
        route(t-(scene.shot==TRANSFER?1.16f:1.23f),scene.shot==TRANSFER);

    scene.segment_start=scene.new_segment || scene.slow!=slow;
    scene.new_segment=false;
    scene.slow=slow;
    unsigned fps=scene.settled?25:slow?10:30;
    scene.next=scene.since+((ms*fps/1000+1)*1000+fps-1)/fps;
    lv_area_t area=compose_view(patch_only);
    lv_obj_invalidate_area(scene.view,&area);
    return true;
}
