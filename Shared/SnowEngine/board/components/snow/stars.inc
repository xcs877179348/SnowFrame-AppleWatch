// All four cameras use the same simulated Suosong star field. Rotate once per
// new scene second before launching workers, behind every mountain and cloud.
namespace nightSky {
struct Star { short bx,by,bz,cx,cy,cz,sx,sy,sz; unsigned char flux,tone; };
#include "star_catalog.inc"
constexpr unsigned capacity=4*320;
static_assert(Width*Height <= (1<<18));
// Bits 0..7 are the sky gradient, 8..12 are the shadow. In the close view,
// bit 13 retains the original daylight lookup for old star-shaped texels.
constexpr Pixel closeDay=0x2000;
// In the wide camera bit 13 distinguishes a double shadow from a
// precombined sky/texture index. The undo word retains all 14 bits.
static inline unsigned shadow(unsigned v){
    return distant&&!(v&0x2000u)?0u:((v>>8)&31u);
}
static bool daylight=false;
static unsigned undo[capacity],used=0;
static Pixel result[capacity];
static constexpr Pixel tones[]={0xae5f,0xdf5f,0xff18,0xffdf};
static void tap(int x,int y,float a,unsigned tone){
    if(x<49||x>430||y<42||y>224||a<.5f||used>=capacity)return;
    unsigned pos=x*Height+y;
    Pixel old=backdrop[pos];
    if(old&0x8000)return;
    unsigned dim=shadow(old);
    unsigned amount=unsigned(a+.5f);
    if(amount>32)amount=32;
    Pixel p=blend(skyLight[old&255],tones[tone],amount);
    if(distant&&skyShade[pos])p=blend(p,0,skyShade[pos]);
    result[used]=dim?blend(p,0,dim):p;
    if(lit && lit->ready && y>=LitWindow::top)
        lit->air[LitWindow::at(x,y)]=result[used];
    undo[used]=(pos<<14)|old;
    backdrop[pos]=Pixel(0x8000|used++);
}
static void rotate(int second){
    if(!backdrop)return;
    while(used){
        unsigned item=undo[--used];
        const int pos=int(item>>14);
        backdrop[pos]=Pixel(item&0x3fff);
        if(lit && lit->ready && pos%Height>=LitWindow::top)
            lit->air[LitWindow::at(pos/Height,pos%Height)]=backdrop[item&0x3fff];
    }
    // Undo first. The table in the unused left margin now holds the exact
    // shaded sky for every gradient and contact shadow. Only rebuild if
    // that sky changes. Moving stars touch at most four entries per star.
    if(lit){
        if(animateSun)lit->ready=false;
        else if(!lit->ready || memcmp(lit->key,skyLight,sizeof(lit->key))){
            for(int x=LitWindow::first;x<=LitWindow::last;x++){
                const Pixel* in=backdrop+x*Height+LitWindow::top;
                auto* output=lit->air+LitWindow::at(x,LitWindow::top);
                for(int y=0;y<LitWindow::rows;y++)output[y]=backdrop[in[y]];
            }
            memcpy(lit->key,skyLight,sizeof(lit->key));
            lit->ready=true;
        }
    }
    if(!starCoverage)return;
    int t=(second%86400+86400)%86400;
    float angle=float((t<43200?t+86400:t)-75600)*float(15.04107*rad/3600.);
    float c=float(fsin(angle+90*rad)),s=float(fsin(angle));
    unsigned bin=unsigned(t)/1200;
    for(unsigned i=offsets[bin];i<offsets[bin+1];++i){
        const auto& q=points[selection[i]];
        float z=q.bz+c*q.cz+s*q.sz;
        if(z<=25000)continue;
        float scale=focal/z;
        float x=239.5f+scale*(q.bx+c*q.cx+s*q.sx);
        float y=centerY-.5f-scale*(q.by+c*q.cy+s*q.sy);
        if(x<48||x>431||y<41||y>225)continue;
        int ix=int(x),iy=int(y);
        float dx=x-ix,dy=y-iy;
        float a=starCoverage*(q.flux*(1.f/255.f));
        tap(ix,iy,a*(1-dx)*(1-dy),q.tone);
        tap(ix+1,iy,a*dx*(1-dy),q.tone);
        tap(ix,iy+1,a*(1-dx)*dy,q.tone);
        tap(ix+1,iy+1,a*dx*dy,q.tone);
    }
}
}
