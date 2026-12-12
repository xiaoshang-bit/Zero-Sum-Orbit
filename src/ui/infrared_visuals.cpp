#include "infrared_visuals.hpp"
#include "engine_indexed_mesh.hpp"
#include <set>
#include <stdexcept>
namespace godot {
using namespace moonflight;
namespace {
using M=InfraredMaterial;
double cross(Vec2d a,Vec2d b){return a.x*b.y-a.y*b.x;}
struct Builder {
    std::vector<NtrVisualTriangle> triangles;bool detail;
    NtrVisualVertex vertex(Vec2d p,M material,double nx=0,double ny=0,double nz=1)const{return {p,p.x,p.y,-4.+ny,60+int(material),nx/std::max(.02,nz)};}
    void triangle(NtrVisualVertex a,NtrVisualVertex b,NtrVisualVertex c){if(std::abs(cross(b.point-a.point,c.point-a.point))>1e-16)triangles.push_back({a,b,c});}
    void quad(NtrVisualVertex a,NtrVisualVertex b,NtrVisualVertex c,NtrVisualVertex d){triangle(a,b,c);triangle(a,c,d);}
    void polygon(const InfraredPatch& patch){
        auto points=patch.points;if(points.size()<3)return;double area=0;for(size_t i=0;i<points.size();++i)area+=cross(points[i],points[(i+1)%points.size()]);if(area<0)std::reverse(points.begin(),points.end());
        auto v=[&](Vec2d p){return vertex(p,patch.material,patch.nx,patch.ny,patch.nz);};
        auto inside=[](Vec2d p,Vec2d a,Vec2d b,Vec2d c){return cross(b-a,p-a)>=-1e-12&&cross(c-b,p-b)>=-1e-12&&cross(a-c,p-c)>=-1e-12;};
        for(size_t guard=0;points.size()>3&&guard<256;++guard){bool found=false;for(size_t i=0;i<points.size();++i){size_t previous=(i+points.size()-1)%points.size(),next=(i+1)%points.size();auto a=points[previous],b=points[i],c=points[next];if(cross(b-a,c-b)<=1e-14)continue;bool blocked=false;for(size_t j=0;j<points.size();++j)if(j!=previous&&j!=i&&j!=next&&inside(points[j],a,b,c)){blocked=true;break;}if(blocked)continue;triangle(v(a),v(b),v(c));points.erase(points.begin()+i);found=true;break;}if(!found)throw std::runtime_error("Invalid infrared source panel contour");}
        if(points.size()==3)triangle(v(points[0]),v(points[1]),v(points[2]));
    }
    void tube(const InfraredTube& tube){
        const auto& p=tube.points;if(p.size()<2)return;std::vector<Vec2d> normals;normals.reserve(p.size());for(size_t i=0;i<p.size();++i){auto t=i==0?p[1]-p[0]:i+1==p.size()?p[i]-p[i-1]:p[i+1]-p[i-1];double length=t.length();normals.push_back(length>1e-12?Vec2d{-t.y/length,t.x/length}:Vec2d{0,1});}
        const int bands=detail?6:3;for(size_t i=1;i<p.size();++i)for(int k=0;k<bands;++k){double a=-std::cos(PI*k/bands),b=-std::cos(PI*(k+1)/bands);auto v=[&](size_t j,double f){auto n=normals[j];return vertex(p[j]+n*(tube.radius*f),tube.material,n.x*f*.92,n.y*f*.92,std::sqrt(std::max(.01,1-f*f*.8464)));};quad(v(i-1,a),v(i,a),v(i,b),v(i-1,b));}
    }
    void disc(const InfraredDisc& disc){
        const int count=detail?64:32;for(int i=0;i<count;++i){double a=2*PI*i/count,b=2*PI*(i+1)/count;auto v=[&](double angle,double radius){Vec2d n{std::cos(angle),std::sin(angle)};double f=radius/std::max(1e-12,disc.radius),curve=std::clamp(disc.curvature,0.,.94);return vertex(disc.center+n*radius,disc.material,n.x*f*curve,n.y*f*curve,std::sqrt(std::max(.01,1-f*f*curve*curve)));};if(disc.inner>0)quad(v(a,disc.inner),v(a,disc.radius),v(b,disc.radius),v(b,disc.inner));else triangle(vertex(disc.center,disc.material),v(a,disc.radius),v(b,disc.radius));}
    }
    void bolt(const InfraredFastener& fastener){
        const int segments=detail?10:6;auto circle=[&](double radius,M material){for(int i=0;i<segments;++i){double a=2*PI*i/segments,b=2*PI*(i+1)/segments;triangle(vertex(fastener.center,material),vertex(fastener.center+Vec2d{std::cos(a),std::sin(a)}*radius,material),vertex(fastener.center+Vec2d{std::cos(b),std::sin(b)}*radius,material));}};circle(fastener.radius*1.12,M::GrayPaint);circle(fastener.radius,M::Metal);circle(fastener.radius*.43,M::Black);
    }
    void round(const InfraredRoundBody& body){
        const auto& profile=body.profile;const int bands=detail?24:12;const auto along=rotate({1,0},body.angle),across=rotate({0,1},body.angle);
        for(size_t i=1;i<profile.size();++i){auto a=profile[i-1],b=profile[i];double span=b.x-a.x;if(span<=1e-12)continue;double slope=(b.y-a.y)/span;auto v=[&](Vec2d p,double f){double ax=-slope*.35,ny=f*.91,nz=std::sqrt(std::max(.01,1-ny*ny));auto n=along*ax+across*ny;return vertex(body.origin+rotate({p.x,p.y*f},body.angle),body.material,n.x,n.y,nz);};for(int band=0;band<bands;++band){double a0=-std::cos(PI*band/bands),a1=-std::cos(PI*(band+1)/bands);quad(v(a,a0),v(b,a0),v(b,a1),v(a,a1));}}
    }
};
}
std::vector<NtrVisualTriangle> infrared_visual_triangles(const Json& definition,bool detail,InfraredLayer layer){
    const auto& geometry=infrared_geometry(definition);Builder builder{{},detail};builder.triangles.reserve(detail?7000:2400);
    for(auto command:geometry.draw_order){const auto kind=command[0],index=command[1];
        if(kind==0){const auto& p=geometry.patches[index];if(p.layer==layer&&(detail||!p.detail))builder.polygon(p);}
        else if(kind==1){const auto& p=geometry.tubes[index];if(p.layer==layer&&(detail||!p.detail))builder.tube(p);}
        else if(kind==2){const auto& p=geometry.discs[index];if(p.layer==layer&&(detail||!p.detail))builder.disc(p);}
        else if(kind==3){const auto& p=geometry.fasteners[index];if(detail&&p.layer==layer)builder.bolt(p);}
        else if(kind==4){const auto& p=geometry.round_bodies[index];if(p.layer==layer)builder.round(p);}
    }return std::move(builder.triangles);
}
Transform2D infrared_visual_transform(const Json& definition,InfraredLayer layer,double aim){
    if(layer!=InfraredLayer::Head)return Transform2D();
    auto point=[&](Vec2d p){return infrared_layer_point(definition,layer,p,aim);};
    auto origin=point({}),x=point({1,0})-origin,y=point({0,-1})-origin;
    return Transform2D(Vector2(float(x.x),float(-x.y)),Vector2(float(y.x),float(-y.y)),Vector2(float(origin.x),float(-origin.y)));
}
std::vector<NtrVisualTriangle> posed_infrared_visual_triangles(const Json& definition,bool detail,double aim){
    const auto& geometry=infrared_geometry(definition);
    const double clamped=std::isfinite(aim)?std::clamp(aim,geometry.min_angle,geometry.max_angle):geometry.rest_aim;
    const double delta=clamped-geometry.rest_aim,cosine=std::cos(delta),sine=std::sin(delta);
    auto result=infrared_visual_triangles(definition,detail,InfraredLayer::BaseRear);
    auto head=infrared_visual_triangles(definition,detail,InfraredLayer::Head);
    for(auto& triangle:head)for(auto& vertex:triangle){
        const auto p=vertex.point-geometry.pivot;
        vertex.point=geometry.pivot+Vec2d{p.x*cosine-p.y*sine,p.x*sine+p.y*cosine};
    }
    auto front=infrared_visual_triangles(definition,detail,InfraredLayer::BaseFront);
    result.reserve(result.size()+head.size()+front.size());
    result.insert(result.end(),head.begin(),head.end());
    result.insert(result.end(),front.begin(),front.end());
    return result;
}
std::string infrared_geometry_cache_key(const Json& definition,bool detail){return "infrared:"+text(definition,"infraredVariant")+":"+Json(number(definition,"width")).dump()+":"+Json(number(definition,"height")).dump()+":"+(detail?"detail":"plain");}
std::string infrared_material_shader_source(){return R"INFRARED(
// 60..68: opaque infrared optical hardware. Open truss/baffle gaps are real
// mesh gaps; no shader mask or black rectangle fills their empty background.
vec4 mf_infrared_finish(int material,float axial,vec2 optical,float slope_angle){
    vec2 p=vec2(axial,optical.x);float pixel=max(length(dFdx(p)),length(dFdy(p)));
    float ny=clamp(optical.y+4.0,-.995,.995),tangent=tan(clamp(slope_angle,-1.555,1.555));
    float nz=sqrt(max(.0001,(1.0-ny*ny)/(1.0+tangent*tangent)));
    vec3 normal=normalize(vec3(tangent*nz,ny,nz));
    vec3 fine=ntr_detail(p,2700.0,4711,pixel),grain=ntr_detail(p*vec2(.04,1.0),1450.0,4721,pixel);
    if(material==5||material==6){
        vec3 folds=ntr_detail(p,46.0,4733,pixel),creases=ntr_detail(p,115.0,4751,pixel);
        vec3 foil_normal=normalize(normal+vec3((folds.yz*.32+creases.yz*.09),0.0));
        vec3 foil=material==5?vec3(.94,.59,.042):vec3(.76,.79,.82);
        vec3 reflected=ntr_reflection(foil_normal,.21);
        return vec4(ntr_display(foil*(reflected*.93+vec3(.11))*(.93+.14*folds.x)),1.0);
    }
    if(material==4){
        float edge=pow(1.0-clamp(normal.z,0.0,1.0),4.0);
        vec3 coating=mix(vec3(.007,.015,.021),vec3(.055,.022,.080),.4+.3*normal.y);
        return vec4(ntr_display(coating+ntr_reflection(normal,.095)*(.055+.14*edge)),1.0);
    }
    vec3 color=vec3(.80,.81,.82);float rough=.41;bool metal=false;
    if(material==1){color=vec3(.42,.45,.47);rough=.43;}
    if(material==2){color=vec3(.64,.67,.70);rough=.23;metal=true;}
    if(material==3){color=vec3(.012,.014,.018);rough=.56;}
    if(material==7){color=vec3(.014,.017,.021);rough=.67;}
    if(material==8)return vec4(ntr_display(vec3(.87,.90,.93)),1.0);
    vec3 reflected=ntr_reflection(normal,clamp(rough*mf_roughness_scale,.08,.92));
    float directional=material==2?.98+.035*grain.x:.985+.025*fine.x;
    if(material==7)directional*=.96+.06*ntr_weave(p,vec2(.0019,.0024),pixel);
    vec3 lit=metal?color*(reflected*.91+vec3(.07)):color*(vec3(.28+.57*max(normal.z,0.0))+reflected*.16);
    return vec4(ntr_display(lit*directional),1.0);
}
)INFRARED";}
Json infrared_visual_self_test(){
    int assertions=0;auto check=[&](bool okay,const char* why){++assertions;if(!okay)throw std::runtime_error(std::string("Infrared visual: ")+why);};Json models=Json::array();size_t reserved=0,templates=0;
    for(const char* variant:{"small","large"}){
        Json definition={{"infraredVariant",variant},{"width",std::string(variant)=="small"?1.6:3.6},{"height",std::string(variant)=="small"?1.4:3.2}};const auto& geometry=infrared_geometry(definition);size_t full_total=0,plain_total=0;std::set<int> finishes;
        for(auto layer:{InfraredLayer::BaseRear,InfraredLayer::Head,InfraredLayer::BaseFront}){
            auto full=infrared_visual_triangles(definition,true,layer),plain=infrared_visual_triangles(definition,false,layer);check(!full.empty()&&!plain.empty(),"rear bearing, optical head and foreground support are independent real meshes");full_total+=full.size();plain_total+=plain.size();
            for(const auto& triangle:full){check(std::abs(cross(triangle[1].point-triangle[0].point,triangle[2].point-triangle[0].point))>1e-16,"authored panel triangulation has no degenerate faces");for(const auto& vertex:triangle){check(std::isfinite(vertex.point.x)&&std::isfinite(vertex.point.y)&&std::isfinite(vertex.slope)&&std::isfinite(vertex.radius),"positions and optical normal encoding remain finite");check(vertex.material>=60&&vertex.material<=68,"every finish reaches the isolated infrared decoder");finishes.insert(vertex.material);}}
            for(bool detail:{false,true}){auto triangles=detail?full:plain;const auto indexed=index_engine_triangles(triangles);auto native=indexed.finish();check(native.is_valid()&&native->get_surface_count()==1,"each indexed native layer uploads as a complete bounded mesh");reserved+=indexed.reserved_bytes();++templates;}
            for(double aim:{geometry.min_angle,geometry.rest_aim,geometry.max_angle}){const auto pose=infrared_visual_transform(definition,layer,aim);for(const auto& triangle:full)for(const auto& vertex:triangle){auto expected=infrared_layer_point(definition,layer,vertex.point,aim);auto actual=pose.xform(Vector2(float(vertex.point.x),float(-vertex.point.y)));check(actual.distance_to(Vector2(float(expected.x),float(-expected.y)))<2e-5,"actual native layer transform matches physical pivot at both limits and reference pose");if(layer!=InfraredLayer::Head)check((expected-vertex.point).length()<1e-12,"both front and rear bearings remain stationary");}}
        }
        check(full_total>plain_total&&full_total<24000,"small fasteners and cable detail use bounded LOD topology");check(finishes.count(62)&&finishes.count(63)&&finishes.count(65)&&finishes.count(66),"metal black coating gold foil and silver foil all retain authored surfaces");
        auto changed=definition;changed["infraredAimAngle"]=geometry.max_angle;changed["mirrored"]=true;changed["angle"]=.8;changed["health"]=.2;check(infrared_geometry_cache_key(definition,true)==infrared_geometry_cache_key(changed,true),"aim resource state and mirror cannot manufacture new immutable meshes");
        models.push_back({{"variant",variant},{"detailedTriangles",full_total},{"plainTriangles",plain_total},{"fasteners",geometry.fasteners.size()},{"tubeRuns",geometry.tubes.size()},{"patches",geometry.patches.size()},{"layers",3},{"pivot",Json::array({geometry.pivot.x,geometry.pivot.y})},{"restAimDeg",geometry.rest_aim*180/PI}});
    }
    check(templates==12&&reserved<8*1024*1024,"all two-model three-layer two-LOD native templates fit a fixed small working set");
    return {{"passed",true},{"assertions",assertions},{"models",models},{"indexedTemplates",templates},{"indexedReservedBytes",reserved},{"cache",infrared_visual_cache_self_test()},{"scope","two supplied optical head silhouettes, opaque metal/foil hardware, real truss gaps, fixed rear/head/fixed front source order, native indexed uploads, exact physical pivot at both stops and angle-independent cache"}};
}
}
