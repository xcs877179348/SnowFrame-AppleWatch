#pragma once
#include "horizon.h"
#include "namcha_horizon.h"
#include "meili_horizon.h"
#ifdef __wasm__
extern "C" {
__attribute__((import_module("env"),import_name("sin"))) double fsin(double);
__attribute__((import_module("env"),import_name("atan2"))) double fatan2(double,double);
}
#else
#include <math.h>
inline double fsin(double x){return sin(x);}
inline double fatan2(double y,double x){return atan2(y,x);}
#endif
namespace snow {
// day = Gregorian date in China, expressed as days since 1970-01-01.
// Azimuth clockwise from geographic north. Declination and equation of time
// use NOAA/Meeus equations evaluated at the UTC instant, not a fixed ordinal day.
constexpr double rad=.017453292519943295;
inline bool isNamcha=false,isMeili=false;
inline unsigned siteIndex(){return isNamcha?2:isMeili?1:0;}
// Only the pictured Namcha day is fixed. Do not change the device calendar,
// panel date, forecast time, or the solar calculations for other peaks.
constexpr int namchaSpringDay=20900; // 2027-03-23, the Suosong Lights spring bake
inline int lightDay(int calendarDay){return isNamcha?namchaSpringDay:calendarDay;}
inline bool animateSun=false;
inline double lat=29.59521,lon=101.87889;
// Set only from the render owner, with both workers drained.
inline void setSite(bool namcha,bool meili=false){
    isMeili=meili;
    isNamcha=namcha;
    lat=namcha?29.630833333:meili?28.438333333333333:29.59521;
    lon=namcha?95.058611111:meili?98.6825:101.87889;
}
constexpr int defaultDay=20802; // 2026-12-15
constexpr int demoSecond=17*3600+33*60; // local alpenglow, before RTC or SNTP is valid
inline double sd(double x){return fsin(x*rad);}
inline double cd(double x){return sd(x+90);}
struct Sun { double az,el,hour; };
inline Sun sunAt(int day,double sec){
    const double t=(day-10957.5+sec/86400.-8./24)/36525.;
    double l=280.46646+t*(36000.76983+.0003032*t);
    double m=357.52911+t*(35999.05029-.0001537*t);
    double e=.016708634-t*(.000042037+.0000001267*t);
    double c=sd(m)*(1.914602-t*(.004817+.000014*t))+sd(2*m)*(.019993-.000101*t)+.000289*sd(3*m);
    double omega=125.04-1934.136*t;
    double lambda=l+c-.00569-.00478*sd(omega);
    double ob=23+(26+(21.448-t*(46.815+t*(.00059-.001813*t)))/60)/60+.00256*cd(omega);
    double dec=sd(ob)*sd(lambda),cosDec=__builtin_sqrt(1-dec*dec);
    double y=sd(ob/2)/cd(ob/2); y*=y;
    double eq=(y*sd(2*l)-2*e*sd(m)+4*e*y*sd(m)*cd(2*l)-.5*y*y*sd(4*l)-1.25*e*e*sd(2*m))/rad;
    double ha=sec/240.+lon-300+eq;
    double east=-cosDec*sd(ha),north=cd(lat)*dec-sd(lat)*cosDec*cd(ha);
    double up=sd(lat)*dec+cd(lat)*cosDec*cd(ha);
    double az=fatan2(east,north)/rad;
    return {az<0?az+360:az,fatan2(up,__builtin_sqrt(east*east+north*north))/rad,ha};
}
inline double ridge(double az){
    double f=az*4;int i=int(f);f-=i;
    const auto* h=isNamcha?namchaHorizon100:isMeili?meiliHorizon100:horizon100;
    return .01*((1-f)*h[i%1440]+f*h[(i+1)%1440]);
}
// Standard upper limb contact at -0.833 degrees. For the elevated summit,
// model the upper limb plus an estimated 0.24 deg of refraction at low pressure.
inline double crossing(int day,bool west,double elevation,bool terrain=false){
    double a=west?14*3600:3*3600,b=west?23*3600:12*3600;
    for(int k=0;k<18;k++){
        double mid=(a+b)*.5;
        Sun sun=sunAt(day,mid);
        double threshold=terrain?ridge(sun.az)-.507:elevation;
        if((sun.el<threshold)!=west)a=mid;else b=mid;
    }
    return (a+b)*.5;
}
// One date/site cache for both normal operation and the accelerated day.
inline int firstContact(int day){
    static int cachedDay=-1,second=0;
    static unsigned site=0;
    if(cachedDay!=day || site!=siteIndex()){
        second=int(crossing(day,false,0,true)+.5);
        cachedDay=day;site=siteIndex();
    }
    return second;
}
inline unsigned dawnRose(int day,int second){
    // Keep afternoon and nighttime identical. The time-lapse establishes the
    // sequence only. These seconds relative to local first light are artistic.
    if(second<3*3600 || second>=12*3600)return 0;
    int t=second-firstContact(day);
    if(t<=-2260 || t>=200)return 0;
    auto ease=[](float x){return x*x*(3-2*x);};
    if(t<=-1040)return unsigned(256*ease(float(t+2260)/1220)+.5f);
    // Leave a trace of scattered warmth through contact, then let the
    // local, directional illumination completely replace this component.
    if(t<=-110)return 44+unsigned(212*ease(float(-110-t)/930)+.5f);
    return unsigned(44*ease(float(200-t)/310)+.5f);
}
struct Events{int rise,set,first,last,morning,evening,noon;};
inline Events events(int day){
    day=lightDay(day);
    double t=13*3600.;
    for(int i=0;i<3;i++)t-=240*sunAt(day,t).hour;
    return {int(crossing(day,false,-.833)+.5),int(crossing(day,true,-.833)+.5),
            firstContact(day),int(crossing(day,true,0,true)+.5),
            int(crossing(day,false,1.5)+.5),int(crossing(day,true,1.5)+.5),int(t+.5)};
}
inline float sat(float t){return t<0?0:t>1?1:t;}
inline float ramp(float lo,float hi,float v){float t=sat((v-lo)/(hi-lo));return t*t*(3-2*t);}
struct LightPair{int from,to,weight;};
inline LightPair atmosphere(Sun sun){
    float el=float(sun.el);
    bool pm=sun.hour>0;
    if(el<=-10)return {0,0,0};
    if(el<-4.5f)return {0,pm?7:1,int(256*ramp(-10,-4.5f,el)+.5f)};
    if(el<1.5f)return {pm?7:1,pm?6:2,int(256*ramp(-4.5f,1.5f,el)+.5f)};
    if(el<20)return {pm?6:2,pm?5:3,int(256*ramp(1.5f,20,el)+.5f)};
    return {pm?5:3,4,int(256*ramp(0,44,44-__builtin_fabsf(float(sun.hour)))+.5f)};
}
}
