#pragma once
#include "common.hpp"

namespace moonflight {
enum class SaddleRole { Bed, Lock, Knee, Foot };
struct SaddleMember { Vec2d a,b; double gauge; SaddleRole role; };
inline bool four_lock_saddle(double w){ return w>4. && w<5.; }
inline double saddle_offset(double w, int pair){
    return w*(four_lock_saddle(w)?(pair==0?.365:.135):.30);
}
// Local coordinates of the upper half, measured from the mating plane.
// Stays terminate above the plane. Only the two or four shoes touch it.
inline std::vector<SaddleMember> saddle_members(double w,double h){
    const bool large=four_lock_saddle(w),medium=w>2. && w<3.;
    const double depth=(large?.119:medium?.149:.18)*h;
    const double top=.5*h-depth;
    std::vector<SaddleMember> result;
    result.reserve(17);
    result.push_back({{-.5*w,top+.5*depth},{.5*w,top+.5*depth},depth,SaddleRole::Bed});
    for(double side:{-1.,1.}){
        for(int i=0;i<(large?2:1);++i){
            const double x=side*saddle_offset(w,i);
            const double width=(large?.062:medium?.099:.12)*w;
            result.push_back({{x,0},{x,top},width,SaddleRole::Lock});
            if(!medium&&!large)continue;
            result.push_back({{x,0},{x,h*.086},width*1.24,SaddleRole::Foot});
            for(double direction:{-1.,1.}){
                const double toe=x+direction*w*(large?.105:.155);
                result.push_back({{x+direction*width*.31,h*.105},{toe,top+.034*h},
                                  (large?.058:.084)*h,SaddleRole::Knee});
            }
        }
    }
    return result;
}
}
