#include "panel.h"
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#endif
namespace snow {
namespace {
struct Glyph { unsigned key,offset; unsigned char w,h; signed char x,y; unsigned char adv; };
#include "panel480.inc"
constexpr Pixel white=0xffff,muted=0xcebd,gold=0xfeb2,navy=0x0062,lowPower=0xfb8d;
constexpr int px(int n){return (n*Width+160)/320;}
Pixel over(Pixel b,Pixel f,int alpha,int rounding=4){
    unsigned t=(alpha+rounding)>>3;
    const unsigned mask=0x07e0f81fu;
    unsigned l=(b|(unsigned(b)<<16))&mask,r=(f|(unsigned(f)<<16))&mask;
    unsigned m=((l*(32-t)+r*t)>>5)&mask;
    return Pixel(m|(m>>16));
}
const Glyph* find(unsigned key){
    int a=0,b=int(sizeof(glyphs)/sizeof(*glyphs));
    while(a<b){
        int m=(a+b)/2;
        if(glyphs[m].key==key)return glyphs+m;
        if(glyphs[m].key<key)a=m+1;else b=m;
    }
    return nullptr;
}
struct Text {
    char buf[80]{};unsigned n=0;
    void put(char ch){
        if(n>=sizeof(buf)-1)return;
        buf[n++]=ch;
        buf[n]=0;
    }
    Text& append(const char* s){while(*s)put(*s++);return *this;}
    Text& num(int v,bool pad=false){
        if(v<0){append("-");v=-v;}
        if(v>=100)put(char('0'+v/100%10));
        if(pad||v>=10)put(char('0'+v/10%10));
        put(char('0'+v%10));return *this;
    }
    Text& time(int minute){return num(minute/60,true).append(":").num(minute%60,true);}
};
// The glyph layer is sparse. A command stores the offset within a strip,
// a colour index and the original (unfaded) glyph coverage. Commands for
// one strip remain contiguous even when the atlas contains many small glyphs.
constexpr int strip=20, strips=(Width+strip-1)/strip, maxDots=2048;
static_assert(Height*strip<=16384,"strip offsets use 14 bits");
struct CaptionCache {
    Panel key{};
    unsigned *dots=nullptr;
    int sizes[strips]{};
    bool attempted=false,ready=false;
    bool matches(const Panel& info)const{
        if(!attempted||key.day!=info.day||key.second/60!=info.second/60||
           key.sync!=info.sync||key.battery!=info.battery||key.external!=info.external)return false;
        const Weather &a=key.weather,&b=info.weather;
        return a.feed==b.feed && a.temp==b.temp && a.humidity==b.humidity &&
            a.wind10==b.wind10 && a.dir==b.dir && a.icon==b.icon &&
            a.issued==b.issued && a.meteo==b.meteo && a.connected==b.connected &&
            a.fallback==b.fallback && a.daylight==b.daylight &&
            !strncmp(a.city,b.city,sizeof(a.city));
    }
    // Written by the render owner before publishing a frame. Keep these
    // small tables next to the strip counts, off the shared flash bus.
    static constexpr unsigned mask=0x07e0f81fu;
    Pixel inks[4]={white,muted,gold,lowPower};
    unsigned weighted[32*4];
    void prepareInks(){
        for(unsigned i=0;i<32*4;i++)
            weighted[i]=((unsigned(inks[i&3])*0x10001u)&mask)*(i>>2);
    }
    void dot(int x,int y,Pixel c,int alpha){
        int group=x/strip,n=sizes[group];
        unsigned ink=c==lowPower?3u:c==gold?2u:c==muted?1u:0u;
        unsigned pos=y*strip+x%strip;
        unsigned* row=dots+group*maxDots;
        // The top byte indexes a premultiplied ink for anti-aliased edges,
        // or stores 128 + run length for the opaque body. Preserve command
        // order and the original coverage byte for both fade directions.
        unsigned code=((unsigned(alpha)+4)>>3)*4+ink;
        if(alpha>=252){
            if(alpha==255 && n>0){
                unsigned prev=row[n-1];
                if((prev>>31) && (prev>>24)<255 && ((prev>>16)&255)==255 && ((prev>>14)&3)==ink &&
                   (prev&16383u)+((prev>>24)&127)==pos){
                    row[n-1]=prev+(1u<<24);
                    return;
                }
            }
            code=129;
        }
        if(n>=maxDots){ready=false;return;}
        row[n]=pos|(ink<<14)|(unsigned(alpha)<<16)|(code<<24);
        sizes[group]=n+1;
    }
    // One byte for a distance in strip pixels, one for a coverage code or
    // whole-ink span. 0xff in the distance byte marks a new absolute offset.
    // Keep the original records for intermediate opacity (true 8-bit alpha).
    static constexpr int maxWords=1024;
    unsigned short *small=nullptr;
    unsigned short count[strips]={};
    void compact(){
        if(!small||!ready)return;
        for(int group=0;group<strips;++group){
            unsigned last=0,used=0;
            unsigned short* dst=small+group*maxWords;
            const unsigned* row=dots+group*maxDots;
            for(int i=0;i<sizes[group];++i){
                const unsigned cmd=row[i], pos=cmd&16383, dx=pos-last;
                unsigned code=cmd>>24;
                const unsigned n=code>=128?code-128:0, ink=(cmd>>14)&3;
                const unsigned extra=n?(n-1)/32:0;
                if(used+(dx<255?1:2)+extra>maxWords){used=0;break;}
                if(n)code=128+4*((n>32?32:n)-1)+ink;
                dst[used++]=((dx<255?dx:255)<<8)|code;
                if(dx>=255)dst[used++]=pos;
                for(unsigned j=32;j<n;j+=32){
                    unsigned span=n-j>32?32:n-j;
                    dst[used++]=(32<<8)|128|((span-1)<<2)|ink;
                }
                last=pos+extra*32;
            }
            count[group]=used;
        }
    }
#ifdef __XTENSA__
    __attribute__((section(".iram1.paneltext"),noinline))
#endif
    void stamp(Pixel* p,int group)const{
        const auto* it=small+group*maxWords;
        const auto* end=it+count[group];
        unsigned pos=0;
        while(it<end){
            const unsigned cmd=*it++,code=cmd&255,dx=cmd>>8;
            pos=dx==255?*it++:pos+dx;
            Pixel* dst=p+pos;
            if(code&128){
                Pixel c=inks[code&3];
                const unsigned len=1+((code&127)>>2);
                for(unsigned i=0;i<len;i++)dst[i]=c;
            }else{
                unsigned src=(unsigned(*dst)*0x10001u)&mask;
                unsigned v=((src*(32-(code>>2))+weighted[code])>>5)&mask;
                *dst=Pixel(v|(v>>16));
            }
        }
    }
    void draw(Pixel* p,int group,int opacity)const{
        if(opacity==255&&count[group]){stamp(p,group);return;}
        const unsigned* it=dots+group*maxDots;
        const unsigned* end=it+sizes[group];
        if(opacity==255){
            for(;it<end;++it){
                const unsigned cmd=*it,code=cmd>>24;
                Pixel* dst=p+(cmd&16383u);
                if(code>=128){
                    Pixel ink=inks[(cmd>>14)&3];
                    for(unsigned i=0;i<code-128;i++)dst[i]=ink;
                }else{
                    unsigned src=(unsigned(*dst)*0x10001u)&mask;
                    unsigned v=((src*(32-(code>>2))+weighted[code])>>5)&mask;
                    *dst=Pixel(v|(v>>16));
                }
            }
            return;
        }
        for(;it<end;++it){
            const unsigned cmd=*it;
            const Pixel ink=inks[(cmd>>14)&3];
            const unsigned len=(cmd>>31)?((cmd>>24)&127):1;
            const int a=((cmd>>16)&255)*opacity/255;
            Pixel* dst=p+(cmd&16383u);
            for(unsigned i=0;i<len;i++)dst[i]=over(dst[i],ink,a);
        }
    }
};
CaptionCache captions;
struct Canvas {
    Pixel *p;int left,stride,opacity;
    CaptionCache* recording=nullptr;
    void rect(int x,int y,int w,int h,Pixel c,int a){
        int l=x>left?x:left,r=x+w<left+stride?x+w:left+stride;
        if(l>=r)return;
        for(int j=y;j<y+h;j++)for(int i=l;i<r;i++){
            Pixel& v=p[j*stride+i-left];v=over(v,c,a*opacity/255,((i*5+j*3+(i^j)*2)&7));
        }
    }
    int glyph(unsigned key,int x,int y,Pixel color,bool draw){
        const Glyph* g=find(key);if(!g)return 0;
        if(!draw)return g->adv;
        int x0=x+g->x,y0=y+g->y;
        int a=left>x0?left-x0:0,b=left+stride-x0;
        if(b>g->w)b=g->w;
        if(a>=b)return g->adv;
        for(int j=0;j<g->h;++j){
            if(y0+j<0||y0+j>=Height)continue;
            for(int i=a;i<b;++i){
                int bit=j*g->w+i;
                unsigned m=masks[g->offset+(bit>>1)];
                int alpha=(bit&1?m&15:m>>4)*17;
                if(!alpha)continue;
                if(recording){
                    recording->dot(x0+i,y0+j,color,alpha);
                    continue;
                }
                Pixel &v=p[(y0+j)*stride+x0+i-left];
                v=over(v,color,alpha*opacity/255);
            }
        }
        return g->adv;
    }
    int text(const char* s,int font,int x,int y,Pixel color=white,bool draw=true){
        auto t=reinterpret_cast<const unsigned char*>(s);
        int pos=x;
        while(*t){
            unsigned cp=*t++;
            if(cp>=224&&t[0]&&t[1]){cp=((cp&15)<<12)|((t[0]&63)<<6)|(t[1]&63);t+=2;}
            else if(cp>=192&&*t){cp=((cp&31)<<6)|(*t++&63);}
            pos+=glyph(cp+font*65536u,pos,y,color,draw);
        }
        return pos;
    }
    void right(const char*s,int x,int y,Pixel c=white){
        text(s,3,px(x)-text(s,3,0,0,c,false),px(y),c);
    }
    void icon(int id,int x,int y,Pixel c){glyph(4*65536u+id,px(x),px(y),c,true);}
    // Reuse the glyph cache for the gauge. Its strokes are only generated
    // on changes to the panel and need no additional per-frame bitmap.
    void span(int x,int y,int n,Pixel color,int alpha=255){
        if(y<0||y>=Height)return;
        int end=x+n<left+stride?x+n:left+stride;
        for(int i=x>left?x:left;i<end;i++){
            if(recording)recording->dot(i,y,color,alpha);
            else{
                Pixel& bg=p[y*stride+i-left];
                bg=over(bg,color,alpha*opacity/255);
            }
        }
    }
};
void batteryLabel(Canvas& c,const Panel& info){
    // Align with the settings gear at (421,53). Keep the summit clear.
    if(c.left>=382||c.left+c.stride<=255)return;
    const bool valid=info.battery>=0&&info.battery<=100;
    const Pixel ink=!valid?muted:info.battery<=20?lowPower:white;
    Text value;
    if(valid)value.num(info.battery).append("%");else value.append("--");
    const int pos=336-c.text(value.buf,2,0,0,ink,false);
    c.text(value.buf,2,pos,60,ink);
    // External input and actual charge level are independent.
    if(info.external){
        constexpr unsigned char bolt[][2]={
            {8,6},{8,5},{7,6},{6,6},{6,5},{5,6},{4,6},{3,7},{2,7},{1,8},
            {0,15},{6,8},{6,7},{5,7},{5,6},{4,6},{4,5},{3,5},{3,4},{2,4},{2,3},{2,1}
        };
        for(int j=0;j<22;j++)c.span(pos-21+bolt[j][0],42+j,bolt[j][1],gold);
    }
    constexpr int x=344,y=44,w=34,h=18;
    for(int j=0;j<h;j++){
        int edge=j<h/2?j:h-1-j;
        int inset=edge==0?4:edge==1?2:edge==2?1:0;
        if(inset){
            c.span(x+inset-1,y+j,1,ink,135);
            c.span(x+w-inset,y+j,1,ink,135);
        }
        if(edge<2)c.span(x+inset,y+j,w-2*inset,ink);
        else{
            c.span(x+inset,y+j,2,ink);
            c.span(x+w-inset-2,y+j,2,ink);
        }
        if(j>=5&&j<13)c.span(x+w+1,y+j,j==5||j==12?2:3,ink);
    }
    if(valid&&info.battery>0){
        int fill=(info.battery*(w-8)+50)/100;
        for(int j=4;j<h-4;j++)c.span(x+4,y+j,fill?fill:1,ink);
    }
}
void calendar(int day,Text &date){
    int year=1970,d=day;
    auto leap=[](int y){return y%4==0&&(y%100!=0||y%400==0);};
    while(d>=365+leap(year)){d-=365+leap(year);year++;}
    int lens[]={31,28,31,30,31,30,31,31,30,31,30,31};lens[1]+=leap(year);
    int m=0;
    while(m<11&&d>=lens[m]){d-=lens[m];++m;}
    const char* week[]={"日","一","二","三","四","五","六"};
    date.num(m+1).append("月").num(d+1).append("日  周").append(week[(day+4)%7]);
}
// The ordered dither repeats every eight columns. Keep just those eight
// taps for rows of constant opacity, plus four for strips starting at x%8=4.
// The short horizontal taper under the clock is stored in 20-column order.
constexpr int topEnd=px(119),bottomStart=274;
constexpr int taperStart=80;
constexpr int taperEnd=Width;
constexpr int dither(int x,int y){return (x*5+y*3+(x^y)*2)&7;}
constexpr int rowAlpha(int y){
    if(y<topEnd)return 172*(topEnd-y)/topEnd;
    if(y>=weatherFooter)return 256;
    int t=(y-bottomStart)*255/(weatherFooter-bottomStart);
    return t*t*(765-2*t)/65025;
}
constexpr int taper(int x){
    return x<90?255:x>=348?57:57+(348-x)*198/258;
}
constexpr unsigned char weight(int a,int x,int y){
    return 32-((a+dither(x,y))>>3);
}
struct Gradient {
    unsigned char repeated[Height][12]{};
    unsigned char corner[(taperEnd-taperStart)/strip][topEnd][strip]{};
    constexpr Gradient(){
        for(int y=0;y<Height;y++){
            if(y>=topEnd&&y<bottomStart)continue;
            int alpha=rowAlpha(y);
            for(int x=0;x<12;x++)repeated[y][x]=weight(alpha,x,y);
            if(y>=topEnd)continue;
            for(int x=taperStart;x<taperEnd;x++)
                corner[(x-taperStart)/strip][y][x%strip]=weight(alpha*taper(x)/255,x,y);
        }
    }
};
constexpr Gradient gradient;
// Expand RGB565 to three channels with five guard bits. The Navy colour is
// constant; moving its contribution outside the multiply removes a multiply
// and preserves the exact integer rounding of over().
static inline Pixel shade(Pixel p,unsigned keep){
    constexpr unsigned mask=0x07e0f81fu, ink=(navy*0x10001u)&mask;
    unsigned source=(unsigned(p)*0x10001u)&mask;
    unsigned v=(((source-ink)*keep+(ink<<5))>>5)&mask;
    return Pixel(v|(v>>16));
}
// ESP32-S3 only. ee.vld/vst.128 align down. Fall back on all other buffers.
// Layout: 20 pixels/row. A 40-pixel pair of rows is 5 aligned chunks.
// Each 8-lane coefficient vector matches the exact RGB565 dither taps.
#if (defined(__XTENSA__) && defined(CONFIG_IDF_TARGET_ESP32S3)) || defined(PANEL_PIE_VERIFY)
namespace panel_pie {
using V=unsigned short;
// Exact eight-lane weights as a base and a shared residual vector. All
// lanes in the two-row, 20-column layout are within two of their minimum.
struct alignas(16) Hot {
    alignas(16) V lanes[144][8]{};
    alignas(16) V levels[40]{};
    alignas(16) V bottom[2][(weatherFooter-bottomStart)*strip/8]{};
};
constexpr int numTop=(taperEnd-taperStart)/strip+2;
constexpr int topCount=180*strip/8;
struct alignas(16) Taps{
    Hot hot;
    V top[numTop][topCount]{};
    V fade[2][4][8][5][3]{};
    V rows[Height]{};
    constexpr Taps(){
        unsigned char dict[6561]={};
        unsigned count=0;
        for(int i=0;i<=32;i++)hot.levels[i]=i;
        for(int g=0;g<numTop+2;++g){
            bool lower=g>=numTop;
            int x0=lower?(g-numTop)*strip:g<2?g*strip:taperStart+(g-2)*strip;
            const int n=lower?(weatherFooter-bottomStart)*strip/8:topCount;
            for(int j=0;j<n;j++){
                unsigned base=32,hash=0,t[8]={};
                for(int i=0;i<8;i++){
                    int x=x0+(8*j+i)%strip, y=(lower?bottomStart:0)+(8*j+i)/strip;
                    int a=lower?rowAlpha(y):y>=topEnd?0:rowAlpha(y)*taper(x)/255;
                    t[i]=weight(a,x,y);
                    if(t[i]<base)base=t[i];
                }
                for(int i=0;i<8;i++){
                    // Out-of-range data here must fail during constant evaluation.
                    if(t[i]-base>2)__builtin_trap();
                    hash=3*hash+t[i]-base;
                }
                if(!dict[hash]){
                    unsigned idx=++count;
                    dict[hash]=idx;
                    for(int i=0;i<8;i++)hot.lanes[idx][i]=t[i]-base;
                }
                V code=V((unsigned(dict[hash])<<8)|(base<<1));
                if(lower)hot.bottom[g-numTop][j]=code;
                else top[g][j]=code;
            }
        }
        // Uniform regions need three distinct patterns for a pair of
        // 20-pixel rows (A A B C C). Integer steps are -1..3 between
        // adjacent rows, including every intermediate panel opacity.
        for(int y=0;y<Height;y++)rows[y]=y>=topEnd&&y<bottomStart?0:rowAlpha(y);
        for(int g=0;g<2;g++)for(int p=0;p<4;p++)
            for(int r=0;r<8;r++)for(int delta=-1;delta<=3;delta++)
                for(int j=0;j<3;j++){
                    // Encode at 8+r to avoid a negative second-row alpha.
                    int x0=4*g,y0=2*p;
                    unsigned base=32,hash=0,t[8]={};
                    for(int i=0;i<8;i++){
                        int x=x0+(16*j+i)%strip, y=y0+(16*j+i)/strip;
                        t[i]=weight(8+r+(y==y0?0:delta),x,y);
                        if(t[i]<base)base=t[i];
                    }
                    for(int i=0;i<8;i++)hash=hash*3+t[i]-base;
                    if(!dict[hash])__builtin_trap();
                    fade[g][p][r][delta+1][j]=V((unsigned(dict[hash])<<8)|((base+1)<<1));
                }
    }
};
constexpr Taps taps;
static const Hot* cached=&taps.hot;
static const V (*lower)[(weatherFooter-bottomStart)*strip/8]=taps.hot.bottom;
alignas(16) static V levels[40];
alignas(16) static constexpr Pixel mask[]={0xf81f,0x07e0,96,2,30,0,0,0};
#ifdef __XTENSA__
__attribute__((section(".iram1.panelwash")))
#endif
static void __attribute__((noinline)) run(Pixel* dst,const V* keep,int groups){
#ifdef __XTENSA__
    // q0 = input/output, q1 = weight, q2..3 = RB/G masks,
    // q4..6 = 96, 2, 30. q7 = repeated base, then green.
    unsigned saved,address,word;
    const Pixel *constants=mask;
    asm volatile(
        "rsr.sar %[saved]\n"
        "ssai 5\n"
        "ee.vldbc.16 q2,%[constants]\n"
        "addi %[constants],%[constants],2\n"
        "ee.vldbc.16 q3,%[constants]\n"
        "addi %[constants],%[constants],2\n"
        "ee.vldbc.16 q4,%[constants]\n"
        "addi %[constants],%[constants],2\n"
        "ee.vldbc.16 q5,%[constants]\n"
        "addi %[constants],%[constants],2\n"
        "ee.vldbc.16 q6,%[constants]\n"
        "loop %[n],1f\n"
        "l16ui %[word],%[wt],0\n"
        "ee.vld.128.ip q0,%[dst],0\n"
        "extui %[addr],%[word],7,9\n"
        "addi %[wt],%[wt],2\n"
        "addx8 %[addr],%[addr],%[vectors]\n"
        "extui %[word],%[word],0,8\n"
        "ee.vld.128.ip q1,%[addr],0\n"
        "add %[word],%[word],%[levels]\n"
        "ee.vldbc.16 q7,%[word]\n"
        "ee.vadds.s16 q1,q1,q7\n"
        "ee.andq q7,q0,q3\n"
        "ee.andq q0,q0,q2\n"
        "ee.vsubs.s16 q7,q7,q4\n"
        "ee.vadds.s16 q0,q0,q6\n"
        "ee.vmul.s16 q7,q7,q1\n"
        "ee.vmul.u16 q0,q0,q1\n"
        "ee.vadds.s16 q7,q7,q4\n"
        "ee.vadds.s16 q0,q0,q5\n"
        "ee.andq q7,q7,q3\n"
        "ee.vsubs.s16 q0,q0,q1\n"
        "ee.andq q0,q0,q2\n"
        "ee.orq q0,q0,q7\n"
        "ee.vst.128.ip q0,%[dst],16\n"
        "1:\n"
        "wsr.sar %[saved]\n"
        : [dst] "+&a"(dst),[wt] "+&a"(keep),[saved] "=&a"(saved),
          [constants] "+&a"(constants),[addr] "=&a"(address),[word] "=&a"(word)
        : [n] "a"(groups),[vectors] "a"(cached->lanes),[levels] "a"(levels)
        : "memory");
#else
    for(int i=0;i<groups*8;i++){
        const V code=keep[i/8];
        const int p=dst[i],k=cached->lanes[code>>8][i&7]+levels[(code&255)>>1];
        int green=(((p&0x07e0)-96)*k>>5)+96;
        int rb=((((p&0xf81f)+30)*k>>5)+2-k)&0xf81f;
        dst[i]=(green&0x07e0)|rb;
    }
#endif
}
static bool match(){
    memcpy(levels,taps.hot.levels,sizeof levels);
    alignas(16) Pixel p[32];
    for(int n=0;n<4;n++){
        for(int i=0;i<32;i++)p[i]=Pixel((i+n*19)*11657u);
        const V* codes=n<2?taps.top[9]+53*n:cached->bottom[n-2]+201;
        run(p,codes,4);
        for(int i=0;i<32;i++){
            V code=codes[i/8];
            unsigned w=taps.hot.lanes[code>>8][i&7]+((code&255)>>1);
            if(p[i]!=shade(Pixel((i+n*19)*11657u),w))return false;
        }
    }
    return true;
}
static bool ready=false;
#ifdef ESP_PLATFORM
static void prepare(){
    const auto freeBytes=heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    if(freeBytes>=35000){
        Hot* data=static_cast<Hot*>(heap_caps_aligned_alloc(16,sizeof(Hot),
                 MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
        if(data){
            memcpy(data,&taps.hot,sizeof(Hot));
            cached=data;lower=data->bottom;
            return;
        }
    }
    // With the network active reserve at least 24 KiB for other tasks.
    // A smaller cache still covers the two frequently reused lower strips.
    if(freeBytes>=24*1024+sizeof(taps.hot.bottom)){
        void* data=heap_caps_aligned_alloc(16,sizeof(taps.hot.bottom),MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
        if(data){
            memcpy(data,taps.hot.bottom,sizeof(taps.hot.bottom));
            lower=static_cast<decltype(lower)>(data);
        }
    }
}
#endif
template<int begin,int end,int factor>
static void fadedRows(Pixel* dst,int first,int opacity){
    static_assert(!(begin&1) && !(end&1));
    const int group=(first/strip)&1;
    for(int y=begin;y<end;){
        alignas(16) V codes[80];
        int used=0;
        for(;y<end&&used<80;y+=2){
            const int a=taps.rows[y]*(factor*opacity)/65025;
            const int b=taps.rows[y+1]*(factor*opacity)/65025;
            const V* w=taps.fade[group][(y&7)/2][a&7][1+b-a];
            const int bias=2*(a>>3);
            codes[used]=codes[used+1]=w[0]-bias;
            codes[used+2]=w[1]-bias;
            codes[used+3]=codes[used+4]=w[2]-bias;
            used+=5;
        }
        run(dst,codes,used);
        dst+=used*8;
    }
}
static void wash(Pixel* dst,int first){
    int group=(first/strip)&1;
    if(first<taperEnd){
        int top=first<taperStart?group:2+(first-taperStart)/strip;
        run(dst,taps.top[top],topCount);
    }
    run(dst+bottomStart*strip,lower[group],(weatherFooter-bottomStart)*strip/8);
}
}
#define PANEL_PIE 1
#endif


static inline void four(Pixel* p,const unsigned char* w){
    p[0]=shade(p[0],w[0]);p[1]=shade(p[1],w[1]);
    p[2]=shade(p[2],w[2]);p[3]=shade(p[3],w[3]);
}
static void uniformRows(Pixel* p,int first,int begin,int end,int opacity){
    for(int y=begin;y<end;y++,p+=strip){
        const unsigned char* taps=gradient.repeated[y]+(first&4);
        unsigned char faded[8];
        if(opacity!=255){
            const int a=rowAlpha(y)*opacity/255;
            for(int i=0;i<8;++i)faded[i]=weight(a,first+i,y);
            taps=faded;
        }
        four(p,taps);four(p+4,taps+4);four(p+8,taps);
        four(p+12,taps+4);four(p+16,taps);
    }
}
static void washStrip(Pixel* p,int first,int opacity){
#ifdef PANEL_PIE
    if(panel_pie::ready && opacity==255 && !(reinterpret_cast<unsigned long long>(p)&15)){
        panel_pie::wash(p,first);
        return;
    }
#endif
#ifdef PANEL_PIE
    const bool fadePie=panel_pie::ready && opacity!=255 && !(reinterpret_cast<unsigned long long>(p)&15);
    if(fadePie&&first<taperStart)panel_pie::fadedRows<0,180,255>(p,first,opacity);
    else if(fadePie&&first>=360)panel_pie::fadedRows<0,180,57>(p,first,opacity);
    else
#endif
    if(first<taperStart)uniformRows(p,first,0,topEnd,opacity);
    else if(first<taperEnd){
        const auto* rows=gradient.corner[(first-taperStart)/strip];
        if(opacity==255){
            for(int y=0;y<topEnd;++y){
                Pixel* dst=p+y*strip;
                for(int k=0;k<strip;k+=4)four(dst+k,rows[y]+k);
            }
        }else{
            for(int y=0;y<topEnd;++y){
                int alpha=rowAlpha(y)*opacity;
                Pixel* dst=p+y*strip;
                for(int k=0;k<strip;k++){
                    int x=first+k;
                    dst[k]=shade(dst[k],weight(alpha*taper(x)/65025,x,y));
                }
            }
        }
    }
#ifdef PANEL_PIE
    if(fadePie)panel_pie::fadedRows<bottomStart,Height,255>(p+bottomStart*strip,first,opacity);
    else
#endif
    uniformRows(p+bottomStart*strip,first,bottomStart,opacity==255?weatherFooter:Height,opacity);
}
void washGeneric(Canvas& c){
    int first=c.left,width=c.stride;
    Pixel* pixels=c.p;
    // Keep the summit in full light, with a localized wash under the clock.
    for(int y=0;y<px(119);y++){
        const int f=topEnd-y;
        for(int x=first;x<first+width;++x){
            int horizontal=taper(x);
            auto &v=pixels[y*width+x-first];
            v=over(v,navy,(172*f/topEnd)*horizontal*c.opacity/65025,(x*5+y*3+(x^y)*2)&7);
        }
    }
    // A smooth lower gradient supports text even over a sunlit cloud.
    for(int y=bottomStart;y<(c.opacity==255?weatherFooter:Height);y++)
        c.rect(first,y,width,1,navy,rowAlpha(y));
}
void labels(Canvas& c,const Panel& info){
    Text clock,date;
    if(info.sync==Sync::Waiting){clock.append("--:--");date.append("等待校时");}
    else{clock.time(info.second/60);calendar(info.day,date);}
    c.text(clock.buf,0,px(19),px(55));
    c.text(date.buf,2,px(22),px(76));
    batteryLabel(c,info);

    const Weather& w=info.weather;
    c.icon(7,20,228,gold);
    int cityEnd=c.text(w.city[0]?w.city:"杭州",2,px(38),px(227));
    if(w.fallback && cityEnd<=px(240))c.text("默认城市",3,cityEnd+px(7),px(227),muted);
    if(w.feed!=Feed::Missing){
        int icon=w.icon>=0&&w.icon<12?w.icon:7;
        if(icon==0&&(w.daylight==0||(w.daylight<0&&info.sync!=Sync::Waiting&&
                                     (info.second<21600||info.second>=68400))))icon=6;
        // Atlas IDs 7,8,9 are reserved for location, wind and humidity.
        static constexpr int glyph[]={0,1,2,3,4,5,6,-1,10,11,12,5};
        static constexpr const char* names[]={"晴","多云","阴","雨","雪","雨夹雪","晴","","雾","雷雨","冰雹","冻雨"};
        if(glyph[icon]>=0)c.icon(glyph[icon],17,269,icon<2?gold:white);
        Text temp;temp.num(w.temp).append("°");
        int end=c.text(temp.buf,1,px(glyph[icon]>=0?58:20),px(262));
        c.text(names[icon],2,end+px(5),px(261));
        static constexpr const char* dirs[]={"北","东北","东","东南","南","西南","西","西北"};
        Text wind,rh;
        if(w.wind10==0)wind.append("0.0 m/s");
        else if(w.wind10>0)wind.append(dirs[w.dir&7]).append("风 ").num(w.wind10/10).append(".").num(w.wind10%10).append(" m/s");
        else wind.append("-- m/s");
        rh.append("湿度  ");
        if(w.humidity>=0)rh.num(w.humidity);else rh.append("--");
        rh.append("%");
        c.icon(8,190,244,muted);c.right(wind.buf,299,243);
        c.icon(9,190,265,muted);c.right(rh.buf,299,263);
    }else{
        c.text(w.connected?"暂无天气":"下拉配网查看天气",2,px(22),px(254));
    }
    Text origin;
    if(w.feed==Feed::Demo)origin.append("演示天气");
    else{
        origin.append(w.meteo?"Open-Meteo":"Windy");
        if(w.feed!=Feed::Missing&&w.issued>=0&&w.issued<1440)origin.append("  ").time(w.issued);
        if(w.feed==Feed::Trial)origin.append("  测试");
    }
    int end=c.text(origin.buf,3,px(22),px(295),w.feed==Feed::Demo||w.feed==Feed::Trial?gold:muted);
    if(w.feed==Feed::Cached)c.text("缓存",3,end+px(6),px(295),gold);
    const char* sync="本机时间";
    if(info.sync==Sync::Online)sync="已联网校时";
    if(info.sync==Sync::Waiting)sync=w.connected?"已联网":"等待联网";
    if(info.sync==Sync::Hold&&!w.connected)sync="离线时间";
    c.right(sync,299,295,muted);
}
}
void preparePanel(const Panel& data){
    if(captions.matches(data))return;
    if(!captions.attempted){
#ifdef PANEL_PIE
        panel_pie::ready=panel_pie::match();
#ifdef ESP_PLATFORM
        if(panel_pie::ready)panel_pie::prepare();
        ESP_LOGI("gongga","PIE panel self-test=%d gradient_sram=%d",panel_pie::ready,panel_pie::lower!=panel_pie::taps.hot.bottom);
#endif
#endif
#ifdef ESP_PLATFORM
        captions.dots=static_cast<unsigned*>(heap_caps_malloc(
            strips*maxDots*sizeof(unsigned),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
        if(captions.dots)
            captions.small=static_cast<unsigned short*>(heap_caps_malloc(
               strips*CaptionCache::maxWords*sizeof(unsigned short),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
#else
        static unsigned storage[strips*maxDots];
        captions.dots=storage;
        static unsigned short compact[strips*CaptionCache::maxWords];
        captions.small=compact;
#endif
        captions.prepareInks();
        captions.attempted=true;
    }
    captions.key=data;
    if(!captions.dots)return;
    for(auto& n:captions.sizes)n=0;
    captions.ready=true;
    Canvas c{nullptr,0,Width,255,&captions};
    labels(c,data);
    captions.compact();
}
void paintPanel(Pixel* pixels,int first,int width,const Panel& info,int alpha){
    if(!pixels||alpha<=0||first<0||first>=Width||width<1||width>Width-first)return;
    Canvas c{pixels,first,width,alpha>255?255:alpha};
    const bool regular=width==strip&&first%strip==0;
    if(regular)washStrip(pixels,first,c.opacity);
    else washGeneric(c);
    if(c.opacity==255){
        for(int k=weatherFooter*width;k<Height*width;++k)pixels[k]=navy;
    }
    c.rect(px(22),px(274),px(277),1,muted,75);
    if(regular&&captions.ready&&captions.matches(info))
        captions.draw(pixels,first/strip,c.opacity);
    else labels(c,info);
    // Keep the clock and its gradient behind the fixed metal lip.
    paintGlass(pixels,first,width);
}
}
