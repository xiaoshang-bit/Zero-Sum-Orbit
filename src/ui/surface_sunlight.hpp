#pragma once
#include "core/orbit.hpp"
#include "core/celestial_system.hpp"
#include <algorithm>
#include <cmath>
namespace moonflight {
inline double part_sunlight_factor(Vec2d world,double t){
    const auto root_id=celestial_root_id();
    const auto star=body(root_id,t);
    const Vec2d to_star{star.x-world.x,star.y-world.y};
    const double star_dist=to_star.length();
    if(star_dist<=1e-6)return 1.;
    const Vec2d sun_dir=to_star/star_dist;
    double sun=1.;
    for(const auto& def_b:celestial_bodies()){
        if(def_b.id==root_id)continue;
        const auto b=body(def_b.id,t);
        const Vec2d to_body{b.x-world.x,b.y-world.y};
        const double along=to_body.dot(sun_dir);
        if(along<=0.||along>=star_dist)continue;
        const double perp=std::abs(to_body.x*sun_dir.y-to_body.y*sun_dir.x);
        const double edge=perp-b.r;
        if(edge<8.){
            const double u=std::clamp(.5+edge/8.,0.,1.);
            sun*=u*u*(3-2*u);
            if(sun<=1e-6)return 0.;
        }
    }
    return sun;
}
}
