#include "custom_campaign_selftest.hpp"
#include "godot/app.hpp"
#include "core/systems.hpp"
#include "core/custom_campaign.hpp"
#include "core/celestial_system.hpp"
#include "lunar_slots.hpp"
#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/menu_button.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/popup_menu.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/timer.hpp>
#include <stdexcept>

using namespace moonflight;
namespace godot {
namespace {
Json world_snapshot(Simulation& sim){auto data=sim.save();data.erase("savedAt");return data;}
}
Json self_test_custom_campaign(MoonFlightApp& a){
    int assertions=0;
    auto require=[&](bool ok,const char* why){++assertions;if(!ok)throw std::runtime_error(std::string("Custom campaign: ")+why);};
    require(OS::get_singleton()->get_cmdline_user_args().has("--self-test"),"slot writes are isolated to the native test directory");
    constexpr auto settings_path="user://settings.json";
    const bool had_settings=FileAccess::file_exists(settings_path);PackedByteArray saved_settings;
    if(had_settings){auto file=FileAccess::open(settings_path,FileAccess::READ);require(file.is_valid(),"read original preferences before modifying test state");saved_settings=file->get_buffer(file->get_length());}
    Dictionary metadata;for(const auto& key:a.get_meta_list())if(a.get_meta(key).get_type()!=Variant::OBJECT)metadata[key]=a.get_meta(key);
    const auto prefs=a.preferences;const auto original_system=active_celestial_system();
    const String page=a.page,message=a.message,drawer=a.flight_drawer,lang=a.language;
    const auto focus=a.map_focus,part=a.flight_part_id;const auto keys=a.flight_keys;
    const auto camera=a.camera;const auto scale=a.ship_scale,span=a.span_km;
    const auto size=a.get_size(),layout=a.layout_size;const auto resize_timer=a.resize_timer;
    const auto resize=a.resize_pending,started=a.started,paused=a.paused_before_menu,refit=a.refitting,map=a.map_view;
    const int fps=Engine::get_singleton()->get_max_fps();
    auto sim=std::move(a.sim);auto editor=std::move(a.editor);String created_slot;
    auto restore=[&]{
        if(!created_slot.is_empty()&&FileAccess::file_exists(created_slot))DirAccess::remove_absolute(created_slot);
        a.sim=std::move(sim);a.editor=std::move(editor);a.preferences=prefs;a.language=lang;set_active_celestial_system(original_system);
        a.page=page;a.message=message;a.flight_drawer=drawer;a.map_focus=focus;a.flight_part_id=part;a.flight_keys=keys;
        a.camera=camera;a.ship_scale=scale;a.span_km=span;a.started=started;a.paused_before_menu=paused;a.refitting=refit;a.map_view=map;
        for(auto key:a.get_meta_list())a.remove_meta(key);for(auto key:metadata.keys())a.set_meta(key,metadata[key]);
        a.set_size(size);a.rebuild();a.layout_size=layout;a.resize_pending=resize;a.resize_timer=resize_timer;Engine::get_singleton()->set_max_fps(fps);
        if(had_settings){auto file=FileAccess::open(settings_path,FileAccess::WRITE);require(file.is_valid(),"restore original settings");file->store_buffer(saved_settings);}
        else if(FileAccess::file_exists(settings_path))DirAccess::remove_absolute(ProjectSettings::get_singleton()->globalize_path(settings_path));
    };
    Json cases=Json::array();
    try{
        a.sim=std::make_unique<Simulation>(a.catalog.get());a.sim->systems_step=update_systems;
        a.editor=std::make_unique<BlueprintEditor>(a.catalog.get());a.editor->set_blueprint(a.catalog->presets.at(0));a.sim->reset(a.editor->blueprint,false);
        a.language="zh-CN";a.preferences.erase("customCampaignSetup");a.set_size({1600,900});a.started=false;
        if(a.has_meta("campaign_setup"))a.remove_meta("campaign_setup");
        auto named=[&](String name){return a.screen->find_child(name,true,false);};
        auto press=[&](String name){auto* button=Object::cast_to<Button>(named(name));require(button&&!button->is_disabled(),"visible enabled campaign action exists");button->emit_signal("pressed");};
        auto field=[&](String key)->Control*{
            const auto controls=a.screen->find_children("*","Control",true,false);
            for(int i=0;i<controls.size();++i){auto* c=Object::cast_to<Control>(controls[i]);if(c&&String(c->get_meta("campaign_field",String()))==key)return c;}
            return nullptr;
        };
        auto choose=[&](String key,int index){auto* opt=Object::cast_to<OptionButton>(field("campaign/"+key));require(opt&&index>=0&&index<opt->get_item_count()&&!opt->is_item_disabled(index),"selectable campaign field and item exist");opt->select(index);opt->emit_signal("item_selected",index);};
        auto draft=[&]{return Json::parse(String(a.get_meta("campaign_setup")).utf8().get_data());};
        auto enter_campaign=[&]{a.navigate("menu");press("Menu_start");press("Choice_mode_campaign");require(named("Choice_campaign_custom")&&named("Choice_campaign_story"),"campaign offers custom deployment and story");};
        auto deploy=[&]{
            press("CampaignStart");auto* clock=Object::cast_to<Timer>(named("CampaignDeployTimer"));
            require(clock&&!clock->is_stopped()&&bool(a.get_meta("campaign_loading",false)),"launch presents the loading screen and arms the real commit timer");
            clock->stop();clock->emit_signal("timeout");
        };
        enter_campaign();press("Choice_campaign_story");require(String(a.get_meta("start_mode_preview",String()))=="story","story preview opens");
        Button* back=nullptr;for(auto item:a.screen->find_children("*","Button",true,false)){auto* b=Object::cast_to<Button>(item);if(b&&b->get_text()==String::utf8("返回")){back=b;break;}}
        require(back!=nullptr,"story supplies a back button");back->emit_signal("pressed");require(named("Choice_campaign_custom")&&named("Choice_campaign_story"),"back returns from story to both campaign choices");
        press("Choice_campaign_custom");
        for(auto side:{"friendly","enemy"}){press("CampaignAdd_"+String(side));require(draft().at(side).size()==2,"add creates a second squad on the requested side");press("CampaignRemove_"+String(side)+"_1");require(draft().at(side).size()==1,"remove deletes the chosen squad");}
        choose("friendly:0:design",0);choose("enemy:0:design",1);
        choose("friendlyDifficulty",1);choose("enemyDifficulty",3);
        auto* quantity=Object::cast_to<SpinBox>(field("campaign/friendly:0:count"));require(quantity!=nullptr,"fleet quantity is an actual numeric control");quantity->set_value(2);
        require(number(draft()["friendly"][0],"count")==2,"real quantity change updates only the requested squad");
        auto* maps=Object::cast_to<OptionButton>(named("CampaignPlanetSelect"));
        const auto catalog_maps=celestial_campaign_bodies();
        require(maps&&maps->get_item_count()==int(catalog_maps.size()),"campaign map options are the complete live registry rather than a fixed pair");
        for(int i=0;i<maps->get_item_count();++i)require(String(maps->get_item_metadata(i))==String::utf8(catalog_maps[size_t(i)].c_str()),"every campaign map item preserves its stable catalog ID");
        auto body_index=[&](const std::string& id){auto* opt=Object::cast_to<OptionButton>(named("CampaignPlanetSelect"));for(int i=0;opt&&i<opt->get_item_count();++i)if(String(opt->get_item_metadata(i))==String::utf8(id.c_str()))return i;throw std::runtime_error("Campaign body missing from actual UI: "+id);};
        bool first_campaign=true;
        for(const std::string reference:{"earth","moon","mars"})for(int orbital=0;orbital<2;++orbital){
            if(!first_campaign){enter_campaign();press("Choice_campaign_custom");}first_campaign=false;
            choose("planet",body_index(reference));choose("mode",orbital);deploy();
            require(a.page=="flight"&&a.started&&a.sim->paused&&a.sim->ships.size()==3&&a.sim->player(),"valid fleet launches a paused three-ship flight");
            const auto center=body(reference,0);const auto chosen_orbit=campaign_orbit_range(reference);
            require(a.map_focus=="ship"&&a.map_frame_body()==reference&&a.map_view==bool(orbital)&&(a.map_reference()-Vec2d{a.sim->player()->state.x,a.sim->player()->state.y}).length()<1e-8,"campaign camera centers on the player with the chosen planet's reference frame");
            const auto& lead=*a.sim->player();require(lead.faction=="friendly"&&!lead.ai&&!friendly_ai_proxy_enabled(lead),"friendly lead is under manual player control");
            int friends=0,enemies=0;double delta=0;
            for(const auto& ship:a.sim->ships){
                const double altitude=std::hypot(ship.state.x-center.x,ship.state.y-center.y)-center.r;
                require(std::abs(altitude-chosen_orbit.default_km)<1.e-5,"real ship is deployed at the chosen catalog-body altitude");
                require(ship.frame==reference,"every campaign ship uses the selected body for real gravity and integration");
                if(ship.faction=="friendly"){
                    ++friends;require(ai_difficulty(*a.sim,ship)=="normal","friendly AI uses its configured strength");
                    if(ship.id!=lead.id)require(ship.ai&&friendly_ai_proxy_enabled(ship),"friendly wingman starts with AI proxy enabled");
                }else{
                    ++enemies;require(ship.faction=="enemy"&&ship.ai&&ai_difficulty(*a.sim,ship)=="extreme","enemy AI uses its independent strength");
                    delta=std::hypot(ship.state.vx-lead.state.vx,ship.state.vy-lead.state.vy)*1000;
                }
            }
            require(friends==2&&enemies==1&&(orbital?delta>1.:delta<1.e-6),"dogfight starts with common velocity while orbital deployment has real relative motion");
            cases.push_back({{"planet",reference},{"mode",orbital?"orbital":"dogfight"},{"relativeSpeedMS",delta}});
        }
        auto* menu=Object::cast_to<MenuButton>(named("FlightAITasks"));require(menu!=nullptr,"flight exposes native AI tasks menu");
        const char* flags[]={"aiCombatEnabled","aiWeaponsEnabled","aiPlanningEnabled"};
        for(int i=0;i<3;++i){
            auto* popup=menu->get_popup();menu->emit_signal("about_to_popup");int id=i+3,index=popup->get_item_index(id);
            require(index>=0&&popup->is_item_checked(index),"task starts enabled in the real menu");
            popup->emit_signal("id_pressed",id);menu->emit_signal("about_to_popup");
            for(int j=0;j<3;++j)require(flag(a.sim->player()->runtime,flags[j],true)==(i!=j),"only the selected AI task changed");
            require(!popup->is_item_checked(index),"popup checkmark tracks disabled task");
            popup->emit_signal("id_pressed",id);
        }
        enter_campaign();press("Choice_campaign_custom");
        auto missing_body=draft();missing_body["planet"]="removed-custom-campaign-body";
        a.set_meta("campaign_setup",String::utf8(missing_body.dump().c_str()));a.rebuild();
        auto* invalid_start=Object::cast_to<Button>(named("CampaignStart"));
        require(invalid_start&&invalid_start->is_disabled(),"a removed custom body is visible as unavailable and cannot silently deploy on Earth");
        missing_body["planet"]="earth";missing_body["altitudeKm"]=campaign_orbit_range("earth").default_km;
        a.set_meta("campaign_setup",String::utf8(missing_body.dump().c_str()));a.rebuild();
        enter_campaign();int slot=0;while(slot<8&&FileAccess::file_exists(lunar_slot_path(true,slot)))++slot;
        require(slot<8,"isolated test directory has a free blueprint slot");
        created_slot=lunar_slot_path(true,slot);write_lunar_slot(true,slot,"Campaign test",a.editor->blueprint);
        press("Choice_campaign_custom");choose("enemy:0:design",1+int(a.catalog->presets.size())+slot);
        require(DirAccess::remove_absolute(created_slot)==OK,"remove only the newly created private test slot");created_slot=String();
        const auto old_world=world_snapshot(*a.sim),old_design=a.editor->blueprint;
        deploy();require(a.page=="custom_campaign"&&!bool(a.get_meta("campaign_loading",true))&&String(a.get_meta("campaign_feedback",String())).contains(String::utf8("槽位")),"a slot removed after selection reports a launch failure in setup");
        require(world_snapshot(*a.sim)==old_world&&a.editor->blueprint==old_design,"failed launch preserves the previous flight and design");
    }catch(...){restore();throw;}
    restore();return {{"passed",true},{"assertions",assertions},{"scenarios",cases},{"slotRemovalTransactional",true},{"independentTaskControls",true}};
}
}
