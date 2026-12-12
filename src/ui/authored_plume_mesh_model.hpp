#pragma once
#include "reference_plume_model.hpp"
#include "plume_throttle_model.hpp"
#include <map>
namespace moonflight {
// The real editor compositor, with only the extra transport attributes needed
// to vary delivered thrust without rebuilding or resampling an authored frame.
struct AuthoredPlumeVertex {
    Vec2d point,emitter_local;
    double layer_length=1;
    std::array<double,4> emitter_pose{}; // cos*scale,sin*scale,anchor-local X,Y
    std::array<float,4> color{};
};
struct AuthoredPlumeModel {ReferencePlumeFrame root;std::vector<AuthoredPlumeVertex> vertices;};
inline AuthoredPlumeModel authored_plume_model(const Json& profile,double time,int samples=32){
    const auto& plume=profile.at("plume");const auto frame=plume_frame(plume,time,samples);AuthoredPlumeModel out;
    Vec2d anchor;double anchor_angle=0,anchor_scale=1;
    if(!plume.at("emitters").empty()){const auto& e=plume.at("emitters")[0];anchor={number(e,"x"),number(e,"y")};anchor_angle=number(e,"angle")*PI/180;anchor_scale=number(e,"scale");}
    double gas_width=0,particle_width=0,length=0;std::map<std::string,const Json*> layers;
    for(const auto& l:plume.at("layers")){layers.emplace(text(l,"id"),&l);if(flag(l,"enabled")){length=std::max(length,number(l,"lengthM"));auto& width=text(l,"type")=="gas"?gas_width:particle_width;width=std::max(width,number(l,"widthM"));}}
    out.root.width=(gas_width>0?gas_width:particle_width)*anchor_scale;out.root.length=length*anchor_scale;if(out.root.width<=0)out.root.width=1;if(out.root.length<=0)out.root.length=1;
    out.vertices.reserve(size_t(number(frame,"gasQuads"))*6+size_t(number(frame,"particleCount"))*48);
    for(int pass=0;pass<3;++pass)for(size_t emitter_index=0;emitter_index<frame.at("emitters").size();++emitter_index){
        const auto& source=plume.at("emitters").at(emitter_index);const auto& emitted=frame.at("emitters").at(emitter_index);const Vec2d at{number(source,"x"),number(source,"y")};const double angle=number(source,"angle")*PI/180,scale=number(source,"scale");const auto offset=rotate(at-anchor,-anchor_angle);const std::array<double,4> pose={std::cos(angle-anchor_angle)*scale,std::sin(angle-anchor_angle)*scale,offset.x,offset.y};
        for(const auto& layer:emitted.at("layers")){
            const auto& definition=*layers.at(text(layer,"id"));const double layer_length=std::max(1e-12,number(definition,"lengthM")*number(frame.at("envelope"),"length"));
            auto vertex=[&](Vec2d world,std::array<float,4> color){const auto point=rotate(world-anchor,-anchor_angle),local=rotate(world-at,-angle)/scale;out.root.bounds_min.x=std::min(out.root.bounds_min.x,point.x);out.root.bounds_min.y=std::min(out.root.bounds_min.y,point.y);out.root.bounds_max.x=std::max(out.root.bounds_max.x,point.x);out.root.bounds_max.y=std::max(out.root.bounds_max.y,point.y);out.vertices.push_back({point,local,layer_length,pose,color});};
            if(pass==1){for(const auto& strip:layer.at("strips"))for(int index:{0,1,2,0,2,3}){const auto& p=strip.at("points")[index];const auto& c=strip.at("colors")[index];vertex({number(p,"x"),number(p,"y")},{float(c[0].get<double>()),float(c[1].get<double>()),float(c[2].get<double>()),float(c[3].get<double>())});}continue;}
            for(const auto& particle:layer.at("particles")){const auto& p=particle.at("position");const auto& c=particle.at("color");const Vec2d center{number(p,"x"),number(p,"y")};const bool halo=pass==0;const double radius=number(particle,halo?"glowRadius":"radius"),alpha=number(particle,halo?"glowAlpha":"alpha");if(halo&&alpha<=0)continue;std::array<float,4> color={float(c[0].get<double>()),float(c[1].get<double>()),float(c[2].get<double>()),float(alpha)},edge=color;edge[3]=0;for(int i=0;i<8;++i){vertex(center,color);for(int j:{i,i+1})vertex(center+Vec2d{std::cos(j*PI/4),std::sin(j*PI/4)}*radius,edge);}}
        }
    }return out;
}
inline Vec2d authored_plume_transport(const AuthoredPlumeVertex& vertex,const PlumeThrottleResponse& response){
    if(response.level==1)return vertex.point;
    const auto local=plume_throttle_point(vertex.emitter_local,vertex.layer_length,response);const auto& p=vertex.emitter_pose;
    return {p[2]+p[0]*local.x-p[1]*local.y,p[3]+p[1]*local.x+p[0]*local.y};
}
inline uint8_t authored_plume_color_byte(float value){return uint8_t(std::clamp(value,0.f,1.f)*255.f);}
}
