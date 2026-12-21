// SPDX-License-Identifier: GPL-2.0-or-later
#include "arcade_spherical_bounds.hpp"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>
#include <random>

namespace {
// Match the original game's angular conversion (GamePi = 3.1415926L).
double ReferenceDistance(double first,double second,double longitude,double radius) {
    constexpr long double radians=3.1415926L/180.0L;
    const double a=first*radians,b=second*radians,delta=longitude*radians;
    const long double value=std::cos(static_cast<long double>(b))*std::cos(static_cast<long double>(a))+
        std::sin(static_cast<long double>(b))*std::sin(static_cast<long double>(a))*std::cos(static_cast<long double>(delta));
    const double angle=std::acos(std::clamp(double(value),-1.0,1.0));
    return angle*radius;
}
}

int main() {
    using srhd_awa::platform::arcade::PolarBandsMayOverlap;
    std::mt19937_64 random(0x515);
    std::uniform_real_distribution<double> polar(0,180),longitude(-180,180),radius(1,10000),limit(1,100);
    unsigned rejected=0;
    for(unsigned n=0;n<200000;++n){
        const double a=polar(random),b=polar(random),r=radius(random);
        const auto angle=longitude(random),distance=ReferenceDistance(a,b,angle,r),reachable=limit(random);
        // Every genuine contact, including the boundary, must use the original path.
        assert(PolarBandsMayOverlap(a,b,r,distance));
        assert(PolarBandsMayOverlap(a,b,r,std::nextafter(distance,std::numeric_limits<double>::infinity())));
        if(!PolarBandsMayOverlap(a,b,r,reachable)){assert(distance>reachable);++rejected;}
        const auto nearby=std::min(180.0,a+0.001);
        assert(PolarBandsMayOverlap(a,nearby,r,ReferenceDistance(a,nearby,0,r)));
    }
    assert(PolarBandsMayOverlap(0,180,1000,ReferenceDistance(0,180,0,1000)));
    assert(PolarBandsMayOverlap(-1,180,1000,0));
    assert(PolarBandsMayOverlap(0,90,0,0));
    assert(PolarBandsMayOverlap(0,90,1000,std::numeric_limits<double>::quiet_NaN()));
    assert(rejected>100000);
    std::printf("ARCADE_POLAR_BOUND 200000 contacts and boundaries, %u safe early rejections PASS\n",rejected);
}
