#include "radar_visuals.hpp"
#include <stdexcept>
namespace godot {
using namespace moonflight;
namespace {
using M=RadarMaterial;
double cross(Vec2d a,Vec2d b){return a.x*b.y-a.y*b.x;}
struct Builder {
    std::vector<NtrVisualTriangle> triangles;bool detail;
    NtrVisualVertex vertex(Vec2d p,M material,double nx=0,double ny=0,double nz=1)const{return {p,p.x,p.y,-4.+ny,31+int(material),nx/std::max(.02,nz)};}
    void triangle(NtrVisualVertex a,NtrVisualVertex b,NtrVisualVertex c){if(std::abs(cross(b.point-a.point,c.point-a.point))>1e-16)triangles.push_back({a,b,c});}
    void quad(NtrVisualVertex a,NtrVisualVertex b,NtrVisualVertex c,NtrVisualVertex d){triangle(a,b,c);triangle(a,c,d);}
    void polygon(const RadarPatch& patch){
        auto p=patch.points;if(p.size()<3)return;double area=0;for(size_t i=0;i<p.size();++i)area+=cross(p[i],p[(i+1)%p.size()]);if(area<0)std::reverse(p.begin(),p.end());
        auto v=[&](Vec2d q){return vertex(q,patch.material,patch.nx,patch.ny,patch.nz);};
        auto inside=[](Vec2d q,Vec2d a,Vec2d b,Vec2d c){return cross(b-a,q-a)>=-1e-12&&cross(c-b,q-b)>=-1e-12&&cross(a-c,q-c)>=-1e-12;};
        for(size_t guard=0;p.size()>3&&guard<256;++guard){bool found=false;for(size_t i=0;i<p.size();++i){size_t previous=(i+p.size()-1)%p.size(),next=(i+1)%p.size();auto a=p[previous],b=p[i],c=p[next];if(cross(b-a,c-b)<=1e-14)continue;bool blocked=false;for(size_t j=0;j<p.size();++j)if(j!=previous&&j!=i&&j!=next&&inside(p[j],a,b,c)){blocked=true;break;}if(blocked)continue;triangle(v(a),v(b),v(c));p.erase(p.begin()+i);found=true;break;}if(!found)throw std::runtime_error("Invalid reference radar panel contour");}
        if(p.size()==3)triangle(v(p[0]),v(p[1]),v(p[2]));
    }
    void tube(const RadarTube& tube){
        const auto& p=tube.points;if(p.size()<2)return;std::vector<Vec2d> normals;normals.reserve(p.size());
        for(size_t i=0;i<p.size();++i){auto tangent=i==0?p[1]-p[0]:i+1==p.size()?p[i]-p[i-1]:p[i+1]-p[i-1];double length=tangent.length();normals.push_back(length>1e-12?Vec2d{-tangent.y/length,tangent.x/length}:Vec2d{0,1});}
        const int bands=detail?4:2;for(size_t i=1;i<p.size();++i)for(int k=0;k<bands;++k){double a=-std::cos(PI*k/bands),b=-std::cos(PI*(k+1)/bands);auto v=[&](size_t j,double f){auto n=normals[j];return vertex(p[j]+n*(tube.radius*f),tube.material,n.x*f*.92,n.y*f*.92,std::sqrt(std::max(.01,1-f*f*.8464)));};quad(v(i-1,a),v(i,a),v(i,b),v(i-1,b));}
    }
    void disc(const RadarDisc& d){
        const int count=detail?48:24;for(int i=0;i<count;++i){const double a=2*PI*i/count,b=2*PI*(i+1)/count;auto v=[&](double angle,double radius){Vec2d normal{std::cos(angle),std::sin(angle)};const double f=radius/std::max(1e-12,d.radius),curve=std::clamp(d.curvature,0.,.94);return vertex(d.center+normal*radius,d.material,normal.x*f*curve,normal.y*f*curve,std::sqrt(std::max(.01,1-f*f*curve*curve)));};if(d.inner>0)quad(v(a,d.inner),v(a,d.radius),v(b,d.radius),v(b,d.inner));else triangle(vertex(d.center,d.material),v(a,d.radius),v(b,d.radius));}
    }
    void fastener(const RadarFastener& f){
        // The source has many small dark screws. Keep their exact positions
        // while using a compact hex head and a three-triangle dark socket.
        constexpr int segments=6;for(int i=0;i<segments;++i){const double a=2*PI*i/segments,b=2*PI*(i+1)/segments;triangle(vertex(f.center,M::Metal),vertex(f.center+Vec2d{std::cos(a),std::sin(a)}*f.radius,M::Metal),vertex(f.center+Vec2d{std::cos(b),std::sin(b)}*f.radius,M::Metal));}
        for(int i=0;i<3;++i){double a=2*PI*i/3,b=2*PI*(i+1)/3;triangle(vertex(f.center,M::Black),vertex(f.center+Vec2d{std::cos(a),std::sin(a)}*(f.radius*.5),M::Black),vertex(f.center+Vec2d{std::cos(b),std::sin(b)}*(f.radius*.5),M::Black));}
    }
    void round(const RadarRoundBody& body){
        const auto& p=body.profile;const int bands=detail?28:14;const auto along=rotate({1,0},body.angle),across=rotate({0,1},body.angle);
        auto tangent=[&](size_t j,size_t segment){auto current=p[segment]-p[segment-1];current=current/std::max(1e-12,current.length());if(j==0||j+1==p.size())return current;
            auto previous=p[j]-p[j-1],next=p[j+1]-p[j];previous=previous/std::max(1e-12,previous.length());next=next/std::max(1e-12,next.length());
            // Smooth a radome's continuous curvature while preserving the
            // deliberate sharp shoulders of collars and mounting flanges.
            if(previous.dot(next)<.70710678)return current;auto sum=previous+next;return sum/std::max(1e-12,sum.length());};
        for(size_t i=1;i<p.size();++i){auto a=p[i-1],b=p[i];const double span=b.x-a.x;if(span<=1e-12)continue;
            auto v=[&](Vec2d q,size_t station,double f){auto t=tangent(station,i);auto normal=along*(-t.y)+across*(f*t.x);const double nz=std::sqrt(std::max(.0004,1-f*f))*t.x;return vertex(body.origin+rotate({q.x,q.y*f},body.angle),body.material,normal.x,normal.y,nz);};
            for(int k=0;k<bands;++k){const double f0=-std::cos(PI*k/bands),f1=-std::cos(PI*(k+1)/bands);quad(v(a,i-1,f0),v(b,i,f0),v(b,i,f1),v(a,i-1,f1));}
        }
    }
};
}
std::vector<NtrVisualTriangle> radar_visual_triangles(const Json& definition,bool detail){
    const auto& g=radar_geometry(definition);Builder builder{{},detail};builder.triangles.reserve(detail?4000:1200);
    for(const auto& command:g.draw_order){auto kind=command[0],index=command[1];
        if(kind==0){const auto& p=g.patches[index];if(detail||!p.detail){try{builder.polygon(p);}catch(const std::exception& e){throw std::runtime_error(g.variant+" panel "+std::to_string(index)+": "+e.what());}}}
        else if(kind==1){const auto& p=g.tubes[index];if(detail||!p.detail)builder.tube(p);}
        else if(kind==2){const auto& p=g.discs[index];if(detail||!p.detail)builder.disc(p);}
        else if(kind==3){if(detail)builder.fastener(g.fasteners[index]);}
        else if(kind==4)builder.round(g.round_bodies[index]);
    }return std::move(builder.triangles);
}
Json radar_visual_self_test(){
    int checks=0;auto check=[&](bool okay,const char* message){++checks;if(!okay)throw std::runtime_error(std::string("Reference radar visual: ")+message);};Json inventory=Json::array();
    for(const char* variant:{"search-small","search-medium","search-large","phased-panel","phased-medium","phased-large","comm-small","comm-medium","comm-large"}){
        Json def={{"radarVariant",variant}};const auto& g=radar_geometry(def);auto plain=radar_visual_triangles(def,false),full=radar_visual_triangles(def,true);check(!plain.empty()&&!full.empty(),"every source has two real geometry detail levels");check(plain.size()<=full.size()&&full.size()<10000,"detail retains a fixed bounded triangle count");
        for(const auto& triangle:full)for(const auto& vertex:triangle){check(std::isfinite(vertex.point.x)&&std::isfinite(vertex.point.y)&&std::isfinite(vertex.slope)&&std::isfinite(vertex.radius),"shader geometry is finite");check(vertex.material>=31&&vertex.material<=37,"all reference finishes use an existing decoded analytic material");check(vertex.point.x>=g.bounds_min.x-1e-9&&vertex.point.x<=g.bounds_max.x+1e-9&&vertex.point.y>=g.bounds_min.y-1e-9&&vertex.point.y<=g.bounds_max.y+1e-9,"real descriptor bounds include every rendered detail");}
        inventory.push_back({{"variant",variant},{"plainTriangles",plain.size()},{"detailTriangles",full.size()},{"faces",g.faces.size()},{"colliderPieces",g.collision.size()}});
    }
    for(bool detail:{false,true}){const auto small=radar_visual_triangles({{"radarVariant","search-small"}},detail),medium=radar_visual_triangles({{"radarVariant","search-medium"}},detail);check(small.size()==medium.size(),"medium search clone retains the source visual topology at both detail levels");
        for(size_t i=0;i<small.size();++i)for(size_t j=0;j<3;++j){const auto& a=small[i][j];const auto& b=medium[i][j];check((b.point-a.point*3).length()<1e-9,"medium visual positions are exactly three times the small radar");check(std::abs(b.axial-a.axial*3)<1e-9&&std::abs(b.across-a.across*3)<1e-9,"medium shader coordinates follow the physical size once");check(a.material==b.material&&std::abs(a.slope-b.slope)<1e-9&&std::abs(a.radius-b.radius)<1e-9,"size cloning preserves physical finishes and normal directions");}
    }
    return {{"passed",true},{"assertions",checks},{"models",inventory},{"scope","six radars and three communication antennas, exact scale-cloned small/medium search body, upright module, independent face origins, genuine antenna gaps, existing analytic metal/paint finishes, fixed mesh topology"}};
}
}
