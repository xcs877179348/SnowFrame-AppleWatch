#pragma once
#include "solar.h"
namespace gallery {
constexpr unsigned cycleMs=30000;
// One lap of the selected summit's local solar day. Spend more time around
// first and last light. Never touch the RTC, power deadlines or weather time.
inline int demoSecond(int day,unsigned elapsedMs){
    day=snow::lightDay(day);
    static int date=-1;
    static unsigned site=0;
    constexpr int at[]={0,420,2050,2470,3920,4300,6650,7930,9880,14000,18900,21100,22400,24800,27000,28500,30000};
    constexpr int size=sizeof(at)/sizeof(*at);
    static int sec[size];
    static float m[size];
    if(day!=date||site!=snow::siteIndex()){
        site=snow::siteIndex();date=day;
        const auto sun=snow::events(day);
        const int marks[]={sun.first-3100,sun.first-2260,sun.first-1040,sun.first-800,
            sun.first-110,sun.first,int(snow::crossing(day,false,0)+.5),sun.morning,
            sun.morning+2180,sun.noon,sun.evening-2180,sun.evening,int(snow::crossing(day,true,0)+.5),
            sun.last,sun.last+3100,86400,86400+sun.first-3100};
        for(int i=0;i<size;i++)sec[i]=marks[i];
        // Monotone cubic Hermite slopes, including the midnight wrap.
        float rate[size-1];
        for(int i=0;i<size-1;i++)rate[i]=float(sec[i+1]-sec[i])/(at[i+1]-at[i]);
        for(int i=0;i<size-1;i++){
            float a=rate[i?i-1:size-2],b=rate[i];
            m[i]=2*a*b/(a+b);
        }
        m[size-1]=m[0];
    }
    int t=elapsedMs%cycleMs,i=0;
    while(t>=at[i+1])++i;
    float span=float(at[i+1]-at[i]),f=(t-at[i])/span;
    float offset=f*f*(3-2*f)*(sec[i+1]-sec[i])+
                 f*(1-f)*span*((1-f)*m[i]-f*m[i+1]);
    return (sec[i]+int(offset+.5f))%86400;
}
}
