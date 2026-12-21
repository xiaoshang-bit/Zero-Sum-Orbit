#include "flight_hud_shared.hpp"
#include "core/navigation.hpp"
#include "core/systems.hpp"

using namespace moonflight;
namespace godot {
bool MoonFlightApp::proxy_pilot_available() const {
    if(page!="flight"||!sim||!sim->controlled_kkv_id.empty())return false;
    const auto* ship=sim->player();
    return ship&&friendly_ai_proxy_enabled(*ship)&&!ship->crashed;
}

bool MoonFlightApp::proxy_warp_interruptible() const {
    return bool(get_meta("flight_coast_owns_warp",false))&&proxy_pilot_available()&&
        sim->warp==double(get_meta("flight_coast_assigned_warp",1.));
}

// Only the automatic scheduler's high warp may be interrupted by a pilot key.
// A user-selected high warp keeps its existing control lock.
void MoonFlightApp::interrupt_proxy_coast(){
    if(!proxy_warp_interruptible())return;
    sim->set_warp_request(std::min(1.,double(get_meta("flight_coast_original_warp",1.))));
    set_meta("flight_coast_owns_warp",false);
}

void MoonFlightApp::release_proxy_input(){
    pilot_slider_held=pilot_trim_powered=pilot_button_burn=false;
    if(!sim)return;
    sim->pilot_attitude.clear();
    if(!proxy_pilot_available())return;
    flight_keys.clear();
    sim->engine_latched=false;
    sim->input_turn=sim->input_axial=sim->input_lateral=0.;
    sim->player()->runtime["brake"]=false;
    set_meta("keyboard_started_engine",false);
}

bool MoonFlightApp::proxy_input_action(const std::string& c){
    const bool proxy=proxy_pilot_available();
    if(c.rfind("pilot_",0)!=0){
        if(!proxy)return false;
        // A normal Button also emits pressed on release. Never latch the
        // manual mode or call full takeover after the momentary action.
        if(c=="engine"||c.rfind("mode:",0)==0){
            refresh_attitude_controls();
            return true;
        }
        if(c.rfind("rcs_hold:",0)==0||c=="translation")interrupt_proxy_coast();
        return false;
    }
    if(!proxy)return true;
    if(c=="pilot_release")sim->pilot_attitude.clear();
    else if(c=="pilot_engine_up")pilot_button_burn=false;
    else if(c=="pilot_trim_end")pilot_slider_held=false;
    else{
        if(sim->paused||!sim->controllable(*sim->player()))return true;
        interrupt_proxy_coast();
        if(sim->player_controls_locked())return true;
        if(c.rfind("pilot_mode:",0)==0){
            sim->pilot_attitude=c.substr(11);
            sim->pilot_hold_angle=sim->player()->state.theta;
        }else if(c=="pilot_engine_down")pilot_button_burn=true;
        else if(c=="pilot_trim_begin")pilot_slider_held=true;
    }
    update_flight_keys();
    return true;
}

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
    const bool editing=bool(get_meta("navigation_dragging",false))&&map_view;
    if(proxy_pilot_available()&&(sim->pilot_override()||!flight_keys.empty()||pilot_slider_held||editing)){
        interrupt_proxy_coast();
        return;
    }
    const auto& plan=maneuver_plan(*ship);
    if(!flag(plan,"coastWarp",true)||!flag(plan,"active")||!flag(plan,"manual")||!sim->executing){
        restore();set_meta("flight_coast_manual_override",false);return;
    }
    // One physics step can still report the hand-flown burn after release.
    // That must not erase the player's manual speed selection.
    if(sim->engine_latched||number(ship->runtime,"lastNetThrustN")>0||!flight_keys.empty()){restore();return;}
    // Both the selector and the keyboard explicitly set manual_override.
    // A safety cap applied by Simulation::tick is not a manual selection.
    if(bool(get_meta("flight_coast_manual_override",false)))return;
    if(owns_warp&&sim->warp!=assigned){
        const auto reason=sim->warp_limit_reason();
        if(reason=="crash-orbit"||reason=="incoming-kkv")return;
        // Re-evaluate the automatic request below after a temporary cap.
    }
    const Json* next=nullptr;
    if(plan.contains("nodes"))for(const auto& node:plan["nodes"]){
        if(text(node,"state")!="done"&&text(node,"state")!="missed"&&flag(node,"committed",node.contains("vector")||std::hypot(number(node,"prograde"),number(node,"radial"))>=.01)){next=&node;break;}
    }
    if(!next||text(*next,"state")=="executing"){restore();return;}
    const double remaining=maneuver_coast_seconds(*sim,*ship,plan,*next);
    // A frame can take up to 0.25 s. Leave extra room for the smoothed
    // deceleration at high warp. The simulation applies 10x and 1x immediately.
    double requested=1.;
    if(remaining>5.)requested=10.;
    if(remaining>50.)requested=100.;
    if(remaining>600.)requested=1000.;
    for(double candidate:{10000.,100000.,1000000.}){
        if(remaining>candidate*2.0+300.)requested=candidate;
    }
    // Never reduce a user-selected multiplier during an automatic coast.
    const double user_warp=owns_warp?original:sim->warp;
    if(requested<=1.||requested<=user_warp){restore();return;}
    if(!owns_warp)set_meta("flight_coast_original_warp",sim->warp);
    if(sim->warp!=requested)sim->set_warp_request(requested);
    set_meta("flight_coast_assigned_warp",requested);set_meta("flight_coast_owns_warp",true);
}
}
