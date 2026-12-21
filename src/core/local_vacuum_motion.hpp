#pragma once
#include "common.hpp"
#include <limits>

namespace moonflight {
// The laboratory is translated by 1e9 km along Y. At that offset, a slow
// fragment can move less than one representable coordinate per substep.
// Carry the rounding remainder across calls, never feed it into velocity.
inline double vacuum_step_y(double& y,double dy,const Json& owner){
    if(dy==0.)return 0.;
    const double old=y;
    const double carry=number(owner,"labYResidualKm");
    const double limit=std::abs(old)*std::numeric_limits<double>::epsilon();
    if(std::abs(carry)<=limit)dy+=carry;
    y=old+dy;
    return dy-(y-old);
}
inline void remember_vacuum_step(Json& owner,double residual){
    if(residual!=0.)owner["labYResidualKm"]=residual;
    else owner.erase("labYResidualKm");
}
}
