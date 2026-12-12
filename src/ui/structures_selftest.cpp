#include "blueprint_frame_ui_selftest.hpp"
#include "structures_selftest.hpp"
#include "surface_snap_fixtures.hpp"
#include "godot/app.hpp"
#include "core/armor_frame.hpp"
#include "core/version.hpp"
#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/label.hpp>
#include <stdexcept>
using namespace moonflight;
namespace godot {
namespace {String u(const std::string& s){return String::utf8(s.c_str());}}
Json structures_self_test(MoonFlightApp* app){
    int checks=0;auto require=[&](bool yes,const std::string& why){++checks;if(!yes)throw std::runtime_error("Structures UI: "+why);};require(app&&app->catalog&&app->editor&&app->sim,"application models exist");
    auto original_editor=std::move(app->editor);const String original_page=app->page,original_message=app->message;const auto original_size=app->get_size();const auto original_pan=app->design_pan;const double original_scale=app->design_scale;const bool original_focus=app->window_focused,original_started=app->started,original_refitting=app->refitting;const auto original_keys=app->flight_keys;const double original_turn=app->sim->input_turn,original_axial=app->sim->input_axial,original_lateral=app->sim->input_lateral;Dictionary metadata;for(auto key:app->get_meta_list())if(app->get_meta(key).get_type()!=Variant::OBJECT)metadata[key]=app->get_meta(key);
    auto restore=[&]{app->editor=std::move(original_editor);app->page=original_page;app->message=original_message;app->set_size(original_size);app->design_pan=original_pan;app->design_scale=original_scale;app->window_focused=original_focus;app->started=original_started;app->refitting=original_refitting;app->flight_keys=original_keys;app->sim->input_turn=original_turn;app->sim->input_axial=original_axial;app->sim->input_lateral=original_lateral;for(auto key:app->get_meta_list())app->remove_meta(key);for(auto key:metadata.keys())app->set_meta(key,metadata[key]);app->rebuild();};
    try{
        app->editor=std::make_unique<BlueprintEditor>(app->catalog.get());Json resolutions=Json::array();
        for(auto size:{Vector2(960,540),Vector2(1280,720),Vector2(1920,1080)}){
            app->set_size(size);app->page="menu";app->rebuild();
            auto* title=Object::cast_to<Label>(app->screen->find_child("OrbitTitle",true,false));
            auto* deck=Object::cast_to<Control>(app->screen->find_child("MenuFlightDeck",true,false));
            require(title&&deck&&title->get_text()==app->tr_text(APP_NAME),"localized title and menu index exist");
            require(title->get_minimum_size().x<=title->get_size().x+.1&&
                    title->get_rect().get_end().y<deck->get_position().y,"title fits above commands");
            float bottom=0;
            for(int i=0;i<deck->get_child_count();++i){
                auto* b=Object::cast_to<Button>(deck->get_child(i));
                require(b&&b->get_position().y>=bottom&&b->get_rect().get_end().x<=deck->get_size().x+.1&&
                        b->get_rect().get_end().y<=deck->get_size().y+.1,"menu actions fit in separate rows");
                bottom=b->get_rect().get_end().y;
            }
            auto* version=Object::cast_to<Label>(app->screen->find_child("ApplicationVersion",true,false));require(version&&version->get_text()==u(APP_VERSION),"main-menu footer uses the generated running build version");auto box=version->get_rect();require(box.position.x>=0&&box.position.y>=0&&box.position.x+box.size.x<=size.x+.1&&box.position.y+box.size.y<=size.y+.1,"version footer stays inside the right-bottom window bounds");require(version->get_minimum_size().x<=version->get_size().x+.1,"the entire version label fits its allotted width");require(version->get_tooltip_text().contains(u(APP_VERSION)),"version tooltip reports the same complete version");resolutions.push_back({{"width",size.x},{"height",size.y}});
        }
        const auto workflow=run_blueprint_frame_ui_selftest(app);require(flag(workflow,"passed"),"new direct blueprint/frame workflow passes");checks+=int(number(workflow,"assertions"));
        const auto surface_snap=surface_snap_ui_self_test(app);require(flag(surface_snap,"passed"),"native armor follow and independent centreline workflow passes");checks+=int(number(surface_snap,"assertions"));
        auto tank=app->catalog->default_part("tank-small","p-clean-tank"),crew=app->catalog->default_part("crew-cabin","p-clean-crew",4,0),battery=app->catalog->default_part("battery-5kwh","p-clean-battery",0,3);
        tank["fuelKg"]=0.;tank["health"]=1.;tank["temperatureK"]=950.;tank["leakKgS"]=3.;crew["health"]=1.;crew["crewAlive"]=0;crew["pressureKPa"]=4.;battery["chargeWh"]=0.;
        app->editor->set_blueprint({{"name","Blueprint initial-state regression"},{"rootId","p-clean-tank"},{"parts",Json::array({tank,crew,battery})}});
        const auto live_parts=app->sim->player()->parts;app->started=true;app->refitting=true;require(app->menu_action("new_blueprint"),"start-menu blueprint entry routes to the real initialization action");require(app->page=="assembly"&&!app->refitting,"new construction does not enter the live-refit flow");
        for(const auto& part:app->editor->blueprint["parts"]){const auto& def=app->catalog->definition(part);require(number(part,"health",number(def,"hp"))==number(def,"hp"),"blueprint displays initial durability");if(number(def,"capacityKg")>0)require(number(part,"fuelKg")==number(def,"capacityKg"),"blueprint starts with a full fuel inventory");if(number(def,"capacityWh")>0)require(number(part,"chargeWh")==number(def,"capacityWh"),"blueprint starts with a full battery");require(!part.contains("leakKgS")&&!part.contains("crewAlive")&&!part.contains("frameDamage"),"blueprint does not retain runtime leakage, casualties or frame damage");}
        require(app->sim->player()->parts==live_parts,"entering a fresh design cannot refill or repair the running ship");
        restore();return {{"passed",true},{"assertions",checks},{"runningVersion",APP_VERSION},{"menuResolutions",resolutions},{"frameWorkflow",workflow},{"surfaceSnap",surface_snap},{"scope","native menu version layout, palette host snapping, direct endpoint edits, armor-surface following, independent centreline and toolbar state; no GPU/pixel or OS-mouse claim"}};
    }catch(...){restore();throw;}
}
}
