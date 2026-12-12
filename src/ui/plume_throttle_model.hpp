#pragma once
#include "core/common.hpp"
#include <stdexcept>

namespace moonflight {
// A visual response to delivered thrust, not a gas-dynamics or combustion
// model. The original authoring program is the full-thrust reference. It is
// never edited or recompiled for a throttle value, and its flow clock remains
// continuous: changing throttle must not multiply an absolute phase/time.
struct PlumeThrottleResponse {
    double level=0;
    double axial_scale=0;
    double spread_scale=0;
    double opacity_scale=0;
    bool active=false;
};
inline constexpr double PLUME_THROTTLE_ROOT_BLEND=.2;

inline PlumeThrottleResponse plume_throttle_response(double delivered_level){
    if(!std::isfinite(delivered_level))throw std::invalid_argument("Non-finite delivered plume thrust");
    const double level=std::clamp(delivered_level,0.,1.);
    if(level==1)return {1,1,1,1,true};
    return {level,level,level,level,level>0};
}
inline double plume_throttle_radial_scale(double source_x,double authored_length,const PlumeThrottleResponse& response){
    if(!std::isfinite(source_x)||!std::isfinite(authored_length)||authored_length<=0)throw std::invalid_argument("Invalid authored plume coordinates");
    // Preserve the entire opening cross-section, rather than shrinking the
    // whole plume away from the physical nozzle. Smoothly taper the response
    // into the author-defined downstream width over the first fifth.
    const double u=std::clamp(source_x/authored_length/PLUME_THROTTLE_ROOT_BLEND,0.,1.);
    const double blend=u*u*(3-2*u);
    return (1-blend)+response.spread_scale*blend;
}
inline Vec2d plume_throttle_point(Vec2d source,double authored_length,const PlumeThrottleResponse& response){
    if(!std::isfinite(source.x)||!std::isfinite(source.y))throw std::invalid_argument("Invalid authored plume point");
    const double radial=plume_throttle_radial_scale(source.x,authored_length,response);
    if(response.level==1)return source;
    return {source.x*response.axial_scale,source.y*radial};
}
inline Vec2d plume_throttle_source_point(Vec2d displayed,double authored_length,const PlumeThrottleResponse& response){
    if(!std::isfinite(displayed.x)||!std::isfinite(displayed.y))throw std::invalid_argument("Invalid displayed plume point");
    if(!response.active)throw std::invalid_argument("An inactive zero-thrust plume has no inverse size transform");
    const double source_x=displayed.x/response.axial_scale;
    const double radial=plume_throttle_radial_scale(source_x,authored_length,response);
    if(response.level==1)return displayed;
    return {source_x,displayed.y/radial};
}
inline double plume_throttle_alpha(double authored_alpha,const PlumeThrottleResponse& response){
    if(!std::isfinite(authored_alpha)||authored_alpha<0||authored_alpha>1)throw std::invalid_argument("Invalid authored plume alpha");
    return authored_alpha*response.opacity_scale;
}
}
