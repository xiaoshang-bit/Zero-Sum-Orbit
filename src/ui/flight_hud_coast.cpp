#include "flight_hud_shared.hpp"
#include "core/navigation.hpp"

using namespace moonflight;
namespace godot {
void MoonFlightApp::update_flight_coast_warp(){
    if(!sim)return;
    const bool owns_warp=bool(get_meta("flight_coast_owns_warp",false));
    const double original=double(get_meta("flight_coast_original_warp",1.));
    const double assigned=double(get_meta("flight_coast_assigned_warp",1.));
    auto restore=[&]{
        // A manual choice of time multiplier wins over the automatic scheduler.
        // Restore only the value that this scheduler still owns.
        if(owns_warp&&sim->warp==assigned)sim->warp=original;
        set_meta("flight_coast_owns_warp",false);
    };
    auto* ship=sim->player();
    if(page!="flight"||!sim->controlled_kkv_id.empty()||!ship||sim->paused||!sim->controllable(*ship)){restore();return;}
    const auto& plan=maneuver_plan(*ship);
    if(!flag(plan,"coastWarp",true)||!flag(plan,"active")||!flag(plan,"manual")||!sim->executing||sim->engine_latched||number(ship->runtime,"lastNetThrustN")>0||!flight_keys.empty()){
        restore();set_meta("flight_coast_manual_override",false);return;
    }
    // Respect a multiplier changed from the selector or keyboard until this
    // maneuver leaves its current coast segment.
    if(owns_warp&&sim->warp!=assigned){set_meta("flight_coast_owns_warp",false);set_meta("flight_coast_manual_override",true);return;}
    if(bool(get_meta("flight_coast_manual_override",false)))return;
    if(text(plan,"status")!="滑行等待节点"){restore();return;}
    const Json* next=nullptr;
    if(plan.contains("nodes"))for(const auto& node:plan["nodes"]){
        if(text(node,"state")!="done"&&text(node,"state")!="missed"&&flag(node,"committed",node.contains("vector")||std::hypot(number(node,"prograde"),number(node,"radial"))>=.01)){next=&node;break;}
    }
    if(!next||text(*next,"state")=="executing"){restore();return;}
    double dv=std::hypot(number(*next,"prograde"),number(*next,"radial"));
    if(next->contains("vector")&&(*next)["vector"].is_object())dv=std::hypot(number((*next)["vector"],"x")-number(*next,"deliveredX"),number((*next)["vector"],"y")-number(*next,"deliveredY"));
    const auto drive=sim->drive(*ship);const double acceleration=number(drive,"netThrustN")/std::max(1.,number(ship->stats,"massKg"));
    if(acceleration<=0){restore();return;}
    // Allow finite-duration firing plus the core's attitude-alignment lead.
    // Stop well before that boundary, even after a delayed frame of 250 ms.
    const double ignition=number(*next,"time")-dv/acceleration*.5;
    const double remaining=ignition-sim->time;
    const double guard=std::max(180.,sim->warp*.25+60.);
    if(remaining<=guard){restore();return;}
    double requested=1.;
    for(double candidate:{10.,100.,1000.}){
        if(remaining>std::max(180.,candidate*.25+60.)+120.)requested=candidate;
    }
    for(double candidate:{10000.,100000.,1000000.}){
        if(remaining>candidate*2.0+300.)requested=candidate;
    }
    // Never reduce a user-selected multiplier during an automatic coast.
    const double user_warp=owns_warp?original:sim->warp;
    if(requested<=user_warp){restore();return;}
    if(!owns_warp)set_meta("flight_coast_original_warp",sim->warp);
    sim->set_warp_request(requested);set_meta("flight_coast_assigned_warp",requested);set_meta("flight_coast_owns_warp",true);
}
}
