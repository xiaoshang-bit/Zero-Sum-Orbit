#include "rcs_visuals.hpp"
#include "engine_thermal_visuals.hpp"
#include <set>
#include <stdexcept>
namespace godot {
using namespace moonflight;
namespace {
struct Builder {
    std::vector<NtrVisualTriangle> triangles;
    void triangle(NtrVisualVertex a,NtrVisualVertex b,NtrVisualVertex c){auto u=b.point-a.point,v=c.point-a.point;if(std::abs(u.x*v.y-u.y*v.x)>1e-16)triangles.push_back({a,b,c});}
    void quad(NtrVisualVertex a,NtrVisualVertex b,NtrVisualVertex c,NtrVisualVertex d){triangle(a,b,c);triangle(a,c,d);}
    NtrVisualVertex flat(Vec2d p,NtrMaterial material)const{return {p,p.x,p.y,-1.,int(material),0};}
    void polygon(const std::vector<Vec2d>& p,NtrMaterial material){for(size_t i=1;i+1<p.size();++i)triangle(flat(p[0],material),flat(p[i],material),flat(p[i+1],material));}
    void straight(Vec2d a,Vec2d b,double radius,NtrMaterial material){auto delta=b-a;double length=delta.length();if(length<1e-10)return;Vec2d normal{-delta.y/length,delta.x/length};auto v=[&](Vec2d p,double along,double side){return NtrVisualVertex{p+normal*(radius*side),along,radius*side,radius,int(material),0};};quad(v(a,0,-1),v(b,length,-1),v(b,length,1),v(a,0,1));}
    void disc(Vec2d at,double radius,NtrMaterial material,int count=6){std::vector<Vec2d> p;for(int i=0;i<count;++i){double a=2*PI*i/count;p.push_back(at+Vec2d{std::cos(a),std::sin(a)}*radius);}polygon(p,material);}
    void bolt(const RcsFastener& f){disc(f.center,f.radius*1.08,NtrMaterial::DarkSteel,6);disc(f.center,f.radius,f.material,6);disc(f.center,f.radius*.47,NtrMaterial::Graphite,6);}
    void mount_hole(const RcsMountHole& hole,bool detail){
        const int count=detail?32:16;auto outer=[&](Vec2d n){double radius=std::min(hole.half_size.x/std::max(1e-12,std::abs(n.x)),hole.half_size.y/std::max(1e-12,std::abs(n.y)));radius=std::min(radius,(hole.half_size.x+hole.half_size.y-std::min(hole.half_size.x,hole.half_size.y)*.12)/std::max(1e-12,std::abs(n.x)+std::abs(n.y)));return hole.center+n*radius;};
        for(int i=0;i<count;++i){double a=2*PI*i/count,b=2*PI*(i+1)/count;Vec2d na{std::cos(a),std::sin(a)},nb{std::cos(b),std::sin(b)};const auto ia=hole.center+na*hole.radius,ib=hole.center+nb*hole.radius,ra=hole.center+na*(hole.radius*1.11),rb=hole.center+nb*(hole.radius*1.11);
            quad(flat(ra,NtrMaterial::Steel),flat(outer(na),NtrMaterial::Steel),flat(outer(nb),NtrMaterial::Steel),flat(rb,NtrMaterial::Steel));quad(flat(ia,NtrMaterial::PolishedSteel),flat(ra,NtrMaterial::PolishedSteel),flat(rb,NtrMaterial::PolishedSteel),flat(ib,NtrMaterial::PolishedSteel));
        }
    }
    void surface(const RcsSurface& s,bool detail){
        if(s.profile.size()<2)return;const auto& p=s.profile;std::vector<double> derivatives(p.size());
        for(size_t i=0;i<p.size();++i){double before=i?(p[i].y-p[i-1].y)/(p[i].x-p[i-1].x):0,after=i+1<p.size()?(p[i+1].y-p[i].y)/(p[i+1].x-p[i].x):0;
            derivatives[i]=i==0?after:i+1==p.size()?before:before*after<=0?0:2*before*after/(before+after);}
        const double nozzle_mean=s.role=="nozzle"?engine_nozzle_heat_mean(p):0.;
        auto at=[&](double x,double radius,double side,double slope){return NtrVisualVertex{s.origin+rotate({x,radius*side},s.angle),x,radius*side,radius,int(s.material),slope,nozzle_mean>0?engine_nozzle_heat_u(p,x):-1.,nozzle_mean};};
        for(size_t i=1;i<p.size();++i){const auto a=p[i-1],b=p[i];const double dx=b.x-a.x;if(dx<=1e-12)continue;const int steps=s.smooth?(detail?5:2):1;
            auto sample=[&](double t){double radius=a.y+(b.y-a.y)*t,slope=(b.y-a.y)/dx;
                if(s.smooth){const double t2=t*t,t3=t2*t;radius=(2*t3-3*t2+1)*a.y+(t3-2*t2+t)*dx*derivatives[i-1]+(-2*t3+3*t2)*b.y+(t3-t2)*dx*derivatives[i];slope=((6*t2-6*t)*a.y+(3*t2-4*t+1)*dx*derivatives[i-1]+(-6*t2+6*t)*b.y+(3*t2-2*t)*dx*derivatives[i])/dx;}
                return Vec2d{radius,slope};};
            for(int k=0;k<steps;++k){double t0=double(k)/steps,t1=double(k+1)/steps;const auto q0=sample(t0),q1=sample(t1);quad(at(a.x+dx*t0,q0.x,-1,q0.y),at(a.x+dx*t1,q1.x,-1,q1.y),at(a.x+dx*t1,q1.x,1,q1.y),at(a.x+dx*t0,q0.x,1,q0.y));}
        }
    }
    void tube(const RcsPipe& pipe,bool detail){
        const auto& path=pipe.points;if(path.size()<2)return;std::vector<Vec2d> p{path.front()};const int samples=detail?6:3;
        auto append=[&](Vec2d point){if((point-p.back()).length()>1e-11)p.push_back(point);};
        for(size_t i=1;i+1<path.size();++i){auto before=path[i]-path[i-1],after=path[i+1]-path[i];double la=before.length(),lb=after.length();if(la<1e-10||lb<1e-10)continue;double trim=std::min({la*.28,lb*.28,pipe.radius*3.7});auto from=path[i]-before*(trim/la),to=path[i]+after*(trim/lb);append(from);for(int k=1;k<=samples;++k){double t=double(k)/samples;append(from*((1-t)*(1-t))+path[i]*(2*t*(1-t))+to*(t*t));}}
        append(path.back());if(p.size()<2)return;std::vector<Vec2d> normals;std::vector<double> distance(p.size());for(size_t i=0;i<p.size();++i){auto tangent=i==0?p[1]-p[0]:i+1==p.size()?p[i]-p[i-1]:p[i+1]-p[i-1];const double length=tangent.length();normals.push_back(length>1e-12?Vec2d{-tangent.y/length,tangent.x/length}:Vec2d{0,1});if(i)distance[i]=distance[i-1]+(p[i]-p[i-1]).length();}
        for(size_t i=1;i<p.size();++i){const bool bend=(normals[i]-normals[i-1]).length()>1e-7;const int bands=bend?(detail?4:2):1;for(int k=0;k<bands;++k){double f0=-std::cos(PI*k/bands),f1=-std::cos(PI*(k+1)/bands);auto v=[&](size_t index,double f){return NtrVisualVertex{p[index]+normals[index]*(pipe.radius*f),distance[index],pipe.radius*f,pipe.radius,int(pipe.material),0};};quad(v(i-1,f0),v(i,f0),v(i,f1),v(i-1,f1));}}
        if(detail)for(size_t end:{size_t(0),path.size()-1}){auto direction=path[end==0?1:end-1]-path[end];double length=direction.length();if(length<1e-10)continue;direction=direction/length;const double sleeve=std::min(pipe.radius*2.8,length*.32);straight(path[end]-direction*(sleeve*.30),path[end]+direction*(sleeve*.70),pipe.radius*1.55,NtrMaterial::Steel);straight(path[end]+direction*(sleeve*.30),path[end]+direction*(sleeve*.45),pipe.radius*1.62,NtrMaterial::PolishedSteel);}
    }
    void plate(const RcsPlate& p,bool detail){polygon(p.points,p.material);if(!detail||p.points.size()!=4)return;auto c=Vec2d{};for(auto q:p.points)c=c+q;c=c/4.;const double bevel=std::min((p.points[1]-p.points[0]).length(),(p.points[3]-p.points[0]).length())*.026;
        for(size_t i=0;i<4;++i){auto a=p.points[i],b=p.points[(i+1)%4];auto toward=c-(a+b)/2.;const double length=toward.length();if(length<1e-11)continue;auto offset=toward*(bevel/length);polygon({a,b,b+offset,a+offset},i<2?NtrMaterial::PolishedSteel:NtrMaterial::DarkSteel);}
    }
    void label(const RcsLabel& label){
        // Vector strokes, not a sampled bitmap. Small print is omitted by LOD;
        // enlarged reference views retain the actual propellant inscriptions.
        static const std::map<char,std::vector<std::vector<Vec2d>>> glyph={
            {'N',{{{0,0},{0,1},{.65,0},{.65,1}}}}, {'H',{{{0,0},{0,1}},{{.65,0},{.65,1}},{{0,.5},{.65,.5}}}},
            {'2',{{{0,.85},{.16,1},{.5,1},{.65,.83},{.65,.66},{0,0},{.65,0}}}}, {'4',{{{.52,0},{.52,1},{0,.35},{.65,.35}}}},
            {'X',{{{0,0},{.65,1}},{{0,1},{.65,0}}}}, {'E',{{{.65,0},{0,0},{0,1},{.65,1}},{{0,.5},{.53,.5}}}},
            {'A',{{{0,0},{.32,1},{.65,0}},{{.13,.40},{.52,.40}}}}, {'F',{{{0,0},{0,1},{.65,1}},{{0,.53},{.5,.53}}}},
            {'M',{{{0,0},{0,1},{.32,.50},{.65,1},{.65,0}}}}, {'3',{{{0,.95},{.50,1},{.65,.80},{.50,.52},{.17,.5},{.5,.48},{.65,.2},{.5,0},{0,.05}}}},
            {'1',{{{.12,.8},{.35,1},{.35,0}},{{.10,0},{.60,0}}}}, {'5',{{{.65,1},{0,1},{0,.55},{.5,.55},{.65,.39},{.65,.15},{.5,0},{0,0}}}},
            {'C',{{{.65,.85},{.5,1},{.16,1},{0,.8},{0,.2},{.16,0},{.5,0},{.65,.15}}}}, {'O',{{{.15,0},{0,.2},{0,.8},{.15,1},{.5,1},{.65,.8},{.65,.2},{.5,0},{.15,0}}}},
            {'T',{{{0,1},{.65,1}},{{.32,1},{.32,0}}}}, {'I',{{{.10,0},{.55,0}},{{.32,0},{.32,1}},{{.1,1},{.55,1}}}},
            {'U',{{{0,1},{0,.15},{.15,0},{.5,0},{.65,.15},{.65,1}}}}, {'Y',{{{0,1},{.32,.55},{.65,1}},{{.32,.55},{.32,0}}}},
            {'P',{{{0,0},{0,1},{.5,1},{.65,.8},{.65,.6},{.5,.45},{0,.45}}}}, {'R',{{{0,0},{0,1},{.5,1},{.65,.8},{.65,.6},{.5,.45},{0,.45}},{{.3,.45},{.65,0}}}},
            {'G',{{{.65,.8},{.5,1},{.15,1},{0,.8},{0,.2},{.15,0},{.65,0},{.65,.45},{.35,.45}}}}, {'L',{{{0,1},{0,0},{.65,0}}}},
            {'B',{{{0,0},{0,1},{.48,1},{.65,.8},{.48,.52},{0,.52},{.48,.52},{.65,.25},{.48,0},{0,0}}}}, {'-',{{{.07,.5},{.57,.5}}}}, {'!',{{{.32,1},{.32,.3}},{{.32,.05},{.32,0}}}}
        };
        const double advance=label.height*.86,width=advance*label.text.size(),stroke=label.height*.043;
        for(size_t i=0;i<label.text.size();++i){auto it=glyph.find(label.text[i]);if(it==glyph.end())continue;for(const auto& path:it->second)for(size_t k=1;k<path.size();++k){auto transform=[&](Vec2d q){return label.origin+rotate({advance*i-width/2+q.x*label.height,(q.y-.5)*label.height},label.angle);};straight(transform(path[k-1]),transform(path[k]),stroke,NtrMaterial::Graphite);}}
    }
};
}
std::vector<NtrVisualTriangle> rcs_visual_triangles(const Json& d,bool detail){const auto& g=rcs_geometry(d);Builder b;b.triangles.reserve(detail?5000:2000);
    for(const auto& p:g.pipes)if(p.rear)b.tube(p,detail);for(const auto& p:g.plates)if(!p.foreground&&(!p.detail||detail))b.plate(p,detail);for(const auto& s:g.surfaces)b.surface(s,detail);for(const auto& p:g.plates)if(p.foreground&&(!p.detail||detail))b.plate(p,detail);for(const auto& p:g.pipes)if(!p.rear)b.tube(p,detail);for(const auto& hole:g.mount_holes)b.mount_hole(hole,detail);
    if(detail){for(const auto& f:g.fasteners)b.bolt(f);for(const auto& label:g.labels)b.label(label);}return std::move(b.triangles);
}
Json rcs_visual_self_test(){int checks=0;auto require=[&](bool okay,const char* reason){++checks;if(!okay)throw std::runtime_error(std::string("RCS visuals: ")+reason);};Json rows=Json::array();
    for(const char* variant:{"hydrazine","hall-xenon","cold-nitrogen","af-m315e","mmh-nto","large-hydrogen","large-methalox"})for(int count=1;count<=3;++count){Json d={{"rcsVariant",variant},{"rcsDirectionCount",count}};const auto& g=rcs_geometry(d);auto full=rcs_visual_triangles(d,true),plain=rcs_visual_triangles(d,false);require(!plain.empty()&&full.size()>plain.size(),"both LODs retain hardware and detail adds manufactured features");require(full.size()*3<65535,"complete indexed template stays below the surface vertex input cap");std::set<int> materials;
        for(const auto& t:full){auto a=t[1].point-t[0].point,c=t[2].point-t[0].point;require(std::abs(a.x*c.y-a.y*c.x)>1e-16,"no collapsed or ellipse end-face triangles");for(const auto& v:t){require(std::isfinite(v.point.x)&&std::isfinite(v.point.y)&&std::isfinite(v.axial)&&std::isfinite(v.across)&&std::isfinite(v.radius)&&std::isfinite(v.slope),"all material and geometry data is finite");require(v.material>=0&&v.material<=13,"RCS uses existing analytic material protocol");materials.insert(v.material);}}
        for(const auto& nozzle:g.nozzles){bool low=false,high=false;const auto axis=Vec2d{-std::cos(nozzle.force_angle),-std::sin(nozzle.force_angle)},normal=Vec2d{-axis.y,axis.x};for(const auto& t:full)for(const auto& v:t){const auto delta=v.point-nozzle.outlet;if(std::abs(delta.dot(axis))<1e-9){low=low||delta.dot(normal)<=-nozzle.outlet_radius+1e-8;high=high||delta.dot(normal)>=nozzle.outlet_radius-1e-8;}}require(low&&high,"shared force/emission outlet reaches both real nozzle lip edges");}
        for(const auto& hole:g.mount_holes){bool covered=false;for(const auto& t:full){auto cross=[](Vec2d a,Vec2d b){return a.x*b.y-a.y*b.x;};const auto a=t[0].point,b=t[1].point,c=t[2].point;double area=cross(b-a,c-a);if(std::abs(area)<1e-16)continue;const double u=cross(b-hole.center,c-hole.center)/area,v=cross(c-hole.center,a-hole.center)/area,w=1-u-v;if(std::min({u,v,w})>1e-7){covered=true;break;}}require(!covered,"base mounting bore remains genuinely open geometry");}
        require(materials.size()>=4,"reference-specific metal, dark hardware and plumbing materials retained");rows.push_back({{"variant",variant},{"directions",count},{"fullVertices",full.size()*3},{"plainVertices",plain.size()*3},{"surfaces",g.surfaces.size()},{"pipes",g.pipes.size()},{"fasteners",g.fasteners.size()},{"collisionPieces",g.collision.size()},{"mountHoles",g.mount_holes.size()}});
    }return {{"passed",true},{"assertions",checks},{"models",rows},{"scope","seven separate reference bodies, appended side valve/nozzle hardware, exact shared outlets, pure two-dimensional side walls, real mounting bores, filtered analytic metal materials, LOD and complete mesh bounds"}};
}
}
