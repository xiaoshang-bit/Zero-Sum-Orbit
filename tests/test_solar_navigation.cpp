#include "core/celestial_transfer.hpp"
#include "core/celestial_system.hpp"
#include "core/navigation.hpp"
#include "core/orbit_map_coast.hpp"
#include "core/systems.hpp"
#include "core/version.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace moonflight;
namespace {
int assertions=0;
const auto started=std::chrono::steady_clock::now();
Json evidence=Json::array();
void check(bool value,const std::string& why){++assertions;if(!value)throw std::runtime_error(why);}
void near(double a,double b,double tolerance,const std::string& why){check(std::isfinite(a)&&std::isfinite(b)&&std::abs(a-b)<=tolerance,why);}
void deadline(){if(std::chrono::steady_clock::now()-started>std::chrono::seconds(25))throw std::runtime_error("Bounded navigation test exceeded its 25-second guard");}
Vec2d position(State s){return {s.x,s.y};}Vec2d velocity(State s){return {s.vx,s.vy};}
double fuel(const Ship& ship){double total=0;for(const auto& p:ship.parts)total+=number(p,"fuelKg");return total;}
Simulation flight(Catalog& c){Simulation sim(&c);sim.settings["realtimeBudget"]=false;sim.reset(c.presets.at(0),false);sim.systems_step=update_systems;return sim;}
void place(Simulation& sim,State state){sim.player()->state=state;sim.player()->frame=primary_body(state);sim.player()->hold_angle=state.theta;sim.time=state.t;sim.engine_latched=false;sim.mode="manual";}
State solar_state(double radius=149597870.7,double phase=1.2){return circular_state("sun",radius-require_celestial_body("sun").radius_km,phase);}
void finite_state(State s,const std::string& why){
    for(double value:{s.x,s.y,s.vx,s.vy,s.theta,s.omega,s.t})check(std::isfinite(value),why+": finite components");
    check(std::abs(s.x)<=1e12&&std::abs(s.y)<=1e12&&std::abs(s.vx)<=1e12&&std::abs(s.vy)<=1e12,why+": canonical root-frame bounds");
}
void segments(const Json& preview,const std::string& reference,const std::string& why){
    check(preview.contains("displaySegments")&&preview["displaySegments"].is_array()&&!preview["displaySegments"].empty(),why+": explicit renderable conic metadata");
    for(const auto& segment:preview["displaySegments"]){
        check(text(segment,"reference")==reference&&celestial_known(reference),why+": explicit celestial reference");
        check(segment.at("planned").is_boolean()&&segment.at("closed").is_boolean()&&segment.at("stage").is_number_integer(),why+": typed rendering metadata");
        auto initial=state_from_json(segment.at("start"));finite_state(initial,why+": root inertial start");
        const double end=number(segment,"endTime",-1);check(std::isfinite(end)&&end>initial.t,why+": finite forward endpoint");
        finite_state(conic_state_at(initial,end,reference),why+": explicit-reference endpoint is propagatable");
    }
}
void solar_coast(Catalog& c){
    auto sim=flight(c);const auto initial=solar_state();place(sim,initial);
    check(primary_body(initial)=="sun","Reconstructed free-flight fixture is genuinely outside planet SOIs");
    auto scene=sim.scene_state();scene["view"]="solar";scene["presentation"]="map";sim.set_scene_state(scene);
    const auto expected=conic_state_at(initial,2.,"sun");
    for(int i=0;i<8;++i){sim.advance(.25);deadline();}
    const auto actual=sim.player()->state;
    near(sim.time,2.,1e-10,"Solar free flight advances actual simulation time");
    check(primary_body(actual)=="sun"&&!sim.player()->crashed,"Solar free flight retains a live heliocentric ship");
    check((position(actual)-position(initial)).length()>50.,"Solar free flight changes actual root-frame position");
    const double position_error=(position(actual)-position(expected)).length(),velocity_error=(velocity(actual)-velocity(expected)).length();
    check(position_error<1e-4&&velocity_error<1e-9,"Actual short heliocentric RK4 propagation agrees with independent analytic conic");
    check(sim.player()->runtime.value("lastEngineJets",Json::array()).empty()&&number(sim.player()->runtime,"lastMassFlowKgS")==0,"Unpowered solar coast invents no thrust");
    auto saved=sim.save();auto restored=flight(c);restored.restore(saved);
    check(state_to_json(restored.player()->state)==state_to_json(actual)&&restored.player()->frame=="sun","Solar root-inertial state/frame survive save restore");
    check(text(restored.scene_state(),"view")=="solar","Solar map scene survives save restore");
    evidence.push_back({{"case","solar-coast"},{"advancedSeconds",sim.time},{"positionErrorKm",position_error},{"velocityErrorKmS",velocity_error},{"initial",state_to_json(initial)},{"actual",state_to_json(actual)}});
}
void soi_exit(Catalog& c){
    auto sim=flight(c);const auto earth=body("earth",0),sun=body("sun",0);const double soi=celestial_soi_radius("earth");
    auto unit=Vec2d{earth.x-sun.x,earth.y-sun.y};unit=unit/unit.length();
    State initial{earth.x+unit.x*(soi-.5),earth.y+unit.y*(soi-.5),earth.vx+unit.x*2.,earth.vy+unit.y*2.,0,0,0};
    place(sim,initial);check(primary_body(initial)=="earth","Controlled SOI fixture begins just inside Earth SOI");
    State previous=initial;bool crossed=false;double worst_position_error=0,worst_velocity_step=0;
    for(int i=0;i<8;++i){
        sim.advance(.125);const auto actual=sim.player()->state;const double dt=actual.t-previous.t;
        const double residual=(position(actual)-position(previous)-velocity(previous)*dt).length(),dv=(velocity(actual)-velocity(previous)).length();
        worst_position_error=std::max(worst_position_error,residual);worst_velocity_step=std::max(worst_velocity_step,dv);
        check(dt>0&&residual<1e-4&&dv<1e-4,"Every actual SOI boundary step remains continuous in position and velocity");
        finite_state(actual,"SOI crossing");if(primary_body(actual)=="sun")crossed=true;previous=actual;deadline();
    }
    check(crossed&&primary_body(sim.player()->state)=="sun"&&sim.player()->frame=="sun","Actual finite advances leave Earth SOI and persist the solar gravity frame");
    near(sim.time,1.,1e-10,"SOI test simulates only one actual second");
    check(!sim.player()->crashed&&!sim.executing&&sim.player()->runtime.value("lastEngineJets",Json::array()).empty(),"SOI handoff needs neither teleport nor propulsion");
    evidence.push_back({{"case","earth-soi-exit"},{"earthSOIKm",soi},{"advancedSeconds",sim.time},{"worstPositionResidualKm",worst_position_error},{"worstVelocityStepKmS",worst_velocity_step},{"initial",state_to_json(initial)},{"actual",state_to_json(sim.player()->state)}});
}
void solar_node(Catalog& c){
    auto sim=flight(c);place(sim,solar_state());const auto initial=sim.player()->state;const auto parts=sim.player()->parts;
    auto node=maneuver_add_node(sim,2.);auto edited=maneuver_edit_node(sim,text(node,"id"),{{"prograde",.8},{"radial",.1}});
    check(flag(edited,"committed")&&text(edited["anchor"],"body")=="sun","Solar manual node can be added, edited and anchored to Sun");
    auto preview=maneuver_preview(sim,true);check(flag(preview,"solarPreview")&&preview["nodes"].size()==1,"Solar node uses analytic solar preview");
    const auto predicted_before=state_from_json(preview["nodes"][0]["before"]),predicted_after=state_from_json(preview["nodes"][0]["after"]);
    check(position(predicted_before).x==position(predicted_after).x&&position(predicted_before).y==position(predicted_after).y,"Preview impulse changes velocity without moving the node");
    near((velocity(predicted_after)-velocity(predicted_before)).length()*1000.,std::hypot(.8,.1),1e-8,"Solar preview respects node m/s units");
    check(state_to_json(sim.player()->state)==state_to_json(initial)&&sim.player()->parts==parts,"Planning leaves actual solar state and all stores untouched");
    const auto exported=maneuver_export_plan(sim,*sim.player());auto stored=sim.save();auto restored=flight(c);restored.restore(stored);
    check(maneuver_export_plan(restored,*restored.player())==exported,"Solar authored plan including anchors survives save restore exactly");
    const auto drive=sim.drive(*sim.player());const auto vector=preview["nodes"][0]["vector"];
    sim.player()->state.theta=wrap_angle(std::atan2(number(vector,"y"),number(vector,"x"))-std::atan2(number(drive,"fy"),number(drive,"fx")));sim.player()->hold_angle=sim.player()->state.theta;
    const auto burn=maneuver_burn_preview(sim,*sim.player(),preview);
    const auto& predicted=burn.at("legs").front();
    const auto before_start=state_to_json(sim.player()->state);const auto fuel_before=fuel(*sim.player());
    maneuver_execute(sim);check(sim.executing&&state_to_json(sim.player()->state)==before_start&&fuel(*sim.player())==fuel_before,"Enabling solar node execution does not teleport or consume fuel instantly");
    const auto coast_initial=sim.player()->state;bool fired=false;double peak_flow=0,peak_thrust=0;
    for(int i=0;i<160&&sim.executing;++i){
        sim.advance(.05);peak_flow=std::max(peak_flow,number(sim.player()->runtime,"lastMassFlowKgS"));peak_thrust=std::max(peak_thrust,number(sim.player()->runtime,"lastNetThrustN"));
        fired=fired||!sim.player()->runtime.value("lastEngineJets",Json::array()).empty();deadline();
    }
    check(number(predicted,"start")>0&&number(predicted,"end")>number(predicted,"start")&&
          std::abs(number(predicted,"end")-sim.time)<1.,"Short guidance finishes within one second of predicted cutoff");
    check(fired&&peak_flow>0&&peak_thrust>0,"Solar node executes real engine jets, mass flow and finite thrust");
    check(!sim.executing&&text(sim.nodes[0],"state")=="done","Short solar manual node actually completes without months of simulated coast");
    const double fuel_used=fuel_before-fuel(*sim.player()),delivered=std::hypot(number(sim.nodes[0],"deliveredX"),number(sim.nodes[0],"deliveredY"));
    check(fuel_used>0&&delivered>.4&&delivered<1.2,"Only actual finite impulse completes solar node and consumes physical fuel");
    const auto no_thrust=conic_state_at(coast_initial,sim.time,"sun");const double actual_dv=(velocity(sim.player()->state)-velocity(no_thrust)).length()*1000.;
    check(actual_dv>.4&&actual_dv<1.2,"Actual solar velocity changes by bounded delivered impulse, never by instant preview delta-v");
    evidence.push_back({{"case","solar-node"},{"displaySegmentCount",preview.value("displaySegments",Json::array()).size()},{"advancedSeconds",sim.time},{"fuelUsedKg",fuel_used},{"deliveredMS",delivered},{"actualDeltaVelocityMS",actual_dv},{"peakMassFlowKgS",peak_flow},{"peakThrustN",peak_thrust}});
    segments(preview,"sun","Solar manual preview");
    check(preview["displaySegments"].size()>=2&&flag(preview["displaySegments"].back(),"planned"),"Preview supplies both unburned and planned renderable solar arcs");
}
void transfer_estimates(Catalog& c){
    auto sim=flight(c);const auto before=sim.player()->to_json();
    for(const char* target:{"mars","venus","moon"}){
        auto plan=celestial_transfer_plan(sim,*sim.player(),target);
        check(flag(plan,"valid")&&flag(plan,"approximation")&&text(plan,"source")=="earth"&&text(plan,"target")==target,"Earth transfer returns an explicitly approximate valid estimate");
        check(plan["points"].size()==97&&number(plan,"timeOfFlightS")>0&&std::isfinite(number(plan,"departureDvMS")+number(plan,"captureDvMS")),"Transfer estimate retains finite budgets and 97 real conic points");
        double previous_epoch=-1;
        for(const auto& point:plan["points"]){
            const auto state=state_from_json(point);
            check(std::isfinite(state.x)&&std::isfinite(state.y)&&std::isfinite(state.vx)&&std::isfinite(state.vy)
                  &&std::isfinite(state.t)&&state.t>previous_epoch,"Every retained transfer point is finite and time ordered");
            previous_epoch=state.t;
        }
        segments(plan,text(plan,"central"),std::string("Earth-to-")+target+" estimate");
        check(plan["displaySegments"].size()==1&&flag(plan["displaySegments"][0],"planned")&&!flag(plan["displaySegments"][0],"closed"),"Transfer estimate supplies an open planned rendering segment");
        auto segment_start=state_from_json(plan["displaySegments"][0]["start"]),first=state_from_json(plan["points"].front()),last=state_from_json(plan["points"].back());
        check((position(segment_start)-position(first)).length()<1e-4,"Estimated render segment starts at the actual estimated conic origin");
        const auto endpoint=conic_state_at(segment_start,number(plan["displaySegments"][0],"endTime"),text(plan,"central"));
        check((position(endpoint)-position(last)).length()<1e-4,"Estimated render metadata reaches the same endpoint as the retained conic points");
        check(sim.player()->to_json()==before,"Transfer estimate never mutates actual state, fuel or runtime");
        evidence.push_back({{"case","earth-transfer-estimate"},{"target",target},{"reference",plan["central"]},{"departureDvMS",plan["departureDvMS"]},{"captureDvMS",plan["captureDvMS"]},{"availableDvMS",plan["availableDvMS"]},{"reachable",plan["reachable"]},{"timeOfFlightS",plan["timeOfFlightS"]}});deadline();
    }
    auto mars=celestial_transfer_plan(sim,*sim.player(),"mars");check(!flag(mars,"reachable"),"Epoch-zero default training ship genuinely lacks Earth-to-Mars fuel budget");
    bool refused=false;try{start_celestial_transfer(sim,"mars");}catch(const std::invalid_argument&){refused=true;}
    check(refused&&sim.player()->to_json()==before&&!sim.executing,"Unaffordable Earth-to-Mars start is rejected transactionally");
}
void transfer_start(Catalog& c){
    auto sim=flight(c);const auto& mars=require_celestial_body("mars");const double radius=mars.orbit_radius_km*.95;
    const double nominal=PI*std::sqrt(std::pow((radius+mars.orbit_radius_km)*.5,3)/require_celestial_body("sun").mu);
    const auto target=body("mars",nominal),sun=body("sun",nominal);const double phase=std::atan2(target.y-sun.y,target.x-sun.x)-PI+.001;
    place(sim,solar_state(radius,phase));check(primary_body(sim.player()->state)=="sun","Accepted transfer fixture begins in a genuine reconstructed heliocentric orbit");
    auto plan=celestial_transfer_plan(sim,*sim.player(),"mars");
    check(flag(plan,"reachable"),"Physical default ship can afford the controlled near-Mars heliocentric estimate without fuel cheats");
    auto retained=maneuver_add_node(sim,120.);maneuver_edit_node(sim,text(retained,"id"),{{"prograde",.8}});
    const auto impulse=plan["initialImpulseMS"],drive=sim.drive(*sim.player());
    sim.player()->state.theta=wrap_angle(std::atan2(number(impulse,"y"),number(impulse,"x"))-std::atan2(number(drive,"fy"),number(drive,"fx")));sim.player()->hold_angle=sim.player()->state.theta;
    const auto initial=sim.player()->state;const auto parts=sim.player()->parts;const double initial_fuel=fuel(*sim.player());
    start_celestial_transfer(sim,"mars");
    check(sim.executing&&flag(sim.player()->runtime["celestialTransfer"],"active"),"Affordable celestial transfer enters a real active mission");
    check(state_to_json(sim.player()->state)==state_to_json(initial)&&sim.player()->parts==parts&&fuel(*sim.player())==initial_fuel,"Accepted mission start changes no position, velocity or fuel");
    const auto mission=sim.player()->runtime["celestialTransfer"],authored=maneuver_export_plan(sim,*sim.player());
    auto saved=sim.save();auto restored=flight(c);restored.restore(saved);
    const bool mission_equal=restored.player()->runtime["celestialTransfer"]==mission,restored_executing=restored.executing;
    check(maneuver_export_plan(restored,*restored.player())==authored&&!flag(maneuver_plan(*restored.player()),"active"),"Starting/restoring mission preserves authored nodes while keeping their previous autopilot inactive");
    check(state_to_json(restored.player()->state)==state_to_json(initial)&&fuel(*restored.player())==initial_fuel,"Mission save restore neither teleports nor refills fuel");
    bool fired=false;double peak_flow=0;for(int i=0;i<4;++i){sim.advance(.05);fired=fired||!sim.player()->runtime.value("lastEngineJets",Json::array()).empty();peak_flow=std::max(peak_flow,number(sim.player()->runtime,"lastMassFlowKgS"));deadline();}
    const auto coast=conic_state_at(initial,sim.time,"sun");const double dv=(velocity(sim.player()->state)-velocity(coast)).length()*1000.;
    check(fired&&peak_flow>0&&fuel(*sim.player())<initial_fuel,"Actual celestial mission consumes real propellant through finite engine thrust");
    check(dv>0&&dv<10.&&sim.time<=.201,"Only a bounded 0.2-second real impulse is delivered, not the full estimated transfer velocity");
    check((position(sim.player()->state)-position(initial)).length()<velocity(initial).length()*.21+.01,"Accepted celestial transfer remains position-continuous during real short burn");
    check(number(sim.player()->runtime["celestialTransfer"],"deliveredDvMS")>0,"Mission records the actual delivered finite impulse");
    evidence.push_back({{"case","celestial-transfer-start"},{"fixture","Reconstructed near-Mars heliocentric orbit; not Earth departure or a user save"},{"departureDvMS",plan["departureDvMS"]},{"captureDvMS",plan["captureDvMS"]},{"availableDvMS",plan["availableDvMS"]},{"advancedSeconds",sim.time},{"fuelUsedKg",initial_fuel-fuel(*sim.player())},{"actualDeltaVelocityMS",dv},{"restoredMissionEqual",mission_equal},{"restoredExecuting",restored_executing}});
    check(mission_equal,"Active celestial mission restores target, phase, remaining impulse and plan exactly");
    check(restored_executing,"Restoring retained inactive manual nodes must not clear an active celestial mission's execution state");
}
void departure_map(Catalog& c){
    const auto earth=body("earth",0);
    const auto soi=celestial_soi_radius("earth");
    const auto source=circular_state("earth",400.,0.);
    const double r=earth.r+400.;
    // Both orbits are elliptic in an isolated two-body calculation. Only
    // the second reaches the SOI, before returning to Earth in that model.
    for(double ratio:{.95,1.05}){
        auto start=source;
        start.vy=earth.vy+std::sqrt(earth.mu*(2/r-2/(r+ratio*soi)));
        const auto el=orbital_elements(start,"earth");
        auto leg=planned_map_coast(start,"earth",INFINITY);
        check(!leg.path.impacted&&leg.exits_soi==(ratio>1.)&&leg.path.closed==(ratio<1.),"Bound orbit clipped only if apogee reaches the SOI");
        if(ratio<1.){
            near(leg.end.t,number(el,"period"),.01,"Complete long-period ellipse retained");
        }else{
            check(leg.end.t<number(el,"toApo"),"First outbound crossing precedes apoapsis");
            auto truncated=planned_map_coast(start,"earth",leg.end.t*.25);
            check(!truncated.exits_soi&&!truncated.path.closed,"An earlier burn caps the map before escape");
            near(truncated.end.t,leg.end.t*.25,.001,"Intermediate leg ends at the next maneuver epoch");
            const auto time=leg.end.t+86400.*15;
            const auto picked=planned_coast_state_at(start,time);
            const auto solar=conic_state_at(leg.end,time,celestial_root_id());
            near(std::hypot(picked.x-solar.x,picked.y-solar.y),0.,.001,"Solar picking and the map use the same patched coast");
        }
    }
    auto sim=flight(c);place(sim,circular_state("earth",400.,.35));
    const auto initial=state_to_json(sim.player()->state);
    const double fuel_before=fuel(*sim.player());
    const auto node=maneuver_add_node(sim,500.);
    maneuver_edit_node(sim,text(node,"id"),{{"prograde",3000.}});
    const auto preview=maneuver_preview(sim,true);
    const auto& segments=preview.at("displaySegments");
    check(segments.size()==2&&flag(segments.back(),"closed"),"400 km / 3000 m/s returns a closed post-burn segment");
    const auto end=number(segments.back(),"endTime");
    check(end>3*86400&&number(preview,"end")<7200,"Map independently covers the full multi-day period");
    check(state_to_json(sim.player()->state)==initial&&fuel(*sim.player())==fuel_before,"Preview leaves physical state and fuel unchanged");
    evidence.push_back({{"case","departure-map"},{"numericalEndS",number(preview,"end")},{"mapEndS",end}});
}
void finite_node_map(Catalog& c){
    auto sim=flight(c);
    place(sim,circular_state("earth",400.,.35));
    auto& ship=*sim.player();
    auto node=maneuver_add_node(sim,1900.);
    auto id=text(node,"id");
    auto temporary=maneuver_preview(sim,true);
    check(maneuver_burn_preview(sim,ship,temporary).at("legs").empty(),"Temporary location has no artificial thrust");
    maneuver_edit_node(sim,id,{{"prograde",3500.}});
    const auto impulse=maneuver_preview(sim,true);
    const auto initial=state_to_json(ship.state),plan=maneuver_plan(ship);
    const double before=fuel(ship);
    const auto prediction=maneuver_burn_preview(sim,ship,impulse);
    const auto hud=maneuver_hud_forecast(sim,true);
    check(hud.burn==prediction,"Shared HUD and full prediction agree on every powered and coast sample");
    check(!hud.data.contains("displayPoints")&&!hud.data.contains("displaySegments")&&!hud.data.contains("points"),
        "The visible powered route retains no duplicate impulse path");
    check(hud.data.at("power")==impulse.at("power")&&hud.data.at("unsafe")==impulse.at("unsafe"),
        "Map optimization preserves power and safety checks");
    const auto& leg=prediction.at("legs").at(0);
    const auto& track=leg.at("points");
    const auto first=state_from_json(track.front()),last=state_from_json(track.back());
    check(first.t==1900&&last.t>1900&&track.size()>100,"Powered arc starts at the selected node");
    check(state_to_json(first)==impulse.at("nodes").front().at("before"),"First planned sample is the unmodified inertial node state");
    const auto startSim=sim.time;
    auto ai=flight(c);place(ai,ship.state);
    const auto site=maneuver_add_node(ai,1900.);
    maneuver_edit_node(ai,text(site,"id"),{{"prograde",3500.}});
    maneuver_execute(ai);
    auto& pilot=*ai.player();
    pilot.hold_angle=pilot.state.theta=std::atan2(number(impulse["nodes"][0]["vector"],"y"),number(impulse["nodes"][0]["vector"],"x"));
    pilot.state.omega=0;
    for(double clock:{startSim,500.,1200.,1899.99}){
        ai.time=pilot.state.t=clock;
        check(number(manual_maneuver_control(ai,pilot,.01),"throttle")==0.,"AI cannot apply thrust before the node even when aligned");
    }
    ai.time=pilot.state.t=1900.;
    check(number(manual_maneuver_control(ai,pilot,.01),"throttle")>0.,"AI commands thrust at the node when already aligned");
    near(first.t,1900.,1e-6,"Ignition epoch is independent of burn duration");
    near(last.t-first.t,number(impulse.at("nodes").front(),"seconds"),1e-5,"Powered time agrees with the engine and RCS budget");
    check(leg.at("coast").front().at("start")==state_to_json(last),"The cutoff position and velocity are the start of the coast");
    Json integrated={{"finiteThrust",true},{"nodes",Json::array({{{"id",id},{"committed",true},{"reachable",true},
        {"seconds",last.t-first.t},{"point",{{"t",(first.t+last.t)*.5}}}}})},{"points",track}};
    const auto route=maneuver_burn_preview(sim,ship,integrated);
    check(route.at("legs").front().at("points")==track,"Already integrated burn samples are reused without a second impulse");
    check(state_to_json(ship.state)==initial&&plan==maneuver_plan(ship)&&before==fuel(ship)&&!sim.executing,"Displaying powered flight never consumes fuel or starts execution");
    // Independent fine-step quadrature with mass derived from the fuel budget.
    auto sample=first;
    const double m0=number(ship.stats,"massKg"),duration=last.t-first.t,used=number(leg,"fuelKg");
    const double flow=used/duration,velocity=3500./std::log(m0/(m0-used));
    const auto& v=impulse.at("nodes").front().at("remaining");
    const Vec2d direction{number(v,"x")/3500.,number(v,"y")/3500.};
    while(sample.t<last.t-1e-8)sample=rk4_thrust(sample,std::min(1.,last.t-sample.t),[&](double t){
        return direction*(velocity*flow/(m0-flow*(t-first.t))/1000.);
    });
    const double error=std::hypot(last.x-sample.x,last.y-sample.y);
    check(error<.01,"Predicted cutoff stays within 10 m of a one-second reference integration");
    const auto ideal=conic_state_at(state_from_json(impulse.at("nodes").front().at("after")),last.t,"earth");
    check(std::hypot(ideal.x-last.x,ideal.y-last.y)>100.,"Long finite burn visibly differs from applying all delta-v instantly");
    maneuver_edit_node(sim,id,{{"time",500.}});
    const auto late=maneuver_burn_preview(sim,ship,maneuver_preview(sim,true));
    near(number(late.at("legs").front(),"start"),500.,1e-6,"Long burns cannot move the prediction ahead of the selected node");
    maneuver_edit_node(sim,id,{{"time",2.},{"radial",2500.},{"prograde",0.}});
    auto immediate=maneuver_burn_preview(sim,ship,maneuver_preview(sim,true));
    check(flag(immediate["legs"][0],"late")&&number(immediate["legs"][0],"start")==2.,"Insufficient alignment time is reported without moving the node");
    maneuver_edit_node(sim,id,{{"time",500.}});
    maneuver_edit_node(sim,id,{{"prograde",10.},{"radial",0.}});
    maneuver_manual_align(sim,id);
    const double forward=ship.hold_angle;
    navigation_manual_takeover(sim,"manual throttle");
    near(wrap_angle(ship.hold_angle-forward),0,1e-8,"Throttle does not lose the commanded maneuver heading");
    maneuver_manual_align(sim,id,true);
    near(std::abs(wrap_angle(ship.hold_angle-forward)),PI,1e-8,"Anti-maneuver points exactly opposite the commanded thrust axis");
    check(!sim.engine_latched&&!sim.executing&&before==fuel(ship),"Both heading locks leave ignition manual");
    maneuver_edit_node(sim,id,{{"prograde",5.}});
    auto next=maneuver_add_node(sim,1800.,id);
    maneuver_edit_node(sim,text(next,"id"),{{"prograde",8.},{"radial",2.}});
    auto multi=maneuver_burn_preview(sim,ship,maneuver_preview(sim,true));
    check(maneuver_hud_forecast(sim).burn==multi,"Editing a later node replaces both the coast and powered HUD samples");
    const auto third=maneuver_add_node(sim,13000.,text(next,"id"));
    maneuver_edit_node(sim,text(third,"id"),{{"prograde",12.},{"radial",1.}});
    const auto detailed=maneuver_preview(sim,true);
    const auto three=maneuver_hud_forecast(sim);
    check(three.burn.at("legs").size()==3&&three.burn==maneuver_burn_preview(sim,ship,detailed)&&
        three.data.at("power")==detailed.at("power"),"Three-node HUD matches the detailed flight planner");
    check(multi.at("legs").size()==2,"Two committed nodes produce two powered legs");
    near(number(multi["legs"][0]["coast"].back(),"endTime"),number(multi["legs"][1],"start"),.01,"Coast ends at the next ignition");
    evidence.push_back({{"case","finite-node-map"},{"samples",track.size()},{"ignition",first.t},{"cutoff",last.t},{"cutoffErrorMeters",error*1000},{"fuelKg",used}});
}
void finite_preview(Catalog& c){
    auto sim=flight(c);Ship target=*sim.player();target.id="p-solar-nav-target";target.name="Controlled friendly navigation target";target.faction="friendly";target.state.x+=1.;sim.ships.push_back(target);sim.target_id="ship:"+target.id;
    auto first=maneuver_add_node(sim,40.);maneuver_edit_node(sim,text(first,"id"),{{"prograde",2.}});
    auto last=maneuver_add_node(sim,90.,text(first,"id"));maneuver_edit_node(sim,text(last,"id"),{{"prograde",-2.}});
    auto& plan=maneuver_plan(*sim.player());plan["objective"]="fastest";plan["arrivalTime"]=90.;plan["targetKey"]=sim.target_id;plan["corrected"]=false;
    const auto state=state_to_json(sim.player()->state),parts=sim.player()->parts;auto preview=maneuver_preview(sim,true);
    check(std::hypot(sim.player()->state.x,sim.player()->state.y)>1e8,"Finite-preview regression fixture uses real solar root coordinates beyond the old geocentric cutoff");
    check(preview["points"].size()>10&&preview["nodes"].size()==2,"Fastest route provides two nodes and finite-thrust samples");
    const auto& point=preview["nodes"][1]["point"];
    evidence.push_back({{"case","finite-preview"},{"rootRadiusKm",std::hypot(sim.player()->state.x,sim.player()->state.y)},{"lastSampleEpoch",preview["points"].back()["t"]},{"arrivalBurnMiddleEpoch",point["t"]},{"sampleCount",preview["points"].size()}});
    near(number(preview["points"].back(),"t"),90.,1e-7,"Fastest preview reaches the finite final-burn epoch instead of silently falling back to impulsive full-orbit samples");
    check(number(point,"t")<90.&&number(point,"t")>80.,"Arrival node display uses the middle of a real finite burn");
    check(state_to_json(sim.player()->state)==state&&sim.player()->parts==parts,"Finite-thrust forecast remains read-only for actual state and resources");
}
}
int main(int argc,char** argv){
    std::string data="godot/data",output,selected;
    for(int i=1;i<argc;++i){const std::string arg=argv[i];if(arg=="--output"&&i+1<argc)output=argv[++i];else if(arg=="--case"&&i+1<argc)selected=argv[++i];else data=arg;}
    Json report={{"test","test_solar_navigation"},{"version",APP_VERSION},{"passed",false},{"tests",Json::array()},
        {"scope","Controlled reconstructed core fixtures: short actual solar flight/SOI handoff/finite burns, analytic render metadata, transactional starts and save restore. No GUI, full interplanetary arrival, performance or FPS claim."}};
    try{
        Catalog catalog;catalog.load(data);
        const std::vector<std::pair<std::string,void(*)(Catalog&)>> cases={{"solar-coast",solar_coast},{"departure-map",departure_map},{"finite-node-map",finite_node_map},{"earth-soi-exit",soi_exit},{"solar-node",solar_node},{"earth-transfer-estimates",transfer_estimates},{"celestial-transfer-start",transfer_start},{"finite-preview",finite_preview}};
        for(const auto& item:cases)if(selected.empty()||selected==item.first){
            Json row={{"case",item.first},{"passed",false}};const int before=assertions;
            try{deadline();item.second(catalog);row["passed"]=true;}catch(const std::exception& e){row["error"]=e.what();}
            row["assertions"]=assertions-before;report["tests"].push_back(row);
        }
        check(!report["tests"].empty(),"Requested known navigation test cases");report["passed"]=true;
        for(const auto& row:report["tests"])if(!flag(row,"passed"))report["passed"]=false;
    }catch(const std::exception& e){report["error"]=e.what();}
    report["assertions"]=assertions;report["evidence"]=evidence;
    if(!output.empty()){std::ofstream stream(output);if(!stream){std::cerr<<"Cannot write report: "<<output<<"\n";return 2;}stream<<report.dump(2)<<"\n";}
    std::cout<<report.dump(2)<<"\n";return flag(report,"passed")?0:1;
}
