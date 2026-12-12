#include "celestial_transfer.hpp"
#include "celestial_system.hpp"
#include <limits>
#include <stdexcept>
namespace moonflight {
namespace {
Vec2d pos(State s){return {s.x,s.y};}Vec2d vel(State s){return {s.vx,s.vy};}
Vec2d point(const Json& j){return {number(j,"x"),number(j,"y")};}
Json pack(Vec2d p){return {{"x",p.x},{"y",p.y}};}
void require(bool okay,const std::string& message){if(!okay)throw std::invalid_argument(message);}
std::string ancestor(const std::string& a,const std::string& b){auto first=soi_chain(a),second=soi_chain(b);std::string common=celestial_root_id();for(size_t i=0;i<std::min(first.size(),second.size())&&first[i]==second[i];++i)common=first[i];return common;}
std::string branch(const std::string& common,const std::string& target){auto chain=soi_chain(target);for(size_t i=0;i+1<chain.size();++i)if(chain[i]==common)return chain[i+1];return target;}
Json route(const std::string& from,const std::string& to){auto a=soi_chain(from),b=soi_chain(to);size_t split=0;while(split<std::min(a.size(),b.size())&&a[split]==b[split])++split;Json result=Json::array();for(size_t i=a.size();i>split;--i)result.push_back(a[i-1]);if(split)result.push_back(a[split-1]);for(size_t i=split;i<b.size();++i)result.push_back(b[i]);return result;}
double parking_radius(const std::string& target){const auto& b=require_celestial_body(target);return b.radius_km+std::max(b.default_orbit_altitude_km,b.atmosphere_km+std::max(.1,b.radius_km*.02));}
struct Shot {LambertTransfer solution;double duration=0,cost=INFINITY;Vec2d endpoint;};
Shot shoot(State state,const std::string& central,const std::string& destination,double preferred=0){
    const auto c=body(central,state.t),d=body(destination,state.t);const Vec2d r1=pos(state)-Vec2d{c.x,c.y};
    const double r2=destination==central?parking_radius(destination):std::hypot(d.x-c.x,d.y-c.y);
    const double nominal=preferred>1?preferred:PI*std::sqrt(std::pow((r1.length()+r2)*.5,3)/c.mu);
    Shot best;const bool prograde=r1.x*(state.vy-c.vy)-r1.y*(state.vx-c.vx)>=0;
    // A correction solves for the original rendezvous epoch. Re-optimizing
    // five later arrival dates here would continually move the target away.
    const std::vector<double> factors=preferred>1?std::vector<double>{1.}:std::vector<double>{.65,.85,1.,1.3,1.7};
    for(double factor:factors){
        const double duration=std::clamp(nominal*factor,10.,2e9);const auto future_center=body(central,state.t+duration),future_target=body(destination,state.t+duration);
        Vec2d endpoint;
        if(destination==central){double angle=std::atan2(r1.y,r1.x)+PI;endpoint={r2*std::cos(angle),r2*std::sin(angle)};}
        else {
            endpoint={future_target.x-future_center.x,future_target.y-future_center.y};
            // Aim beside the target, rather than through its solid surface.
            // Gravitational focusing gives the hyperbolic impact parameter.
            const Vec2d relative{future_target.vx-future_center.vx,future_target.vy-future_center.vy};
            const double speed=std::max(.1,relative.length()*.15),rp=parking_radius(destination);
            const double impact=std::min(celestial_soi_radius(destination)*.35,rp*std::sqrt(1+2*future_target.mu/(rp*speed*speed)));
            const double length=std::max(1e-12,relative.length());endpoint=endpoint+Vec2d{-relative.y/length,relative.x/length}*impact;
        }
        auto solution=solve_lambert_transfer(r1,endpoint,c.mu,duration,prograde);if(!solution.valid)continue;
        const double cost=(solution.injection_velocity-(vel(state)-Vec2d{c.vx,c.vy})).length();
        if(cost<best.cost)best={solution,duration,cost,endpoint};
    }return best;
}
// Stabilize residual rotation with real RCS at the same small integration
// step used during alignment. A 20-second attitude step overshoots damping
// and can waste propellant indefinitely instead of permitting coast warp.
Json coast(const Ship& ship){return {{"active",true},{"heading",ship.state.theta},{"throttle",0},{"maxStep",std::abs(ship.state.omega)>1e-6?.08:600.}};}
void queue_burn(Json& mission,Vec2d impulse,const std::string& phase){mission["remainingMS"]=pack(impulse);mission["phase"]=phase;mission["coasting"]=false;}
Json burn(Simulation& sim,Ship& ship,Json& mission,double dt){
    const auto drive=sim.drive(ship);const double force=number(drive,"netThrustN"),mass=std::max(1.,number(ship.stats,"massKg"));
    const Vec2d remainder=point(mission["remainingMS"]);const double amount=remainder.length();
    if(!(force>0)){mission["active"]=false;mission["status"]="转移暂停：无可用主推力，请检查燃料、电力与人员";sim.executing=false;return coast(ship);}
    const double tolerance=number(mission,"impulseToleranceMS",.01);
    if(amount<=tolerance){mission["remainingMS"]=pack({});mission["coasting"]=true;mission["lastBurnCompletedS"]=ship.state.t;return coast(ship);}
    const double heading=wrap_angle(std::atan2(remainder.y,remainder.x)-std::atan2(number(drive,"fy"),number(drive,"fx")));
    const double error=std::abs(wrap_angle(heading-ship.state.theta));
    const double throttle=error>.12?0:std::clamp(amount/(force/mass*std::clamp(dt,.001,.08)),0.,1.)*std::pow(std::max(0.,std::cos(error)),6);
    mission["status"]=error>.12?"转移机动：姿态对准":"转移机动：真实点火";mission["stepLimitS"]=.08;
    return {{"active",true},{"heading",heading},{"throttle",throttle},{"maxStep",.08}};
}
}
Json celestial_transfer_plan(const Simulation& sim,const Ship& ship,const std::string& target){
    require(celestial_known(target),"目标天体不存在："+target);
    require(parking_radius(target)<celestial_soi_radius(target),"目标没有位于SOI内的安全捕获轨道，可手动近飞观察");
    const std::string source=primary_body(ship.state);require(source!=target,"已在目标引力范围内，可直接规划圆化机动");
    const auto central=ancestor(source,target),destination=branch(central,target);
    const auto source_body=body(source,ship.state.t),central_body=body(central,ship.state.t);
    State departure=ship.state;
    // Initial patched-conic estimate is recomputed from the actual exit state
    // after an escape. It is a planning estimate, not a teleport or a promise.
    if(source!=central){departure.x=source_body.x;departure.y=source_body.y;departure.vx=source_body.vx;departure.vy=source_body.vy;}
    const auto shot=shoot(departure,central,destination);require(shot.solution.valid,"当前几何和飞行时间范围内没有可用转移解");
    Vec2d impulse;double departure_dv=shot.cost*1000.;
    if(source!=central){const Vec2d r=pos(ship.state)-Vec2d{source_body.x,source_body.y},v=vel(ship.state)-Vec2d{source_body.vx,source_body.vy};const double radius=std::max(source_body.r+1.,r.length()),excess=(shot.solution.injection_velocity-Vec2d{source_body.vx-central_body.vx,source_body.vy-central_body.vy}).length();const double speed=std::sqrt(2*source_body.mu/radius+excess*excess);const double sense=r.x*v.y-r.y*v.x<0?-1.:1.;impulse=(Vec2d{-r.y/radius,r.x/radius}*(sense*speed)-v)*1000.;departure_dv=impulse.length();}
    else impulse=(shot.solution.injection_velocity-(vel(ship.state)-Vec2d{central_body.vx,central_body.vy}))*1000.;
    const auto arrival_body=body(destination,ship.state.t+shot.duration),arrival_center=body(central,ship.state.t+shot.duration);
    const Vec2d incoming=shot.solution.arrival_velocity-Vec2d{arrival_body.vx-arrival_center.vx,arrival_body.vy-arrival_center.vy};
    const double rp=parking_radius(destination);
    const double sense=shot.endpoint.x*shot.solution.arrival_velocity.y-shot.endpoint.y*shot.solution.arrival_velocity.x<0?-1.:1.;
    const auto circular=Vec2d{-shot.endpoint.y/rp,shot.endpoint.x/rp}*(sense*std::sqrt(arrival_body.mu/rp));
    double capture_dv=destination==central?(circular-shot.solution.arrival_velocity).length()*1000.:(std::sqrt(incoming.dot(incoming)+2*arrival_body.mu/rp)-std::sqrt(arrival_body.mu/rp))*1000.;
    // Include intermediate escape/capture legs. Their geometry is a reserve
    // estimate; each actual hand-off is solved again using current fuel.
    double intermediate_dv=0;
    for(auto at=source==central?std::string():require_celestial_body(source).parent;!at.empty()&&at!=central;at=require_celestial_body(at).parent){const auto b=body(at,ship.state.t);const double radius=parking_radius(at);const auto rel=shot.solution.injection_velocity-Vec2d{b.vx-central_body.vx,b.vy-central_body.vy};intermediate_dv+=(std::sqrt(2*b.mu/radius+rel.dot(rel))-std::sqrt(b.mu/radius))*1000.;}
    if(destination!=target){auto chain=soi_chain(target);bool inside=false;for(const auto& at:chain){if(at==destination){inside=true;continue;}if(inside){const auto b=body(at,ship.state.t);const double radius=parking_radius(at);capture_dv+=std::sqrt(b.mu/radius)*1000.;}}}
    const double available=sim.remaining_dv(ship);Json points=Json::array();
    State initial=departure;initial.vx=central_body.vx+shot.solution.injection_velocity.x;initial.vy=central_body.vy+shot.solution.injection_velocity.y;
    // Propagate the Lambert conic with an explicit reference: map previews do
    // not silently reclassify its start point into the departure planet's SOI.
    for(int i=0;i<=96;++i){auto q=conic_state_at(initial,ship.state.t+shot.duration*i/96.,central);points.push_back(state_to_json(q));}
    return {{"valid",true},{"source",source},{"target",target},{"central",central},{"nextBody",destination},
        {"route",route(source,target)},{"departureS",0.},{"arrivalS",shot.duration},{"timeOfFlightS",shot.duration},
        {"departureDvMS",departure_dv},{"intermediateDvMS",intermediate_dv},{"captureDvMS",std::max(0.,capture_dv)},{"availableDvMS",available},
        {"reachable",available>=departure_dv+intermediate_dv+std::max(0.,capture_dv)},{"initialImpulseMS",pack(impulse)},
        {"points",points},{"displaySegments",Json::array({Json{{"start",state_to_json(initial)},{"reference",central},
            {"endTime",ship.state.t+shot.duration},{"stage",1},{"planned",true},{"closed",false}}})},
        {"approximation",true},{"catalogRevision",celestial_catalog_revision()},
        {"reason","共面补丁圆锥估算；离开SOI后按实际状态重算，抵达后真实制动捕获；飞行时间与燃料余量为估算"}};
}
Json start_celestial_transfer(Simulation& sim,const std::string& target){
    auto* ship=sim.player();require(ship!=nullptr,"没有可控飞船");auto plan=celestial_transfer_plan(sim,*ship,target);
    require(flag(plan,"reachable"),"Δv不足：转移含捕获预算约 "+std::to_string(int(number(plan,"departureDvMS")+number(plan,"intermediateDvMS")+number(plan,"captureDvMS")))+" m/s");
    require(sim.controllable(*ship),"当前飞船不可控：检查控制器、人员和电力");
    require(number(sim.drive(*ship),"netThrustN")>0,"没有可用主发动机");
    Json mission={{"active",true},{"target",target},{"source",plan["source"]},{"central",plan["central"]},
        {"nextBody",plan["nextBody"]},{"plan",plan},{"startedS",ship->state.t},{"lastCorrectionS",ship->state.t},
        {"expectedArrivalS",ship->state.t+number(plan,"timeOfFlightS")},{"coasting",false},{"stepLimitS",.08},
        {"phase",text(plan,"source")==text(plan,"central")?"transfer":"escape"},{"remainingMS",plan["initialImpulseMS"]},
        {"impulseToleranceMS",std::clamp(.02*celestial_soi_radius(target)*1000./std::max(1.,number(plan,"timeOfFlightS")),.0001,.35)}};
    // Commit only after every safety check. Keep authored nodes, but never
    // revive an older maneuver/rendezvous when this mission stops.
    if(ship->runtime.contains("maneuverPlan"))ship->runtime["maneuverPlan"]["active"]=false;
    if(ship->runtime.contains("rendezvous"))ship->runtime["rendezvous"]["active"]=false;
    ship->runtime["celestialTransfer"]=mission;sim.executing=true;sim.engine_latched=false;sim.target_id="body:"+target;
    sim.input_turn=sim.input_axial=sim.input_lateral=0;sim.mode="hold";
    return plan;
}
bool celestial_transfer_coasting(const Ship* ship){if(!ship)return false;auto mission=ship->runtime.find("celestialTransfer");return mission!=ship->runtime.end()&&flag(*mission,"active")&&flag(*mission,"coasting");}
Json celestial_transfer_control(Simulation& sim,Ship& ship,double dt){
    auto found=ship.runtime.find("celestialTransfer");if(found==ship.runtime.end()||!flag(*found,"active"))return Json();auto& mission=*found;
    const auto target=text(mission,"target");if(!celestial_known(target)){mission["active"]=false;mission["status"]="转移目标已被移除";sim.executing=false;return coast(ship);}
    const auto reference=primary_body(ship.state);ship.frame=reference;
    if(reference!=text(mission,"guidanceFrame",text(mission,"source"))){mission["guidanceFrame"]=reference;mission["remainingMS"]=pack({});mission["phase"]="coast";mission["coasting"]=true;mission["lastCorrectionS"]=-1e100;}
    if(reference==target){
        const auto b=body(target,ship.state.t);const Vec2d r=pos(ship.state)-Vec2d{b.x,b.y},v=vel(ship.state)-Vec2d{b.vx,b.vy};const double radius=r.length(),sense=r.x*v.y-r.y*v.x<0?-1.:1.;
        auto elements=orbital_elements(ship.state,target);const double rp=number(elements,"rp"),surface=b.r+require_celestial_body(target).atmosphere_km;
        if(text(mission,"phase")=="capture"&&flag(mission,"coasting")){
            mission["active"]=false;mission["status"]=number(elements,"e")<1&&rp>surface?"已完成目标轨道捕获":"制动已结束，轨道仍不安全，请手动修正";mission["captured"]=number(elements,"e")<1&&rp>surface;sim.executing=false;return coast(ship);
        }
        if(text(mission,"phase")!="capture"){
            mission["coasting"]=true;mission["stepLimitS"]=std::max(.08,std::min(30.,.02*radius/std::max(.001,v.length())));
            if(r.dot(v)<0&&radius>std::max(parking_radius(target)*1.4,rp*1.4)){mission["status"]="已进入目标SOI，滑行至近地点制动";return coast(ship);}
            const Vec2d desired=Vec2d{-r.y/radius,r.x/radius}*(sense*std::sqrt(b.mu/std::max(b.r+.01,radius)));
            queue_burn(mission,(desired-v)*1000.,"capture");
        }
        return burn(sim,ship,mission,dt);
    }
    const auto central=ancestor(reference,target),destination=branch(central,target);
    if(reference!=text(mission,"source")&&text(mission,"phase")=="escape"){
        mission["phase"]="coast";mission["coasting"]=true;mission["lastCorrectionS"]=-1e100;
    }
    if(!flag(mission,"coasting"))return burn(sim,ship,mission,dt);
    mission["stepLimitS"]=600.;mission["status"]="转移轨道滑行，可使用时间加速";
    if(reference!=central){
        if(text(mission,"phase")=="escape")return coast(ship);
        // Intermediate moon/planet hand-off: create the next real ejection.
        try{auto next=celestial_transfer_plan(sim,ship,target);require(flag(next,"reachable"),"转移暂停：当前燃料不足以完成下一段和捕获预算");mission["source"]=reference;mission["central"]=central;mission["nextBody"]=destination;mission["plan"]=next;queue_burn(mission,point(next["initialImpulseMS"]),"escape");}catch(const std::exception& e){mission["active"]=false;mission["status"]=e.what();sim.executing=false;return coast(ship);}
        return burn(sim,ship,mission,dt);
    }
    const double remaining=number(mission,"expectedArrivalS")-ship.state.t;
    if(ship.state.t-number(mission,"lastCorrectionS")<std::clamp(std::max(0.,remaining)*.12,5.,600.))return coast(ship);
    const auto shot=shoot(ship.state,central,destination,remaining>10?remaining:0);
    if(!shot.solution.valid){mission["status"]="当前转移几何无解，继续滑行等待修正窗口";return coast(ship);}
    const auto b=body(central,ship.state.t);const auto impulse=(shot.solution.injection_velocity-(vel(ship.state)-Vec2d{b.vx,b.vy}))*1000.;
    mission["lastCorrectionS"]=ship.state.t;mission["expectedArrivalS"]=ship.state.t+shot.duration;
    if(impulse.length()>number(mission,"impulseToleranceMS",.01)*2){queue_burn(mission,impulse,"correction");return burn(sim,ship,mission,dt);}return coast(ship);
}
void record_celestial_transfer_impulse(Ship& ship,Vec2d acceleration,double dt){auto found=ship.runtime.find("celestialTransfer");if(found==ship.runtime.end()||!flag(*found,"active")||flag(*found,"coasting"))return;auto& mission=*found;const Vec2d before=point(mission["remainingMS"]),delivered=acceleration*(dt*1000.);Vec2d after=before-delivered;if(before.dot(after)<0&&delivered.length()>=before.length())after={};mission["remainingMS"]=pack(after);mission["deliveredDvMS"]=number(mission,"deliveredDvMS")+delivered.length();}
void stop_celestial_transfer(Simulation& sim,const std::string& reason){if(auto* ship=sim.player()){auto mission=ship->runtime.find("celestialTransfer");if(mission!=ship->runtime.end()){(*mission)["active"]=false;(*mission)["status"]=reason;}}sim.executing=false;}
}
