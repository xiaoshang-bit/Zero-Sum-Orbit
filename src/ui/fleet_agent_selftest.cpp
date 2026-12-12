#include "fleet_agent_ui.hpp"
#include "flight_hud_shared.hpp"
#include "core/default_fleet.hpp"
#include "core/systems.hpp"
#include <stdexcept>
using namespace moonflight;
namespace godot {
bool apply_fleet_agent_fixture(MoonFlightApp& app,const String& command){
    const bool orbit19=command=="fixture:dev19-orbit-background"||command=="fixture:dev19-orbit-picked"||command=="fixture:dev19-orbit-target"||command=="fixture:dev19-orbit-both",switch19=command=="fixture:dev19-ai-switch-preserve";
    if(command!="fixture:dev18-ai-map"&&command!="fixture:dev18-ai-frame"&&command!="fixture:dev18-ai-paused"&&!orbit19&&!switch19)return false;
    app.sim->systems_step=update_systems;app.sim->reset(app.catalog->presets.at(0),false);
    for(auto cheat:{"infiniteElectricity","infiniteFuel","indestructible","neverOverheat"})app.sim->settings[cheat]=false;
    // Slight eccentricity places a real Pe point away from the ship arrow.
    // All four vessels then remain visible above the compact planning HUD.
    auto& own=app.sim->player()->state;const auto earth=body("earth",app.sim->time);const double eccentricity=.005,nu=-.008,argument=.35-nu,p=(R_EARTH+400)*(1+eccentricity),radius=p/(1+eccentricity*std::cos(nu)),speed=std::sqrt(MU_EARTH/p);
    const auto position=rotate({radius*std::cos(nu),radius*std::sin(nu)},argument),velocity=rotate({-speed*std::sin(nu),speed*(eccentricity+std::cos(nu))},argument);own.x=earth.x+position.x;own.y=earth.y+position.y;own.vx=earth.vx+velocity.x;own.vy=earth.vy+velocity.y;own.theta=own.omega=0;app.sim->player()->hold_angle=0;
    const auto original=*app.sim->player();
    for(int index=0;index<3;++index){auto bp=instantiate_default_vessel(app.catalog->presets.at(0),"p-ai-fixture-"+std::to_string(index));Simulation initialized(app.catalog.get());initialized.systems_step=update_systems;initialized.reset(bp,false);Ship ally=*initialized.player();ally.name=index==2?"手动 3":"AI "+std::to_string(index+1);ally.state=original.state;ally.state.x+=(index+1)*18;ally.state.y+=index==1?-20:20;ally.state.theta=(index+1)*PI/4;ally.hold_angle=ally.state.theta;ally.runtime["origin"]="ai-fixture";app.sim->ships.push_back(std::move(ally));}
    set_friendly_ai_proxy(*app.sim,app.sim->ships[1].id,true);set_friendly_ai_proxy(*app.sim,app.sim->ships[2].id,true);
    if(command!="fixture:dev18-ai-map"&&!orbit19&&!switch19)set_friendly_ai_proxy(*app.sim,app.sim->player_id,true);
    // Exercise real resource/health/crew updates. A design JSON is not a live
    // Ship; cloning it directly previously destroyed its health-less parts.
    app.sim->paused=false;app.sim->advance(.5);
    for(int index:{1,2})if(!friendly_ai_proxy_enabled(app.sim->ships[index]))throw std::runtime_error("AI visual fixture lost its real initialized background pilot after 0.5s");
    if(switch19){const auto previous=app.sim->player_id;app.sim->switch_player(app.sim->ships[1].id);if(friendly_ai_proxy_enabled(*app.sim->ship(previous))||!friendly_ai_proxy_enabled(*app.sim->player()))throw std::runtime_error("Selecting a vessel changed an explicit friendly pilot switch");}
    app.sim->paused=command=="fixture:dev18-ai-paused"||orbit19||switch19;app.sim->refresh_prediction();
    if(command=="fixture:dev19-orbit-target"||command=="fixture:dev19-orbit-both")app.sim->target_id="ship:"+app.sim->ships[2].id;
    app.started=true;app.page="flight";app.map_view=true;app.map_focus="ship";app.camera={0,-70};app.span_km=300;app.flight_drawer="";app.flight_part_id="";app.flight_keys.clear();app.rebuild();
    if(command=="fixture:dev19-orbit-picked"||command=="fixture:dev19-orbit-both"){app.canvas->set_size(app.get_size());app.show_contact_menu(flight_ui::s("ship:"+app.sim->ships[1].id),{600,190},app.canvas);}
    const auto picked=flight_ui::raw(app.get_meta("flight_contact_key",String()));
    Json markers=Json::array();for(const auto& ship:app.sim->ships)markers.push_back({{"shipId",ship.id},{"ai",friendly_ai_proxy_enabled(ship)},{"color",friendly_ai_proxy_enabled(ship)?"green":"white"},{"shape","player-arrow"},{"headingRad",ship.state.theta},{"orbitHighlighted",friendly_orbit_highlighted(*app.sim,ship.id,picked)},{"orbitAlpha",friendly_orbit_ink(*app.sim,ship.id,picked).a}});
    app.set_meta("fixture_verification",flight_ui::s(Json{{"case",command.utf8().get_data()},{"markers",markers},{"borderPixels",3},{"paused",app.sim->paused},{"borderColor",app.sim->paused?"red":friendly_ai_proxy_enabled(*app.sim->player())?"green":"none"},{"realUnpausedVerificationS",.5},{"resourceCheats",false},{"initialization","normal Simulation.reset with full live health, crew and resources"}}.dump()));return true;
}
Json fleet_agent_ui_self_test(MoonFlightApp* app){
    int count=0;auto require=[&](bool yes,const char* message){++count;if(!yes)throw std::runtime_error(std::string("Friendly pilot UI: ")+message);};
    require(app&&app->sim&&app->catalog,"initialized application");
    auto original_sim=std::move(app->sim);const auto old_page=app->page,old_drawer=app->flight_drawer;const auto old_part=app->flight_part_id,old_focus=app->map_focus;const auto old_keys=app->flight_keys;const auto old_camera=app->camera;const auto old_size=app->get_size();const bool old_started=app->started,old_map=app->map_view;const auto old_span=app->span_km;
    const bool had_fixture=app->has_meta("fixture_verification");Variant old_fixture=had_fixture?app->get_meta("fixture_verification"):Variant();
    auto restore=[&]{app->sim=std::move(original_sim);app->page=old_page;app->flight_drawer=old_drawer;app->flight_part_id=old_part;app->map_focus=old_focus;app->flight_keys=old_keys;app->camera=old_camera;app->set_size(old_size);app->started=old_started;app->map_view=old_map;app->span_km=old_span;if(had_fixture)app->set_meta("fixture_verification",old_fixture);else app->remove_meta("fixture_verification");app->rebuild();};
    try{
        app->set_size({1600,900});app->sim=std::make_unique<Simulation>(app->catalog.get());app->sim->systems_step=update_systems;apply_fleet_agent_fixture(*app,"fixture:dev18-ai-map");
        auto frame=[&]{return flight_ui::object<Panel>(app,"flight_agent_frame");};
        auto edge=[&]{return Object::cast_to<StyleBoxFlat>(frame()->get_theme_stylebox("panel").ptr());};
        auto* button=flight_ui::object<Button>(app,"flight_ai_proxy_control");require(button&&!button->is_disabled(),"native current-ship pilot switch exists");
        require(frame()&&!frame()->is_visible(),"manual, unpaused vessel has no misleading border");
        const auto id=app->sim->player_id;button->emit_signal("pressed");
        require(friendly_ai_proxy_enabled(*app->sim->player())&&app->sim->player()->faction=="friendly","native button starts real friendly autonomous control");
        require(frame()&&frame()->is_visible()&&edge()&&edge()->get_border_width(SIDE_LEFT)==3&&edge()->get_border_color().g>edge()->get_border_color().r,"running pilot has a three-pixel green border");
        require(flight_ui::object<Label>(app,"flight_agent_badge")->get_text().contains(String::utf8("AI 代理")),"pilot state is explicitly labelled");
        app->sim->paused=true;update_fleet_agent_frame(app);
        require(frame()->is_visible()&&edge()->get_border_width(SIDE_LEFT)==3&&edge()->get_border_color().r>edge()->get_border_color().g,"paused red border overrides pilot green at the same three-pixel width");
        auto* ally=app->sim->ship(app->sim->ships[1].id);const auto ally_id=ally->id;app->flight_action(flight_ui::s("flight_ai_proxy:"+ally_id));
        require(!friendly_ai_proxy_enabled(*app->sim->ship(ally_id))&&friendly_ai_proxy_enabled(*app->sim->player()),"native per-vessel menu command stops only that vessel");
        const auto dim=friendly_orbit_ink(*app->sim,ally_id,"");const auto bright=friendly_orbit_ink(*app->sim,id,"");
        require(bright.a>dim.a*2&&bright.g==dim.g,"current vessel orbit is bright green while an unselected background friendly orbit is dim");
        app->canvas->set_size(app->get_size());const auto orbit_stamp=app->canvas->orbit_refresh_us;app->show_contact_menu(flight_ui::s("ship:"+ally_id),{600,190},app->canvas);
        require(friendly_orbit_highlighted(*app->sim,ally_id,flight_ui::raw(app->get_meta("flight_contact_key",String())))&&app->canvas->orbit_refresh_us==orbit_stamp,"picking a friendly point brightens its orbit immediately without waiting for sampled-path refresh");
        app->close_contact_menu();require(!friendly_orbit_highlighted(*app->sim,ally_id,flight_ui::raw(app->get_meta("flight_contact_key",String()))),"dismissing the point selection immediately returns its orbit to dim green");
        app->sim->target_id=ally_id;require(friendly_orbit_highlighted(*app->sim,"ship:"+ally_id,"")&&friendly_orbit_highlighted(*app->sim,id,""),"a designated target and the current ship both keep bright orbits");app->sim->target_id="";
        auto pilot_states=[&]{std::map<std::string,bool> states;for(const auto& ship:app->sim->ships)states[ship.id]=friendly_ai_proxy_enabled(ship);return states;};const auto before_switch=pilot_states();
        const auto before_cycle_id=app->sim->player_id;app->flight_action("flight_cycle_ship");require(app->sim->player_id!=before_cycle_id&&pilot_states()==before_switch,"normal native vessel cycling actually switches ships and preserves every explicit AI switch");
        const auto before_tab_id=app->sim->player_id;
        Ref<InputEventKey> tab;tab.instantiate();tab->set_physical_keycode(KEY_TAB);tab->set_pressed(true);app->_unhandled_input(tab);
        require(app->sim->player_id!=before_tab_id&&pilot_states()==before_switch,"keyboard vessel switching actually changes the selection and preserves both enabled and stopped pilots");
        auto* selected_control=flight_ui::object<Button>(app,"flight_ai_proxy_control");require(selected_control&&flight_ui::raw(selected_control->get_meta("flight_command",String()))=="flight_ai_proxy:"+app->sim->player_id,"keyboard switching rebinds the visible AI button to the newly selected vessel");
        app->flight_action(flight_ui::s("flight_takeover:"+app->sim->ships[2].id));
        require(app->sim->player_id!=id&&!friendly_ai_proxy_enabled(*app->sim->player())&&friendly_ai_proxy_enabled(*app->sim->ship(id)),"native takeover hands the new vessel to the player and keeps the old AI running");
        require(app->sim->paused&&edge()->get_border_color().r>edge()->get_border_color().g,"takeover preserves pause and the red frame");
        for(Vector2 size:std::vector<Vector2>{{1600,900},{960,540}}){app->set_size(size);app->rebuild();app->canvas->set_size(size);app->show_contact_menu(flight_ui::s("ship:"+ally_id),size-Vector2(5,5),app->canvas);auto* popup=flight_ui::object<Control>(app,"flight_contact_menu");require(popup&&popup->is_visible()&&popup->get_size().x<=170&&popup->get_size().y<=115,"friendly menu keeps its compact dimensions at desktop and compact resolution");require(Rect2(app->get_global_position()+Vector2(8,8),size-Vector2(16,16)).encloses(popup->get_global_rect()),"friendly menu including its pilot/takeover controls fits inside the window");}
        restore();return {{"passed",true},{"assertions",count},{"scope","native explicit AI switch ownership across cycling/keyboard/manual takeover; immediate current/target/picked orbit emphasis, compact menu and three-pixel frame; rendered fixture review verifies actual pixels"}};
    }catch(...){restore();throw;}
}
}
