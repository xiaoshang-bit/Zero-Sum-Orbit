#include "frame_visual_geometry.hpp"
#include "core/collision.hpp"
#include <algorithm>
#include <cmath>
namespace moonflight {
namespace {
double sample(uint64_t& state){state^=state>>12;state^=state<<25;state^=state>>27;return double((state*2685821657736338717ULL)>>11)/9007199254740992.;}
uint64_t seed(const Json& p,const Json& wound,int side){uint64_t h=1469598103934665603ULL;for(unsigned char c:text(p,"id")+"|"+std::to_string(number(wound,"fromM"))+"|"+std::to_string(number(wound,"toM"))+"|"+std::to_string(side)){h^=c;h*=1099511628211ULL;}return h?h:1;}
bool contains(const std::vector<Vec2d>& ring,Vec2d point){bool inside=false;for(size_t i=0,j=ring.size()-1;i<ring.size();j=i++){auto a=ring[j],b=ring[i];if((a.y>point.y)!=(b.y>point.y)&&point.x<(b.x-a.x)*(point.y-a.y)/(b.y-a.y)+a.x)inside=!inside;}return inside;}
}
std::string frame_visual_style(const Json& p){auto style=text(p,"frameVisualStyle");return style=="steel-truss"||style=="diagonal-brace"?style:"ring-longeron";}
bool frame_has_cladding(const Json& p){if(!is_armor_frame(p)||flag(p,"destroyed")||!flag(p,"attached",true))return false;for(const auto& layer:p.value("armor",Json::array()))if(number(layer,"thicknessMm")>0)return true;return false;}
FrameMaterialBounds frame_material_bounds(const Json& p){auto reference=armor_frame_profile(p);if(p.contains("frameTaperProfile")){reference.clear();for(const auto& n:p["frameTaperProfile"])reference.push_back({number(n,"x"),number(n,"r")});}FrameMaterialBounds out;if(reference.empty())return out;out.left=reference.front().x;out.right=reference.back().x;const double beam=number(p,"frameBeamM",.025);for(auto q:reference)out.radius=std::max(out.radius,q.y+beam*armor_frame_offset_factor(p,q.x));
    double offset=p.contains("frameLegacyProfile")?0:beam;for(const auto& layer:p.value("armor",Json::array()))offset+=(number(layer,"gapMm")+number(layer,"thicknessMm"))/1000;if(p.contains("frameLegacyProfile")){reference.clear();for(const auto& n:p["frameLegacyProfile"])reference.push_back({number(n,"x"),number(n,"r")});}for(auto q:reference){out.left=std::min(out.left,q.x);out.right=std::max(out.right,q.x);out.radius=std::max(out.radius,q.y+offset*armor_frame_offset_factor(p,q.x));}return out;}
double frame_surface_radius(const Json& p,int layer,double x,int side){
    auto radius_at=[&](int selected){auto profile=armor_frame_side_profile(p,selected,true);if(profile.size()<2)return 0.;double radius=profile.back().y;for(size_t i=1;i<profile.size();++i)if(x<=profile[i].x){auto a=profile[i-1],b=profile[i];radius=a.y+(b.y-a.y)*std::clamp((x-a.x)/std::max(1e-12,b.x-a.x),0.,1.);break;}return radius;};
    double radius=side?radius_at(side):std::max(radius_at(-1),radius_at(1));double offset=p.contains("frameLegacyProfile")?0:number(p,"frameBeamM",.025);auto layers=p.find("armor");if(layers!=p.end())for(int i=0;i<=layer&&i<int(layers->size());++i)offset+=(number((*layers)[size_t(i)],"gapMm")+number((*layers)[size_t(i)],"thicknessMm"))/1000;
    return std::max(0.,radius+offset*armor_frame_offset_factor(p,x));
}
FrameMaterialSample frame_material_sample(const Json& p,int layer,Vec2d point,double reference){FrameMaterialSample out;out.radius=frame_surface_radius(p,layer,point.x,point.y<0?-1:1);reference=std::max(1e-9,reference);out.factor=out.radius/reference;out.across=std::clamp(point.y/std::max(1e-9,out.radius),-.99999,.99999);out.circumferential=std::asin(out.across)*reference;return out;}
double frame_material_reference_radius(const Json& p,int layer){
    auto profile=armor_frame_profile(p);const auto preserved=p.find(p.contains("frameTaperProfile")?"frameTaperProfile":"frameLegacyProfile");if(preserved!=p.end()){profile.clear();for(const auto& q:*preserved)profile.push_back({number(q,"x"),number(q,"r")});}
    double offset=p.contains("frameLegacyProfile")?0:number(p,"frameBeamM",.025),radius=0;for(int i=0;i<=layer&&i<int(p.value("armor",Json::array()).size());++i){const auto& l=p["armor"][size_t(i)];offset+=(number(l,"gapMm")+number(l,"thicknessMm"))/1000;}for(auto q:profile)radius=std::max(radius,q.y+offset*armor_frame_offset_factor(p,q.x));return std::max(1e-9,radius);
}
double frame_material_meridian(const Json& p,int layer,double x,int side){
    const auto profile=armor_frame_side_profile(p,side,true);if(profile.size()<2)return x;double coordinate=profile.front().x;for(size_t i=1;i<profile.size();++i){auto a=profile[i-1],b=profile[i];const double dx=b.x-a.x,ra=frame_surface_radius(p,layer,a.x,side),rb=frame_surface_radius(p,layer,b.x,side),distance=std::hypot(dx,rb-ra);if(x<=b.x)return coordinate+std::clamp((x-a.x)/std::max(1e-12,dx),0.,1.)*distance;coordinate+=distance;}return coordinate;
}
double frame_material_slope(const Json& p,int layer,double x,int side){
    const auto profile=armor_frame_side_profile(p,side,true);for(size_t i=1;i<profile.size();++i)if(x<=profile[i].x+1e-10)return (frame_surface_radius(p,layer,profile[i].x,side)-frame_surface_radius(p,layer,profile[i-1].x,side))/std::max(1e-12,profile[i].x-profile[i-1].x);return 0;
}
// Surface material and its paint must share the exact same torn outline.
void frame_visual_torn_edge(std::vector<Vec2d>& ring,const Json& part,const std::vector<Vec2d>& profile,double length){
    if(ring.size()!=4||profile.empty()||(!flag(part,"frameTornLeft")&&!flag(part,"frameTornRight")))return;
    std::vector<Vec2d> torn;
    for(size_t j=0;j<ring.size();++j){
        const auto a=ring[j],b=ring[(j+1)%ring.size()];
        torn.push_back(a);
        const bool left=j==3&&flag(part,"frameTornLeft")&&std::abs(a.x-profile.front().x)<.15;
        const bool right=j==1&&flag(part,"frameTornRight")&&std::abs(b.x-profile.back().x)<.15;
        if(left||right)for(int k=1;k<8;++k){
            auto q=a+(b-a)*(k/8.);
            q.x+=(left?1:-1)*std::min(.06,length*.025)*(k%3==0?.25:k%2?.95:.45);
            torn.push_back(q);
        }
    }
    ring=std::move(torn);
}
std::vector<std::vector<Vec2d>> frame_visual_openings(const Json& p,int layer){
    std::vector<std::vector<Vec2d>> out;
    const auto wounds=p.find("frameDamage");
    if(wounds==p.end()||wounds->empty())return out;
    const auto profile=armor_frame_profile(p);
    if(profile.size()<2)return out;
    const int count=int(p.value("armor",Json::array()).size());
    const FrameMaterialMapping mapping(p);
    auto lost=[&](const Json& damage){
        return layer<0?flag(damage,"frameLost"):int(number(damage,"layersLost"))>=count-layer;
    };
    // Define a cut in local space. Neither the wider structural span nor the
    // short-lived spark queue may change an existing cut's outline.
    auto add=[&](const Json& site){
        const double x=number(site,"x"),y=number(site,"y")*(flag(p,"mirrored")?-1.:1.);
        const int side=y<0.?-1:1;
        const double surface=mapping.surface_radius(layer,x,side);
        const double radius=std::min(number(site,"radiusM"),surface);
        if(radius<1.e-6||x+radius<profile.front().x||x-radius>profile.back().x)return;
        const bool melt=text(site,"kind")=="laser";
        // A rim hit must open the skin it contacted, including stand-off
        // gaps. Project to a deeper layer only when that layer is also lost.
        const double cy=std::clamp(y,-surface,surface);
        uint64_t rng=1469598103934665603ULL;
        for(unsigned char c:std::to_string(x)+"|"+std::to_string(y)){rng^=c;rng*=1099511628211ULL;}
        const int sides=melt?24:16;
        std::vector<Vec2d> contour;contour.reserve(sides);
        for(int k=0;k<sides;++k){
            const double theta=2.*PI*k/sides;
            const double size=radius*(1.-(melt?.048:.23)*sample(rng));
            contour.push_back({x+size*std::cos(theta),cy+size*std::sin(theta)});
        }
        auto hull=collision_convex_hull(contour);
        if(hull.size()>=3)out.push_back(std::move(hull));
    };
    const bool persistent=p.contains("cppFrameOpenings");
    const auto& sites=armor_frame_openings(p);
    if(persistent)for(const auto& site:sites)if(lost(site))add(site);
    for(const auto& wound:*wounds){
        if(!lost(wound))continue;
        // Only true whole-section thermal failure and old saves with no
        // contact information use the historical axial-span representation.
        if(persistent&&!flag(wound,"thermal"))continue;
        double a=std::max(profile.front().x,number(wound,"fromM")),b=std::min(profile.back().x,number(wound,"toM"));
        if(b-a<1e-7)continue;
        const int side=int(number(wound,"side"));
        const auto first=out.size();
        if(!persistent&&!flag(wound,"thermal"))for(const auto& site:sites){
            if(!flag(site,"frameLocal")||!flag(site,"penetrated"))continue;
            const double cx=number(site,"x"),y=number(site,"y")*(flag(p,"mirrored")?-1.:1.);
            if(cx>=a-1.e-7&&cx<=b+1.e-7&&side*y>=0.)add(site);
        }
        if(out.size()!=first)continue;
        const double x=(a+b)/2,extent=(b-a)/2,depth=layer<0?1.:.83+.17*(layer+1)/std::max(1,count);
        const bool broad=side==0||flag(wound,"thermal");
        const double r=std::max(.01,mapping.surface_radius(layer,x,side));
        const double ry=broad?r*1.42:std::min(r*.86,extent),cy=broad?0.:side*(r-ry*.64);
        auto state=seed(p,wound,side);std::vector<Vec2d> points;
        for(int i=0;i<20;++i){double angle=2*PI*i/20,rough=.77+.23*sample(state);points.push_back({std::clamp(x+std::cos(angle)*extent*depth*rough,a,b),cy+std::sin(angle)*ry*depth*rough});}
        auto hull=collision_convex_hull(points);if(hull.size()>=3)out.push_back(std::move(hull));
    }return out;
}
bool frame_visual_cover_contains(const Json& p,Vec2d point){
    if(!is_armor_frame(p)||flag(p,"destroyed")||!flag(p,"attached",true))return false;
    auto found=p.find("armor");if(found==p.end()||!found->is_array()||found->empty())return false;const auto& layers=*found;
    // Reject another frame's projected envelope before any hole generation.
    // Intact frames need no Json clone, triangulation or polygon allocation.
    std::vector<Vec2d> profile=armor_frame_side_profile(p,point.y<0?-1:1,true);
    if(profile.size()<2||point.x<profile.front().x||point.x>profile.back().x)return false;double r=0;for(size_t i=1;i<profile.size();++i)if(point.x<=profile[i].x){auto a=profile[i-1],b=profile[i];r=a.y+(b.y-a.y)*std::clamp((point.x-a.x)/std::max(1e-9,b.x-a.x),0.,1.);break;}
    const double factor=armor_frame_offset_factor(p,point.x);double offset=p.contains("frameLegacyProfile")?0:number(p,"frameBeamM",.025);for(size_t i=0;i<layers.size();++i){const double inner=offset+number(layers[i],"gapMm")/1000;offset=inner+number(layers[i],"thicknessMm")/1000;const double coverage=offset;if(number(layers[i],"thicknessMm")<=0||std::abs(point.y)>r+coverage*factor+1e-8)continue;
        bool candidate=p.contains("cppFrameOpenings");auto damage=p.find("frameDamage");if(damage!=p.end())for(const auto& wound:*damage)if(point.x>=number(wound,"fromM")&&point.x<=number(wound,"toM")&&number(wound,"layersLost")>=int(layers.size())-int(i)){candidate=true;break;}
        if(!candidate)return true;bool covered=true;for(const auto& hole:frame_visual_openings(p,int(i)))if(contains(hole,point)){covered=false;break;}if(covered)return true;
    }return false;
}
}

