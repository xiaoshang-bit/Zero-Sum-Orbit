#include "chemical_engine_geometry.hpp"
#include <set>
namespace moonflight {
namespace {
const std::set<std::string> variants={"aj10-190","be4-rp1-custom","f1","hm7b","merlin-1d","raptor-vacuum","rd180","rl10b2","rs25","yf100"};
constexpr auto steel=NtrMaterial::Steel,polished=NtrMaterial::PolishedSteel,brass=NtrMaterial::Brass;
constexpr auto red=static_cast<NtrMaterial>(10),blue=static_cast<NtrMaterial>(11),green=static_cast<NtrMaterial>(12);
const std::map<std::string,std::vector<Vec2d>> bells={
 {"aj10-190",{{.505,.120},{.565,.170},{.675,.270},{.80,.365},{.94,.460},{1,.495}}},
 {"be4-rp1-custom",{{.555,.240},{.625,.275},{.73,.345},{.84,.410},{.95,.475},{1,.495}}},
 {"f1",{{.425,.125},{.505,.220},{.62,.310},{.75,.390},{.89,.455},{1,.495}}},
 {"hm7b",{{.585,.180},{.66,.255},{.76,.345},{.86,.415},{.96,.475},{1,.495}}},
 {"merlin-1d",{{.535,.070},{.595,.140},{.695,.260},{.805,.360},{.93,.455},{1,.495}}},
 {"raptor-vacuum",{{.475,.185},{.56,.270},{.67,.345},{.79,.410},{.92,.470},{1,.495}}},
 {"rd180",{{.550,.135},{.625,.175},{.72,.205},{.82,.230},{.93,.252},{1,.255}}},
 {"rl10b2",{{.410,.055},{.50,.105},{.63,.210},{.77,.320},{.92,.450},{1,.495}}},
 {"rs25",{{.420,.125},{.51,.215},{.63,.310},{.76,.395},{.90,.460},{1,.495}}},
 {"yf100",{{.485,.180},{.57,.245},{.685,.335},{.805,.410},{.93,.470},{1,.495}}}
};
bool smooth(const NtrSurface& s){return s.role=="bell"||s.role=="sphere";}
double tangent(const std::vector<Vec2d>& p,size_t i){auto sec=[&](size_t k){return (p[k+1].y-p[k].y)/(p[k+1].x-p[k].x);};if(!i)return sec(0);if(i+1==p.size())return sec(i-1);double a=sec(i-1),b=sec(i);return a*b>0?2*a*b/(a+b):0.;}
struct Cubic {double a,b,c,d;};
Cubic coefficients(const NtrSurface& s,size_t i){auto a=s.profile[i],b=s.profile[i+1];double dx=b.x-a.x,m0=tangent(s.profile,i)*dx,m1=tangent(s.profile,i+1)*dx;return {2*a.y-2*b.y+m0+m1,-3*a.y+3*b.y-2*m0-m1,m0,a.y};}
struct Author {
 struct PipeBinding {size_t from,to;double ta,tb,fa,fb;};
 ChemicalEngineGeometry g;double w,h;std::vector<PipeBinding> bindings;
 explicit Author(const Json& d):w(std::max(.001,number(d,"width"))),h(std::max(.001,number(d,"height"))){}
 Vec2d point(double t,double side)const{return {(.5-t)*w,-side*h};}
 size_t surface(const char* role,double side,std::initializer_list<Vec2d> profile,NtrMaterial m=steel){NtrSurface s;s.role=role;s.material=m;s.center_y=-side*h;for(auto q:profile)s.profile.push_back({(.5-q.x)*w,q.y*h});g.surfaces.push_back(std::move(s));return g.surfaces.size()-1;}
 size_t cylinder(double a,double b,double r,double side=0,NtrMaterial m=steel,const char* role="pump"){double cap=std::min(.018,(b-a)*.19);auto index=surface(role,side,{{a,r*.58},{a+cap*.35,r*.86},{a+cap,r},{b-cap,r},{b-cap*.35,r*.86},{b,r*.58}},m);band(index,a+cap*.90,.010,.0050,brass);band(index,b-cap*.90,.010,.0050,brass);return index;}
 size_t sphere(double center,double length,double r,double side=0){NtrSurface s;s.role="sphere";s.center_y=-side*h;for(int i=0;i<=12;++i){double z=-1+2.*i/12.;s.profile.push_back({(.5-center-length*.5*z)*w,r*h*std::sqrt(std::max(0.,1-z*z))});}g.surfaces.push_back(std::move(s));return g.surfaces.size()-1;}
 Vec2d socket(size_t index,double t,double fraction)const{const auto& s=g.surfaces.at(index);double x=std::clamp((.5-t)*w,s.profile.back().x,s.profile.front().x);return {x,s.center_y-chemical_surface_radius(s,x)*fraction};}
 void link(size_t from,double ta,double fa,size_t to,double tb,double fb,std::initializer_list<Vec2d> via,double r=.013,NtrMaterial m=steel,bool rear=false,bool structural=false){NtrPipe p;p.radius=r*h;p.material=m;p.structural=structural;p.points.push_back(socket(from,ta,fa));for(auto q:via)p.points.push_back(point(q.x,q.y));p.points.push_back(socket(to,tb,fb));if(rear)g.rear_pipes.push_back(g.pipes.size());bindings.push_back({from,to,ta,tb,fa,fb});g.pipes.push_back(std::move(p));}
 void resolve_ports(){for(size_t i=0;i<bindings.size();++i){const auto& b=bindings[i];g.pipes[i].points.front()=socket(b.from,b.ta,b.fa);g.pipes[i].points.back()=socket(b.to,b.tb,b.fb);}}
 void band(size_t index,double t,double width=.006,double lift=.002,NtrMaterial m=polished){g.bands.push_back({index,(.5-t)*w,width*w,lift*h,m});}
 void joint(size_t index,double t,double width=.012,double lift=.006,NtrMaterial m=polished){g.bands.push_back({index,(.5-t)*w,width*w,lift*h,m,h*.0052});}
 void shape(size_t index,std::initializer_list<Vec2d> profile){auto& s=g.surfaces[index];s.profile.clear();for(auto q:profile)s.profile.push_back({(.5-q.x)*w,q.y*h});}
 size_t valve(double a,double b,double r,double side=0,NtrMaterial m=steel){return cylinder(a,b,r,side,m,"optical-fitting");}
 size_t manifold(size_t host,double t,double width,double rise=.025){const auto& parent=g.surfaces[host];double r=chemical_surface_radius(parent,(.5-t)*w)/h,side=-parent.center_y/h;return surface("optical-fitting",side,{{t-width*.5,r},{t-width*.30,r+rise},{t+width*.30,r+rise},{t+width*.5,r}},polished);}
 void rib(size_t index,double fraction,double width=.004,NtrMaterial m=polished){g.ribs.push_back({index,fraction,width*h,m});}
 size_t bell(const std::string& v,double side=0,NtrMaterial material=steel){NtrSurface s;s.role="bell";s.center_y=-side*h;s.material=material;for(auto q:bells.at(v))s.profile.push_back({(.5-q.x)*w,q.y*h});g.surfaces.push_back(std::move(s));return g.surfaces.size()-1;}
};
void reference_detail(Author& a,const std::string& v){
 // These indices refer to the immediately preceding authored major assemblies,
 // never a nearest-body search. Added pump/valve parts have real visible metal
 // envelopes and their branch pipes terminate on the actual source hardware.
 if(v=="aj10-190"){
  const size_t head=1,trunk=2,left=3,right=5,lower=7,big=8,small=9,bell=10;
  a.shape(trunk,{{.145,.075},{.18,.085},{.29,.075},{.33,.065},{.39,.085},{.445,.075},{.475,.105},{.505,.120}});
  auto p=a.valve(.28,.395,.036,-.22),q=a.valve(.365,.465,.045,-.035),r=a.valve(.30,.38,.034,.30,brass),s=a.valve(.405,.475,.030,-.17),valve=a.valve(.435,.466,.022,.14,red);
  a.link(left,.135,.5,head,.12,-.7,{{.145,-.13},{.115,-.09}},.010);a.link(head,.095,.65,right,.14,-.65,{{.09,.17},{.12,.19}},.012);a.link(left,.12,-.6,p,.30,-.4,{{.15,-.29},{.245,-.28}},.010);
  a.link(p,.38,.65,lower,.36,.7,{{.405,-.145},{.40,-.22}},.011);a.link(big,.285,-.70,q,.38,-.6,{{.315,-.095},{.345,-.095}},.012);a.link(q,.45,.60,trunk,.48,-.5,{{.466,.02}},.011);a.link(right,.24,.75,r,.32,-.5,{{.28,.28}},.010);
  a.link(r,.365,-.5,small,.365,.70,{{.39,.24}},.011);a.link(lower,.41,.7,s,.42,-.6,{{.42,-.20}},.010);a.link(s,.46,.7,bell,.525,-.6,{{.485,-.10},{.515,-.16}},.012);a.link(small,.40,.65,valve,.445,-.5,{{.42,.16}},.009);a.link(valve,.46,.5,trunk,.475,.75,{{.475,.16}},.010);
  for(double t:{.045,.075,.11})a.joint(head,t,.008,.004);for(double t:{.335,.415,.465})a.joint(trunk,t,.010,.005);a.joint(trunk,.487,.016,.008);a.joint(bell,.510,.016,.007);a.joint(bell,.548,.010,.005,brass);a.joint(bell,.580,.009,.004);
 }else if(v=="be4-rp1-custom"){
  const size_t head=1,trunk=2,left=3,leftlow=4,right=5,rightlow=6,bell=9;
  a.shape(trunk,{{.20,.080},{.23,.105},{.335,.100},{.39,.085},{.445,.105},{.485,.145},{.525,.205},{.555,.240}});
  auto p=a.valve(.16,.25,.035,-.075),q=a.valve(.265,.35,.040,.09),r=a.valve(.385,.48,.048,-.14),s=a.valve(.415,.505,.037,.19),control=a.valve(.315,.355,.023,-.32,red),collector=a.manifold(bell,.575,.022,.025);
  a.link(head,.12,-.6,p,.18,.6,{{.13,-.07}},.012);a.link(p,.24,-.6,leftlow,.31,.7,{{.26,-.15},{.29,-.18}},.012);a.link(right,.27,-.7,q,.28,.7,{{.26,.13}},.013);a.link(q,.335,-.7,r,.405,.7,{{.36,.0},{.375,-.08}},.015);
  a.link(leftlow,.37,.7,r,.42,-.7,{{.385,-.16}},.017);a.link(rightlow,.43,-.6,s,.445,.7,{{.44,.15}},.013);a.link(s,.49,-.6,trunk,.51,.6,{{.505,.12}},.012);a.link(r,.47,.7,collector,.575,-.7,{{.50,-.11},{.545,-.22}},.019);a.link(control,.34,.6,leftlow,.35,-.7,{{.36,-.30}},.009);
  a.link(head,.09,.8,right,.18,-.5,{{.10,.15},{.13,.17}},.010);a.link(left,.20,.6,trunk,.325,-.75,{{.22,-.075},{.28,-.12}},.011);a.link(q,.31,.7,rightlow,.38,-.7,{{.335,.17}},.012);
  for(double t:{.055,.11,.18})a.joint(head,t,.010,.005);for(double t:{.255,.345,.445,.510})a.joint(trunk,t,.010,.006);a.joint(trunk,.545,.018,.008);a.joint(bell,.563,.018,.007,brass);a.joint(collector,.575,.010,.007);a.joint(bell,.604,.010,.005);
 }else if(v=="f1"){
  const size_t head=1,trunk=2,left=3,red1=4,red2=5,bell=7;
  a.g.surfaces[trunk].center_y=0;a.shape(trunk,{{.16,.105},{.19,.125},{.25,.135},{.30,.120},{.35,.105},{.38,.095},{.405,.108},{.425,.125}});
  auto p=a.valve(.115,.205,.044,-.12),q=a.valve(.205,.285,.050,.15),r=a.valve(.305,.385,.046,-.10),gate=a.valve(.255,.28,.027,.02,red),collector=a.manifold(bell,.595,.030,.035);
  // The conspicuous wide return is joined to a real transverse shoulder
  // collector, rather than ending with a diagonal cut on a featureless wall.
  auto& main=a.g.pipes[2];a.bindings[2].to=collector;a.bindings[2].tb=.595;a.bindings[2].fb=-.94;main.points.insert(main.points.end()-1,a.point(.595,-.35));
  a.link(head,.13,-.6,p,.13,.6,{{.12,-.07}},.013);a.link(p,.195,-.6,left,.24,.7,{{.215,-.17}},.016);a.link(head,.14,.8,q,.22,.6,{{.15,.18},{.18,.23}},.015);a.link(q,.27,-.7,trunk,.29,.7,{{.28,.10}},.015);
  a.link(left,.30,.7,r,.33,-.7,{{.31,-.16}},.015);a.link(r,.375,.6,trunk,.395,-.7,{{.395,-.075}},.013);a.link(gate,.27,-.5,trunk,.275,-.75,{{.285,-.035}},.010,red);a.link(red1,.16,-.7,q,.235,.7,{{.185,.25},{.20,.20}},.011);a.link(red2,.34,-.7,trunk,.365,.8,{{.355,.22}},.012);
  a.link(trunk,.385,.7,collector,.595,.85,{{.41,.20},{.45,.23},{.53,.29}},.022);for(double t:{.18,.245,.315,.37})a.joint(trunk,t,.012,.006);a.joint(trunk,.410,.016,.009);a.joint(bell,.435,.016,.008);a.joint(bell,.472,.010,.006);a.joint(collector,.595,.012,.008);
 }else if(v=="hm7b"){
  const size_t head=1,main=2,left=3,trunk=6,bell=7;
  a.shape(trunk,{{.35,.07},{.38,.09},{.425,.11},{.465,.085},{.505,.115},{.55,.155},{.585,.18}});a.shape(main,{{.135,.115},{.15,.15},{.30,.15},{.327,.13},{.35,.055}});
  auto p=a.valve(.07,.15,.032,.125),q=a.valve(.195,.285,.035,-.015),r=a.valve(.34,.435,.032,.15),s=a.valve(.43,.51,.028,-.16),c=a.valve(.31,.34,.023,-.28,brass);
  a.link(head,.08,.7,p,.09,-.6,{{.07,.07}},.010);a.link(p,.14,.6,main,.17,-.7,{{.16,.16}},.012);a.link(left,.26,.7,q,.23,-.7,{{.25,-.05}},.012);a.link(q,.275,.65,trunk,.39,-.7,{{.31,.05},{.36,.03}},.012);
  a.link(main,.33,-.7,r,.36,.6,{{.35,.10}},.013);a.link(r,.42,-.6,trunk,.465,.7,{{.44,.10}},.012);a.link(left,.39,-.7,s,.45,-.6,{{.41,-.24}},.012);a.link(s,.50,.6,bell,.60,-.7,{{.54,-.15},{.58,-.18}},.012);a.link(c,.325,.5,left,.31,-.7,{{.33,-.22}},.009);
  for(double t:{.18,.245,.30})a.joint(main,t,.008,.004);for(double t:{.38,.44,.505})a.joint(trunk,t,.010,.005);a.joint(trunk,.570,.014,.007);a.joint(bell,.592,.014,.007);a.joint(bell,.628,.010,.005,brass);
 }else if(v=="merlin-1d"){
  const size_t stem=1,trunk=2,right=3,left=4,bell=5;
  a.g.surfaces[trunk].center_y=0;
  a.shape(trunk,{{.18,.16},{.235,.16},{.285,.13},{.34,.12},{.385,.09},{.43,.07},{.47,.095},{.505,.12},{.535,.07}});
  auto p=a.valve(.24,.33,.045,.18),q=a.valve(.29,.365,.037,-.10),gate=a.valve(.195,.225,.022,.065,red),r=a.valve(.36,.42,.032,.14),collector=a.manifold(bell,.610,.018,.025);
  a.link(right,.19,-.7,p,.255,.65,{{.21,.18}},.016);a.link(p,.32,-.7,trunk,.34,.7,{{.335,.11}},.012);a.link(left,.23,.7,q,.31,-.7,{{.27,-.15}},.013);a.link(q,.355,.65,trunk,.385,-.65,{{.37,-.025}},.011);
  a.link(gate,.21,-.5,stem,.17,.65,{{.18,.035}},.009);a.link(p,.30,.7,r,.38,.7,{{.34,.22},{.365,.20}},.013);a.link(r,.415,-.6,bell,.54,.75,{{.45,.13},{.49,.08}},.014);a.link(trunk,.425,-.7,collector,.61,-.8,{{.46,-.20},{.55,-.19}},.021);
  for(double t:{.055,.10,.145})a.joint(stem,t,.006,.003);for(double t:{.195,.265,.35,.43,.505})a.joint(trunk,t,.013,.007);a.joint(bell,.545,.014,.007);a.joint(collector,.61,.010,.006);a.joint(bell,.63,.008,.004);
  for(double side:{-.085,.02})a.link(0,.02,side<0?-.5:.5,trunk,.185,side<0?-.55:.55,{{.10,side}},.0045,steel,true,true);
 }else if(v=="raptor-vacuum"){
  const size_t head=1,trunk=2,left=3,right=4,bell=6;
  a.g.surfaces[trunk].center_y=0;
  a.shape(trunk,{{.105,.09},{.125,.12},{.20,.12},{.255,.105},{.32,.13},{.37,.115},{.425,.13},{.455,.16},{.475,.185}});
  auto p=a.valve(.11,.205,.047,.11),q=a.valve(.22,.31,.040,-.14),r=a.valve(.31,.39,.040,.14),gate=a.valve(.13,.155,.022,.31,red),collector=a.manifold(bell,.493,.018,.022);
  a.link(head,.075,-.6,p,.13,-.7,{{.09,.055}},.014);a.link(left,.14,.7,q,.24,-.7,{{.18,-.08}},.016);a.link(p,.19,.65,right,.20,-.7,{{.21,.20}},.015);a.link(q,.30,.7,trunk,.33,-.7,{{.32,-.06}},.013);
  a.link(right,.28,-.7,r,.33,.65,{{.30,.18}},.017);a.link(r,.38,-.7,collector,.493,.75,{{.40,.10},{.44,.16}},.017);a.link(gate,.145,-.5,right,.16,.75,{{.165,.27}},.009,red);a.link(left,.15,-.7,collector,.493,-.8,{{.18,-.25},{.24,-.23},{.37,-.22},{.45,-.24}},.018);
  for(double t:{.045,.08})a.joint(head,t,.009,.005);for(double t:{.135,.205,.26,.33,.39})a.joint(trunk,t,.010,.006);a.joint(trunk,.455,.016,.008);a.joint(bell,.483,.016,.007,brass);a.joint(collector,.493,.009,.007);a.joint(bell,.530,.010,.005);
 }else if(v=="rd180"){
  const size_t trunk=1,left=4,right=5,lb=12,rb=13;
  a.shape(6,{{.345,.025},{.37,.09},{.40,.12},{.46,.12},{.485,.08},{.515,.065},{.55,.135}});a.g.surfaces[6].center_y=.245*a.h;
  a.shape(7,{{.36,.025},{.385,.09},{.42,.115},{.465,.115},{.49,.075},{.515,.065},{.55,.135}});a.g.surfaces[7].center_y=-.245*a.h;
  auto p=a.valve(.16,.24,.040,-.055),q=a.valve(.26,.35,.046,.07),r=a.valve(.35,.435,.034,-.055),vl=a.valve(.23,.265,.025,-.31,green),vr=a.valve(.235,.27,.024,.31,green);
  a.link(left,.20,.7,p,.18,-.7,{{.18,-.10}},.014);a.link(p,.23,.65,trunk,.25,-.6,{{.245,-.015}},.013);a.link(right,.23,-.7,q,.28,.7,{{.25,.12}},.016);a.link(q,.34,-.7,r,.37,.7,{{.35,.015}},.015);a.link(r,.425,-.6,6,.46,.6,{{.44,-.12}},.014);
  a.link(vl,.245,-.5,8,.31,.6,{{.265,-.37}},.011);a.link(vr,.25,.5,9,.31,-.6,{{.27,.37}},.011);a.link(trunk,.36,-.7,6,.43,.7,{{.38,-.07},{.42,-.12}},.019);a.link(trunk,.39,.7,7,.45,-.7,{{.41,.10},{.44,.16}},.018);
  for(double t:{.135,.20,.275,.34,.42,.485})a.joint(trunk,t,.010,.005);for(size_t pump:{size_t(6),size_t(7)})for(double t:{.40,.47,.515,.54})a.joint(pump,t,.009,.005);for(size_t bell:{lb,rb})for(double t:{.558,.585,.615,.65,.675})a.joint(bell,t,.009,.0045);
  for(size_t top:{size_t(2),size_t(3)})for(double t:{.012,.030})a.joint(top,t,.006,.004,steel);
 }else if(v=="rl10b2"){
  const size_t head=1,trunk=2,left=3,right=5,bell=6;
  auto p=a.valve(.155,.225,.033,-.13),q=a.valve(.245,.31,.030,.15),r=a.valve(.29,.365,.026,-.12),collector=a.manifold(bell,.54,.016,.018);
  a.link(head,.12,-.7,p,.17,.7,{{.14,-.10}},.011);a.link(left,.13,.7,p,.19,-.7,{{.155,-.20}},.012);a.link(right,.18,-.7,q,.26,.65,{{.21,.15}},.012);a.link(p,.21,.7,r,.31,-.7,{{.25,-.11}},.011);a.link(q,.30,-.7,trunk,.34,.7,{{.32,.10}},.011);a.link(r,.35,.7,trunk,.38,-.7,{{.37,-.07}},.010);
  for(double t:{.045,.08,.12})a.joint(head,t,.008,.005);for(double t:{.17,.21,.275,.34,.39})a.joint(trunk,t,.011,.006,brass);a.joint(bell,.419,.013,.007);a.joint(bell,.455,.008,.004);a.joint(collector,.54,.009,.005);
  for(double side:{-.08,.075})a.link(0,.02,side<0?-.6:.6,trunk,.20,side<0?-.65:.65,{{.08,side},{.14,side}},.004,steel,true,true);
 }else if(v=="rs25"){
  const size_t head=1,trunk=2,left=3,right=4,redcan=5,bell=7;
  a.shape(trunk,{{.155,.10},{.18,.125},{.225,.135},{.27,.115},{.32,.14},{.37,.12},{.42,.125}});
  auto p=a.valve(.19,.27,.044,-.11),q=a.valve(.24,.32,.040,.12),r=a.valve(.31,.385,.037,-.08),gate=a.valve(.185,.215,.027,.23,red),gate2=a.valve(.345,.375,.025,-.18,red),collector=a.manifold(bell,.515,.026,.030);
  a.link(left,.17,.7,p,.20,-.7,{{.18,-.11}},.014);a.link(right,.18,-.7,q,.26,.7,{{.215,.12}},.014);a.link(p,.25,.65,r,.33,-.65,{{.28,-.06}},.013);a.link(q,.31,-.7,trunk,.34,.7,{{.325,.06}},.013);a.link(r,.375,.7,collector,.515,-.7,{{.40,-.04},{.45,-.16}},.016);
  a.link(gate,.20,-.5,right,.18,.7,{{.17,.22}},.010,red);a.link(gate2,.36,.5,trunk,.37,-.7,{{.375,-.14}},.010,red);a.link(redcan,.29,.7,p,.24,-.7,{{.30,-.20},{.27,-.16}},.013);a.link(left,.195,-.7,collector,.515,-.90,{{.215,-.32},{.39,-.35},{.50,-.30}},.024);
  for(double t:{.05,.10})a.joint(head,t,.010,.005);for(double t:{.175,.225,.275,.325,.38,.410})a.joint(trunk,t,.011,.006);a.joint(bell,.429,.014,.007);a.joint(bell,.465,.011,.006);a.joint(collector,.515,.010,.007);
 }else if(v=="yf100"){
  const size_t head=1,trunk=2,left=3,mid=4,right=6,bell=9;
  a.shape(trunk,{{.14,.09},{.17,.115},{.23,.12},{.28,.10},{.335,.13},{.38,.12},{.43,.14},{.465,.17},{.485,.18}});
  auto p=a.valve(.06,.15,.040,.12),q=a.valve(.21,.29,.037,-.12),r=a.valve(.31,.385,.040,.13),gate=a.valve(.27,.30,.023,-.29,red),collector=a.manifold(bell,.495,.020,.024);
  a.link(head,.075,.7,p,.08,-.7,{{.06,.04}},.013);a.link(p,.14,-.6,mid,.22,.7,{{.17,.07}},.014);a.link(left,.16,.7,q,.23,-.7,{{.19,-.14}},.014);a.link(mid,.28,-.7,q,.25,.65,{{.29,-.055}},.014);a.link(right,.31,-.7,r,.335,.7,{{.31,.20}},.015);a.link(r,.375,-.7,collector,.495,.7,{{.41,.11},{.455,.16}},.016);
  a.link(gate,.285,.6,q,.265,-.7,{{.30,-.19}},.010,red);a.link(head,.11,-.7,left,.12,.7,{{.105,-.10}},.013);a.link(mid,.24,.7,right,.29,-.65,{{.23,.20},{.26,.23}},.017);
  for(double t:{.06,.10})a.joint(head,t,.010,.005);for(double t:{.17,.245,.315,.38,.435,.475})a.joint(trunk,t,.010,.006);a.joint(bell,.494,.014,.007);a.joint(collector,.495,.010,.007);a.joint(bell,.535,.011,.005,brass);
 }
}
}
bool is_chemical_engine_definition(const Json& d){return variants.count(text(d,"chemicalVariant"))!=0;}
double chemical_surface_radius(const NtrSurface& s,double x){if(s.profile.empty())return 0;if(x>=s.profile.front().x)return s.profile.front().y;if(x<=s.profile.back().x)return s.profile.back().y;for(size_t i=1;i<s.profile.size();++i)if(x>=s.profile[i].x){auto a=s.profile[i-1],b=s.profile[i];double u=(x-a.x)/(b.x-a.x);if(!smooth(s))return a.y+(b.y-a.y)*u;auto c=coefficients(s,i-1);return std::max(0.,((c.a*u+c.b)*u+c.c)*u+c.d);}return 0;}
double chemical_surface_slope(const NtrSurface& s,double x){if(s.profile.size()<2)return 0;for(size_t i=1;i<s.profile.size();++i)if(x>=s.profile[i].x||i+1==s.profile.size()){auto a=s.profile[i-1],b=s.profile[i];double dx=b.x-a.x;if(std::abs(dx)<1e-12)return 0;if(!smooth(s))return (b.y-a.y)/dx;double t=std::clamp((x-a.x)/dx,0.,1.);auto c=coefficients(s,i-1);return (3*c.a*t*t+2*c.b*t+c.c)/dx;}return 0;}
std::vector<Vec2d> chemical_surface_render_profile(const NtrSurface& s,int subdivisions){if(!smooth(s)||s.profile.size()<2)return s.profile;std::vector<Vec2d> p;int n=std::clamp(subdivisions,12,96);p.reserve(n+1);for(int i=0;i<=n;++i){double x=s.profile.front().x+(s.profile.back().x-s.profile.front().x)*i/n;p.push_back({x,chemical_surface_radius(s,x)});}return p;}
std::vector<ChemicalEngineOutlet> chemical_engine_outlets(const Json& d){auto found=bells.find(text(d,"chemicalVariant"));if(found==bells.end())return {};double w=std::max(.001,number(d,"width")),h=std::max(.001,number(d,"height")),r=found->second.back().y*h;if(text(d,"chemicalVariant")=="rd180")return {{{-w*.5,h*.245},r,.5},{{-w*.5,-h*.245},r,.5}};return {{{-w*.5,0},r,1}};}
ChemicalEngineGeometry chemical_engine_geometry(const Json& d){
 if(!is_chemical_engine_definition(d))return {};Author a(d);auto v=text(d,"chemicalVariant");size_t mount=v=="rd180"?a.cylinder(.085,.115,.030,0,steel,"optical-fitting"):a.cylinder(0,.024,.11,0,steel,"mount");
 if(v=="aj10-190"){
  auto head=a.cylinder(.025,.145,.115),trunk=a.cylinder(.145,.495,.075,0,steel,"chamber"),left=a.cylinder(.04,.145,.062,-.24),redcan=a.cylinder(.205,.335,.075,-.335,red),right=a.cylinder(.105,.265,.046,.245),gold=a.cylinder(.025,.12,.037,.35,brass),lower=a.cylinder(.33,.435,.045,-.24);
  auto sphere=a.sphere(.225,.175,.205,-.01),small=a.sphere(.365,.105,.118,.11),bell=a.bell(v);a.band(sphere,.225,.003,.0015);a.band(small,.365,.003,.0015);a.rib(sphere,0,.002);a.rib(small,0,.002);
  a.link(mount,.015,.8,head,.07,.75,{{.03,.17},{.07,.18}},.016);a.link(head,.08,.9,right,.13,-.8,{{.065,.20}},.018);a.link(head,.11,-.9,left,.085,.7,{{.06,-.16}},.014);a.link(left,.135,-.4,redcan,.22,-.6,{{.16,-.34},{.195,-.36}},.017);a.link(redcan,.326,.1,lower,.405,-.5,{{.37,-.29}},.012);a.link(lower,.425,-.5,trunk,.475,-.7,{{.465,-.34},{.485,-.15}},.019);
  a.link(right,.24,.8,gold,.10,-.6,{{.20,.36},{.12,.38}},.013);a.link(right,.26,.8,trunk,.44,.75,{{.285,.31},{.405,.31},{.44,.13}},.018);a.link(trunk,.18,-.8,sphere,.18,-.7,{{.155,-.22}},.010,steel,true);a.link(trunk,.34,.8,small,.34,-.6,{{.32,.075}},.012);a.link(sphere,.29,-.65,trunk,.34,-.8,{{.315,-.16}},.010,steel,true);a.link(small,.395,.75,trunk,.455,.6,{{.42,.18},{.455,.10}},.012);
  a.link(trunk,.48,-.6,bell,.56,-.75,{{.49,-.23},{.575,-.21}},.020);a.link(trunk,.485,.75,bell,.512,.6,{{.497,.16}},.012);for(double t:{.58,.66,.735,.81,.89,.965})a.band(bell,t,.0025,.0008);
 }else if(v=="be4-rp1-custom"){
  auto head=a.cylinder(.025,.20,.115),trunk=a.cylinder(.20,.555,.095,0,steel,"chamber"),l1=a.cylinder(.11,.29,.060,-.18),l2=a.cylinder(.285,.43,.080,-.23),r1=a.cylinder(.12,.30,.040,.19),r2=a.cylinder(.31,.465,.055,.22),blue1=a.cylinder(.035,.175,.041,.335,blue),blue2=a.cylinder(.05,.185,.035,.425,blue),bell=a.bell(v);
  a.link(mount,.015,-.5,head,.07,-.7,{{.035,-.15}},.012);a.link(head,.08,-.8,l1,.13,-.7,{{.065,-.31},{.10,-.35}},.027);a.link(l1,.16,-.6,l2,.32,-.7,{{.15,-.41},{.25,-.42},{.29,-.32}},.029);a.link(l2,.40,-.4,trunk,.50,-.85,{{.46,-.34},{.50,-.21}},.027);
  a.link(head,.145,.9,r1,.16,-.7,{{.14,.16}},.016);a.link(r1,.285,.7,r2,.33,.5,{{.30,.265}},.016);a.link(blue1,.165,-.4,r1,.285,.8,{{.19,.31},{.23,.23}},.014);a.link(blue2,.178,-.2,blue1,.16,.6,{{.19,.405},{.19,.34}},.013);a.link(head,.06,.75,blue1,.05,-.5,{{.03,.22},{.035,.335}},.012);
  a.link(l1,.265,.6,r2,.33,-.8,{{.245,-.06},{.225,.11},{.23,.25},{.29,.32}},.025);a.link(l2,.32,-.7,trunk,.49,-.7,{{.305,-.39},{.335,-.35},{.39,-.06},{.46,-.10}},.032);a.link(r2,.45,.7,bell,.57,.8,{{.49,.30},{.52,.23}},.020);a.link(trunk,.525,-.7,bell,.635,-.85,{{.55,-.26},{.62,-.37}},.018);a.link(trunk,.50,.7,bell,.56,.4,{{.535,.18}},.016);for(double t:{.605,.71,.805,.90,.975})a.band(bell,t,.003,.0009);
 }else if(v=="f1"){
  auto head=a.cylinder(.025,.16,.067,.055),trunk=a.cylinder(.16,.425,.12,.025,steel,"chamber"),lp=a.cylinder(.09,.395,.10,-.25),rp=a.cylinder(.085,.185,.045,.33,red),rp2=a.cylinder(.295,.395,.048,.34,red),mid=a.cylinder(.115,.235,.052,-.07),bell=a.bell(v,0,static_cast<NtrMaterial>(13));
  a.link(mount,.015,.4,head,.045,-.6,{{.025,-.03}},.012);a.link(head,.06,-.7,lp,.11,.6,{{.02,-.12},{.025,-.16},{.065,-.17}},.017);a.link(lp,.38,-.4,bell,.60,.7,{{.46,-.35},{.57,-.36},{.585,.10},{.59,.34}},.040);a.link(lp,.20,.7,rp,.13,-.7,{{.235,-.11},{.17,.16},{.095,.27}},.029);a.link(head,.10,.6,rp,.09,-.7,{{.075,.19},{.075,.30}},.013);
  a.link(rp,.18,.2,rp2,.31,.1,{{.225,.37},{.255,.41},{.29,.36}},.017);a.link(rp2,.385,-.7,trunk,.39,.8,{{.42,.28}},.019);a.link(trunk,.22,-.8,mid,.20,-.7,{{.22,-.15}},.014);a.link(mid,.23,.6,trunk,.29,-.7,{{.25,-.04}},.013);a.link(trunk,.31,.8,lp,.30,.65,{{.31,.20},{.33,.04},{.32,-.12}},.020);a.link(trunk,.405,-.8,bell,.46,-.6,{{.43,-.12}},.018);a.link(trunk,.40,.8,bell,.44,.65,{{.422,.17}},.018);
  for(double t:{.46,.495,.54,.63,.68,.735,.795,.86,.92,.978})a.band(bell,t,.005,.0018);
 }else if(v=="hm7b"){
  auto head=a.cylinder(.015,.17,.082,.015),main=a.cylinder(.135,.35,.15,.17),left=a.cylinder(.235,.415,.072,-.13),p1=a.cylinder(.045,.15,.038,-.20),p2=a.cylinder(.035,.14,.035,.28),trunk=a.cylinder(.35,.585,.070,0,steel,"chamber"),bell=a.bell(v);
  a.link(mount,.01,-.5,head,.035,-.5,{{.025,-.06}},.012);a.link(head,.065,-.7,p1,.075,.7,{{.06,-.12}},.012);a.link(head,.06,.8,p2,.06,-.6,{{.04,.17}},.012);a.link(p2,.125,.6,main,.17,.7,{{.11,.35},{.13,.37}},.018);
  a.link(p1,.09,-.7,trunk,.51,-.8,{{.10,-.42},{.24,-.43},{.32,-.40},{.37,-.35},{.47,-.35},{.51,-.19}},.023);a.link(p1,.14,-.4,left,.25,-.7,{{.155,-.31},{.205,-.33}},.017);a.link(left,.39,-.6,trunk,.46,-.8,{{.425,-.22},{.46,-.18}},.015);a.link(main,.30,.8,trunk,.42,.7,{{.34,.40},{.385,.30},{.405,.19}},.018);
  a.link(main,.23,-.75,left,.28,.7,{{.235,.02},{.255,-.06}},.014);a.link(trunk,.465,-.7,bell,.61,-.7,{{.48,-.20},{.53,-.14},{.575,-.20}},.016);a.link(trunk,.50,.7,bell,.595,.65,{{.515,.22},{.555,.28},{.59,.18}},.015);a.band(main,.205,.004,.001);a.band(main,.275,.004,.001);for(double t:{.605,.71,.81,.91,.985})a.band(bell,t,.003,.001);
 }else if(v=="merlin-1d"){
  a.g.surfaces[mount].material=red;auto stem=a.cylinder(.025,.185,.024,-.04,steel,"chamber"),trunk=a.surface("chamber",-.025,{{.18,.16},{.245,.16},{.33,.12},{.385,.085},{.43,.10},{.49,.07},{.535,.07}},NtrMaterial::DarkSteel),right=a.cylinder(.145,.315,.067,.25),left=a.cylinder(.14,.285,.035,-.24),bell=a.bell(v);
  a.link(mount,.018,-.85,trunk,.185,-.85,{{.12,-.18}},.010,steel,true,true);a.link(mount,.018,.85,trunk,.185,.85,{{.12,.13}},.010,steel,true,true);a.link(mount,.018,0,stem,.17,0,{},.013,steel,true,true);a.link(stem,.10,.7,right,.16,-.7,{{.08,.12},{.075,.23}},.017);
  a.link(trunk,.225,-.8,bell,.51,-.7,{{.225,-.38},{.34,-.34},{.435,-.28},{.475,-.17}},.022);a.link(right,.18,-.8,trunk,.215,-.8,{{.20,.12},{.20,-.17}},.025);a.link(right,.30,.8,bell,.455,-.7,{{.33,.30},{.405,.28},{.42,-.10}},.022);a.link(left,.18,-.5,trunk,.24,-.7,{{.19,-.27}},.013);a.link(left,.26,.7,trunk,.32,-.7,{{.29,-.14}},.012);a.link(trunk,.38,.8,bell,.535,.65,{{.42,.14},{.47,.12}},.013);a.band(trunk,.205,.010,.004,brass);a.band(bell,.61,.006,.0025);for(double t:{.72,.845,.96})a.band(bell,t,.002,.0008);
 }else if(v=="raptor-vacuum"){
  auto head=a.cylinder(.015,.105,.065,.08),trunk=a.cylinder(.105,.47,.115,-.025,steel,"chamber"),lp=a.cylinder(.035,.165,.060,-.14),rp=a.cylinder(.125,.325,.065,.28),mid=a.cylinder(.185,.285,.045,-.27),bell=a.bell(v);
  a.link(mount,.015,.5,head,.045,-.5,{{.025,.015}},.012);a.link(head,.07,-.7,lp,.09,.7,{{.06,-.035}},.016);a.link(head,.075,.8,rp,.15,-.7,{{.08,.26},{.11,.33}},.021);a.link(lp,.15,-.7,trunk,.36,.6,{{.18,-.30},{.18,-.15},{.24,.05},{.29,.28},{.34,.25}},.031);
  a.link(lp,.155,-.6,mid,.20,-.7,{{.18,-.35}},.018);a.link(mid,.27,-.6,bell,.51,-.8,{{.31,-.35},{.37,-.38},{.43,-.24},{.49,-.23}},.022);a.link(rp,.30,.8,trunk,.35,.8,{{.34,.33},{.355,.20}},.028);a.link(trunk,.31,-.8,rp,.26,-.7,{{.35,-.13},{.36,.18}},.023);a.link(trunk,.39,-.8,bell,.475,-.7,{{.41,-.25},{.46,-.21}},.018);a.link(trunk,.43,.7,bell,.495,.8,{{.455,.26},{.48,.19}},.016);for(double t:{.505,.59,.68,.78,.89,.975})a.band(bell,t,.0028,.0008);a.band(bell,.975,.004,.001,brass);
 }else if(v=="rd180"){
  auto central=a.cylinder(.10,.505,.115),lhead=a.cylinder(0,.045,.145,-.275,red,"mount"),rhead=a.cylinder(0,.045,.145,.275,red,"mount"),lp=a.cylinder(.15,.37,.075,-.17),rp=a.cylinder(.12,.30,.068,.18),left=a.sphere(.425,.16,.12,-.20),right=a.sphere(.435,.15,.115,.225),greenl=a.cylinder(.27,.395,.045,-.415,green),greenr=a.cylinder(.26,.385,.043,.425,green),gl2=a.cylinder(.41,.56,.034,-.42,green),gr2=a.cylinder(.405,.555,.035,.43,green),lb=a.bell(v,-.245),rb=a.bell(v,.245);
  a.link(lhead,.02,-.6,lp,.18,-.5,{{.10,-.39}},.012,steel,true,true);a.link(lhead,.02,.6,lp,.18,.6,{{.10,-.16}},.012,steel,true,true);a.link(rhead,.02,-.6,rp,.15,-.6,{{.09,.16}},.012,steel,true,true);a.link(rhead,.02,.6,rp,.15,.6,{{.09,.39}},.012,steel,true,true);
  a.link(lhead,.025,.6,central,.11,-.7,{{.055,-.12},{.06,-.04}},.018);a.link(rhead,.025,-.6,central,.11,.7,{{.055,.12},{.06,.04}},.018);a.link(lp,.19,-.6,greenl,.285,.6,{{.19,-.39},{.24,-.46}},.023);a.link(rp,.18,.6,greenr,.28,-.6,{{.20,.37},{.24,.46}},.023);a.link(greenl,.38,.3,gl2,.43,-.3,{{.405,-.43}},.015);a.link(greenr,.37,-.3,gr2,.43,.3,{{.395,.43}},.014);
  a.link(lp,.34,.7,left,.38,-.7,{{.36,-.12}},.023);a.link(rp,.28,-.7,right,.40,.6,{{.32,.15},{.36,.25}},.027);a.link(central,.22,-.8,right,.40,.8,{{.255,.18},{.31,.31},{.37,.34}},.037);a.link(central,.32,.7,left,.425,.7,{{.35,.13},{.39,.02},{.45,-.08}},.036);a.link(left,.475,-.6,lb,.56,-.6,{{.52,-.33}},.021);a.link(right,.48,.6,rb,.56,.6,{{.525,.33}},.022);a.link(central,.48,-.7,lb,.565,.6,{{.515,-.12}},.024);a.link(central,.48,.7,rb,.565,-.6,{{.515,.12}},.024);a.link(gl2,.54,.6,lb,.575,-.75,{{.56,-.37}},.015);a.link(gr2,.54,-.6,rb,.575,.75,{{.56,.37}},.015);
  for(auto b:{lb,rb})for(double t:{.57,.595,.62,.65,.685,.77,.86,.95})a.band(b,t,t<.69?.005:.0025,.0015);
 }else if(v=="rl10b2"){
  auto head=a.cylinder(.02,.155,.10,-.005),trunk=a.surface("chamber",0,{{.15,.13},{.19,.14},{.25,.095},{.305,.075},{.355,.095},{.39,.08},{.41,.055}}),lp=a.cylinder(.06,.145,.055,-.28),lp2=a.cylinder(.185,.255,.045,-.32),rp=a.cylinder(.15,.25,.048,.26),bell=a.bell(v);
  a.link(mount,.015,-.5,head,.045,-.7,{{.025,-.08}},.012);a.link(head,.08,-.7,lp,.10,.7,{{.07,-.17}},.013);a.link(lp,.14,-.3,lp2,.20,.7,{{.17,-.31}},.015);a.link(head,.13,.8,rp,.17,-.7,{{.13,.20}},.013);a.link(lp2,.22,-.7,trunk,.285,-.8,{{.31,-.44},{.32,-.34},{.255,-.16}},.020);a.link(rp,.22,.7,trunk,.285,.8,{{.29,.33},{.33,.21},{.27,.13}},.019);
  a.link(lp2,.245,-.5,bell,.43,-.65,{{.315,-.37},{.395,-.36},{.435,-.16}},.018);a.link(rp,.245,.7,trunk,.37,.65,{{.32,.37},{.345,.23}},.016);a.link(trunk,.36,-.7,bell,.56,-.8,{{.38,-.19},{.43,-.14},{.535,-.19}},.018);a.link(trunk,.39,.7,bell,.435,.6,{{.41,.13}},.011);a.band(bell,.54,.006,.0025);for(double t:{.68,.83,.97})a.band(bell,t,.0022,.0006);
 }else if(v=="rs25"){
  auto head=a.cylinder(.015,.155,.080,.015),trunk=a.cylinder(.155,.42,.12,0,steel,"chamber"),lp=a.cylinder(.07,.20,.045,-.15),rp=a.cylinder(.075,.20,.040,.18),redcan=a.cylinder(.245,.335,.052,-.28,red),lower=a.cylinder(.35,.49,.050,-.32),bell=a.bell(v,0,static_cast<NtrMaterial>(13));
  a.link(mount,.01,-.5,head,.055,-.6,{{.03,-.08}},.013);a.link(head,.09,-.7,lp,.11,.7,{{.085,-.08}},.012);a.link(head,.085,.8,rp,.10,-.7,{{.07,.10}},.014);a.link(lp,.17,-.7,lower,.38,-.7,{{.155,-.35},{.21,-.43},{.30,-.40},{.365,-.36}},.036);a.link(rp,.145,.7,trunk,.285,.7,{{.18,.35},{.23,.39},{.28,.30}},.036);
  a.link(lp,.195,-.4,redcan,.26,.4,{{.22,-.24}},.014);a.link(redcan,.32,.7,trunk,.35,-.7,{{.35,-.20}},.014);a.link(lower,.47,-.6,bell,.525,.6,{{.51,-.37},{.535,-.17},{.51,.15}},.034);a.link(trunk,.26,.8,trunk,.37,-.8,{{.285,.20},{.325,.15},{.34,-.10}},.019);a.link(trunk,.31,-.8,bell,.43,-.65,{{.34,-.20},{.40,-.19}},.020);a.link(trunk,.38,.8,bell,.465,.75,{{.405,.27},{.45,.23}},.019);
  for(double t:{.45,.48,.515,.555,.61,.67,.73,.80,.87,.94,.982})a.band(bell,t,.004,.0015);
 }else if(v=="yf100"){
  auto head=a.cylinder(.025,.14,.070,-.02),trunk=a.cylinder(.14,.485,.11,0,steel,"chamber"),lp=a.cylinder(.07,.19,.055,-.22),mid=a.cylinder(.19,.31,.065,.02),rp=a.cylinder(.035,.14,.050,.29),right=a.cylinder(.27,.40,.070,.30),redcan=a.cylinder(.14,.215,.041,.385,red),left=a.cylinder(.20,.39,.020,-.36,red,"optical-fitting"),bell=a.bell(v);
  a.link(mount,.01,-.7,head,.04,-.7,{{.025,-.11}},.011);a.link(head,.075,-.8,lp,.10,.7,{{.06,-.14}},.016);a.link(head,.055,.8,rp,.07,-.7,{{.045,.18}},.017);a.link(lp,.14,-.7,mid,.21,.7,{{.12,-.34},{.15,-.39},{.16,-.22},{.17,.14},{.22,.20}},.028);a.link(rp,.11,.7,redcan,.15,-.7,{{.11,.39}},.013);
  a.link(mid,.20,.8,right,.29,-.6,{{.16,.20},{.16,.31},{.22,.33}},.038);a.link(right,.38,.8,bell,.53,.8,{{.44,.39},{.50,.29}},.038);a.link(lp,.185,-.6,left,.23,-.6,{{.20,-.38}},.012,red);a.link(left,.37,.6,trunk,.42,-.8,{{.40,-.27},{.415,-.13}},.014,red);a.link(redcan,.205,.5,right,.29,.7,{{.235,.40},{.255,.34}},.014);a.link(mid,.29,-.7,trunk,.39,-.8,{{.305,-.20},{.33,-.24},{.37,-.15}},.020);a.link(trunk,.38,.7,bell,.49,-.7,{{.405,.20},{.435,.12},{.43,-.11},{.47,-.16}},.021);a.link(trunk,.45,.8,bell,.515,.7,{{.47,.18}},.018);for(double t:{.505,.54,.62,.715,.81,.905,.975})a.band(bell,t,.0035,.001);a.rib(bell,0,.0018);
 }
 reference_detail(a,v);a.resolve_ports();a.g.mount={a.w*.5,0};a.g.mount_radius=(v=="rd180"?.42:.11)*a.h;a.g.outlets=chemical_engine_outlets(d);a.g.outlet={-a.w*.5,0};a.g.outlet_radius=a.g.outlets.front().radius;return std::move(a.g);
}
std::vector<Vec2d> chemical_engine_mount_interface(const Json& d){if(!is_chemical_engine_definition(d))return {};double w=std::max(.001,number(d,"width")),h=std::max(.001,number(d,"height")),r=(text(d,"chemicalVariant")=="rd180"?.42:.11)*h,depth=w*.024;return {{w*.5-depth,-r},{w*.5,-r},{w*.5,r},{w*.5-depth,r}};}
}
