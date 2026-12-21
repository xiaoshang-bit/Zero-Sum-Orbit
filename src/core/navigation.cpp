#include "celestial_transfer.hpp"
#include "projectiles.hpp"
#include "navigation.hpp"
#include "celestial_system.hpp"
#include "orbit_map_coast.hpp"
#include "shape_forecast.hpp"
#include "systems.hpp"
#include "rcs_spec.hpp"
#include "rtg.hpp"
#include "rcs_geometry.hpp"
#include "cheats.hpp"
#include <limits>
#include <set>
#include <regex>
#include <unordered_map>

namespace moonflight {
namespace {
constexpr double INF=std::numeric_limits<double>::infinity();
Vec2d point(const Json& j){return {number(j,"x"),number(j,"y")};}
Json json_point(Vec2d p){return {{"x",p.x},{"y",p.y}};}
Vec2d position(State s){return {s.x,s.y};}
Vec2d velocity(State s){return {s.vx,s.vy};}
bool live(const Json& p){return !flag(p,"destroyed")&&flag(p,"attached",true);}
void require(bool condition,const std::string& message){if(!condition)throw std::invalid_argument(message);}
double finite(const Json& j,const char* k,double fallback,double lo=-1e12,double hi=1e12){double v=number(j,k,fallback);require(std::isfinite(v)&&v>=lo&&v<=hi,std::string("Invalid navigation ")+k);return v;}
double sign(double v){return v<0?-1:1;}
bool pending(const Json& n){auto s=text(n,"state","pending");return s=="pending"||s=="executing"||s=="missed";}
bool committed(const Json& n){return flag(n,"committed",std::hypot(number(n,"prograde"),number(n,"radial"))>1e-8||n.contains("vector"));}
Ship& own(Simulation& sim){auto* s=sim.player();if(!s)throw std::invalid_argument("No active flight");return *s;}
Json inactive(const Ship& s){return {{"active",false},{"heading",s.hold_angle},{"throttle",0},{"maxStep",20}};}
Json anchor(State s){auto ref=primary_body(s);auto q=orbital_elements(s,ref);double period=number(q,"period",INF);return {{"body",ref},{"epoch",s.t},{"x",number(q,"x")},{"y",number(q,"y")},{"vx",number(q,"vx")},{"vy",number(q,"vy")},{"period",std::isfinite(period)&&period<=1e11?Json(period):Json(nullptr)}};}
State at_anchor(const Json& node,double time){const auto& a=node.at("anchor");auto b=body(text(a,"body"),time);return {b.x+number(a,"x"),b.y+number(a,"y"),b.vx+number(a,"vx"),b.vy+number(a,"vy"),0,0,time};}
Vec2d vector_for(const Json& n,State s){if(n.contains("vector")&&n["vector"].is_object())return point(n["vector"]);auto axes=maneuver_axes(s);return point(axes["prograde"])*number(n,"prograde")+point(axes["radial"])*number(n,"radial");}
Json authority(const Simulation& sim,const Ship& ship){
    const auto mass=sim.is_advancing?ship.stats:sim.catalog->mass_properties(ship.parts);const Vec2d cm=point(mass["com"]);
    double positive=0,negative=0,x=0,y=0,x_negative=0,y_negative=0;
    // Use the same maximum controlled integration step and physical feed rules
    // as flight. A virtual recipe id is never a tank's physical fuel id.
    const double power=flight_cheat(sim.settings,ship,"infiniteElectricity")?INF:std::max(0.,number(ship.runtime,"generationW")+number(mass,"energyWh")*3600/.08-number(ship.runtime,"basePowerW")-number(ship.runtime,"externalPowerW"));
    std::unordered_map<std::string,double> inventory;
    for(const auto& part:ship.parts)if(live(part)&&flag(part,"enabled",true)&&!flag(part,"electronicsFailed")){
        const auto& d=sim.catalog->definition(part);if(text(d,"category")!="rcs"||number(d,"minimumOperatingPowerW")>power+1e-8)continue;
        if(!flight_cheat(sim.settings,ship,"infiniteFuel")){const auto resource=text(d,"resourceId");auto found=inventory.find(resource);if(found==inventory.end())found=inventory.emplace(resource,available_propellant_kg(*sim.catalog,ship.parts,resource)).first;if(found->second<=0)continue;}
        const double reflection=flag(part,"mirrored")?-1.:1.,angle=number(part,"angle");
        for(const auto& nozzle:rcs_geometry(d).nozzles){const auto f=rotate({number(d,"forceN"),0},angle+nozzle.force_angle*reflection);auto at=nozzle.outlet;at.y*=reflection;at=rotate(at,angle)+point(part);const double torque=(at.x-cm.x)*f.y-(at.y-cm.y)*f.x;positive+=std::max(0.,torque);negative+=std::max(0.,-torque);x+=std::max(0.,f.x);y+=std::max(0.,f.y);x_negative+=std::max(0.,-f.x);y_negative+=std::max(0.,-f.y);}
    }
    return {{"positive",positive},{"negative",negative},{"x",x},{"y",y},{"xNegative",x_negative},{"yNegative",y_negative}};
}
double throttle_limit(const Json& drive,const Json& a){double torque=std::abs(number(drive,"torque"));return torque<1?1:std::min(1.,.6*std::min(number(a,"positive"),number(a,"negative"))/torque);}
Json duration(const Ship& s,double dv,const Json& drive,const Json& a){double flow=number(drive,"flowKgS"),net=number(drive,"netThrustN"),exhaust=flow>0?net/flow:0,mass=number(s.stats,"massKg"),fuel=exhaust>0?-mass*std::expm1(-dv/exhaust):INF,limit=throttle_limit(drive,a);return {{"fuelKg",fuel},{"seconds",flow>0?fuel/(flow*std::max(1e-9,limit)):INF}};}
Json duration(const Simulation& sim,const Ship& s,double dv){return duration(s,dv,sim.drive(s),authority(sim,s));}
void sync_nodes(Simulation& sim,Ship& s){auto& plan=maneuver_plan(s);if(s.id!=sim.player_id)return;sim.nodes=plan["nodes"];for(auto& n:sim.nodes){auto v=vector_for(n,n.contains("anchor")?at_anchor(n,number(n,"time")):s.state);n["dvx"]=v.x/1000;n["dvy"]=v.y/1000;n["done"]=text(n,"state")=="done";}if(flag(plan,"manual")){const auto transfer=s.runtime.find("celestialTransfer");sim.executing=flag(plan,"active")||(transfer!=s.runtime.end()&&flag(*transfer,"active"));}}
void prepare(Simulation& sim,Ship& s){auto& plan=maneuver_plan(s);bool missing=false;for(auto& n:plan["nodes"])if(pending(n)){if(text(n,"state")=="missed")n["state"]="pending";if(!n.contains("anchor"))missing=true;}if(!missing)return;State coast=s.state;for(auto& node:plan["nodes"])if(pending(node)){if(text(node,"state")=="missed")node["state"]="pending";double time=number(node,"time");if(time<coast.t-172800){auto q=orbital_elements(coast,primary_body(coast));double period=number(q,"period",172800);if(!std::isfinite(period)||period<=0)period=172800;time=coast.t-std::fmod(coast.t-time,period);}require(time<=coast.t+2e9,"节点超出预测时间范围，请重新选址。");coast=planned_coast_state_at(coast,time);if(!node.contains("anchor"))node["anchor"]=anchor(coast);if(committed(node)){auto v=vector_for(node,coast)-Vec2d{number(node,"deliveredX"),number(node,"deliveredY")};coast.vx+=v.x/1000;coast.vy+=v.y/1000;}}}
double next_pass(State s,const Json& node){auto ref=text(node["anchor"],"body");auto q=orbital_elements(s,ref);double period=number(q,"period",INF);if(!std::isfinite(period)||period<=0||period>1e11)return INF;double sense=sign(number(q,"h")),angle=std::atan2(number(node["anchor"],"y"),number(node["anchor"],"x")),distance=std::fmod(std::fmod((angle-number(q,"angle"))*sense,2*PI)+2*PI,2*PI);if(distance<1e-6)distance=2*PI;
    if(period>172800||(ref!="earth"&&ref!="moon")){
        double e=number(q,"e");if(e>=1-1e-8)return INF;
        auto b=body(ref,s.t);double a=number(q,"a"),n=std::sqrt(b.mu/(a*a*a));
        double ex=number(q,"ex"),ey=number(q,"ey"),omega=e>1e-8?std::atan2(ey,ex):0.;
        auto mean_from_true=[&](double nu){double c=std::cos(nu),sn=std::sin(nu),E=std::atan2(std::sqrt(std::max(0.,1-e*e))*sn,e+c);return E-e*std::sin(E);};
        double nu0=wrap_angle(number(q,"angle")-omega)*sense,nu1=wrap_angle(angle-omega)*sense;
        double dM=std::fmod(std::fmod(mean_from_true(nu1)-mean_from_true(nu0),2*PI)+2*PI,2*PI);
        if(dM<1e-6)dM=2*PI;
        return s.t+dM/std::max(1e-18,n);
    }
    double travelled=0,end=s.t+std::min(172800.,period*1.3);while(s.t<end-1e-7){double h=std::min(30.,end-s.t);auto after=rk4(s,h);double beforeAngle=number(orbital_elements(s,ref),"angle"),step=wrap_angle(number(orbital_elements(after,ref),"angle")-beforeAngle)*sense;if(step>0&&travelled+step>=distance){double low=0,high=h;for(int i=0;i<22;++i){double mid=(low+high)/2,progress=wrap_angle(number(orbital_elements(rk4(s,mid),ref),"angle")-beforeAngle)*sense;if(travelled+progress<distance)low=mid;else high=mid;}return s.t+(low+high)/2;}travelled+=step;s=after;}return INF;}
void roll(Simulation& sim,Ship& s){auto& plan=maneuver_plan(s);prepare(sim,s);if(text(plan,"objective")=="fastest")return;Json* first=nullptr;for(auto& n:plan["nodes"])if(pending(n)){first=&n;break;}if(!first||(text(*first,"state")=="executing"&&(flag(plan,"active")||text(plan,"alignId")==text(*first,"id"))))return;double grace=flag(plan,"active")?std::max(30.,number(duration(sim,s,std::hypot(number(*first,"prograde"),number(*first,"radial"))),"seconds")):0;if(s.state.t<=number(*first,"time")+grace+1e-6)return;double time=next_pass(s.state,*first);if(!std::isfinite(time))return;double shift=time-number(*first,"time");for(auto& n:plan["nodes"])if(pending(n))n["time"]=number(n,"time")+shift;(*first)["state"]="pending";if(plan.contains("targetKey")){plan["active"]=false;plan["status"]="已错过目标路线的点火窗口 · 请重新规划";for(auto k:{"targetKey","corrected","objective","arrivalTime"})plan.erase(k);}else plan["status"]="已越过机动选址 · 等待下一圈再经过";sync_nodes(sim,s);}
double unsafe_altitude(const std::string& ref){
    if(ref=="earth")return 150.;if(ref=="moon")return 10.;
    if(!celestial_known(ref))return 30.;
    const auto& d=require_celestial_body(ref);
    if(d.id==celestial_root_id())return std::max(50000.,d.radius_km*.05);
    if(d.atmosphere_km>0)return d.atmosphere_km;
    return std::max(10.,std::min(d.minimum_orbit_altitude_km*.5,d.radius_km*.02));
}
double safe_altitude(const std::string& ref){
    if(ref=="earth")return 200.;if(ref=="moon")return 30.;
    if(!celestial_known(ref))return 50.;
    const auto& d=require_celestial_body(ref);
    return std::max(unsafe_altitude(ref)+20.,d.minimum_orbit_altitude_km);
}
bool safe_trajectory(State s,double seconds,const std::string& ref){for(double elapsed=0;elapsed<seconds;){double h=std::min(30.,seconds-elapsed);s=rk4(s,h);auto b=body(ref,s.t);if(std::hypot(s.x-b.x,s.y-b.y)<b.r+safe_altitude(ref))return false;elapsed+=h;}return true;}
bool lambert(State start,Vec2d goal,double arrival,const std::string& ref,int branch,Vec2d& velocityResult){auto q=orbital_elements(start,ref);auto center=body(ref,arrival),from=body(ref,start.t);Vec2d r0{number(q,"x"),number(q,"y")},r1=goal-Vec2d{center.x,center.y};double r=number(q,"r"),distance=r1.length(),cosine=std::clamp(r0.dot(r1)/(r*distance),-1.,1.),sine=branch*std::sqrt(std::max(0.,1-cosine*cosine));if(std::abs(1-cosine)<1e-10||std::abs(sine)<1e-9)return false;double A=sine*std::sqrt(r*distance/(1-cosine)),dt=arrival-start.t;
    auto value=[&](double z,double& y,double& time){double root=std::sqrt(std::abs(z)),c=std::abs(z)<1e-7?.5-z/24:z>0?(1-std::cos(root))/z:(std::cosh(root)-1)/(-z),ss=std::abs(z)<1e-7?1./6-z/120:z>0?(root-std::sin(root))/(root*root*root):(std::sinh(root)-root)/(root*root*root);if(c<=0)return false;y=r+distance+A*(z*ss-1)/std::sqrt(c);if(y<=0)return false;time=(std::pow(y/c,1.5)*ss+A*std::sqrt(y))/std::sqrt(center.mu);return std::isfinite(time);};
    double low=-4*PI*PI,high=4*PI*PI-1e-5,y=0,time=0;if(!value(high,y,time)||time<dt)return false;for(int i=0;i<75;++i){double mid=(low+high)/2;if(!value(mid,y,time)||time<dt)low=mid;else high=mid;}if(!value((low+high)/2,y,time))return false;double f=1-y/r,g=A*std::sqrt(y/center.mu);if(std::abs(g)<1e-8)return false;velocityResult={from.vx+(r1.x-f*r0.x)/g,from.vy+(r1.y-f*r0.y)/g};return true;
}
double turn_time(const Ship& ship,double angle,const Json& a){double inertia=number(ship.stats,"inertiaKgM2"),positive=std::min(12*PI/180,number(a,"positive")/inertia),negative=std::min(12*PI/180,number(a,"negative")/inertia),error=wrap_angle(angle),omega=ship.state.omega,time=0;while((std::abs(error)>.012||std::abs(omega)>.004)&&time<900){double braking=error>=0?negative:positive,rate=sign(error)*std::min({.16,std::sqrt(2*braking*.55*std::abs(error)),std::abs(error)*1.1}),alpha=std::clamp((rate-omega)/.45,-negative,positive);error=wrap_angle(error-omega*.05-alpha*.05*.05/2);omega+=alpha*.05;time+=.05;}return time+1.5;}
Json finite_preview(const Simulation& sim,const Ship& ship,double departure,double arrival,Vec2d first,Vec2d second){auto drive=sim.drive(ship),rcs=authority(sim,ship);double level=throttle_limit(drive,rcs),F=number(drive,"netThrustN")*level,flow=number(drive,"flowKgS")*level;if(F<=0||flow<=0)return nullptr;double exhaust=F/flow,m0=number(ship.stats,"massKg"),d1=-m0*std::expm1(-first.length()/exhaust)/flow,m1=m0-flow*d1,d2=-m1*std::expm1(-second.length()/exhaust)/flow,m2=m1-flow*d2,t1=departure-d1/2,t2=arrival-d2;if(!std::isfinite(d1+d2)||t1<ship.state.t-.00001||departure+d1/2>t2)return nullptr;State state=ship.state;double mass=m0,step=std::max(1.,std::min(30.,(arrival-state.t)/300));Json points=Json::array();auto start=state_to_json(state);start["stage"]=0;start["planned"]=false;points.push_back(start);bool unsafe=false;
    auto integrate=[&](double end,Vec2d impulse,int stage){bool burning=impulse.length()>0;Vec2d direction=burning?impulse/impulse.length():Vec2d{};while(state.t<end-1e-8){double h=std::min(end-state.t,step),initialMass=mass,epoch=state.t;state=burning?rk4_thrust(state,h,[&](double t){return direction*(F/std::max(m2,initialMass-flow*(t-epoch))/1000);}):rk4(state,h);if(burning)mass-=flow*h;for(auto ref:{"earth","moon"}){auto b=body(ref,state.t);if((position(state)-Vec2d{b.x,b.y}).length()-b.r<(ref==std::string("earth")?150:10))unsafe=true;}if(!std::isfinite(state.x+state.y+state.vx+state.vy)||std::max({std::abs(state.x),std::abs(state.y),std::abs(state.vx),std::abs(state.vy)})>1e12)return false;auto p=state_to_json(state);p["stage"]=stage;p["planned"]=stage>0;points.push_back(p);}return true;};
    if(!integrate(t1,{},0)||!integrate(departure,first,1))return nullptr;auto middle1=state;if(!integrate(departure+d1/2,first,1)||!integrate(t2,{},1)||!integrate(arrival-d2/2,second,2))return nullptr;auto middle2=state;if(!integrate(arrival,second,2))return nullptr;return {{"points",points},{"end",state_to_json(state)},{"middle1",state_to_json(middle1)},{"middle2",state_to_json(middle2)},{"d1",d1},{"d2",d2},{"unsafe",unsafe}};
}
}

double maneuver_ignition(const Json& plan,const Json& node,double seconds){
    const bool centered=plan.contains("targetKey")||text(plan,"objective")=="fastest"||node.contains("lunarAction");
    return number(node,"time")-(centered?seconds*.5:0.);
}

State navigation_state_at(State state,double time){
    require(std::isfinite(time)&&time>=0&&std::abs(time-state.t)<=1e12,"Navigation time exceeds propagation range");
    return conic_state_at(state,time);
}
Json navigation_target_state(const Simulation& sim,const std::string& key,const std::string& observer_id){
    if(key.rfind("body:",0)==0){auto id=key.substr(5);if(!celestial_known(id))return nullptr;auto b=body(id,sim.time);return {{"key",key},{"id",id},{"kind","body"},{"orbitReady",true},{"state",state_to_json({b.x,b.y,b.vx,b.vy,0,0,sim.time})},{"radiusM",b.r*1000}};}
    auto contact=known_contact(sim,key,observer_id);if(contact.is_null())return nullptr;
    if(flag(contact,"orbitReady")&&contact.contains("orbit")){auto state=state_from_json(contact["orbit"]);if(sim.time>=state.t&&sim.time-state.t<=1e7)state=conic_state_at(state,sim.time);contact["state"]=state_to_json(state);}
    contact["radiusM"]=1.;return contact;
}
Json maneuver_axes(State state){auto q=orbital_elements(state,primary_body(state));double speed=std::max(1e-12,number(q,"v")),sense=sign(number(q,"h"));return {{"prograde",{{"x",number(q,"vx")/speed},{"y",number(q,"vy")/speed}}},{"radial",{{"x",number(q,"vy")/speed*sense},{"y",-number(q,"vx")/speed*sense}}}};}
Json& maneuver_plan(Ship& ship){auto& plan=ship.runtime["maneuverPlan"];if(!plan.is_object())plan={{"nodes",Json::array()},{"active",false},{"selectedId",nullptr},{"status","点击轨道选址 · 拖动拉杆规划"}};if(!plan.contains("nodes"))plan["nodes"]=Json::array();if(!plan.contains("active"))plan["active"]=false;if(!plan.contains("selectedId"))plan["selectedId"]=nullptr;if(!plan.contains("coastWarp"))plan["coastWarp"]=true;return plan;}
Json normalize_maneuver_plan(const Json& raw,State current){if(raw.is_null())return nullptr;require(raw.is_object()&&raw.contains("nodes")&&raw["nodes"].is_array()&&raw["nodes"].size()<=12,"机动节点存档无效。");Json result={{"nodes",Json::array()},{"active",flag(raw,"active")},{"selectedId",raw.value("selectedId",Json(nullptr))},{"status",text(raw,"status","机动计划")},{"manual",flag(raw,"manual",true)}};require(text(result,"status").size()<=640,"机动状态过长");std::set<std::string> ids;State coast=current;
    for(auto node:raw["nodes"]){std::string id=text(node,"id");require(std::regex_match(id,std::regex("^n[0-9]+$"))&&ids.insert(id).second,"机动节点ID无效");double time=finite(node,"time",-1,0,1e11);std::string state=text(node,"state",flag(node,"done")?"done":"pending");require(state=="pending"||state=="executing"||state=="done"||state=="missed","节点状态无效");Json n={{"id",id},{"time",time},{"prograde",finite(node,"prograde",0,-50000,50000)},{"radial",finite(node,"radial",0,-50000,50000)},{"state",state},{"deliveredX",finite(node,"deliveredX",0,-1e6,1e6)},{"deliveredY",finite(node,"deliveredY",0,-1e6,1e6)}};
        if(node.contains("vector")||node.contains("dvx")){Vec2d vector=node.contains("vector")?point(node["vector"]):Vec2d{number(node,"dvx")*1000,number(node,"dvy")*1000};require(std::isfinite(vector.x)&&std::isfinite(vector.y)&&vector.length()<=75000,"机动矢量无效");n["vector"]=json_point(vector);if(!node.contains("prograde")&&!node.contains("radial")){State at=node.contains("anchorState")?state_from_json(node["anchorState"]):navigation_state_at(current,time);auto axes=maneuver_axes(at);n["prograde"]=vector.dot(point(axes["prograde"]));n["radial"]=vector.dot(point(axes["radial"]));}}
        if(node.contains("committed"))require(node["committed"].is_boolean(),"节点确认状态无效");n["committed"]=flag(node,"committed",committed(n));
        if(node.contains("anchor")){auto a=node["anchor"];const auto body_id=text(a,"body");require(a.is_object()&&celestial_known(body_id),"节点选址天体无效");for(auto key:{"epoch","x","y","vx","vy"})finite(a,key,INF,key==std::string("epoch")?0:-1e12,1e12);if(!a["period"].is_null())finite(a,"period",-1,1e-10,1e11);n["anchor"]=a;}
        else if(node.contains("anchorState"))n["anchor"]=anchor(state_from_json(node["anchorState"]));
        if(node.contains("lunarAction")){auto action=text(node,"lunarAction");require(action=="capture"||action=="periapsis","月球节点类型无效");n["lunarAction"]=action;}
        result["nodes"].push_back(n);
    }
    if(!result["selectedId"].is_null())require(result["selectedId"].is_string()&&ids.count(result["selectedId"].get<std::string>()),"机动选择无效");
    for(auto k:{"targetKey","corrected","objective","arrivalTime"})if(raw.contains(k))result[k]=raw[k];if(!result.contains("targetKey")&&raw.contains("targetId"))result["targetKey"]=raw["targetId"];if(result.contains("targetKey")&&!result.contains("corrected"))result["corrected"]=false;
    if(raw.contains("coastWarp"))require(raw["coastWarp"].is_boolean(),"Invalid coast acceleration setting");result["coastWarp"]=flag(raw,"coastWarp",true);
    if(raw.contains("active"))require(raw["active"].is_boolean(),"机动执行状态无效");if(result.contains("objective"))require(text(result,"objective")=="fastest","机动目标无效");if(result.contains("targetKey")){auto key=text(result,"targetKey");require((key.rfind("ship:",0)==0||key.rfind("missile:",0)==0)&&key.size()<=200&&result["corrected"].is_boolean(),"自动路线目标无效");}if(result.contains("arrivalTime"))finite(result,"arrivalTime",-1,0,1e11);return result;
}
Json maneuver_export_plan(const Simulation& sim,const Ship& ship){auto p=ship.runtime.find("maneuverPlan");if(p==ship.runtime.end()||!p->is_object())return nullptr;Json raw=*p;if(ship.id==sim.player_id&&!sim.nodes.empty())raw["nodes"]=sim.nodes;if(!raw.contains("active"))raw["active"]=ship.id==sim.player_id&&sim.executing;if(!raw.contains("manual"))raw["manual"]=raw.contains("selectedId");auto canonical=normalize_maneuver_plan(raw,ship.state);for(auto& n:canonical["nodes"])if(!n.contains("anchor")){auto state=navigation_state_at(ship.state,number(n,"time"));n["anchor"]=anchor(state);}return canonical;}
void navigation_restore_plan(Simulation& sim){auto* ship=sim.player();if(!ship)return;auto raw=ship->runtime.value("maneuverPlan",Json(nullptr));if(raw.is_null()&&sim.nodes.empty())return;if(raw.is_null())raw={{"nodes",sim.nodes},{"active",sim.executing},{"manual",false},{"status","恢复机动计划"}};else if(!sim.nodes.empty())raw["nodes"]=sim.nodes;auto plan=normalize_maneuver_plan(raw,ship->state);ship->runtime["maneuverPlan"]=plan;prepare(sim,*ship);sync_nodes(sim,*ship);}
void maneuver_roll_window(Simulation& sim){auto& s=own(sim);roll(sim,s);sync_nodes(sim,s);}
static Json lunar_request_for(const Ship* ship){
    require(ship!=nullptr,"No active flight");Json burns=Json::array();
    auto it=ship->runtime.find("maneuverPlan");
    if(it!=ship->runtime.end()&&it->is_object()&&it->contains("nodes"))for(const auto& node:it->at("nodes"))if(pending(node)&&committed(node)){
        Json n={{"id",text(node,"id")},{"time",std::max(ship->state.t,number(node,"time"))},{"prograde",number(node,"prograde")},{"radial",number(node,"radial")},{"deliveredX",number(node,"deliveredX")},{"deliveredY",number(node,"deliveredY")}};
        if(number(node,"time")<ship->state.t-1e-7&&text(node,"state")!="executing")continue;
        if(node.contains("vector"))n["vector"]=node["vector"];
        burns.push_back(n);
    }
    return {{"state",state_to_json(ship->state)},{"burns",burns}};
}
Json lunar_navigation_request(const Simulation& sim){return lunar_request_for(sim.player());}
Json lunar_navigation_forecast(const Json& request,double horizon_s,int point_budget){
    require(request.is_object()&&request.contains("state"),"Invalid lunar forecast request");
    return lunar_approach(state_from_json(request["state"]),horizon_s,point_budget,request.value("burns",Json::array()));
}
Json lunar_navigation_preview(Simulation& sim,double horizon_s,int point_budget){
    return lunar_navigation_forecast(lunar_navigation_request(sim),horizon_s,point_budget);
}
namespace {
Json lunar_node(Simulation& sim,bool capture,double minimum_altitude_km,bool circularize){
    auto& ship=own(sim);auto& plan=maneuver_plan(ship);require(!flag(plan,"active")&&!sim.executing,"请先停止自动执行再编辑月球节点。");
    require(std::isfinite(minimum_altitude_km)&&minimum_altitude_km>=30&&minimum_altitude_km<=10000,"近月点安全高度无效。");
    // Preserve departure/correction burns. Repeating either lunar action
    // replaces its trailing lunar/temporary node rather than adding duplicates.
    Json candidate=plan;
    while(!candidate["nodes"].empty()){const auto& last=candidate["nodes"].back();if(!pending(last)||committed(last)&&text(last,"lunarAction").empty())break;candidate["nodes"].erase(candidate["nodes"].end()-1);}
    Json request={{"state",state_to_json(ship.state)},{"burns",Json::array()}};
    for(const auto& n:candidate["nodes"])if(pending(n)&&committed(n)&&number(n,"time")>=ship.state.t-1e-7)request["burns"].push_back(n);
    auto forecast=lunar_navigation_forecast(request);require(flag(forecast,"periapsisFound"),text(forecast,"capturePlanReason","预测期内没有可用近月点，请先调整地月转移节点。"));
    require(!flag(forecast,"incomplete"),"月球预测未完成，请缩短转移计划后重试。");
    State pe=state_from_json(forecast["periapsisState"]);require(pe.t>=ship.state.t+1&&pe.t<=ship.state.t+604800,"近月点须位于未来1秒至7天内。");
    if(capture)require(number(forecast,"periapsisAltitudeKm")>=minimum_altitude_km,"近月点低于指定安全高度，请先提高近月点。");
    for(const auto& n:candidate["nodes"])if(pending(n))require(number(n,"time")<pe.t-1,"已有后续节点越过近月点，请先修改或删除该节点。");
    require(candidate["nodes"].size()<12,"最多规划12个机动节点。");
    int id=1;std::set<std::string> used;for(const auto& n:candidate["nodes"])used.insert(text(n,"id"));while(used.count("n"+std::to_string(id)))++id;
    Vec2d impulse{};if(capture){auto b=body("moon",pe.t);Vec2d r{pe.x-b.x,pe.y-b.y},v{pe.vx-b.vx,pe.vy-b.vy};double radius=r.length(),sense=r.x*v.y-r.y*v.x<0?-1:1;Vec2d tangent{-r.y/radius*sense,r.x/radius*sense};double apo=std::max(radius*1.01,lunar_soi_radius()*.5),speed=std::sqrt(MU_MOON*(circularize?1/radius:2/radius-2/(radius+apo)));impulse=(tangent*speed-v)*1000;}
    auto axes=maneuver_axes(pe);Json node={{"id","n"+std::to_string(id)},{"time",pe.t},{"prograde",impulse.dot(point(axes["prograde"]))},{"radial",impulse.dot(point(axes["radial"]))},{"deliveredX",0},{"deliveredY",0},{"state","pending"},{"committed",capture&&impulse.length()>=.01},{"anchor",anchor(pe)},{"lunarAction",capture?"capture":"periapsis"}};
    if(capture)node["vector"]=json_point(impulse);candidate["nodes"].push_back(node);candidate["manual"]=true;candidate["active"]=false;candidate["selectedId"]=node["id"];
    for(auto k:{"targetKey","corrected","objective","arrivalTime"})candidate.erase(k);
    candidate["status"]=capture?"已规划近月点制动 · 执行节点将实际点火进入月轨":"已选择月球近月点 · 拖动月球相对轨道拉杆";plan=std::move(candidate);sync_nodes(sim,ship);return node;
}
}
Json plan_lunar_periapsis(Simulation& sim){return lunar_node(sim,false,30,true);}
Json plan_lunar_capture(Simulation& sim,double minimum_altitude_km,bool circularize){return lunar_node(sim,true,minimum_altitude_km,circularize);}
namespace {
// The execution preview has a short, bounded integration window. Plan the
// map separately, with full epochs so zoom and picking share the same curve.
struct ManeuverMap {
    Json points=Json::array(),segments=Json::array(),impacts=Json::array();
    int stage=0;
    bool stopped=false;
    double epoch;