namespace moonflight {
FrameMaterialMapping::FrameMaterialMapping(const Json& part):part_(part){
    for(int side:{-1,1,0})profiles_[side_index(side)]=armor_frame_side_profile(part,side,true);
    double current=part.contains("frameLegacyProfile")?0:number(part,"frameBeamM",.025);
    offsets_.push_back(current);
    if(auto at=part.find("armor");at!=part.end())for(const auto& item:*at){
        current+=(number(item,"gapMm")+number(item,"thicknessMm"))/1000;
        offsets_.push_back(current);
    }
    const auto fallback=default_armor_frame_nodes();
    const Json& nodes=part.contains("frameTaperProfile")?part.at("frameTaperProfile"):part.contains("frameNodes")?part.at("frameNodes"):fallback;
    if(nodes.size()>=2){
        const auto& a=nodes.front();const auto& b=nodes[1];
        const auto& z=nodes.back();const auto& y=nodes[nodes.size()-2];
        taper_left_=!flag(a,"base")&&number(a,"r")==0&&!flag(a,"frameCut");
        taper_right_=!flag(z,"base")&&number(z,"r")==0&&!flag(z,"frameCut");
        left_=number(a,"x");right_=number(z,"x");
        left_span_=std::max(.001,number(b,"x")-number(a,"x"));
        right_span_=std::max(.001,number(z,"x")-number(y,"x"));
    }
}
double FrameMaterialMapping::offset(int index) const {
    if(index<0)return offsets_.front();
    return offsets_[std::min(size_t(index)+1,offsets_.size()-1)];
}
double FrameMaterialMapping::factor(double x) const {
    double value=1;
    if(taper_left_)value=std::min(value,std::clamp((x-left_)/left_span_,0.,1.));
    if(taper_right_)value=std::min(value,std::clamp((right_-x)/right_span_,0.,1.));
    return value;
}
double FrameMaterialMapping::radius(double amount,double x,int side) const {
    auto at=[&](int selected){const auto& profile=profiles_[side_index(selected)];
        if(profile.size()<2)return 0.;
        double value=profile.back().y;
        for(size_t i=1;i<profile.size();++i)if(x<=profile[i].x){
            const auto a=profile[i-1],b=profile[i];
            value=a.y+(b.y-a.y)*std::clamp((x-a.x)/std::max(1e-12,b.x-a.x),0.,1.);break;
        }return value;
    };
    const double value=side?at(side):std::max(at(-1),at(1));
    return std::max(0.,value+amount*factor(x));
}
double FrameMaterialMapping::surface_radius(int index,double x,int side) const {
    return radius(offset(index),x,side);
}
const FrameMaterialMapping::Layer& FrameMaterialMapping::layer(int index) const {
    auto found=layers_.find(index);if(found!=layers_.end())return found->second;
    Layer result;result.offset=offset(index);
    // Reference-radius selection also supports preserved taper and legacy data.
    result.reference=frame_material_reference_radius(part_,index);
    for(int side:{-1,1,0}){
        const auto slot=side_index(side);const auto& points=profiles_[slot];
        auto& distance=result.distance[slot];auto& coordinate=result.coordinate[slot];
        distance.resize(points.size());coordinate.resize(points.size());
        if(points.size()<2)continue;
        double current=points.front().x;
        for(size_t i=1;i<points.size();++i){
            const auto a=points[i-1],b=points[i];const double dx=b.x-a.x;
            const double ra=radius(result.offset,a.x,side),rb=radius(result.offset,b.x,side);
            const double length=std::hypot(dx,rb-ra);
            coordinate[i]=current;distance[i]=length;current+=length;
        }
        coordinate[0]=current;
    }
    return layers_.emplace(index,std::move(result)).first->second;
}
FrameMaterialMapping::Sample FrameMaterialMapping::sample(int index,double x,int side) const {
    const auto& material=layer(index);const auto slot=side_index(side);
    const auto& points=profiles_[slot];
    Sample result;result.reference=material.reference;result.radius=radius(material.offset,x,side);
    if(points.size()<2){result.meridian=x;return result;}
    for(size_t i=1;i<points.size();++i)if(x<=points[i].x){
        const auto a=points[i-1],b=points[i];const double dx=b.x-a.x;
        result.meridian=material.coordinate[slot][i]+std::clamp((x-a.x)/std::max(1e-12,dx),0.,1.)*material.distance[slot][i];
        return result;
    }
    result.meridian=material.coordinate[slot][0];return result;
}
}
