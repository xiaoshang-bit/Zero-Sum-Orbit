#pragma once
#include "collision.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace moonflight {
// Keep collision detail independent of the artwork's tessellation. Supporting
// half-planes enclose the source, whereas dropping polygon vertices would cut
// into it. Four protected axis planes retain the original local-space bounds.
// A nondegenerate enclosing polygon needs a budget of at least four vertices.
inline CollisionRing medium_collision_hull(const CollisionRing& source,std::size_t maximum=16){
    const std::size_t budget=std::max<std::size_t>(4,maximum);
    CollisionRing finite;finite.reserve(source.size());
    double x0=std::numeric_limits<double>::infinity(),y0=x0,x1=-x0,y1=-x0;
    for(auto point:source)if(std::isfinite(point.x)&&std::isfinite(point.y)){
        finite.push_back(point);x0=std::min(x0,point.x);x1=std::max(x1,point.x);y0=std::min(y0,point.y);y1=std::max(y1,point.y);
    }
    if(finite.size()<3)return finite;
    const Vec2d center{x0*.5+x1*.5,y0*.5+y1*.5},scale{x1*.5-x0*.5,y1*.5-y0*.5};
    if(!(scale.x>0&&scale.y>0)||!std::isfinite(scale.x)||!std::isfinite(scale.y))return collision_convex_hull(std::move(finite));
    CollisionRing points;points.reserve(finite.size());for(auto point:finite)points.push_back({(point.x-center.x)/scale.x,(point.y-center.y)/scale.y});
    auto hull=collision_convex_hull(points);
    auto restore=[&](CollisionRing ring){for(auto& point:ring){point.x=std::clamp(center.x+point.x*scale.x,x0,x1);point.y=std::clamp(center.y+point.y*scale.y,y0,y1);}return ring;};
    if(hull.size()<=budget)return restore(std::move(hull));
    const double lo_x=(x0-center.x)/scale.x,hi_x=(x1-center.x)/scale.x,lo_y=(y0-center.y)/scale.y,hi_y=(y1-center.y)/scale.y;
    const CollisionRing rectangle={{lo_x,lo_y},{hi_x,lo_y},{hi_x,hi_y},{lo_x,hi_y}};
    struct Plane {Vec2d normal;double limit=0;bool axis=false;};
    auto cross=[](Vec2d a,Vec2d b){return a.x*b.y-a.y*b.x;};
    auto supporting=[&](Vec2d normal,bool axis=false){
        Plane plane{normal,-std::numeric_limits<double>::infinity(),axis};
        for(auto point:points)plane.limit=std::max(plane.limit,normal.dot(point));
        if(!axis)plane.limit+=2e-13; // Guard the support dot-product's rounding.
        return plane;
    };
    auto clipped=[&](const std::vector<Plane>& planes){CollisionRing ring=rectangle;for(const auto& plane:planes)ring=clip_convex_halfplane(ring,plane.normal,plane.limit);return collision_convex_hull(std::move(ring));};
    auto encloses=[&](const CollisionRing& ring){
        if(ring.size()<3)return false;
        for(std::size_t i=0;i<ring.size();++i){auto a=ring[i],edge=ring[(i+1)%ring.size()]-a;double length=edge.length();if(length<1e-14)continue;Vec2d outward{edge.y/length,-edge.x/length};for(auto point:points)if(outward.dot(point-a)>1e-9)return false;}
        return true;
    };
    auto regular_fallback=[&](){
        // Include the four exact axes rather than almost-axis trigonometric
        // normals. This also bounds extremely thin or numerically awkward input.
        const std::size_t count=std::max<std::size_t>(4,(budget/4)*4),quarter=count/4;
        std::vector<Plane> planes;planes.reserve(count);
        for(std::size_t i=0;i<count;++i){Vec2d normal;bool axis=i%quarter==0;if(axis){switch(i/quarter){case 0:normal={1,0};break;case 1:normal={0,1};break;case 2:normal={-1,0};break;default:normal={0,-1};break;}}else{double angle=2*PI*double(i)/double(count);normal={std::cos(angle),std::sin(angle)};}planes.push_back(supporting(normal,axis));}
        auto ring=clipped(planes);if(ring.size()>budget||!encloses(ring))return rectangle;return ring;
    };
    std::vector<Plane> planes;
    // Very dense imported curves do not need thousands of candidate planes.
    // Keep both world-space and normalized-space directions: the former retain
    // narrow end caps and the latter prevent large gaps on stretched ellipses.
    constexpr std::size_t candidate_limit=128;
    if(hull.size()>candidate_limit){
        constexpr std::size_t bins_per_space=candidate_limit/2;
        for(bool world_space:{true,false}){
            std::vector<Plane> bins(bins_per_space);std::vector<double> errors(bins_per_space,std::numeric_limits<double>::infinity());
            for(std::size_t i=0;i<hull.size();++i){auto edge=hull[(i+1)%hull.size()]-hull[i];double length=edge.length();if(length<1e-14)continue;Vec2d normal{edge.y/length,-edge.x/length};double angle=world_space?std::atan2(-edge.x*scale.x,edge.y*scale.y):std::atan2(normal.y,normal.x);if(angle<0)angle+=2*PI;double bin_position=angle*bins_per_space/(2*PI);auto bin=std::size_t(std::floor(bin_position))%bins_per_space;double error=std::abs(bin_position-double(bin)-.5);if(error<errors[bin]){errors[bin]=error;bins[bin]=supporting(normal);}}
            for(std::size_t i=0;i<bins_per_space;++i)if(std::isfinite(errors[i]))planes.push_back(bins[i]);
        }
    }else for(std::size_t i=0;i<hull.size();++i){auto edge=hull[(i+1)%hull.size()]-hull[i];double length=edge.length();if(length>1e-14)planes.push_back(supporting({edge.y/length,-edge.x/length}));}
    for(auto axis:{Vec2d{1,0},Vec2d{0,1},Vec2d{-1,0},Vec2d{0,-1}})planes.push_back(supporting(axis,true));
    auto direction=[](const Plane& plane){double angle=std::atan2(plane.normal.y,plane.normal.x);return angle<0?angle+2*PI:angle;};
    std::sort(planes.begin(),planes.end(),[&](const Plane& a,const Plane& b){return direction(a)<direction(b);});
    std::vector<Plane> unique;unique.reserve(planes.size());
    for(const auto& plane:planes){if(!unique.empty()&&std::abs(cross(unique.back().normal,plane.normal))<1e-12&&unique.back().normal.dot(plane.normal)>0){if(plane.axis)unique.back()=plane;}else unique.push_back(plane);}
    if(unique.size()>1&&std::abs(cross(unique.front().normal,unique.back().normal))<1e-12&&unique.front().normal.dot(unique.back().normal)>0){if(unique.back().axis)unique.front()=unique.back();unique.pop_back();}
    planes=std::move(unique);
    auto intersection=[&](const Plane& a,const Plane& b,Vec2d& point){double determinant=cross(a.normal,b.normal);if(determinant<=1e-12)return false;point={(a.limit*b.normal.y-a.normal.y*b.limit)/determinant,(a.normal.x*b.limit-a.limit*b.normal.x)/determinant};return std::isfinite(point.x)&&std::isfinite(point.y);};
    auto ring=clipped(planes);
    while(ring.size()>budget&&planes.size()>4){
        std::size_t best=planes.size();double best_cost=std::numeric_limits<double>::infinity();
        for(std::size_t i=0;i<planes.size();++i){
            if(planes[i].axis)continue;
            std::size_t previous=(i+planes.size()-1)%planes.size(),next=(i+1)%planes.size();Vec2d a,b,corner;
            if(!intersection(planes[previous],planes[i],a)||!intersection(planes[i],planes[next],b)||!intersection(planes[previous],planes[next],corner))continue;
            bool valid=true;for(std::size_t j=0;j<planes.size();++j)if(j!=i&&planes[j].normal.dot(corner)>planes[j].limit+1e-9){valid=false;break;}if(!valid)continue;
            double cost=std::abs(cross(a-corner,b-corner));
            if(cost<best_cost){best_cost=cost;best=i;}
        }
        if(best==planes.size())return restore(regular_fallback());
        planes.erase(planes.begin()+best);ring=clipped(planes);
    }
    if(ring.size()>budget||!encloses(ring))ring=regular_fallback();
    return restore(std::move(ring));
}
}
