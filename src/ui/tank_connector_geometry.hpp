#pragma once
#include "core/common.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace moonflight {
struct TankConnectorProfile {double root=0,outer=0,radius=0,bevel=0;};
// The rendered neck is entirely inside the authored tank bounding rectangle.
// Its root is partly seated into the rounded cap; it is not an added flange.
inline TankConnectorProfile tank_connector_profile(double width,double height){
    if(!(width>0&&height>0))return {};
    const double neck=std::min(height*.036,width*.045),length=neck*1.45;
    return {width/2-length,width/2,height*.10,std::min(height*.005,length*.18)};
}
inline double tank_connector_inset(const TankConnectorProfile& profile,double y){
    const double arc=std::max(0.,std::abs(y)-(profile.radius-profile.bevel));
    return profile.bevel-std::sqrt(std::max(0.,profile.bevel*profile.bevel-arc*arc));
}
inline std::vector<Vec2d> tank_connector_outline(double width,double height,double sign,int segments=32){
    auto p=tank_connector_profile(width,height);if(!(p.outer>p.root&&p.radius>0&&p.bevel>0))return {};
    const int quarter=std::clamp(segments/4,3,24);std::vector<Vec2d> outline;outline.reserve(size_t((quarter+1)*4));
    const Vec2d centers[]={{p.outer-p.bevel,p.radius-p.bevel},{p.root+p.bevel,p.radius-p.bevel},{p.root+p.bevel,-p.radius+p.bevel},{p.outer-p.bevel,-p.radius+p.bevel}};
    for(int corner=0;corner<4;++corner)for(int i=0;i<=quarter;++i){double angle=(corner+double(i)/quarter)*PI/2;outline.push_back({centers[corner].x+p.bevel*std::cos(angle),centers[corner].y+p.bevel*std::sin(angle)});}
    if(sign<0){for(auto& q:outline)q.x=-q.x;std::reverse(outline.begin(),outline.end());}return outline;
}
}
