// Suosong only. 'seconds' is monotonic playback time, not the accelerated
// solar clock. A single immutable score drives every worker and strip.
namespace flow {
#include "weather_keys.inc"
constexpr int period=32768, tile=PlateWidth;
static_assert(PlateWidth==560 && fogHeight==78);
static_assert(sizeof(keys)==2048*9);
inline float phase(float seconds){
    // Input is normally [0,32768). Also support negative diagnostic phases.
    if(!(seconds>-1.e8f && seconds<1.e8f))return 0;
    float t=seconds-int(seconds/period)*float(period);
    return t<0?t+period:t;
}
// Periodic, linearly interpolated sine in 8.8 turn units. Never called
// inside the pixel loop. Perturb the UV and density with different periods.
static inline int osc(int angle){
    const unsigned i=unsigned(angle)>>8,f=unsigned(angle)&255;
    return (wave[i&255]*(256-int(f))+wave[(i+1)&255]*int(f)+128)>>8;
}
// Prepare adjacent samples once, while the render workers are idle. Keep
// only the occupied span of each column plus its two filter taps. The cache
// is a read-only source during both strip passes, never an output buffer.
// Pack [left ink, right ink, left opacity, right opacity] in byte lanes.
// Multiplying by ((16-fx)<<8)+fx puts both horizontal sums in bytes 1
// and 3. Each term (including the cross terms in byte 2) is bounded by
// 15*((16-fx)+fx)=240, so the low lanes cannot carry into adjacent ones.
// The shifted results have 16 bits per channel for the full vertical sum.
static inline unsigned unpack(unsigned v){return ((v&240)<<12)|(v&15);}
static inline unsigned acrossPair(unsigned pair,unsigned weights){
    return ((pair*weights)>>8)&0x00ff00ffu;
}
struct Range { unsigned char first,end; };
struct Span { unsigned short offset; unsigned char first,end; };
struct Cache {
    Span spans[2][tile];
    // Consecutive columns usually share a threshold. Group by minimum
    // opacity (2..15) so a whole strip uses only a few PSRAM cache lines.
    Range faint[14][2][tile];
    unsigned pairs[52000];
};
static_assert(sizeof(Cache::faint)<35*1024);
#ifdef ESP_PLATFORM
static Cache* cache;
#else
static Cache host;
static Cache* cache=&host;
#endif
static void index(const unsigned char* maps){
#ifdef ESP_PLATFORM
    if(!cache) cache=static_cast<Cache*>(heap_caps_malloc(sizeof(Cache),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if(!cache)return;
#endif
    unsigned count=0;
    for(int k=0;k<2;k++){
        const auto* a=maps+k*tile*fogHeight;
        for(int x=0;x<tile;++x){
            auto l=a+x*fogHeight;
            auto r=x==tile-1?a:l+fogHeight;
            int start=0,end=fogHeight;
            while(start<end&&(l[start]|r[start])<16)++start;
            while(end>start&&(l[end-1]|r[end-1])<16)--end;
            auto& span=cache->spans[k][x];
            span={65535,static_cast<unsigned char>(start),static_cast<unsigned char>(end)};
            if(start>=end || start<1 || end>=int(fogHeight) || count+(end-start+2)>52000)continue;
            span.offset=static_cast<unsigned short>(count);
            for(int j=start-1;j<=end;++j)cache->pairs[count++]=unpack(l[j])|(unpack(r[j])<<8);
            // Increasing thresholds only shrink the interval. Each input
            // sample gets passed at most once, during scene load.
            for(int t=2;t<=15;t++){
                while(start<end && l[start]<t*16 && r[start]<t*16)++start;
                while(end>start && l[end-1]<t*16 && r[end-1]<t*16)--end;
                cache->faint[t-2][k][x]={static_cast<unsigned char>(start),static_cast<unsigned char>(end)};
            }
        }
    }
}
struct Layer {
    int shift,top,strength,curl;
};
struct Weather {
    Layer layer[3];
    void set(float seconds,View p){
        float t=phase(seconds);
        const int k=int(t)/16;
        float f=(t-16*k)*(1.f/16);
        f*=f*(3-2*f);
        const auto* a=keys[k&2047];const auto* b=keys[(k+1)&2047];
        auto interp=[&](int j){return float(a[j])+f*(int(b[j])-int(a[j]));};
        for(int i=0;i<3;i++){
            const float depth=i==0?28.f:i==1?21.f:11.f;
            const float s=i==0?1.25f:1.f;
            float movement=t*turns[i]*(1.f/period);
            float travel=(movement-int(movement))*tile;
            layer[i]={rounding((travel+bias[i]+interp(i+6)-16+p.x*depth*s)*16),
                      rounding((interp(i+3)+p.y*depth)*16),
                      rounding(interp(i)*2.56f),rounding(t*(2*curlTurns[i]))};
        }
    }
};
template<int K>
#ifdef __XTENSA__
__attribute__((section(".iram1.cloud"),optimize("O2"),noinline))
#endif
static void draw(const Layer& l,int x,int begin,int end,int pitch,Pixel* dst,
                        int mid,int upper,int back){
    constexpr int step=K==0?2:1;
    constexpr int h=fogHeight/step;
    constexpr int source=K==1?0:1;
    const int u0=x*(K==0?20:16)+40*16-l.shift;
    // Advect the large rolls with the material, while the crosswind moves
    // smaller wisps through it. All spatial frequencies wrap after 560px.
    int u=u0%(tile*16);
    if(u<0)u+=tile*16;
    // u is nonnegative, so truncating the doubled phase then halving it
    // is identical to computing the lower frequency independently.
    const int twice=unsigned(u)*1536u/35u;
    int a=osc((twice>>1)+l.curl);
    int b=osc(twice-2*l.curl);
    int c=osc(int(unsigned(u)*512u/7u)+l.curl);
    int v=l.top+(a*(K==0?4:7)+b*3)/16;
    int sx=u+(c*5+b*4)/16;
    if(sx<0)sx+=tile*16;
    if(sx>=tile*16)sx-=tile*16;
    int top=v>>4;
    if(begin<top)begin=top;
    if(end>top+h)end=top+h;
    if(begin>=end)return;
    int gain=l.strength*(253+((b-c)>>2))>>8;
    // Let silhouettes and lamps show through the cooler night mist.
    gain=(gain*int(1024-17*starCoverage)+512)>>10;
    // All four bilinear weights are nonnegative and sum to 256. A
    // nonzero rounded alpha needs gain * peak * 256 >= 32768, where peak
    // is the largest of the four 4-bit opacities. Subsequent attenuation
    // cannot turn a zero into a nonzero. Keep both taps at each boundary.
    if(gain<9)return; // even 15 * 8 < 128
    const int x1=sx>>4;
    const Span live=cache?cache->spans[source][x1]:Span{65535,0,fogHeight};
    int firstRow=live.first,lastRow=live.end;
    if(gain<128 && live.offset!=65535){
        const Range bounds=cache->faint[127u/unsigned(gain)-1][source][x1];
        firstRow=bounds.first;
        lastRow=bounds.end;
    }
    if(firstRow>=lastRow)return;
    // The outermost row of both tiles has zero opacity. Fade to the edge
    // rather than reading across the column boundary.
    int fy=((16-(v&15))&15)*step;
    int start=top+((v&15)!=0);
    if(begin<start)begin=start;
    int offset=(begin-start)*step+(fy>>4);
    if(end>start+(int(fogHeight)-(fy>>4))/step)end=start+(int(fogHeight)-(fy>>4))/step;
    if(begin>=end)return;
    if(offset+(end-begin-1)*step+1>=int(fogHeight))--end;
    // Keep one leading sample for the vertical part of the filter.
    if(offset+1<firstRow){
        int skip=(firstRow-1-offset+step-1)/step;
        begin+=skip;offset+=skip*step;
    }
    if(offset>=lastRow||begin>=end)return;
    int stop=begin+(lastRow-offset+step-1)/step;
    if(end>stop)end=stop;
    const unsigned fx=unsigned(sx)&15,wy=unsigned(fy)&15;
    auto scan=[&](auto across){
        unsigned first=0;
        if constexpr(step==1)first=across(0);
        Pixel* out=dst+begin*pitch;
        // Split the middle bank only at crossings of the three silhouettes.
        // Keep the vertical boundary sample between runs. Quarter weights
        // 1/2/3/4 reproduce the four rounded opacity formulas exactly.
        int j=0;
        for(int y=begin;y<end;){
            int stop=end;
            unsigned scale=4;
            if constexpr(K==1){
                if(y>=mid)scale=1;
                else {
                    if(mid<stop)stop=mid;
                    if(y>=upper)scale=2;
                    else {
                        if(upper<stop)stop=upper;
                        if(y>=back)scale=3;
                        else if(back<stop)stop=back;
                    }
                }
            }
            for(int n=stop-y;n>0;--n,j+=step,out+=pitch){
                if constexpr(step==2)first=across(j);
                unsigned second=across(j+1);
                unsigned packed=(first<<4)+(second-first)*wy;
                first=second;
                unsigned alpha=(((packed>>16)*unsigned(gain))+32768)>>16;
                if constexpr(K==1)alpha=(alpha*scale+2)>>2;
                if(!alpha)continue;
                unsigned bg=wide(*out);
                *out=narrow((bg<<5)+(cloudInk[((packed+128)>>8)&15]-bg)*alpha,5);
            }
            y=stop;
        }
    };
    if(live.offset!=65535){
        const auto* pairs=cache->pairs+live.offset+(offset+1-live.first);
        const unsigned weights=((16-fx)<<8)+fx;
        scan([&](int j){return acrossPair(pairs[j],weights);});
    }else{
        // Preserve the original image if there is no room to cache a span.
        const auto* base=valleyClouds+source*tile*fogHeight;
        const auto* left=base+x1*fogHeight;
        const auto* right=x1==tile-1?base:left+fogHeight;
        scan([&](int j){return unpack(left[offset+j])*(16-fx)+unpack(right[offset+j])*fx;});
    }
}
}
