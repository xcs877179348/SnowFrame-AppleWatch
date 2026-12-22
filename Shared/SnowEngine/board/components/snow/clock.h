#pragma once
#include "solar.h"
namespace snow {
struct ClockReading {int second;bool synchronized;int day;};
inline ClockReading clockAt(long long epochSeconds, unsigned long long up, int offsetMinutes=480){
    bool valid=epochSeconds>=1577836800LL;
    long long local=valid?epochSeconds+offsetMinutes*60LL:defaultDay*86400LL+demoSecond+up;
    return {int(local%86400),valid,int(local/86400)};
}
}
