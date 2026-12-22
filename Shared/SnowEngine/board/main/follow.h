#pragma once
#include "frame.h"
namespace board {
// Bound the photographic disparity change per presented frame, not per
// IMU sample. Small gestures pass through unchanged. No queued poses.
inline snow::View advance(snow::View shown,snow::View latest,bool returning=false){
    const float x=latest.x-shown.x,y=latest.y-shown.y;
    constexpr float step=2.50f/34.f;
    float d=x*x+y*y;
    if(d<=.0004f || (returning&&d<=step*step))return latest;
    // A short ease-out reduces abrupt reversals without accumulating old poses.
    float k=!returning&&d*0.25f<=step*step?.50f:step/__builtin_sqrtf(d);
    return {shown.x+x*k,shown.y+y*k};
}
constexpr int startColumn(int strip,int width){
    return snow::Width-(strip+1)*width;
}
}
