#include "flight_input_storage_selftest.hpp"
#include "godot/app.hpp"
#include "core/storage_names.hpp"
#include "lunar_slots.hpp"
#include "part_view.hpp"
#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/os.hpp>
#include <stdexcept>

using namespace moonflight;
namespace godot {
Json self_test_flight_input_storage(MoonFlightApp& app){
    int checks=0;
    auto check=[&](bool ok,const char* label){++checks;if(!ok)throw std::runtime_error(std::string("Flight input/storage: ")+label);};
    check(OS::get_singleton()->get_cmdline_user_args().has("--self-test"),"filesystem fixture requires isolated self-test mode");
    const String bp_dir=lunar_directory(true),save_dir=lunar_directory(false);
    check(bp_dir.simplify_path().ends_with("/Data/Blueprints")&&save_dir.simplify_path().ends_with("/Data/Saves")&&
        bp_dir.get_base_dir()==save_dir.get_base_dir()&&bp_dir.simplify_path().contains("/slot-tests/"),"real stores use ASCII directory names inside the isolated executable-equivalent test root");

    const String page=app.page,drawer=app.flight_drawer,message=app.message,file_action=app.file_action;
    const auto focus=app.map_focus,part=app.flight_part_id;const auto keys=app.flight_keys;
    const auto camera=app.camera,last=app.last_mouse;const auto scale=app.ship_scale,span=app.span_km;
    const bool started=app.started,map=app.map_view,translate=app.translation_mode,paused=app.paused_before_menu,refit=app.refitting,focused=app.window_focused;
    const auto fps=Engine::get_singleton()->get_max_fps();const auto paths=app.save_paths;
    const auto prefs=app.preferences;Dictionary meta;
    for(auto key:app.get_meta_list())if(app.get_meta(key).get_type()!=Variant::OBJECT)meta[key]=app.get_meta(key);
    auto sim=std::move(app.sim);auto editor=std::move(app.editor);std::vector<String> created;
    auto restore=[&]{
        for(const auto& path:created)if(FileAccess::file_exists(path))DirAccess::remove_absolute(path);
        app.sim=std::move(sim);app.editor=std::move(editor);app.preferences=prefs;
        app.page=page;app.flight_drawer=drawer;app.message=message;app.file_action=file_action;
        app.map_focus=focus;app.flight_part_id=part;app.flight_keys=keys;app.camera=camera;app.last_mouse=last;
        app.ship_scale=scale;app.span_km=span;app.started=started;app.map_view=map;app.translation_mode=translate;
        app.paused_before_menu=paused;app.refitting=refit;app.window_focused=focused;app.save_paths=paths;
        for(auto key:app.get_meta_list())app.remove_meta(key);for(auto key:meta.keys())app.set_meta(key,meta[key]);
        app.rebuild();Engine::get_singleton()->set_max_fps(fps);
    };
    try{
        const auto title=String::utf8(u8"望舒 深空试验船");const std::string utf8_title=title.utf8().get_data();
        auto design=app.catalog->presets.at(0);design["name"]=utf8_title;
        app.sim=std::make_unique<Simulation>(app.catalog.get());app.sim->reset(design,false);
        app.editor=std::make_unique<BlueprintEditor>(app.catalog.get());
        app.started=true;app.paused_before_menu=true;app.refitting=false;app.map_view=false;app.translation_mode=true;
        app.flight_keys.clear();app.flight_drawer="";app.flight_part_id.clear();app.map_focus="earth";
        app.camera={3.,-2.};app.ship_scale=40.;app.navigate("flight");app.sync_scene();
        // Leaving an existing assembly page commits the outgoing name field.
        // Install our independent export source only after that UI transaction.
        app.editor->set_blueprint(design);
        auto middle=[&](bool pressed){Ref<InputEventMouseButton> e;e.instantiate();e->set_button_index(MOUSE_BUTTON_MIDDLE);e->set_pressed(pressed);e->set_position({100,100});if(pressed)app.canvas->_gui_input(e);else app._input(e);};
        auto motion=[&](bool held){Ref<InputEventMouseMotion> e;e.instantiate();e->set_relative({40,-20});if(held)e->set_button_mask(MOUSE_BUTTON_MASK_MIDDLE);app._input(e);};
        auto close=[](Vec2d a,Vec2d b){return (a-b).length()<1e-8;};
        check(app.page=="flight"&&app.canvas,"normal flight canvas exists");
        const auto& own_parts=app.sim->player()->parts;const auto* prior_parts=app.canvas->lighting_parts;
        app.canvas->lighting_parts=&own_parts;app.flight_part_id=text(own_parts.front(),"id");
        check(part_view_selected(app,app.canvas,own_parts.front()),"flight overlay recognizes the selected part on its actual owner");
        app.flight_part_id.clear();check(!part_view_selected(app,app.canvas,own_parts.front()),"clearing selection disables the part-specific overlay");
        app.canvas->lighting_parts=prior_parts;
        middle(true);const auto initial=app.camera;motion(true);
        check(close(app.camera,initial+Vec2d{-1.,-.5}),"middle drag uses metres-per-pixel in the live flight canvas");
        const auto count=app.rebuild_count;app.action("engine");app.action("rcs_hold:"+String::num_int64(KEY_I));
        check(app.sim->engine_latched&&app.sim->input_axial==1&&app.rebuild_count>count,"engine toggle rebuild and simultaneous real RCS command both execute");
        auto before=app.camera;motion(true);
        check(close(app.camera,before+Vec2d{-1.,-.5})&&app.sim->input_axial==1,"held middle drag crosses the replacement canvas while RCS remains engaged");
        middle(false);before=app.camera;motion(true);
        check(!bool(app.get_meta("flight_pointer_pan_active",false))&&close(app.camera,before),"a real middle-button release terminates pan, including stale held-motion packets");
        middle(true);motion(false);check(!bool(app.get_meta("flight_pointer_pan_active",false))&&close(app.camera,before),"motion without the middle mask recovers after a lost release");
        middle(true);app._notification(Node::NOTIFICATION_WM_WINDOW_FOCUS_OUT);motion(true);
        check(!bool(app.get_meta("flight_pointer_pan_active",false))&&app.flight_keys.empty()&&close(app.camera,before),"focus loss releases both camera and held flight input");
        app._notification(Node::NOTIFICATION_WM_WINDOW_FOCUS_IN);
        app.action("toggle_map");const auto scene=app.sim->scene_state();const auto& pos=scene.at("camera");
        check(app.map_view&&app.map_focus=="ship"&&close(app.camera,{})&&
            close({number(pos,"x"),number(pos,"y")},{app.sim->player()->state.x,app.sim->player()->state.y}),"entering the orbital map centers on the player's current orbital coordinates");
        app.camera={31.,-45.};app.sync_scene();app.action("toggle_map");
        check(!app.map_view&&close(app.camera,before),"leaving the map restores the separate saved ship-view pan");
        for(const char* entry:{"plan","flight_pick_target","navigation/map"}){
            app.map_focus="earth";app.camera=before;app.sync_scene();app.action(entry);
            check(app.map_view&&app.map_focus=="ship"&&close(app.camera,{})&&close(app.map_reference(),{app.sim->player()->state.x,app.sim->player()->state.y}),"normal planning and target-pick routes center the player's ship, not Earth or metre-valued ship pan");
            app.action("toggle_map");check(close(app.camera,before),"every map route preserves the independent ship camera");
        }
        for(bool blueprint:{true,false}){
            int slot=0;while(slot<8&&FileAccess::file_exists(lunar_slot_path(blueprint,slot)))++slot;
            check(slot<8,"isolated test store has a vacant slot");const String path=lunar_slot_path(blueprint,slot);
            created.push_back(path);write_lunar_slot(blueprint,slot,title,blueprint?design:app.sim->save());
            const auto stored=read_lunar_document(path);
            check(ascii_filename(path.get_file().utf8().get_data())&&text(stored,"slotName")==utf8_title&&
                (blueprint?text(stored,"name"):text(stored.at("world").at("design"),"name"))==utf8_title,"actual slot filename is ASCII and round-tripped JSON retains the Chinese display and ship names");
            if(blueprint)app.action("save_blueprint");else app.action("savegames");
            auto* row=Object::cast_to<Button>(app.screen->find_child("LunarSlot"+String::num_int64(slot),true,false));
            check(row&&row->get_text()==path.get_file()&&!row->get_text().contains(title)&&row->get_tooltip_text().contains(path)&&row->get_tooltip_text().contains(title),"file list shows only its actual ASCII filename; Chinese ship name remains separately in details and tooltip");
            app.navigate("flight");
        }
        const auto expected=bp_dir.path_join(String::utf8(storage_basename(utf8_title).c_str())+".ship.json");
        const auto requested=bp_dir.path_join(title+String(".ship.json"));check(!FileAccess::file_exists(expected)&&!FileAccess::file_exists(requested),"export path is unique to this test process");
        created.push_back(expected);created.push_back(requested);
        const auto source_name=text(app.editor->blueprint,"name");
        if(source_name!=utf8_title)throw std::runtime_error("Export fixture editor name changed before submission: "+source_name);
        app.file_action="export_blueprint";app.path_selected(requested);
        if(!FileAccess::file_exists(expected))throw std::runtime_error(std::string("Missing expected ASCII export ")+expected.utf8().get_data()+"; UI: "+app.message.utf8().get_data());
        check(!FileAccess::file_exists(requested),"export did not also write the original non-ASCII path");
        check(ascii_filename(expected.get_file().utf8().get_data()),"exported filename has only printable ASCII characters");
        const auto stored_name=text(read_lunar_document(expected),"name");
        if(stored_name!=source_name)throw std::runtime_error("Exported name differs from the submitted editor design: "+stored_name+" vs "+source_name);
        ++checks;
    }catch(...){restore();throw;}
    restore();return {{"passed",true},{"assertions",checks},{"panAcrossCanvasReplacement",true},{"mapCentersOnPlayer",true},{"asciiFilesChineseDisplay",true}};
}
}
