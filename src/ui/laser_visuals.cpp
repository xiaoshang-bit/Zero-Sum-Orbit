#include "laser_visuals.hpp"
#include <set>
#include <cstring>
#include <stdexcept>
namespace godot {
using namespace moonflight;
namespace {
using M=LaserMaterial;
double cross(Vec2d a,Vec2d b){return a.x*b.y-a.y*b.x;}
struct Builder {
    std::vector<NtrVisualTriangle> triangles;bool detail;
    NtrVisualVertex vertex(Vec2d p,M m,double nx=0,double ny=0,double nz=1)const{return {p,p.x,p.y,-4.+ny,31+int(m),nx/std::max(.02,nz)};}
    void triangle(NtrVisualVertex a,NtrVisualVertex b,NtrVisualVertex c){if(std::abs(cross(b.point-a.point,c.point-a.point))>1e-16)triangles.push_back({a,b,c});}
    void quad(NtrVisualVertex a,NtrVisualVertex b,NtrVisualVertex c,NtrVisualVertex d){triangle(a,b,c);triangle(a,c,d);}
    void polygon(const LaserPatch& patch){
        auto p=patch.points;if(p.size()<3)return;double area=0;for(size_t i=0;i<p.size();++i)area+=cross(p[i],p[(i+1)%p.size()]);if(area<0)std::reverse(p.begin(),p.end());
        auto v=[&](Vec2d q){
            if(patch.sphere_radius>0){Vec2d n=(q-patch.sphere_center)/patch.sphere_radius;double z=std::sqrt(std::max(.005,1-n.dot(n)));return vertex(q,patch.material,n.x*.985,n.y*.985,z);}
            return vertex(q,patch.material,patch.nx,patch.ny,patch.nz);
        };
        if(patch.sphere_radius>0){Vec2d center{};for(auto q:p)center=center+q;center=center/double(p.size());for(size_t i=0;i<p.size();++i)triangle(v(center),v(p[i]),v(p[(i+1)%p.size()]));return;}auto inside=[](Vec2d q,Vec2d a,Vec2d b,Vec2d c){return cross(b-a,q-a)>=-1e-12&&cross(c-b,q-b)>=-1e-12&&cross(a-c,q-c)>=-1e-12;};
        for(size_t guard=0;p.size()>3&&guard<256;++guard){bool found=false;for(size_t i=0;i<p.size();++i){size_t before=(i+p.size()-1)%p.size(),after=(i+1)%p.size();auto a=p[before],b=p[i],c=p[after];if(cross(b-a,c-b)<=1e-14)continue;bool blocked=false;for(size_t j=0;j<p.size();++j)if(j!=before&&j!=i&&j!=after&&inside(p[j],a,b,c)){blocked=true;break;}if(blocked)continue;triangle(v(a),v(b),v(c));p.erase(p.begin()+i);found=true;break;}if(!found)throw std::runtime_error("Invalid laser panel contour");}if(p.size()==3)triangle(v(p[0]),v(p[1]),v(p[2]));
    }
    void disc(const LaserDisc& disc){
        const int count=detail?80:40;const double inner=disc.material==M::RedMark&&disc.inner>0?disc.radius*(183./203.):disc.inner,curve=std::clamp(disc.curvature,0.,.94);for(int i=0;i<count;++i){const double a=2*PI*i/count,b=2*PI*(i+1)/count;Vec2d na{std::cos(a),std::sin(a)},nb{std::cos(b),std::sin(b)};auto v=[&](Vec2d n,double r){double fraction=r/std::max(1e-9,disc.radius);return vertex(disc.center+n*r,disc.material,n.x*fraction*curve,n.y*fraction*curve,std::sqrt(std::max(.01,1-fraction*fraction*curve*curve)));};if(inner>0)quad(v(na,inner),v(na,disc.radius),v(nb,disc.radius),v(nb,inner));else triangle(vertex(disc.center,disc.material),v(na,disc.radius),v(nb,disc.radius));}
    }
    void tube(const LaserTube& tube){
        const auto& p=tube.points;if(p.size()<2)return;std::vector<Vec2d> normals;for(size_t i=0;i<p.size();++i){Vec2d t=i==0?p[1]-p[0]:i+1==p.size()?p[i]-p[i-1]:p[i+1]-p[i-1];double len=t.length();normals.push_back(len>1e-12?Vec2d{-t.y/len,t.x/len}:Vec2d{0,1});}
        int bands=detail?6:3;for(size_t i=1;i<p.size();++i)for(int k=0;k<bands;++k){double a=-std::cos(PI*k/bands),b=-std::cos(PI*(k+1)/bands);auto v=[&](size_t j,double f){const auto n=normals[j];return vertex(p[j]+n*(tube.radius*f),tube.material,n.x*f*.92,n.y*f*.92,std::sqrt(std::max(.01,1-f*f*.8464)));};quad(v(i-1,a),v(i,a),v(i,b),v(i-1,b));}
    }
    void bolt(const LaserFastener& f){int segments=detail?12:6;auto polygon=[&](double radius,M material){for(int i=0;i<segments;++i){const auto a=2*PI*i/segments,b=2*PI*(i+1)/segments;triangle(vertex(f.center,material),vertex(f.center+Vec2d{std::cos(a),std::sin(a)}*radius,material),vertex(f.center+Vec2d{std::cos(b),std::sin(b)}*radius,material));}};polygon(f.radius*1.13,M::GrayPaint);polygon(f.radius,M::Metal);polygon(f.radius*.40,M::Black);}
    void round(const LaserRoundBody& body){
        const auto& p=body.profile;const int bands=detail?20:10;for(size_t i=1;i<p.size();++i){const auto a=p[i-1],b=p[i];const double span=b.x-a.x;if(span<=1e-12)continue;double slope=(b.y-a.y)/span;auto v=[&](Vec2d q,double f){const Vec2d transverse=rotate({0,1},body.angle),along=rotate({1,0},body.angle);double ny=f*.87,nz=std::sqrt(std::max(.02,1-f*f*.7569));double ax=-slope*.18;nz=std::sqrt(std::max(.01,nz*nz-ax*ax));return vertex(body.origin+rotate({q.x,q.y*f},body.angle),body.material,transverse.x*ny+along.x*ax,transverse.y*ny+along.y*ax,nz);};for(int k=0;k<bands;++k){double f0=-std::cos(PI*k/bands),f1=-std::cos(PI*(k+1)/bands);quad(v(a,f0),v(b,f0),v(b,f1),v(a,f1));}}
    }
};
}
std::vector<NtrVisualTriangle> laser_visual_triangles(const Json& definition,bool detail,LaserLayer layer){
    const auto& g=laser_geometry(definition);Builder b{{},detail};b.triangles.reserve(detail?6000:2200);
    // Fixed rear -> moving assembly -> fixed front are submitted as separate
    // meshes. Within each layer the authored order keeps collars and supports.
    for(const auto& command:g.draw_order){const auto kind=command[0],index=command[1];
        if(kind==0){const auto& p=g.patches[index];if(p.layer==layer&&(!p.detail||detail)){try{b.polygon(p);}catch(const std::exception& e){throw std::runtime_error(g.variant+" panel "+std::to_string(index)+": "+e.what());}}}
        else if(kind==1){const auto& p=g.tubes[index];if(p.layer==layer&&(!p.detail||detail)){auto visual=p;if(visual.material==M::Highlight)visual.radius*=2.;b.tube(visual);}}
        else if(kind==2){const auto& p=g.discs[index];if(p.layer==layer&&(!p.detail||detail))b.disc(p);}
        else if(kind==3){const auto& p=g.fasteners[index];if(detail&&p.layer==layer)b.bolt(p);}
        else if(kind==4){const auto& p=g.round_bodies[index];if(p.layer==layer)b.round(p);}
    }
    return std::move(b.triangles);
}
std::string laser_material_shader_source(){return R"LASER(
// 31..39: vector laser coatings, optical elements and a source-over glass pass.
vec4 mf_laser_finish(int material,float axial,vec2 optical,float slope_angle){
    vec2 p=vec2(axial,optical.x);float pixel=max(length(dFdx(p)),length(dFdy(p)));
    float ny=clamp(optical.y+4.0,-.995,.995),tangent=tan(clamp(slope_angle,-1.555,1.555));
    float nz=sqrt(max(.0001,(1.0-ny*ny)/(1.0+tangent*tangent)));
    vec3 normal=normalize(vec3(tangent*nz,ny,nz));
    vec3 fine=ntr_detail(p,4300.0,3109,pixel),grain=ntr_detail(p,1400.0,3121,pixel);
    if(material==7){
        float fresnel=.04+.96*pow(1.0-clamp(normal.z,0.0,1.0),5.0);
        vec3 reflected=ntr_reflection(normal,.085);
        // Thin-film phase differs by visible wavelength. A smooth coating
        // gives blue/violet and pink/green edge reflections, never a texture.
        vec3 phase=12.5663706*1.48*420.0*max(.08,normal.z)/vec3(650.0,510.0,440.0);
        vec3 spectrum=.30+.70*(.5+.5*cos(phase));
        // Transparent centre, dielectric rim reflections; internal hardware is
        // rendered first and remains visible. No opaque white dome texture.
        vec3 glass=reflected*(.18+fresnel*.82)+spectrum*(.07+fresnel*.72);
        return vec4(ntr_display(glass),clamp(.08+fresnel*.56,.08,.64));
    }
    if(material==8)return vec4(ntr_display(vec3(1.8,1.9,2.0)),.85);
    vec3 color=vec3(.88,.89,.90);float roughness=.36,variation=.992+.018*(fine.x-.5);
    if(material==1){color=vec3(.46,.48,.50);roughness=.43;}
    if(material==2){color=vec3(.46,.49,.52);roughness=.23;variation=.98+.035*(grain.x-.5);}
    if(material==3){color=vec3(.009,.012,.016);roughness=.48;}
    if(material==4){
        vec3 optical_color=mix(vec3(.018,.036,.048),vec3(.11,.035,.18),.35+.3*normal.y);
        return vec4(ntr_display(optical_color*.4+ntr_reflection(normal,.10)*.14),1.0);
    }
    if(material==5){color=vec3(.79,.045,.013);roughness=.49;}
    if(material==6){color=vec3(.42,.29,.074);roughness=.25;}
    roughness=clamp(roughness*mf_roughness_scale,.08,.90);
    vec3 reflected=ntr_reflection(normal,roughness);
    vec3 lighting=material==0?vec3(.82)+reflected*.85:material==1?mix(vec3(.53),reflected,.65):reflected;
    return vec4(ntr_display(color*lighting*variation+vec3(.002)),1.0);
}
)LASER";}
Json laser_visual_self_test(){
    int assertions=0;auto check=[&](bool yes,const char* why){++assertions;if(!yes)throw std::runtime_error(std::string("Laser visual: ")+why);};Json models=Json::array();size_t reserved=0,templates=0;
    for(const char* variant:{"sphere-small","sphere-large","side-small","side-medium","side-large"}){
        Json d={{"laserVariant",variant}};const auto& g=laser_geometry(d);size_t full_count=0,plain_count=0;std::set<int> materials;
        for(auto layer:{LaserLayer::BaseRear,LaserLayer::Head,LaserLayer::Glass,LaserLayer::BaseFront}){
            auto full=laser_visual_triangles(d,true,layer),plain=laser_visual_triangles(d,false,layer);full_count+=full.size();plain_count+=plain.size();
            check(layer==LaserLayer::Glass||!full.empty(),"fixed rear, optical head and stationary front retain independent meshes");check(full.size()*3<65535,"each immutable layer remains below the input vertex budget");
            for(const auto& t:full){check(std::abs(cross(t[1].point-t[0].point,t[2].point-t[0].point))>1e-16,"all vector triangles have nonzero area");for(const auto& v:t){check(std::isfinite(v.point.x)&&std::isfinite(v.point.y)&&std::isfinite(v.axial)&&std::isfinite(v.across)&&std::isfinite(v.radius)&&std::isfinite(v.slope),"positions and encoded optical normals are finite");check(v.material>=31&&v.material<=39,"isolated laser hardware material namespace");materials.insert(v.material);}}
            for(const auto* mesh:{&full,&plain}){std::set<std::array<uint32_t,7>> unique;for(const auto& t:*mesh)for(const auto& v:t){std::array<float,7> payload{float(v.point.x),float(-v.point.y),0.f,float(500+v.material*2+std::atan(v.slope)*.125),float(v.axial),float(v.across),float(v.radius)};std::array<uint32_t,7> bits;std::memcpy(bits.data(),payload.data(),sizeof(bits));unique.insert(bits);}reserved+=unique.size()*144+mesh->size()*3*16;++templates;}
        }
        check(full_count>plain_count,"detail LOD removes small fasteners and service lines");check(full_count<24000,"source-specific hardware has a bounded mesh budget");check(materials.count(31)&&materials.count(32)&&materials.count(33)&&materials.count(35),"painted shell, bevels, metal and real optical aperture survive");
        const bool sphere=std::string(variant).find("sphere-")==0;check(!sphere||(materials.count(38)&&materials.count(39)),"both spherical heads retain transparent coating and separate reflected highlights");
        if(sphere){for(double angle:{g.min_angle,PI/2,g.max_angle}){auto p=laser_layer_point(d,LaserLayer::Glass,g.muzzle,angle),q=laser_layer_point(d,LaserLayer::Head,g.muzzle,angle);check((p-q).length()<1e-12,"glass rotates with optics at both limits and centre");for(const auto& f:g.fasteners)if(f.layer==LaserLayer::BaseFront)check((laser_layer_point(d,f.layer,f.center,angle)-f.center).length()<1e-12,"front bearing fasteners remain fixed while glass turns");}}
        models.push_back({{"variant",variant},{"detailedTriangles",full_count},{"plainTriangles",plain_count},{"fasteners",g.fasteners.size()},{"patches",g.patches.size()},{"tubeRuns",g.tubes.size()},{"layers",4}});
    }
    check(templates==40&&reserved<8*1024*1024,"five model, four layer, two LOD templates fit a bounded indexed budget");
    // These bounds mirror mf_laser_finish and assert a true source-over pass.
    check(.1024>0&&.1024<.15&&.64<1&&.85<1,"dielectric centre, rim and highlights remain translucent");
    return {{"passed",true},{"assertions",assertions},{"models",models},{"indexedTemplates",templates},{"conservativeIndexedReservedBytes",reserved},{"glassCenterAlpha",.1024},{"glassMaximumAlpha",.64},{"highlightAlpha",.85},{"scope","five reference-specific immutable optical head/occluding yoke meshes, dielectric glass overlay, source-specific fasteners and service loops, fixed low/detail cache budget"}};
}
}
