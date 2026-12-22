#pragma once
#include "frame.h"
namespace snow {
enum class Feed:int { Demo, Forecast, Trial, Cached, Missing };
enum class Sync:int { Local, Online, Waiting, Hold };
struct Weather {
    Feed feed=Feed::Missing;
    int temp=0, humidity=-1, wind10=-1, dir=0, icon=7;
    int issued=-1; // local forecast validity minute
    bool meteo=true, connected=false, fallback=false;
    int daylight=-1; // 0 night, 1 day, -1 unknown
    char city[32]={}; // empty = Hangzhou, otherwise romanized automatic location
};
struct Panel {
    int day,second;Sync sync;Weather weather;
    int battery=-1; // Percent, -1 if absent or the gauge is unavailable.
    bool external=false; // Input power is present, even if not charging.
};
class Touch {
    bool active=false,moved=false,open=false;
    int x0=0,y0=0;
    unsigned down=0,changed=0,startPhase=0;
    // A reversible timeline, independent of IMU and display frame rates.
    // Store linear progress, so a second tap retraces exactly the same curve.
    unsigned phase(unsigned ms)const{
        const unsigned age=ms-changed;
        if(!open)return age>=startPhase?0:startPhase-age;
        if(age>=lifetime)return 0;
        if(age>=lifetime-timeoutFade)
            return (lifetime-age)*transition/timeoutFade;
        return age>=transition-startPhase?transition:startPhase+age;
    }
public:
    static constexpr unsigned lifetime=12000,transition=240,timeoutFade=360;
    bool showing(unsigned ms)const{return open&&ms-changed<lifetime-timeoutFade;}
    void toggle(unsigned ms){
        startPhase=phase(ms);
        open=!showing(ms);
        changed=ms;
    }
    // Retire completed animations so wrapping the millisecond counter
    // during a long uptime cannot resurrect an old overlay.
    void settle(unsigned ms){
        if(ms-changed>=(open?lifetime:startPhase)){open=false;startPhase=0;}
    }
    void cancel(){active=false;}
    void sample(bool pressed,int x,int y,unsigned ms){
        if(pressed&&!active){active=true;down=ms;x0=x;y0=y;moved=false;}
        if(pressed){
            const int dx=x-x0,dy=y-y0;
            if(dx*dx+dy*dy>(Width/40)*(Width/40))moved=true;
        }else if(active){
            active=false;
            if(!moved && ms-down<=450)toggle(ms);
        }
    }
    int alpha(unsigned ms)const{
        const unsigned p=phase(ms);
        constexpr unsigned cube=transition*transition*transition;
        static_assert(255ULL*cube+cube/2<=0xffffffffULL);
        return int((p*p*(3*transition-2*p)*255+cube/2)/cube);
    }
};
// Renderer only. Call once before dispatching the two strip producers and
// after both producers have finished the previous frame. No input is retained
// by reference. paintPanel also works without this call via the direct path.
void preparePanel(const Panel& data);
void paintPanel(Pixel* pixels,int first,int width,const Panel& data,int alpha);
}
