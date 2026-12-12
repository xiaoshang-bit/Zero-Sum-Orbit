#include "kkv_geometry.hpp"
#include "vls_storage.hpp"
#include <stdexcept>
namespace moonflight {namespace {
using M=KkvMaterial;
double cross(Vec2d a,Vec2d b){return a.x*b.y-a.y*b.x;}
struct Builder {
 KkvVisualGeometry out;bool detail;double scale=1;Vec2d shift{};double rotation=0;
 Vec2d at(Vec2d p)const{return rotate(p*scale,rotation)+shift;}
 KkvVisualVertex v(Vec2d p,M m,double nx=0,double ny=0,double nz=1)const{auto q=at(p);auto n=rotate({nx,ny},rotation);return {q,q,n.x,n.y,nz,m};}
 void tri(KkvVisualVertex a,KkvVisualVertex b,KkvVisualVertex c){if(std::abs(cross(b.point-a.point,c.point-a.point))>1e-18)out.triangles.push_back({a,b,c});}
 void poly(std::vector<Vec2d> p,M m,double nx=0,double ny=0,double nz=1){p.erase(std::unique(p.begin(),p.end(),[](Vec2d a,Vec2d b){return (a-b).length()<1e-10;}),p.end());if(p.size()>1&&(p.front()-p.back()).length()<1e-10)p.pop_back();if(p.size()<3)return;double area=0;for(size_t i=0;i<p.size();++i)area+=cross(p[i],p[(i+1)%p.size()]);if(area<0)std::reverse(p.begin(),p.end());for(size_t guard=0;p.size()>3&&guard<128;++guard){bool cut=false;for(size_t i=0;i<p.size();++i){auto a=p[(i+p.size()-1)%p.size()],b=p[i],c=p[(i+1)%p.size()];if(cross(b-a,c-b)<1e-12)continue;bool hit=false;for(size_t j=0;j<p.size();++j)if(j!=i&&j!=(i+p.size()-1)%p.size()&&j!=(i+1)%p.size()){auto q=p[j];if(cross(b-a,q-a)>=-1e-12&&cross(c-b,q-b)>=-1e-12&&cross(a-c,q-c)>=-1e-12){hit=true;break;}}if(hit)continue;tri(v(a,m,nx,ny,nz),v(b,m,nx,ny,nz),v(c,m,nx,ny,nz));p.erase(p.begin()+i);cut=true;break;}if(!cut)throw std::runtime_error("Invalid VLS/KKV contour");}if(p.size()==3)tri(v(p[0],m,nx,ny,nz),v(p[1],m,nx,ny,nz),v(p[2],m,nx,ny,nz));}
 void rect(double x,double y,double w,double h,M m,double bevel=0){poly({{x,y},{x+w,y},{x+w,y+h},{x,y+h}},m);if(bevel>0){bevel=std::min({bevel,w*.2,h*.2});poly({{x,y+h},{x+w,y+h},{x+w-bevel,y+h-bevel},{x+bevel,y+h-bevel}},M::Polished,0,.5,.866);poly({{x,y},{x+bevel,y+bevel},{x+bevel,y+h-bevel},{x,y+h}},M::DarkMetal,-.5,0,.866);}}
 void tube(Vec2d a,Vec2d b,double r,M m,int bands=0){auto d=b-a;double len=d.length();if(len<1e-12)return;Vec2d n{-d.y/len,d.x/len};if(!bands)bands=detail?8:4;for(int k=0;k<bands;++k){double f0=-std::cos(PI*k/bands),f1=-std::cos(PI*(k+1)/bands);auto vert=[&](Vec2d p,double f){return v(p+n*(r*f),m,n.x*f,n.y*f,std::sqrt(std::max(.0004,1-f*f)));};tri(vert(a,f0),vert(b,f0),vert(b,f1));tri(vert(a,f0),vert(b,f1),vert(a,f1));}}
 void disc(Vec2d c,double r,M m,int count=0){if(!count)count=detail?16:8;for(int i=0;i<count;++i){double a=2*PI*i/count,b=2*PI*(i+1)/count;tri(v(c,m),v(c+Vec2d{std::cos(a),std::sin(a)}*r,m),v(c+Vec2d{std::cos(b),std::sin(b)}*r,m));}}
 void screw(Vec2d c,double r){disc(c,r,M::DarkMetal,detail?12:6);disc(c,r*.65,M::Polished,detail?12:6);disc(c,r*.32,M::Black,6);++out.fasteners;}
 void hatch(double x,double y,double w,double h){double r=std::min(w,h)*.13;std::vector<Vec2d> p;for(int k=0;k<4;++k){Vec2d c{k==0||k==3?x+r:x+w-r,k<2?y+r:y+h-r};for(int i=0;i<=3;++i){double a=-PI+k*PI/2+i*PI/6;p.push_back(c+Vec2d{std::cos(a),std::sin(a)}*r);}}poly(p,M::DarkMetal);for(auto& q:p){q.x=x+w/2+(q.x-x-w/2)*.94;q.y=y+h/2+(q.y-y-h/2)*.97;}poly(p,M::Metal);for(double a:{x+w*.12,x+w*.88})for(double b:{y+h*.12,y+h*.88})screw({a,b},std::min(w,h)*.045);++out.service_panels;}
 void append(const KkvVisualGeometry& g,Vec2d at_,double angle){for(auto t:g.triangles){for(auto& q:t){q.point=rotate(q.point,angle)+at_;auto n=rotate({q.nx,q.ny},angle);q.nx=n.x;q.ny=n.y;}out.triangles.push_back(t);}out.fasteners+=g.fasteners;out.service_panels+=g.service_panels;out.rcs_ports+=g.rcs_ports;}
};
struct Ref {double x0,x1,top,bottom,body_top,body_bottom,core0,core1;};
Ref missile_ref(const std::string& id){if(id=="large")return {91,361,32,1218,132,1124,108,344};if(id=="basic")return {614,808,331,1090,403,1034,630,792};if(id=="small")return {999,1174,407,819,465,774,1014,1158};throw std::invalid_argument("Unknown reference KKV size");}
std::pair<double,double> missile_dimensions(const Json& s){auto id=text(s,"kkvSizeId",text(s,"id","basic"));return {number(s,"width",id=="large"?3.:id=="small"?1.05:1.93),number(s,"height",id=="large"?.68:id=="small"?.44:.45)};}
std::pair<double,double> module_size(const Json& d){auto kind=text(d,"vlsVariant");return {number(d,"vlsModuleWidthM",kind=="small"?.783:kind=="basic"?1.45:3.6),number(d,"vlsModuleHeightM",kind=="small"?2.05:kind=="basic"?3.8:2.73)};}
int cell_count(const Json& d,const Json& p){return std::clamp(int(number(p,"cellCount",number(d,"cellCount",1))),1,16);}
}
KkvVisualGeometry kkv_visual_geometry(const Json& spec,const std::string& warhead,bool detail){
 const auto id=text(spec,"kkvSizeId",text(spec,"id","basic"));auto r=missile_ref(id);const auto [length,width]=missile_dimensions(spec);if(!(length>0&&width>0&&std::isfinite(length)&&std::isfinite(width)))throw std::invalid_argument("Invalid KKV dimensions");
 Builder b{{},detail};const double sx=width/(r.x1-r.x0),sy=length/(r.bottom-r.top),cx=(r.x0+r.x1)/2,cy=(r.top+r.bottom)/2;
 auto q=[&](double x,double y){return Vec2d{(cy-y)*sy,(x-cx)*sx};};
 auto cylinder=[&](double y0,double y1,double x0,double x1,M m){const int bands=detail?24:10;for(int i=0;i<bands;++i){double f0=-std::cos(PI*i/bands),f1=-std::cos(PI*(i+1)/bands);auto v=[&](double y,double f){Vec2d p=q((x0+x1)/2+(x1-x0)/2*f,y);return b.v(p,m,0,f,std::sqrt(std::max(.0004,1-f*f)));};b.tri(v(y0,f0),v(y1,f0),v(y1,f1));b.tri(v(y0,f0),v(y1,f1),v(y0,f1));}};
 auto panel=[&](double x,double y,double w,double h){auto a=q(x+w,y+h);b.hatch(a.x,a.y,h*sy,w*sx);};
 const double head0=id=="small"?1053:id=="basic"?642:132,head1=id=="small"?1121:id=="basic"?780:319;
 if(id!="small"){
  // The IR window meets the narrow end of the existing cone exactly. Its
  // axial tip is unchanged, so the reference engineering length stays fixed.
  const Vec2d centre=q((head0+head1)/2,r.body_top);const double rise=(r.body_top-r.top)*sy,rad=(head1-head0)*sx/2;
  const int n=detail?32:16,rings=detail?4:2;std::vector<Vec2d> recess{centre+Vec2d{0,-rad}};for(int i=0;i<=n;++i){double angle=-PI/2+PI*i/n;recess.push_back(centre+Vec2d{rise*std::cos(angle),rad*std::sin(angle)});}b.poly(recess,M::Black);
  // The dark optical cavity and small sensor remain visible through the same
  // low-alpha dielectric treatment used by the spherical laser covers.
  Vec2d sensor=centre+Vec2d{rise*.32,0};b.disc(sensor,rad*.28,M::DarkMetal);b.disc(sensor,rad*.21,M::Polished);b.disc(sensor,rad*.16,M::Black);
  auto glass=[&](double radius,double angle){double x=radius*std::cos(angle),y=radius*std::sin(angle),z=std::sqrt(std::max(0.,1-radius*radius));Vec2d normal{x*rad/rise,y};double norm=std::sqrt(normal.dot(normal)+z*z);return b.v(centre+Vec2d{rise*x,rad*y},M::Glass,normal.x/norm,normal.y/norm,z/norm);};
  for(int ring=0;ring<rings;++ring)for(int i=0;i<n;++i){double r0=double(ring)/rings,r1=double(ring+1)/rings,a0=-PI/2+PI*i/n,a1=-PI/2+PI*(i+1)/n;b.tri(glass(r0,a0),glass(r1,a0),glass(r1,a1));b.tri(glass(r0,a0),glass(r1,a1),glass(r0,a1));}
  b.tube(q(head0,r.body_top),q(head1,r.body_top),1.3*sy,M::Polished,3);
 }else cylinder(r.top,r.body_top,1053,1121,M::DarkMetal);
 // The sloping head casing follows the reference taper; real longitudinal
 // barrel sides, rather than a pasted generic missile icon, stay visible.
 const double neck=id=="small"?603:id=="basic"?538:327;
 cylinder(neck,r.body_bottom,r.core0,r.core1,M::Metal);
 // The tapered upper shell has its own curved metal strips. A full-width
 // cylinder behind it would incorrectly erase the reference nose silhouette.
 for(int i=0,n=detail?24:10;i<n;++i){double f0=-std::cos(PI*i/n),f1=-std::cos(PI*(i+1)/n);auto vert=[&](double y,double f){double u=(y-r.body_top)/(neck-r.body_top),a=head0+(r.core0-head0)*u,z=head1+(r.core1-head1)*u;return b.v(q((a+z)/2+(z-a)/2*f,y),M::Metal,0,f,std::sqrt(std::max(.0004,1-f*f)));};b.tri(vert(r.body_top,f0),vert(neck,f0),vert(neck,f1));b.tri(vert(r.body_top,f0),vert(neck,f1),vert(r.body_top,f1));}
 const double nozzle_start=r.body_bottom,nozzle_end=r.bottom;const double smallR=(r.core1-r.core0)*.27,bigR=(r.core1-r.core0)*.44;
 b.poly({q(cx-smallR,nozzle_start),q(cx+smallR,nozzle_start),q(cx+bigR,nozzle_end),q(cx-bigR,nozzle_end)},M::Nozzle);
 b.tube(q(cx-bigR,nozzle_end-3),q(cx+bigR,nozzle_end-3),2.3*sy,M::Polished,3);
 const std::vector<std::pair<double,double>> bands=id=="large"?std::vector<std::pair<double,double>>{{327,418},{738,832}}:id=="basic"?std::vector<std::pair<double,double>>{{538,593},{857,906}}:std::vector<std::pair<double,double>>{{603,655}};
 for(auto [y0,y1]:bands){cylinder(y0,y1,r.core0-2,r.core1+2,M::DarkMetal);
  if(detail)for(double x:{r.core0+10,r.core1-10})for(double y:{y0+10,y1-10})b.screw(q(x,y),3.7*std::min(sx,sy));
  panel(cx-18,(y0+y1)/2-7,36,14);
 }
 if(id=="large"){panel(201,142,55,90);panel(151,853,55,130);if(detail)for(double y:{280.,699.,1120.})b.tube(q(r.core0,y),q(r.core1,y),1.4*sy,M::DarkMetal,3);}
 else if(id=="basic"){panel(690,416,43,47);panel(691,979,44,48);if(detail)for(double y:{524.,842.,1031.})b.tube(q(r.core0,y),q(r.core1,y),1.3*sy,M::DarkMetal,3);}
 else{panel(1066,526,40,58);panel(1061,694,49,65);b.disc(q(cx,629),19*sx,M::RedPaint);b.disc(q(cx,629),15*sx,M::Black);}
 // One outward-flared radial nozzle is centred on each collar side.
 // Smaller fore/aft ports are separate at the axial collar faces; they never
 // substitute a crossed double-nozzle assembly for the radial mouth.
 for(const auto& port:kkv_rcs_ports(spec)){Vec2d transverse{-port.exhaust.y,port.exhaust.x};const double rim=port.outlet_radius;b.poly({port.throat-transverse*(rim*.44),port.point-transverse*rim,port.point+transverse*rim,port.throat+transverse*(rim*.44)},M::DarkMetal);b.tube(port.point-transverse*rim,port.point+transverse*rim,width*.0025,M::Polished,3);b.tube(port.point-transverse*(rim*.82),port.point+transverse*(rim*.82),width*.0013,M::Black,3);++b.out.rcs_ports;}
 // Broad restrained ordnance bands and a clear trefoil are actual vector
 // paint, independent of propulsion hardware and seeker glass.
 const M paint=warhead=="he"?M::RedPaint:warhead=="fragment"?M::OrangePaint:warhead=="nuclear"?M::YellowPaint:M::Polished;
 const double stripe_y=r.body_bottom-(r.body_bottom-r.body_top)*.16;
 cylinder(stripe_y-3,stripe_y+3,r.core0+1,r.core1-1,paint);
 if(warhead=="nuclear"){
  Vec2d c=q(cx,r.body_top+(r.body_bottom-r.body_top)*.55);double rad=width*.16;b.disc(c,rad,M::YellowPaint);b.disc(c,rad*.19,M::Black);
  for(int k=0;k<3;++k){std::vector<Vec2d> blade;const double begin=k*2*PI/3+.14;for(int i=0;i<=8;++i){double a=begin+i*(PI/3-.28)/8;blade.push_back(c+Vec2d{std::cos(a),std::sin(a)}*rad*.79);}for(int i=8;i>=0;--i){double a=begin+i*(PI/3-.28)/8;blade.push_back(c+Vec2d{std::cos(a),std::sin(a)}*rad*.34);}b.poly(blade,M::Black);}
 }
 return std::move(b.out);
}
std::vector<KkvRcsPort> kkv_rcs_ports(const Json& spec){
 const auto id=text(spec,"kkvSizeId",text(spec,"id","basic"));const auto r=missile_ref(id);auto [length,width]=missile_dimensions(spec);const double sx=width/(r.x1-r.x0),sy=length/(r.bottom-r.top),cy=(r.top+r.bottom)/2,body_radius=(r.core1-r.core0)*sx/2;
 const std::vector<std::pair<double,double>> collars=id=="large"?std::vector<std::pair<double,double>>{{327,418},{738,832}}:id=="basic"?std::vector<std::pair<double,double>>{{538,593},{857,906}}:std::vector<std::pair<double,double>>{{603,655}};
 std::vector<KkvRcsPort> out;for(auto [a,z]:collars)for(double side:{-1.,1.}){const double px=(cy-(a+z)/2)*sy;out.push_back({{px,side*width/2},{0,side},{px,side*(body_radius+sx)},width*.035});for(double forward:{-1.,1.}){const double y=side*(body_radius+width*.012),x=px+forward*((z-a)*sy*.55+width*.012);out.push_back({{x,y},{forward,0},{x-forward*width*.055,y},width*.012});}}
 return out;
}
VlsLaunchGeometry vls_launch_geometry(const Json& d,const Json& p,int cell){auto [w,h]=module_size(d);auto layout=vls_storage_layout(d,p);if(cell<0||size_t(cell)>=layout.slot_centers.size())throw std::out_of_range("VLS slot index");const auto centre=layout.slot_centers[size_t(cell)];const bool side=layout.internal;const auto size=text(p,"kkvSizeId",text(d,"kkvSizeId",text(d,"weaponId","basic")));const double length=number(d,"kkvLengthM",size=="large"?3.:size=="small"?1.05:1.93),diameter=number(d,"kkvDiameterM",size=="large"?.68:size=="small"?.44:.45);const double cover=0;return {centre,{0,1},{centre.x,h*(side?.472:.462)+cover},side?0:PI/2,h/2-centre.y+(side?diameter:length)/2+.1+cover};}
VlsHatchGeometry vls_hatch_geometry(const Json& d,const Json& p,int module){auto [w,h]=module_size(d);const int modules=vls_module_count(d,p);if(module<0||module>=modules)throw std::out_of_range("VLS physical hatch index");if(text(d,"vlsVariant")=="large-side")return {-w/2,w/2,h*.485};const double x=(module-(modules-1)*.5)*w;return {x-w*.45,x+w*.43,h*.482};}
double vls_hatch_fraction(const Json& p,double time,int cell){if(p.contains("vlsHatchFraction"))return std::clamp(number(p,"vlsHatchFraction"),0.,1.);double shot=number(p,"lastLaunchS",-1e12);auto times=p.find("vlsLastLaunchS");if(times!=p.end()&&times->is_array()&&cell>=0&&size_t(cell)<times->size()&&(*times)[cell].is_number())shot=(*times)[cell].get<double>();double age=time-shot;return age>=0&&age<2.5?std::clamp(std::min(1.,(2.5-age)/.35),0.,1.):0.;}
KkvVisualGeometry vls_visual_geometry(const Json& d,const Json& p,bool detail,bool cutaway,double hatch){
 const auto kind=text(d,"vlsVariant");if(kind!="small"&&kind!="basic"&&kind!="large-side")throw std::invalid_argument("Unknown VLS variant");Builder result{{},detail};auto [w,h]=module_size(d);const auto layout=vls_storage_layout(d,p);const bool side=layout.internal,small=kind=="small",basic=kind=="basic";const int modules=vls_module_count(d,p);
 auto loaded=[&](size_t slot){auto states=p.find("ammoSlots");return states!=p.end()&&states->is_array()&&slot<states->size()?(*states)[slot].get<bool>():slot<size_t(number(p,"ammo",layout.slot_centers.size()));};
 for(int module=0;module<modules;++module){Builder m{{},detail};const double ox=side?0.:(module-(modules-1)*.5)*w,left=-w/2,right=w/2,bottom=-h/2,top=h*.462,frame=std::min(w*.04,h*.014),panel_left=side?left:small?-w*.20:-w*.34,panel_right=right-w*.015;const int rows=(side||small)?3:4,cols=side?4:1;const double pw=(panel_right-panel_left)/cols,ph=(top-bottom)/rows;
  double open=std::clamp(hatch,0.,1.);auto fractions=p.find("vlsHatchFractions");if(fractions!=p.end()&&fractions->is_array()&&size_t(module)<fractions->size())open=(*fractions)[size_t(module)].get<double>();
  // The basic reference is a single opaque column inside an open cage.
  // Its side channels are genuine alpha-zero holes: never add a backing quad.
  if(side)m.rect(left+frame,bottom+frame,w-2*frame,top-bottom-frame,M::Black);
  else if(small)m.rect(-w*.19,bottom+frame,w*.66,top-bottom-frame,M::Black);
  if(basic){for(int row=0;row<rows;++row){const double y=bottom+row*ph;m.tube({panel_left,y+ph},{panel_right,y},frame*.43,M::DarkMetal,3);m.tube({panel_left,y},{panel_right,y},frame*.48,M::DarkMetal,3);}m.tube({panel_left,top},{panel_right,top},frame*.48,M::DarkMetal,3);}
  if(!cutaway&&!side){if(small)m.rect(-w*.18,bottom+frame,w*.66,top-bottom-frame,M::Metal);else m.tube({w*.08,bottom+frame},{w*.08,top-h*.03},w*.26,M::Metal,detail?24:10);}
  if(cutaway){for(size_t slot=0;slot<layout.slot_centers.size();++slot){if(vls_slot_module_index(d,p,int(slot))!=module||!loaded(slot))continue;const auto size=text(p,"kkvSizeId",text(d,"kkvSizeId",text(d,"weaponId",small?"small":"basic")));Json spec={{"kkvSizeId",size},{"width",number(d,"kkvLengthM",size=="large"?3.:size=="small"?1.05:1.93)},{"height",number(d,"kkvDiameterM",size=="large"?.68:size=="small"?.44:.45)}};m.append(kkv_visual_geometry(spec,text(p,"kkvWarheadId","kinetic"),false),layout.slot_centers[slot]-Vec2d{ox,0},side?0:PI/2);}}
  if(small)m.poly({{left+w*.02,top},{-w*.18,top},{-w*.18,top-h*.24},{left+w*.02,top-h*.095}},M::Metal);
  for(int row=0;row<rows;++row)for(int col=0;col<cols;++col){const double x=panel_left+col*pw,y=bottom+row*ph;if(!cutaway&&(side||small)){if(small){m.poly({{x+frame,y+frame},{x+pw-frame,y+frame},{x+frame,y+ph-frame}},M::Metal);m.poly({{x+pw-frame,y+frame*2},{x+pw-frame,y+ph-frame},{x+frame*2,y+ph-frame}},M::Metal);}else{m.poly({{x+frame,y+frame},{x+pw-frame,y+frame},{x+pw-frame,y+ph-frame}},M::Metal);m.poly({{x+frame,y+frame*2},{x+frame,y+ph-frame},{x+pw-frame*2,y+ph-frame}},M::Metal);}}
   if(!cutaway)m.tube({x+frame*.4,y+(small?ph-frame*.4:frame*.4)},{x+pw-frame*.4,y+(small?frame*.4:ph-frame*.4)},frame*.55,M::DarkMetal,3);
   if((!basic&&!side)||!cutaway){if(row==0)m.tube({x,y},{x+pw,y},frame*.5,M::DarkMetal,3);m.tube({x,y+ph},{x+pw,y+ph},frame*.5,M::DarkMetal,3);}
   if(detail&&!cutaway)for(auto c:std::array<Vec2d,2>{{{x+frame*.7,y+frame*.7},{x+pw-frame*.7,y+ph-frame*.7}}})m.screw(c,frame*.20);
  }
  m.tube({panel_left,bottom},{panel_left,top},frame*.52,M::DarkMetal,3);m.tube({panel_right,bottom},{panel_right,top},frame*.52,M::DarkMetal,3);m.tube({panel_left,bottom},{panel_right,bottom},frame*.5,M::Polished,3);m.tube({panel_left,top},{panel_right,top},frame*.5,M::Polished,3);
  if(!side){Vec2d pivot{left+w*.05,top+h*.014};m.disc(pivot,w*.057,M::DarkMetal,8);m.disc(pivot,w*.043,M::Metal,8);Vec2d end=pivot+rotate({w*.88,0},open*PI/2);m.tube(pivot,end,h*.006,M::Metal,4);m.tube(pivot+Vec2d{0,h*.005},end+Vec2d{0,h*.005},h*.001,M::Polished,3);}else{const double lid_y=top+h*.014;m.rect(left,lid_y,w,std::max(h*.009,h*.34*open),M::Metal,frame*.5);for(double x:{left+w*.04,right-w*.04})m.rect(x,lid_y-h*.009,w*.035,h*.035,M::DarkMetal,frame*.1);}
  result.append(m.out,{ox,0},0);
 }
 return std::move(result.out);
}
std::vector<std::vector<Vec2d>> vls_collision_geometry(const Json& d){auto [w,h]=module_size(d);const int n=vls_module_count(d,d);std::vector<std::vector<Vec2d>> out;for(int i=0;i<n;++i){double x=(i-(n-1)*.5)*w;out.push_back({{x-w/2,-h/2},{x+w/2,-h/2},{x+w/2,h*.474},{x-w/2,h*.474}});}return out;}
std::vector<std::vector<Vec2d>> vls_collision_geometry(const Json& d,const Json&){return vls_collision_geometry(d);}

}
