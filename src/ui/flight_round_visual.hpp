#pragma once
#include "core/common.hpp"
#include <algorithm>
#include <cmath>

namespace moonflight {
struct RoundExposure {
    Vec2d center{}, direction{1,0};
    double length_px=0;
    bool visible=false;
};

inline RoundExposure clip_round_segment(Vec2d start,Vec2d end,Vec2d viewport,double diameter_px){
    if(!std::isfinite(start.x)||!std::isfinite(start.y)||!std::isfinite(end.x)||!std::isfinite(end.y)||
       !std::isfinite(diameter_px)||diameter_px<=0||viewport.x<=0||viewport.y<=0)return {};
    const Vec2d delta=end-start;
    double first=0,last=1;
    auto clip=[&](double at,double step,double limit){
        const double pad=.5*diameter_px;
        if(std::abs(step)<1e-12)return at>=-pad&&at<=limit+pad;
        double a=(-pad-at)/step,b=(limit+pad-at)/step;
        if(a>b)std::swap(a,b);
        first=std::max(first,a);last=std::min(last,b);return first<=last;
    };
    if(!clip(start.x,delta.x,viewport.x)||!clip(start.y,delta.y,viewport.y))return {};
    const double distance=delta.length();
    return {start+delta*((first+last)*.5),distance>1e-9?delta/distance:Vec2d{1,0},std::max(diameter_px,(last-first)*distance),true};
}
// A paused snapshot has no sequence of presented frames. Reconstruct a
// single short exposure without extending behind launch or the last contact.
inline RoundExposure flight_round_exposure(Vec2d head,Vec2d velocity_px_s,Vec2d viewport,double contact_free_age_s,double diameter_px){
    if(!std::isfinite(contact_free_age_s)||contact_free_age_s<0)return {};
    return clip_round_segment(head-velocity_px_s*std::min(contact_free_age_s,1./60.),head,viewport,diameter_px);
}
inline double round_free_flight_age(const Json& shot,const Json& state){
    const double now=number(state,"t"),age=std::max(0.,number(shot,"age"));
    const double start=std::max(number(shot,"firedAtS",now-age),number(shot,"lastKineticContactS",now-age));
    return std::clamp(now-start,0.,age);
}
}
