#pragma once
#include <array>
#include <cmath>

namespace moonflight {
inline constexpr std::array<double,9> TIME_WARP_VALUES{
    .1,.5,1.,10.,100.,1000.,10000.,100000.,1000000.
};

inline int time_warp_index(double value) noexcept {
    if(!std::isfinite(value))return -1;
    for(int i=0;i<static_cast<int>(TIME_WARP_VALUES.size());++i)
        if(std::abs(value-TIME_WARP_VALUES[i])<=TIME_WARP_VALUES[i]*1e-9)return i;
    return -1;
}
inline bool valid_time_warp(double value) noexcept {return time_warp_index(value)>=0;}
}
