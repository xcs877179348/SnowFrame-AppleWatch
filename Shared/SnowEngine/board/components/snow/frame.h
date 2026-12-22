#pragma once
#include "solar.h"
namespace snow {
#ifndef SNOW_SIZE
#define SNOW_SIZE 480
#endif
constexpr int Width=SNOW_SIZE, Height=SNOW_SIZE;
// The moving clouds and mountainside can intersect the full-height window.
// Rows hidden under the fully expanded weather footer. Both the regular
// and faded views continue to render every row.
constexpr int weatherFooter=456;
constexpr int CloudTop=0, CloudBottom=Height;
constexpr int CloudRows=CloudBottom-CloudTop;
using Pixel=unsigned short;
static_assert(sizeof(Pixel)==2, "Requires a 16-bit pixel");
struct View { float x,y; };
// Keep the frame upright. Accelerometer in g, gyro in degrees/s.
// X right, Y up, Z out of the display. At rest up is approximately (0,1,0).
struct Sample { float ax,ay,az,gx,gy,gz; };
class Motion {
    int n=0;
    Sample sum={},base={};
    float u=0,v=1,w=0;
    View view={};
public:
    bool ready() const { return n==100; }
    void reset();
    View update(Sample s, float dt);
};
// Persist Width*Height RGB565 pixels, Width*CloudRows coverage bytes,
// and stride*CloudRows bytes of temporary strip storage.
// The caller owns all buffers and must keep the strip layout unchanged.
struct Cache {
    Pixel* colors;
    unsigned char* coverage;
    unsigned char* scratch;
    int stride;
    bool reuse;
};
int cloudShift(View v,float wind,int& nearby);
// Call once before submitting a group of concurrent strips with the same time.
void prepareLight(int day,int second);
// Select a scene before the first render. Only switch after draining both workers.
// Keep the immutable verified pack alive until a different scene is bound.
bool selectClose(const unsigned char* payload);
bool selectWide(bool far,const unsigned char* payload);
// The built-in pack is always available to detach the active TF pack.
bool selectMeili(const unsigned char* payload);
bool selectNamcha(const unsigned char* payload);
// Compute the common projection once before dispatching the two workers.
// Standalone renderColumns still works when called without this step.
void prepareView(View v,float wind);
// Render into caller-owned contiguous RGB565 storage, in host byte order.
// Reapply the fixed metal lip after painting the clock and weather.
void paintGlass(Pixel* pixels,int first,int width);
void render(Pixel *pixels, View v, float wind=0, bool fog=true, int second=demoSecond,int day=defaultDay);
// Output pitch equals count. Keep view and wind constant for all strips of a frame.
bool renderColumns(Pixel *pixels,int firstX,int count,View v,float wind=0,bool fog=true, int second=demoSecond,int day=defaultDay,Cache* cache=nullptr,bool footer=false,bool moving=false);
}

