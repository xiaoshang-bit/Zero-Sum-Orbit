#pragma once
#include "core/common.hpp"
namespace godot {
inline double engine_nozzle_heat_weight(double u){return .6+.8*std::exp(-3*std::clamp(u,0.,1.));}
inline double engine_nozzle_heat_mean(const std::vector<moonflight::Vec2d>& profile){
 if(profile.size()<2)return 1;const double span=profile.back().x-profile.front().x;double weighted=0,area=0;
 for(size_t i=1;i<profile.size();++i){const auto a=profile[i-1],b=profile[i];const double wall=std::hypot(b.x-a.x,b.y-a.y)*std::max(0.,(a.y+b.y)*.5),u=std::abs(span)>1e-12?((a.x+b.x)*.5-profile.front().x)/span:0;weighted+=wall*engine_nozzle_heat_weight(u);area+=wall;}
 return area>1e-12?weighted/area:1;
}
inline double engine_nozzle_heat_u(const std::vector<moonflight::Vec2d>& profile,double axial){return profile.size()>1?std::clamp((axial-profile.front().x)/(profile.back().x-profile.front().x),0.,1.):0.;}
inline std::array<float,2> engine_thermal_channels(double nozzle,double body){return {float(std::clamp(nozzle,0.,8190.)/8192.),float(std::clamp(body,0.,8190.)/8192.)};}
}
