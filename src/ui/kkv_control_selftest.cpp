#include "kkv_control.hpp"
#include "core/kkv.hpp"
#include "core/systems.hpp"
#include "flight_hud_shared.hpp"
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <functional>
#include <stdexcept>
using namespace moonflight;
namespace godot {
using namespace flight_ui;
Json kkv_control_ui_self_test(MoonFlightApp& app){
    int assertions=0;auto check=[&](bool okay,const char* why){++assertions;if(!okay)throw std::runtime_error(std::string("KKV control UI: ")+why);};
    auto old_sim=std::move(app.sim);const auto old_page=app.page,old_drawer=app.flight_drawer,old_message=app.message;const auto old_part=app.flight_part_id;const auto old_camera=app.camera;const auto old_scale=app.ship_scale;const bool old_started=app.started,old_map=app.map_view,old_translation=app.translation_mode,old_focus=app.window_focused;const auto old_keys=app.flight_keys;
    Dictionary metadata;for(auto key:app.get_meta_list())if(app.get_meta(key).get_type()!=Variant::OBJECT)metadata[key]=app.get_meta(key);
    auto restore=[&]{app.sim=std::move(old_sim);app.page=old_page;app.flight_drawer=old_drawer;app.message=old_message;app.flight_part_id=old_part;app.camera=old_camera;app.ship_scale=old_scale;app.started=old_started;app.map_view=old_map;app.translation_mode=old_translation;app.window_focused=old_focus;app.flight_keys=old_keys;for(auto key:app.get_meta_list())app.remove_meta(key);for(auto key:metadata.keys())app.set_meta(key,metadata[key]);app.rebuild();};
    try{
        app.sim=std::make_unique<Simulation>(app.catalog.get());app.sim->systems_step=update_systems;app.sim->reset(app.catalog->presets.at(0),false);auto& sim=*app.sim;const auto owner=sim.player_id;
        Json p={{"id","m-ui-vehicle"},{"name","基础 KKV"},{"kind","basic"},{"kkvSizeId","basic"},{"kkvWarheadId","kinetic"},{"ownerId",owner},{"ownerFaction","friendly"},{"status","guided"},{"health",100.},{"maxHealth",100.},{"massKg",100.},{"dryMassKg",60.},{"remainingDvMS",5000.},{"ispSeconds",300.},{"age",2.},{"aiControlled",true},{"linkConnected",true},{"state",state_to_json(sim.player()->state)}};
        p["state"]["x"]=number(p["state"],"x")+1.;p["state"]["theta"]=.37;
        auto hostile=p;hostile["id"]="m-ui-hostile";hostile["ownerFaction"]="enemy";
        auto expired=p;expired["id"]="m-ui-expired";expired["status"]="spent";
        sim.projectiles=Json::array({p,hostile,expired});app.page="flight";app.started=true;app.map_view=false;app.translation_mode=false;app.window_focused=true;sim.paused=false;app.flight_drawer="";app.flight_keys.clear();app.rebuild();
        auto* picker=object<OptionButton>(&app,"flight_vehicle_picker");check(picker,"real friendly-vehicle selector exists");auto choices=ids(&app,"flight_ship_ids");int kkv_index=-1,ship_index=-1;
        for(size_t i=0;i<choices.size();++i){if(choices[i]=="missile:m-ui-vehicle")kkv_index=int(i);if(choices[i]==owner)ship_index=int(i);check(choices[i]!="missile:m-ui-hostile"&&choices[i]!="missile:m-ui-expired","hostile and expired projectiles are excluded");}
        check(kkv_index>=0&&ship_index>=0,"same real dropdown contains ship and newly launched friendly KKV");picker->select(kkv_index);picker->emit_signal("item_selected",kkv_index);app.rebuild();
        check(sim.controlled_kkv_id=="m-ui-vehicle"&&sim.player_id==owner,"selector controls one real KKV while retaining backing ship identity");check(sim.ships.size()==1&&sim.projectiles.size()==3,"selection creates no fake ship or duplicate missile");
        auto* controlled=controlled_kkv(&app);check(controlled&&kkv_ai_enabled(*controlled),"KKV defaults to independent AI control");const auto observed=controlled_vehicle_state(&app);check(std::abs(observed.x-number(p["state"],"x"))<1e-9&&std::abs(observed.theta-.37)<1e-9,"camera resolves actual KKV world pose");
        auto key=[&](Key code,bool pressed){Ref<InputEventKey> event;event.instantiate();event->set_keycode(code);event->set_physical_keycode(code);event->set_pressed(pressed);app.get_viewport()->gui_release_focus();app._unhandled_input(event);};
        std::function<Button*(Node*,Key)> held_button=[&](Node* node,Key code)->Button*{if(auto* b=Object::cast_to<Button>(node);b&&b->has_meta("flight_hold_key")&&int64_t(b->get_meta("flight_hold_key"))==int64_t(code))return b;for(int i=0;i<node->get_child_count();++i)if(auto* found=held_button(node->get_child(i),code))return found;return nullptr;};
        auto rcs_only=[&](double x,double y){return number(*controlled,"commandRcsX")==x&&number(*controlled,"commandRcsY")==y&&number(*controlled,"commandThrottle")==0&&number(*controlled,"commandTurn")==0&&!flag(*controlled,"manualEngineLatched")&&sim.input_turn==0&&sim.input_axial==0&&sim.input_lateral==0&&!sim.engine_latched;};
        key(KEY_W,true);key(KEY_A,true);check(kkv_ai_enabled(*controlled)&&number(*controlled,"commandThrottle")==0&&sim.input_turn==0&&!sim.engine_latched,"manual keyboard never disables AI or drives backing ship");key(KEY_W,false);key(KEY_A,false);
        auto* ai=object<Button>(&app,"flight_ai_proxy_control");check(ai,"existing fleet AI button is shared by KKV");ai->emit_signal("pressed");controlled=controlled_kkv(&app);check(controlled&&!kkv_ai_enabled(*controlled),"actual AI button switches only KKV proxy off");
        app.numeric_changed(.42,"throttle");key(KEY_W,true);key(KEY_A,true);check(std::abs(number(*controlled,"commandThrottle")-.42)<1e-10&&number(*controlled,"commandTurn")==1,"native throttle and keyboard route real per-projectile commands");check(sim.input_turn==0&&sim.input_axial==0&&sim.input_lateral==0&&!sim.engine_latched,"KKV held controls never leak into parent ship inputs");key(KEY_W,false);key(KEY_A,false);
        key(KEY_K,true);check(rcs_only(0,0),"fore-aft RCS keys require the actual translation toggle and never start the main engine");key(KEY_K,false);
        auto* translate=object<Button>(&app,"flight_translation_button");check(translate&&!app.translation_mode,"real translation toggle starts off");translate->emit_signal("pressed");check(app.translation_mode,"real translation button enables the KKV local RCS plane");
        check(held_button(app.screen,KEY_I)&&held_button(app.screen,KEY_K)&&held_button(app.screen,KEY_J)&&held_button(app.screen,KEY_L),"translation UI exposes fore, aft, left and right held controls");
        check(held_button(app.screen,KEY_I)->get_text().contains("I")&&held_button(app.screen,KEY_K)->get_text().contains("K"),"primary fore and aft controls display their actual I/K shortcuts");
        key(KEY_I,true);key(KEY_J,true);check(rcs_only(1,1),"native I/J keys request forward and left RCS without main-engine throttle or carrier input");
        key(KEY_K,true);key(KEY_L,true);check(rcs_only(0,0),"opposing I/K and J/L RCS keys cancel both local axes without engine thrust");
        key(KEY_I,false);key(KEY_J,false);check(rcs_only(-1,-1),"remaining K/L keys command genuine aft and right RCS independently of the main engine");
        key(KEY_K,false);key(KEY_L,false);check(rcs_only(0,0),"releasing negative K/L keys clears both RCS axes");
        for(auto entry:std::vector<std::pair<Key,Vec2d>>{{KEY_I,{1,0}},{KEY_K,{-1,0}},{KEY_J,{0,1}},{KEY_L,{0,-1}}}){auto* b=held_button(app.screen,entry.first);b->emit_signal("button_down");check(rcs_only(entry.second.x,entry.second.y),"each native held RCS button drives its signed local axis without starting the main engine");b->emit_signal("button_up");check(rcs_only(0,0),"releasing each native held RCS button removes its thrust command");}
        key(KEY_K,true);object<Button>(&app,"flight_translation_button")->emit_signal("pressed");check(!app.translation_mode&&app.flight_keys.empty()&&rcs_only(0,0),"turning translation off releases an already held aft command");object<Button>(&app,"flight_translation_button")->emit_signal("pressed");
        key(KEY_K,true);key(KEY_L,true);(*controlled)["linkConnected"]=false;update_kkv_controls(app);check(!kkv_ai_enabled(*controlled)&&rcs_only(0,0)&&app.flight_keys.empty(),"link loss stops held fore-aft and lateral RCS while retaining AI-off state");key(KEY_I,true);key(KEY_J,true);check(rcs_only(0,0)&&app.flight_keys.empty(),"offline KKV ignores new RCS keys instead of queuing thrust");(*controlled)["linkConnected"]=true;update_kkv_controls(app);check(rcs_only(0,0)&&!kkv_ai_enabled(*controlled),"restored link does not restart RCS thrust or AI");
        key(KEY_W,true);(*controlled)["linkConnected"]=false;update_kkv_controls(app);check(!kkv_ai_enabled(*controlled)&&rcs_only(0,0)&&app.flight_keys.empty(),"link loss also stops a separately held main-engine command");(*controlled)["linkConnected"]=true;update_kkv_controls(app);check(rcs_only(0,0)&&!kkv_ai_enabled(*controlled),"restored link does not restart the main engine or AI");
        picker=object<OptionButton>(&app,"flight_vehicle_picker");choices=ids(&app,"flight_ship_ids");for(size_t i=0;i<choices.size();++i)if(choices[i]==owner)ship_index=int(i);picker->select(ship_index);picker->emit_signal("item_selected",ship_index);app.rebuild();check(sim.controlled_kkv_id.empty()&&!kkv_ai_enabled(*find_kkv(sim,"m-ui-vehicle")),"leaving KKV preserves explicit AI-off state");
        select_flight_vehicle(app,"missile:m-ui-vehicle");app.rebuild();auto saved=sim.save();Simulation loaded(app.catalog.get());loaded.systems_step=update_systems;loaded.restore(saved);check(loaded.controlled_kkv_id=="m-ui-vehicle"&&!kkv_ai_enabled(*find_kkv(loaded,"m-ui-vehicle")),"save restores unified selection and explicit proxy state");
        auto* live=controlled_kkv(&app);(*live)["status"]="spent";update_kkv_controls(app);check(sim.controlled_kkv_id.empty()&&sim.player_id==owner&&sim.input_turn==0,"expired controlled KKV safely falls back to a real friendly ship");
        check(!app.has_meta("flight_projectile_view"),"removed dedicated observer state is absent");
        const auto result=Json{{"passed",true},{"assertions",assertions},{"scope","actual friendly-vehicle selector and shared AI button; native throttle, I/K fore-aft and J/L lateral keys plus all four signed held RCS buttons without main-engine/carrier input; opposing keys, releases and translation-toggle gating; finite-link RCS/main stop and no queued thrust on reconnect; AI-off persistence, save selection, expiry fallback and actual KKV camera state"}};
        restore();return result;
    }catch(...){restore();throw;}
}
}
