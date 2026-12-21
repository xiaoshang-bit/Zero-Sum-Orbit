#include "armor_frame.hpp"
#include "part_limits.hpp"
#include "tank_materials.hpp"
#include "crew_model.hpp"
#include <map>
#include <set>
#include <stdexcept>
#include <limits>
#include <sstream>
#include <iomanip>

namespace moonflight {
namespace {
void require(bool condition,const char* message){if(!condition)throw std::invalid_argument(message);}
bool alive(const Json& p){return !flag(p,"destroyed")&&flag(p,"attached",true);}
double beam(const Json& p){return number(p,"frameBeamM",.025);}
double taper_factor(const Json& nodes,double x){double value=1;if(nodes.size()<2)return value;const auto& a=nodes.front();const auto& b=nodes[1];const auto& z=nodes.back();const auto& y=nodes[nodes.size()-2];if(!flag(a,"base")&&number(a,"r")==0&&!flag(a,"frameCut"))value=std::min(value,std::clamp((x-number(a,"x"))/std::max(.001,number(b,"x")-number(a,"x")),0.,1.));if(!flag(z,"base")&&number(z,"r")==0&&!flag(z,"frameCut"))value=std::min(value,std::clamp((number(z,"x")-x)/std::max(.001,number(z,"x")-number(y,"x")),0.,1.));return value;}
const Json& taper_nodes(const Json& p){if(p.contains("frameTaperProfile"))return p.at("frameTaperProfile");if(p.contains("frameNodes"))return p.at("frameNodes");static const auto fallback=default_armor_frame_nodes();return fallback;}
Vec2d local(const Json& p,Vec2d world){auto q=rotate(world-Vec2d{number(p,"x"),number(p,"y")},-number(p,"angle"));if(flag(p,"mirrored"))q.y=-q.y;return q;}
bool cylindrical(const Catalog& c,const Json& p){if(is_armor_frame(p)||!alive(p))return false;const auto& d=c.definition(p);return text(d,"shape")=="capsule"||flag(d,"cylindrical")||text(d,"shape")=="cylinder"||text(d,"generatorKind")=="fission";}
std::vector<Vec2d> layer_profile(const Json& p){std::vector<Vec2d> out;for(const auto& q:p.value("frameLegacyProfile",Json::array()))out.push_back({number(q,"x"),number(q,"r")});return out.size()>=2?out:armor_frame_profile(p);}
double radius_at(const std::vector<Vec2d>& profile,double x){for(size_t i=1;i<profile.size();++i)if(x<=profile[i].x){auto a=profile[i-1],b=profile[i];return b.x-a.x>1e-12?a.y+(b.y-a.y)*(x-a.x)/(b.x-a.x):std::max(a.y,b.y);}return profile.empty()?0:profile.back().y;}
void changed(Json& p){p.erase("frameProtectedIds");p.erase("frameLegacyMounts");p.erase("frameBraceProfile");p.erase("frameTaperProfile");p.erase("frameLegacyBraceMassKg");for(auto field:{"frameLegacyMassKg","frameLegacyCostUSD","frameLegacyLayerMassKg","frameLegacyProfile"})p.erase(field);p.erase("frameHostId");}
struct Span {double a,b;int side=0,lost=0;bool rail=false;};
std::vector<Span> wounds(const Json& p){std::vector<Span> out;for(const auto& w:p.value("frameDamage",Json::array()))out.push_back({number(w,"fromM"),number(w,"toM"),int(number(w,"side")),int(number(w,"layersLost")),flag(w,"frameLost")});return out;}
bool absent(const std::vector<Span>& wounds,double x,int side,int layer,size_t layers){for(auto w:wounds)if(x>=w.a&&x<=w.b&&(w.side==0||w.side==side)&&(layer<0?w.rail:w.lost>=int(layers)-layer))return true;return false;}
std::string unique_id(const Json& parts,const std::string& original,const std::string& suffix){
    uint64_t hash=1469598103934665603ULL;for(unsigned char byte:original+"|"+suffix){hash^=byte;hash*=1099511628211ULL;}
    std::ostringstream encoded;encoded<<std::hex<<std::setw(16)<<std::setfill('0')<<hash;
    std::string base="p-frame-"+encoded.str();std::set<std::string> ids;for(const auto& p:parts)ids.insert(text(p,"id"));
    for(unsigned n=0;;++n){auto id=base+(n?"-"+std::to_string(n):"");if(!ids.count(id))return id;}
}
struct Moments {
    double mass=0,x=0,y=0,inertia=0;
    void add(double dm,double mx,double my,double inertia_value){mass+=dm;x+=mx;y+=my;inertia+=inertia_value;}
    void scale(double f){mass*=f;x*=f;y*=f;inertia*=f;}
};
Moments profile_moments(const Json& p,const std::vector<Vec2d>& profile,int layer,double inner,double outer,double rho,bool damaged){
    auto damage=damaged?wounds(p):std::vector<Span>{};size_t count=p.value("armor",Json::array()).size();Moments result;
    const double nodes[]={-std::sqrt(.6),0,std::sqrt(.6)},weights[]={5./9,8./9,5./9};
    double section=beam(p)*beam(p)*.28;const auto& taper=taper_nodes(p);
    for(size_t i=1;i<profile.size();++i){auto a=profile[i-1],b=profile[i];if(b.x-a.x<1e-12)continue;std::set<double> cuts{a.x,b.x};for(auto w:damage){if(w.a>a.x&&w.a<b.x)cuts.insert(w.a);if(w.b>a.x&&w.b<b.x)cuts.insert(w.b);}
        double slope=(b.y-a.y)/(b.x-a.x),rail_density=4*section*rho*std::sqrt(1+slope*slope);
        auto previous=cuts.begin();for(auto next=std::next(previous);next!=cuts.end();previous=next++){
            double lo=*previous,hi=*next,mid=(lo+hi)/2;for(int side:{-1,1}){if(absent(damage,mid,side,layer,count))continue;
                for(int j=0;j<3;++j){double x=mid+(hi-lo)*nodes[j]/2,r=a.y+slope*(x-a.x),wt=(hi-lo)*weights[j]/2;
                    const double factor=taper_factor(taper,x);
                    if(layer<0){double dm=rail_density*.5*wt*factor*factor;result.add(dm,dm*x,side*dm*r/std::sqrt(2.),dm*(x*x+r*r/2));}
                    else{double ri=r+inner*factor,ro=r+outer*factor,area=PI*(ro*ro-ri*ri)/2,dm=wt*rho*area;
                        result.add(dm,dm*x,side*wt*rho*2*(ro*ro*ro-ri*ri*ri)/3,dm*x*x+wt*rho*PI*(std::pow(ro,4)-std::pow(ri,4))/8);}
                }
            }
        }
    }
    if(layer<0){const auto authored=p.value("frameNodes",default_armor_frame_nodes());for(size_t i=0;i<profile.size();++i){auto q=profile[i];double share=i<authored.size()?number(authored[i],"frameHoopShare",flag(authored[i],"frameCut")?0:1):1;
        for(int side:{-1,1})if(!absent(damage,q.x,side,-1,count)){double dm=PI*q.y*section*rho*share;result.add(dm,dm*q.x,side*dm*2*q.y/PI,dm*(q.x*q.x+q.y*q.y/2));}}}
    return result;
}
Moments brace_moments(const Json& p,double rho,bool damaged,double* effective_volume=nullptr){
    Moments result;if(text(p,"frameVisualStyle","ring-longeron")!="diagonal-brace")return result;
    auto extent=armor_frame_profile(p),profile=extent;
    if(p.contains("frameBraceProfile")){profile.clear();for(const auto& q:p["frameBraceProfile"])profile.push_back({number(q,"x"),number(q,"r")});}
    double length=profile.back().x-profile.front().x,mid_radius=radius_at(profile,(profile.front().x+profile.back().x)/2);
    int bays=std::clamp(int(std::ceil(length/std::max(.3,mid_radius*1.15))),2,16);
    // Four circumferential quadrants each carry an X pair. These are surface-
    // following helical members, whose projection crosses the vessel; no member
    // passes through the tank's interior. Match the visible 0.85 beam width.
    double area=beam(p)*beam(p)*.28*.85*.85,pitch=length/bays,k=(PI/2)/pitch;
    const double nodes[]={-.9602898564975363,-.7966664774136267,-.5255324099163290,-.1834346424956498,.1834346424956498,.5255324099163290,.7966664774136267,.9602898564975363};
    const double weights[]={.1012285362903763,.2223810344533745,.3137066458778873,.3626837833783620,.3626837833783620,.3137066458778873,.2223810344533745,.1012285362903763};
    auto damage=damaged?wounds(p):std::vector<Span>{};size_t layers=p.value("armor",Json::array()).size();
    for(int bay=0;bay<bays;++bay){double lo=std::max(extent.front().x,profile.front().x+bay*pitch),hi=std::min(extent.back().x,profile.front().x+(bay+1)*pitch);if(hi<=lo)continue;
        std::set<double> cuts{lo,hi};for(auto q:profile)if(q.x>lo&&q.x<hi)cuts.insert(q.x);for(auto wound:damage){if(wound.a>lo&&wound.a<hi)cuts.insert(wound.a);if(wound.b>lo&&wound.b<hi)cuts.insert(wound.b);}
        auto previous=cuts.begin();for(auto next=std::next(previous);next!=cuts.end();previous=next++){
            double a=*previous,b=*next,mid=(a+b)/2,slope=(radius_at(profile,b)-radius_at(profile,a))/(b-a);
            for(int side:{-1,1})if(!absent(damage,mid,side,-1,layers))for(int j=0;j<8;++j){
                double x=mid+(b-a)*nodes[j]/2,r=radius_at(profile,x),metric=1+slope*slope+r*r*k*k,ds=std::sqrt(metric)*(b-a)*weights[j]/2;
                double factor=taper_factor(taper_nodes(p),x),volume=4*area*ds*factor*factor,dm=volume*rho;result.add(dm,dm*x,side*dm*2*r/PI,dm*(x*x+r*r/2));
                // X bracing shares shear loads through axial rod forces. Its
                // useful work follows sin(2 theta)^2, bounded by its actual
                // added material volume, rather than an arbitrary armor bonus.
                if(effective_volume)*effective_volume+=volume*4*(1+slope*slope)*(r*r*k*k)/(metric*metric);
            }
        }
    }return result;
}
Json clipped_frame(const Catalog& c,const Json& original,double lo,double hi,bool left_torn,bool right_torn){
    auto p=original;auto profile=armor_frame_profile(p);Json nodes=Json::array();
    if(!p.contains("frameTaperProfile"))p["frameTaperProfile"]=p["frameNodes"];
    if(text(p,"frameVisualStyle","ring-longeron")=="diagonal-brace"&&!p.contains("frameBraceProfile"))p["frameBraceProfile"]=p["frameNodes"];
    auto station=[&](double x){Json node={{"x",x},{"r",radius_at(profile,x)},{"base",false},{"frameCut",true}};
        for(const auto& n:original.at("frameNodes"))if(std::abs(number(n,"x")-x)<1e-8){node=n;if((left_torn&&x==lo)||(right_torn&&x==hi))node["frameHoopShare"]=number(n,"frameHoopShare",flag(n,"frameCut")?0:1)*.5;break;}return node;};
    nodes.push_back(station(lo));for(auto q:profile)if(q.x>lo+1e-8&&q.x<hi-1e-8)nodes.push_back(station(q.x));nodes.push_back(station(hi));
    p["frameNodes"]=nodes;if(p.contains("frameLegacyProfile")){auto shell=layer_profile(original);double shell_lo=left_torn?std::max(lo,shell.front().x):shell.front().x,shell_hi=right_torn?std::min(hi,shell.back().x):shell.back().x;Json clipped_shell=Json::array();if(shell_hi>shell_lo){clipped_shell.push_back({{"x",shell_lo},{"r",radius_at(shell,shell_lo)}});for(auto q:shell)if(q.x>shell_lo&&q.x<shell_hi)clipped_shell.push_back({{"x",q.x},{"r",q.y}});clipped_shell.push_back({{"x",shell_hi},{"r",radius_at(shell,shell_hi)}});}p["frameLegacyProfile"]=clipped_shell;}p["frameTornLeft"]=left_torn;p["frameTornRight"]=right_torn;p["frameDetachedSection"]=true;p["cppFrameSection"]=true;
    // Sections keep the original material coordinate system. A cut which
    // crosses a tear belongs to both sections, clipped at their new ends.
    if(auto sites=p.find("cppFrameOpenings");sites!=p.end()){
        Json visible=Json::array();
        for(const auto& cut:*sites){
            const double x=number(cut,"x"),reach=1.35*number(cut,"radiusM");
            if(x+reach>=lo&&x-reach<=hi)visible.push_back(cut);
        }
        *sites=std::move(visible);
    }
    auto full_intact=original;full_intact.erase("frameDamage");auto clipped_intact=p;clipped_intact.erase("frameDamage");
    const auto full=c.definition(full_intact),clipped=c.definition(clipped_intact);
    double raw=number(full,"frameRawBaseMassKg"),raw_part=number(clipped,"frameRawBaseMassKg");
    double ratio=raw>0?raw_part/raw:0;p["frameLegacyMassKg"]=number(full,"frameBaseMassKg")*ratio;p["frameLegacyCostUSD"]=number(full,"frameBaseMaterialCostUSD")*ratio;
    double brace_raw=number(full,"frameRawBraceMassKg");if(brace_raw>0)p["frameLegacyBraceMassKg"]=number(full,"frameBraceMassKg")*number(clipped,"frameRawBraceMassKg")/brace_raw;
    Json masses=Json::array();const auto full_raw=full.at("frameRawLayerMassKg"),clip_raw=clipped.at("frameRawLayerMassKg"),full_mass=full.at("frameLayerMassKg");
    for(size_t i=0;i<full_raw.size();++i)masses.push_back(full_raw[i].get<double>()>0?full_mass[i].get<double>()*clip_raw[i].get<double>()/full_raw[i].get<double>():0.);
    p["frameLegacyLayerMassKg"]=masses;return p;
}
}
bool armor_frame_host_eligible(const Catalog& c,const Json& p){return cylindrical(c,p);}

void distribute_armor_wrecks(const Json& original,std::vector<Json>& groups,size_t fallback_index){
    const auto wreck=[](const Json& p){return flag(p,"cppArmorWreck")&&flag(p,"destroyed")&&flag(p,"attached",true);};
    if(groups.empty()||std::none_of(original.begin(),original.end(),wreck))return;
    require(fallback_index<groups.size(),"固定残骸缺少所属船体");
    struct Carrier {size_t group,part;double lo,hi;};
    // Use indices, since appending a wreck can move every other part in its group.
    std::map<std::string,std::vector<Carrier>> sections;
    std::set<std::string> assigned;
    for(size_t g=0;g<groups.size();++g)for(size_t i=0;i<groups[g].size();++i){
        auto& frame=groups[g][i];
        if(wreck(frame))assigned.insert(text(frame,"id"));
        if(!is_armor_frame(frame)||!alive(frame))continue;
        const auto owner=text(frame,"cppWreckSourceFrameId",text(frame,"id"));
        frame.erase("cppWreckSourceFrameId");
        const auto profile=armor_frame_profile(frame);
        if(!profile.empty())sections[owner].push_back({g,i,profile.front().x,profile.back().x});
    }
    for(const auto& part:original){
        if(!wreck(part)||!assigned.insert(text(part,"id")).second)continue;
        const auto owner=text(part,"cppWreckFrameId");
        auto target=fallback_index;
        auto frame_id=owner;
        double best=std::numeric_limits<double>::infinity();
        // A torn frame retains its material coordinates. Select one section by
        // wreck centre, resolving an exact seam in favour of the original ID.
        auto found=sections.find(owner);
        if(found!=sections.end())for(const auto& section:found->second){
            const auto& frame=groups[section.group][section.part];
            const double x=local(frame,{number(part,"x"),number(part,"y")}).x;
            const double distance=std::abs(x-std::clamp(x,section.lo,section.hi));
            const auto id=text(frame,"id");
            if(distance<best||(distance==best&&id==owner)){
                best=distance;target=section.group;frame_id=id;
            }
        }
        auto copy=part;
        copy["cppWreckFrameId"]=frame_id;
        groups[target].push_back(std::move(copy));
    }
}
bool is_armor_frame(const Json& p){return text(p,"typeId")=="armor-frame";}
Json default_armor_frame_nodes(double length,double diameter){return Json::array({{{"x",-length/2},{"r",diameter/2},{"base",true}},{{"x",length/2},{"r",diameter/2},{"base",true}}});}
std::vector<Vec2d> armor_frame_profile(const Json& p){std::vector<Vec2d> out;for(const auto& n:p.value("frameNodes",default_armor_frame_nodes()))out.push_back({number(n,"x"),number(n,"r")});return out;}
double armor_frame_offset_factor(const Json& p,double x){return taper_factor(taper_nodes(p),x);}
void clear_automatic_armor_mounts(Json& p){
    for(const char* key:{"ciwsArmorSeat","ciwsArmorRecessM","ciwsArmorDetached","frameMagazineHoods","ciwsArmorSnapped"})p.erase(key);
    auto seat=p.find("surfaceAttachment");if(seat!=p.end()&&seat->is_object()&&text(*seat,"kind")=="ciws")p.erase(seat);
}
std::vector<Vec2d> armor_frame_side_profile(const Json& p,int,bool armor){
    if(armor&&p.contains("frameLegacyProfile")){std::vector<Vec2d> profile;for(const auto& node:p["frameLegacyProfile"])profile.push_back({number(node,"x"),number(node,"r")});if(profile.size()>=2)return profile;}return armor_frame_profile(p);
}
void normalize_armor_frame(Json& p){if(!is_armor_frame(p))return;clear_automatic_armor_mounts(p);if(p.contains("frameVisualStyle"))require(p["frameVisualStyle"].is_string()&&(text(p,"frameVisualStyle")=="ring-longeron"||text(p,"frameVisualStyle")=="diagonal-brace"||text(p,"frameVisualStyle")=="steel-truss"),"无效框架结构类型");if(p.contains("frameTaperProfile")){require(flag(p,"cppFrameSection")&&p["frameTaperProfile"].is_array()&&p["frameTaperProfile"].size()>=2&&p["frameTaperProfile"].size()<=64,"Invalid original cone profile");double last=-1e100;for(const auto& q:p["frameTaperProfile"]){double x=number(q,"x",NAN),r=number(q,"r",NAN);require(std::isfinite(x)&&std::isfinite(r)&&x>last&&std::abs(x)<=250&&r>=0&&r<=50&&q.contains("base")&&q["base"].is_boolean(),"Invalid cone station");last=x;}}if(p.contains("frameBraceProfile")){require(flag(p,"cppFrameSection")&&p["frameBraceProfile"].is_array()&&p["frameBraceProfile"].size()>=2&&p["frameBraceProfile"].size()<=64,"无效原始斜撑轮廓");double last=-1e100;for(const auto& q:p["frameBraceProfile"]){double x=number(q,"x",NAN),r=number(q,"r",NAN);require(std::isfinite(x)&&std::isfinite(r)&&x>last&&std::abs(x)<=250&&r>=0&&r<=50,"无效斜撑端点");last=x;}}if(!p.contains("frameNodes"))p["frameNodes"]=default_armor_frame_nodes();require(p["frameNodes"].is_array()&&p["frameNodes"].size()>=2&&p["frameNodes"].size()<=64,"框架需要 2 至 64 个端点");for(auto field:{"frameLegacyMassKg","frameLegacyCostUSD","frameLegacyBraceMassKg"})if(p.contains(field))require(p[field].is_number()&&std::isfinite(number(p,field))&&number(p,field)>=0&&number(p,field)<=1e12,"无效迁移框架质量或费用");if(p.contains("frameLegacyLayerMassKg")){require(p["frameLegacyLayerMassKg"].is_array()&&p["frameLegacyLayerMassKg"].size()<=8,"无效迁移装甲质量");for(const auto& m:p["frameLegacyLayerMassKg"])require(m.is_number()&&std::isfinite(m.get<double>())&&m.get<double>()>=0&&m.get<double>()<=1e12,"无效迁移装甲质量");}if(p.contains("frameLegacyProfile")){require(p["frameLegacyProfile"].is_array()&&p["frameLegacyProfile"].size()>=2&&p["frameLegacyProfile"].size()<=128,"无效旧装甲轮廓");double last=-1e100;for(const auto& q:p["frameLegacyProfile"]){double x=number(q,"x",NAN),r=number(q,"r",NAN);require(std::isfinite(x)&&std::isfinite(r)&&x>=last&&std::abs(x)<=251&&r>=0&&r<=51,"无效旧装甲轮廓");last=x;}}if(p.contains("frameProtectedIds")){require(p["frameProtectedIds"].is_array()&&p["frameProtectedIds"].size()<=MAX_BLUEPRINT_PARTS,"无效框架支撑引用");for(const auto& id:p["frameProtectedIds"])require(id.is_string()&&id.get_ref<const std::string&>().size()<=80,"无效框架支撑引用");}if(p.contains("frameLegacyMounts")){require(p.contains("frameLegacyMassKg")&&p["frameLegacyMounts"].is_array()&&p["frameLegacyMounts"].size()<=120,"Invalid imported attachment seats");for(const auto& seat:p["frameLegacyMounts"]){require(seat.is_object()&&!text(seat,"partId").empty()&&text(seat,"partId").size()<=80&&!text(seat,"hostId").empty()&&text(seat,"hostId").size()<=80&&(number(seat,"side")==-1||number(seat,"side")==1)&&std::isfinite(number(seat,"stationM",NAN))&&std::abs(number(seat,"stationM"))<=250,"Invalid imported attachment reference");for(auto key:{"relativePose","localPointM"}){require(seat.contains(key)&&seat[key].is_object(),"Invalid imported attachment pose");for(auto axis:{"x","y"})require(std::isfinite(number(seat[key],axis,NAN))&&std::abs(number(seat[key],axis))<=500,"Invalid imported attachment coordinate");}require(std::isfinite(number(seat["relativePose"],"angle",NAN))&&seat["relativePose"].contains("mirrored")&&seat["relativePose"]["mirrored"].is_boolean(),"Invalid imported attachment orientation");}}int bases=0;double previous=-std::numeric_limits<double>::infinity();for(auto& n:p["frameNodes"]){require(n.is_object()&&n.contains("x")&&n["x"].is_number()&&n.contains("r")&&n["r"].is_number()&&n.contains("base")&&n["base"].is_boolean(),"无效框架端点");double x=number(n,"x"),r=number(n,"r");require(std::isfinite(x)&&std::isfinite(r)&&x>=-250&&x<=250&&r>=0&&r<=50&&x>previous+.001,"框架端点必须依次排列，直径为 0 至 100 米");bases+=flag(n,"base");previous=x;}require(flag(p,"cppFrameSection")?bases<=2:bases==2,"框架必须保留两个基础端点");auto& nodes=p["frameNodes"];if(!flag(p,"cppFrameSection")){size_t first=0;while(first<nodes.size()&&!flag(nodes[first],"base"))++first;require(first+1<nodes.size()&&flag(nodes[first+1],"base"),"不能在两个基础端点中间添加端点");}double t=beam(p);require(std::isfinite(t)&&t>=.005&&t<=.2,"框架梁宽无效");p["frameBeamM"]=t;if(!flag(p,"cppFrameSection"))for(size_t index:{size_t(0),nodes.size()-1})if(!flag(nodes[index],"base")&&number(nodes[index],"r")<=t)nodes[index]["r"]=0.;if(p.contains("frameDamage")){require(p["frameDamage"].is_array()&&p["frameDamage"].size()<=64,"无效框架损坏记录");for(const auto& w:p["frameDamage"]){double a=number(w,"fromM",NAN),b=number(w,"toM",NAN),side=number(w,"side",NAN),lost=number(w,"layersLost",NAN);require(std::isfinite(a)&&std::isfinite(b)&&a<b&&(side==-1||side==0||side==1)&&lost>=0&&lost<=8&&lost==std::floor(lost)&&w.contains("frameLost")&&w["frameLost"].is_boolean(),"无效框架局部损坏");}}}
std::string armor_frame_anchor(const Catalog& c,const Json& frame,const Json& parts,double tolerance){
    if(!is_armor_frame(frame))return {};auto profile=armor_frame_profile(frame);std::vector<Vec2d> bases;const auto nodes=frame.value("frameNodes",default_armor_frame_nodes());for(size_t i=0;i<nodes.size();++i)if(flag(nodes[i],"base"))bases.push_back(profile[i]);if(bases.size()!=2)return {};
    const auto frame_id=text(frame,"id"),frame_host=text(frame,"frameHostId");const double frame_x=number(frame,"x"),frame_y=number(frame,"y"),frame_angle=number(frame,"angle"),cosine=std::cos(-frame_angle),sine=std::sin(-frame_angle),base_mid=(bases[0].x+bases[1].x)*.5,frame_beam=beam(frame);const bool mirrored=flag(frame,"mirrored"),legacy_rectangle=flag(frame,"frameLegacyRectangularMount");
    for(const auto& host:parts){const auto host_id=text(host,"id");if(host_id==frame_id)continue;
        const auto host_type=text(host,"typeId");const double host_x=number(host,"x"),host_y=number(host,"y"),host_angle=number(host,"angle");const Vec2d delta=Vec2d{host_x,host_y}-Vec2d{frame_x,frame_y};Vec2d center{delta.x*cosine-delta.y*sine,delta.x*sine+delta.y*cosine};if(mirrored)center.y=-center.y;const double angle=host_angle-frame_angle;const bool known=c.parts.contains(host_type);
        // Keep the original conservative pose reject and final contact rules.
        // Only immutable inputs and identical trigonometric results are reused.
        if(std::isfinite(angle)&&std::isfinite(center.x)&&std::isfinite(center.y)&&std::isfinite(base_mid)&&std::isfinite(tolerance)&&known&&(std::abs(std::sin(angle))>1e-5||std::abs(center.y)>tolerance||std::abs(center.x-base_mid)>tolerance+1e-9))continue;
        bool legacy_mount=legacy_rectangle&&frame_host==host_id&&alive(host)&&known&&text(c.parts.at(host_type),"category")=="tank"&&text(host,"tankModel")=="legacy";
        if(!legacy_mount&&!cylindrical(c,host))continue;const auto& d=c.definition(host);double w=number(d,"width"),r=number(d,"height")/2;if(std::abs(std::sin(angle))>1e-5||std::abs(center.y)>tolerance)continue;if(std::abs(bases[0].x-(center.x-w/2))<=tolerance&&std::abs(bases[1].x-(center.x+w/2))<=tolerance&&std::abs(bases[0].y-r)<=tolerance+frame_beam&&std::abs(bases[1].y-r)<=tolerance+frame_beam)return host_id;
    }return {};
}
void fit_armor_frame(const Catalog& c,Json& frame,const Json& host){require(is_armor_frame(frame)&&cylindrical(c,host),"基础框架只能贴合圆柱形油箱、乘员舱或设备");const auto& d=c.definition(host);frame["x"]=number(host,"x");frame["y"]=number(host,"y");frame["angle"]=number(host,"angle");frame["mirrored"]=flag(host,"mirrored");frame["frameNodes"]=default_armor_frame_nodes(number(d,"width"),number(d,"height"));changed(frame);frame["frameHostId"]=text(host,"id");frame.erase("frameLegacyRectangularMount");frame.erase("frameDamage");frame.erase("cppFrameOpenings");frame.erase("frameDetachedSection");}
void edit_armor_frame(const Catalog& c,Json& frame,const Json& parts,const std::string& command,const Json& args){require(is_armor_frame(frame),"请选择独立装甲框架");require(!flag(frame,"cppFrameSection"),"断裂的框架段不能继续挤出，请更换完整框架");if(command=="style"){auto style=text(args,"style");require(style=="ring-longeron"||style=="diagonal-brace","请选择普通环肋纵梁或高强度交叉斜撑");frame["frameVisualStyle"]=style;return;}if(command=="fit"){for(const auto& host:parts)if(text(host,"id")==text(args,"hostId")){fit_armor_frame(c,frame,host);return;}throw std::invalid_argument("贴合目标不存在");}auto& nodes=frame["frameNodes"];if(command=="set"||command=="drag"){double index=number(args,"index",-1),diameter=number(args,"diameterM",NAN);require(index>=0&&index==std::floor(index)&&index<double(nodes.size())&&std::isfinite(diameter)&&diameter>=0&&diameter<=100,"无效端点或直径");if(command=="drag"){require(!armor_frame_anchor(c,frame,parts).empty(),"先拖动框架贴合圆柱零件，再调整端点");require(!flag(nodes[size_t(index)],"base"),"基础贴合点固定；使用外侧＋手柄延伸轮廓");double x=number(args,"xM",NAN);require(std::isfinite(x)&&x>=-250&&x<=250,"无效端点位置");double lo=index>0?number(nodes[size_t(index)-1],"x")+.002:-250,hi=index+1<double(nodes.size())?number(nodes[size_t(index)+1],"x")-.002:250;require(x>=lo&&x<=hi,"端点不能越过相邻端点");nodes[size_t(index)]["x"]=x;}nodes[size_t(index)]["r"]=diameter/2;}
else if(command=="extrude"){require(!armor_frame_anchor(c,frame,parts).empty(),"先将两个基础端点贴紧同一圆柱零件的两侧，才能挤出");require(nodes.size()<64,"框架端点已达到 64 个");double side=number(args,"side"),length=number(args,"lengthM",1),diameter=number(args,"diameterM",NAN);require((side==-1||side==1)&&std::isfinite(length)&&length>=.01&&length<=100,"挤出长度为 0.01 至 100 米");const auto& end=side<0?nodes.front():nodes.back();if(!std::isfinite(diameter))diameter=2*number(end,"r");require(diameter>=0&&diameter<=100,"端点直径为 0 至 100 米");Json next={{"x",number(end,"x")+side*length},{"r",diameter/2},{"base",false}};if(side<0)nodes.insert(nodes.begin(),next);else nodes.push_back(next);}
else if(command=="remove"){double side=number(args,"side");require(side==-1||side==1,"请选择框架的前端或后端");size_t index=side<0?0:nodes.size()-1;require(!flag(nodes[index],"base"),"两个基础端点不能删除；只能删除最外端的挤出端点");nodes.erase(nodes.begin()+index);}
else throw std::invalid_argument("未知框架编辑命令");auto prior_host=text(frame,"frameHostId");changed(frame);normalize_armor_frame(frame);if(flag(frame,"frameLegacyRectangularMount")&&!prior_host.empty())frame["frameHostId"]=prior_host;auto mounted=armor_frame_anchor(c,frame,parts);if(!mounted.empty())frame["frameHostId"]=mounted;else frame.erase("frameHostId");}
static std::vector<std::vector<Vec2d>> armor_frame_geometry_filtered(const Json& p,bool armor,int wanted,bool projected=false){
    auto profile=armor_frame_profile(p);auto damage=wounds(p);const auto layers=p.value("armor",Json::array());std::vector<std::vector<Vec2d>> out;const auto& taper=taper_nodes(p);double offset=p.contains("frameLegacyProfile")?0:beam(p);
    auto add=[&](double inner,double outer,int layer){if(wanted!=-2&&wanted!=layer)return;profile=layer>=0?layer_profile(p):armor_frame_profile(p);for(size_t i=1;i<profile.size();++i){auto a=profile[i-1],b=profile[i];if(b.x-a.x<1e-12)continue;std::set<double> cuts{a.x,b.x};for(auto w:damage){if(w.a>a.x&&w.a<b.x)cuts.insert(w.a);if(w.b>a.x&&w.b<b.x)cuts.insert(w.b);}auto last=cuts.begin();for(auto next=std::next(last);next!=cuts.end();last=next++){double lo=*last,hi=*next;if(hi-lo<1e-8)continue;for(int side:{-1,1}){if(absent(damage,(lo+hi)/2,side,layer,layers.size()))continue;double ra=radius_at(profile,lo),rb=radius_at(profile,hi),fa=taper_factor(taper,lo),fb=taper_factor(taper,hi),tearA=0,tearB=0;if(flag(p,"frameTornLeft")&&lo==profile.front().x)tearA=std::min((hi-lo)*.18,beam(p)*2)*(side>0?1:.63);if(flag(p,"frameTornRight")&&hi==profile.back().x)tearB=std::min((hi-lo)*.16,beam(p)*2)*(side>0?.71:1);
        std::vector<Vec2d> polygon={{lo+tearA,projected?0:side*(ra+inner*fa)},{hi-tearB,projected?0:side*(rb+inner*fb)},{hi,side*(rb+outer*fb)},{lo,side*(ra+outer*fa)}};std::vector<Vec2d> clean;for(auto q:polygon)if(clean.empty()||(q-clean.back()).length()>1e-12)clean.push_back(q);if(clean.size()>1&&(clean.front()-clean.back()).length()<1e-12)clean.pop_back();double area=0;for(size_t j=0;j<clean.size();++j)area+=clean[j].x*clean[(j+1)%clean.size()].y-clean[j].y*clean[(j+1)%clean.size()].x;if(clean.size()>=3&&std::abs(area)>1e-14)out.push_back(std::move(clean));
    }}}};add(0,beam(p),-1);if(armor)for(size_t i=0;i<layers.size();++i){double inner=offset+number(layers[i],"gapMm")/1000,outer=inner+number(layers[i],"thicknessMm")/1000;add(inner,outer,int(i));offset=outer;}return out;
}
std::vector<std::vector<Vec2d>> armor_frame_geometry(const Json& p,bool armor){return armor_frame_geometry_filtered(p,armor,-2);}
std::vector<std::vector<Vec2d>> armor_frame_layer_geometry(const Json& p,int layer){return armor_frame_geometry_filtered(p,true,layer);}
std::vector<std::vector<Vec2d>> armor_frame_layer_projection(const Json& p,int layer){return armor_frame_geometry_filtered(p,true,layer,true);}
void configure_armor_frame_definition(const Catalog& c,const Json& p,Json& d){
    auto profile=armor_frame_profile(p);double maxr=0;for(auto q:profile)maxr=std::max(maxr,q.y);
    const auto& material=c.materials.at(text(p,"frameMaterialId","M-06"));double rho=number(material,"densityKgM3");
    auto raw=profile_moments(p,profile,-1,0,beam(p),rho,false),rails=profile_moments(p,profile,-1,0,beam(p),rho,true);
    double rail_scale=p.contains("frameLegacyMassKg")&&raw.mass>0?number(p,"frameLegacyMassKg")/raw.mass:1;rails.scale(rail_scale);
    double effective_volume=0;auto raw_braces=brace_moments(p,rho,false),braces=brace_moments(p,rho,true,&effective_volume);
    double brace_scale=p.contains("frameLegacyBraceMassKg")&&raw_braces.mass>0?number(p,"frameLegacyBraceMassKg")/raw_braces.mass:1;braces.scale(brace_scale);
    const double base_mass=rails.mass,price=number(material,"priceUSDkg",25),base_cost=number(p,"frameLegacyCostUSD",raw.mass*rail_scale*price);
    double load_factor=1+effective_volume*rho*brace_scale/std::max(1e-12,rails.mass);
    rails.add(braces.mass,braces.x,braces.y,braces.inertia);
    Moments armor;auto shell_profile=layer_profile(p);double offset=p.contains("frameLegacyProfile")?0:beam(p);Json legacy=p.value("frameLegacyLayerMassKg",Json::array()),raw_layers=Json::array(),layer_masses=Json::array();size_t layer_index=0;
    for(const auto& layer:p.value("armor",Json::array())){
        double inner=offset+number(layer,"gapMm")/1000,outer=inner+number(layer,"thicknessMm")/1000,layer_rho=number(c.materials.at(text(layer,"materialId")),"densityKgM3");
        auto intact=profile_moments(p,shell_profile,int(layer_index),inner,outer,layer_rho,false),active=profile_moments(p,shell_profile,int(layer_index),inner,outer,layer_rho,true);
        raw_layers.push_back(intact.mass);double scale=layer_index<legacy.size()&&intact.mass>0?legacy[layer_index].get<double>()/intact.mass:1;active.scale(scale);
        layer_masses.push_back(active.mass);armor.add(active.mass,active.x,active.y,active.inertia);offset=outer;++layer_index;
    }
    double mass=rails.mass+armor.mass;
    d["shape"]="armor-frame";d["cylindrical"]=false;d["width"]=profile.back().x-profile.front().x;d["height"]=2*(maxr+beam(p));
    d["armorSideOnly"]=true;d["armorAllowed"]=true;d["noGenericFragmentation"]=true;d["collisionFeatureM"]=beam(p);
    d["frameMassKg"]=rails.mass;d["coreDryMassKg"]=rails.mass;d["dryMassKg"]=mass;d["dryInertiaKgM2"]=std::max(0.,rails.inertia);
    d["armorMassKg"]=armor.mass;d["armorInertia"]=armor.inertia;d["armorFirstMomentXKgM"]=rails.x+armor.x;d["armorFirstMomentYKgM"]=rails.y+armor.y;d["massCenterOffsetY"]=mass>0?(rails.y+armor.y)/mass:0;
    d["armorOuterOffsetM"]=offset;d["frameMaterialCostUSD"]=base_cost+raw_braces.mass*brace_scale*price;
    d["frameBaseMaterialCostUSD"]=base_cost;d["frameBaseMassKg"]=base_mass;d["frameRawBaseMassKg"]=raw.mass;
    d["frameBraceMassKg"]=braces.mass;d["frameRawBraceMassKg"]=raw_braces.mass;d["frameBraceLengthM"]=raw_braces.mass/std::max(1e-12,rho*beam(p)*beam(p)*.28*.85*.85);
    d["frameMechanicalLoadFactor"]=load_factor;d["frameRawMassKg"]=raw.mass+raw_braces.mass;d["frameRawLayerMassKg"]=raw_layers;d["frameLayerMassKg"]=layer_masses;
}

const Json& armor_frame_openings(const Json& p){
    static const Json empty=Json::array();
    if(auto it=p.find("cppFrameOpenings");it!=p.end())return *it;
    if(auto it=p.find("cppImpactSites");it!=p.end())return *it;
    return empty;
}

namespace {
// The structural solver groups damage along x, including opposite edges
// at its span limit. Never use those moving intervals as aperture geometry.
// Keep the material centre, side and original lip shape stable on repeat hits.
void remember_plate_cut(Json& p,Vec2d hit,double radius,bool melt,int lost,bool rail){
    if((lost<=0&&!rail)||!std::isfinite(radius)||radius<=0.)return;
    radius=std::clamp(radius,.00001,100.);
    if(flag(p,"mirrored"))hit.y=-hit.y; // same convention as cppImpactSites
    if(!p.contains("cppFrameOpenings"))p["cppFrameOpenings"]=Json::array();
    auto& cuts=p["cppFrameOpenings"];
    Json* closest=nullptr;
    double best=std::numeric_limits<double>::infinity();
    for(auto& cut:cuts){
        if((number(cut,"y")<0.)!=(hit.y<0.))continue;
        const double distance=std::hypot(hit.x-number(cut,"x"),hit.y-number(cut,"y"));
        if(distance<best&&distance<.5*std::min(radius,number(cut,"radiusM"))){
            closest=&cut;best=distance;
        }
    }
    if(closest){
        auto& cut=*closest;
        cut["radiusM"]=std::max(radius,number(cut,"radiusM"));
        cut["layersLost"]=std::max(lost,int(number(cut,"layersLost")));
        cut["frameLost"]=rail||flag(cut,"frameLost");
    }else if(cuts.size()<armor_opening_limit){
        // Saturation freezes new detail, never the wear model or growth
        // of existing holes. In particular it must never heal an old hole.
        cuts.push_back({{"x",hit.x},{"y",hit.y},{"radiusM",radius},{"kind",melt?"laser":"impact"},
                        {"layersLost",lost},{"frameLost",rail},{"frameLocal",true},{"penetrated",true}});
    }
}
}

void preserve_legacy_frame_openings(Json& p){
    if(p.contains("cppFrameOpenings")||!p.contains("frameDamage")||!p.contains("cppImpactSites"))return;
    // Before the first new contact, retain only the surviving old points
    // that were actually visible on at least one layer or the rail.
    for(const auto& site:p.at("cppImpactSites")){
        if(!flag(site,"frameLocal")||!flag(site,"penetrated"))continue;
        const Vec2d hit{number(site,"x"),number(site,"y")*(flag(p,"mirrored")?-1.:1.)};
        int lost=0;
        bool rail=false;
        for(const auto& span:p.at("frameDamage")){
            if(hit.x<number(span,"fromM")||hit.x>number(span,"toM")||number(span,"side")*hit.y<0.)continue;
            lost=std::max(lost,int(number(span,"layersLost")));
            rail=rail||flag(span,"frameLost");
        }
        remember_plate_cut(p,hit,number(site,"radiusM"),text(site,"kind")=="laser",lost,rail);
    }
}

int armor_frame_layers_lost(const Json& p,Vec2d hit){int count=0,side=hit.y<0?-1:1;for(const auto& w:p.value("frameDamage",Json::array()))if(hit.x>=number(w,"fromM")&&hit.x<=number(w,"toM")&&(number(w,"side")==0||number(w,"side")==side))count=std::max(count,int(number(w,"layersLost")));return count;}
void armor_frame_damage(Json& p,Vec2d hit,double radius,double severity,bool thermal,bool erode_rail,double rail_load_factor,FrameContactArt art){
    if(!is_armor_frame(p)||!std::isfinite(hit.x)||!std::isfinite(hit.y)||!std::isfinite(radius)||!std::isfinite(severity)||severity<=0)return;
    const double art_radius=art.radius_m>0.?art.radius_m:radius;
    auto profile=armor_frame_profile(p);radius=std::clamp(radius,.02,500.);double rail_severity=std::min(1.,severity/std::max(1.,rail_load_factor));severity=std::clamp(severity,0.,1.);
    auto shell=layer_profile(p);double a=std::max(std::min(profile.front().x,shell.front().x),hit.x-radius),b=std::min(std::max(profile.back().x,shell.back().x),hit.x+radius);if(b-a<1e-8)return;
    int side=thermal?0:hit.y<0?-1:1;size_t count=p.value("armor",Json::array()).size();
    preserve_legacy_frame_openings(p);
    if(!p.contains("frameDamage"))p["frameDamage"]=Json::array();auto& records=p["frameDamage"];
    Json combined=Json::array();double erosion=severity,rail_erosion=erode_rail?rail_severity:0;
    for(const auto& old:records){
        int old_side=int(number(old,"side"));
        if((old_side==side||old_side==0||side==0)&&a<=number(old,"toM")&&b>=number(old,"fromM")){
            a=std::min(a,number(old,"fromM"));b=std::max(b,number(old,"toM"));
            double fallback=count?number(old,"layersLost")/count:(flag(old,"frameLost")?1.:0.);
            erosion=std::min(1.,erosion+number(old,"erosion",fallback));rail_erosion=std::min(1.,rail_erosion+number(old,"railErosion",flag(old,"frameLost")?1.:0.));if(old_side==0)side=0;
        }else combined.push_back(old);
    }
    Json wound={{"fromM",a},{"toM",b},{"side",side},{"erosion",erosion},{"layersLost",int(std::floor(erosion*count+1e-9))},{"railErosion",rail_erosion},{"frameLost",rail_erosion>=1.-1e-9},{"thermal",thermal}};
    if(!thermal){
        hit.x=std::clamp(hit.x,profile.front().x,profile.back().x);
        remember_plate_cut(p,hit,art_radius,art.melt,int(number(wound,"layersLost")),flag(wound,"frameLost"));
    }
    combined.push_back(std::move(wound));
    if(combined.size()>64){
        // Compact only the structural spans. Joining opposite sides into a
        // side=0 wound incorrectly removed still-intact material behind a hit.
        struct Interval{size_t index;int side;double lo,hi;};
        std::vector<Interval> order;
        for(size_t i=0;i<combined.size();++i){
            const auto& w=combined[i];
            order.push_back({i,int(number(w,"side")),number(w,"fromM"),number(w,"toM")});
        }
        std::sort(order.begin(),order.end(),[](const Interval& l,const Interval& r){
            if(l.side!=r.side)return l.side<r.side;
            return l.lo==r.lo?l.index<r.index:l.lo<r.lo;
        });
        // At most three sides, so a same-side pair always exists.
        double best=std::numeric_limits<double>::infinity();
        size_t keep=0,drop=0;
        for(size_t i=1;i<order.size();++i){
            const auto& left=order[i-1];const auto& right=order[i];
            if(left.side==right.side&&right.lo-left.hi<best){
                best=right.lo-left.hi;keep=left.index;drop=right.index;
            }
        }
        auto& left=combined[keep];const auto& right=combined[drop];
        left["toM"]=std::max(number(left,"toM"),number(right,"toM"));
        const int lost=std::max(int(number(left,"layersLost")),int(number(right,"layersLost")));
        const bool rail=flag(left,"frameLost")||flag(right,"frameLost");
        left["layersLost"]=lost;left["frameLost"]=rail;
        left["erosion"]=std::max({number(left,"erosion"),number(right,"erosion"),count?double(lost)/count:0.});
        left["railErosion"]=std::max({number(left,"railErosion"),number(right,"railErosion"),rail?1.:0.});
        combined.erase(combined.begin()+drop);
    }
    records=std::move(combined);
}

void migrate_legacy_armor_frames_impl(const Catalog& c,Json& parts){bool legacy=false;for(const auto& p:parts)if(!is_armor_frame(p)&&(tank_has_frame(p)||crew_has_frame(p))){legacy=true;break;}if(legacy)c.sync_armor_shells(parts,true);Json additions=Json::array();for(auto& p:parts){if(is_armor_frame(p)||!c.parts.contains(text(p,"typeId")))continue;auto category=text(c.parts.at(text(p,"typeId")),"category");if(category!="tank"&&category!="crew")continue;for(auto field:{"tankFrame","crewFrame"})if(p.contains(field))require(p[field].is_boolean(),"旧框架状态必须是布尔值");bool framed=category=="tank"?tank_has_frame(p):crew_has_frame(p);bool armored=p.contains("armor")&&p["armor"].is_array()&&!p["armor"].empty();require(framed||!armored,"旧存档的装甲缺少支撑框架");if(framed||armored){auto d=c.definition(p);auto frame=c.default_part("armor-frame",unique_id(parts,text(p,"id"),"legacy-frame"));frame["x"]=number(p,"x");frame["y"]=number(p,"y");frame["angle"]=number(p,"angle");frame["mirrored"]=flag(p,"mirrored");double padding=number(d,"tankFrameOffsetM")+number(d,"crewFrameOffsetM");frame["frameNodes"]=default_armor_frame_nodes(number(d,"width"),number(d,"height"));frame["frameHostId"]=text(p,"id");if(category=="tank"&&text(p,"tankModel")=="legacy")frame["frameLegacyRectangularMount"]=true;frame["frameLegacyMassKg"]=number(d,"tankFrameMassKg")+number(d,"crewFrameMassKg");frame["frameLegacyCostUSD"]=number(d,"tankFrameCostUSD")+number(d,"crewFrameCostUSD");if(armored){frame["armor"]=p["armor"];Json profile=p.value("tankShell",Json::array());if(profile.size()<2)profile=Json::array({{{"x",-number(d,"width")/2-padding},{"r",number(d,"height")/2+padding}},{{"x",number(d,"width")/2+padding},{"r",number(d,"height")/2+padding}}});frame["frameLegacyProfile"]=profile;Json masses=Json::array(),sample=p;sample["armor"]=Json::array();double previous=0;for(const auto& layer:p["armor"]){sample["armor"].push_back(layer);double mass=number(c.definition(sample),"armorMassKg");masses.push_back(mass-previous);previous=mass;}frame["frameLegacyLayerMassKg"]=masses;}for(auto field:{"health","temperatureK","destroyed","attached"})if(p.contains(field))frame[field]=p[field];if(frame.contains("health"))frame["health"]=std::min(600.,number(frame,"health"));additions.push_back(std::move(frame));}for(auto field:{"armor","tankGroupId","tankShell","tankShellSupport","tankShellMaxRadius","tankFrame","crewFrame"})p.erase(field);}for(auto& p:additions)parts.push_back(std::move(p));}
void distribute_armor_frames(const Catalog& c,const Json& parts,std::vector<Json>& groups){for(const auto& frame:parts){if(!is_armor_frame(frame)||!alive(frame))continue;auto profile=armor_frame_profile(frame);struct Section{size_t group;double lo,hi;};std::vector<Section> candidates;std::string anchor=armor_frame_anchor(c,frame,parts);std::set<std::string> protected_ids;for(const auto& id:frame.value("frameProtectedIds",Json::array()))if(id.is_string())protected_ids.insert(id.get<std::string>());if(protected_ids.empty()&&!anchor.empty()){for(size_t group_index=0;group_index<groups.size();++group_index){bool owns=false;for(const auto& p:groups[group_index])owns=owns||text(p,"id")==anchor;if(owns){groups[group_index].push_back(frame);break;}}continue;}if(anchor.empty()&&text(frame,"frameHostId").empty()&&!flag(frame,"cppFrameSection")){groups.push_back(Json::array({frame}));continue;}for(size_t index=0;index<groups.size();++index){double lo=1e100,hi=-1e100;bool inside=false;for(const auto& p:groups[index]){if(is_armor_frame(p)||!alive(p)||(!protected_ids.empty()&&!protected_ids.count(text(p,"id"))))continue;auto q=local(frame,{number(p,"x"),number(p,"y")});const auto& d=c.definition(p);double radius=number(d,"height")/2,width=number(d,"width");bool host=text(p,"id")==anchor;bool enclosed=q.x+width/2>=profile.front().x&&q.x-width/2<=profile.back().x&&std::abs(q.y)+std::min(radius,.01)<=radius_at(profile,std::clamp(q.x,profile.front().x,profile.back().x))+.03;if(host||enclosed){inside=true;lo=std::min(lo,q.x-width/2);hi=std::max(hi,q.x+width/2);}}if(inside)candidates.push_back({index,lo,hi});}if(candidates.empty()){groups.push_back(Json::array({frame}));continue;}std::sort(candidates.begin(),candidates.end(),[](auto a,auto b){return a.lo<b.lo;});if(candidates.size()==1){groups[candidates[0].group].push_back(frame);continue;}Json reference=frame;
    // Temporary lineage for the runtime split. Ordinary cuts produce no new
    // metadata. The wreck distributor consumes this before the hull is saved.
    const auto source_id=text(frame,"id");
    if(std::any_of(parts.begin(),parts.end(),[&](const Json& p){
        return flag(p,"cppArmorWreck")&&text(p,"cppWreckFrameId")==source_id;
    }))reference["cppWreckSourceFrameId"]=source_id;
    if(!reference.contains("frameLegacyMassKg")){auto intact=frame;intact.erase("frameDamage");auto definition=c.definition(intact);reference["frameLegacyMassKg"]=number(definition,"frameBaseMassKg");reference["frameLegacyCostUSD"]=number(definition,"frameBaseMaterialCostUSD");if(number(definition,"frameBraceMassKg")>0)reference["frameLegacyBraceMassKg"]=number(definition,"frameBraceMassKg");}
    if(!reference.contains("frameLegacyLayerMassKg")){Json masses=Json::array(),sample=frame;sample.erase("frameDamage");sample["armor"]=Json::array();double previous=0;for(const auto& layer:frame.value("armor",Json::array())){sample["armor"].push_back(layer);double current=number(c.definition(sample),"armorMassKg");masses.push_back(current-previous);previous=current;}reference["frameLegacyLayerMassKg"]=masses;}
    for(size_t i=0;i<candidates.size();++i){double lo=i?std::clamp((candidates[i-1].hi+candidates[i].lo)/2,profile.front().x,profile.back().x):profile.front().x;double hi=i+1<candidates.size()?std::clamp((candidates[i].hi+candidates[i+1].lo)/2,profile.front().x,profile.back().x):profile.back().x;if(hi-lo<=.001)continue;auto section=clipped_frame(c,reference,lo,hi,i>0,i+1<candidates.size());if(i){auto suffix="-tear"+std::to_string(i);section["id"]=unique_id(parts,text(frame,"id"),suffix+"|"+Json::array({lo,hi}).dump());}groups[candidates[i].group].push_back(std::move(section));}}}
}
