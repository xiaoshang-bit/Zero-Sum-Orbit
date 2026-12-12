#include "ciws_visuals.hpp"
#include "shadow_union_backend.hpp"
#include <set>
#include <cstring>
#include <stdexcept>
namespace godot {
using namespace moonflight;
namespace {
using M=CiwsMaterial;
double cross(Vec2d a,Vec2d b){return a.x*b.y-a.y*b.x;}
struct Builder {
    std::vector<NtrVisualTriangle> triangles;bool detail;
    NtrVisualVertex vertex(Vec2d p,M m,double nx=0,double ny=0,double nz=1)const{return {p,p.x,p.y,-4.+ny,23+int(m),nx/std::max(.02,nz)};}
    void triangle(NtrVisualVertex a,NtrVisualVertex b,NtrVisualVertex c){if(std::abs(cross(b.point-a.point,c.point-a.point))>1e-16)triangles.push_back({a,b,c});}
    void quad(NtrVisualVertex a,NtrVisualVertex b,NtrVisualVertex c,NtrVisualVertex d){triangle(a,b,c);triangle(a,c,d);}
    void polygon(const CiwsPatch& patch){
        auto p=patch.points;if(p.size()<3)return;double area=0;for(size_t i=0;i<p.size();++i)area+=cross(p[i],p[(i+1)%p.size()]);if(area<0)std::reverse(p.begin(),p.end());
        auto v=[&](Vec2d q){return vertex(q,patch.material,patch.nx,patch.ny,patch.nz);};auto inside=[](Vec2d q,Vec2d a,Vec2d b,Vec2d c){return cross(b-a,q-a)>=-1e-12&&cross(c-b,q-b)>=-1e-12&&cross(a-c,q-c)>=-1e-12;};
        for(size_t guard=0;p.size()>3&&guard<256;++guard){bool found=false;for(size_t i=0;i<p.size();++i){size_t before=(i+p.size()-1)%p.size(),after=(i+1)%p.size();auto a=p[before],b=p[i],c=p[after];if(cross(b-a,c-b)<=1e-14)continue;bool blocked=false;for(size_t j=0;j<p.size();++j)if(j!=before&&j!=i&&j!=after&&inside(p[j],a,b,c)){blocked=true;break;}if(blocked)continue;triangle(v(a),v(b),v(c));p.erase(p.begin()+i);found=true;break;}if(!found)throw std::runtime_error("Invalid CIWS panel contour");}if(p.size()==3)triangle(v(p[0]),v(p[1]),v(p[2]));
    }
    void disc(const CiwsDisc& disc){
        const int count=detail?48:24;const double inner=disc.inner,curve=std::clamp(disc.curvature,0.,.94);for(int i=0;i<count;++i){const double a=2*PI*i/count,b=2*PI*(i+1)/count;Vec2d na{std::cos(a),std::sin(a)},nb{std::cos(b),std::sin(b)};auto v=[&](Vec2d n,double r){double fraction=r/std::max(1e-9,disc.radius);return vertex(disc.center+n*r,disc.material,n.x*fraction*curve,n.y*fraction*curve,std::sqrt(std::max(.01,1-fraction*fraction*curve*curve)));};if(inner>0)quad(v(na,inner),v(na,disc.radius),v(nb,disc.radius),v(nb,inner));else triangle(vertex(disc.center,disc.material),v(na,disc.radius),v(nb,disc.radius));}
    }
    void tube(const CiwsTube& tube){
        const auto& p=tube.points;if(p.size()<2)return;std::vector<Vec2d> normals;for(size_t i=0;i<p.size();++i){Vec2d t=i==0?p[1]-p[0]:i+1==p.size()?p[i]-p[i-1]:p[i+1]-p[i-1];double len=t.length();normals.push_back(len>1e-12?Vec2d{-t.y/len,t.x/len}:Vec2d{0,1});}
        int bands=detail?6:3;for(size_t i=1;i<p.size();++i)for(int k=0;k<bands;++k){double a=-std::cos(PI*k/bands),b=-std::cos(PI*(k+1)/bands);auto v=[&](size_t j,double f){const auto n=normals[j];return vertex(p[j]+n*(tube.radius*f),tube.material,n.x*f*.92,n.y*f*.92,std::sqrt(std::max(.01,1-f*f*.8464)));};quad(v(i-1,a),v(i,a),v(i,b),v(i-1,b));}
    }
    void bolt(const CiwsFastener& f){int segments=detail?12:6;auto polygon=[&](double radius,M material){for(int i=0;i<segments;++i){const auto a=2*PI*i/segments,b=2*PI*(i+1)/segments;triangle(vertex(f.center,material),vertex(f.center+Vec2d{std::cos(a),std::sin(a)}*radius,material),vertex(f.center+Vec2d{std::cos(b),std::sin(b)}*radius,material));}};polygon(f.radius*1.13,M::GrayPaint);polygon(f.radius,M::Steel);polygon(f.radius*.40,M::Recess);}
    void round(const CiwsRoundBody& body){
        const auto& p=body.profile;const int bands=detail?20:10;for(size_t i=1;i<p.size();++i){const auto a=p[i-1],b=p[i];const double span=b.x-a.x;if(span<=1e-12)continue;double slope=(b.y-a.y)/span;auto v=[&](Vec2d q,double f){const Vec2d transverse=rotate({0,1},body.angle),along=rotate({1,0},body.angle);double ny=f*.87,nz=std::sqrt(std::max(.02,1-f*f*.7569));double ax=-slope*.18;nz=std::sqrt(std::max(.01,nz*nz-ax*ax));return vertex(body.origin+rotate({q.x,q.y*f},body.angle),body.material,transverse.x*ny+along.x*ax,transverse.y*ny+along.y*ax,nz);};for(int k=0;k<bands;++k){double f0=-std::cos(PI*k/bands),f1=-std::cos(PI*(k+1)/bands);quad(v(a,f0),v(b,f0),v(b,f1),v(a,f1));}}
    }
};
}
std::vector<NtrVisualTriangle> ciws_visual_triangles(const Json& definition,bool detail,CiwsLayer layer){
    const auto& g=ciws_geometry(definition);Builder b{{},detail};b.triangles.reserve(detail?6000:2200);
    // Fixed rear -> moving assembly -> fixed front are submitted as separate
    // meshes. Within each layer the authored order keeps collars and supports.
    for(const auto& command:g.draw_order){const auto kind=command[0],index=command[1];
        if(kind==0){const auto& p=g.patches[index];if(p.layer==layer&&(!p.detail||detail))b.polygon(p);}
        else if(kind==1){const auto& p=g.tubes[index];if(p.layer==layer&&(!p.detail||detail))b.tube(p);}
        else if(kind==2){const auto& p=g.discs[index];if(p.layer==layer&&(!p.detail||detail))b.disc(p);}
        else if(kind==3){const auto& p=g.fasteners[index];if(detail&&p.layer==layer)b.bolt(p);}
        else if(kind==4){const auto& p=g.round_bodies[index];if(p.layer==layer)b.round(p);}
    }
    return std::move(b.triangles);
}
std::vector<NtrVisualTriangle> ciws_barrel_visual_triangles(const Json& definition,bool detail){
    const auto& g=ciws_geometry(definition);Builder b{{},detail};const auto axis=g.muzzle-g.pivot;const double reach=axis.length();
    if(reach<=1e-9)return {};
    const auto direction=axis/reach;
    for(const auto& tube:g.tubes){
        if(tube.layer!=CiwsLayer::Elevating||(tube.material!=M::Gunmetal&&tube.material!=M::Steel)||tube.points.size()<2||(tube.detail&&!detail))continue;
        const auto span=tube.points.back()-tube.points.front(),middle=(tube.points.front()+tube.points.back())*.5;
        if(std::abs(span.dot(direction))<reach*.20||(middle-g.pivot).dot(direction)<reach*.10)continue;
        b.tube(tube);
    }
    // The long Millennium tube continues beneath its painted casing. Remove
    // covered sections so local heat never reveals a barrel through the shell.
    std::vector<moonflight::visual::ShadowRing> covers;
    for(const auto& patch:g.patches)if(patch.layer==CiwsLayer::Elevating&&patch.material!=M::Gunmetal&&patch.material!=M::Steel){moonflight::visual::ShadowRing ring;for(auto p:patch.points)ring.push_back({float(p.x),float(p.y)});covers.push_back(std::move(ring));}
    if(covers.empty())return std::move(b.triangles);
    moonflight::visual::ShadowRegion region;moonflight::visual::ShadowGeometryFailure failure;
    if(!moonflight::visual::shadow_union(covers,region,failure))throw std::runtime_error("CIWS barrel casing mask failed");
    std::vector<NtrVisualTriangle> result;
    for(const auto& triangle:b.triangles){moonflight::visual::ShadowRing source;for(const auto& v:triangle)source.push_back({float(v.point.x),float(v.point.y)});std::vector<moonflight::visual::ShadowTriangle> clipped;
        if(!moonflight::visual::shadow_subtract_triangles(source,region,65535,clipped,failure))throw std::runtime_error("CIWS barrel casing clipping failed");
        for(const auto& t:clipped){NtrVisualTriangle output;for(size_t i=0;i<3;++i)output[i]={{t[i].x,t[i].y},t[i].x,t[i].y,-4,25,0};result.push_back(output);}
    }
    return result;
}
std::vector<NtrVisualTriangle> ciws_dynamic_visual_triangles(const Json& definition,double aim,bool detail){
    const auto& g=ciws_geometry(definition);Builder b{{},detail};
    if(g.has_actuator){auto a=g.actuator_fixed,c=ciws_layer_point(definition,CiwsLayer::Elevating,g.actuator_moving,aim);auto middle=a+(c-a)*.54;b.tube({CiwsLayer::BaseRear,{a,middle},g.actuator_radius*1.55,M::GrayPaint});b.tube({CiwsLayer::BaseRear,{middle,c},g.actuator_radius,M::Steel});}
    return std::move(b.triangles);
}
std::string ciws_material_shader_source(){return R"CIWS(
// 23..30: CIWS coatings and gun hardware, in physical local metres.
vec3 mf_ciws_finish(int material,float axial,vec2 optical,float slope_angle){
    vec2 p=vec2(axial,optical.x);float pixel=max(length(dFdx(p)),length(dFdy(p)));
    float ny=clamp(optical.y+4.0,-.97,.97),tangent=tan(clamp(slope_angle,-1.55,1.55));
    float nz=sqrt(max(.0001,(1.0-ny*ny)/(1.0+tangent*tangent)));
    vec3 normal=normalize(vec3(tangent*nz,ny,nz));
    vec3 grain=ntr_detail(p,1900.0,2113,pixel),fine=ntr_detail(p,4700.0,2129,pixel);
    vec3 color=vec3(.67,.69,.70);float roughness=.60,variation=.985+.025*(grain.x-.5);
    if(material==1){color=vec3(.37,.39,.40);roughness=.55;}
    if(material==2){color=vec3(.025,.029,.032);roughness=.40;variation=.97+.055*(grain.x-.5);}
    if(material==3){color=vec3(.43,.46,.48);roughness=.30;variation=.98+.045*(fine.x-.5);}
    if(material==4){color=vec3(.009,.011,.012);roughness=.82;}
    if(material==5){color=vec3(.48,.30,.075);roughness=.32;}
    if(material==6)return ntr_display(vec3(.003,.004,.0045)*(.97+.05*grain.x));
    if(material==7){color=vec3(.71,.72,.71);roughness=.77;variation=.995+.012*(fine.x-.5);}
    normal=normalize(normal+vec3(grain.y*.000035,grain.z*.000035,0.0));
    roughness=clamp(roughness*mf_roughness_scale,.20,.91);
    // Broad diffuse white paint retains shape without clipping white panels.
    vec3 reflected=ntr_reflection(normal,roughness);
    vec3 lighting=material==0||material==1||material==7?mix(vec3(.52),reflected,.63):reflected;
    return ntr_display(color*lighting*variation+vec3(.003));
}
)CIWS";}
Json ciws_visual_self_test(){
    int assertions=0;auto check=[&](bool yes,const char* why){++assertions;if(!yes)throw std::runtime_error(std::string("CIWS visual: ")+why);};Json models=Json::array();size_t reserved=0,templates=0;
    for(const char* variant:{"1130","phalanx","millennium","kashtan","railgun-sniper"}){Json d={{"ciwsVariant",variant}};const auto& g=ciws_geometry(d);size_t full_count=0,plain_count=0;std::set<int> materials;
        for(auto layer:{CiwsLayer::Magazine,CiwsLayer::BaseRear,CiwsLayer::Elevating,CiwsLayer::BaseFront}){auto full=ciws_visual_triangles(d,true,layer),plain=ciws_visual_triangles(d,false,layer);full_count+=full.size();plain_count+=plain.size();check(!full.empty(),"all four independently animated/occluding layers contain geometry");check(full.size()*3<65535,"each layer remains below hardware vertex input budget");for(const auto& t:full){auto a=t[1].point-t[0].point,b=t[2].point-t[0].point;check(std::abs(cross(a,b))>1e-16,"triangles are nondegenerate");for(const auto& v:t){check(std::isfinite(v.point.x)&&std::isfinite(v.point.y)&&std::isfinite(v.axial)&&std::isfinite(v.across)&&std::isfinite(v.radius)&&std::isfinite(v.slope),"all material normals and positions are finite");check(v.material>=23&&v.material<=30,"dedicated physical finish namespace remains isolated");materials.insert(v.material);}}
            for(const auto* mesh:{&full,&plain}){std::set<std::array<uint32_t,7>> unique;for(const auto& triangle:*mesh)for(const auto& v:triangle){std::array<float,7> payload{float(v.point.x),float(-v.point.y),0.f,float(500+v.material*2+std::atan(v.slope)*.125),float(v.axial),float(v.across),float(v.radius)};std::array<uint32_t,7> bits;std::memcpy(bits.data(),payload.data(),sizeof(bits));unique.insert(bits);}reserved+=unique.size()*144+mesh->size()*3*16;++templates;}
        }
        check(full_count>plain_count,"low LOD removes small fasteners and filtered details");check(full_count<20000,"four complete layers remain bounded");check(g.fasteners.size()>=(g.variant=="railgun-sniper"?8:31),"source-specific hardware fasteners are explicit geometry");check(materials.count(23)&&materials.count(24)&&(g.variant=="railgun-sniper"?materials.count(26):materials.count(25)),"white paint, gray bevels and physical barrel finish retained");models.push_back({{"variant",variant},{"detailedTriangles",full_count},{"plainTriangles",plain_count},{"fasteners",g.fasteners.size()},{"patches",g.patches.size()},{"tubeRuns",g.tubes.size()},{"layers",4}});
    }
    check(templates==40&&reserved<8*1024*1024,"all model/layer/LOD templates fit an eight-MiB conservative indexed CPU/GPU budget");return {{"passed",true},{"assertions",assertions},{"models",models},{"indexedTemplates",templates},{"conservativeIndexedReservedBytes",reserved},{"scope","four CIWS plus reference railgun 2D layer meshes, physical paint/radome/metal material protocol, finite normal data, detail LOD, fixed mesh budget; pitch and recess never rebuild mesh"}};
}
}
