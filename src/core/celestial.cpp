#include "celestial.hpp"
#include "celestial_system.hpp"
#include <stdexcept>
namespace moonflight {
double celestial_spin_period(const std::string& id){
    const auto& b=require_celestial_body(id);return b.spin_period_s;
}
double celestial_spin_angle(const std::string& id,double time){if(!std::isfinite(time))throw std::invalid_argument("Invalid celestial time");const auto period=celestial_spin_period(id);return period==0?0.:std::remainder(time,period)*2*PI/period;}
Vec2d celestial_surface_uv(double x,double y,double spin){if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(spin))throw std::invalid_argument("Invalid celestial surface sample");double z=std::sqrt(std::max(0.,1-x*x-y*y));return {.5+(std::atan2(x,z)-spin)/(2*PI),.5-std::asin(std::clamp(y,-1.,1.))/PI};}
}
