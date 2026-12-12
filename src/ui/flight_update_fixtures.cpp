#include "fleet_agent_ui.hpp"
#include "flight_update_fixtures.hpp"
#include "flight_render_bounds.hpp"
#include "godot/app.hpp"
#include "core/systems.hpp"
#include "core/armor_frame.hpp"
#include <godot_cpp/classes/check_box.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <stdexcept>
using namespace moonflight;
namespace godot {
bool apply_flight_update_fixture(MoonFlightApp& app,const String& command){
    if(apply_fleet_agent_fixture(app,command))return true;
    if(command=="fixture:dev54-flight-escape"){
        app.editor->set_blueprint(app.catalog->presets.at(0));app.action("launch");app.sim->paused=false;app.paused_before_menu=false;
        const auto state=state_to_json(app.sim->player()->state);const auto ships=app.sim->ships.size();const double time=app.sim->time;
        Ref<InputEventKey> key;key.instantiate();key->set_physical_keycode(KEY_ESCAPE);key->set_pressed(true);
        // Capture actions run before the material-loading overlay finishes.
        // Exercise the ready-flight input context; normal loading still blocks input.
        {struct ReadyInput {bool& loading;bool saved;~ReadyInput(){loading=saved;}} ready{app.startup_loading,app.startup_loading};app.startup_loading=false;app._unhandled_input(key);}
        if(app.page!="settings"||!app.sim->paused||String(app.get_meta("settings_origin",String()))!="flight"||app.sim->ships.size()!=ships||state_to_json(app.sim->player()->state)!=state||app.sim->time!=time)throw std::runtime_error("Flight Escape must open settings and pause the existing flight");
        app.set_meta("fixture_verification",String::utf8(Json{{"case","fixture:dev54-flight-escape"},{"actualEscapeKeyEvent",true},{"normalLaunchAction",true},{"origin","flight"},{"destination","settings"},{"runningFlightPaused",true},{"worldPreserved",true},{"shipCount",ships}}.dump().c_str()));return true;
    }
    if(command=="fixture:dev19-newgame"){
        app.editor->set_blueprint(app.catalog->presets.at(0));app.sim->reset(app.editor->blueprint,true);app.started=true;app.sim->paused=true;app.map_view=true;app.map_focus="earth";app.span_km=23000;app.camera={};app.flight_part_id.clear();app.flight_drawer="";app.page="flight";app.rebuild();
        Json counts{{"friendly",0},{"enemy",0},{"neutral",0}};for(const auto& ship:app.sim->ships)counts[ship.faction]=counts.value(ship.faction,0)+1;
        if(counts["friendly"]!=1||counts["enemy"]!=2||counts["neutral"]!=4)throw std::runtime_error("Unexpected actual new-game fleet factions");
        app.set_meta("fixture_verification",String::utf8(Json{{"case","fixture:dev19-newgame"},{"actualRuntimeShipCounts",counts},{"actualRuntimeShips",app.sim->ships.size()},{"playerId",app.sim->player_id},{"explicitDefaultReset",true}}.dump().c_str()));return true;
    }
    if(command=="fixture:dev18-loading"){app.set_meta("capture_startup_loading",true);return true;}
    if(command!="fixture:dev18-flight-max-zoom"&&command!="fixture:dev18-lab-laser"&&command!="fixture:dev18-lab-gun")return false;
    if(command.begins_with("fixture:dev18-lab-")){
        app.lab_parameters["mode"]=command.ends_with("laser")?"laser":"impact";app.lab_parameters["kind"]="railgun";app.page="lab";app.rebuild();return true;
    }
    auto tank=app.catalog->default_part("tank-medium","p-zoom-long-tank");tank["size"]={{"width",20.},{"height",3.}};
    auto frame=app.catalog->default_part("armor-frame","p-zoom-frame");fit_armor_frame(*app.catalog,frame,tank);frame["armor"]=Json::array({{{"id","a-zoom"},{"materialId","M-14"},{"thicknessMm",5},{"gapMm",0}}});
    app.editor->set_blueprint({{"name","最大缩放 · 中心移出屏幕后船体仍可见"},{"rootId",tank["id"]},{"parts",Json::array({tank,frame})}});app.sim->reset(app.editor->blueprint,false);app.sim->player()->state.theta=0.;app.sim->player()->state.omega=0.;app.started=true;app.sim->paused=true;app.map_view=false;app.camera={8,0};app.ship_scale=300;app.page="flight";app.rebuild();
    app.set_meta("fixture_verification",String::utf8(Json{{"case","maximum flight zoom with on-screen hull and offscreen centre"},{"pixelsPerM",300},{"cameraOffsetM",8},{"radiusM",number(app.sim->player()->stats,"radius")},{"oldFixedCenterCullWouldReject",true}}.dump().c_str()));return true;
}
Json flight_update_self_test(MoonFlightApp* app){
    int assertions=0;auto require=[&](bool yes,const char* why){++assertions;if(!yes)throw std::runtime_error(std::string("Flight update: ")+why);};
    require(app&&app->sim&&app->editor,"application is initialized");
    require(flag(app->lab_parameters,"continuousLaser")&&text(app->lab_parameters,"fireMode")=="continuous","new laboratory defaults enable continuous beam and gun fire");
    require(flight_hull_visible({-1500,450},{1600,900},10,300),"maximum zoom retains on-screen hull with centre beyond old fixed padding");
    require(!flight_hull_visible({-1500,450},{1600,900},10,1),"fully off-screen small hull is still culled");
    require(flight_hull_visible({800,-1200},{1600,900},6,300),"vertical offscreen centre retains tall visible hull");
    const auto old_page=app->page;const auto old_lab=app->lab_parameters;
    auto restore=[&]{app->lab_parameters=old_lab;app->page=old_page;app->rebuild();};
    try{
        app->page="lab";app->lab_parameters["mode"]="impact";app->lab_parameters["kind"]="railgun";app->rebuild();
        auto* gun=Object::cast_to<OptionButton>(app->screen->find_child("LabChoice_fireMode",true,false));require(gun&&gun->get_selected()==1,"native gun selector defaults to continuous");
        app->lab_parameters["mode"]="laser";app->rebuild();auto* laser=Object::cast_to<CheckBox>(app->screen->find_child("LabContinuousLaser",true,false));require(laser&&laser->is_pressed(),"native laser checkbox defaults to continuous irradiation");
        app->lab_parameters["continuousLaser"]=false;app->rebuild();laser=Object::cast_to<CheckBox>(app->screen->find_child("LabContinuousLaser",true,false));require(laser&&!laser->is_pressed(),"explicit finite laser selection survives rebuild");
        app->page="flight";app->rebuild();require(!app->has_meta("flight_acceleration_caption"),"unused acceleration telemetry no longer exists beside throttle");
        restore();return {{"passed",true},{"assertions",assertions},{"scope","native laboratory default controls, explicit finite override, throttle HUD removal and conservative maximum-zoom visibility"}};
    }catch(...){restore();throw;}
}
}
