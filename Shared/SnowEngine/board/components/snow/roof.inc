// The ceiling profile contains a thin highlight just before the dark lip.
// Minify it in texture space so short walls do not drop that highlight
// every time a texel crosses the row grid. The original roof stays intact.
namespace roofAA {
constexpr int start=44, samples=64-start;
#ifdef ESP_PLATFORM
static Pixel* filtered=nullptr;
#else
static Pixel storage[Width*samples];
static Pixel* filtered=storage;
#endif
// The 30,720 ceiling sample pairs collapse to fewer than 192 different
// pairs on each side of row 55. Store a byte per sample and evaluate the
// exact RGB565 interpolation using the original 5-bit fractional amount.
struct Pair { unsigned bias,delta; };
constexpr int group=192,split=55;
static Pair* gradients;
static unsigned char* codes;
// Rounding a short RGB565 ramp can produce the same colour at many
// adjacent fractions. A row is shared only when *every* pair in its
// group rounds identically. These assets have 5 + 13 distinct rows.
constexpr unsigned maxRows=18;
static unsigned counts[2];
static unsigned char row[2][32];
static Pixel* palette;
static unsigned paletteDim=~0u;
static Pixel value(const Pair& pair,unsigned f){
    unsigned c=((pair.bias+pair.delta*f)>>5)&ChannelMask;
    return Pixel(c|(c>>16));
}
static void indexRows(){
    unsigned n=0;
    for(unsigned part=0;part<2;part++){
        const auto* table=gradients+part*group;
        for(unsigned f=0;f<32;f++){
            bool different=(f==0);
            for(unsigned i=0;!different && i<counts[part];i++)
                different=value(table[i],f)!=value(table[i],f-1);
            if(different && ++n>maxRows)return; // Keep the full pair path.
            row[part][f]=static_cast<unsigned char>(n-1);
        }
    }
#ifdef ESP_PLATFORM
    const unsigned bytes=n*group*sizeof(Pixel);
    constexpr auto local=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
    if(heap_caps_get_free_size(local)>26000+bytes+256)
        palette=static_cast<Pixel*>(heap_caps_malloc(bytes,local));
    if(!palette)palette=static_cast<Pixel*>(heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
#else
    static Pixel colors[maxRows*group];
    palette=colors;
#endif
}
// Called on the render owner before starting the strip workers.
static void relight(unsigned dim){
    if(!palette || dim==paletteDim)return;
    for(unsigned part=0;part<2;part++){
        const auto* table=gradients+part*group;
        for(unsigned f=0;f<32;f++){
            if(f && row[part][f]==row[part][f-1])continue;
            auto* output=palette+row[part][f]*group;
            for(unsigned i=0;i<counts[part];i++){
                const Pixel p=value(table[i],f);
                output[i]=dim?blend(p,0,dim):p;
            }
        }
    }
    paletteDim=dim;
}
static void release(){
#ifdef ESP_PLATFORM
    heap_caps_free(palette);
    heap_caps_free(gradients);
    heap_caps_free(codes);
    heap_caps_free(filtered);
    filtered=nullptr;
#endif
    gradients=nullptr;
    codes=nullptr;
    palette=nullptr;
    paletteDim=~0u;
}
static void indexGradients(){
#ifdef ESP_PLATFORM
    if(!codes)codes=static_cast<unsigned char*>(heap_caps_malloc(Width*64,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if(!codes)return;
    constexpr unsigned bytes=sizeof(Pair)*group*2;
    gradients=static_cast<Pair*>(heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if(!gradients)return;
#else
    static unsigned char data[Width*64];
    static Pair table[group*2];
    codes=data;
    gradients=table;
#endif
    counts[0]=counts[1]=0;
    for(int x=0;x<Width;x++)for(int k=0;k<64;k++){
        const auto* p=k<start?ceiling+x*64+k:filtered+x*samples+k-start;
        const unsigned a=wide(p[0]),b=wide(p[k<63]);
        const unsigned bias=(a<<5)+(Unit<<4),delta=b-a;
        Pair* table=gradients+(k>=split?group:0);
        auto& n=counts[k>=split];
        unsigned i=0;
        while(i<n && (table[i].bias!=bias||table[i].delta!=delta))++i;
        if(i==n){
            if(n==group){
                // A different ceiling asset may need more than a byte code.
                // Use the original per-tap path in that case.
#ifdef ESP_PLATFORM
                heap_caps_free(gradients);
#endif
                gradients=nullptr;
                return;
            }
            table[n++]={bias,delta};
        }
        codes[x*64+k]=static_cast<unsigned char>(i);
    }
    indexRows();
}
static void prepare(){
#ifdef ESP_PLATFORM
    if(filtered)return;
    filtered=static_cast<Pixel*>(heap_caps_malloc(Width*samples*sizeof(Pixel),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if(!filtered)return;
#endif
    for(int x=0;x<Width;x++){
        const Pixel* src=ceiling+x*64;
        for(int k=start;k<64;k++){
            const unsigned m=wide(src[k]);
            unsigned a=wide(src[k-1])+wide(src[k<63?k+1:63]);
            unsigned b=wide(src[k-2])+wide(src[k<62?k+2:63]);
            filtered[x*samples+k-start]=narrow(6*m+4*a+b,4);
        }
    }
    indexGradients();
}
// 44 px is the travel before projectionPose's soft limit. Evaluate a
// coverage lookup once per pose. The two workers only read these values.
struct Map {
    // 52 rows + 12 contact rows + the full uncompressed 44 px travel.
    static constexpr int extent=52+12+44;
    unsigned short uv[extent];
    // group is a multiple of 64. Store the source coordinate in the
    // low bits of each lookup offset, without retaining heap pointers.
    static_assert(group%64==0 && maxRows*group<=65536);
    unsigned short lookup[extent];
    int end,sub,wallEnd,fadeEnd;
    void set(float travel,int sy){
        // The upper plane meets the sky at y = 52 + travel. Pixel centers
        // are offset by half a row. In this crop abs(travel) <= 36.67.
        sub=rounding(32*travel)-sy*32;
        const int height=(47+sy)*32+sub;

        end=52+sy+12;
        if(end>extent)end=extent;
        wallEnd=fadeEnd=5;
        for(int y=5;y<end;y++){
            const int d=(y-5)*32+16-height;
            if(d<=-64){
                // Last four texels are the almost black contact shadow.
                int k=((height+d)*64*32+(height-64)/2)/(height-64)-16;
                uv[y]=k<0?0:k>63*32?63*32:k;
                if(palette){
                    unsigned lo=uv[y]>>5;
                    lookup[y]=group*row[lo>=split][uv[y]&31]+lo;
                }
                if(gradients&&(uv[y]>>5)>=split)uv[y]|=group<<8;
                wallEnd=y+1;fadeEnd=y+1;
            }else if(d<64){
                // Extend the darkest part to meet a four-row coverage ramp.
                uv[y]=unsigned((d+64+2)/4);
                fadeEnd=y+1;
            }else{
                // Sample the original, shaded sky at the continuous position.
                // Start the ramp at the same sky sample at which it ended.
                int sy=32+((d-64)*34+16)/32;
                if(sy>11*32)sy=11*32;
                uv[y]=unsigned(sy);
            }
        }
    }
};
#ifdef __XTENSA__
__attribute__((section(".iram1.roofAA"),optimize("O2")))
#endif
static void __attribute__((noinline)) paint(Pixel* dst,int pitch,int x,int ax,
        int edge,const Map& map,const Well& well){
    const int last=edge-2<map.end?edge-2:map.end;
    const Pixel* src=ceiling+x*64;
    const Pixel* soft=filtered?filtered+x*samples:src+start;
    const Pixel shadow=well.finish(soft[63-start]);
    const int firstSky=ax*Height+52;
    Pixel* out=dst+5*pitch;
    int y=5;
    const int wallEnd=last<map.wallEnd?last:map.wallEnd;
    const int fadeEnd=last<map.fadeEnd?last:map.fadeEnd;
    // For each part of the profile use a straight loop. Preserve the tap
    // crossing lo=43, which blends two unfiltered source texels.
    if(palette && paletteDim==well.dim){
        const auto* code=codes+x*64;
        for(;y<wallEnd;y++,out+=pitch){
            const unsigned key=map.lookup[y];
            *out=palette[(key&~63u)+code[key&63]];
        }
    }else if(gradients){
        const auto* code=codes+x*64;
        for(;y<wallEnd;y++,out+=pitch){
            const unsigned coord=map.uv[y];
            const Pair p=gradients[((coord>>8)&group)+code[(coord>>5)&63]];
            const unsigned c=((p.bias+p.delta*(coord&31))>>5)&ChannelMask;
            *out=well.finish(Pixel(c|(c>>16)));
        }
    }else for(;y<wallEnd;y++,out+=pitch){
        const unsigned coord=map.uv[y],lo=coord>>5,f=coord&31;
        const Pixel* s=lo<start?src+lo:soft+(lo-start);
        const Pixel p=lo==63?s[0]:blend(s[0],s[1],f);
        *out=well.finish(p);
    }
    if(y>=last)return;
    int prev=firstSky+1;
    const Pixel air=roofAir(prev);
    for(;y<fadeEnd;y++,out+=pitch)*out=blend(shadow,air,map.uv[y]);
    // Consecutive rows typically share their boundary tap. The coordinate
    // map can advance by more than one row, or repeat at the bottom clamp.
    Pixel b=air;
    for(;y<last;y++,out+=pitch){
        const unsigned sy=map.uv[y];
        const int pos=firstSky+(sy>>5);
        Pixel a=pos==prev?b:roofAir(pos);
        prev=pos+1;
        b=roofAir(prev);
        *out=blend(a,b,sy&31);
    }
}
// Blend the tangent of each rounded corner into the straight ceiling.
// Across the last six columns the analytic arc rises by less than one
// pixel. Preserve its coverage and suppress a seam when moving sideways.
static void tangent(Pixel* dst,int pitch,int x,int ax,int edge,int left,
                    const Map& map,const Well& well){
    if(left<21||left>=27||!backdrop)return;
    Pixel band[Map::extent];
    paint(band,1,x,ax,edge,map,well);
    const int stop=edge-2<map.end?edge-2:map.end;
    static constexpr unsigned char weight[]={2,6,13,19,26,30};
    for(int y=5;y<stop;y++)
        dst[y*pitch]=blend(dst[y*pitch],band[y],weight[left-21]);
}
// Keep the analytic round-corner coverage. Apply only its residual
// vertical phase, using already composited neighbors above the summit.
static void cornerBand(Pixel* dst,int pitch,int edge,int sy,int sub){
    const int begin=52+sy-4;
    int end=79+sy+4;
    if(edge-2<end)end=edge-2;
    if(end<=begin)return;
    Pixel* out=dst+begin*pitch;
    unsigned prev=wide(out[-pitch]),center=wide(*out);
    for(int y=begin;y<end;y++,out+=pitch){
        unsigned next=wide(out[pitch]);
        *out=narrow((center<<4)+prev*unsigned(8+sub/2)+next*unsigned(8-sub/2),5);
        prev=center;center=next;
    }
}
}
