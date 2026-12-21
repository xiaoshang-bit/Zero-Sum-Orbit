#include "orbit_display_fixtures.hpp"
#include "orbit_display.hpp"
#include "godot/app.hpp"
#include "core/systems.hpp"
#include "core/navigation.hpp"
#include <stdexcept>
using namespace moonflight;
namespace godot {
bool apply_orbit_display_fixture(MoonFlightApp& app,const std::string& command){
    const auto requested=command.rfind("fixture:",0)==0?command.substr(8):command;
    const bool escape=requested=="dev83-plan-escape"||requested=="dev83-plan-sun";
    const bool close_node=requested=="dev85-node";
    const bool burn_case=close_node||requested=="dev84-burn"||requested=="dev84-late"||requested=="dev84-wide";
    const bool long_orbit=burn_case||requested=="dev83-plan-near"||requested=="dev83-plan-full"||escape;
    if(long_orbit||requested=="dev80-plan-earth"||requested=="dev80-plan-solar"||requested=="dev80-transfer-mars"){
        const bool solar=requested=="dev80-plan-solar",transfer=requested=="dev80-transfer-mars";
        app.editor->set_blueprint(app.catalog->presets.at(0));app.sim->systems_step=update_systems;app.sim->reset(app.editor->blueprint,false);
        auto& own=*app.sim->player();own.state=circular_state(solar?celestial_root_id():"earth",solar?1e8:400.,.35);own.state.omega=0.;own.frame=solar?celestial_root_id():"earth";
        app.sim->paused=true;app.sim->engine_latched=app.sim->fire_latched=false;app.sim->refresh_ship_stats(own);app.sim->refresh_prediction();
        app.started=true;app.page="flight";app.map_view=true;app.map_focus="body:"+(solar?celestial_root_id():std::string("earth"));app.span_km=solar?3e8:19000.;app.camera={};app.flight_drawer="";app.flight_keys.clear();
        app.preferences["showOrbit"]=true;app.preferences["showApsides"]=true;app.preferences["showPerformance"]=false;app.set_meta("navigation_selected",true);
        if(long_orbit){
            app.span_km=requested=="dev83-plan-near"?80000.:escape?4e6:4.8e5;
            if(requested=="dev83-plan-sun"){app.map_focus="body:"+celestial_root_id();app.span_km=5e8;}
            if(burn_case)app.span_km=requested=="dev84-wide"?120000.:25000.;
            if(close_node){app.span_km=8000.;app.camera={1800.,4950.};}
            auto node=maneuver_add_node(*app.sim,app.sim->time+(close_node?700.:burn_case&&requested!="dev84-late"?1900.:500.));
            maneuver_edit_node(*app.sim,text(node,"id"),{{"prograde",escape||burn_case?3500.:3000.},{"radial",0.}});
            if(!burn_case)maneuver_plan(own)["selectedId"]=nullptr;
        }else if(!transfer){auto node=maneuver_add_node(*app.sim,app.sim->time+(solar?120000.:120.));maneuver_edit_node(*app.sim,text(node,"id"),{{"prograde",250.},{"radial",40.}});}
        app.rebuild();
        if(transfer){app.set_meta("transfer_planet_ids",String("[\"mars\"]"));app.set_meta("transfer_planet_index",int64_t(0));app.navigation_action("transfer_plan");}
        app.set_meta("fixture_verification",String::utf8(Json{{"case",requested},{"physicalState",state_to_json(own.state)},{"reference",own.frame},{"nodes",app.sim->nodes},{"transferPreview",transfer},{"paused",true},{"realPlanEntry",transfer?"navigation_action transfer_plan":"maneuver_add_node / maneuver_edit_node"},{"fuelBypass",false},{"scope","Frozen legal planning/screen geometry fixture; no execution, fuel sufficiency or real-time flight claim"}}.dump().c_str()));
        return true;
    }
    const auto kind=command.rfind("fixture:",0)==0?command.substr(8):command;const bool circle=kind=="dev48-orbit-circle",eccentric=kind=="dev48-orbit-eccentric",burn=kind=="dev48-orbit-burn",moon=kind=="dev48-orbit-moon";
    if(!circle&&!eccentric&&!burn&&!moon)return false;
    app.editor->set_blueprint(app.catalog->presets.at(0));app.sim->systems_step=update_systems;app.sim->reset(app.editor->blueprint,false);auto& own=*app.sim->player();
    own.state=circular_state(moon?"moon":"earth",moon?100:400,.35);own.state.omega=0;
    if(eccentric){const auto focus=body("earth",0);const double e=.06,nu=.5,argument=.35,p=(R_EARTH+400)*(1+e),radius=p/(1+e*std::cos(nu)),speed=std::sqrt(MU_EARTH/p);const auto point=rotate({radius*std::cos(nu),radius*std::sin(nu)},argument),velocity=rotate({-speed*std::sin(nu),speed*(e+std::cos(nu))},argument);own.state.x=focus.x+point.x;own.state.y=focus.y+point.y;own.state.vx=focus.vx+velocity.x;own.state.vy=focus.vy+velocity.y;}
    const auto focus=body(moon?"moon":"earth",own.state.t);own.state.theta=std::atan2(own.state.vy-focus.vy,own.state.vx-focus.vx);own.hold_angle=own.state.theta;
    app.sim->mode="manual";app.sim->input_turn=app.sim->input_axial=app.sim->input_lateral=0;app.sim->warp=1;app.sim->throttle=1;app.sim->engine_latched=burn;app.sim->paused=!burn;app.sim->refresh_ship_stats(own);app.sim->refresh_prediction();
    if(burn&&number(app.sim->drive(own,app.sim->throttle),"netThrustN")<=0)throw std::runtime_error("Orbit burn fixture requires a fueled engine above its minimum throttle");
    app.started=true;app.page="flight";app.map_view=true;app.map_focus=moon?"moon":"earth";app.span_km=moon?6000.:19000.;app.camera={};app.flight_drawer="";app.flight_part_id.clear();app.flight_keys.clear();app.paused_before_menu=!burn;app.preferences["showOrbit"]=true;app.preferences["showApsides"]=true;
    const auto ap=orbit_display_apsides(own.state,own.state.t,900./app.span_km);if((circle||moon)&&ap.resolved||eccentric&&!ap.resolved)throw std::runtime_error("Orbit display fixture has an unexpected physical apsis definition");
    if(burn)app.set_meta("capture_ui_min_frame",app.process_count+130);
    app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"physicalState",state_to_json(own.state)},{"stateSource","normal current initialized vessel and true osculating conic"},{"paused",!burn},{"mainEngineBurningRequested",burn},{"apsidesInitiallyResolved",ap.resolved},{"spanKm",app.span_km},{"minimumAdditionalProcessFrames",burn?130:0},{"scope","Physical reference circle/eccentric/local-Moon or actual running main-engine burn. Live orbit_display_stats are collected separately from the real map draw."}}.dump().c_str()));app.rebuild();return true;
}
}
