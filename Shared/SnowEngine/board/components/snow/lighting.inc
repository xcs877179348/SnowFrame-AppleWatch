#include "rose.inc"
// Extra Meili visibility samples are four bits per swatch. Reconstruct the
// two active endpoints only at a key change. TF reads never occur here.
static inline Pixel exposed(Pixel p,int delta){
    // Ease the positive correction near white to retain illuminated snow ribs.
    if(delta>0){
        int headroom=255-int((p>>5)&63)*4;
        if(headroom<144)delta=(delta*headroom+72)/144;
    }
    int r=(p>>11)+((delta+4)>>3);
    int g=((p>>5)&63)+((delta*7+16)>>5);
    int b=(p&31)+((delta*5+32)>>6);
    auto sat31=[](int x){return x<0?0:x>31?31:x;};
    return Pixel((sat31(r)<<11)|((g<0?0:g>63?63:g)<<5)|sat31(b));
}
static inline int keyId(int i){
    if(i==15)return 0;
    if(i>=2&&i<=4)return i-1;
    if(i>=5&&i<=11)return 4+(i-5)*3;
    return 23+i;
}
static Pixel meiliKey(int id,int band,unsigned k){
    int start=id>=23?id-23:id==0?15:id<=3?id+1:5+(id-4)/3;
    const Pixel* src=sceneKeys+(start?17*band+start:0)*wideSwatches;
    Pixel p=src[k];
    if(id>=23)return p;
    const unsigned pos=(band*23+id)*(wideSwatches/2)+(k>>1);
    const unsigned correction=(directData[pos]>>((k&1)*4))&15;
    if(id<4){
        // Lower windward snow gets pale gold, the top keeps its red cap.
        constexpr Pixel gold[]={0xf651,0xff14,0xff35,0xff76};
        return blend(p,gold[id],correction*2);
    }
    const int f=(id-4)%3;
    if(f)p=blend(p,src[k+wideSwatches],f==1?11:21);
    return exposed(p,stepEV[correction]);
}
// Each Namcha key is sampled from the same ground hit as every other key.
static Pixel sampleKey(int id,int band,unsigned k){
    if(isMeili)return meiliKey(id,band,k);
    return sceneKeys[(id?17*band+id:0)*wideSwatches+k];
}
static Pixel* endpoint(int id,int season,int avoid){
    static int saved[2]={-1,-1};
    const int group=season*64+(isMeili?1000000:0);
    const int tag=group+id;
    if(saved[0]==tag)return lightFrames;
    if(saved[1]==tag)return lightFrames+wideSwatches;
    int slot=saved[0]==group+avoid?1:0;
    Pixel* out=lightFrames+slot*wideSwatches;
    int band=season/32,w=season%32;
    for(unsigned i=0;i<wideSwatches;++i){
        Pixel c=sampleKey(id,band,i);
        if(w)c=blend(c,sampleKey(id,band+1,i),w);
        out[i]=c;
    }
    saved[slot]=tag;
    return out;
}
// Eight extra temporal phases; stagger the RGB565 rounding over independent
// swatches, using a stable spatial pattern instead of noise on every frame.
static inline Pixel tween(Pixel a,Pixel b,unsigned t,unsigned k){
    return blend(a,b,(t+((k*2654435761u)>>29))>>3);
}
// The deep night key is shared across seasons. Its two unused seasonal
// rows store 10-color night trajectories and a (base, group + light) remap.
// Resolve each pair once per change of exposure or lamp level, never per pixel.
static_assert(10*namchaLampColors+2*namchaLampPairs<=2*wideSwatches);
static_assert(namchaLampGroups==7 && namchaLampColors<=512);
struct LampLevels {
    unsigned short level[namchaLampGroups];
    void set(int second){
        // Beijing time, shared by RTC and demo. Six groups of houses begin
        // fading at 24 minute intervals. Only path lights remain after 04:00.
        // Reset at noon while both terrain keys have no artificial light.
        for(int g=0;g<7;g++){
            const int begin=g?(g-1)*24*60:(6*60+45)*60;
            const int end=begin+(g?120:50)*60;
            level[g]=second>=12*3600||second<=begin ? 256 :
                     second>=end ? 0 :
                     unsigned(256*ramp(0,float(end-begin),float(end-second))+.5f);
        }
    }
    bool same(const LampLevels& other)const{
        for(unsigned g=0;g<namchaLampGroups;g++)
            if(level[g]!=other.level[g])return false;
        return true;
    }
};
static inline const Pixel* nightRecord(unsigned index){
    return sceneKeys+17*wideSwatches+index+(index<wideSwatches?0:16*wideSwatches);
}
static inline Pixel lampAt(unsigned id,int season,unsigned k){
    unsigned step=(id==1?1u:id==15?4u:7u)+season/32;
    auto p=nightRecord(10*k+(id?step:0u));
    return (id&&season%32)?blend(p[0],p[1],season%32):p[0];
}
static void updateLamps(int left,int right,unsigned mix,int season,unsigned rose,
                        const Pixel* from,const Pixel* to,const LampLevels& gains){
    if constexpr(!namchaLampPairs)return;
    constexpr unsigned pairOffset=10*namchaLampColors;
    constexpr unsigned count=namchaLampColors?namchaLampColors:1;
    // Wide and close never access these extra palette slots.
    static Pixel a[count],b[count],r[count];
    const bool L=left==0||left==1||left==15;
    const bool R=right==0||right==1||right==15;
    if(L||R||rose){
        for(unsigned i=0;i<namchaLampColors;i++){
            if(L)a[i]=lampAt(left,season,i);
            if(R)b[i]=lampAt(right,season,i);
            if(rose)r[i]=lampAt(16,season,i);
        }
    }
    for(unsigned i=0;i<namchaLampPairs;i++){
        const auto* pair=nightRecord(pairOffset+2*i);
        const unsigned base=pair[0],lamp=pair[1]&511u,group=pair[1]>>9;
        if(group>=namchaLampGroups||lamp>=namchaLampColors||!gains.level[group]||(!L&&!R&&!rose)){
            color[wideSwatches+i]=color[base];
            continue;
        }
        const Pixel lit=tween(L?a[lamp]:from[base],R?b[lamp]:to[base],mix,base);
        // Apply dimming last so the pre-sunrise rose key cannot relight a
        // house. Its unlit color follows the exact same terrain interpolation.
        const Pixel full=rose?tween(lit,r[lamp],rose,base+113u):lit;
        color[wideSwatches+i]=tween(color[base],full,gains.level[group],base);
    }
}
void prepareLight(int day,int second){
    if(date==day && stamp==second)return;
    if(!indices)startImages();
    date=day;stamp=second;
    const Sun s=sunAt(day,second);
    const auto p=atmosphere(s);
    const unsigned skyMix=(p.weight+4)>>3;
    const unsigned rose=dawnRose(day,second);
    // The new pulse is independent of the sky and directional key caches.
    static int oldRose=-1;
    const bool roseChanged=int(rose)!=oldRose;
    oldRose=int(rose);
    const bool continuous=isNamcha||isMeili||animateSun||rose;
    const int skyKey=(continuous?131072:0)+(isNamcha?65536:isMeili?262144:distant?32768:0)+((p.from*8+p.to)*257)+(continuous?p.weight:int(skyMix));
    static int lastSky=-1;
    if(roseChanged||lastSky!=skyKey){
        const int stride=distant?320:272;
        for(int j=0;j<stride;j++){
            Pixel x=sceneDaily[p.from*stride+j],y=sceneDaily[p.to*stride+j];
            Pixel v=continuous?tween(x,y,p.weight,j):blend(x,y,skyMix);
            if(rose){
                // Keep high sky blue-violet and add a much fainter reflection
                // to the clouds. No tint is applied to the bezel or the UI.
                const int horizon=distant?249:160;
                if(j<horizon){
                    const Pixel tint=blend(0x9311,0xfc11,unsigned(j*32/horizon));
                    v=tween(v,tint,(rose*13)>>5,j);
                }else if(j>=256){
                    v=tween(v,0xf4d4,rose>>2,j);
                }
            }
            skyLight[j]=v;
        }
        wallHaze=blend(railLight[p.from],railLight[p.to],skyMix);
        starCoverage=p.from==0?32-skyMix:0;
#ifndef SNOWFRAME_REFERENCE_STARS
        // Only keys 0, 1 and 7 bake fixed stars into the old close sky.
        nightSky::daylight=p.from!=0 && p.from!=1 && p.from!=7;
#endif

        lastSky=skyKey;
    }

    // Close uses diffuse key 16. Wide is a west view whose key 2
    // is already diffuse at the eastern horizon. The old southwest
    // camera sees some sunlit faces in the morning too. Interpolate to
    // the appropriate direct exposure only after the local horizon clears.
    const bool pm=s.hour>0;
    const float el=float(s.el);
    int a=0,b=0;
    float mix=0;
    unsigned season=0;
    if(el>-10){
        // At fixed elevation cos(azimuth) is affine in sin(declination).
        // Use the actual season anchors (22 Dec, 23 Mar, 21 Jun). The middle
        // exposure is several days past the equinox. No daily event scans.
        const double sinLat=sd(lat),cosLat=cd(lat);
        const double dec=sinLat*sd(s.el)+cosLat*cd(s.el)*cd(s.az);
        const double winter=-.39777,spring=.01634,summer=.39774;
        const float phase=dec<spring ? sat(float((dec-winter)/(spring-winter)))
                                    : 1+sat(float((dec-spring)/(summer-spring)));
        // Suosong is a single spring exposure sequence. Its morning keys
        // contain blue backlighting, not the other peaks' warm sunrise.
        season=isNamcha?32u:unsigned(phase*32+.5f);

        if(isNamcha && el<0){
            // Key 1/15 provides diffuse sky light on the east/west horizon.
            // Keep shadowed terrain neutral through the pause after the pink
            // pulse, until the first direct ray clears the local mountain rim.
            if(el < -4.5f){
                b=pm?15:1;
                mix=ramp(-10,-4.5f,el);
            }else{
                const float contact=float(ridge(s.az)-.507);
                a=pm?15:1; b=pm?14:2;
                mix=ramp(contact,0,el);
            }
        }else if(el < -4.5f){
            b=1;
            mix=ramp(-10,-4.5f,el);
        }else if(el<0){
            const float contact=distant&&!pm?0.f:float(ridge(s.az)-.507);
            if(el<=contact){
                a=1;b=distant?2:16;
                mix=ramp(-4.5f,contact,el);
            }else if(isMeili && !pm){
                // Spare key 15 is first rim light. Spread across the upper
                // east wall only after contact, leaving the RTC untouched.
                const float t=sat((el-contact)/(-contact));
                if(t<.43f){a=16;b=15;mix=ramp(0,.43f,t);}
                else{a=15;b=2;mix=ramp(.43f,1,t);}
            }else{
                a=distant?2:16;b=pm?14:2;
                mix=ramp(contact,0,el);
            }
        }else{
            // Key 7 lies halfway in time from 20 degrees to solar noon.
            // Solve the hour angle analytically, avoiding repeated bisection.
            if(el>=20){
                const double h=(sd(20)-sinLat*dec)/(cosLat*__builtin_sqrt(1-dec*dec));
                const double span=fatan2(__builtin_sqrt(1-h*h),h)/rad;
                const float offset=2*sat(float(1-__builtin_fabs(s.hour)/span));
                a=offset>=1?7:6;
                mix=offset-(a-6);
            }else{
                constexpr float level[]={0,1.5f,4,9,20};
                int i=0;
                while(i<3 && el>=level[i+1])++i;
                a=i+2;
                mix=(el-level[i])/(level[i+1]-level[i]);
            }
            b=a+1;
            if(pm){a=16-a;b=16-b;}
        }
    }

    static int lastKey=-1;
    if(roseChanged)lastKey=-1;
    const auto* roseId=isMeili?meiliRoseId:distant?wideRoseId:nearRoseId;
    const auto* rosePalette=isMeili?meiliRose:distant?wideRose:nearRose;
    auto diffuse=[=](Pixel base,unsigned j){
        return tween(base,rosePalette[roseId[j]],rose,j+113u);
    };
    if(isMeili){

        int left=keyId(a),right=keyId(b);
        if(a>=5 && a<=11 && b>=5 && b<=11 && a!=b){
            const int dir=right>left?1:-1;
            const float position=3*mix;
            const int i=position>=2?2:int(position);
            left+=dir*i;right=left+dir;mix=position-i;
        }
        const unsigned f=unsigned(256*sat(mix)+.5f);
        if(f==256)left=right;
        if(!f)right=left;
        const int id=500000000+(((left*40+right)*257+int(f))*65)+int(season);
        if(lastKey==id)return;
        lastKey=id;
        const Pixel* from=endpoint(left,season,right);
        const Pixel* to=endpoint(right,season,left);
        if(rose){
            for(unsigned j=0;j<wideSwatches;j++)color[j]=diffuse(tween(from[j],to[j],f,j),j);
        }else{
            for(unsigned j=0;j<wideSwatches;j++)color[j]=tween(from[j],to[j],f,j);
        }
        return;
    }
    if(isNamcha){

        int left=a,right=b;
        const unsigned f=unsigned(256*sat(mix)+.5f);
        if(f==256)left=right;
        if(!f)right=left;
        const int id=20000000+(((left*40+right)*257+int(f))*65)+int(season);
        // Key 0 spans both sides of midnight. The lamp clock keeps advancing
        // independently of this fixed terrain key, including backward seeks.
        static LampLevels previous{};
        LampLevels gains;
        gains.set(second);
        const bool cached=lastKey==id;
        if(cached&&gains.same(previous))return;
        lastKey=id;
        previous=gains;
        const Pixel* from=endpoint(left,season,right);
        const Pixel* to=endpoint(right,season,left);
        if(!cached&&rose){
            const int band=season/32;
            const unsigned w=season%32;
            for(unsigned j=0;j<wideSwatches;j++){
                Pixel light=sampleKey(16,band,j);
                if(w)light=blend(light,sampleKey(16,band+1,j),w);
                color[j]=tween(tween(from[j],to[j],f,j),light,rose,j+113u);
            }
        }else if(!cached){
            for(unsigned j=0;j<wideSwatches;j++)color[j]=tween(from[j],to[j],f,j);
        }
        updateLamps(left,right,f,season,rose,from,to,gains);
        return;
    }
    // Canonicalize endpoints before caching, so stationary light costs no
    // 6144-entry palette rebuild even when the RTC timestamp has advanced.
    const unsigned phases=continuous?256:32;
    unsigned v=unsigned(mix*phases+.5f);
    if(v==phases){a=b;v=0;}
    if(!v)b=a;
    if(a==0 && b==0)season=0;
    const int key=(continuous?10000000:0)+(distant?5000000:0)+(((a*17+b)*257+int(v))*65)+int(season);
    if(lastKey==key)return;
    const unsigned band=season/32,w=season%32;
    // Keep the same deep-night plate even just before the first twilight step.
    auto plate=[band](int i){return sceneKeys+(i?17*band+i:0)*swatches;};
    const auto* left=plate(a);
    const auto* right=plate(b);
    if(!w){
        for(unsigned k=0;k<swatches;k++)
            {
                Pixel base=continuous?tween(left[k],right[k],v,k):(v?blend(left[k],right[k],v):left[k]);
                color[k]=rose?diffuse(base,k):base;
            }
    }else{
        const auto* leftNext=left+(a?17*swatches:0);
        const auto* rightNext=right+(b?17*swatches:0);
        for(unsigned k=0;k<swatches;k++){
            unsigned t=continuous?(v+((k*2654435761u)>>29))>>3:v;
            Pixel one=blend(left[k],right[k],t);
            Pixel two=blend(leftNext[k],rightNext[k],t);
            Pixel base=blend(one,two,w);
            color[k]=rose?diffuse(base,k):base;
        }
    }
    lastKey=key;
}
