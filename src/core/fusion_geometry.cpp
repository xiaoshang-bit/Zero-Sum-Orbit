#include "fusion_geometry.hpp"

namespace moonflight {
bool can_store_liquid(const Json& tank,const std::string& liquid) {
    if(text(tank,"category")!="tank" || liquid.empty() || liquid=="d-he3" || liquid=="mmh-nto")return false;
    const bool isotope=liquid=="liquid-deuterium" || liquid=="liquid-helium3";
    return tank.contains("sphereVariant")==isotope;
}

namespace {
// Reference coordinates: stations run down the engine from its mounting
// face. Half-widths are measured from the centreline. The local +X direction
// always points at the mount. The visible mounting face itself is a collider.
struct Profile {
    double top,bottom,span,outlet;
    double vessel_station=0.,vessel_pitch=0.,vessel_radius=0.;
};
Profile profile(const Json& d) {
    const auto id=text(d,"fusionVariant");
    if(id=="bronto")return {153,632,648,264,296,84,40.5};
    if(id=="titan")return {164,589,726,107,317,142,97.5};
    return {24,732,91,43};
}
}

double fusion_outlet_radius(const Json& d) {
    const auto p=profile(d);
    return number(d,"height")*p.outlet/p.span;
}

PropulsionSection propulsion_section_at(const Json& d,Vec2d q) {
    const double w=number(d,"width"),h=number(d,"height");
    if(w<=0.||h<=0.)return {};
    if(d.contains("sphereVariant"))return {"tank",0,{0.,0.},{.5*w,.5*h}};
    if(!d.contains("fusionVariant"))return {};
    const auto p=profile(d);
    const double sx=w/(p.bottom-p.top),sy=h/p.span;
    const double s=p.top+(.5*w-q.x)/sx,t=q.y/sy;
    if(p.vessel_radius>0.){
        // The Titan silhouette overlaps slightly. Select the nearest centre.
        const int i=int(std::round(std::clamp(t/p.vessel_pitch,-1.,1.)));
        if(std::hypot(s-p.vessel_station,t-i*p.vessel_pitch)<=p.vessel_radius+1.e-6)
            return {"vessel",i+1,{.5*w-(p.vessel_station-p.top)*sx,i*p.vessel_pitch*sy},
                                  {p.vessel_radius*sx,p.vessel_radius*sy}};
    }
    const auto variant=text(d,"fusionVariant");
    if(variant=="bronto"){
        if(s<210.)return {"mount"};
        if(s<322.)return {s<273.&&std::abs(t)<60.?"feed":"frame"};
        if(std::abs(s-402.)<=5.)return {"coil",0};
        if(std::abs(s-500.)<=4.)return {"coil",1};
        return {s<397.?"core":"nozzle"};
    }
    if(variant=="titan"){
        if(s<239.)return {"mount"};
        if(s<416.)return {"frame"};
        if(s<429.)return {"feed"};
        if(s<471.)return {std::abs(t)<35.?"core":"frame"};
        return {s<481.?"coil":"nozzle"};
    }
    if(s<81.)return {"mount"};
    if(s<162.)return {"feed"};
    if(s<566.){
        const int i=int(std::round(std::clamp((s-181.)/25.5,0.,14.)));
        if(std::abs(s-181.-i*25.5)<=1.5)return {"coil",i};
        return {std::abs(t)>3.?"frame":"core"};
    }
    return {"nozzle"};
}

std::vector<std::vector<Vec2d>> fusion_engine_geometry(const Json& d) {
    const auto p=profile(d);
    const double length=number(d,"width"),scale=number(d,"height")/p.span;
    auto point=[&](double station,double lateral){
        return Vec2d{length*(.5-(station-p.top)/(p.bottom-p.top)),-lateral*scale};
    };
    std::vector<std::vector<Vec2d>> rings;
    // Tapered axial sections, braces and separate spherical vessels retain
    // the gaps in the silhouette when selecting parts and snapping a weld.
    auto section=[&](double a,double b,double ra,double rb,double offset=0.){
        rings.push_back({point(a,offset-ra),point(b,offset-rb),point(b,offset+rb),point(a,offset+ra)});
    };
    auto struts=[&](double a,double b,double start,double end,double half){
        for(double side:{-1.,1.}){
            const double u=start*side,v=end*side;
            rings.push_back({point(a,u-half),point(b,v-half),point(b,v+half),point(a,u+half)});
        }
    };
    auto vessel=[&](double station,double offset,double r){
        auto& ring=rings.emplace_back();
        for(int i=0;i<32;++i){
            const double angle=i*PI/16;
            ring.push_back(point(station+r*std::cos(angle),offset+r*std::sin(angle)));
        }
    };
    const auto variant=text(d,"fusionVariant");
    if(variant=="bronto"){
        section(153,154.8,324,324);
        section(154.8,191,324,78);
        section(191,204,78,53);
        section(201.5,210.5,70,70);
        section(209,273,60,46);
        struts(218,303,57,151,2.5);
        for(int i=-1;i<=1;++i)vessel(p.vessel_station,i*p.vessel_pitch,p.vessel_radius);
        section(300.25,307.75,156,156);
        struts(303,403,151,191,2);
        struts(302,401,130,187,1.5);
        // The dome and its three reinforcement hoops.
        std::vector<Vec2d> dome;
        for(int i=0;i<=20;++i){
            const double a=i*PI/20;
            dome.push_back(point(589-267*std::sin(a),267*std::cos(a)));
        }
        rings.push_back(std::move(dome));
        section(397,407,225,225);
        section(496.25,503.75,260,260);
        section(587,632,280,268.8);
    }else if(variant=="titan"){
        section(164,165.4,38,38);
        struts(164.7,239,38,82,1);
        struts(164.7,251,14,34,1);
        struts(164.7,254,14,65,1);
        section(238.25,239.75,82,82);
        for(int i=-1;i<=1;++i)vessel(p.vessel_station,i*p.vessel_pitch,p.vessel_radius);
        section(315.7,318.3,363,363);
        for(double side:{-1.,1.}){
            section(308,312,17,9,346*side);
            section(312,320.5,2.5,2.5,346*side);
        }
        struts(317,415,59,152,1.5);
        struts(317,415,211,152,1.5);
        section(416,424,223,54);
        section(419.5,428.5,53,53);
        section(429,446,35,9);
        section(437,470,11,2);
        section(446.5,449.5,58,58);
        for(double offset:{14.,38.,53.})struts(424,476,offset,offset,1);
        section(471,481,56,56);
        section(481,516,52,91);
        section(516,570,91,103);
        section(568,589,114,109.44);
    }else{
        section(24,78,42,43);
        section(77,81,44,44);
        section(81,121,44,28);
        section(120,162,26,26);
        section(160.5,169.5,25,25);
        // Sparse longitudinal frame and open nozzle. Keep the bays clear
        // instead of turning the entire engine envelope into a solid box.
        for(double offset:{15.,23.})struts(161,566,offset,offset,1.3);
        section(161,566,2.25,2.25);
        for(int i=0;i<15;++i)section(179.5+i*25.5,182.5+i*25.5,23,23);
        section(560,575,25,21);
        section(575,599,21,18);
        struts(598,732,17,44.5,1);
        struts(598,732,12,32,1.5);
        section(598,732,1,1);
        for(int i=0;i<4;++i)section(621.8+i*35.5,624.2+i*35.5,22.5+i*7.1,22.5+i*7.1);
    }
    return rings;
}
}
