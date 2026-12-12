#include "ntr_geometry.hpp"
#include "collision_detail.hpp"
#include <set>
namespace moonflight {
namespace {
const std::set<std::string> variants={"h2-standard-5m","ch4-heavy-5m","h2-big-nozzle-6m","h2-heavy-7m","h2-hot-radiator-9m","decane-4m","ch4-standard-4p5m","ch4-disc-4m","water-3m","ch4-small-3p5m","n2-3p6m"};
// Individually traced stations from the actual metal bell edges. t is measured
// along hardware height, never PNG whitespace. Broad throats are intentional:
// a narrow generic conical funnel does not match these reference engines.
const std::map<std::string,std::vector<Vec2d>> bells={
 {"h2-standard-5m",{{.51,.105},{.555,.17},{.665,.295},{.79,.395},{.975,.49},{1,.49}}},
 {"ch4-heavy-5m",{{.565,.18},{.64,.265},{.765,.375},{.885,.445},{.975,.49},{1,.49}}},
 {"h2-big-nozzle-6m",{{.49,.14},{.59,.225},{.72,.335},{.86,.425},{.975,.49},{1,.49}}},
 {"h2-heavy-7m",{{.43,.17},{.55,.245},{.70,.335},{.85,.42},{.98,.49},{1,.49}}},
 {"h2-hot-radiator-9m",{{.675,.125},{.75,.205},{.835,.27},{.92,.32},{.98,.345},{1,.345}}},
 {"decane-4m",{{.465,.17},{.56,.255},{.68,.345},{.81,.42},{.98,.49},{1,.49}}},
 {"ch4-standard-4p5m",{{.685,.20},{.755,.285},{.835,.37},{.915,.445},{.98,.49},{1,.49}}},
 {"ch4-disc-4m",{{.665,.083},{.74,.13},{.82,.185},{.91,.235},{.98,.27},{1,.27}}},
 {"water-3m",{{.59,.23},{.68,.31},{.79,.395},{.90,.46},{.98,.49},{1,.49}}},
 {"ch4-small-3p5m",{{.625,.285},{.715,.37},{.815,.435},{.91,.475},{.945,.485},{1,.485}}},
 {"n2-3p6m",{{.535,.22},{.65,.30},{.77,.375},{.89,.44},{.98,.49},{1,.49}}}
};
double curve_slope(const std::vector<Vec2d>& p,size_t i){auto secant=[&](size_t n){return (p[n+1].y-p[n].y)/(p[n+1].x-p[n].x);};if(i==0)return secant(0);if(i+1==p.size())return secant(i-1);double a=secant(i-1),b=secant(i);return a*b>0?2*a*b/(a+b):0.;}
struct Cubic{double a,b,c,d;};
Cubic curve_span(const NtrSurface& s,size_t i){auto a=s.profile[i],b=s.profile[i+1];double dx=b.x-a.x,m0=curve_slope(s.profile,i)*dx,m1=curve_slope(s.profile,i+1)*dx;return {2*a.y-2*b.y+m0+m1,-3*a.y+3*b.y-2*m0-m1,m0,a.y};}
double value(Cubic c,double t){return ((c.a*t+c.b)*t+c.c)*t+c.d;}
double support(const NtrSurface& s,Vec2d n,double lo,double hi){double best=-1e100;for(size_t i=1;i<s.profile.size();++i){auto a=s.profile[i-1],b=s.profile[i];double x0=std::max(lo,b.x),x1=std::min(hi,a.x);if(x0>x1+1e-12)continue;double dx=b.x-a.x,u0=std::clamp((x1-a.x)/dx,0.,1.),u1=std::clamp((x0-a.x)/dx,0.,1.);auto c=curve_span(s,i-1);auto f=[&](double u){best=std::max(best,n.x*(a.x+dx*u)+std::abs(n.y)*value(c,u)+n.y*s.center_y);};f(u0);f(u1);double A=3*std::abs(n.y)*c.a,B=2*std::abs(n.y)*c.b,C=n.x*dx+std::abs(n.y)*c.c;auto root=[&](double u){if(u>u0&&u<u1)f(u);};if(std::abs(A)<1e-14){if(std::abs(B)>1e-14)root(-C/B);}else{double delta=B*B-4*A*C;if(delta>=0){root((-B-std::sqrt(delta))/(2*A));root((-B+std::sqrt(delta))/(2*A));}}}return best;}
std::vector<Vec2d> hull(std::vector<Vec2d> p){if(p.size()<3)return p;std::sort(p.begin(),p.end(),[](auto a,auto b){return a.x<b.x||(a.x==b.x&&a.y<b.y);});std::vector<Vec2d> h;auto cross=[](Vec2d a,Vec2d b,Vec2d c){return (b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x);};for(auto q:p){while(h.size()>1&&cross(h[h.size()-2],h.back(),q)<=1e-12)h.pop_back();h.push_back(q);}size_t lower=h.size();for(auto i=p.rbegin()+1;i!=p.rend();++i){while(h.size()>lower&&cross(h[h.size()-2],h.back(),*i)<=1e-12)h.pop_back();h.push_back(*i);}if(h.size()>1)h.pop_back();return h;}
}
bool is_ntr_definition(const Json& d){return variants.count(text(d,"ntrVariant"))!=0;}
double ntr_outlet_radius(const Json& d){auto found=bells.find(text(d,"ntrVariant"));return found==bells.end()?0:found->second.back().y*std::max(.001,number(d,"height"));}
double ntr_surface_radius(const NtrSurface& s,double x){if(s.profile.empty())return 0;if(x>=s.profile.front().x)return s.profile.front().y;if(x<=s.profile.back().x)return s.profile.back().y;for(size_t i=1;i<s.profile.size();++i)if(x>=s.profile[i].x){auto a=s.profile[i-1],b=s.profile[i];double u=(x-a.x)/(b.x-a.x);return s.role=="bell"?value(curve_span(s,i-1),u):a.y+(b.y-a.y)*u;}return s.profile.back().y;}
double ntr_surface_slope(const NtrSurface& s,double x){if(s.profile.size()<2)return 0;for(size_t i=1;i<s.profile.size();++i)if(x>=s.profile[i].x||i+1==s.profile.size()){auto a=s.profile[i-1],b=s.profile[i];double dx=b.x-a.x;if(std::abs(dx)<1e-12)return 0;double u=std::clamp((x-a.x)/dx,0.,1.);if(s.role!="bell")return (b.y-a.y)/dx;auto c=curve_span(s,i-1);return (3*c.a*u*u+2*c.b*u+c.c)/dx;}return 0;}
std::vector<Vec2d> ntr_surface_render_profile(const NtrSurface& s,int subdivisions){if(s.role!="bell"||s.profile.size()<2)return s.profile;std::vector<Vec2d> p;int count=std::clamp(subdivisions,8,96);for(int i=0;i<=count;++i){double x=s.profile.front().x+(s.profile.back().x-s.profile.front().x)*i/count;p.push_back({x,ntr_surface_radius(s,x)});}return p;}
NtrGeometry ntr_geometry(const Json& d){
    NtrGeometry g;if(!is_ntr_definition(d))return g;double w=std::max(.001,number(d,"width")),h=std::max(.001,number(d,"height"));auto v=text(d,"ntrVariant");
    auto point=[&](double t,double y){return Vec2d{(.5-t)*w,y*h};};
    auto surface=[&](const char* role,NtrMaterial material,double y,std::initializer_list<Vec2d> profile){NtrSurface s;s.role=role;s.material=material;s.center_y=y*h;for(auto q:profile)s.profile.push_back({(.5-q.x)*w,q.y*h});g.surfaces.push_back(std::move(s));};
    auto pipe=[&](double sign,std::initializer_list<Vec2d> path,double radius=.014,NtrMaterial material=NtrMaterial::Steel){NtrPipe p;p.radius=radius*h;p.material=material;p.structural=v=="h2-hot-radiator-9m"&&radius<=.0036;for(auto q:path)p.points.push_back(point(q.x,q.y*sign));g.pipes.push_back(std::move(p));};
    auto chamber=[&](double a,double b,double r,double y=0,NtrMaterial material=NtrMaterial::Steel){double cap=std::min(.025,(b-a)*.16);surface("chamber",material,y,{{a,r*.65},{a+cap,r},{b-cap,r},{b,r*.65}});};
    auto flange=[&](double t,double r,NtrMaterial material=NtrMaterial::Steel,double thickness=.009){surface("flange",material,0,{{t,r},{t+thickness,r}});};
    auto nozzle=[&](double t,double throat,double mouth,NtrMaterial material,int long_bell=0){NtrSurface s;s.role="bell";s.material=material;for(auto q:bells.at(v))s.profile.push_back({(.5-q.x)*w,q.y*h});g.surfaces.push_back(s);g.outlet=point(1,0);g.outlet_radius=s.profile.back().y;flange(.986,g.outlet_radius/h*1.009,material,.014);};
    double mount=.10;NtrMaterial steel=NtrMaterial::Steel;
    if(v=="h2-standard-5m"){
        mount=.13;chamber(.025,.13,.125);chamber(.13,.38,.155);surface("chamber",steel,0,{{.38,.105},{.405,.08},{.48,.08},{.51,.105}});
        for(double t:{.055,.14,.20,.31,.375,.45,.50})flange(t,t<.13?.13:t<.38?.162:.095);
        nozzle(0,0,0,steel);
        for(double z:{-1.,1.}){chamber(.105,.15,.046,z*.23);chamber(.17,.205,.052,z*.23);pipe(z,{{.105,.23},{.355,.23},{.385,.095}},.012);pipe(z,{{.36,.13},{.37,.16},{.47,.16},{.495,.088}},.010);}
        // The asymmetric high return terminates in the small real pump shown
        // beside the top flange, not an unconnected metal tube in empty space.
        surface("fitting",steel,.29,{{.045,.021},{.05,.029},{.077,.029},{.082,.021}});
        pipe(-1,{{.06,.11},{.06,.255},{.115,.255},{.14,.20}},.011);pipe(1,{{.03,.09},{.02,.27},{.06,.29},{.075,.29}},.012);
    }else if(v=="ch4-heavy-5m"){
        mount=.12;chamber(.025,.15,.115);chamber(.15,.37,.18);surface("chamber",steel,0,{{.37,.11},{.405,.08},{.48,.075},{.525,.12},{.565,.18}});for(double t:{.055,.145,.18,.33,.365,.45,.525,.555})flange(t,t<.15?.125:t<.37?.188:.12);
        nozzle(0,0,0,steel);
        for(double z:{-1.,1.}){chamber(.115,.18,.04,z*.245);pipe(z,{{.035,0},{.035,.35},{.14,.35},{.15,.245}},.014);pipe(z,{{.165,.245},{.35,.245},{.39,.09}},.010);pipe(z,{{.38,.10},{.41,.17},{.49,.17},{.53,.10}},.012);}
    }else if(v=="h2-big-nozzle-6m"){
        mount=.105;chamber(.025,.08,.10);chamber(.08,.31,.145);surface("chamber",steel,0,{{.31,.115},{.34,.075},{.425,.075},{.46,.095},{.49,.14}});for(double t:{.075,.15,.24,.305,.375,.48})flange(t,t<.31?.155:.11,NtrMaterial::Brass,.009);
        nozzle(0,0,0,steel);for(double z:{-1.,1.}){chamber(.20,.27,.060,z*.24);pipe(z,{{.08,.13},{.08,.29},{.20,.275}},.013);pipe(z,{{.27,.24},{.38,.24},{.395,.07}},.013);pipe(z,{{.31,.115},{.35,.14},{.455,.14},{.48,.105}},.009);}
    }else if(v=="h2-heavy-7m"){
        mount=.085;chamber(.025,.075,.09);chamber(.075,.25,.16);surface("chamber",steel,0,{{.25,.11},{.28,.075},{.335,.075},{.38,.13},{.43,.17}});for(double t:{.075,.155,.24,.325,.38,.425})flange(t,t<.25?.17:.105,t>.25?NtrMaterial::Brass:steel,.006);nozzle(0,0,0,NtrMaterial::DarkSteel);
        for(double z:{-1.,1.}){chamber(.10,.205,.036,z*.21);pipe(z,{{.09,.135},{.09,.235},{.23,.235},{.255,.102}},.010);}
    }else if(v=="h2-hot-radiator-9m"){
        mount=.12;surface("chamber",steel,0,{{.025,.12},{.055,.12},{.09,.075},{.16,.06}});chamber(.16,.49,.053,-.069);chamber(.16,.49,.053,.069);surface("chamber",steel,0,{{.49,.07},{.53,.06},{.60,.09},{.65,.095},{.675,.125}});for(double t:{.025,.055,.105,.515,.555,.665})flange(t,t<.06?.124:t<.16?.08:.10,t>.49?NtrMaterial::Brass:steel,.006);nozzle(0,0,0,steel);
        for(double z:{-1.,1.}){NtrPanel p;for(auto q:std::initializer_list<Vec2d>{{.08,.22},{.17,.44},{.56,.50},{.625,.30}})p.points.push_back(point(q.x,q.y*z));g.panels.push_back(p);pipe(z,{{.05,.10},{.05,.30},{.145,.30},{.52,.30},{.64,.092}},.006);pipe(z,{{.17,.107},{.49,.135},{.565,.06}},.006);pipe(z,{{.17,.107},{.19,.23},{.30,.19},{.47,.14},{.625,.30}},.0035);}
        for(double z:{-1.,1.}){surface("optical-fitting",steel,z*.16,{{.325,.018},{.345,.026},{.465,.026},{.485,.014}});pipe(z,{{.485,.16},{.515,.16},{.545,.064}},.005);}
        pipe(1,{{.13,0},{.505,0}},.004);
    }else if(v=="decane-4m"){
        mount=.12;chamber(.025,.11,.105);chamber(.11,.29,.155);surface("chamber",steel,0,{{.29,.09},{.32,.07},{.40,.07},{.44,.11},{.465,.17}});for(double t:{.025,.11,.20,.285,.34,.455})flange(t,t<.11?.12:t<.30?.163:.11);nozzle(0,0,0,NtrMaterial::Copper);
        for(double z:{-1.,1.}){chamber(.105,.18,.038,z*.26);pipe(z,{{.035,.093},{.035,.30},{.13,.30},{.18,.26},{.38,.26},{.425,.092}},.010);}
    }else if(v=="ch4-standard-4p5m"){
        mount=.14;for(double y:{-.31,0.,.31}){chamber(y==0?.015:.075,.24,y==0?.16:.135,y,y==0?steel:NtrMaterial::MeshSteel);chamber(.275,.465,y==0?.16:.135,y);}surface("chamber",steel,0,{{.465,.13},{.505,.09},{.585,.09},{.64,.15},{.685,.20}});for(double t:{.24,.275,.455,.54,.60,.68})flange(t,t<.47?.165:.13);nozzle(0,0,0,steel);
        for(double z:{-1.,1.}){pipe(z,{{.035,.10},{.035,.31},{.08,.31}},.011);pipe(z,{{.24,.31},{.278,.31}},.012);pipe(z,{{.465,.31},{.56,.31},{.58,.13},{.61,.114}},.014);pipe(z,{{.57,.085},{.625,.17},{.675,.185}},.010);}
        // The source's middle pair also has a real short neck. Side bypasses
        // make the assembly connected, but must not replace this visible joint.
        pipe(1,{{.238,0},{.280,0}},.045);
    }else if(v=="ch4-disc-4m"){
        mount=.10;chamber(.025,.14,.10);surface("disc",steel,0,{{.14,.12},{.19,.36},{.25,.48},{.29,.50},{.36,.50},{.42,.40},{.47,.12}});flange(.26,.50,steel,.075);surface("chamber",steel,0,{{.47,.11},{.535,.10},{.56,.07},{.615,.06},{.665,.083}});for(double t:{.14,.47,.535,.56,.655})flange(t,t<.15?.12:t<.55?.11:.08);nozzle(0,0,0,steel);for(double z:{-1.,1.}){pipe(z,{{.44,.20},{.49,.20},{.53,.098}},.008);pipe(z,{{.49,.104},{.57,.13},{.595,.061}},.007);}
    }else if(v=="water-3m"){
        mount=.14;chamber(.025,.13,.14);surface("chamber",steel,0,{{.13,.15},{.16,.21},{.265,.21},{.29,.165},{.39,.155}});surface("chamber",steel,0,{{.39,.13},{.425,.08},{.48,.08},{.535,.11},{.59,.23}});for(double t:{.025,.075,.13,.27,.38,.405,.49,.58})flange(t,t<.13?.145:t<.28?.218:t<.40?.16:.115,t>.39?NtrMaterial::Brass:steel,.006);nozzle(0,0,0,steel);
        for(double z:{-1.,1.}){chamber(.19,.26,.06,z*.28);pipe(z,{{.055,.12},{.055,.28},{.19,.28}},.012);pipe(z,{{.26,.28},{.36,.28},{.385,.15}},.012);pipe(z,{{.39,.15},{.46,.15},{.52,.10},{.565,.172}},.008);}
    }else if(v=="ch4-small-3p5m"){
        mount=.14;chamber(.025,.08,.14);chamber(.08,.49,.285);surface("chamber",steel,0,{{.49,.23},{.52,.14},{.57,.13},{.60,.19},{.625,.285}});for(double t:{.08,.20,.30,.48,.51,.60,.62})flange(t,t<.49?.295:.21,t>.49?NtrMaterial::Brass:steel,.006);nozzle(0,0,0,steel);for(double z:{-1.,1.})pipe(z,{{.49,.225},{.535,.15},{.575,.17},{.62,.263}},.011,NtrMaterial::Brass);
    }else if(v=="n2-3p6m"){
        mount=.105;chamber(.025,.07,.10);surface("chamber",steel,0,{{.07,.13},{.09,.185},{.18,.185},{.20,.165},{.30,.165}});surface("chamber",steel,0,{{.30,.13},{.34,.10},{.38,.10},{.415,.14},{.455,.12},{.49,.135},{.535,.22}});for(double t:{.025,.07,.18,.285,.415,.475,.53})flange(t,t<.07?.11:t<.30?.19:.14);nozzle(0,0,0,NtrMaterial::Graphite);chamber(.13,.19,.033,-.23);pipe(-1,{{.04,.097},{.04,.23},{.30,.23},{.33,.10}},.020);pipe(1,{{.13,.17},{.13,.20},{.31,.20},{.33,.10}},.009);
    }
    surface("mount",steel,0,{{0,mount},{.025,mount}});g.mount=point(0,0);g.mount_radius=mount*h;
    // Optical tessellation is independent of physics. A bell uses two six-plane
    // conservative convex proxies. Their support is maximized analytically over
    // each Hermite span, so a smooth edge cannot escape between sparse samples.
    for(const auto& s:g.surfaces){if(s.role=="flange"||s.role=="fitting"||s.role=="optical-fitting")continue;
        if(s.role=="bell"){
            double a=s.profile.back().x,b=s.profile.front().x,m=(a+b)*.5;
            for(auto interval:std::vector<Vec2d>{{a,m},{m,b}}){double lo=interval.x,hi=interval.y;std::vector<Vec2d> seed;for(int i=0;i<=4;++i){double x=lo+(hi-lo)*i/4,r=ntr_surface_radius(s,x);seed.push_back({x,s.center_y-r});seed.push_back({x,s.center_y+r});}auto proxy=medium_collision_hull(hull(seed),6);double radius=std::max(support(s,{0,1},lo,hi)-s.center_y,support(s,{0,-1},lo,hi)+s.center_y);std::vector<Vec2d> ring={{lo,s.center_y-radius},{hi,s.center_y-radius},{hi,s.center_y+radius},{lo,s.center_y+radius}};for(size_t i=0;i<proxy.size();++i){auto e=proxy[(i+1)%proxy.size()]-proxy[i];double len=e.length();if(len<1e-12)continue;Vec2d n{e.y/len,-e.x/len};ring=clip_convex_halfplane(ring,n,support(s,n,lo,hi)+1e-11);}auto result=hull(std::move(ring));if(result.size()>=3)g.collision.push_back(std::move(result));}
            continue;
        }
        size_t intervals=s.profile.size()-1,split=s.role=="disc"?std::max(size_t(1),(intervals+1)/2):intervals;
        for(size_t begin=0;begin<intervals;begin+=split){size_t end=std::min(intervals,begin+split);std::vector<Vec2d> ring;for(size_t i=begin;i<=end;++i){auto q=s.profile[i];ring.push_back({q.x,s.center_y-q.y});ring.push_back({q.x,s.center_y+q.y});}auto p=medium_collision_hull(hull(std::move(ring)),8);if(p.size()>=3)g.collision.push_back(std::move(p));}
    }
    for(const auto& p:g.panels)g.collision.push_back(hull(p.points));
    return g;
}
std::vector<Vec2d> ntr_mount_interface(const Json& d){auto g=ntr_geometry(d);if(g.surfaces.empty())return {};double depth=std::max(.002,number(d,"width")*.025);return {{g.mount.x-depth,-g.mount_radius},{g.mount.x,-g.mount_radius},{g.mount.x,g.mount_radius},{g.mount.x-depth,g.mount_radius}};}
}
