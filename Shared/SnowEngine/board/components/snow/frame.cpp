
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#ifdef __XTENSA__
#include "esp_timer.h"
#endif
#include "esp_log.h"
#include "esp_err.h"
#endif
#include "frame.h"
#include "../../main/wide_meta.h"
#include "../../main/namcha_meta.h"
#include "../../main/meili_meta.h"
#include "clock.h"
#ifdef __wasm__
#define memcpy __builtin_memcpy
#define memcmp __builtin_memcmp
#else
#include <string.h>
#endif
namespace snow {
static float limit(float x){return x>=-1 && x<=1 ? x : x>1 ? 1.f : x< -1 ? -1.f : 0.f;}
static float axis(float x,float range){
    constexpr float dead=.0061f; // sin(0.35 degrees)
    return limit((x>dead ? x-dead : x< -dead ? x+dead : 0.f)/(range-dead));
}
void Motion::reset(){ *this=Motion{}; }
View Motion::update(Sample s,float dt){
    const float a2=s.ax*s.ax+s.ay*s.ay+s.az*s.az;
    const float g2=s.gx*s.gx+s.gy*s.gy+s.gz*s.gz;
    if(!(dt>0 && dt<=.05f && a2<100 && g2<16000000)){
        if(!ready()) reset();
        return view;
    }
    if(!ready()){
        if(g2>9 || a2<.92f || a2>1.08f || s.ay<.90f){reset(); return view;}
        sum.ax+=s.ax; sum.ay+=s.ay; sum.az+=s.az;
        sum.gx+=s.gx; sum.gy+=s.gy; sum.gz+=s.gz;
        if(++n==100){
            base={sum.ax/n,sum.ay/n,sum.az/n,sum.gx/n,sum.gy/n,sum.gz/n};
            float length=__builtin_sqrtf(base.ax*base.ax+base.ay*base.ay+base.az*base.az);
            base.ax/=length; base.ay/=length; base.az/=length;
            u=base.ax; v=base.ay; w=base.az;
        }
        return view;
    }
    // Predict the up vector in display coordinates with -omega cross up.
    const float rad=dt*.01745329252f;
    const float x=(s.gx-base.gx)*rad,y=(s.gy-base.gy)*rad,z=(s.gz-base.gz)*rad;
    float a=u+z*v-y*w, b=v+x*w-z*u, c=w+y*u-x*v;
    // Complementary correction. Ignore large translational accelerations.
    float k=a2>.85f && a2<1.15f ? dt/(.38f+dt) : 0;
    a+=k*(s.ax-a); b+=k*(s.ay-b); c+=k*(s.az-c);
    float norm=__builtin_sqrtf(a*a+b*b+c*c);
    if(norm>.01f){u=a/norm;v=b/norm;w=c/norm;}
    k=dt/(.031f+dt);
    view.x+=k*(axis(u-base.ax,.309017f)-view.x);
    view.y+=k*(axis(w-base.az,.241922f)-view.y);
    return view;
}

// Packed channels leave five guard bits between each channel. This lets the
// renderer sum subpixel weights in a single 32-bit register without cross-talk.
constexpr unsigned ChannelMask=0x07e0f81fu, Unit=0x00200801u;
static inline unsigned wide(Pixel a){return (a|(unsigned(a)<<16))&ChannelMask;}
static inline Pixel narrow(unsigned sum,int shift){
    unsigned c=((sum+(Unit<<(shift-1)))>>shift)&ChannelMask;
    return Pixel(c|(c>>16));
}
static inline Pixel blend(Pixel a,Pixel b,unsigned t){
    return narrow(wide(a)*(32-t)+wide(b)*t,5);
}
// Precomputed photos. The ESP32 only crossfades palettes and translates sprites.
// Only the common projection constants are compiled. Plate data is on TF.
#include "../../main/close_meta.h"
constexpr unsigned InkCount=closeSwatches;
constexpr int PlateWidth=560,Pad=40,Planes=37;
#include "sprites.inc"
#include "well.inc"
#include "direct.inc"
static_assert(sizeof(directData)==3*23*4096);
static const unsigned char* summitCover=nullptr;
static const unsigned char* valleyClouds=nullptr;
static constexpr unsigned fogHeight=78;
static_assert(namcha_clouds+2*PlateWidth*fogHeight<=namchaSize);
// The four cameras share projection geometry, the glass and the worker buffers.
// No card data is read by either DMA producer.
static bool distant=false;
static const Pixel *sceneKeys=nullptr,*sceneDaily=nullptr;
static const unsigned *hazeIndex=midCloudIndex,*mistIndex=nearCloudIndex;
static const unsigned char *skyShade=nullptr;
static unsigned swatches=InkCount;
static constexpr int wideSwatches=8192;
constexpr int MidPad=66,NearPad=96,MidSide=612,NearSide=672;
#ifdef ESP_PLATFORM
// Pre-expand each 16-bit swatch once per light change rather than twice per
// output pixel. This uses 16 KiB extra internal memory.
struct Expanded {
    unsigned value;
    void operator=(Pixel p){value=wide(p);}
    operator Pixel()const{return Pixel(value|(value>>16));}
};
static Expanded color[wideSwatches+namchaLampPairs];
#else
static Pixel color[wideSwatches+namchaLampPairs];
#endif
static Pixel skyLight[320];
static unsigned starCoverage=0;
static int rounding(float v){return int(v+(v<0?-.5f:.5f));}

template<typename T, unsigned N> static const T* cacheImage(const T (&src)[N]){
#ifdef ESP_PLATFORM
    void* a=heap_caps_malloc(sizeof(src),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(a){memcpy(a,src,sizeof(src));return static_cast<const T*>(a);}
#endif
    return src;
}
static const Pixel *indices,*haze,*mist,*wallInk,*edgePixels;
static Pixel *backdrop,*ceiling,*floorInk;
// A Namcha-only companion to the common frame. Reuse exact rounded RGB565
// values across poses. No coordinate, gradient or light key is quantized.
struct LitWindow {
    static constexpr int first=49,last=430,top=48,rows=192;
    Pixel side[128*Height], air[(last-first+1)*rows], key[160];
    unsigned dim;
    bool ready;
    static int at(int x,int y){return (x-first)*rows+y-top;}
};
static LitWindow* lit=nullptr;
static unsigned *corner;
// Analytic subpixel coverage for the 27px-radius inner four corners.
// The upper byte is the amount of wall, the low byte its normal.
static unsigned short curveMask[27][27];
static unsigned char rimHeight[Width];
static unsigned short rimOffset[Width];
static_assert(Width*86<=65535);
static Pixel wallHaze;
static Pixel *lightFrames;
static unsigned railDim(Pixel ambient){
    int g=(ambient>>5)&63;
    return g<30 ? (30-g)*2/3 : 0;
}
static const unsigned char* skyMap;
static unsigned cloudInk[64];
static const unsigned* guides;

// Prepare left- and right-neighbour index pairs once, in PSRAM. A single
// sequential 32-bit load then supplies both taps. A missing or transparent
// neighbour repeats the visible texel rather than sampling another layer.
constexpr unsigned nearTexels=closeTexels;
constexpr unsigned stripBytes=Planes*PlateWidth*sizeof(unsigned);
static_assert(close_ink>=close_strips+stripBytes);
static_assert(close_keys>=close_ink+nearTexels*sizeof(Pixel));
static_assert(close_daily>=close_keys+51*InkCount*sizeof(Pixel));
static_assert(closeSize==close_daily+sizeof(daily));
constexpr unsigned maxTexels=nearTexels>namchaTexels?nearTexels:namchaTexels;
static_assert(meiliTexels<=maxTexels && meiliSwatches<=wideSwatches);
static_assert(meili_coverage>=meili_strips+stripBytes);
static_assert(meili_ink>=meili_coverage+Planes*PlateWidth);
static_assert(meili_keys>=meili_ink+meiliTexels*sizeof(Pixel));
static_assert(meili_daily>=meili_keys+51*meiliSwatches*sizeof(Pixel));
static_assert(meiliSize==meili_daily+sizeof(daily));
static_assert(namchaTexels<=maxTexels && namchaSwatches<=wideSwatches);
static_assert(namcha_coverage>=namcha_strips+stripBytes);
static_assert(namcha_ink>=namcha_coverage+Planes*PlateWidth);
static_assert(namcha_keys>=namcha_ink+namchaTexels*sizeof(Pixel));
static_assert(namcha_daily>=namcha_keys+51*namchaSwatches*sizeof(Pixel));
static_assert(namcha_clouds==namcha_daily+sizeof(daily));
static unsigned Texels=nearTexels;
static_assert(maxTexels>=189465 && Planes==37 && PlateWidth==560);
static unsigned *paired;
// Each adjacent pair of columns shares the same left-to-right tap list.
// The two boundary lists on each plate replicate the outermost visible texel.
static constexpr unsigned pairCapacity=240000, pairCols=Planes*PlateWidth;
// Use the same column format as the source: top in 10 low bits, address
// in the rest. Each horizontal pass can then stream a single guide table.
// Keep a decoded accessor for the offline pair oracle.
struct PairGuide {
    const unsigned* rows;
    unsigned operator[](unsigned i)const{return rows[i]>>10;}
};
static PairGuide pairStart;
static unsigned pairCount;
static void preparePairs(){
    constexpr unsigned words=pairCapacity+2*pairCols;
#ifdef ESP_PLATFORM
    if(!paired)paired=static_cast<unsigned*>(heap_caps_malloc(words*sizeof(unsigned),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    ESP_ERROR_CHECK(paired?ESP_OK:ESP_ERR_NO_MEM);
#else
    static unsigned pool[words];
    paired=pool;
#endif
    unsigned* runs=paired+pairCapacity;
    pairStart.rows=runs;
    unsigned used=0;
    struct Span { unsigned top,end,offset; };
    for(unsigned b=0;b<Planes;b++){
        Span left{};
        for(unsigned x=0;x<=PlateWidth;x++){
            const unsigned j=b*PlateWidth+x;
            Span right{};
            if(x<PlateWidth){
                const unsigned a=guides[j]>>10,z=j+1<pairCols?guides[j+1]>>10:Texels;
                if(z<a||z>Texels)__builtin_trap();
                const unsigned top=guides[j]&1023;
                right={top,top+z-a,a};
            }
            const bool l=left.end>left.top,r=right.end>right.top;
            const unsigned top=!r||(l&&left.top<right.top)?left.top:right.top;
            const unsigned end=!l||(r&&left.end<right.end)?right.end:left.end;
            const unsigned n=l||r?end-top:0;
            if(n>pairCapacity-used)__builtin_trap();
            // The same row may have a different start in each column.
            if(x)runs[pairCols+j-1]=((l?used+left.top-top:0)<<10)|left.top;
            if(x<PlateWidth)runs[j]=((r?used+right.top-top:0)<<10)|right.top;
            for(unsigned y=top;y<top+n;++y){
                const bool hasL=y>=left.top&&y<left.end,hasR=y>=right.top&&y<right.end;
                const unsigned a=hasL?indices[left.offset+y-left.top]:0;
                const unsigned z=hasR?indices[right.offset+y-right.top]:a;
                paired[used++]=(hasL?a:z)|(z<<16);
            }
            left=right;
        }
    }
    pairCount=used;
}
static int date=-1,stamp=-1;
#ifndef SNOWFRAME_REFERENCE_STARS
#include "stars.inc"
#endif
// The rear window is inset by 52 px. Its texels still address the same
// padded southwest sky used by the close-up, with a shadow only at the join.
static inline Pixel skyIndex(int i){
    if(distant){
        unsigned id=skyMap[i];
#ifndef SNOWFRAME_REFERENCE_STARS
        // Legacy wide stars use codes 249..255. The following gradient
        // sample is their original background. Keep skyShade independent.
        return Pixel(id<249?id:skyMap[i+1]);
#else
        // Re-read the fixed far-view shadow only for its nonzero samples.
        return Pixel((id<249?id:skyMap[i+1]) | (id>=249?((id-248)<<13):0));
#endif
    }
    int x=i/Height,y=i%Height;
    const auto* at=skyMap+((x+44)*568+y+44);
    const unsigned id=*at;
    int base=id;
    if(id>=160){
        base=at[2]<160?at[2]:at[-2]<160?at[-2]:at[4*568];
        if(base>=160)base=at[-4*568];
        if(base>=160)base=at[7]<160?at[7]:159;
    }
    if(isNamcha||isMeili){
        // This spatial index only changes when the model changes.
        // Keep a subtle stable ordered dither locked to the rear window.
        unsigned hash=unsigned(i)*2654435761u;
        hash^=hash>>13;
        int d=int((hash^(hash>>7))&3)-int((hash>>19)&3);
        base+=d;
#ifdef SNOWFRAME_REFERENCE_STARS
        return Pixel((base<0?0:base>159?159:base) | (id>=160?8192:0));
#else
        return Pixel(base<0?0:base>159?159:base);
#endif
    }
#ifndef SNOWFRAME_REFERENCE_STARS
    if(id>=160)return Pixel(base|nightSky::closeDay);
#endif
    return id;
}
static inline Pixel skySample(unsigned entry,int i){
#ifndef SNOWFRAME_REFERENCE_STARS
    if(entry&0x8000)return nightSky::result[entry&0x7fff];
    if(!distant&&(entry&nightSky::closeDay)&&nightSky::daylight)
        entry=(entry&~255u)|skyMap[(i/Height+44)*568+i%Height+44];
#endif
    Pixel p=skyLight[entry&255];
    if(distant){
#ifdef SNOWFRAME_REFERENCE_STARS
        if((entry>>13)&&skyLight[249])p=blend(p,skyLight[248+(entry>>13)],26);
#endif
        if(skyShade[i])p=blend(p,0,skyShade[i]);
#ifdef SNOWFRAME_REFERENCE_STARS
    }else if((isNamcha||isMeili)&&(entry>>13)&&starCoverage){
        p=blend(p,skyLight[skyMap[(i/Height+44)*568+i%Height+44]],starCoverage);
#endif
    }
#ifndef SNOWFRAME_REFERENCE_STARS
    const unsigned dim=nightSky::shadow(entry);
#else
    const unsigned dim=(entry>>8)&31;
#endif
    return dim?blend(p,0,dim):p;
}
static inline Pixel skyAt(int i){return skySample(skyIndex(i),i);}
static void updateSky();
struct CloseCache {
    const Pixel *middle,*front;
    const unsigned char *sky;
};
static CloseCache closeCache{};
#if defined(__XTENSA__) && defined(ESP_PLATFORM)
static bool fastXY=false;
static bool verifyXY() __attribute__((noinline));
#endif
static void startImages(){
#if defined(__XTENSA__) && defined(ESP_PLATFORM)
    fastXY=verifyXY();
    ESP_LOGI("gongga","renderer XY self-test=%d",fastXY);
#endif
    haze=cacheImage(midCloud);
    mist=cacheImage(nearCloud);
    skyMap=sky;
    closeCache={haze,mist,skyMap};
    wallInk=cacheImage(rails);
    // Retain only the visible top and bottom samples from each column.
    // A screen-wide repaint now walks one contiguous 13 KiB sequence.
    unsigned pixels=0;
    for(int x=0;x<Width;++x){
        int depth=0;
        while(depth<43 && rim[x*86+depth])++depth;
        rimHeight[x]=depth;
        rimOffset[x]=pixels;
        pixels+=2*depth;
    }
#ifdef ESP_PLATFORM
    Pixel* packed=static_cast<Pixel*>(heap_caps_malloc(pixels*sizeof(Pixel),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
#else
    static Pixel local[86*Width];
    Pixel* packed=local;
#endif
    if(packed){
        for(int x=0;x<Width;x++){
            const int n=rimHeight[x];
            memcpy(packed+rimOffset[x],rim+x*86,n*sizeof(Pixel));
            memcpy(packed+rimOffset[x]+n,rim+x*86+86-n,n*sizeof(Pixel));
        }
    }
    edgePixels=packed?packed:rim;
#ifdef ESP_PLATFORM
    backdrop=static_cast<Pixel*>(heap_caps_malloc(Width*Height*2,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    ESP_LOGI("gongga","Shared cache: sky=%d fog=%d walls=%d freePSRAM=%u KiB",
        backdrop!=nullptr,haze!=midCloud&&mist!=nearCloud,wallInk!=rails,
        unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)/1024));
#else
    static Pixel data[Width*Height];
    backdrop=data;
#endif
#ifdef ESP_PLATFORM
    ceiling=static_cast<Pixel*>(heap_caps_malloc(2*64*Width*sizeof(Pixel),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    corner=static_cast<unsigned*>(heap_caps_malloc(123*123*sizeof(unsigned),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    lightFrames=static_cast<Pixel*>(heap_caps_malloc(2*wideSwatches*sizeof(Pixel),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    ESP_ERROR_CHECK(ceiling&&corner&&lightFrames?ESP_OK:ESP_ERR_NO_MEM);
#else
    static Pixel roof[2*64*Width],shaded[2*wideSwatches];
    lightFrames=shaded;
    static unsigned curve[123*123];
    corner=curve;
    ceiling=roof;
#endif
    // Inner loops run along y. Store the curve normal and radius together
    // in the same order, instead of taking two widely spaced flash reads.
    for(int i=0;i<123;i++)for(int j=0;j<123;j++){
        int t=j*123+i;
        corner[123*i+j]=(unsigned(radiusCut[t])<<8)|normalX[t];
    }
    for(int x=0;x<27;x++)for(int y=0;y<27;y++){
        int mask=0;
        for(int ax=1;ax<16;ax+=2)for(int ay=1;ay<16;ay+=2){
            int a=(27-x)*16-ax,b=(27-y)*16-ay;
            mask+=a*a+b*b>=432*432;
        }
        unsigned normal=(32*(53-2*x)+(53-x-y))/(106-2*x-2*y);
        curveMask[x][y]=((mask+1)/2<<8)|normal;
    }
    floorInk=ceiling+64*Width;
    for(int x=0;x<Width;x++){
        for(int k=0;k<64;k++){
            ceiling[64*x+k]=wallInk[(128+k)*Width+x];
            floorInk[64*x+k]=wallInk[(192+k)*Width+x];
        }
    }
}

static void updateSky(){
#ifndef SNOWFRAME_REFERENCE_STARS
    nightSky::used=0;
#endif
    // Only this padded window can reach the inner opening.
    for(int x=49;x<=430;x++)
        for(int y=42;y<=437;y++){
            int i=x*Height+y;
            int dx=(x<240?x:479-x)-52,dy=(y<240?y:479-y)-52;
            int gap=dx<dy?dx:dy;
            const unsigned dim=gap>=0&&gap<12?(12-gap)*3/2:0;
#ifndef SNOWFRAME_REFERENCE_STARS
            if(distant){
                // A wide texel can have two successive integer shadows.
                // Only table the first one. A tagged double shadow still
                // executes both original rounds in skySample.
                unsigned shade=skyShade[i];
                unsigned tag=(dim||shade>=15)?(0x2000u|(dim<<8)):(shade<<8);
                backdrop[i]=Pixel(skyIndex(i)|tag);
                continue;
            }
#endif
            backdrop[i]=Pixel(skyIndex(i)|(dim<<8));
        }
}
namespace roofAA { static void relight(unsigned); }
static void lightSides(unsigned dim){
    if(!lit || !dim || lit->dim==dim)return;
    for(int i=0;i<128*Height;i++)lit->side[i]=blend(wallInk[i],0,dim);
    lit->dim=dim;
}
namespace palette {
#include "lighting.inc"
}
void prepareLight(int day,int second){
    if(!indices)return;
    day=lightDay(day);
    if(date==day&&stamp==second)return;
    palette::prepareLight(day,second);
    if(isNamcha){
        const unsigned dim=railDim(wallHaze);
        roofAA::relight(dim);
        if(!animateSun)lightSides(dim);
    }
#ifndef SNOWFRAME_REFERENCE_STARS
    // The first 49 columns are outside the padded window. Reuse up to
    // eleven as an exact RGB565 table, rebuilt only on a light change.
    static_assert(19*256<=49*Height);
    if((distant||isNamcha)&&backdrop){
        for(unsigned a=0;a<(distant?15:19);a++)
            for(int id=0;id<256;id++)
                backdrop[(a<<8)|id]=a?blend(skyLight[id],0,a):skyLight[id];
    }
    nightSky::rotate(second);
#endif

    for(int i=0;i<(distant?64:16);++i)cloudInk[i]=wide(skyLight[256+i]);
}
static int origin(int pad,float x,float y){
    return (pad+rounding(x))*(Width+2*pad)+pad+rounding(y);
}
// The frame scheduler and the renderer must agree on exactly when a cloud
// crosses a pixel. Apply the same end-of-travel correction to both paths.
static inline View projectionPose(View v){
    float x=limit(v.x),y=limit(v.y);
    if(isNamcha){x*=1-x*x/6;y*=1-y*y/6;}
    return {x,y};
}
static int cloudOrigins(View p,float wind,int& nearby){
    float x=p.x,y=p.y;
    wind=limit(wind);
    nearby=origin(NearPad,-5*x-16*wind,-5*y-4*wind);
    if(distant)return origin(MidPad,-40*x-10*wind,-40*y+2*wind);
    return origin(MidPad,-22*x-12*wind,-22*y+3*wind);
}
#include "cloud_flow.inc"
int cloudShift(View v,float wind,int& nearby){
    if(isNamcha){nearby=0;return int(flow::phase(wind)*8);}
    return cloudOrigins(projectionPose(v),wind,nearby);
}

template<bool full=false>
#ifdef __XTENSA__
__attribute__((section(".iram1.haze"),optimize("O2"),noinline))
#endif
static void cloudRuns(Pixel* dst,int pitch,const Pixel* src,const unsigned* offsets,
                            int col,int shift,int ylo,int yhi,unsigned cover=32){
    if(ylo>=yhi)return;
    const Pixel* p=src+offsets[col];
    const Pixel* end=src+offsets[col+1];
    while(p<end){
        int top=*p++-shift,stop=*p++-shift;
        if(top>=yhi)return;
        int bottom=stop<yhi?stop:yhi;
        for(int y=top<ylo?ylo:top;y<bottom;y++){
            int v=p[y-top];
            auto& pix=dst[y*pitch];
            unsigned bg=wide(pix);
            const unsigned alpha=full?unsigned(v>>6):(((v>>6)*cover+16)>>5);
            pix=narrow((bg<<5)+(cloudInk[v&63]-bg)*alpha,5);
        }
        p+=stop-top;
    }
}

// A corner normal has only 33 possible horizontal weights. Cache four
// small reciprocal tables once per pose instead of dividing every pixel.
// With N<=601088, d<=2912, N*d<2^32 ensures that ceil(2^32/d) gives
// floor(N/d) exactly when keeping the high word of the product.
struct CornerRatios {
    unsigned table[4][33];
    void prepare(int sx,int sy){
        for(int quadrant=0;quadrant<4;quadrant++){
            int width=47+((quadrant&1)?-sx:sx);
            int height=47+((quadrant&2)?-sy:sy);
            for(int nx=0;nx<=32;nx++)
                table[quadrant][nx]=0xffffffffu/unsigned(nx*width+(32-nx)*height)+1;
        }
    }
};
struct Well {
    int sx,sy;
    int slope[4];
    unsigned dim;
    static int nearer(int x){return x<240 ? x : 479-x;}
    Well(int x,int y,Pixel ambient):sx(x),sy(y){
        // The front lip stays still. The farther opening sweeps across it.
        slope[0]=(128<<8)/(47+x);slope[1]=(128<<8)/(47-x);
        slope[2]=(128<<8)/(47+y);slope[3]=(128<<8)/(47-y);
        dim=railDim(ambient);
    }
    Pixel finish(Pixel p) const {return dim?blend(p,0,dim):p;}
    void curve(Pixel*,int,int,int,int,int,const CornerRatios&) const;
    Pixel __attribute__((noinline)) behind(int x,int y) const {
        int a=x-sx,b=y-sy;
        int dx=nearer(a)-52,dy=nearer(b)-52;
        if(dx<27 && dy<27){
            // Model the continuously curved corner inside the lip.
            unsigned entry=corner[(dx+96)*123+(dy+96)];
            int radius=entry>>8;
            if(radius){
                int lr=x<240?0:1,tb=y<240?2:3;
                int nx=entry&255,ny=32-nx;
                int span=nx*(47+(lr==0?sx:-sx))+ny*(47+(tb==2?sy:-sy));
                int k=127-((radius+4)*512/span);
                k=k<0?0:k>127?127:k;
                return finish(blend(wallInk[(lr*64+(k>>1))*Width+y],(tb==2?ceiling:floorInk)[x*64+(k>>1)],ny));
            }
        }else if(dx<0 || dy<0){
            int lr=x<240?0:1,tb=y<240?2:3;
            int p=(nearer(x)-5)*slope[lr];
            int q=(nearer(y)-5)*slope[tb];
            int k=(p<q?p:q)>>9;
            k=k<0?0:k>63?63:k;
            return finish(p<q?wallInk[(lr*64+k)*Width+y]:(tb==2?ceiling:floorInk)[x*64+k]);
        }
        Pixel col=skyAt(a*Height+b);
        // Ambient occlusion in the recess and a small falloff at the join.
        int gap=dx<dy?dx:dy;
        if(gap<12)col=blend(col,0,(12-gap)*3/2);
        return col;
    }
};

#ifdef __XTENSA__
    __attribute__((section(".iram1.curve"),optimize("O2")))
#endif
    void __attribute__((noinline)) Well::curve(Pixel* dst,int pitch,int x,int dx,int first,
                                           int stop,const CornerRatios& ratios)const{
        const int right=x>=240,bottom=first>=240;
        const unsigned* scale=ratios.table[2*bottom+right];
        const unsigned* arc=corner+(dx+96)*123+96+nearer(first-sy)-52;
        const Pixel* vertical=wallInk+right*64*Width+first;
        const Pixel* horizontal=(bottom?floorInk:ceiling)+x*64;
        const int step=bottom?-1:1;
        const bool analytic=isNamcha&&unsigned(dx)<27;
        dst+=first*pitch;
        for(int y=first;y<stop;y++,vertical++,dst+=pitch){
            unsigned entry=*arc;
            arc+=step;
            unsigned radius=entry>>8;
            if(analytic&&radius<7){
                int dy=nearer(y-sy)-52;
                if(dy>=0&&dy<27){
                    unsigned v=curveMask[dx][dy];
                    unsigned m=v>>8;
                    if(m<32){
                        int cell=(x-sx)*Height+y-sy;
                        Pixel sky=backdrop?skySample(backdrop[cell],cell):skyAt(cell);
                        Pixel wall=finish(blend(vertical[63*Width],horizontal[63],32-(v&255)));
                        *dst=blend(sky,wall,m);
                        continue;
                    }
                }
            }
            if(!radius){
                int cell=(x-sx)*Height+y-sy;
                *dst=backdrop?skySample(backdrop[cell],cell):behind(x,y);
                continue;
            }
            unsigned nx=entry&255;
            // (127-floor(2*d))>>1 = 63-floor(d), including the clamp.
            unsigned dist=unsigned((static_cast<unsigned long long>((radius+4)<<8)*scale[nx])>>32);
            int k=dist>=63?0:63-dist;
            unsigned a=wide(horizontal[k]),b=wide(vertical[k*Width]);
            *dst=finish(narrow((a<<5)+(b-a)*nx,5));
        }
    }

static inline Pixel roofAir(int pos){
    const unsigned v=backdrop[pos];
#ifndef SNOWFRAME_REFERENCE_STARS
    // This camera only uses dimmed sky codes and dynamic star taps.
    return v<19*256?backdrop[v]:nightSky::result[v&0x7fff];
#else
    return skySample(v,pos);
#endif
}
#include "roof.inc"

// Cache the projection, never the image. All strips of a frame share
// exactly the same subpixel offsets and clipping limits.
// Keep the close-up scale. Leave 60 px of sky over the neutral summit
// inside the 52 px recess. Translate terrain and clouds, never the well.
constexpr int sceneDrop=45;
constexpr int veilTop=72+sceneDrop;
struct Plane {
    const unsigned *band,*runs;
    PairGuide pairs;
    int lo,hi,dy,fy;
    unsigned wx;
    void project(int b,float cx,float cy,int sx){
        const int dx=rounding(cx*b);
        dy=rounding(cy*b);
        const int fx=dx*8-rounding(cx*(8*b));
        fy=dy*8-rounding(cy*(8*b));
        if(!distant&&!isNamcha&&!isMeili)dy+=sceneDrop;
        pairs.rows=pairStart.rows+(fx>0?pairCols:0);
        wx=fx<0?8+fx:fx;
        const int j=b*PlateWidth+Pad-dx;
        band=guides+j;
        runs=wx?pairs.rows+j:band;
        lo=5+(b*(47+sx)+22)/44;
        hi=475-(b*(47-sx)+22)/44;
    }
};
struct Projection {
    View v{};
    float wind=0;
    int sx=0,sy=0,mx=0,my=0,nx=0,ny=0,front=310;
    Plane planes[Planes];
    CornerRatios ratios;
    flow::Weather weather;
    roofAA::Map roof;
    bool valid=false;
    bool current(View pose,float breeze)const{
        return valid&&v.x==pose.x&&v.y==pose.y&&wind==breeze;
    }
    void project(View pose,float breeze){
        v=pose;wind=breeze;
        const View p=projectionPose(pose);
        const float cx=p.x,cy=p.y;
        int rx=rounding(cx*44),ry=rounding(cy*44);
        if(!valid||sx!=rx||sy!=ry)ratios.prepare(rx,ry);
        sx=rx;sy=ry;
        if(isNamcha){weather.set(wind,p);roof.set(cy*44,sy);front=310+rounding(cy*11);}
        int nearIndex,midIndex=cloudOrigins(p,wind,nearIndex);
        const int drop=distant?0:sceneDrop;
        mx=midIndex/MidSide;my=midIndex%MidSide-drop;
        nx=nearIndex/NearSide;ny=nearIndex%NearSide-drop;
        for(int b=0;b<Planes;b++)planes[b].project(b,cx,cy,sx);
        valid=true;
    }
};
static Projection currentView;
static bool selectScene(bool far,bool east,const unsigned char* payload,bool meili=false){
    if(!payload || (reinterpret_cast<__UINTPTR_TYPE__>(payload)&3))return false;
    if(!far && !east && !meili && (payload[0]!='G'||payload[1]!='G'||payload[2]!='C'||
       payload[3]!='L'||payload[4]!='O'||payload[5]!='S'||payload[6]!='E'||payload[7]))return false;
    if(far && (payload[0]!='G'||payload[1]!='G'||payload[2]!='W'||payload[3]!='I'||
       payload[4]!='D'||payload[5]!='E'||payload[6]!='0'||payload[7]!='1'))return false;
    if(east && (payload[0]!='N'||payload[1]!='A'||payload[2]!='M'||
       payload[3]!='C'||payload[4]!='H'||payload[5]!='A'||payload[6]!='1'||payload[7]))return false;
    if(meili && (payload[0]!='M'||payload[1]!='E'||payload[2]!='I'||
       payload[3]!='L'||payload[4]!='I'||payload[5]!='3'||payload[6]!='0'||payload[7]))return false;
    if(indices&&far==distant&&east==isNamcha&&meili==isMeili)return true;
    if(!indices)startImages();
    if(isNamcha&&!east){
        // Both workers have completed their last strip. Release auxiliary
        // data tied to Suosong before a different TF pack can be allocated.
        roofAA::release();
#ifdef ESP_PLATFORM
        if(lit)heap_caps_free(lit);
#endif
        lit=nullptr;
#ifdef ESP_PLATFORM
        if(flow::cache)heap_caps_free(flow::cache);
        flow::cache=nullptr;
#endif
    }
    if(far){
        indices=reinterpret_cast<const Pixel*>(payload+wide_ink);
        guides=reinterpret_cast<const unsigned*>(payload+wide_strips);
        haze=reinterpret_cast<const Pixel*>(payload+wide_midCloud);
        mist=reinterpret_cast<const Pixel*>(payload+wide_nearCloud);
        hazeIndex=reinterpret_cast<const unsigned*>(payload+wide_midCloudIndex);
        mistIndex=reinterpret_cast<const unsigned*>(payload+wide_nearCloudIndex);
        sceneKeys=reinterpret_cast<const Pixel*>(payload+wide_keys);
        sceneDaily=reinterpret_cast<const Pixel*>(payload+wide_daily);
        swatches=wideSwatches;
        Texels=189465;
        summitCover=valleyClouds=nullptr;
        skyMap=payload+wide_sky;
        skyShade=payload+wide_skyDim;
    }else if(meili){
        valleyClouds=nullptr;
        indices=reinterpret_cast<const Pixel*>(payload+meili_ink);
        guides=reinterpret_cast<const unsigned*>(payload+meili_strips);
        Texels=meiliTexels;
        summitCover=payload+meili_coverage;
        haze=closeCache.middle;mist=closeCache.front;
        hazeIndex=midCloudIndex;mistIndex=nearCloudIndex;
        sceneKeys=reinterpret_cast<const Pixel*>(payload+meili_keys);
        sceneDaily=reinterpret_cast<const Pixel*>(payload+meili_daily);
        swatches=meiliSwatches;
        skyMap=closeCache.sky;skyShade=nullptr;
    }else{
        indices=east?reinterpret_cast<const Pixel*>(payload+namcha_ink):reinterpret_cast<const Pixel*>(payload+close_ink);
        guides=east?reinterpret_cast<const unsigned*>(payload+namcha_strips):reinterpret_cast<const unsigned*>(payload+close_strips);
        Texels=east?namchaTexels:nearTexels;
        summitCover=east?payload+namcha_coverage:nullptr;
        valleyClouds=east?payload+namcha_clouds:nullptr;
        haze=closeCache.middle;mist=closeCache.front;
        hazeIndex=midCloudIndex;mistIndex=nearCloudIndex;
        sceneKeys=east?reinterpret_cast<const Pixel*>(payload+namcha_keys):reinterpret_cast<const Pixel*>(payload+close_keys);
        sceneDaily=east?reinterpret_cast<const Pixel*>(payload+namcha_daily):reinterpret_cast<const Pixel*>(payload+close_daily);
        swatches=east?namchaSwatches:InkCount;
        skyMap=closeCache.sky;skyShade=nullptr;
    }
    distant=far;
    setSite(east,meili);
    if(east){
        flow::index(valleyClouds);roofAA::prepare();
#ifdef ESP_PLATFORM
        lit=static_cast<LitWindow*>(heap_caps_malloc(sizeof(LitWindow),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
#else
        static LitWindow hostWindow;
        lit=&hostWindow;
#endif
        if(lit){lit->dim=~0u;lit->ready=false;}
    }
    if(backdrop)updateSky();
    preparePairs();
    currentView.valid=false;
    date=stamp=-1;
    return true;
}
bool selectClose(const unsigned char* payload){return selectScene(false,false,payload);}
bool selectWide(bool far,const unsigned char* payload){return selectScene(far,false,payload);}
bool selectMeili(const unsigned char* payload){return selectScene(false,false,payload,true);}
bool selectNamcha(const unsigned char* payload){return selectScene(false,true,payload);}
void prepareView(View v,float wind){
    if(!indices)return;
    if(!currentView.current(v,wind))currentView.project(v,wind);
}

// Adjacent rows reuse the previous horizontally filtered pair. Traverse
// memory forwards even when the contributing vertical tap is below the
// current pixel. Only the nearest row is used at an occlusion boundary.
static inline unsigned tap(unsigned i){
#ifdef ESP_PLATFORM
    return color[i].value;
#else
    return wide(color[i]);
#endif
}
static inline unsigned horizontal(unsigned pair,unsigned wx){
    const unsigned a=tap(pair&65535),b=tap(pair>>16);
    const unsigned h=(a<<3)+(b-a)*wx;
    // Bias each horizontal result by two units per channel. It cancels in
    // prev-c and contributes the vertical rounding term once, even on the
    // single-sample boundary. 31*8+5 and 63*8+5 fit their guard bits.
    return ((h+5*Unit)>>1)&0x1fe3f87fu;
}
static inline Pixel packXY(unsigned sum,int shift){
    const unsigned c=(sum>>shift)&ChannelMask;
    return Pixel(c|(c>>16));
}
#if defined(__XTENSA__) && defined(ESP_PLATFORM)
// Keep both masks and the (biased) roundoff in registers across the
// three dependent reads. Only the two-core, 20-column RGB565 path uses it.
static inline __attribute__((always_inline)) void xyRows(Pixel*& dst,const unsigned* src,
        unsigned n,unsigned wx,unsigned wy,unsigned& prev){
    static_assert(sizeof(Expanded)==4 && sizeof(Pixel)==2);
    unsigned a,b,c;
    asm volatile(
        "loopnez %[n],1f\n"
        "l32i.n %[b],%[src],0\n"
        "addi.n %[src],%[src],4\n"
        "extui %[a],%[b],0,16\n"
        "extui %[b],%[b],16,16\n"
        "addx4 %[a],%[a],%[colors]\n"
        "addx4 %[b],%[b],%[colors]\n"
        "l32i.n %[a],%[a],0\n"
        "l32i.n %[b],%[b],0\n"
        "addx8 %[c],%[a],%[bias]\n"
        "sub %[b],%[b],%[a]\n"
        "mull %[b],%[b],%[wx]\n"
        "add.n %[c],%[c],%[b]\n"
        "srli %[c],%[c],1\n"
        "and %[c],%[c],%[hm]\n"
        "sub %[a],%[old],%[c]\n"
        "mull %[a],%[a],%[wy]\n"
        "mov.n %[old],%[c]\n"
        "addx8 %[b],%[c],%[a]\n"
        "srli %[b],%[b],5\n"
        "and %[b],%[b],%[mask]\n"
        "extui %[a],%[b],16,16\n"
        "or %[a],%[a],%[b]\n"
        "s16i %[a],%[out],0\n"
        "addi %[out],%[out],40\n"
        "1:\n"
        : [out] "+&a"(dst),[src] "+&a"(src),[old] "+&a"(prev),
          [a] "=&a"(a),[b] "=&a"(b),[c] "=&a"(c)
        : [n] "a"(n),[colors] "a"(color),[wx] "a"(wx),[wy] "a"(wy),
          [bias] "a"(5u*Unit),[hm] "a"(0x1fe3f87fu),[mask] "a"(ChannelMask)
        : "memory");
}

static bool verifyXY(){
    unsigned src[16];
    for(unsigned i=0;i<16;i++){
        src[i]=(i<<16)|((i*7+5)%16);
        color[i]=Pixel((i*0x27d4eb2du)>>16);
    }
    for(unsigned wx=1;wx<8;wx++)for(unsigned wy=1;wy<8;wy++){
        Pixel out[20*15+1]{};
        Pixel* p=out;
        unsigned prev=horizontal(src[0],wx),expected=prev;
        xyRows(p,src+1,0,wx,wy,prev);
        if(p!=out||prev!=expected)return false;
        xyRows(p,src+1,15,wx,wy,prev);
        for(int i=1;i<16;i++){
            unsigned v=horizontal(src[i],wx);
            if(out[20*(i-1)]!=packXY((v<<3)+(expected-v)*wy,5))return false;
            expected=v;
        }
        if(p!=out+300||prev!=expected||out[300])return false;
    }
    return true;
}
#endif
// All columns of a given plate share both weights. Dispatch the expensive
// XY case just once per strip and plate, never once per 5-15 pixel run.
template<bool fixed,int sign=0>
static inline __attribute__((always_inline)) void filterXY(Pixel* __restrict__ dst,int pitch,
         const unsigned* src,int n,unsigned wx,int fy){
    if constexpr(fixed)pitch=20;
    const bool below=sign>0||(sign==0&&fy>0);
    const unsigned wy=below?8-fy:-fy;
    unsigned prev=horizontal(src[0],wx);
    if(!below){dst[0]=packXY(prev,2);dst+=pitch;}
#if defined(__XTENSA__) && defined(ESP_PLATFORM)
    if(fixed && fastXY){
        Pixel* out=dst;
        xyRows(out,src+1,n-1,wx,wy,prev);
        dst=out;
    }else
#endif
    for(int i=1;i<n;i++,dst+=pitch){
        unsigned c=horizontal(src[i],wx);
        *dst=packXY((c<<3)+(prev-c)*wy,5);
        prev=c;
    }
    if(below)*dst=packXY(prev,2);
}
#ifdef __XTENSA__
__attribute__((section(".iram1"),optimize("O3")))
#endif
static void __attribute__((noinline)) filterSpan(Pixel* dst,int pitch,unsigned offset,int n,const Plane& plane){
    const unsigned wx=plane.wx;
    const int fy=plane.fy;
    const unsigned wy=fy>0?8-fy:-fy;
    if(!wx){
        const Pixel* src=indices+offset;
        if(!fy){
            for(int i=0;i<n;i++)dst[i*pitch]=color[src[i]];
            return;
        }
        unsigned prev=tap(src[0]);
        if(fy<0){dst[0]=color[src[0]];dst+=pitch;}
        for(int i=1;i<n;i++,dst+=pitch){
            unsigned c=tap(src[i]);
            *dst=narrow((c<<3)+(prev-c)*wy,3);
            prev=c;
        }
        if(fy>0)*dst=color[src[n-1]];
        return;
    }
    const unsigned* src=paired+offset;
    if(!fy){
        for(int i=0;i<n;i++){
            const unsigned p=src[i],a=tap(p&65535),b=tap(p>>16);
            dst[i*pitch]=narrow((a<<3)+(b-a)*wx,3);
        }
        return;
    }
    filterXY<false>(dst,pitch,src,n,wx,fy);
}
// The output pitch on both DMA workers is 20. This also covers the
// transposed orientation, for which packing happens after composition.
// All runs share the sign of the vertical tap, including one-pixel spans.
// Resolve it once per plate so the short inner loop can elide both tests.
template<int sign>
#ifdef __XTENSA__
__attribute__((section(".iram1.terrain"),optimize("O2")))
#endif
static void __attribute__((noinline)) drawXY(Pixel* pixels,const Plane& plane,
        int x0,short* edgesY,unsigned short* skyline,int rows){
    constexpr int pitch=20;
    const unsigned* band=plane.runs+x0;
    const int col=int(plane.band-guides)+x0;
    const int lo=plane.lo>x0?plane.lo-x0:0;
    const int hi=plane.hi<x0+pitch?plane.hi-x0:pitch;
    const unsigned wx=plane.wx;
    const int dy=plane.dy,fy=plane.fy;
    for(int i=lo;i<hi;i++){
        unsigned e=band[i];
        const int top=int(e&1023)+dy;
        int end=edgesY[i];
        if(top>=end)continue;
        edgesY[i]=top;
        skyline[i]=static_cast<unsigned short>(col+i);
        if(top>=rows)continue;
        if(end>rows+1)end=rows+1;
#ifndef ESP_PLATFORM
        const unsigned j=col+i;
        const unsigned z=j+1==pairCols?Texels:guides[j+1]>>10;
        if(top<0 || (guides[j]>>10)+end-top>z || (e>>10)+end-top>pairCount)
            __builtin_trap();
#endif
        filterXY<true,sign>(pixels+top*pitch+i,pitch,paired+(e>>10),end-top,wx,fy);
    }
}
template<int rows>
static inline void glassEnds(Pixel* dst,int x,int pitch){
    const int n=rimHeight[x];
    const bool full=edgePixels==rim;
    const auto* lip=edgePixels+(full?x*86:rimOffset[x]);
    const auto* bottom=lip+(full?86:n*2)-1;
    for(int y=0;y<n;++y){
        dst[y*pitch]=lip[y];
        if(479-y<rows)dst[(479-y)*pitch]=bottom[-y];
    }
}
void paintGlass(Pixel* pixels,int first,int width){
    if(!edgePixels||!pixels||first<0||first>=Width||width<1||width>Width-first)return;
    for(int i=0;i<width;i++){
        const int x=first+i;
        Pixel* dst=pixels+i;
        if(x<5 || x>=475){
            const auto* rail=edges+(x<5?x:x-470)*Height;
            for(int y=0;y<Height;y++)dst[y*width]=rail[y];
        }else glassEnds<Height>(dst,x,width);
    }
}

// Fade only the cut against a side of the recessed frame. The first pass
// already resolved the 37 plates. Keep every interior texel and sky pixel.
struct SideCut {
    static constexpr int side=12;
    int edge,stop,dir;
    const short* profile;
    SideCut(const short* h,int outward):edge(*h),stop(*h),dir(outward),profile(h){
        // Reject gently sloping terrain. A vertical step of the cut can
        // extend for hundreds of rows, but only 12 columns blend inwards.
        if(dir)for(int d=1;d<=side;++d){
            int end=h[d*dir]-d;
            if(end>edge+4&&end>stop)stop=end;
        }
    }
    void restore(Pixel* dst,int pitch,const Pixel* rock,int rows)const{
        if(stop<=edge)return;
        // Approximate distance from the cut by walking the y profile
        // outwards. Each step is a run, never a per-pixel neighbour search.
        static constexpr unsigned char coverage[]={0,1,2,4,7,10,14,18,22,25,28,30,31};
        int y=edge;
        for(int d=1;d<=side;d++){
            int end=profile[d*dir]-d;
            if(end<=edge+4)continue;
            if(end>rows)end=rows;
            int alpha=coverage[d];
            for(;y<end;++y){
                Pixel& p=dst[y*pitch];
                p=blend(p,rock[y-edge],alpha);
            }
        }
    }
};
#ifdef ESP_PLATFORM
#ifdef __XTENSA__
static unsigned phaseTime[2][3];
static unsigned at(){return unsigned(esp_timer_get_time());}
void reportCosts(unsigned frames){
    for(auto& t:phaseTime){
        if(frames)ESP_LOGI("gongga","compose parts terrain=%u depth=%u sum=%u",t[0]/frames,t[1]/frames,t[2]/frames);
        for(auto& x:t)x=0;
    }
}
#endif
#endif
// The rear windows store an 8-bit sky index except for the recessed shadow
// and star tags. Wide also applies a separate shadow texture.
#ifdef __XTENSA__
__attribute__((section(".iram1.sky"),optimize("O2")))
#endif
static void __attribute__((noinline)) skyLine(Pixel* dest,int stride,int first,int length){
#ifndef SNOWFRAME_REFERENCE_STARS
    if(isNamcha){
        if(lit && lit->ready && length>0){
            const int x=first/Height, y=first%Height;
            if(y>=LitWindow::top && x>=LitWindow::first && x<=LitWindow::last &&
               y<LitWindow::top+LitWindow::rows){
                int n=LitWindow::top+LitWindow::rows-y;
                if(n>length)n=length;
                const auto* input=lit->air+LitWindow::at(x,y);
                for(int j=0;j<n;j++,dest+=stride)*dest=input[j];
                first+=n;length-=n;
            }
        }
        for(int i=0;i<length;i++,dest+=stride){
            unsigned v=backdrop[first+i];
            *dest=v<256?skyLight[v]:v<19*256?backdrop[v]:nightSky::result[v&0x7fff];
        }
        return;
    }
    if(distant){
        const Pixel* const table=backdrop;
        for(int i=0;i<length;i++,dest+=stride){
            unsigned v=table[first+i];
            *dest=v<15*256?table[v]:skySample(v,first+i);
        }
        return;
    }
#endif
    for(int i=0;i<length;i++,dest+=stride){
        unsigned v=backdrop[first+i];
        if(v<256) *dest=skyLight[v];
        else *dest=skySample(v,first+i);
    }
}
template<int rows>
static bool drawColumns(Pixel *pixels,int firstX,int count,const Projection& state,bool fog,bool moving=false){
#ifdef __XTENSA__
    auto& clocks=phaseTime[(firstX/20)&1];
    unsigned t0=moving?at():0,t1=t0;
#endif
    const Well well(state.sx,state.sy,wallHaze);
    const int mx=state.mx,my=state.my,nx=state.nx,ny=state.ny;
    // Each plate stores the visible samples of the offline terrain. Adjacent
    // plates differ by at most one pixel of travel on either axis. Clip
    // against the closest opaque silhouette, including its newly exposed edge.
    static_assert(rows==Height || rows<=460, "lower rail visible below this cutoff");
    constexpr int batch=20;
    moving=moving&&isNamcha&&count==batch&&firstX%batch==0;
    short profile[batch+2*SideCut::side],cuts[4][batch];
    short* edgesY=profile+SideCut::side;
    unsigned short skyline[batch]={};
    Pixel overlap[Height];
    // The Suosong Lights plates use the original 16/20/23/26 fog cuts.
    static constexpr unsigned char cutPlanes[]={16,20,23,26,Planes};
    const int sideL=5+((Planes-1)*(47+well.sx)+22)/44+SideCut::side;
    const int sideR=475-((Planes-1)*(47-well.sx)+22)/44-SideCut::side;
    for(int leftCol=0;leftCol<count;leftCol+=batch){
        int n=count-leftCol<batch?count-leftCol:batch;
        int x0=firstX+leftCol;
        // Include the same halo at DMA strip boundaries as inside a strip.
        int first=x0<sideL?-SideCut::side:0;
        int last=n+(x0+n>sideR?SideCut::side:0);
        for(int i=first;i<last;i++)edgesY[i]=Height;
        int cut=0;
        for(int b=0;b<Planes;b++){
            const auto& plane=state.planes[b];
            const auto* band=plane.runs+x0;
            const int colIndex=int(plane.band-guides)+x0;
            const int dy=plane.dy;
            const int lo=plane.lo-x0,hi=plane.hi-x0;
            auto extend=[&](int begin,int end){
                for(int i=begin;i<end;i++){
                    int top=(band[i]&1023)+dy;
                    if(top<edgesY[i])edgesY[i]=top;
                }
            };
            extend(lo>first?lo:first,hi<0?hi:0);
            extend(lo>n?lo:n,hi<last?hi:last);
            if(count==batch && plane.wx && plane.fy){
                if(plane.fy<0)drawXY<-1>(pixels,plane,x0,edgesY,skyline,rows);
                else drawXY<1>(pixels,plane,x0,edgesY,skyline,rows);
            }else for(int i=lo>0?lo:0;i<n&&i<hi;i++){
                unsigned entry=band[i];
                int top=(entry&1023)+dy;
                int len=edgesY[i]-top;
                if(len<=0)continue;
                edgesY[i]=top;
                // Keep only the nearest visible skyline per column. Compute
                // coverage once at the final contour, never inside the massif.
                if(isNamcha||isMeili)skyline[i]=static_cast<unsigned short>(colIndex+i);
                unsigned off=entry>>10;
#ifndef ESP_PLATFORM
                const unsigned j=colIndex+i;
                const auto next=j+1==pairCols ? Texels:guides[j+1]>>10;
                if(top<0 || (guides[j]>>10)+len>next ||
                   (plane.wx && off+len>pairCount))__builtin_trap();
#endif
                // Keep the complete cut profile. Only skip samples behind
                // the opaque footer, retaining a tap for the final visible row.
                if constexpr(rows<Height){
                    if(top>=rows)continue;
                    if(len>rows+1-top)len=rows+1-top;
                }
                auto* out=pixels+top*count+leftCol+i;
                // Even while moving, integrate both horizontal and vertical
                // subpixel offsets in the source layer before compositing.
                filterSpan(out,count,off,len,plane);
            }
            if(fog&&!distant&&b==cutPlanes[cut]){
                short* c=cuts[cut++];
                for(int i=0;i<n;i++)c[i]=edgesY[i]<rows?edgesY[i]:rows;
            }
        }
#ifdef __XTENSA__
        if(moving)t1=at();
#endif
        for(int col=leftCol;col<leftCol+n;col++){
            int x=firstX+col;
            Pixel* dst=pixels+col;
            if(x<5||x>=475){
                const auto* rail=edges+(x<5?x:x-470)*Height;
                for(int y=0;y<rows;y++)dst[y*count]=rail[y];
                continue;
            }

            const int i=col-leftCol;
            const SideCut outline(edgesY+i,x<sideL?-1:x>=sideR?1:0);
            int edge=outline.stop<rows?outline.stop:rows;
            int a=x-well.sx;
            int left=Well::nearer(a)-52;
            // For the two side walls, blend clouds into the rock first.
            // The silhouette then feathers both against the same wall.
            const auto veil=[&](int begin){
                if(isNamcha){
                    const auto& bank=state.weather.layer;

                    // Upper streamers can only be seen behind the distant
                    // ridge. The middle bank is attenuated by three steps of
                    // terrain. Keep low mist on the far side of the village.
                    flow::draw<0>(bank[0],x,begin,cuts[3][i],count,dst,0,0,0);
                    flow::draw<1>(bank[1],x,begin,cuts[0][i],count,dst,
                                  cuts[1][i],cuts[2][i],cuts[3][i]);
                    const int front=state.front;
                    flow::draw<2>(bank[2],x,begin,front<rows?front:rows,count,dst,0,0,0);
                    return;
                }
                int start=begin<veilTop?veilTop:begin;
                if(start>=rows)return;
                for(int k=3;k>=0;k--){
                    int stop=cuts[k][i];
                    if(stop>start){
                        cloudRuns(dst,count,haze,midCloudIndex,mx+x,my,start,stop,(isMeili?4:8)*(k+1));
                        start=stop;
                    }
                }
                cloudRuns(dst,count,mist,nearCloudIndex,nx+x,ny,begin<veilTop?veilTop:begin,rows,isMeili?14:32);
            };
            const bool clipped=left<0&&x<=300;
            if(fog&&distant&&clipped)cloudRuns<true>(dst,count,mist,mistIndex,nx+x,ny,outline.edge,rows);
            if(fog&&!distant&&left<0)veil(outline.edge);
            for(int j=outline.edge;j<edge;++j)overlap[j-outline.edge]=dst[j*count];
            // Deal with only the curved corners in the full material shader.
            int top=well.sy+(left>=27?52:79);
            int stop=well.sy+401;
            if(top>edge)top=edge;
            if(stop>edge)stop=edge;
            const bool roofAAEnabled=isNamcha&&backdrop&&left>=27;
            if(roofAAEnabled){
                // Paint the wall and the contact area together below.
                top=state.roof.end;
                if(top>edge-2)top=edge-2;
                if(top<5)top=5;
                roofAA::paint(dst,count,x,a,edge,state.roof,well);
            }else if(left>=27){
                const auto* roof=ceiling+x*64;
                int k=0;
                if(!well.dim){
                    for(int j=5;j<top;j++,k+=well.slope[2])dst[j*count]=roof[k>>9];
                }else for(int j=5;j<top;j++,k+=well.slope[2])dst[j*count]=well.finish(roof[k>>9]);
            }else if(top>5){
                well.curve(dst,count,x,left,5,top,state.ratios);
            }
            if(stop>top){
                if(left<0){
                    const int lr=x<240?0:1;
                    int k=(Well::nearer(x)-5)*well.slope[lr]>>9;
                    const bool cached=well.dim && lit && lit->dim==well.dim;
                    const Pixel* rail=(cached?lit->side:wallInk)+(64*lr+k)*Width;
                    if(cached || !well.dim){
                        for(int j=top;j<stop;j++)dst[j*count]=rail[j];
                    }else for(int j=top;j<stop;j++)dst[j*count]=well.finish(rail[j]);
                }else if(backdrop){
                    const int first=a*Height+top-well.sy;
#ifdef SNOWFRAME_REFERENCE_STARS
                    if(distant){
                        for(int j=top;j<stop;j++)dst[j*count]=skySample(backdrop[first+j-top],first+j-top);
                    }else
#endif
                    skyLine(dst+top*count,count,first,stop-top);
                }else{
                    for(int j=top;j<stop;j++)dst[j*count]=well.behind(x,j);
                }
            }
            if(stop<edge){
                if(left<27)well.curve(dst,count,x,left,stop,edge,state.ratios);
                else for(int j=stop;j<edge;j++)dst[j*count]=well.behind(x,j);
            }
            if(isNamcha && left>=0 && left<27){
                roofAA::cornerBand(dst,count,outline.edge,well.sy,state.roof.sub);
                roofAA::tangent(dst,count,x,a,outline.edge,left,state.roof,well);
            }
            const int inner=well.sy+52;
            if(fog&&distant&&left>=0&&inner<edge)
                cloudRuns<true>(dst,count,haze,hazeIndex,mx+x,my,inner,edge);
            if((isNamcha||isMeili) && edge==outline.edge && edge>5 && edge<rows && edge<400){
                // The foreground row and the sky/well above it are already
                // rendered. Integrate subpixel area from the offline ray grid.
                unsigned j=skyline[i];
                unsigned c=summitCover[j];
                int frac=state.planes[j/PlateWidth].fy;
                int amount=int(c)+4*frac;
                Pixel* topPixel=dst+edge*count;
                Pixel air=topPixel[-count],peak=*topPixel;
                if(amount<0){
                    *topPixel=air;
                    if(edge+1<rows) topPixel[count]=blend(topPixel[count],air,unsigned(-amount));
                }else if(amount>32) topPixel[-count]=blend(air,peak,unsigned(amount-32));
                else *topPixel=blend(air,peak,unsigned(amount));
            }
            outline.restore(dst,count,overlap,rows);
            edge=outline.edge;
            if(fog&&distant&&!clipped)cloudRuns<true>(dst,count,mist,mistIndex,nx+x,ny,edge<inner?edge:inner,rows);
            if(fog&&!distant&&left>=0)veil(inner);
            // The front of the base is just behind the glass. Looking down
            // opens a narrow view of the lower reveal and its contact shadow.
            const int base=475-((47-well.sy)*6+22)/44;
            if(edge<475){
                static constexpr unsigned char shadow[]={0,17,14,11,8,5,3,2,1};
                for(int j=1;j<=8 && j<=base-edge;j++){
                    if(base-j>=rows)continue;
                    Pixel& p=dst[(base-j)*count];
                    p=blend(p,0,shadow[j]);
                }
                if constexpr(rows==Height){
                    if(left>=27){
                        // The straight lower wall is sampled at just one angle.
                        // The first three concealed rows share its contact shadow.
                        const Pixel* rail=floorInk+x*64;
                        const int step=well.slope[3];
                        for(int j=1;j<=3&&j<=base-edge;j++){
                            Pixel& p=dst[(base-j)*count];
                            const int k=((474-base+j)*step)>>9;
                            p=blend(p,well.finish(rail[k]),j==1?23:j==2?11:3);
                        }
                        for(int j=474,k=0;j>=base;j--,k+=step)
                            dst[j*count]=well.finish(rail[k>>9]);
                    }else{
                        for(int j=1;j<=3&&j<=base-edge;j++){
                            Pixel& p=dst[(base-j)*count];
                            p=blend(p,well.behind(x,base-j),j==1?23:j==2?11:3);
                        }
                        if(base<475)well.curve(dst,count,x,left,base,475,state.ratios);
                    }
                }
            }
            glassEnds<rows>(dst,x,count);
        }
    }
#ifdef __XTENSA__
    if(moving){
        auto t3=at();
        clocks[0]+=t1-t0;clocks[1]+=t3-t1;clocks[2]+=t3-t0;
    }
#endif
    return true;
}
static bool __attribute__((noinline)) standalone(Pixel* pixels,int firstX,int count,View v,float wind,bool fog){
    Projection local;
    local.project(v,wind);
    return drawColumns<Height>(pixels,firstX,count,local,fog);
}
bool renderColumns(Pixel* pixels,int firstX,int count,View v,float wind,bool fog,int second,int day,Cache*,bool footer,bool moving){
    if(!indices||!pixels||firstX<0||firstX>=Width||count<=0||count>Width-firstX)return false;
    if(date!=lightDay(day)||stamp!=second)prepareLight(day,second);
    if(currentView.current(v,wind)){
        if(footer)return drawColumns<weatherFooter>(pixels,firstX,count,currentView,fog,moving);
        return drawColumns<Height>(pixels,firstX,count,currentView,fog,moving);
    }
    return standalone(pixels,firstX,count,v,wind,fog);
}
void render(Pixel *pixels,View v,float wind,bool fog,int second,int day){
    renderColumns(pixels,0,Width,v,wind,fog,second,day);
}
}
