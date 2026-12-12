#include "chemical_engine_visuals.hpp"
#include "engine_thermal_visuals.hpp"
#include <set>
#include <stdexcept>
#include <tuple>
namespace godot {
using namespace moonflight;
namespace {
struct Builder {
 std::vector<ChemicalEngineVisualTriangle> triangles;
 void triangle(NtrVisualVertex a,NtrVisualVertex b,NtrVisualVertex c){auto u=b.point-a.point,v=c.point-a.point;if(std::abs(u.x*v.y-u.y*v.x)>1e-14)triangles.push_back({a,b,c});}
 void quad(NtrVisualVertex a,NtrVisualVertex b,NtrVisualVertex c,NtrVisualVertex d){triangle(a,b,c);triangle(a,c,d);}
 NtrVisualVertex wall(const NtrSurface& s,double x,double fraction,NtrMaterial material,double nozzle_mean)const{double r=chemical_surface_radius(s,x);return {{x,s.center_y+r*fraction},x,r*fraction,r,int(material),chemical_surface_slope(s,x),nozzle_mean>0?engine_nozzle_heat_u(s.profile,x):-1.,nozzle_mean};}
 void lathe(const NtrSurface& s,bool detail){
  // One across band: the fragment shader reconstructs cylindrical normals
  // from the affine metre-space across/radius fields. Axial shape stays dense.
  auto p=chemical_surface_render_profile(s,detail?40:24);
  const double nozzle_mean=s.role=="bell"?engine_nozzle_heat_mean(p):0.;
  for(size_t i=1;i<p.size();++i)quad(wall(s,p[i-1].x,-1,s.material,nozzle_mean),wall(s,p[i].x,-1,s.material,nozzle_mean),wall(s,p[i].x,1,s.material,nozzle_mean),wall(s,p[i-1].x,1,s.material,nozzle_mean));
 }
 void straight(Vec2d a,Vec2d b,double radius,NtrMaterial material){auto delta=b-a;double length=delta.length();if(length<1e-10)return;Vec2d normal{-delta.y/length,delta.x/length};auto v=[&](Vec2d p,double along,double f){return NtrVisualVertex{p+normal*(radius*f),along,radius*f,radius,int(material),0};};quad(v(a,0,-1),v(b,length,-1),v(b,length,1),v(a,0,1));}
 void coupling(Vec2d p,Vec2d direction,double radius,bool entry=false){
  double length=direction.length();if(length<1e-10)return;direction=direction/length;
  double span=radius*(entry?1.45:1.10),outer=radius*(entry?1.58:1.35);
  straight(p-direction*(span*.50),p+direction*(span*.50),outer,NtrMaterial::Steel);
  straight(p-direction*(span*.30),p+direction*(span*.30),outer*1.06,NtrMaterial::PolishedSteel);
  straight(p+direction*(span*.32),p+direction*(span*.42),outer,NtrMaterial::Seam);
 }
 void tube(const NtrPipe& pipe,bool detail){
  const auto& path=pipe.points;if(path.size()<2)return;if(pipe.structural){for(size_t i=1;i<path.size();++i)straight(path[i-1],path[i],pipe.radius,pipe.material);return;}
  std::vector<Vec2d> p{path.front()};std::vector<bool> curved{false};
  auto append=[&](Vec2d point,bool curve){if((point-p.back()).length()>1e-10){p.push_back(point);curved.push_back(curve);}};
  const int steps=detail?8:5;
  for(size_t i=1;i+1<path.size();++i){auto before=path[i]-path[i-1],after=path[i+1]-path[i];double la=before.length(),lb=after.length();if(la<1e-10||lb<1e-10)continue;double trim=std::min({la*.28,lb*.28,pipe.radius*3.5});auto from=path[i]-before*(trim/la),to=path[i]+after*(trim/lb);append(from,false);for(int k=1;k<=steps;++k){double t=double(k)/steps;append(from*((1-t)*(1-t))+path[i]*(2*(1-t)*t)+to*(t*t),true);}}
  append(path.back(),false);if(p.size()<2)return;
  std::vector<Vec2d> normals;std::vector<double> length(p.size(),0);normals.reserve(p.size());
  for(size_t i=0;i<p.size();++i){auto d=i==0?p[1]-p[0]:i+1==p.size()?p[i]-p[i-1]:p[i+1]-p[i-1];double l=d.length();normals.push_back(l>1e-12?Vec2d{-d.y/l,d.x/l}:Vec2d{0,1});if(i)length[i]=length[i-1]+(p[i]-p[i-1]).length();}
  for(size_t i=1;i<p.size();++i){
   // A turn has different section normals at either end. Keep its actual
   // curved strip subdivision instead of applying the straight affine proof.
   bool turning=curved[i]||(normals[i]-normals[i-1]).length()>1e-7;int bands=turning?(detail?6:4):1;
   for(int k=0;k<bands;++k){double f0=-std::cos(PI*k/bands),f1=-std::cos(PI*(k+1)/bands);auto v=[&](size_t j,double f){return NtrVisualVertex{p[j]+normals[j]*(pipe.radius*f),length[j],pipe.radius*f,pipe.radius,int(pipe.material),0};};quad(v(i-1,f0),v(i,f0),v(i,f1),v(i-1,f1));}
  }
  // A real machined boss straddles the authored body port. Its inboard half
  // visibly sinks into that pump shell; this is a short cylindrical fitting,
  // never a white disc placed over an otherwise open pipe end.
  for(size_t end:{size_t(0),path.size()-1}){size_t other=end?end-1:1;auto d=path[other]-path[end];double len=d.length();if(len<1e-10)continue;d=d/len;coupling(path[end]+d*(pipe.radius*.25),d,pipe.radius,true);}
  for(size_t i=1;i+1<path.size();++i){auto before=path[i]-path[i-1],after=path[i+1]-path[i];double la=before.length(),lb=after.length();if(la<pipe.radius*4.5||lb<pipe.radius*4.5)continue;double trim=std::min({la*.28,lb*.28,pipe.radius*3.5});coupling(path[i]-before*((trim+pipe.radius*.8)/la),before,pipe.radius);if(detail)coupling(path[i]+after*((trim+pipe.radius*.8)/lb),after,pipe.radius);}
 }
 void polygon(const std::vector<Vec2d>& points,NtrMaterial material){if(points.size()<3)return;auto v=[&](Vec2d p){return NtrVisualVertex{p,p.x,p.y,-1.,int(material),0};};for(size_t i=1;i+1<points.size();++i)triangle(v(points[0]),v(points[i]),v(points[i+1]));}
 void disc(Vec2d center,double radius,NtrMaterial material,int n=6){std::vector<Vec2d> p;for(int i=0;i<n;++i){double angle=2*PI*i/n;p.push_back(center+Vec2d{std::cos(angle),std::sin(angle)}*radius);}polygon(p,material);}
 void bolt(Vec2d p,double radius,NtrMaterial material,int facing){
  // Axial side elevation of a short machined nut. Both the sloping shoulders
  // and its cylindrical depth use the real per-fragment surface normal; there
  // is no face-on hexagon, black outline or screw-slot icon on the flange.
  NtrSurface nut;nut.role="fastener";nut.center_y=p.y;nut.material=material;
  nut.profile={{p.x+radius*.60,radius*.60},{p.x+radius*.44,radius*.92},{p.x+radius*.24,radius},{p.x-radius*.24,radius},{p.x-radius*.44,radius*.92},{p.x-radius*.60,radius*.60}};lathe(nut,true);
  const double x=p.x+double(facing)*radius*.72;
  NtrSurface washer;washer.role="fastener";washer.center_y=p.y;washer.material=material==NtrMaterial::Brass?NtrMaterial::Brass:NtrMaterial::PolishedSteel;
  washer.profile={{x+radius*.15,radius*.92},{x+radius*.08,radius*1.12},{x-radius*.08,radius*1.12},{x-radius*.15,radius*.92}};lathe(washer,true);
 }
 void band(const NtrSurface& s,const ChemicalEngineBand& band){
  const double cross[]={-.5,-.30,.30,.5},height[]={0.,1.,1.,0.};
  for(int face=0;face<3;++face){double gradient=band.lift*(height[face+1]-height[face])/(band.width*(cross[face+1]-cross[face]));NtrMaterial material=face==1?band.material:NtrMaterial::Steel;
   auto v=[&](int i,double fraction){double x=std::clamp(band.axial+cross[i]*band.width,s.profile.back().x,s.profile.front().x),r=chemical_surface_radius(s,x)+band.lift*height[i];return NtrVisualVertex{{x,s.center_y+r*fraction},x,r*fraction,r,int(material),chemical_surface_slope(s,x)+gradient};};quad(v(face,-1),v(face+1,-1),v(face+1,1),v(face,1));
  }
 }
 void rib(const NtrSurface& s,const ChemicalEngineRib& rib){
  auto p=chemical_surface_render_profile(s,28);double lift=rib.width*.12;const double cross[]={-.5,-.30,.30,.5},height[]={0.,1.,1.,0.};
  for(size_t i=1;i<p.size();++i)for(int face=0;face<3;++face){double gradient=lift*(height[face+1]-height[face])/(rib.width*(cross[face+1]-cross[face]));auto at=[&](double x,int edge){double r=chemical_surface_radius(s,x)+lift*height[edge],y=std::clamp(r*rib.fraction+rib.width*cross[edge],-r,r);double phi=std::asin(std::clamp(y/std::max(r,1e-12),-.99999,.99999))-std::atan(gradient);return NtrVisualVertex{{x,s.center_y+y},x,r*std::sin(std::clamp(phi,-1.56,1.56)),r,int(face==1?rib.material:NtrMaterial::Steel),chemical_surface_slope(s,x)};};quad(at(p[i-1].x,face),at(p[i].x,face),at(p[i].x,face+1),at(p[i-1].x,face+1));}
 }
};
}
std::vector<ChemicalEngineVisualTriangle> chemical_engine_visual_triangles(const Json& definition,bool detail){
 auto g=chemical_engine_geometry(definition);if(g.surfaces.empty())return {};Builder b;b.triangles.reserve(detail?7000:3000);std::set<size_t> rear(g.rear_pipes.begin(),g.rear_pipes.end());
 for(size_t i:rear)if(i<g.pipes.size())b.tube(g.pipes[i],detail);
 for(const auto& panel:g.panels)b.polygon(panel.points,panel.material);
 for(const auto& s:g.surfaces)b.lathe(s,detail);
 for(const auto& band:g.bands){
  if(band.surface>=g.surfaces.size())continue;const auto& surface=g.surfaces[band.surface];b.band(surface,band);if(!detail||surface.role=="sphere")continue;
  if(band.fastener_radius>0){
   double x0=std::clamp(band.axial-band.width*.28,surface.profile.back().x,surface.profile.front().x),x1=std::clamp(band.axial+band.width*.28,surface.profile.back().x,surface.profile.front().x);
   for(double f:{-.85,-.57,-.285,0.,.285,.57,.85}){
    auto point=[&](double x){return Vec2d{x,surface.center_y+chemical_surface_radius(surface,x)*f};};
    const auto fastener_material=band.material==NtrMaterial::Brass?NtrMaterial::Brass:NtrMaterial::Steel;
    b.straight(point(x0),point(x1),band.fastener_radius*.32,fastener_material);b.bolt(point(x0),band.fastener_radius,fastener_material,1);b.bolt(point(x1),band.fastener_radius,fastener_material,-1);
   }
  }
 }
 if(detail){
  for(const auto& rib:g.ribs)if(rib.surface<g.surfaces.size())b.rib(g.surfaces[rib.surface],rib);
 }
 for(size_t i=0;i<g.pipes.size();++i)if(!rear.count(i))b.tube(g.pipes[i],detail);
 return std::move(b.triangles);
}
Json chemical_engine_visual_self_test(){
 int checks=0;auto require=[&](bool yes,const char* reason){++checks;if(!yes)throw std::runtime_error(std::string("Chemical visuals: ")+reason);};Json models=Json::array();
 const std::vector<std::tuple<const char*,double,double>> specs={{"aj10-190",1.5,.66},{"be4-rp1-custom",4.3,1.94},{"f1",5.6,2.90},{"hm7b",2.7,1.27},{"merlin-1d",3.1,1.27},{"raptor-vacuum",3.9,2.29},{"rd180",3.56,2.35},{"rl10b2",4.14,1.42},{"rs25",4.3,2.26},{"yf100",2.99,1.72}};
 for(auto [variant,width,height]:specs){Json d={{"chemicalVariant",variant},{"width",width},{"height",height}};auto g=chemical_engine_geometry(d);auto full=chemical_engine_visual_triangles(d,true),plain=chemical_engine_visual_triangles(d,false);require(!full.empty()&&!plain.empty(),"both LODs contain actual geometry");require(full.size()*3<50000,"raw local mesh keeps a bounded per-model vertex count");require(plain.size()<full.size(),"thumbnail geometry omits fine manufactured details");std::set<int> materials;
  for(const auto& t:full){auto a=t[1].point-t[0].point,c=t[2].point-t[0].point;require(std::abs(a.x*c.y-a.y*c.x)>1e-14,"no zero-area side or end-face triangles");for(const auto& v:t){require(std::isfinite(v.point.x)&&std::isfinite(v.point.y)&&std::isfinite(v.axial)&&std::isfinite(v.across)&&std::isfinite(v.radius)&&std::isfinite(v.slope),"all GPU metadata is finite");require(v.material>=0&&v.material<=13,"material tags retain the shared metal, paint and analytic cooling-channel protocol");require(v.point.x>=-width*.5-1e-8&&v.point.x<=width*.5+1e-8,"geometry stays inside the authored installation-to-nozzle length");materials.insert(v.material);}}
  auto outlets=chemical_engine_outlets(d);require(outlets.size()==(std::string(variant)=="rd180"?2:1),"real nozzle count agrees with the reference model");double fraction=0;for(const auto& outlet:outlets){require(outlet.center.x==-width*.5&&outlet.radius>0,"outlets use the actual shared side-wall edge");fraction+=outlet.thrust_fraction;}require(std::abs(fraction-1)<1e-12,"multiple nozzle fractions preserve the engine total");
  if(std::string(variant)=="be4-rp1-custom")require(materials.count(11),"blue twin auxiliary vessels are present");if(std::string(variant)=="rd180")require(materials.count(10)&&materials.count(12),"red twin mounts and green side vessels are present");if(std::string(variant)=="aj10-190")require(std::count_if(g.surfaces.begin(),g.surfaces.end(),[](const auto& s){return s.role=="sphere";})==2,"AJ10 retains its separate large and small sphere vessels");
  models.push_back({{"variant",variant},{"fullVertices",full.size()*3},{"plainVertices",plain.size()*3},{"surfaces",g.surfaces.size()},{"pipes",g.pipes.size()},{"outlets",outlets.size()}});
 }
 return {{"passed",true},{"checks",checks},{"models",models},{"scope","local-metre pure geometry, one affine cross band for straight walls, curved pipe sections, bounded vertex counts, finite shared shader metadata, real multi-nozzle fractions and reference-specific coloured hardware"}};
}
}