    ManeuverMap(State source,const Json& nodes,double now):epoch(now){
        for(const auto& node:nodes){
            if(!flag(node,"reachable")||!flag(node,"committed")||number(node,"time")<source.t)continue;
            coast(source,number(node,"time"));
            if(stopped)return;
            source=state_from_json(node.at("after"));
            ++stage;
        }
        coast(source,INF);
    }

    void coast(State start,double stop){
        auto reference=primary_body(start);
        while(start.t<stop){
            auto leg=planned_map_coast(start,reference,stop);
            const auto& path=leg.path;
            if(!(leg.end.t>start.t))break;
            const bool closed=path.closed&&!leg.exits_soi;
            segments.push_back({{"start",state_to_json(start)},{"reference",reference},{"endTime",leg.end.t},
                {"stage",stage},{"planned",stage>0},{"closed",closed},
                {"endReason",path.impacted?"impact":leg.exits_soi?"soi-exit":closed?"period":std::isfinite(stop)?"node":"horizon"}});
            const auto from=body(reference,start.t),to=body(reference,epoch);
            for(const auto& point:path.points){
                auto p=state_to_json(point);
                p["x"]=point.x+to.x-from.x;p["y"]=point.y+to.y-from.y;
                p["stage"]=stage;p["planned"]=stage>0;
                points.push_back(std::move(p));
            }
            if(path.impacted){impacts.push_back(points.back());stopped=true;return;}
            if(!leg.exits_soi)break;
            // No impulse here. Keep the crossing position, velocity, epoch and
            // maneuver stage, changing only the attracting body.
            start=leg.end;
            reference=celestial_frame_parent(reference);
        }
    }
};

// Collect invariant parameters once per forecast. Keep the original source
// ordering and arithmetic so reserve checks at the threshold are unchanged.
Json maneuver_power_forecast(const Simulation& sim,const Ship& ship,const Json& plan,
                             const Json& nodes,const Json& points,double horizon,bool distant){
    const auto drive=sim.drive(ship);
    const double thrust_angle=std::atan2(number(drive,"fy"),number(drive,"fx"));
    const double thrust_watts=number(drive,"powerW");
    struct Burn {double align,start,end,heading;};
    std::vector<Burn> burns;
    for(const auto& n:nodes)if(flag(n,"committed")&&flag(n,"reachable")){
        const double duration=number(n,"seconds"),start=maneuver_ignition(plan,n,duration);
        const auto v=point(n.at("vector"));
        burns.push_back({start-120,start,start+duration,std::atan2(v.y,v.x)-thrust_angle});
    }

    struct Source {
        double solar=0,angle=0,normal=0,health=0,reactor=0;
        const Json* rtg_part=nullptr;
        Json rtg_definition;
    };
    std::vector<Source> sources;
    bool needs_light=false;
    for(const auto& part:ship.parts){
        if(!live(part)||!flag(part,"enabled",true)||flag(part,"electronicsFailed"))continue;
        const auto& d=sim.catalog->definition(part);
        const double peak=number(d,"peakPowerW");
        const auto kind=text(d,"generatorKind");
        if(!(peak>0)&&kind!="rtg"&&kind!="fission")continue;
        auto& source=sources.emplace_back();
        const double hp=number(d,"hp");
        source.health=std::clamp(number(part,"health",hp)/(distant?std::max(1.,hp):hp),0.,1.);
        if(peak>0){
            source.solar=peak*number(d,"deployment",1);
            source.angle=number(part,"angle");
            source.normal=number(d,"normalAngle");
            needs_light=true;
        }
        if(kind=="rtg"){
            source.rtg_part=&part;
            source.rtg_definition=d;
        }else if(kind=="fission"){
            const double temp=number(part,"temperatureK",285);
            const double derating=distant?std::clamp((900-temp)/250,0.,1.):(temp<=650?1.:temp>=900?0.:(900-temp)/250);
            source.reactor=number(d,"ratedGenerationW")*number(part,"generatorLevel",1)*source.health*derating;
        }
    }

    const double quantum=distant?std::max(30.,(horizon-ship.state.t)/2048):30.;
    const double capacity=number(ship.stats,"capacityWh");
    const double base=number(ship.runtime,"basePowerW")+number(ship.runtime,"externalPowerW");
    double energy=number(ship.stats,"energyWh"),minimum=energy,theta=ship.state.theta;
    for(size_t i=1;i<points.size();++i){
        const auto& before=points[i-1];const auto& after=points[i];
        const double begin=number(before,"t"),end=number(after,"t"),stop=std::min(end,horizon);
        if(begin>=horizon)continue;
        const auto origin=point(before),delta=point(after)-origin;
        for(double t=begin;t<stop-1e-8;){
            const double h=std::min(quantum,stop-t),mid=t+h/2;
            double load=distant?base:0.;
            for(const auto& burn:burns){
                if(mid>=burn.align)theta=burn.heading;
                if(mid>=burn.start&&mid<=burn.end)load+=thrust_watts;
                if(mid>=burn.align&&mid<=burn.end)load+=60;
            }
            const double u=(mid-begin)/std::max(1e-9,end-begin);
            const double light=needs_light?sunlight_visibility(origin+delta*u,mid):0.;
            double generation=0;
            for(const auto& source:sources){
                if(source.solar!=0)generation+=source.solar*std::abs(std::cos(theta+source.angle+source.normal))*light*source.health;
                if(source.rtg_part)generation+=rtg_electrical_power(*source.rtg_part,source.rtg_definition,mid);
                else generation+=source.reactor;
            }
            const double net=distant?generation-load:generation-base-load;
            energy=std::min(capacity,energy+net*h/3600);
            minimum=std::min(minimum,energy);
            t+=h;
        }
    }
    const double shortfall=std::max(0.,std::min(20.,capacity*.01)-minimum);
    Json result={{"minimumWh",minimum},{"endWh",energy},{"shortfallWh",shortfall},{"adequate",shortfall<=0}};
    if(distant)result["approximate"]=true;
    return result;
}

Json distant_maneuver_preview(Simulation& sim,Ship& ship,bool detailed){
    auto& plan=maneuver_plan(ship);double last=ship.state.t;for(const auto& n:plan["nodes"])if(pending(n))last=std::max(last,number(n,"time"));
    // Periodic HUD refresh uses saved node anchors. The shared async lunar
    // forecast supplies its map. Recompute full physics only for explicit
    // execution/planning checks, so a long transfer cannot stall every frame.
    Json forecast=detailed?lunar_navigation_forecast(lunar_request_for(&ship),std::min(1209600.,std::max(604800.,last-ship.state.t+86400)),640):Json(nullptr);
    Json points=Json::array(),display=Json::array(),info=Json::array(),impacts=Json::array();double total=0;bool unsafe=false;
    if(detailed){for(const auto& segment:forecast["segments"]){auto ref=text(segment,"body","earth");for(auto p:segment["points"]){p["stage"]=segment["stage"];p["planned"]=segment["planned"];points.push_back(p);auto past=body(ref,number(p,"t")),now=body(ref,sim.time);p["x"]=number(p,"x")+now.x-past.x;p["y"]=number(p,"y")+now.y-past.y;display.push_back(p);}}
        for(const auto& e:forecast["events"])if(text(e,"kind")=="impact"){unsafe=true;impacts.push_back(e["state"]);}
        for(const auto& p:points)for(auto ref:{"earth","moon"}){auto b=body(ref,number(p,"t"));if(std::hypot(number(p,"x")-b.x,number(p,"y")-b.y)-b.r<(ref==std::string("earth")?150:10))unsafe=true;}
    }else points.push_back(state_to_json(ship.state));
    Json finalOrbit=nullptr;
    for(const auto& node:plan["nodes"])if(pending(node)){
        State before=node.contains("anchor")?at_anchor(node,number(node,"time")):ship.state,after=before;bool reachable=node.contains("anchor")&&number(node,"time")>=ship.state.t-1&&number(node,"time")<=ship.state.t+604800;
        bool applied=false;if(detailed)for(const auto& burn:forecast["appliedBurns"])if(burn["id"]==node["id"]){before=state_from_json(burn["before"]);after=state_from_json(burn["after"]);applied=true;break;}
        auto vector=vector_for(node,before),remaining=vector-Vec2d{number(node,"deliveredX"),number(node,"deliveredY")};double dv=committed(node)?remaining.length():0;total+=dv;
        if(!applied&&committed(node)){after.vx+=remaining.x/1000;after.vy+=remaining.y/1000;}
        if(detailed)reachable=committed(node)?applied:reachable&&number(forecast["endState"],"t")>=number(node,"time")-1;
        auto el=orbital_elements(after,primary_body(after));auto burnDuration=duration(sim,ship,dv);bool perigUnsafe=committed(node)&&number(el,"rp")-body(primary_body(after),after.t).r<(primary_body(after)=="earth"?150:10);
        Json one={{"id",node["id"]},{"time",node["time"]},{"point",state_to_json(before)},{"before",state_to_json(before)},{"after",state_to_json(after)},{"site",state_to_json(node.contains("anchor")?at_anchor(node,ship.state.t):before)},{"axes",maneuver_axes(before)},{"vector",json_point(vector)},{"remaining",json_point(remaining)},{"dv",dv},{"committed",committed(node)},{"reachable",reachable},{"dangerous",false},{"periapsisUnsafe",perigUnsafe},{"fuelKg",burnDuration["fuelKg"]},{"seconds",burnDuration["seconds"]}};
        if(node.contains("lunarAction"))one["lunarAction"]=node["lunarAction"];info.push_back(one);if(committed(node))finalOrbit=el;if(!detailed){auto p=state_to_json(before);p["stage"]=info.size()-1;p["planned"]=info.size()>1;points.push_back(p);}
    }
    if(!finalOrbit.is_null()){auto ref=text(finalOrbit,"body","earth");unsafe=unsafe||number(finalOrbit,"rp")-body(ref,last).r<(ref=="earth"?150:10);}
    if(!info.empty())info.back()["dangerous"]=unsafe;
    // The finite-thrust executor remains unchanged. This continuity estimate is
    // sampled independently of trajectory integration, with <=2048 intervals.
    Json power=nullptr;
    if(detailed&&!flag(sim.settings,"infiniteElectricity"))
        power=maneuver_power_forecast(sim,ship,plan,info,points,last+300,true);
    // A later node can fall in the lunar forecast window even for a purely
    // geocentric plan. Keep a complete map while the worker checks encounters.
    ManeuverMap map(ship.state,info,sim.time);
    if(!detailed){display=std::move(map.points);impacts=std::move(map.impacts);}
    auto d=duration(sim,ship,total);return {{"points",points},{"displayPoints",display},{"displaySegments",std::move(map.segments)},{"impacts",impacts},{"nodes",info},{"totalDv",total},{"availableDv",sim.remaining_dv(ship)},{"unsafe",unsafe},{"closest",nullptr},{"fuelKg",d["fuelKg"]},{"seconds",d["seconds"]},{"end",detailed?number(forecast["endState"],"t"):last},{"power",power},{"longTransfer",true},{"forecastIncomplete",detailed&&flag(forecast,"incomplete")}};
}
Json analytic_maneuver_preview(Simulation& sim,Ship& ship){
    auto& plan=maneuver_plan(ship);
    Json points=Json::array(),info=Json::array();
    double total=0;bool unsafe=false;
    State cur=ship.state;
    auto start_pt=state_to_json(cur);start_pt["stage"]=0;start_pt["planned"]=false;points.push_back(start_pt);
    int stage=0;
    double last_time=ship.state.t;
    for(const auto& node:plan["nodes"]){
        if(!pending(node))continue;
        const double node_t=number(node,"time");
        const bool reachable=node_t>=ship.state.t-1&&node_t<=ship.state.t+2e9;
        State before=cur;
        if(reachable&&node_t>=cur.t-1e-6){
            before=planned_coast_state_at(cur,std::max(cur.t,node_t));
        }else if(node.contains("anchor")){
            before=at_anchor(node,node_t);
        }
        auto vector=vector_for(node,before);
        auto remaining=vector-Vec2d{number(node,"deliveredX"),number(node,"deliveredY")};
        const bool is_committed=committed(node);
        const double dv=is_committed?remaining.length():0;
        State after=before;
        if(is_committed&&reachable){
            after.vx+=remaining.x/1000.;
            after.vy+=remaining.y/1000.;
        }
        total+=dv;
        const auto after_ref=primary_body(after);
        const auto after_el=orbital_elements(after,after_ref);
        const bool peri_unsafe=is_committed&&number(after_el,"rp")-body(after_ref,after.t).r<unsafe_altitude(after_ref);
        const auto burn_dur=duration(sim,ship,dv);
        State site_state=before;
        {
            const auto site_ref=node.contains("anchor")?text(node["anchor"],"body",primary_body(before)):primary_body(before);
            const auto at_b=body(site_ref,before.t),now_b=body(site_ref,sim.time);
            site_state.x=before.x+now_b.x-at_b.x;
            site_state.y=before.y+now_b.y-at_b.y;
            site_state.t=sim.time;
        }
        Json one={
            {"id",node["id"]},{"time",node["time"]},
            {"point",state_to_json(before)},{"before",state_to_json(before)},{"after",state_to_json(after)},
            {"site",state_to_json(site_state)},{"axes",maneuver_axes(before)},
            {"vector",json_point(vector)},{"remaining",json_point(remaining)},
            {"dv",dv},{"committed",is_committed},{"reachable",reachable},
            {"dangerous",false},{"periapsisUnsafe",peri_unsafe},
            {"fuelKg",burn_dur["fuelKg"]},{"seconds",burn_dur["seconds"]}
        };
        info.push_back(one);
        auto p=state_to_json(before);p["stage"]=stage;p["planned"]=stage>0;points.push_back(p);
        if(reachable&&is_committed){
            cur=after;
            ++stage;
        }else if(reachable){
            cur=before;
        }
        last_time=std::max(last_time,node_t);
    }
    ManeuverMap map(ship.state,info,sim.time);
    unsafe=unsafe||(map.stopped&&map.stage>0);
    if(!info.empty()&&flag(info.back(),"committed")&&flag(info.back(),"reachable")){
        unsafe=unsafe||flag(info.back(),"periapsisUnsafe");
        info.back()["dangerous"]=unsafe;
    }
    Json power=nullptr;
    if(!info.empty()&&!flag(sim.settings,"infiniteElectricity")){
        double energy=number(ship.stats,"energyWh"),capacity=number(ship.stats,"capacityWh");
        double base=number(ship.runtime,"basePowerW")+number(ship.runtime,"externalPowerW");
        double steady_gen=0.;
        for(const auto& p:ship.parts)if(live(p)&&flag(p,"enabled",true)&&!flag(p,"electronicsFailed")){
            const auto& def=sim.catalog->definition(p);
            const double health=std::clamp(number(p,"health",number(def,"hp"))/std::max(1.,number(def,"hp")),0.,1.);
            if(number(def,"peakPowerW")>0)steady_gen+=number(def,"peakPowerW")*number(def,"deployment",1)*0.6*health;
            const auto kind=text(def,"generatorKind");
            if(kind=="rtg")steady_gen+=rtg_electrical_power(p,def,ship.state.t);
            if(kind=="fission")steady_gen+=number(def,"ratedGenerationW")*number(p,"generatorLevel",1)*health;
        }
        auto drive=sim.drive(ship);
        double minimum=energy;
        for(const auto& n:info)if(flag(n,"committed")&&flag(n,"reachable")){
            const double sec=std::min(number(n,"seconds"),86400.);
            const double draw=std::max(0.,base+number(drive,"powerW")+60.-steady_gen)*sec/3600.;
            minimum=std::min(minimum,energy-draw);
        }
        const double reserve=std::min(20.,capacity*.01);
        const double shortfall=std::max(0.,reserve-minimum);
        power={{"minimumWh",minimum},{"endWh",energy},{"shortfallWh",shortfall},{"adequate",shortfall<=0},{"approximate",true}};
    }
    auto d=duration(sim,ship,total);
    return {{"points",points},{"displayPoints",std::move(map.points)},{"displaySegments",std::move(map.segments)},{"impacts",std::move(map.impacts)},{"nodes",info},{"totalDv",total},{"availableDv",sim.remaining_dv(ship)},{"unsafe",unsafe},{"closest",nullptr},{"fuelKg",d["fuelKg"]},{"seconds",d["seconds"]},{"end",last_time},{"power",power},{"longTransfer",false},{"solarPreview",true}};
}
}
Json maneuver_add_node(Simulation& sim,double time,const std::string& parent){auto& s=own(sim);roll(sim,s);auto& plan=maneuver_plan(s);require(!flag(plan,"active")&&!sim.executing,"请先停止自动执行再编辑节点。");Json* last=nullptr;for(auto& n:plan["nodes"])if(pending(n))last=&n;if(!parent.empty())require(last&&text(*last,"id")==parent,"每段轨道只能有一个节点，请选择最后节点的预计轨道。");if(last)require(time>number(*last,"time")+1&&committed(*last)&&std::hypot(number(*last,"prograde"),number(*last,"radial"))>=.01,"请先调整上一节点，再添加后续节点。");require(std::isfinite(time)&&time>=s.state.t+1&&time<=s.state.t+2e9,"节点超出预测时间范围。");require(plan["nodes"].size()<12,"最多规划12个机动节点。");int next=1;std::set<std::string> ids;for(auto& n:plan["nodes"])ids.insert(text(n,"id"));while(ids.count("n"+std::to_string(next)))++next;Json node={{"id","n"+std::to_string(next)},{"time",time},{"prograde",0},{"radial",0},{"deliveredX",0},{"deliveredY",0},{"state","pending"},{"committed",false}};plan["nodes"].push_back(node);plan["manual"]=true;prepare(sim,s);plan["selectedId"]=node["id"];plan["status"]="临时选址 · 拖动拉杆规划；点击空白处取消";sync_nodes(sim,s);return plan["nodes"].back();}
bool maneuver_node_editable(const Simulation& sim,const std::string& id){
    const auto* ship=sim.player();
    if(!ship||id.empty())return false;
    const auto plan=ship->runtime.find("maneuverPlan");
    if(plan==ship->runtime.end()||!plan->contains("nodes"))return false;
    const bool active=flag(*plan,"active");
    if(active!=sim.executing||(active&&!flag(*plan,"manual")))return false;
    bool past_current=false;
    for(const auto& node:plan->at("nodes")){
        if(text(node,"id")==id){
            if(!active)return text(node,"state")!="done";
            return past_current&&text(node,"state","pending")=="pending"&&number(node,"time")>ship->state.t;
        }
        // Use the same first outstanding committed node as the autopilot.
        // The lock advances as soon as that node completes, even mid-drag.
        if(pending(node)&&committed(node))past_current=true;
    }
    return false;
}

Json maneuver_edit_node(Simulation& sim,const std::string& id,const Json& values){
    auto& s=own(sim);
    auto& plan=maneuver_plan(s);
    const bool active=flag(plan,"active");
    require(maneuver_node_editable(sim,id),active?"AI 正在执行当前节点，只能调整后续节点。":"该节点不可修改。");
    // During guidance only the controller rolls the current burn window.
    if(!active)roll(sim,s);
    Json next=plan;
    auto& nodes=next["nodes"];
    size_t index=0;
    while(index<nodes.size()&&text(nodes[index],"id")!=id)++index;
    require(index<nodes.size(),"该节点不可修改。");
    auto& node=nodes[index];
    const double old_time=number(node,"time");
    for(auto k:{"time","prograde","radial"})if(values.contains(k)){
        require(values[k].is_number(),"节点参数须为数字。");
        node[k]=values[k];
    }
    const double time=finite(node,"time",-1,0,1e11);
    finite(node,"prograde",0,-50000,50000);
    finite(node,"radial",0,-50000,50000);
    const bool moving=time!=old_time;
    if(moving)require(time>=s.state.t+1&&time<=s.state.t+2e9,"节点时间超出有效预测范围。");
    for(size_t i=0;i<nodes.size();++i)if(i!=index&&pending(nodes[i]))
        require(i<index?time>number(nodes[i],"time")+1:time<number(nodes[i],"time")-1,"节点不能跨过相邻节点。");
    const bool was=committed(plan["nodes"][index]);
    node["state"]="pending";
    node["deliveredX"]=node["deliveredY"]=0;
    node["committed"]=was||std::hypot(number(node,"prograde"),number(node,"radial"))>=.01;
    node.erase("vector");
    if(moving)node.erase("anchor");
    for(size_t i=index+1;i<nodes.size();++i)if(pending(nodes[i])){
        auto& later=nodes[i];
        later.erase("vector");later.erase("anchor");
        later["state"]="pending";later["deliveredX"]=later["deliveredY"]=0;
    }
    if(!active){
        for(auto k:{"targetKey","corrected","objective","arrivalTime"})next.erase(k);
        next.erase("alignId");next["manual"]=true;
        next["status"]=flag(node,"committed")?"机动已规划 · 点击空白处收起":"临时选址 · 拖动拉杆规划";
    }
    // Rebuild only derived future data. A failed propagation must not replace
    // the live plan, its target, or the impulse already delivered by the ship.
    plan.swap(next);
    try{prepare(sim,s);}
    catch(...){plan.swap(next);throw;}
    sync_nodes(sim,s);
    return plan["nodes"][index];
}

void maneuver_commit_future_vectors(Simulation& sim,const Json& burn){
    if(!sim.executing||!burn.contains("sites"))return;
    auto& ship=own(sim);
    auto& plan=maneuver_plan(ship);
    if(!flag(plan,"active")||!flag(plan,"manual"))return;
    // execute() freezes the burn vector in inertial space. Editing a later
    // leg invalidates that vector. Freeze it again using the finite-burn site
    // once the exact forecast is ready, never from the intermediate overlay.
    const auto& sites=burn.at("sites");
    bool changed=false;
    for(auto& node:plan["nodes"]){
        if(node.contains("vector")||!committed(node))continue;
        const auto id=text(node,"id");
        const auto site=sites.find(id);
        if(site==sites.end()||!site->contains("vector")||!maneuver_node_editable(sim,id))continue;
        node["vector"]=site->at("vector");
        changed=true;
    }
    if(changed)sync_nodes(sim,ship);
}
void maneuver_delete_node(Simulation& sim,const std::string& id){auto& s=own(sim);auto& plan=maneuver_plan(s);require(!flag(plan,"active")&&!sim.executing,"请先停止自动执行。");Json removed;for(const auto& n:plan["nodes"])if(text(n,"id")==id)removed=n;if(removed.is_null())return;Json keep=Json::array();for(const auto& n:plan["nodes"])if(text(n,"id")!=id&&(text(removed,"state")=="done"||text(n,"state")=="done"||number(n,"time")<number(removed,"time")))keep.push_back(n);plan.erase("alignId");plan["nodes"]=keep;plan["selectedId"]=keep.empty()?Json(nullptr):keep.back()["id"];for(auto k:{"targetKey","corrected","objective","arrivalTime"})plan.erase(k);plan["status"]="已删除节点及其后续规划";sync_nodes(sim,s);}
static void append_display_map(const Simulation& sim,const Ship& ship,Json& result){
    ManeuverMap map(ship.state,result["nodes"],sim.time);
    result["displayPoints"]=std::move(map.points);
    result["impacts"]=std::move(map.impacts);
    if((map.stage>0||map.stopped)&&!flag(result,"finiteThrust")){
        // Keep the integrated coast and intermediate maneuvers. Replace only
        // the last stage, starting at its exact post-impulse state.
        result["numericalBeforeStage"]=map.stage;
        result["displaySegments"]=std::move(map.segments);
    }
}

static Json preview_for(Simulation& sim,Ship& ship,bool force,bool hud=false){const auto& selected=ship.id==sim.player_id?sim.target_id:ship.target_id;roll(sim,ship);auto& plan=maneuver_plan(ship);struct Cache{std::string key;Json preview;State source;};static thread_local std::map<const Simulation*,Cache> cache;std::string key=std::to_string(std::floor(ship.state.t*2))+plan.dump()+ship.id+std::to_string(number(ship.stats,"massKg"))+selected;auto found=cache.find(&sim);if(!hud&&!force&&found!=cache.end()&&found->second.key==key&&(found->second.source.t!=ship.state.t||state_to_json(found->second.source)==state_to_json(ship.state)))return found->second.preview;
    const auto primary=primary_body(ship.state);
    const bool in_earth_moon=primary=="earth"||primary=="moon";
    auto ship_el=orbital_elements(ship.state,primary);
    const double ship_period=number(ship_el,"period",7200.);
    bool lunar_distant=false,beyond_lunar_window=false;
    for(const auto& n:plan["nodes"])if(pending(n)){
        const double nt=number(n,"time");
        if(in_earth_moon&&(!text(n,"lunarAction").empty()||(n.contains("anchor")&&text(n["anchor"],"body")=="moon"&&primary!="moon")||(nt>ship.state.t+172800&&nt<=ship.state.t+604800)))lunar_distant=true;
        if(nt>ship.state.t+604800)beyond_lunar_window=true;
    }
    if(!in_earth_moon||beyond_lunar_window||(!lunar_distant&&std::isfinite(ship_period)&&ship_period>172800)){
        auto result=analytic_maneuver_preview(sim,ship);sync_nodes(sim,ship);if(hud)return result;if(cache.size()>32)cache.clear();cache[&sim]={key,result,ship.state};return result;
    }
    if(lunar_distant){auto result=distant_maneuver_preview(sim,ship,force);sync_nodes(sim,ship);if(hud)return result;if(cache.size()>32)cache.clear();cache[&sim]={key,result,ship.state};return result;}
    Json all=Json::array(),future=Json::array();for(const auto& n:plan["nodes"])if(pending(n)){all.push_back(n);if(number(n,"time")>=ship.state.t-1e-7||text(n,"state")=="executing")future.push_back(n);}auto el=orbital_elements(ship.state,primary_body(ship.state));double period=number(el,"period",7200);if(!std::isfinite(period))period=7200;double last=future.empty()?ship.state.t:number(future.back(),"time"),end=std::min(ship.state.t+172800,std::max(ship.state.t+std::min(period*1.2,43200.),last+std::min(period,21600.))),dt=std::max(5.,(end-ship.state.t)/400),total=0;State s=ship.state;auto target=navigation_target_state(sim,selected,ship.id);State ts{};bool hasTarget=!target.is_null();if(hasTarget)ts=state_from_json(target["state"]);Json points=Json::array(),info=Json::array(),closest=nullptr;bool unsafe=false;size_t index=0;int stage=0;
    auto append=[&](){auto p=state_to_json(s);p["stage"]=stage;p["planned"]=stage>0;points.push_back(p);};
    // The vehicle is immutable through this forecast. Reuse its propulsion
    // and attitude-control data for the nodes and the budget total.
    const auto node_drive=sim.drive(ship),node_rcs=authority(sim,ship);
    auto nodeInfo=[&](const Json& node,State before,State after,bool reachable){auto vector=vector_for(node,before),remaining=vector-Vec2d{number(node,"deliveredX"),number(node,"deliveredY")};double dv=committed(node)?remaining.length():0;auto ref=primary_body(after);auto orbit=orbital_elements(after,ref);bool dangerous=committed(node)&&number(orbit,"rp")-body(ref,after.t).r<(ref=="earth"?150:10);auto d=duration(ship,dv,node_drive,node_rcs);return Json{{"id",node["id"]},{"time",node["time"]},{"point",state_to_json(before)},{"before",state_to_json(before)},{"after",state_to_json(after)},{"site",state_to_json(at_anchor(node,ship.state.t))},{"axes",maneuver_axes(at_anchor(node,number(node,"time")))},{"vector",json_point(vector)},{"remaining",json_point(remaining)},{"dv",dv},{"committed",committed(node)},{"reachable",reachable},{"dangerous",dangerous},{"fuelKg",d["fuelKg"]},{"seconds",d["seconds"]}};};
    auto observe=[&](){for(auto ref:{"earth","moon"}){auto b=body(ref,s.t);if((position(s)-Vec2d{b.x,b.y}).length()-b.r<(ref==std::string("earth")?150:10))unsafe=true;}if(hasTarget&&!future.empty()&&s.t>=number(future.back(),"time")){double distance=(position(s)-position(ts)).length();if(closest.is_null()||distance<number(closest,"distanceKm"))closest={{"distanceKm",distance},{"time",s.t},{"own",state_to_json(s)},{"target",state_to_json(ts)},{"speedMS",(velocity(s)-velocity(ts)).length()*1000}};}};
    append();while(s.t<end-1e-7){if(index<future.size()&&number(future[index],"time")<=s.t+1e-7){const auto& n=future[index];State before=s;if(committed(n)){auto v=vector_for(n,s)-Vec2d{number(n,"deliveredX"),number(n,"deliveredY")};s.vx+=v.x/1000;s.vy+=v.y/1000;++stage;}auto one=nodeInfo(n,before,s,true);total+=number(one,"dv");one["periapsisUnsafe"]=one["dangerous"];one["dangerous"]=false;info.push_back(one);++index;append();observe();continue;}double h=std::min({dt,end-s.t,30.,index<future.size()?std::max(0.,number(future[index],"time")-s.t):INF});if(h<1e-8)break;s=rk4(s,h);if(hasTarget)ts=rk4(ts,h);if(s.t-number(points.back(),"t")>=dt-.0001||index<future.size()&&std::abs(s.t-number(future[index],"time"))<1e-6)append();observe();}
    for(const auto& node:all){bool present=false;for(const auto& one:info)if(one["id"]==node["id"])present=true;if(!present){State at=at_anchor(node,number(node,"time"));info.push_back(nodeInfo(node,at,at,false));}}
    // Only the final orbit is flown indefinitely. An intermediate conic may have
    // a low periapsis which a subsequent burn prevents us from ever reaching.
    if(!info.empty()&&flag(info.back(),"committed")&&flag(info.back(),"reachable"))unsafe=unsafe||flag(info.back(),"periapsisUnsafe");
    std::sort(info.begin(),info.end(),[](const Json& a,const Json& b){return number(a,"time")<number(b,"time");});auto d=duration(ship,total,node_drive,node_rcs);Json result={{"points",points},{"nodes",info},{"totalDv",total},{"availableDv",sim.remaining_dv(ship)},{"unsafe",unsafe},{"closest",closest},{"fuelKg",d["fuelKg"]},{"seconds",d["seconds"]},{"end",end}};
    if(text(plan,"objective")=="fastest"&&number(plan,"arrivalTime")>ship.state.t){Json committedNodes=Json::array();for(const auto& n:future)if(committed(n))committedNodes.push_back(n);if(!committedNodes.empty()){auto& first=committedNodes[0];auto& last=committedNodes.back();Vec2d v1=committedNodes.size()>1?vector_for(first,at_anchor(first,number(first,"time")))-Vec2d{number(first,"deliveredX"),number(first,"deliveredY")}:Vec2d{},v2=vector_for(last,at_anchor(last,number(last,"time")))-Vec2d{number(last,"deliveredX"),number(last,"deliveredY")};double burn1=number(duration(sim,ship,v1.length()),"seconds"),departure=committedNodes.size()>1?(text(first,"state")=="executing"?ship.state.t+burn1/2:number(first,"time")):ship.state.t;auto finite=finite_preview(sim,ship,departure,std::max(number(plan,"arrivalTime"),ship.state.t+burn1+number(duration(sim,ship,v2.length()),"seconds")),v1,v2);if(!finite.is_null()){result["finiteThrust"]=true;result["points"]=finite["points"];result["unsafe"]=finite["unsafe"];if(committedNodes.size()==1)for(auto& p:result["points"])if(number(p,"stage")<2){p["stage"]=1;p["planned"]=true;}for(auto& n:result["nodes"]){if(committedNodes.size()>1&&n["id"]==first["id"]){n["point"]=finite["middle1"];n["seconds"]=finite["d1"];n["dangerous"]=false;}if(n["id"]==last["id"]){n["point"]=finite["middle2"];n["seconds"]=finite["d2"];n["dangerous"]=false;}}if(hasTarget){auto endpoint=state_from_json(finite["end"]),goal=navigation_state_at(state_from_json(target["state"]),endpoint.t);result["closest"]={{"distanceKm",(position(endpoint)-position(goal)).length()},{"time",endpoint.t},{"own",state_to_json(endpoint)},{"target",state_to_json(goal)},{"speedMS",(velocity(endpoint)-velocity(goal)).length()*1000}};}}}}
    if(!result["nodes"].empty())result["nodes"].back()["dangerous"]=flag(result,"unsafe");
    // Integrate battery continuity at coast/burn attitudes; later charging cannot repair a blackout.
    result["power"]=future.empty()||flag(sim.settings,"infiniteElectricity")?Json(nullptr):
        maneuver_power_forecast(sim,ship,plan,result["nodes"],result["points"],number(future.back(),"time")+300,false);
    if(hud)result["deferredMap"]=true;
    else append_display_map(sim,ship,result);
    sync_nodes(sim,ship);if(hud)return result;if(cache.size()>32)cache.clear();cache[&sim]={key,result,ship.state};return result;
}
static void append_cutoff_coast(Json& leg,State coast){
    auto reference=primary_body(coast);
    while(true){
        auto patch=planned_map_coast(coast,reference,INF);
        leg["coast"].push_back({{"start",state_to_json(coast)},{"endTime",patch.end.t},
            {"reference",reference},{"stage",leg.at("stage")},{"planned",true}});
        if(patch.path.impacted)leg["impact"]=state_to_json(patch.end);
        if(!patch.exits_soi)break;
        coast=patch.end;reference=celestial_frame_parent(reference);
    }
}

// Shared finite-burn prediction for map and guidance. Never mutate the
// input plan, simulation state or propellant inventory while forecasting.
Json maneuver_burn_preview(const Simulation& sim,const Ship& ship,const Json& preview){
    Json result={{"legs",Json::array()},{"reason","empty"}};
    if(!preview.contains("nodes")||preview.at("nodes").empty())return result;
    if(flag(preview,"finiteThrust")){
        // Fast transfers already integrate both engines and coast numerically.
        // Separate them at exact sample boundaries, never apply thrust twice.
        result["reason"]="integrated-route";
        auto& legs=result["legs"];
        for(const auto& node:preview.at("nodes")){
            if(!flag(node,"committed")||!flag(node,"reachable")||number(node,"seconds")<=0)continue;
            const double half=number(node,"seconds")*.5,center=number(node.at("point"),"t");
            const double start=center-half,end=center+half;
            const int stage=int(legs.size())+1;
            Json leg={{"id",node.at("id")},{"stage",stage},{"start",start},{"end",end},{"reason","cutoff"},
                      {"coast",Json::array()},{"points",Json::array()}};
            for(const auto& sample:preview.at("points")){
                const double t=number(sample,"t");
                if(t> end+1e-6)break;
                if(t<start-1e-6)continue;
                auto p=sample;p["stage"]=stage;p["planned"]=true;
                leg["points"].push_back(std::move(p));
            }
            if(leg["points"].size()<2)continue;
            if(!legs.empty()){
                auto& prior=legs.back();auto& coast=prior["coastPoints"];coast=Json::array();
                for(const auto& sample:preview.at("points")){
                    const double t=number(sample,"t");
                    if(t>start+1e-6)break;
                    if(t<number(prior,"end")-1e-6)continue;
                    auto p=sample;p["stage"]=stage-1;p["planned"]=true;coast.push_back(std::move(p));
                }
            }
            legs.push_back(std::move(leg));
        }
        if(!legs.empty())append_cutoff_coast(legs.back(),state_from_json(legs.back()["points"].back()));
        return result;
    }
    const auto drive=sim.drive(ship),rcs=authority(sim,ship);
    const double limit=throttle_limit(drive,rcs);
    const double force=number(drive,"netThrustN")*limit,flow=number(drive,"flowKgS")*limit;
    double mass=number(ship.stats,"massKg"),budget=number(preview,"availableDv");
    if(!(force>0&&flow>0&&mass>0&&limit>=.01)){result["reason"]="unpowered";return result;}
    const double exhaust=force/flow;
    State state=ship.state;
    const auto& plan=ship.runtime.at("maneuverPlan");
    const bool authored=!plan.contains("targetKey")&&text(plan,"objective")!="fastest";
    result["sites"]=Json::object();
    double previous_heading=state.theta;
    int stage=0;
    for(const auto& node:preview.at("nodes")){
        if(!flag(node,"reachable"))continue;
        const auto id=text(node,"id");
        const Json* raw=nullptr;
        for(const auto& n:plan.at("nodes"))if(text(n,"id")==id){raw=&n;break;}
        if(!raw)continue;
        const double nominal=maneuver_ignition(plan,*raw,number(node,"seconds"));
        if(!std::isfinite(nominal)||nominal>ship.state.t+2.1e9){result["reason"]="range";break;}
        if(stage&&nominal<state.t-1e-6){result["reason"]="overlap";break;}
        const double start=std::max(nominal,state.t);
        // Do not slide the prediction along the orbit to compensate for a
        // slow turn. Warn instead. Once burning, resume at the live state.
        State site=state;
        if(start>state.t){
            site=planned_coast_state_at(state,start);
            if(!stage&&node.contains("before")&&std::abs(number(node.at("before"),"t")-start)<1e-6)
                site=state_from_json(node.at("before"));
        }
        if(stage){
            const auto& prior=result["legs"].back();
            if(prior.contains("impact")&&number(prior.at("impact"),"t")<=start){result["reason"]="impact";break;}
        }
        const auto vector=authored?vector_for(*raw,site):point(node.at("vector"));
        const auto remaining=vector-Vec2d{number(*raw,"deliveredX"),number(*raw,"deliveredY")};
        const double requested=remaining.length();
        result["sites"][id]={{"before",state_to_json(site)},{"axes",maneuver_axes(site)},
            {"vector",json_point(vector)},{"remaining",json_point(remaining)},{"dv",requested}};
        if(!flag(node,"committed")||!(requested>=.01))continue;
        if(!(budget>0)){result["reason"]="fuel";break;}
        const double dv=std::min(requested,budget);
        const auto direction=remaining/requested;
        const double heading=std::atan2(direction.y,direction.x)-std::atan2(number(drive,"fy"),number(drive,"fx"));
        const double seconds=-mass*std::expm1(-dv/exhaust)/flow;
        const double angle=wrap_angle(heading-previous_heading);
        const double align=std::abs(angle)<.02&&std::abs(ship.state.omega)<.008?0.:turn_time(ship,angle,rcs);
        const bool late=text(*raw,"state")!="executing"&&start<state.t+align;
        if(!std::isfinite(start+seconds)||seconds<=0||start+seconds>ship.state.t+2.1e9){result["reason"]="range";break;}
        // End the preceding coast at this ignition. No straight connector
        // between different burns, including when a patch changes primary.
        if(stage){
            auto& prior=result["legs"].back();
            prior.erase("impact");
            auto& arcs=prior["coast"];
            while(!arcs.empty()&&number(arcs.back()["start"],"t")>=start)arcs.erase(arcs.end()-1);
            if(!arcs.empty()&&number(arcs.back(),"endTime")>start)arcs.back()["endTime"]=start;
        }
        state=site;
        ++stage;
        Json leg={{"id",node.at("id")},{"stage",stage},{"start",start},{"nominal",nominal},
            {"dv",dv},{"late",late},{"alignSeconds",align},{"points",Json::array()},{"coast",Json::array()}};
        auto append=[&](){
            auto p=state_to_json(state);p["stage"]=stage;p["planned"]=true;
            leg["points"].push_back(std::move(p));
        };
        append();
        const double end=start+seconds,initial=mass;
        const auto thrust=[&](double t){return direction*(force/(1000.*std::max(1.,initial-flow*(t-start))));};
        const double acceleration_limit=thrust(end).length();
        ShapeForecast shapes(primary_body(state),0.,INF,acceleration_limit);
        // Limit the physical step as well as the number of samples. Hermite
        // refinement in the chosen map frame handles subpixel drawing.
        const int steps=std::clamp(int(std::ceil(seconds/10.)),12,512);
        bool impact=false;
        for(int i=1;i<=steps;++i){
            const double h=(i==steps?end:start+seconds*i/steps)-state.t;
            const auto at=[&](double t){return rk4_thrust(state,t-state.t,thrust);};
            auto next=rk4_thrust(state,h,thrust);
            const auto reference=primary_body(next);
            const double contact=shapes.first_impact(state,next,at);
            if(celestial_surface_gap(reference,next)<=0){
                double lo=0,hi=h;
                for(int k=0;k<28;++k){
                    double mid=(lo+hi)*.5;
                    const auto sample=rk4_thrust(state,mid,thrust);
                    if(celestial_surface_gap(primary_body(sample),sample)>0)lo=mid;else hi=mid;
                }
                next=rk4_thrust(state,hi,thrust);impact=true;
            }
            if(contact<=next.t){next=at(contact);impact=true;}
            if(!impact&&reference!=shapes.reference())shapes=ShapeForecast(reference,0.,INF,acceleration_limit);
            state=next;append();
            if(impact)break;
        }
        mass-=flow*(state.t-start);budget-=dv;previous_heading=heading;
        leg["end"]=state.t;leg["fuelKg"]=flow*(state.t-start);
        leg["reason"]=impact?"impact":dv<requested?"fuel":"cutoff";
        if(impact)leg["impact"]=state_to_json(state);
        if(!impact)append_cutoff_coast(leg,state);
        result["legs"].push_back(std::move(leg));
        auto& last=result["legs"].back();
        result["reason"]=last["reason"];
        // The coast still exists after fuel exhaustion. Resolve a following
        // marker on that coast, without scheduling any unavailable thrust.
        if(impact)break;
    }
    return result;
}

void apply_maneuver_sites(Json& preview,const Json& prediction){
    if(!prediction.contains("sites"))return;
    const auto& sites=prediction.at("sites");
    for(auto& node:preview["nodes"]){
        const auto found=sites.find(text(node,"id"));
        if(found==sites.end())continue;
        node.update(*found);
        node["point"]=node.at("before");
    }
}

Json maneuver_preview(Simulation& sim,bool force){return preview_for(sim,own(sim),force);}
ManeuverForecast maneuver_hud_forecast(Simulation& sim,bool force){
    auto& ship=own(sim);
    auto data=preview_for(sim,ship,force,true);
    auto burn=maneuver_burn_preview(sim,ship,data);
    apply_maneuver_sites(data,burn);
    const bool deferred=data.erase("deferredMap")!=0;
    if(burn.contains("legs")&&!burn.at("legs").empty()){
        // Numerical samples are already integrated into the powered route.
        // Keep only one geometry source for both rendering and hit-testing.
        data.erase("points");data.erase("displayPoints");data.erase("displaySegments");
        data["powered"]=true;
        data["impacts"]=Json::array();
        for(const auto& leg:burn.at("legs")){
            data["cutoffTime"]=leg.at("end");
            if(leg.contains("impact"))data["impacts"].push_back(leg.at("impact"));
        }
    }else if(deferred)append_display_map(sim,ship,data);
    return {std::move(data),std::move(burn)};
}

static void stop_ship_plan(Simulation& sim,Ship& ship,const std::string& reason){auto& plan=maneuver_plan(ship);plan["active"]=false;plan.erase("alignId");plan["status"]=reason;if(ship.id==sim.player_id){sim.executing=false;sim.engine_latched=false;sim.input_turn=sim.input_axial=sim.input_lateral=0;}ship.hold_angle=ship.state.theta;ship.runtime["commandThrottle"]=0;ship.runtime["lastEngineJets"]=Json::array();ship.runtime["lastRcsJets"]=Json::array();sync_nodes(sim,ship);}
void maneuver_stop(Simulation& sim,const std::string& reason){stop_ship_plan(sim,own(sim),reason);}
void maneuver_execute(Simulation& sim){auto& ship=own(sim);require(sim.controllable(ship),"当前飞船无法操控。");auto forecast=maneuver_preview(sim,true);auto& plan=maneuver_plan(ship);
    auto prediction=maneuver_burn_preview(sim,ship,forecast);
    apply_maneuver_sites(forecast,prediction);
    require(text(prediction,"reason")!="overlap","节点位于上一次燃烧期间，请移至关机之后。");
    Json burns=Json::array();for(const auto& n:forecast["nodes"])if(flag(n,"committed"))burns.push_back(n);require(!burns.empty(),"临时选址尚未规划，请先拖动机动拉杆。");for(const auto& n:burns)require(flag(n,"reachable"),"当前预测范围内无法到达节点，请更新转移计划。");require(!flag(forecast,"unsafe"),"预览轨道进入大气或月面安全区。");require(number(forecast,"totalDv")<=number(forecast,"availableDv")*.98,"计划Δv超过可用预算。");auto drive=sim.drive(ship),a=authority(sim,ship);require(number(drive,"netThrustN")>0&&number(a,"positive")>0&&number(a,"negative")>0,"节点执行需要主发动机和双向RCS。");require(throttle_limit(drive,a)>=.01,"推力偏心过大，RCS无法稳定点火。");if(!forecast["power"].is_null())require(flag(forecast["power"],"adequate"),"预计供电续航不足，节点已保留。");for(size_t i=1;i<burns.size();++i){auto before=point(burns[i-1]["vector"]),after=point(burns[i]["vector"]);double turn=text(plan,"objective")=="fastest"?turn_time(ship,std::atan2(after.y,after.x)-std::atan2(before.y,before.x),a):15;require(maneuver_ignition(plan,burns[i],number(burns[i],"seconds"))>=maneuver_ignition(plan,burns[i-1],number(burns[i-1],"seconds"))+number(burns[i-1],"seconds")+turn,"节点点火时段重叠。");}Json keep=Json::array();for(auto n:plan["nodes"])if(committed(n)||text(n,"state")=="done"){for(const auto& b:burns)if(b["id"]==n["id"])n["vector"]=b["vector"];keep.push_back(n);}plan["nodes"]=keep;plan.erase("alignId");plan["active"]=true;plan["manual"]=true;plan["status"]="等待机动节点";cancel_rendezvous(sim,ship.id,"改用机动节点");sim.mode="hold";sim.engine_latched=false;sim.executing=true;sim.input_turn=sim.input_axial=sim.input_lateral=0;sync_nodes(sim,ship);}
void maneuver_manual_align(Simulation& sim,const std::string& id,bool reverse){
    auto& ship=own(sim);auto& plan=maneuver_plan(ship);
    require(!sim.executing&&!flag(plan,"active"),"请先中止 AI 机动。");
    auto preview=maneuver_preview(sim,true);Json info;
    apply_maneuver_sites(preview,maneuver_burn_preview(sim,ship,preview));
    for(const auto& n:preview["nodes"])if(text(n,"id")==id)info=n;
    require(!info.is_null()&&flag(info,"committed")&&flag(info,"reachable"),"节点尚未规划或无法到达。");
    auto v=point(info["remaining"]);
    require(v.length()>=.01,"请先拖动拉杆设置机动方向。");
    const auto drive=sim.drive(ship);
    const double offset=(reverse?PI:0.)-std::atan2(number(drive,"fy"),number(drive,"fx"));
    maneuver_stop(sim,"手动对准 · 主发动机由玩家控制");
    for(auto& n:plan["nodes"])if(text(n,"id")==id)n["vector"]=info["vector"];
    plan["alignId"]=id;plan["alignReverse"]=reverse;plan["alignOffset"]=offset;
    ship.hold_angle=wrap_angle(std::atan2(v.y,v.x)+offset);
    sim.mode="hold";sync_nodes(sim,ship);
}
static void refine_target_maneuver(Simulation& sim,Ship& ship){auto& plan=maneuver_plan(ship);Json brake;for(const auto& n:plan["nodes"])if(text(n,"state")=="pending"){brake=n;break;}if(brake.is_null()||number(brake,"time")-ship.state.t<1200)return;auto target=navigation_target_state(sim,text(plan,"targetKey"),ship.id);require(!target.is_null(),"规划目标已丢失");double departure=ship.state.t+240,arrival=number(brake,"time");State start=navigation_state_at(ship.state,departure),ts=navigation_state_at(state_from_json(target["state"]),arrival);auto axes=maneuver_axes(ts);double approach=std::max(.2,(number(ship.stats,"radius")+number(target,"radiusM",1)+80)/1000);Vec2d goal=position(ts)-point(axes["prograde"])*approach,v=velocity(start);State endpoint;bool converged=false;
    for(int i=0;i<12;++i){State candidate=start;candidate.vx=v.x;candidate.vy=v.y;endpoint=navigation_state_at(candidate,arrival);Vec2d error=goal-position(endpoint);if(error.length()<.005){converged=true;break;}double eps=.00001;candidate.vx=v.x+eps;auto x=navigation_state_at(candidate,arrival);candidate.vx=v.x;candidate.vy=v.y+eps;auto y=navigation_state_at(candidate,arrival);double a=(x.x-endpoint.x)/eps,b=(y.x-endpoint.x)/eps,c=(x.y-endpoint.y)/eps,d=(y.y-endpoint.y)/eps,det=a*d-b*c;if(!std::isfinite(det)||std::abs(det)<1e-6)break;v.x+=(d*error.x-b*error.y)/det;v.y+=(a*error.y-c*error.x)/det;}
    require(converged,"无法解出安全的中途修正");Vec2d vector=(v-velocity(start))*1000,arrivalVector=(velocity(ts)-velocity(endpoint))*1000;require(number(duration(sim,ship,vector.length()),"seconds")<=120,"修正点火时长超出窗口");require(plan["nodes"].size()<12,"修正超出12节点上限");Json original=plan["nodes"];std::set<std::string> ids;for(const auto& n:original)ids.insert(text(n,"id"));int id=1;while(ids.count("n"+std::to_string(id)))++id;auto departureAxes=maneuver_axes(start),arrivalAxes=maneuver_axes(endpoint);Json correction={{"id","n"+std::to_string(id)},{"time",departure},{"prograde",vector.dot(point(departureAxes["prograde"]))},{"radial",vector.dot(point(departureAxes["radial"]))},{"vector",json_point(vector)},{"deliveredX",0},{"deliveredY",0},{"state","pending"},{"committed",true},{"anchor",anchor(start)}};brake["vector"]=json_point(arrivalVector);brake["prograde"]=arrivalVector.dot(point(arrivalAxes["prograde"]));brake["radial"]=arrivalVector.dot(point(arrivalAxes["radial"]));brake["anchor"]=anchor(endpoint);Json next=Json::array();for(const auto& n:original)if(n["id"]!=brake["id"])next.push_back(n);next.push_back(correction);next.push_back(brake);std::sort(next.begin(),next.end(),[](const Json& a,const Json& b){return number(a,"time")<number(b,"time");});plan["nodes"]=next;auto preview=preview_for(sim,ship,true);if(flag(preview,"unsafe")||number(preview,"totalDv")>number(preview,"availableDv")*.98){plan["nodes"]=original;sync_nodes(sim,ship);throw std::runtime_error("中途修正超过安全高度/Δv预算");}plan["status"]="已按实际点火结果更新中途修正与到达节点";sync_nodes(sim,ship);
}
namespace {
struct NodeTiming {
    double heading,error,seconds,start,lead;
    bool settled;
};

// Use the same finite-burn timing for the controls and the coast scheduler.
// The looser ignition tolerance still permits active attitude corrections.
// Long integration steps are safe only inside integrate_ship's zero-torque band.
NodeTiming node_timing(const Ship& ship,const Json& plan,const Json& node,Vec2d remaining,
                       const Json& drive,const Json& a){
    const double heading=wrap_angle(std::atan2(remaining.y,remaining.x)-std::atan2(number(drive,"fy"),number(drive,"fx")));
    const double error=std::abs(wrap_angle(heading-ship.state.theta));
    const double seconds=number(duration(ship,remaining.length(),drive,a),"seconds");
    const double torque=std::max(1.,std::min(number(a,"positive"),number(a,"negative")));
    const double lead=std::max(60.,2*std::sqrt(PI*number(ship.stats,"inertiaKgM2")/torque)+seconds/2);
    return {heading,error,seconds,maneuver_ignition(plan,node,seconds),lead,
            error<.001&&std::abs(ship.state.omega)<1e-6};
}
}

double maneuver_coast_seconds(const Simulation& sim,const Ship& ship,const Json& plan,const Json& node){
    if(text(node,"state","pending")!="pending"||flag(ship.runtime,"brake"))return 0.;
    const auto drive=sim.drive(ship),a=authority(sim,ship);
    if(number(drive,"netThrustN")<=0||number(a,"positive")<=0||number(a,"negative")<=0)return 0.;
    const auto remaining=vector_for(node,ship.state)-Vec2d{number(node,"deliveredX"),number(node,"deliveredY")};
    if(remaining.length()<(plan.contains("targetKey")?.02:.2))return 0.;
    const auto timing=node_timing(ship,plan,node,remaining,drive,a);
    if(!std::isfinite(timing.seconds)||!std::isfinite(timing.start))return 0.;
    const double until_start=timing.start-ship.state.t;
    // Before a turn, stop at the alignment window. Once settled we can
    // coast to the actual start, without subtracting another half burn.
    return std::max(0.,until_start-(timing.settled?0.:timing.lead));
}

Json manual_maneuver_control(Simulation& sim,Ship& ship,double){auto& plan=maneuver_plan(ship);if(!flag(plan,"manual")||!flag(plan,"active"))return inactive(ship);roll(sim,ship);Json control={{"active",true},{"heading",ship.hold_angle},{"throttle",0},{"maxStep",20}};if(!flag(plan,"active"))return control;
    std::string selected=ship.id==sim.player_id?sim.target_id:ship.target_id;if(plan.contains("targetKey")&&(navigation_target_state(sim,text(plan,"targetKey"),ship.id).is_null()||text(plan,"targetKey")!=selected)){stop_ship_plan(sim,ship,"目标已丢失或更换 · 自动执行停止");return control;}
    Json* node=nullptr;for(auto& n:plan["nodes"])if(pending(n)&&committed(n)){node=&n;break;}if(!node){std::string target=text(plan,"targetKey");stop_ship_plan(sim,ship,"全部节点已执行");if(!target.empty())try{start_rendezvous(sim,ship.id,target);plan["status"]="节点完成 · 末段减速交汇";}catch(const std::exception& e){plan["status"]=std::string("节点完成 · ")+e.what();}return control;}
    auto drive=sim.drive(ship),a=authority(sim,ship);double acceleration=number(drive,"netThrustN")/std::max(1.,number(ship.stats,"massKg"));if(acceleration<=0||number(a,"positive")<=0||number(a,"negative")<=0||!sim.controllable(ship)){stop_ship_plan(sim,ship,"动力 / RCS / 供电失效 · 执行中止");return control;}
    if(plan.contains("targetKey")&&text(plan,"objective")!="fastest"&&text(*node,"state")=="pending"&&number(*node,"time")-ship.state.t<180){size_t count=0;for(const auto& n:plan["nodes"])if(pending(n))++count;if(count==1&&ship.state.t-number(ship.runtime,"arrivalBrakeUpdateS",-INF)>=1){auto target=navigation_target_state(sim,text(plan,"targetKey"),ship.id);if(!target.is_null()){double time=std::max(number(*node,"time"),ship.state.t);auto at=navigation_state_at(ship.state,time),ts=navigation_state_at(state_from_json(target["state"]),time);auto v=(velocity(ts)-velocity(at))*1000;if(v.length()>sim.remaining_dv(ship)*.98){stop_ship_plan(sim,ship,"到达修正超过剩余Δv · 执行停止");return control;}auto axes=maneuver_axes(at);(*node)["vector"]=json_point(v);(*node)["prograde"]=v.dot(point(axes["prograde"]));(*node)["radial"]=v.dot(point(axes["radial"]));ship.runtime["arrivalBrakeUpdateS"]=ship.state.t;}}}
    Vec2d vector=vector_for(*node,at_anchor(*node,number(*node,"time"))),remaining=vector-Vec2d{number(*node,"deliveredX"),number(*node,"deliveredY")};double dv=remaining.length(),tolerance=plan.contains("targetKey")?.02:.2;if(dv<tolerance){(*node)["state"]="done";if(plan.contains("targetKey")&&!flag(plan,"corrected")){plan["corrected"]=true;try{refine_target_maneuver(sim,ship);}catch(const std::exception& e){stop_ship_plan(sim,ship,std::string("中途修正失败 · ")+e.what());return control;}}plan["status"]="节点完成";sync_nodes(sim,ship);return control;}
    (*node)["vector"]=json_point(vector);
    const auto [heading,error,seconds,start,lead,settled]=node_timing(ship,plan,*node,remaining,drive,a);
    const double until_start=start-ship.state.t;
    // Earlier builds could mark a future node as burning during attitude-only
    // alignment. Keep any already delivered delta-v when resuming the coast.
    if(until_start>0.&&text(*node,"state")=="executing"&&!plan.contains("targetKey")&&
       text(plan,"objective")!="fastest"&&!node->contains("lunarAction"))
        (*node)["state"]="pending";
    if(text(*node,"state")=="pending"&&ship.state.t>number(*node,"time")+std::max(30.,seconds)){stop_ship_plan(sim,ship,"已越过选址且无法返回 · 请重新选址");return control;}
    if(until_start>lead&&!settled){
        plan["status"]="滑行等待节点";
        control["maxStep"]=std::max(.05,until_start-lead);
        return control;
    }
    ship.hold_angle=heading;
    double throttle=0,step=.05;
    if(until_start>0){
        plan["status"]=settled?"已对准 · 等待点火":"预先对准 · 等待点火";
        if(settled&&flag(plan,"coastWarp",true)&&sim.warp>1.&&until_start>5.&&
           text(*node,"state")=="pending"&&!flag(ship.runtime,"brake")){
            step=std::min(5.,until_start-5.);
            step=std::max(.05,step);
        }
        step=std::min(step,until_start);
    }else if(error<.02&&std::abs(ship.state.omega)<.008){
        (*node)["state"]="executing";
        throttle=std::clamp(dv/(acceleration*(text(plan,"objective")=="fastest"?.05:.35)),0.,throttle_limit(drive,a));
        plan["status"]="节点点火 · 剩余 "+std::to_string(dv)+" m/s";
    }else plan["status"]="对准机动方向 · 暂停点火";
    control["heading"]=heading;control["throttle"]=throttle;control["maxStep"]=step;
    sync_nodes(sim,ship);
    return control;
}
void record_manual_maneuver_impulse(Simulation& sim,Ship& ship,Vec2d acceleration,double dt){
    auto p=ship.runtime.find("maneuverPlan");
    if(p==ship.runtime.end()||!p->is_object()||!flag(*p,"manual"))return;
    auto& plan=*p;
    // A stopped plan keeps the old node's delivered impulse for a possible
    // restart. Unrelated pilot corrections must not accrue against it.
    if(ship.id==sim.player_id&&sim.pilot_override()&&
       (!flag(plan,"active")||number(ship.runtime,"lastNetThrustN")<=0.))return;
    const auto id=text(plan,"alignId");
    for(auto& node:plan["nodes"]){
        const bool tracking=!flag(plan,"active")&&sim.mode=="hold"&&!id.empty()&&id==text(node,"id")&&pending(node)&&node.contains("vector");
        if(tracking){
            // Pure attitude changes can produce a tiny net RCS force. They
            // change the orbit but must not begin a manual maneuver burn.
            const bool translating=ship.id==sim.player_id&&(sim.input_axial!=0.||sim.input_lateral!=0.);
            if(!translating&&number(ship.runtime,"lastNetThrustN")<=0.)continue;
            if(acceleration.length()>1e-12)node["state"]="executing";
        }
        if(text(node,"state")!="executing"||(!id.empty()&&!tracking))continue;
        node["deliveredX"]=number(node,"deliveredX")+acceleration.x*dt*1000;
        node["deliveredY"]=number(node,"deliveredY")+acceleration.y*dt*1000;
        if(!flag(plan,"active")&&node.contains("vector")){
            auto remaining=point(node["vector"])-Vec2d{number(node,"deliveredX"),number(node,"deliveredY")};
            if(remaining.length()<.2){
                node["state"]="done";plan.erase("alignId");plan["status"]="手动节点完成 · 请关闭主发动机";
            }else if(tracking&&sim.mode=="hold"){
                ship.hold_angle=wrap_angle(std::atan2(remaining.y,remaining.x)+number(plan,"alignOffset"));
            }
        }
        break;
    }
    sync_nodes(sim,ship);
}
Json safe_rendezvous_acceleration(State state,Vec2d requested,double maximum){auto ref=primary_body(state);auto q=orbital_elements(state,ref);auto b=body(ref,state.t);double floor=safe_altitude(ref);auto peri=[&](Vec2d a){auto test=state;test.vx+=a.x*30;test.vy+=a.y*30;return number(orbital_elements(test,ref),"rp")-b.r;};
    if(number(q,"rp")-b.r<floor){double angle=number(q,"angle"),sense=sign(number(q,"h"));Vec2d tangent{-std::sin(angle)*sense,std::cos(angle)*sense},radial{std::cos(angle),std::sin(angle)};double circular=std::sqrt(b.mu/number(q,"r")),vt=Vec2d{number(q,"vx"),number(q,"vy")}.dot(tangent);Vec2d recover=tangent*std::max(0.,(circular-vt)/30)-radial*(std::min(0.,number(q,"vr"))/15);if(recover.length()>maximum)recover=recover*(maximum/recover.length());return {{"ax",recover.x},{"ay",recover.y},{"limited",true},{"recovery",true}};}
    if(peri(requested)>=floor)return {{"ax",requested.x},{"ay",requested.y},{"limited",false},{"recovery",false}};double low=0,high=1;for(int i=0;i<12;++i){double mid=(low+high)/2;if(peri(requested*mid)>=floor)low=mid;else high=mid;}return {{"ax",requested.x*low},{"ay",requested.y*low},{"limited",true},{"recovery",false}};
}
Json start_rendezvous(Simulation& sim,const std::string& ship_id,const std::string& key,const Json& options){auto* ship=sim.ship(ship_id);require(ship&&!ship->crashed,"当前飞船无法执行自动交汇。");bool ai=flag(options,"ai");if(options.contains("standOffKm")){double stand=finite(options,"standOffKm",-1,.1,100);(void)stand;require(ai,"敌军交战间距仅供AI使用。");}require(!flag(options,"orbitMatchOnly")||ai,"逆行交战模式仅供自主AI使用。");require(sim.controllable(*ship),"当前飞船无法执行自动交汇。");auto target=navigation_target_state(sim,key,ship_id);require(target_orbit_available(sim,key,ship_id),"目标轨道仍在计算，暂时无法规划交汇");require(!target.is_null()&&text(target,"kind")!="body"&&text(target,"id")!=ship->id,"自动交汇请选择其他飞船或KKV。");State state=state_from_json(target["state"]);auto ref=primary_body(state);require(number(orbital_elements(state,ref),"rp")-body(ref,state.t).r>=safe_altitude(ref),"目标轨道进入大气/月面安全区。");auto drive=sim.drive(*ship),a=authority(sim,*ship);require(number(drive,"netThrustN")>0,"自动交汇需要可用主发动机和匹配推进剂。");require(number(a,"positive")>0&&number(a,"negative")>0,"自动交汇需要双向RCS和推进剂。");if(ship_id==sim.player_id){sim.engine_latched=false;sim.mode="hold";sim.input_turn=sim.input_axial=sim.input_lateral=0;sim.executing=false;}ship->runtime["mode"]="hold";ship->runtime["commandThrottle"]=0;ship->hold_angle=ship->state.theta;ship->target_id=text(target,"key");if(ship_id==sim.player_id)sim.target_id=ship->target_id;
    Json result={{"active",true},{"targetKey",ship->target_id},{"phase","align"},{"reason","RCS对准机动方向"},{"startedAt",ship->state.t},{"desiredAngle",ship->state.theta},{"commandThrottle",0},{"distanceKm",0},{"relativeSpeedMS",0}};if(ai)result["tacticalAI"]=true;for(auto k:{"standOffKm","orbitMatchOnly","formationLateralKm"})if(options.contains(k))result[k]=options[k];if(ship->runtime.contains("maneuverPlan")&&ship->runtime["maneuverPlan"].is_object())ship->runtime["maneuverPlan"]["active"]=false;ship->runtime["rendezvous"]=result;ship->runtime.erase("_rendezvousForecast");ship->runtime.erase("_rendezvousRapid");return result;
}
void cancel_rendezvous(Simulation& sim,const std::string& id,const std::string& reason){auto* ship=sim.ship(id);if(!ship)return;auto p=ship->runtime.find("rendezvous");if(p!=ship->runtime.end()&&p->is_object()){(*p)["active"]=false;(*p)["phase"]="cancelled";(*p)["reason"]=reason;(*p)["commandThrottle"]=0;}ship->runtime["commandThrottle"]=0;ship->runtime["rcsAxial"]=ship->runtime["rcsLateral"]=0;ship->runtime["lastEngineJets"]=Json::array();ship->runtime["lastRcsJets"]=Json::array();ship->hold_angle=ship->state.theta;if(id==sim.player_id){sim.engine_latched=false;sim.input_axial=sim.input_lateral=0;}}
Json rendezvous_guidance(Simulation& sim,Ship& ship,double){auto p=ship.runtime.find("rendezvous");if(p==ship.runtime.end()||!p->is_object()||!flag(*p,"active"))return inactive(ship);auto& automatic=*p;auto target=navigation_target_state(sim,text(automatic,"targetKey"),ship.id);if(target.is_null()){cancel_rendezvous(sim,ship.id,"目标已丢失");return inactive(ship);}State t=state_from_json(target["state"]),s=ship.state;auto targetRef=primary_body(t);if(number(orbital_elements(t,targetRef),"rp")-body(targetRef,t.t).r<safe_altitude(targetRef)){cancel_rendezvous(sim,ship.id,"目标进入危险轨道 · 取消交汇");return inactive(ship);}Vec2d displacement=position(t)-position(s),relative=velocity(t)-velocity(s);double range=std::max(displacement.length(),1e-10),relativeSpeed=relative.length()*1000,closing=-relative.dot(displacement)/range*1000;automatic["distanceKm"]=range;automatic["relativeSpeedMS"]=relativeSpeed;automatic["closingSpeedMS"]=closing;
    auto drive=sim.drive(ship),rcs=authority(sim,ship);double mass=std::max(1.,number(ship.stats,"massKg")),a=number(drive,"netThrustN")/mass/1000,limit=throttle_limit(drive,rcs);if(a<=0||number(rcs,"positive")<=0||number(rcs,"negative")<=0||!sim.controllable(ship)){cancel_rendezvous(sim,ship.id,a<=0?"发动机不可用/推进剂耗尽":"RCS/控制不可用");return inactive(ship);}Vec2d normal=displacement/range;double thrustAngle=std::atan2(number(drive,"fy"),number(drive,"fx"));auto result=[&](double heading,double throttle,Vec2d force=Vec2d{},double maxStep=.1){automatic["desiredAngle"]=wrap_angle(heading);automatic["commandThrottle"]=throttle;Json control={{"active",true},{"heading",wrap_angle(heading)},{"throttle",throttle},{"maxStep",maxStep}};if(force.x!=0||force.y!=0)control["rcsForce"]=json_point(force);return control;};

    auto ref=primary_body(s);auto q=orbital_elements(s,ref),qt=orbital_elements(t,ref);auto center=body(ref,s.t);if(flag(automatic,"orbitMatchOnly")&&primary_body(t)==ref){double sense=sign(number(q,"h")),angle=number(q,"angle"),radius=number(q,"r");Vec2d radial{std::cos(angle),std::sin(angle)},tangent{-radial.y*sense,radial.x*sense};double vt=Vec2d{number(q,"vx"),number(q,"vy")}.dot(tangent),targetRadius=std::max(center.r+safe_altitude(ref)+20,std::isfinite(number(qt,"a",INF))&&number(qt,"a")>0?number(qt,"a"):number(qt,"r")),radialSpeed=std::clamp((targetRadius-radius)/120,-.025,.025),circular=std::sqrt(center.mu/radius),radialA=(radialSpeed-number(q,"vr"))/120-vt*vt/radius+center.mu/(radius*radius),tangentA=(circular-vt)/120+number(q,"vr")*vt/radius;auto safe=safe_rendezvous_acceleration(s,radial*radialA+tangent*tangentA,a);Vec2d force{number(safe,"ax"),number(safe,"ay")};double magnitude=force.length(),heading=magnitude>1e-9?std::atan2(force.y,force.x)-thrustAngle:s.theta,error=std::abs(wrap_angle(heading-s.theta)),throttle=error>.22||magnitude<1e-7?0:std::min(limit,magnitude/a)*std::pow(std::max(0.,std::cos(error)),6);automatic["phase"]=flag(safe,"limited")?"avoidance":error>.22?"align":throttle>0?"transfer":"coast";automatic["reason"]=flag(safe,"limited")?"抬升安全近地点":std::abs(targetRadius-radius)<5?"保持逆行 · 等待迎面打击窗口":"保持逆行 · 向目标轨道高度机动";return result(heading,throttle);}
    double standOff=std::max(number(automatic,"standOffKm"),(number(ship.stats,"radius")+number(target,"radiusM",1)+50)/1000),remaining=std::max(0.,range-standOff);const double formationLateral=number(automatic,"formationLateralKm",0.);const Vec2d transverse{-normal.y,normal.x};const auto plan=ship.runtime.value("maneuverPlan",Json::object());bool fromNodes=plan.is_object()&&text(plan,"targetKey")==text(automatic,"targetKey")&&plan.contains("nodes");if(fromNodes)for(const auto& n:plan["nodes"])if(text(n,"state")!="done")fromNodes=false;bool fastFinal=fromNodes&&text(plan,"objective")=="fastest";
    // Simplified physical maneuvers for tactical AI: once on an acceptable
    // long-range transfer trajectory (>15 km), enter a bounded inertial coast
    // window instead of firing continuous micro-corrections every tick.
    const bool tactical_ai=flag(automatic,"tacticalAI");
    if(tactical_ai&&range>15.&&s.t<number(automatic,"coastUntilS",-INF)&&number(q,"rp")-center.r>=safe_altitude(ref)+10.){
        automatic["phase"]="coast";automatic["commandThrottle"]=0.;automatic["reason"]="轨道转移惯性滑行";
        return inactive(ship);
    }
    const double reversible_force=std::min({number(rcs,"x"),number(rcs,"y"),number(rcs,"xNegative"),number(rcs,"yNegative")});if(reversible_force>1e-8&&range<(fromNodes?.6:12)&&relativeSpeed<25&&number(q,"rp")-center.r>safe_altitude(ref)+10){
        const bool has_formation=std::abs(formationLateral)>1e-4;
        Vec2d slotDelta=has_formation?(position(t)-normal*standOff+transverse*formationLateral-position(s)):Vec2d{};
        const double slotDist=slotDelta.length();
        double separation=has_formation?slotDist:(automatic.contains("standOffKm")?range-standOff:remaining),rcsA=std::min(fastFinal?1200.:INF,reversible_force)/mass/1000,speed=(has_formation?1.:sign(separation))*std::min(fastFinal?.012:fromNodes?.003:.012,std::sqrt(rcsA*(fastFinal?1.1:.30)*std::abs(separation))),tau=fastFinal?std::clamp(std::sqrt(std::abs(separation)/std::max(rcsA,1e-9))*.2,1.,8.):std::clamp(std::sqrt(std::abs(separation)/std::max(rcsA,1e-9)),3.,25.);auto gravityDiff=gravity(t.x,t.y,s.t)-gravity(s.x,s.y,s.t);
        bool hold=(has_formation?(slotDist<=.05):(automatic.contains("standOffKm")?std::abs(separation)<=.015:range<=standOff+.015))&&relativeSpeed<.6;
        Vec2d moveDir=has_formation?(slotDist>1e-9?slotDelta/slotDist:normal):normal;
        Vec2d request=(velocity(t)+moveDir*speed-velocity(s))/tau+gravityDiff;if(hold)request=relative/5+gravityDiff;auto safe=safe_rendezvous_acceleration(s,request,std::max(a,rcsA));Vec2d local=rotate({number(safe,"ax")*mass*1000,number(safe,"ay")*mass*1000},-s.theta);double thrust=number(drive,"netThrustN"),projection=(local.x*number(drive,"fx")+local.y*number(drive,"fy"))/std::max(1.,thrust*thrust),throttle=hold?0:std::clamp(projection,0.,std::min(.05,limit));Vec2d force{std::clamp(local.x-number(drive,"fx")*throttle,-std::min(1200.,number(rcs,"xNegative")),std::min(1200.,number(rcs,"x"))),std::clamp(local.y-number(drive,"fy")*throttle,-std::min(1200.,number(rcs,"yNegative")),std::min(1200.,number(rcs,"y")))};automatic["phase"]=hold?"holding":closing>speed*1000+.3?"braking":"transfer";automatic["reason"]=hold?(has_formation?"横行队列保持 · 侧向占位完成":"交汇完成 · RCS保持安全间距"):has_formation?"横行队列展开 · 侧向占位机动":text(automatic,"phase")=="braking"?"RCS减速/相对速度匹配":"近距交汇 · 主推力与RCS平移";if(flag(safe,"limited")){automatic["phase"]="avoidance";automatic["reason"]="轨道安全限制 · 保留近地点";}return result(ship.hold_angle,throttle,force);}
    ship.hold_angle=s.theta;automatic["phase"]="coast";double horizon=std::clamp(2*std::sqrt(remaining/std::max(a,1e-9)),12.,3600.);Json forecast=ship.runtime.value("_rendezvousForecast",Json::object());if(text(forecast,"key")!=text(automatic,"targetKey")||s.t<number(forecast,"time",-INF)||s.t-number(forecast,"time",-INF)>=1||std::abs(number(forecast,"horizon")-horizon)>=std::max(1.,horizon*.05)){forecast={{"key",automatic["targetKey"]},{"time",s.t},{"horizon",horizon},{"future",state_to_json(navigation_state_at(t,t.t+horizon))},{"coast",state_to_json(navigation_state_at(s,s.t+horizon))}};ship.runtime["_rendezvousForecast"]=forecast;}State future=state_from_json(forecast["future"]),coast=state_from_json(forecast["coast"]);Vec2d error=position(future)-position(coast)-normal*standOff+transverse*formationLateral;double delta=wrap_angle(number(qt,"angle")-number(q,"angle"));bool corridor=false,hasFast=false;Vec2d fastVelocity;
    if(primary_body(t)==ref&&std::abs(delta)>.12){Json rapid=ship.runtime.value("_rendezvousRapid",Json::object());if(text(rapid,"key")==text(automatic,"targetKey")&&s.t>=number(rapid,"time",-INF)&&s.t-number(rapid,"time",-INF)<2){hasFast=flag(rapid,"valid");fastVelocity=point(rapid);}else {double budget=sim.remaining_dv(ship)/1000*.85;for(double duration:{horizon,horizon*1.4}){auto futureTarget=navigation_state_at(t,t.t+duration),coastOwn=navigation_state_at(s,s.t+duration);auto d=position(futureTarget)-position(coastOwn);double dlen=std::max(d.length(),1e-9);Vec2d dtrans{-d.y/dlen,d.x/dlen};Vec2d goal=position(futureTarget)-d*(standOff/dlen)+dtrans*formationLateral;for(int branch:{1,-1}){Vec2d v;if(!lambert(s,goal,s.t+duration,ref,branch,v)||(v-velocity(s)).length()>budget)continue;State test=s;test.vx=v.x;test.vy=v.y;if(safe_trajectory(test,duration,ref)){fastVelocity=v;hasFast=true;break;}}if(hasFast)break;}rapid={{"key",automatic["targetKey"]},{"time",s.t},{"valid",hasFast},{"x",fastVelocity.x},{"y",fastVelocity.y}};ship.runtime["_rendezvousRapid"]=rapid;}
        if(!hasFast){double turn=std::clamp(delta,-.3,.3),angle=number(q,"angle")+turn,r=std::max({number(q,"r"),number(qt,"r"),center.r+(ref=="earth"?180:30)});auto futureCenter=body(ref,s.t+horizon);double speed=std::sqrt(futureCenter.mu/r),sense=sign(number(q,"h"));error=Vec2d{futureCenter.x+r*std::cos(angle),futureCenter.y+r*std::sin(angle)}-position(coast);future.vx=futureCenter.vx-sense*speed*std::sin(angle);future.vy=futureCenter.vy+sense*speed*std::cos(angle);corridor=true;}}
    Vec2d request=error*(2/(horizon*horizon))+(velocity(future)-velocity(coast))/horizon;if(hasFast)request=(fastVelocity-velocity(s))/std::max(8.,horizon*.06);auto gravityDiff=gravity(t.x,t.y,s.t)-gravity(s.x,s.y,s.t);if(!corridor&&range<10){double closingSpeed=std::min(fromNodes?.003:.008,std::sqrt(std::max(0.,a*.3*remaining))),tau=std::clamp(std::sqrt(remaining/std::max(a,1e-9)),3.,20.);request=(velocity(t)+normal*closingSpeed-velocity(s))/tau+gravityDiff;}if(range<=standOff+.015&&relativeSpeed<.6){automatic["phase"]="holding";automatic["reason"]="交汇完成 · 保持安全间距";request=relative/5+gravityDiff;}else if(number(q,"r")-center.r<(ref=="earth"?150:20)&&number(q,"vr")<-.005){request={std::cos(number(q,"angle"))*a,std::sin(number(q,"angle"))*a};automatic["phase"]="avoidance";automatic["reason"]="天体表面避让";}auto safe=safe_rendezvous_acceleration(s,request,a);request={number(safe,"ax"),number(safe,"ay")};if(flag(safe,"limited")){automatic["phase"]="avoidance";automatic["reason"]=flag(safe,"recovery")?"抬升近地点 · 恢复安全轨道":"轨道安全限制 · 等待安全交汇窗口";}else if(text(automatic,"phase")=="avoidance")automatic["phase"]="coast";
    double magnitude=request.length(),heading=magnitude>1e-9?std::atan2(request.y,request.x)-thrustAngle:ship.hold_angle,angleError=std::abs(wrap_angle(heading-s.theta)),alignment=std::max(0.,std::cos(angleError)),throttle=std::min(limit,std::clamp(magnitude/std::max(a,1e-12),0.,1.)*std::pow(alignment,6));if(angleError>.22||magnitude<.00001)throttle=0;
    if(tactical_ai&&range>15.&&text(automatic,"phase")!="avoidance"&&(magnitude<std::max(.0004,a*.06)||(!corridor&&error.length()<std::max(standOff*1.5,15.)&&relativeSpeed<120.))){
        automatic["phase"]="coast";automatic["commandThrottle"]=0.;automatic["coastUntilS"]=s.t+std::clamp(horizon*.35,30.,240.);automatic["reason"]="轨道转移惯性滑行";
        return inactive(ship);
    }
    if(text(automatic,"phase")!="holding"&&text(automatic,"phase")!="avoidance"){automatic["phase"]=angleError>.22?"align":closing>0&&range<10?"braking":throttle>0?"transfer":"coast";automatic["reason"]=angleError>.22?"RCS对准机动方向":text(automatic,"phase")=="braking"?"接近/相对速度修正":throttle>0?(corridor?"沿轨道走廊机动":"轨道交汇机动"):"滑行等待修正";}return result(heading,throttle);
}
void navigation_manual_takeover(Simulation& sim,const std::string& reason){stop_celestial_transfer(sim,reason);double turn=sim.input_turn,axial=sim.input_axial,lateral=sim.input_lateral;bool engine=sim.engine_latched;auto* ship=sim.player();if(!ship)return;auto p=ship->runtime.find("maneuverPlan");const bool aligning=sim.mode=="hold"&&p!=ship->runtime.end()&&p->is_object()&&!text(*p,"alignId").empty();
    const double held=ship->hold_angle;
    if(!aligning&&p!=ship->runtime.end()&&p->is_object())p->erase("alignId");
    if(p!=ship->runtime.end()&&p->is_object()&&flag(*p,"active")){(*p)["active"]=false;(*p)["status"]=reason;sim.executing=false;}cancel_rendezvous(sim,ship->id,reason);if(aligning)ship->hold_angle=held;sim.input_turn=turn;sim.input_axial=axial;sim.input_lateral=lateral;sim.engine_latched=engine;}
Json flight_navigation_control(Simulation& sim,Ship& ship,double dt){
    // A held input borrows the flight controls without advancing or cancelling
    // any guidance phase. On release, solve again from the actual ship state.
    if(ship.id==sim.player_id&&sim.pilot_override())return inactive(ship);
    auto celestial=celestial_transfer_control(sim,ship,dt);if(!celestial.is_null())return celestial;
    auto p=ship.runtime.find("maneuverPlan"),r=ship.runtime.find("rendezvous");const bool rendezvous=r!=ship.runtime.end()&&r->is_object()&&flag(*r,"active");Json control;
    const bool pilot=friendly_ai_proxy_enabled(ship);
    const bool assigned= p!=ship.runtime.end()&&flag(*p,"active")&&flag(*p,"manual")&&(ship.id==sim.player_id||pilot);
    if(assigned)return manual_maneuver_control(sim,ship,dt);
    auto ai=ship.runtime.find("combatAI");
    if(ship.ai&&ai!=ship.runtime.end()&&flag(*ai,"active")&&number(*ai,"evadeUntilS")>ship.state.t&&
       (!rendezvous||flag(*r,"tacticalAI"))&&sim.controllable(ship)){
        // The same allocator used for player controls limits thrust, battery,
        // propellant and reachable nozzles, even on RCS-only interceptors.
        const auto drive=sim.drive(ship),rcs=authority(sim,ship);
        const double main=number(drive,"netThrustN"),mass=std::max(1.,number(ship.stats,"massKg"));
        const double lateral=std::max({number(rcs,"x"),number(rcs,"y"),number(rcs,"xNegative"),number(rcs,"yNegative")});
        const double max_a=std::max(main,lateral)/(mass*1000.);
        if(max_a>0){
            // Combat evasive burns are short (3-10 s). Evaluate orbital safety
            // over a 10 s burn horizon instead of the 30 s transfer horizon so
            // high-TWR warships can fire full main-engine evasion in LEO while
            // still guaranteeing periapsis stays above the safe altitude floor.
            auto safe_evasion_accel=[&](Vec2d req){
                const auto ref=primary_body(ship.state);
                const auto q=orbital_elements(ship.state,ref);
                const auto b=body(ref,ship.state.t);
                const double floor_alt=safe_altitude(ref);
                if(number(q,"rp")-b.r<floor_alt)return safe_rendezvous_acceleration(ship.state,req,max_a);
                auto peri=[&](Vec2d a){
                    auto test=ship.state;
                    test.vx+=a.x*10.;test.vy+=a.y*10.;
                    return number(orbital_elements(test,ref),"rp")-b.r;
                };
                if(peri(req)>=floor_alt)return Json{{"ax",req.x},{"ay",req.y},{"limited",false},{"recovery",false}};
                double low=0.,high=1.;
                for(int i=0;i<10;++i){
                    const double mid=(low+high)*.5;
                    if(peri(req*mid)>=floor_alt)low=mid;else high=mid;
                }
                return Json{{"ax",req.x*low},{"ay",req.y*low},{"limited",true},{"recovery",false}};
            };
            const double angle=number(*ai,"evasionAngle");
            auto safe=safe_evasion_accel({max_a*std::cos(angle),max_a*std::sin(angle)});
            if(flag(safe,"limited")&&!flag(safe,"recovery")&&
               std::hypot(number(safe,"ax"),number(safe,"ay"))<max_a*.25){
                const double alt_angle=wrap_angle(angle+PI);
                const auto alt_safe=safe_evasion_accel({max_a*std::cos(alt_angle),max_a*std::sin(alt_angle)});
                if(std::hypot(number(alt_safe,"ax"),number(alt_safe,"ay"))>std::hypot(number(safe,"ax"),number(safe,"ay"))+.0001){
                    safe=alt_safe;
                    (*ai)["evasionAngle"]=alt_angle;
                }
            }
            const Vec2d safe_force{number(safe,"ax")*mass*1000.,number(safe,"ay")*mass*1000.};
            const double safe_mag=safe_force.length();
            const Vec2d local=rotate(safe_force,-ship.state.theta);
            const double local_thrust_angle=main>0?std::atan2(number(drive,"fy"),number(drive,"fx")):0.;
            const double heading=main>0&&safe_mag>1e-6
                ?wrap_angle(std::atan2(safe_force.y,safe_force.x)-local_thrust_angle)
                :ship.hold_angle;
            const double error=wrap_angle(heading-ship.state.theta);
            const double cos_err=std::cos(error);
            const double t_limit=throttle_limit(drive,rcs);
            double throttle=0.;
            if(main>0&&safe_mag>1e-6&&t_limit>1e-4){
                const double thrust_world=wrap_angle(ship.state.theta+local_thrust_angle);
                const double main_a=main/(mass*1000.);
                const auto actual_safe=safe_evasion_accel({main_a*std::cos(thrust_world),main_a*std::sin(thrust_world)});
                const double ortho=ai->contains("evasionApproachAngle")
                    ?std::abs(std::sin(thrust_world-number(*ai,"evasionApproachAngle")))
                    :0.;
                if(!flag(actual_safe,"limited")&&(cos_err>.25||ortho>=.45)){
                    // Ignite main drive immediately when aligned or already producing
                    // strong orthogonal lateral acceleration away from the incoming KKV.
                    const double align=std::max(std::clamp((cos_err-.10)/.70,0.,1.),ortho>=.45?std::clamp(ortho,.40,1.):0.);
                    throttle=std::min(t_limit,safe_mag/main)*align;
                }else if(cos_err>.70){
                    throttle=std::min(t_limit,safe_mag/main)*cos_err*cos_err;
                }
            }
            ship.runtime["commandThrottle"]=throttle;
            Vec2d trim{local.x-number(drive,"fx")*throttle,local.y-number(drive,"fy")*throttle};
            if(throttle<=1e-6&&lateral>0&&safe_mag>1e-6){
                const Vec2d dir_local=rotate(safe_force/safe_mag,-ship.state.theta);
                trim=dir_local*lateral;
            }
            return {{"active",true},{"heading",heading},{"throttle",throttle},{"rcsForce",json_point(trim)},{"maxStep",.06}};
        }
    }
    if(rendezvous)control=rendezvous_guidance(sim,ship,dt);else control=navigation_control(sim,ship,dt);
    // All engines now support continuous 0..1 gameplay throttle. Preserve
    // the controller's command and integration interval instead of replacing
    // small corrections with full/minimum-power pulses or substitute RCS.
    return control;
}
Json interplanetary_transfer_plan(Simulation& sim,const std::string& target){return celestial_transfer_plan(sim,own(sim),target);}
Json interplanetary_transfer_assist(Simulation& sim,const std::string& target){return start_celestial_transfer(sim,target);}
}
