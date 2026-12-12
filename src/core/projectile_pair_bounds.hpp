#pragma once
#include "orbit.hpp"
#include <limits>
namespace moonflight {
// A conservative prefilter for a relative segment and a radius-expanded point.
// False means an axis separates the entire original swept path. Every possible
// contact still reaches the unchanged precise ray-circle calculation.
inline bool projectile_pair_may_overlap(Vec2d a,Vec2d b,double radius){
    const double scale=std::abs(a.x)+std::abs(a.y)+std::abs(b.x)+std::abs(b.y)+std::abs(radius)+1;
    if(!std::isfinite(scale)||!std::isfinite(radius)||radius<0)return true;
    // Preserve the original double quadratic's near-tangent outcomes as well
    // as mathematical contacts. Its discriminant subtracts two squared terms;
    // at long range cancellation can admit a hit outside the exact circle.
    // A sqrt(epsilon) envelope conservatively retains that narrow-phase case.
    if(scale>std::sqrt(std::numeric_limits<double>::max())/16)return true;
    const double bound=radius+16*std::sqrt(std::numeric_limits<double>::epsilon())*scale;
    return std::min(a.x,b.x)<=bound&&std::max(a.x,b.x)>=-bound&&std::min(a.y,b.y)<=bound&&std::max(a.y,b.y)>=-bound;
}
}
