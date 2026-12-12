#pragma once
#include "core/packages.hpp"
#include "core/kkv_geometry.hpp"
#include <limits>
namespace moonflight {
struct ReferencePlumeVertex {Vec2d point;std::array<float,4> color;};
struct ReferencePlumeFrame {
    std::vector<ReferencePlumeVertex> vertices;
    // Fixed authored dimensions, including the anchor emitter scale. They do
    // not follow the animated envelope: fitting it every frame would erase
    // the author's length/width keyframes.
    double length=1,width=1;
    Vec2d bounds_min{},bounds_max{};
};
inline std::string reference_plume_route(const Json& document,const std::string& fuel,bool main){
    const auto& routes=document.at("routes").at(main?"main":"rcs");auto found=routes.find(fuel);return found==routes.end()?std::string():found->get<std::string>();
}
inline void validate_reference_plumes(const Json& document){
    if(text(document,"schema")!="moonflight.reference-exhaust.v1"||document.at("profiles").size()!=15)throw std::runtime_error("Incomplete authored plume set");
    for(const auto& item:document.at("profiles").items()){
        const auto& plume=item.value().at("plume");validate_plume(plume);
        if(text(item.value(),"sourceSHA256").size()!=64)throw std::runtime_error("Invalid authored plume reference");
    }
    for(const auto& family:document.at("routes"))for(const auto& route:family.items())if(!document.at("profiles").contains(route.value().get<std::string>()))throw std::runtime_error("Unknown exhaust profile route");
}
inline ReferencePlumeFrame reference_plume_frame(const Json& profile,double time,int samples){
    // Evaluate the unmodified editor program, including every emitter/layer.
    // Only its connection anchor's rigid transform is removed from the
    // evaluated points; relative emitter layout, scales and animation remain.
    const auto& plume=profile.at("plume");const auto frame=plume_frame(plume,time,samples);ReferencePlumeFrame out;
    Vec2d anchor;double angle=0,emitter_scale=1;
    if(!plume["emitters"].empty()){const auto& e=plume["emitters"][0];anchor={number(e,"x"),number(e,"y")};angle=number(e,"angle")*PI/180;emitter_scale=number(e,"scale");}
    double gas_width=0,particle_width=0,length=0;
    for(const auto& layer:plume["layers"])if(flag(layer,"enabled")){length=std::max(length,number(layer,"lengthM"));if(text(layer,"type")=="gas")gas_width=std::max(gas_width,number(layer,"widthM"));else particle_width=std::max(particle_width,number(layer,"widthM"));}
    out.width=(gas_width>0?gas_width:particle_width)*emitter_scale;out.length=length*emitter_scale;
    if(out.width<=0)out.width=1;if(out.length<=0)out.length=1;
    out.vertices.reserve(size_t(number(frame,"gasQuads"))*6+size_t(number(frame,"particleCount"))*48);
    auto vertex=[&](Vec2d point,const Json& color){point=rotate(point-anchor,-angle);out.bounds_min.x=std::min(out.bounds_min.x,point.x);out.bounds_min.y=std::min(out.bounds_min.y,point.y);out.bounds_max.x=std::max(out.bounds_max.x,point.x);out.bounds_max.y=std::max(out.bounds_max.y,point.y);out.vertices.push_back({point,{float(color[0].get<double>()),float(color[1].get<double>()),float(color[2].get<double>()),float(color[3].get<double>())}});};
    // Match the editor compositor: all halos behind gas, then particles.
    for(int pass=0;pass<3;++pass)for(const auto& emitter:frame["emitters"])for(const auto& layer:emitter["layers"]){
        if(pass==1){for(const auto& strip:layer["strips"])for(int index:{0,1,2,0,2,3}){const auto& point=strip["points"][index];vertex({number(point,"x"),number(point,"y")},strip["colors"][index]);}continue;}
        for(const auto& particle:layer["particles"]){const auto& point=particle["position"],rgb=particle["color"];const Vec2d at{number(point,"x"),number(point,"y")};
            const bool halo=pass==0;const double radius=number(particle,halo?"glowRadius":"radius"),alpha=number(particle,halo?"glowAlpha":"alpha");if(halo&&alpha<=0)continue;
            for(int i=0;i<8;++i){vertex(at,Json::array({rgb[0],rgb[1],rgb[2],alpha}));for(int j:{i,i+1})vertex(at+Vec2d{std::cos(j*PI/4),std::sin(j*PI/4)}*radius,Json::array({rgb[0],rgb[1],rgb[2],0.}));}
        }
    }return out;
}
inline double reference_plume_scale(const ReferencePlumeFrame& frame,const Json& outlet){return 2*number(outlet,"radius")/frame.width;}
inline Vec2d reference_plume_position(Vec2d point,const ReferencePlumeFrame& frame,const Json& outlet){
    const double scale=reference_plume_scale(frame,outlet);
    // Editor Y points down; runtime physical Y points up. The author emitter
    // transform is replaced once by the real outlet transform, never added.
    // One common scale fits the connection opening. Axial length, spreading,
    // spatial noise and relative layers retain the exact authored proportions.
    return Vec2d{number(outlet,"x"),number(outlet,"y")}+rotate({point.x*scale,-point.y*scale},number(outlet,"angle"));
}
inline double reference_plume_sample_time(double time){
    if(!std::isfinite(time))throw std::invalid_argument("Invalid authored plume time");
    // Match the editor preview's30Hz clock, without replacing the author's
    // loop by a fixed number of normalized phases. Preserve huge finite times.
    return std::abs(time)>std::numeric_limits<double>::max()/30?time:std::floor(time*30)/30;
}
inline int64_t reference_plume_phase(const Json& profile,double time){
    const double loop=number(profile.at("plume"),"loopSeconds"),sample=reference_plume_sample_time(time);double phase=std::fmod(sample,loop);if(phase<0)phase+=loop;
    // Cache identity only; the sampler receives the actual editor time. A
    // value near the upper endpoint must not alias the distinct start frame.
    return int64_t(std::llround(phase/loop*1e9));
}
inline Json reference_kkv_main_outlet(const Json& spec){const auto geometry=kkv_visual_geometry(spec,"kinetic",false);double x=INFINITY,radius=0;for(const auto& triangle:geometry.triangles)for(const auto& vertex:triangle)if(vertex.material==KkvMaterial::Nozzle)x=std::min(x,vertex.point.x);for(const auto& triangle:geometry.triangles)for(const auto& vertex:triangle)if(vertex.material==KkvMaterial::Nozzle&&std::abs(vertex.point.x-x)<1e-8)radius=std::max(radius,std::abs(vertex.point.y));if(!std::isfinite(x)||radius<=0)throw std::runtime_error("KKV nozzle has no physical outlet");return {{"x",x},{"y",0.},{"angle",PI},{"radius",radius}};}
}
