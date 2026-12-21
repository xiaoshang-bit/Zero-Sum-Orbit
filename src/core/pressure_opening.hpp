#pragma once
#include "common.hpp"

namespace moonflight {
// Coordinates already include the part mirror. Apply part and ship rotation
// only after determining the local outlet direction. Old saves may contain
// an axial normal, or only a face for a contact at the exact centre.
inline Vec2d spherical_outlet_normal(Vec2d at,Vec2d fallback){
    const double length=at.length();
    return length>1.e-9?at/length:fallback;
}

// The visible aperture is foreshortened near the limb. Its centre may
// therefore be inboard of the contact recorded on the skin. Both the cage
// and the skin use this same projection, in unmirrored part coordinates.
struct PressureOpening {
    Vec2d center,radii,dir,tangent;
    double reach=0.,width=0.,depth=0.,phase=0.,wear=0.;
    int index=0;
    bool torn=false,melt=false;
    double melt_time=-1.;

    Vec2d at(double angle,double r=1.)const{
        auto v=dir*(reach+depth*r*std::sin(angle))+tangent*(width*r*std::cos(angle));
        if(v.length()>.994)v=v*(.994/v.length());
        return center+Vec2d{v.x*radii.x,v.y*radii.y};
    }
    double distance(Vec2d pt)const{
        if(width<=0.||depth<=0.)return 1.e6;
        const Vec2d q{(pt.x-center.x)/radii.x,(pt.y-center.y)/radii.y};
        return std::hypot(q.dot(tangent)/width,(q.dot(dir)-reach)/depth);
    }
    bool covers(Vec2d pt)const{return distance(pt)<1.002;}
};

inline PressureOpening pressure_opening(const Json& zone){
    const auto name=text(zone,"section");
    if((name!="vessel"&&name!="tank")||!flag(zone,"penetrated"))return {};
    const double rx=number(zone,"rx"),ry=number(zone,"ry"),r=std::min(rx,ry);
    if(r<1.e-5)return {};
    const Vec2d center{number(zone,"cx"),number(zone,"cy")};
    const Vec2d diff{(number(zone,"x")-center.x)/rx,(number(zone,"y")-center.y)/ry};
    const double length=diff.length(),wear=number(zone,"damage");
    const auto dir=length>1.e-5?diff/length:Vec2d{0.,1.};
    const auto style=text(zone,"openingKind",wear>=.60?"open":"pierce");
    const bool torn=style=="open";
    const double width=std::min(.40,number(zone,"openingRadiusM",r*(.023+.277*wear*wear*(3.-2.*wear)))/r);
    const double depth=width*(torn?.90:.995)*(1.-.29*std::min(1.,length*length));
    const double phase=std::remainder(number(zone,"x")*2.15+number(zone,"y")*.933,2.*PI);
    return {center,{rx,ry},dir,{-dir.y,dir.x},std::min(length,.982-depth),width,depth,phase,wear,
            int(number(zone,"index")),torn,style=="melt",number(zone,"lastMeltS",number(zone,"openedAtS",-1.))};
}
inline constexpr size_t pressure_cut_limit=8;
}
