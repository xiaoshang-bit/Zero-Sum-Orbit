#include "lunar_slots.hpp"
#include "lunar_palette.hpp"
#include "lunar_ui.hpp"
#include "godot/app.hpp"
#include "compact_numbers.hpp"
#include "tank_surface_shader.hpp"
#include "ui_audio.hpp"
#include <godot_cpp/classes/audio_stream_player2d.hpp>
#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/range.hpp>
#include <godot_cpp/classes/container.hpp>
#include <godot_cpp/classes/tree.hpp>
#include <godot_cpp/classes/tree_item.hpp>
#include "core/systems.hpp"
#include "core/armor_frame.hpp"
#include "core/part_limits.hpp"
#include <godot_cpp/classes/check_box.hpp>
#include <godot_cpp/classes/h_slider.hpp>
#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/text_edit.hpp>
#include <godot_cpp/classes/accept_dialog.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <exception>
#include <functional>
#include <thread>
#include <chrono>
#include <stdexcept>

using namespace moonflight;
namespace godot {
namespace {
String u(const std::string& value) { return String::utf8(value.c_str()); }
std::string raw(const String& value) { return value.utf8().get_data(); }
Node* find_settings_node(Node* root,const String& name) {
    if(!root)return nullptr;if(String(root->get_name())==name)return root;
    for(int i=0;i<root->get_child_count();++i)if(auto* result=find_settings_node(root->get_child(i),name))return result;
    return nullptr;
}
String read_text(const String& path) {
    auto file=FileAccess::open(path,FileAccess::READ);if(file.is_null())throw std::runtime_error("Cannot read settings test file: "+raw(path));return file->get_as_text();
}
PackedByteArray read_bytes(const String& path) {
    auto file=FileAccess::open(path,FileAccess::READ);if(file.is_null())throw std::runtime_error("Cannot read settings test file: "+raw(path));return file->get_buffer(file->get_length());
}
void write_bytes(const String& path,const PackedByteArray& bytes) {
    auto file=FileAccess::open(path,FileAccess::WRITE);if(file.is_null())throw std::runtime_error("Cannot restore settings test file: "+raw(path));file->store_buffer(bytes);
}
Json settings_draft(MoonFlightApp* app) {
    String value=app->get_meta("settings_draft_json",String("{}"));return Json::parse(raw(value));
}
Json stable_world(const Simulation& simulation) {auto result=simulation.save();result.erase("savedAt");return result;}
class ScopeExit {
    std::function<void()> restore;
public:
    explicit ScopeExit(std::function<void()> task):restore(std::move(task)){}
    ~ScopeExit(){try{restore();}catch(const std::exception& error){UtilityFunctions::printerr("SETTINGS_TEST_RESTORE_ERROR ",u(error.what()));}}
};
}

Json MoonFlightApp::self_test_settings() {
    Json report{{"scope","native settings signals, draft transactions, persistence and save roundtrip; no GPU or pixel assertions"},{"checks",Json::array()}};
    size_t assertions=0;
    auto require=[&](bool okay,const std::string& detail){++assertions;if(!okay)throw std::runtime_error("Settings self-test: "+detail);};
    require(catalog&&sim&&editor&&!catalog->presets.empty(),"application models and a blueprint exist");

    // Read the exact bytes before moving model ownership. A failure here cannot
    // leave application state or an existing user's settings file changed.
    const bool original_style=lunar_palette::second_sun();
    const bool had_settings_file=FileAccess::file_exists("user://settings.json");
    const PackedByteArray original_settings_file=had_settings_file?read_bytes("user://settings.json"):PackedByteArray();
    const Json original_preferences=preferences,original_lab=lab_parameters;const double original_lab_elapsed=lab_elapsed;const bool original_lab_running=lab_running;
    auto* const original_editor_identity=editor.get();auto* const original_sim_identity=sim.get();
    Dictionary metadata;
    for(const auto& key:get_meta_list())if(get_meta(key).get_type()!=Variant::OBJECT)metadata[key]=get_meta(key);
    const String old_page=page,old_language=language,old_file_action=file_action,old_message=message,old_drawer=flight_drawer;
    const auto old_focus=map_focus,old_part_id=flight_part_id;const auto old_keys=flight_keys;
    const auto old_part_ids=flight_part_ids,old_target_keys=flight_target_keys,old_palette=palette_ids,
        old_targets=target_ids,old_materials=material_ids,old_presets=preset_names,old_paths=save_paths,old_imports=imported_save_paths;
    const auto old_camera=camera,old_pan=design_pan,old_mouse=last_mouse;
    const double old_span=span_km,old_ship_scale=ship_scale,old_design_scale=design_scale,old_transfer=transfer_seconds;
    const bool old_started=started,old_refitting=refitting,old_pause=paused_before_menu,old_translation=translation_mode,
        old_map=map_view,old_dragging=dragging,old_pan_drag=pan_drag,old_refreshing=refreshing,old_focus_window=window_focused;
    const Vector2 original_ui_size=get_size();
    const int old_max_fps=Engine::get_singleton()->get_max_fps();
    const String folder=ProjectSettings::get_singleton()->globalize_path("user://settings_selftest_"+String::num_uint64(Time::get_singleton()->get_ticks_usec()));
    String created_save;std::vector<String> lab_test_files;bool restored=false,test_folder_available=false;
    auto original_editor=std::move(editor);auto original_sim=std::move(sim);
    auto restore=[&] {
        if(restored)return;
        // Remove this test's named slot, known report files and empty report folder.
        // No existing directories or recursively enumerated paths are removed.
        std::exception_ptr file_error;
        try {
            for(const auto& path:lab_test_files)if(FileAccess::file_exists(path))DirAccess::remove_absolute(path);
            if(test_folder_available&&!created_save.is_empty()&&FileAccess::file_exists(created_save))DirAccess::remove_absolute(created_save);
            if(test_folder_available&&DirAccess::dir_exists_absolute(folder))DirAccess::remove_absolute(folder);
            if(had_settings_file)write_bytes("user://settings.json",original_settings_file);
            else if(FileAccess::file_exists("user://settings.json"))DirAccess::remove_absolute(ProjectSettings::get_singleton()->globalize_path("user://settings.json"));
        }catch(...){file_error=std::current_exception();}
        cancel_laboratory();lab_parameters=original_lab;lab_elapsed=original_lab_elapsed;lab_running=original_lab_running;refreshing=true;editor=std::move(original_editor);sim=std::move(original_sim);preferences=original_preferences;
        page=old_page;language=old_language;file_action=old_file_action;message=old_message;flight_drawer=old_drawer;
        map_focus=old_focus;flight_part_id=old_part_id;flight_keys=old_keys;flight_part_ids=old_part_ids;flight_target_keys=old_target_keys;
        palette_ids=old_palette;target_ids=old_targets;material_ids=old_materials;preset_names=old_presets;save_paths=old_paths;imported_save_paths=old_imports;
        camera=old_camera;design_pan=old_pan;last_mouse=old_mouse;span_km=old_span;ship_scale=old_ship_scale;design_scale=old_design_scale;transfer_seconds=old_transfer;
        started=old_started;refitting=old_refitting;paused_before_menu=old_pause;translation_mode=old_translation;map_view=old_map;
        dragging=old_dragging;pan_drag=old_pan_drag;window_focused=old_focus_window;
        for(const auto& key:get_meta_list())remove_meta(key);
        const auto keys=metadata.keys();for(int i=0;i<keys.size();++i)set_meta(keys[i],metadata[keys[i]]);
        apply_ui_style(this,original_style);
        set_size(original_ui_size);refreshing=false;rebuild();refreshing=old_refreshing;Engine::get_singleton()->set_max_fps(old_max_fps);restored=true;
        if(file_error)std::rethrow_exception(file_error);
    };
    ScopeExit restoration(restore);

    editor=std::make_unique<BlueprintEditor>(catalog.get());editor->set_blueprint(catalog->presets.at(0));
    sim=std::make_unique<Simulation>(catalog.get());sim->systems_step=update_systems;sim->reset(editor->blueprint,false);
    // Older preferences have no uiStyle and open in Tranquility Protocol.
    preferences=original_preferences;preferences.erase("uiStyle");preferences.erase("enhancedFusionPlumes");apply_ui_style(this,false);
    language="zh-CN";preferences["language"]="zh-CN";preferences["aiDifficulty"]="normal";
    preferences["currency"]="CNY";preferences["lengthUnit"]="auto";preferences["speedUnit"]="auto";preferences["temperatureUnit"]="K";
    preferences["maxFPS"]=120;preferences["materialDetail"]="standard";preferences["patternScale"]=1.;preferences["materialReflection"]="strong";
    preferences["renderScale"]=.75;preferences["textureQuality"]="low";preferences["showShadows"]=false;
    preferences["simplePlumes"]=true;preferences["showParticles"]=false;preferences["showPartBoxes"]=true;
    for(const char* key:{"infiniteFuel","infiniteElectricity","indestructible","neverOverheat"})preferences[key]=sim->settings[key]=false;
    sim->difficulty="normal";sim->paused=false;started=true;refitting=false;paused_before_menu=false;map_view=false;
    translation_mode=false;dragging=pan_drag=false;flight_keys.clear();flight_drawer="";save_paths.clear();imported_save_paths.clear();
    for(const auto& key:get_meta_list())remove_meta(key);refreshing=false;page="assembly";navigate("settings");

    auto named=[&](const String& name){return find_settings_node(screen,name);};
    auto press=[&](const String& name) {
        auto* control=Object::cast_to<Button>(named(name));require(control&&!control->is_disabled(),"enabled button exists: "+raw(name));
        control->emit_signal("pressed");
    };
    auto choose=[&](const String& key,int index) {
        auto* control=Object::cast_to<OptionButton>(named("Setting_"+key));
        require(control&&index>=0&&index<control->get_item_count(),"option exists: "+raw(key));
        control->select(index);control->emit_signal("item_selected",index);
    };
    auto toggle=[&](const String& key,bool enabled) {
        auto* control=Object::cast_to<CheckBox>(named("Setting_"+key));require(control&&!control->is_disabled(),"checkbox exists: "+raw(key));
        control->set_pressed_no_signal(enabled);control->emit_signal("toggled",enabled);
    };
    auto edit_slot_name=[&](String value){
        auto* field=Object::cast_to<LineEdit>(named("LunarSlotName"));
        require(field&&field->is_editable()&&field->get_max_length()==40,"editable forty-character slot name is present");
        field->set_text(value);field->emit_signal("text_changed",value);
    };
    const auto baseline_preferences=preferences;const auto baseline_blueprint=editor->blueprint;
    require(page=="settings"&&String(get_meta("settings_origin"))=="assembly","settings opens with the assembly return origin");
    require(Object::cast_to<ScrollContainer>(named("SettingsContent")),"settings content is a native scroll container");
    for(const char* tab:{"basic","game","language","graphics","sound"}) {
        press("SettingsTab_"+String(tab));require(String(get_meta("settings_tab"))==tab,"tab selection is stored");
        for(const char* peer:{"basic","game","language","graphics","sound"}) {
            auto* control=Object::cast_to<Button>(named("SettingsTab_"+String(peer)));
            require(control&&control->is_pressed()==(std::string(peer)==tab),"exactly the active settings tab is selected");
            for(const auto* state:{"normal","hover","pressed","hover_pressed","focus"}){Ref<StyleBoxFlat> style=control->get_theme_stylebox(state);require(style.is_valid()&&style->get_corner_radius(CORNER_TOP_LEFT)==0&&style->get_corner_radius(CORNER_TOP_RIGHT)==0&&style->get_corner_radius(CORNER_BOTTOM_LEFT)==0&&style->get_corner_radius(CORNER_BOTTOM_RIGHT)==0,"settings tabs retain square corners in every hover/selection/focus state");}
        }
        require(preferences==baseline_preferences&&editor->blueprint==baseline_blueprint,"tab changes preserve preferences and blueprint");
    }
    report["checks"].push_back("five_native_tabs_and_scroll_preserve_models");
    require(text(settings_draft(this),"uiStyle")=="tranquility"&&!lunar_palette::second_sun(),"legacy settings default to Tranquility Protocol");
    require(!flag(settings_draft(this),"enhancedFusionPlumes",true),"legacy graphics settings default to naked-eye fusion plumes");

    press("SettingsTab_basic");require(!find_settings_node(screen,"settings_lab"),"settings has no laboratory entry");
    press("settings_help");auto* help=Object::cast_to<TextEdit>(screen->find_child("HelpContent",true,false));require(help&&help->get_text().contains(u("模型与假设"))&&help->get_text().contains(u("胶囊油箱与组合装甲"))&&help->get_text().contains(u("轨道节点、安全检查与 Δv"))&&help->get_text().length()>9000,"original physics help chapters and current navigation rules are present");
    return_to_previous_page();require(page=="settings","help returns to its settings origin");
    press("SettingsTab_sound");toggle("armorSounds",false);choose("armorSoundVolume",1);
    toggle("musicEnabled",false);choose("musicVolume",3);
    require(!flag(settings_draft(this),"armorSounds",true)&&number(settings_draft(this),"armorSoundVolume")==.25&&
        !flag(settings_draft(this),"musicEnabled",true)&&number(settings_draft(this),"musicVolume")==.75,"both audio controls stage switches and levels");
    press("SettingsTab_game");
    auto* visible_check=Object::cast_to<CheckBox>(named("Setting_showOrbit"));require(visible_check&&visible_check->get_theme_icon("checked")->get_width()==22&&visible_check->get_theme_icon("unchecked")->get_width()==22,"settings use explicit high-contrast 22-pixel checkboxes");
    for(int i=0;i<4;++i) {
        choose("enemyAiDifficulty",i);choose("friendlyAiDifficulty",3-i);const char* keys[]={"easy","normal","hard","extreme"};
        require(text(settings_draft(this),"enemyAiDifficulty")==keys[i]&&text(settings_draft(this),"friendlyAiDifficulty")==keys[3-i],"all four independent faction difficulties update only the draft");
        require(sim->difficulty=="normal"&&preferences==baseline_preferences,"difficulty stays live only after apply");
    }
    for(const char* key:{"infiniteFuel","infiniteElectricity","indestructible","neverOverheat"}) {
        toggle(key,true);require(flag(settings_draft(this),key)&&!flag(sim->settings,key)&&!flag(preferences,key),"cheat toggles are staged");
    }
    for(const char* key:{"showOrbit","showKkvOrbits","showApsides","showTelemetry","showPerformance"}) {
        toggle(key,false);require(!flag(settings_draft(this),key),"flight checkbox is staged");
    }
    choose("maxFPS",1);require(number(settings_draft(this),"maxFPS")==100&&number(preferences,"maxFPS")==120,"FPS limit is staged");
    press("SettingsTab_language");choose("currency",2);choose("lengthUnit",3);choose("speedUnit",3);choose("temperatureUnit",1);choose("language",1);
    require(language=="zh-CN"&&preferences==baseline_preferences,"language and unit controls do not apply early");
    require(text(settings_draft(this),"language")=="en"&&text(settings_draft(this),"currency")=="EUR","language and currency draft selections are retained");
    require(text(settings_draft(this),"lengthUnit")=="mm"&&text(settings_draft(this),"speedUnit")=="km/h"&&text(settings_draft(this),"temperatureUnit")=="°C","three unit draft selections are retained");
    const auto warmed_shader=tank_surface_canvas_shader();
    press("settings_apply");
    require(tank_surface_canvas_shader()==warmed_shader,"display units and gameplay settings retain the exact prewarmed shader resource");
    require(effects_volume(preferences)==0&&!flag(preferences,"musicEnabled",true)&&number(preferences,"musicVolume")==.75,"applied sound and music controls persist independently");
    press("SettingsTab_sound");toggle("armorSounds",true);press("settings_apply");
    auto* audio_test_button=Object::cast_to<Button>(named("SettingsTab_sound"));audio_test_button->emit_signal("button_down");audio_test_button->emit_signal("button_up");
    auto* voice=Object::cast_to<AudioStreamPlayer2D>(get_node_or_null("LunarMotion/InterfaceClickVoice"));
    require(voice&&voice->get_stream().is_valid()&&std::abs(voice->get_volume_db()-20*std::log10(.25))<.01,"a real UI button starts a synthesized click at the applied SFX gain");
    const auto tone=voice->get_stream();require(tone.is_valid()&&tone->is_class("AudioStreamWAV")&&PackedByteArray(tone->get("data")).size()==2160&&tone->get_length()>.04&&tone->get_length()<.05,"UI feedback uses a short 24kHz PCM sample");
    voice->stop();
    toggle("armorSounds",false);press("settings_apply");
    audio_test_button=Object::cast_to<Button>(named("SettingsTab_sound"));audio_test_button->emit_signal("button_down");audio_test_button->emit_signal("button_up");
    require(!voice->is_playing()&&effects_volume(preferences)==0,"global mute prevents actual UI play as well as armor output");
    toggle("armorSounds",true);press("settings_apply");
    require(text(preferences,"friendlyAiDifficulty")=="easy"&&text(preferences,"enemyAiDifficulty")=="extreme","different friendly/enemy levels survive apply and unrelated sound edits");
    require(language=="en"&&sim->difficulty=="extreme","applying updates language and current AI difficulty");
    for(const char* key:{"infiniteFuel","infiniteElectricity","indestructible","neverOverheat"})require(flag(preferences,key)&&flag(sim->settings,key),"applying commits all four friendly-flight cheats");
    require(number(preferences,"maxFPS")==100&&text(preferences,"currency")=="EUR","applying commits FPS and currency");
    require(chosen_unit("m")=="mm"&&std::abs(convert_unit(1,"m","mm")-1000)<1e-8,"applied length conversion keeps canonical metres");
    require(chosen_unit("m/s")=="km/h"&&std::abs(convert_unit(1,"m/s","km/h")-3.6)<1e-8,"applied speed conversion keeps canonical metres per second");
    require(chosen_unit("K")=="°C"&&std::abs(convert_unit(273.15,"K","°C"))<1e-8,"applied temperature conversion keeps canonical kelvin");
    const auto persisted=Json::parse(raw(read_text("user://settings.json")));require(persisted==preferences,"applying persists the same complete preferences");
    require(editor->blueprint==baseline_blueprint,"applying display settings never changes blueprint physics data");
    report["checks"].push_back("draft_signals_apply_language_units_difficulty_fps_and_four_cheats");

    const auto applied_preferences=preferences;
    press("SettingsTab_graphics");
    auto* gpu=Object::cast_to<CheckBox>(named("Setting_webgpuNormals"));require(gpu&&gpu->is_disabled()&&gpu->is_pressed(),"developer procedural material GPU rendering is shown as automatic");
    choose("materialDetail",0);choose("patternScale",0);choose("materialReflection",0);choose("renderScale",2);choose("textureQuality",2);
    toggle("showShadows",true);toggle("simplePlumes",false);toggle("showParticles",true);toggle("showPartBoxes",false);
    require(preferences==applied_preferences,"graphics options leave the live renderer preferences unchanged before apply");
    press("settings_reset_graphics");auto reset=settings_draft(this);
    require(text(reset,"materialDetail")=="high"&&number(reset,"patternScale")==.5&&text(reset,"materialReflection")=="normal","graphics reset stages original material defaults");
    require(number(reset,"renderScale")==1&&text(reset,"textureQuality")=="auto"&&!flag(reset,"simplePlumes"),"graphics reset stages original image defaults");
    require(flag(reset,"showShadows")&&flag(reset,"showParticles")&&!flag(reset,"showPartBoxes"),"graphics reset stages original effects defaults");
    require(preferences==applied_preferences,"graphics reset does not apply itself");
    press("settings_back");require(page=="assembly"&&!has_meta("settings_draft_json"),"return cancels pending settings and returns to assembly");
    require(preferences==applied_preferences,"cancelling reset preserves the applied settings");
    navigate("settings");press("SettingsTab_graphics");
    require(text(settings_draft(this),"materialDetail")=="standard"&&number(settings_draft(this),"renderScale")==.75,"reopening reconstructs draft from applied values");
    choose("materialDetail",3);choose("patternScale",4);choose("materialReflection",2);choose("renderScale",1);choose("textureQuality",2);press("settings_apply");
    require(number(preferences,"shipTextureMin")==128&&number(preferences,"shipTextureMax")==1024,"applying material profile derives its original detail bounds");
    require(number(preferences,"shipTextureScale")==2&&std::abs(number(preferences,"materialRoughnessScale")-.55)<1e-9,"applying derives pattern and roughness controls");
    require(number(preferences,"renderScale")==1&&text(preferences,"textureQuality")=="high","applying commits image quality choices");
    report["checks"].push_back("graphics_draft_reset_cancel_reopen_and_material_profile_apply");

    {
        const auto initial=preferences;
        auto* plume=Object::cast_to<CheckBox>(named("Setting_enhancedFusionPlumes"));
        require(plume&&!plume->is_pressed()&&plume->get_text()==u("Enhance fusion plumes"),
                "fusion display starts unchecked with the translated label");
        toggle("enhancedFusionPlumes",true);
        press("SettingsTab_game");press("SettingsTab_graphics");
        require(flag(settings_draft(this),"enhancedFusionPlumes")&&preferences==initial,
                "fusion enhancement survives tab changes as a draft only");
        press("settings_apply");
        auto enhanced=initial;enhanced["enhancedFusionPlumes"]=true;
        require(preferences==enhanced&&Json::parse(raw(read_text("user://settings.json")))==enhanced,
                "applying scientific enhancement persists only the display switch");
        choose("graphicsPreset",0);
        require(flag(settings_draft(this),"enhancedFusionPlumes"),"quality presets retain the chosen fusion display");
        press("settings_reset_graphics");
        require(!flag(settings_draft(this),"enhancedFusionPlumes",true)&&preferences==enhanced,
                "graphics reset stages the naked-eye display");
        press("settings_back");navigate("settings");press("SettingsTab_graphics");
        plume=Object::cast_to<CheckBox>(named("Setting_enhancedFusionPlumes"));
        require(plume&&plume->is_pressed()&&preferences==enhanced,"cancel and reopen retain the applied display");
        toggle("enhancedFusionPlumes",false);press("settings_apply");
        require(preferences==initial&&Json::parse(raw(read_text("user://settings.json")))==initial&&editor->blueprint==baseline_blueprint,
                "naked-eye mode round-trips independently of other settings and the blueprint");
        report["checks"].push_back("fusion_display_legacy_draft_apply_preset_reset_cancel_reopen");
    }

    {
        auto* styles=Object::cast_to<OptionButton>(named("Setting_uiStyle"));
        require(styles&&styles->get_item_count()==2&&styles->get_selected()==0&&
                styles->get_item_text(0)==u("静海协议（TRANQUILITY PROTOCOL）")&&
                styles->get_item_text(1)==u("第二太阳（SECOND SUN）")&&
                styles->get_item_icon(0).is_valid()&&styles->get_item_icon(1).is_valid(),
                "two bilingual UI styles have independent palette previews");
        const auto before_style=preferences;
        const auto before_style_blueprint=editor->blueprint;
        const auto shader=tank_surface_canvas_shader();
        choose("uiStyle",1);
        require(text(settings_draft(this),"uiStyle")=="second_sun"&&preferences==before_style&&!lunar_palette::second_sun(),
                "selecting a UI style only changes the draft");
        press("SettingsTab_game");press("SettingsTab_graphics");
        require(text(settings_draft(this),"uiStyle")=="second_sun","UI style draft survives changing tabs");
        press("settings_apply");
        auto expected=before_style;expected["uiStyle"]="second_sun";
        require(lunar_palette::second_sun()&&preferences==expected&&Json::parse(raw(read_text("user://settings.json")))==expected,
                "applying Second Sun saves only the UI style");
        require(editor->blueprint==before_style_blueprint&&tank_surface_canvas_shader()==shader,
                "style changes do not change the blueprint or regenerate material shaders");
        choose("graphicsPreset",0);
        require(text(settings_draft(this),"uiStyle")=="second_sun","graphics presets retain UI style");
        press("settings_reset_graphics");
        require(text(settings_draft(this),"uiStyle")=="tranquility"&&lunar_palette::second_sun(),"restoring defaults stages the original UI style");
        press("settings_back");
        require(page=="assembly"&&preferences==expected&&lunar_palette::second_sun(),"return discards all uncommitted graphics changes");
        navigate("settings");press("SettingsTab_graphics");
        styles=Object::cast_to<OptionButton>(named("Setting_uiStyle"));
        require(styles&&styles->get_selected()==1,"reopening settings shows Second Sun");
        choose("uiStyle",0);press("settings_apply");
        require(!lunar_palette::second_sun()&&preferences==before_style&&Json::parse(raw(read_text("user://settings.json")))==before_style,
                "switching back to Tranquility Protocol restores the stored settings");
        report["checks"].push_back("ui_style_legacy_draft_apply_persistence_preset_cancel_restore");
    }

    press("SettingsTab_basic");
    const auto before_slots=preferences;
    for(bool blueprint:{false,true}){
        auto* address=Object::cast_to<LineEdit>(named(blueprint?"Setting_blueprintAddress":"Setting_savegameAddress"));
        require(address&&!address->is_editable()&&address->get_text()==lunar_directory(blueprint),"settings shows the fixed game storage folder");
    }
    require(!DirAccess::dir_exists_absolute(folder)&&DirAccess::make_dir_recursive_absolute(folder)==OK,"test report folder is newly created");
    test_folder_available=true;
    const String trial_path=lunar_slot_path(false,6);
    require(!FileAccess::file_exists(trial_path),"private settings fixture uses an empty slot");
    created_save=trial_path;
    press("SettingsTab_sound");toggle("armorSounds",!flag(settings_draft(this),"armorSounds"));press("SettingsTab_basic");
    const auto staged=settings_draft(this);
    press("save_blueprint");
    require(page=="slots"&&bool(get_meta("lunar_slot_blueprint",false)),"settings opens the blueprint slot collection");
    press("LunarSlotBack");
    require(page=="settings"&&settings_draft(this)==staged,"blueprint cancel returns to the staged settings");

    sync_scene();const auto before_save=stable_world(*sim);
    press("save_save");press("LunarSlot6");edit_slot_name(u("事务存档"));press("LunarSlotBack");
    require(page=="settings"&&!FileAccess::file_exists(created_save)&&stable_world(*sim)==before_save,"cancelling a named save leaves the slot and world untouched");
    press("save_save");press("LunarSlot6");edit_slot_name(u("事务存档"));press("LunarSlotCommit");
    require(page=="settings"&&settings_draft(this)==staged&&preferences==before_slots&&String(get_meta("settings_origin"))=="assembly","saving returns to the same settings draft and origin");
    require(FileAccess::file_exists(created_save)&&stable_world(*sim)==before_save,"committing the named slot preserves the live world");
    const auto previous=read_lunar_document(created_save);
    require(text(previous,"slotName")=="事务存档","chosen display name is retained in the slot");
    Simulation loaded(catalog.get());loaded.restore(previous);
    require(loaded.ships.size()==sim->ships.size()&&loaded.player_id==sim->player_id&&std::abs(loaded.time-sim->time)<1e-9,"saved slot restores the current fleet and time");
    press("save_save");press("LunarSlot6");edit_slot_name(u("覆盖测试"));press("LunarSlotCommit");
    require(page=="slots"&&read_lunar_document(created_save)==previous,"overwrite prompt keeps the existing slot intact");
    press("LunarSlotBack");
    require(page=="settings"&&read_lunar_document(created_save)==previous,"back cancels a pending overwrite");
    press("save_save");press("LunarSlot6");edit_slot_name(u("覆盖测试"));press("LunarSlotCommit");press("LunarSlotCommit");
    require(page=="settings"&&text(read_lunar_document(created_save),"slotName")=="覆盖测试","explicit second confirmation replaces the selected slot");
    press("settings_back");
    require(page=="assembly"&&!has_meta("settings_draft_json")&&preferences==before_slots,"return discards the settings draft");
    report["checks"].push_back("fixed_directories_named_slot_cancel_restore_and_overwrite");

    {
        // Real byte limits and deliberately misleading suffixes. All files are
        // confined to this self-test's fresh profile and registered for cleanup.
        const String disguised_save=folder.path_join("flight.ship.json");
        const String disguised_blueprint=folder.path_join("blueprint.save.json");
        lab_test_files.push_back(disguised_save);lab_test_files.push_back(disguised_blueprint);
        auto limit_rejected=[&](const std::function<void()>& operation,const char* expected) {
            try{operation();}catch(const std::runtime_error& error){return std::string(error.what()).find(expected)!=std::string::npos;}
            return false;
        };
        {
            Json large=previous;large["byteLimitFixture"]=std::string(MAX_BLUEPRINT_TEXT_BYTES,'x');
            write_lunar_slot(false,6,u("容量边界"),large);
            {auto file=FileAccess::open(created_save,FileAccess::READ);require(file.is_valid()&&file->get_length()>MAX_BLUEPRINT_TEXT_BYTES&&file->get_length()<MAX_FLIGHT_SAVE_BYTES,"a real named flight slot can exceed64MiB without exceeding256MiB");}
            require(DirAccess::copy_absolute(created_save,disguised_save)==OK,"copy the actual large save under a blueprint suffix");
            const auto loaded=read_lunar_document(disguised_save);
            require(text(loaded,"format")=="orbital-flight-save"&&loaded.at("byteLimitFixture").get_ref<const std::string&>().size()==MAX_BLUEPRINT_TEXT_BYTES,"flight content above64MiB loads despite a misleading suffix");
            const String oversized_blueprint=lunar_slot_path(true,6);
            require(!FileAccess::file_exists(oversized_blueprint),"oversized blueprint write fixture starts with an empty slot");
            large["format"]="orbital-flight-blueprint";
            require(limit_rejected([&]{write_lunar_slot(true,6,u("容量边界"),large);},"64 MiB")&&!FileAccess::file_exists(oversized_blueprint),"oversized blueprint serialization is rejected before any slot is created");
        }
        write_lunar_slot(false,6,u("覆盖测试"),previous);
        {
            auto file=FileAccess::open(disguised_blueprint,FileAccess::WRITE);require(file.is_valid(),"create a bounded actual-byte blueprint fixture");
            file->store_string("{\"format\":\"orbital-flight-blueprint\"}");
            const std::string padding(1024*1024,' ');
            while(file->get_position()<MAX_BLUEPRINT_TEXT_BYTES){const auto count=std::min<uint64_t>(padding.size(),MAX_BLUEPRINT_TEXT_BYTES-file->get_position());file->store_buffer(reinterpret_cast<const uint8_t*>(padding.data()),count);}
        }
        require(text(read_lunar_document(disguised_blueprint),"format")=="orbital-flight-blueprint","exactly64MiB blueprint is accepted even with save suffix");
        {auto file=FileAccess::open(disguised_blueprint,FileAccess::READ_WRITE);require(file.is_valid(),"open actual boundary fixture");file->seek_end();file->store_8(' ');}
        require(limit_rejected([&]{read_lunar_document(disguised_blueprint);},"64 MiB"),"64MiB plus one actual byte cannot bypass blueprint limit by using a save suffix");
        {auto file=FileAccess::open(disguised_save,FileAccess::READ_WRITE);require(file.is_valid()&&file->resize(int64_t(MAX_FLIGHT_SAVE_BYTES)+1)==OK,"extend the private save beyond the absolute read boundary");}
        require(limit_rejected([&]{read_lunar_document(disguised_save);},"256 MiB"),"256MiB plus one is rejected before allocating/parsing the input");
        for(const auto& path:{disguised_save,disguised_blueprint})require(DirAccess::remove_absolute(path)==OK,"remove large private byte-limit fixtures promptly");
        report["checks"].push_back("slot_document_kind_actual_bytes_64MiB_blueprint_256MiB_save_and_misleading_suffixes");
    }

    page="flight";sim->paused=false;started=true;paused_before_menu=false;navigate("settings");
    require(sim->paused&&String(get_meta("settings_origin"))=="flight","opening settings pauses the current flight and stores its origin");
    press("SettingsTab_game");toggle("infiniteFuel",false);action("back");
    require(page=="flight"&&!sim->paused&&!has_meta("settings_draft_json"),"global back route cancels the draft and resumes the original flight pause state");
    require(flag(sim->settings,"infiniteFuel")&&flag(preferences,"infiniteFuel"),"back cancels an unapplied cheat toggle");
    navigate("settings");press("settings_home");require(page=="menu"&&!has_meta("settings_draft_json"),"home discards its draft and returns to the menu");
    report["checks"].push_back("settings_origins_cancel_and_flight_pause_restore");

    {
        // Exercise the real keyboard handler, including repeat/release events,
        // rather than invoking the page-return helper directly.
        auto escape=[&](bool pressed,bool echo=false){Ref<InputEventKey> event;event.instantiate();event->set_physical_keycode(KEY_ESCAPE);event->set_keycode(KEY_ESCAPE);event->set_pressed(pressed);event->set_echo(echo);_unhandled_input(event);};
        for(bool was_paused:{false,true}){
            page="flight";sim->paused=was_paused;paused_before_menu=was_paused;flight_keys.clear();rebuild();
            const auto applied_preferences=preferences,applied_settings=sim->settings,blueprint=editor->blueprint;const double before_time=sim->time;
            escape(true);
            require(page=="settings"&&sim->paused&&String(get_meta("settings_origin"))=="flight","Escape opens settings directly from flight and pauses it");
            escape(true,true);require(page=="settings"&&sim->paused,"holding Escape does not echo back out of settings");
            escape(false);require(page=="settings","releasing Escape does not change the current page");
            press("SettingsTab_game");toggle("infiniteFuel",!flag(applied_preferences,"infiniteFuel"));
            require(flag(settings_draft(this),"infiniteFuel")!=flag(applied_preferences,"infiniteFuel"),"Escape return test stages a genuinely different unapplied setting");
            escape(true);
            require(page=="flight"&&sim->paused==was_paused&&!has_meta("settings_draft_json"),"a fresh Escape returns to the same running or paused flight and cancels the draft");
            escape(false);
            require(preferences==applied_preferences&&sim->settings==applied_settings&&editor->blueprint==blueprint&&sim->time==before_time,"Escape roundtrip applies no pending setting and does not advance or replace the flight or blueprint");
            action("menu");require(page=="menu"&&sim->paused,"the explicit menu command remains a separate route to the home menu");
        }
        report["flightEscape"]={{"runningFlightRoundTrip",true},{"pausedFlightRoundTrip",true},{"keyEchoIgnored",true},{"keyReleaseIgnored",true},{"draftCancelled",true},{"menuCommandUnchanged",true},{"homeButtonUnchanged",true}};
        report["checks"].push_back("flight_escape_settings_native_keys_echo_release_pause_and_draft_restore");
    }

    {
        const auto saved=editor->blueprint,selection=editor->selection;
        auto a=catalog->default_part("tank-small","p-armor-a"),b=catalog->default_part("tank-small","p-armor-b",2,0),frame=catalog->default_part("armor-frame","p-armor-frame");fit_armor_frame(*catalog,frame,a);Json support=Json::array({a,b,frame});edit_armor_frame(*catalog,frame,support,"extrude",{{"side",1},{"lengthM",2.}});editor->set_blueprint({{"name","Native independent frame armor UI"},{"rootId","p-armor-a"},{"parts",Json::array({frame,a,b})}});editor->select("p-armor-frame");navigate("assembly");set_meta("assembly_budget_open",true);rebuild();
        require(named("AssemblyArmorProfile")&&named("AssemblyArmorEmpty")&&named("AssemblyArmorTotals"),"blueprint inspector includes cross-section, empty state and armor totals");
        press("AssemblyArmorPreset");require(editor->blueprint["parts"][0]["armor"].size()==2&&editor->blueprint["parts"][1].value("armor",Json::array()).empty()&&editor->blueprint["parts"][2].value("armor",Json::array()).empty(),"preset installs the double aluminum shield on the shared outer frame while both enclosed tanks stay bare");
        auto* totals=Object::cast_to<Label>(named("AssemblyArmorTotals"));require(totals&&totals->get_text().contains(u("装甲"))&&totals->get_text().contains(u(text(preferences,"currency","CNY")))&&totals->get_text().contains("104.0"),"armor totals show independent frame mass, chosen currency, actual extent and layer count: "+(totals?raw(totals->get_text()):"missing"));
        auto* thickness=Object::cast_to<SpinBox>(named("AssemblyArmorThickness"));auto* slider=Object::cast_to<HSlider>(named("AssemblyArmorThicknessSlider"));require(thickness&&slider&&thickness->get_min()==.1&&thickness->get_max()==50&&slider->get_min()==.1&&slider->get_max()==50,"armor thickness inputs share the physical model limits");const auto before_thickness=editor->blueprint;slider->set_value(4.5);require(thickness->get_value()==4.5&&number(editor->blueprint["parts"][0]["armor"][1],"thicknessMm")==4.5&&editor->blueprint["parts"][1].value("armor",Json::array()).empty(),"slider changes actual frame armor and synchronizes numeric input without adding tank armor");require(named("AssemblyArmorThicknessSlider")==slider,"dragging armor slider does not rebuild the active control");editor->undo();require(editor->blueprint==before_thickness,"one slider value change can be undone for the whole frame");rebuild();
        auto* gap=Object::cast_to<SpinBox>(named("AssemblyArmorGap"));auto* gap_slider=Object::cast_to<HSlider>(named("AssemblyArmorGapSlider"));require(gap&&gap_slider&&gap->get_max()==500&&gap_slider->get_max()==500,"gap range agrees with blueprint validation");gap->set_value(150);require(gap_slider->get_value()==150&&number(editor->blueprint["parts"][0]["armor"][1],"gapMm")==150,"numeric gap changes the slider and physical frame layer");
        auto* material=Object::cast_to<Button>(named("AssemblyArmorMaterial"));require(material,"armor material opens a sortable native form");material->emit_signal("pressed");auto* table=Object::cast_to<Tree>(named("ArmorMaterialTable"));require(table&&table->get_root(),"sortable armor material table is visible");int chosen=-1;auto ids=Json::parse(raw(String(get_meta("assembly_armor_materials"))));for(size_t i=0;i<ids.size();++i)if(ids[i]=="M-02")chosen=int(i);require(chosen>=0,"existing 7075 material is selectable");TreeItem* row=nullptr;for(auto* candidate=table->get_root()->get_first_child();candidate;candidate=candidate->get_next())if(String(candidate->get_metadata(0))=="M-02")row=candidate;require(row,"7075 row is present in the material table");table->set_selected(row,0);table->emit_signal("item_selected");press("ArmorMaterialApply");auto* info=Object::cast_to<Label>(named("AssemblyArmorMaterialInfo"));require(editor->blueprint["parts"][0]["armor"][1]["materialId"]=="M-02"&&info&&info->get_text().contains("572")&&info->get_text().contains("503")&&info->get_text().contains(u("密度")),"material signal changes armor and displays source strength/state details");
        press("AssemblyArmorCopy");require(editor->blueprint["parts"][0]["armor"].size()==3&&editor->blueprint["parts"][1].value("armor",Json::array()).empty(),"copy layer preserves the independent frame and enclosed tank separation");press("AssemblyArmorIn");require(int(get_meta("assembly_armor_layer"))==1,"inward button moves selected outer layer toward the body");press("AssemblyArmorRemove");require(editor->blueprint["parts"][0]["armor"].size()==2,"remove button deletes the selected physical layer");
        press("AssemblyArmorTrialToggle");auto* diameter=Object::cast_to<SpinBox>(named("AssemblyArmorTrial_diameterMm"));require(diameter&&named("AssemblyArmorProjectileMaterial")&&named("AssemblyArmorTrial_speedKmS")&&named("AssemblyArmorTrial_angleDeg"),"original non-destructive impact estimate inputs exist");diameter->set_value(6);const auto immutable=editor->blueprint;press("AssemblyArmorTest");auto* result=Object::cast_to<Label>(named("AssemblyArmorTrialResult"));require(editor->blueprint==immutable&&result&&result->get_text().contains(u("球体质量"))&&result->get_text().contains(u("残能"))&&result->get_text().contains(u("不损伤蓝图")),"estimate uses physical results while leaving armor, health and temperature unchanged");gap=Object::cast_to<SpinBox>(named("AssemblyArmorGap"));gap->set_value(151);require(!has_meta("assembly_armor_result"),"changing armor invalidates the displayed previous estimate");
        press("AssemblyArmorSources");auto* source=Object::cast_to<TextEdit>(named("AssemblyArmorSourceText"));require(source&&source->get_text().contains("NASA SN3-91-42")&&source->get_text().contains("Kaiser")&&source->get_text().contains("https://")&&source->get_text().contains(u("0.4–19 mm")),"material data panel contains native catalog metadata, reference URLs and formula limits");
        auto* demand=Object::cast_to<Control>(named("AssemblyDemandPanel"));auto* properties=Object::cast_to<Control>(named("AssemblyPropertiesPanel"));require(demand&&properties&&!demand->get_global_rect().intersects(properties->get_global_rect()),"full armor editor remains in properties without covering lower demand charts");
        for(int i=2;i<8;++i)press("AssemblyArmorAdd");auto* add=Object::cast_to<Button>(named("AssemblyArmorAdd"));auto* copy=Object::cast_to<Button>(named("AssemblyArmorCopy"));require(add&&copy&&add->is_disabled()&&copy->is_disabled(),"eight layers disables adding and copying");
        auto* before_total=Object::cast_to<Label>(named("AssemblyArmorTotals"));String old_total=before_total->get_text();editor->frame_command("set",{{"index",0},{"diameterM",2.5}});refresh_assembly_armor();require(before_total->get_text()!=old_total,"changing a frame station diameter refreshes actual armor mass and material cost");
        editor->set_blueprint(saved);editor->selection=selection;remove_meta("assembly_armor_scroll");rebuild();
        report["checks"].push_back("independent_frame_armor_cross_section_layer_order_sliders_materials_trial_sources_and_demand_split");
    }

    navigate("assembly");const auto lab_blueprint=editor->blueprint;auto lab_selection=editor->selection;const bool was_refitting=refitting;
    auto* lab_entry=Object::cast_to<Button>(screen->find_child("AssemblyLaboratory",true,false));require(lab_entry&&!lab_entry->is_disabled(),"laboratory entry belongs to the blueprint toolbar");lab_entry->emit_signal("pressed");require(page=="lab","laboratory opens from blueprint construction");laboratory_action("back");require(page=="assembly"&&editor->blueprint==lab_blueprint&&editor->selection==lab_selection&&refitting==was_refitting,"laboratory return preserves blueprint, selection and refit mode");
    action("lab");return_to_previous_page();require(page=="assembly","Escape from laboratory returns to blueprint construction");action("lab");action("menu");require(page=="assembly","laboratory generic back also returns to blueprint construction");
    set_meta("assembly_budget_open",false);action("assembly_budget");for(auto key:{"power","low","high","crew"})require(screen->find_child("Demand_"+u(key),true,false),"blueprint design demand chart exists: "+std::string(key));
    auto* demand_panel=Object::cast_to<Control>(screen->find_child("AssemblyDemandPanel",true,false));auto* properties_panel=Object::cast_to<Control>(screen->find_child("AssemblyPropertiesPanel",true,false));require(demand_panel&&properties_panel&&selection_label,"demand panel and actual part inspector coexist");require(!demand_panel->get_global_rect().intersects(properties_panel->get_global_rect()),"right column demand panel and properties occupy separate rectangles");
    require(std::abs(demand_panel->get_global_position().x-properties_panel->get_global_position().x)<1&&demand_panel->get_global_position().y>=properties_panel->get_global_rect().get_end().y-1,"demand panel is below properties in the same right column");
    editor->add_part("battery-5kwh",100,100);rebuild();auto* body_choice=Object::cast_to<OptionButton>(screen->find_child("DemandBodyPicker",true,false));require(body_choice&&body_choice->get_item_count()>1&&!body_choice->is_disabled(),"disconnected bodies have separate selectable budgets");body_choice->select(body_choice->get_item_count()-1);body_choice->emit_signal("item_selected",body_choice->get_item_count()-1);auto isolated=Json::parse(raw(String(get_meta("demand_data"))));require(isolated["rows"].size()==1&&number(isolated["capacity"],"power")==0,"isolated battery does not borrow another hull's solar generation");require(property_x&&selection_label,"isolated-body properties remain editable with the demand panel open");double old_x=property_x->get_value(),next_x=old_x+property_x->get_step();if(next_x>property_x->get_max())next_x=old_x-property_x->get_step();double expected_x=canonical_input(next_x,"part_x");property_x->set_value(next_x);bool edited=false;for(const auto& p:editor->blueprint["parts"])if(text(p,"id")==editor->selection.front())edited=std::abs(number(p,"x")-expected_x)<1e-6;require(edited&&screen->find_child("Demand_power",true,false),"editing a part does not replace the independent demand panel");action("assembly_budget_close");require(selection_label&&!screen->find_child("AssemblyDemandPanel",true,false),"closing demand panel preserves the actual part inspector");
    for(const auto& it:catalog->parts.items())if(text(it.value(),"category")=="crew"){assembly_palette_hover(u(it.key()));auto* info=Object::cast_to<Label>(get_meta("assembly_preview_info").get_validated_object());require(info&&info->get_text().contains(u("乘员容量"))&&info->get_text().contains(u("初始乘员")),"crew library description includes capacity and initial crew");break;}
    navigate("lab");auto lab_click=[&](const String& command){auto* b=Object::cast_to<Button>(screen->find_child("LabAction_"+command,true,false));require(b!=nullptr,"laboratory button exists: "+raw(command));b->emit_signal("pressed");rebuild();};
    lab_click("source_blueprint");require(lab_parameters["blueprint"]==catalog->normalize_blueprint(editor->blueprint),"laboratory current-ship source copies the complete editor blueprint");const auto immutable_editor=editor->blueprint;lab_click("source_plate");lab_click("armor_double");lab_click("armor_copy");require(lab_parameters["blueprint"]["parts"][0]["armor"].size()==3,"laboratory copies an actual armor layer");lab_click("armor_remove");require(lab_parameters["blueprint"]["parts"][0]["armor"].size()==2,"laboratory removes the chosen armor layer");
    laboratory_numeric(4.5,"armor/thicknessMm");require(number(lab_parameters["blueprint"]["parts"][0]["armor"][std::clamp(int(get_meta("lab_armor_layer",0)),0,1)],"thicknessMm")==4.5,"laboratory thickness changes the physical armor stack");require(screen->find_child("LabArmorProfile",true,false)&&screen->find_child("LabScene",true,false)&&screen->find_child("LabReportText",true,false),"laboratory has the armor section, native ship scene and bottom report");
    require(screen->find_child("LabThicknessSlider",true,false)&&screen->find_child("LabGapSlider",true,false)&&screen->find_child("LabArmorMaterialInfo",true,false),"laboratory restores both physical armor sliders and material details");
    if(!bool(get_meta("lab_trial_open",false)))lab_click("trial_toggle");auto unmodified_trial=lab_parameters["blueprint"];laboratory_action("calculate_protection");require(lab_parameters["blueprint"]==unmodified_trial&&has_meta("lab_trial_result")&&String(get_meta("lab_trial_result")).contains(u("吸收")),"laboratory armor calculator uses a copy and returns actual absorbed/residual energy");
    if(!bool(get_meta("lab_material_sources_open",false)))lab_click("material_sources");auto* lab_sources=Object::cast_to<TextEdit>(screen->find_child("LabMaterialSourceText",true,false));require(lab_sources&&lab_sources->get_text().contains("NASA SN3-91-42")&&lab_sources->get_text().contains("MAT-090"),"laboratory source view includes full material catalogue and model applicability");lab_click("material_sources");
    auto* pause=Object::cast_to<Button>(screen->find_child("LabAction_pause",true,false));require(pause&&pause->is_disabled(),"laboratory pause is disabled before a trial");
    auto await_lab_slice=[&]{for(int i=0;i<5000&&lab_job.valid();++i){update_laboratory(0);std::this_thread::sleep_for(std::chrono::milliseconds(1));}require(!lab_job.valid(),"laboratory bounded worker slice returns to the UI");};
    laboratory_action("run");await_lab_slice();require(lab_parameters.contains("lastReport")&&lab_running&&lab_session,"asynchronous laboratory owns a persistent physical session");
    require(flag(lab_parameters["lastReport"],"observationUnlimited")&&!lab_parameters["lastReport"]["bodies"].empty(),"interactive trial reports all rigid bodies without a total observation limit");
    update_laboratory(.05);await_lab_slice();const String lab_report=folder+String("/trial.lab.json");require(!FileAccess::file_exists(lab_report),"laboratory report test path is unused");lab_test_files.push_back(lab_report);laboratory_action("export_report");require(file_action=="save_lab_report","report export button uses the actual file route");path_selected(lab_report);file_dialog->hide();
    auto exported_lab=Json::parse(raw(read_text(lab_report)));require(FileAccess::file_exists(lab_report)&&exported_lab["bodies"]==lab_parameters["lastReport"]["bodies"]&&exported_lab["events"]==lab_parameters["lastReport"]["events"]&&exported_lab.contains("sourceEnergyJ"),"report file contains the actual body, resource, armor, event and energy state");
    double trial_time=lab_elapsed;laboratory_action("pause");update_laboratory(.1);require(!lab_running&&lab_elapsed==trial_time,"pausing freezes the trial clock");laboratory_action("pause");update_laboratory(.05);await_lab_slice();require(lab_running&&lab_elapsed>trial_time,"continuing advances the same persistent trial");
    laboratory_numeric(7,"angleDeg");require(!lab_running&&!lab_parameters.contains("lastReport")&&!lab_session,"parameter changes discard the independent session and previous results");require(editor->blueprint==immutable_editor,"lab armor and physics do not modify the construction blueprint");
    auto* boxes=Object::cast_to<CheckBox>(screen->find_child("LabToggle_boxes",true,false));require(boxes!=nullptr,"laboratory display switches exist");boxes->set_pressed(!boxes->is_pressed());require(bool(get_meta("lab_boxes",false))==boxes->is_pressed(),"laboratory checkbox controls collision outlines");
        laboratory_action("reset");rebuild();require(lab_parameters["blueprint"]["parts"][0]["armor"].size()==1,"reset restores the source armor rather than the damaged trial copy");const String lab_input=folder+String("/source.blueprint.json");require(!FileAccess::file_exists(lab_input),"laboratory import test path is unused");lab_test_files.push_back(lab_input);{auto out=FileAccess::open(lab_input,FileAccess::WRITE);require(out.is_valid(),"import fixture file opens");out->store_string(u(immutable_editor.dump()));}laboratory_action("import_blueprint");path_selected(lab_input);file_dialog->hide();require(lab_parameters["blueprint"]==catalog->normalize_blueprint(immutable_editor)&&!lab_parameters.contains("lastReport"),"blueprint import loads a real file and discards stale trial results");laboratory_action("back");require(page=="assembly","laboratory returns to construction after a trial");
    navigate("menu");press("Menu_start");press("Menu_diagnostics");auto* report_dialog=Object::cast_to<AcceptDialog>(named("RuntimeReportDialog"));require(report_dialog&&report_dialog->is_visible(),"main-menu feedback opens a visible report dialog rather than an invisible status message");
    auto* report_description=Object::cast_to<TextEdit>(named("ReportDescription"));auto* diagnostics_display=Object::cast_to<TextEdit>(named("ReportDiagnostics"));require(report_description&&report_description->is_editable()&&diagnostics_display&&!diagnostics_display->is_editable()&&diagnostics_display->get_text().contains("version"),"report dialog provides editable user description and real runtime diagnostics");
    report_description->set_text(u("Clicking the report entry now opens a report window."));report_description->emit_signal("text_changed");require(String(get_meta("report_description"))==report_description->get_text(),"feedback description is captured from actual text-edit signals");
    const String feedback_export=folder+String("/feedback.report.json");lab_test_files.push_back(feedback_export);report_dialog->emit_signal("custom_action",String("export"));require(file_action=="save_diagnostics","feedback export button selects the diagnostics save route");path_selected(feedback_export);file_dialog->hide();auto exported_feedback=Json::parse(raw(read_text(feedback_export)));require(text(exported_feedback,"userDescription")==raw(report_description->get_text())&&exported_feedback.contains("version")&&exported_feedback.contains("engineTrackedMemoryBytes")&&exported_feedback["engineTrackedMemoryBytes"].is_number(),"exported feedback contains the user description and actual application diagnostics");require(String(get_meta("report_export_path"))==feedback_export,"feedback export records the successful destination");
    report["checks"].push_back("main_menu_report_dialog_description_and_actual_json_export");
    {
        const auto display_preferences=preferences,world_before=stable_world(*sim),blueprint_before=editor->blueprint;
        preferences["lengthUnit"]="mm";preferences["speedUnit"]="km/h";preferences["temperatureUnit"]="\u00b0C";preferences["currency"]="CNY";
        require(raw(unit_value(1,"m",2))=="1K mm","compact length display retains the selected unit after conversion");
        require(raw(unit_value(1,"m/s",2))=="3.60 km/h","compact display preserves ordinary converted speed precision");
        require(raw(unit_value(273.15,"K",2))==u8"0.00 \u00b0C"&&raw(unit_value(233.15,"K",2))==u8"-40.00 \u00b0C","compact display preserves selected Celsius offsets and negative temperatures");
        require(raw(unit_value(999999,"W",0))=="1 MW"&&raw(unit_value(1000,"kW",2))=="1 MW","power display promotes rounding boundaries without repeated unit prefixes");
        require(raw(money_value(150))=="CNY 1.05K","money display applies the existing currency rate before compacting");
        require(compact_number(1000)=="1K"&&compact_number(1e6)=="1M"&&compact_number(1e9)=="1G"&&compact_number(-999999)=="-1M","native display uses compact decimal groups and signed rounding");
        require(compact_number(.0000123,2)=="0.0000123"&&compact_number(INFINITY)==u8"\u2014","compact display retains small nonzero values and hides nonfinite values");
        require(stable_world(*sim)==world_before&&editor->blueprint==blueprint_before,"display formatting never changes physics, resources or blueprint values");
        preferences=display_preferences;report["checks"].push_back("compact_numbers_units_currency_and_canonical_state_preservation");
    }
    navigate("menu");press("Menu_settings");press("SettingsTab_language");
    const auto shader_before_units=tank_surface_canvas_shader();
    choose("lengthUnit",3);choose("speedUnit",3);choose("temperatureUnit",1);press("settings_apply");
    press("settings_back");press("Menu_start");press("Choice_mode_create");press("Choice_new_blueprint");
    auto* grid_step=Object::cast_to<SpinBox>(named("AssemblyGridStep"));
    require(page=="assembly"&&grid_step&&std::abs(canonical_input(grid_step->get_value(),"assembly_grid_step")-double(get_meta("assembly_grid_step",.25)))<1e-6,"menu settings to creative blueprint roundtrip produces an editable, correctly scaled grid input");
    require(shader_before_units==tank_surface_canvas_shader(),"unit changes preserve prewarmed shaders through menu, mode choice and blueprints");
    report["checks"].push_back("menu_units_apply_return_create_blueprint_keeps_warm_resources");

    set_size({1600,900});editor->add_part("tank-small",20,20);editor->set_property("fuelKg",1.);
    set_meta("assembly_budget_open",true);set_meta("assembly_split_ratio",.8);rebuild();
    auto report_scroll=[&] {return Object::cast_to<ScrollContainer>(named("AssemblyDemandScroll"));};
    auto layout_report=[&] {
        auto* scroll=report_scroll();require(scroll!=nullptr,"real assembly demand scroll exists");
        std::function<void(Node*,int)> layout=[&](Node* node,int pass){
            if(pass==0)if(auto* c=Object::cast_to<Control>(node))c->notification(Control::NOTIFICATION_THEME_CHANGED);
            if(auto* container=Object::cast_to<Container>(node))container->notification(Container::NOTIFICATION_SORT_CHILDREN);
            for(int i=0;i<node->get_child_count();++i)layout(node->get_child(i),pass);
            if(auto* control=Object::cast_to<Control>(node))control->update_minimum_size();
        };
        for(int pass=0;pass<8;++pass){
            layout(scroll,pass);
            // Container emits this after sorting when driven by the idle queue.
            scroll->emit_signal("sort_children");
        }
    };
    layout_report();auto* old_report_scroll=report_scroll();
    old_report_scroll->set_v_scroll(70);int report_position=old_report_scroll->get_v_scroll();
    require(report_position>5,"demand panel actually scrolled before editing");
    Button* fill=nullptr;
    const auto buttons=screen->find_children("*","Button",true,false);
    for(int i=0;i<buttons.size();++i)if(auto* b=Object::cast_to<Button>(buttons[i]);b&&b->get_text()==tr_text("装满推进剂")){fill=b;break;}
    require(fill!=nullptr,"selected tank exposes a real fill control");
    fill->emit_signal("pressed");layout_report();
    require(report_scroll()!=old_report_scroll&&report_scroll()->get_v_scroll()==report_position,"a property button rebuild restores the real demand panel scroll position, expected "+std::to_string(report_position)+", actual "+std::to_string(report_scroll()->get_v_scroll()));
    report["checks"].push_back("assembly_property_edit_restores_real_demand_scroll");
    {
        // Verify updated graphics preset, celestial effects, SOI toggle,
        // keyboard controls tab rebinding/reset, and EN/RU translations.
        navigate("settings");
        press("SettingsTab_graphics");
        choose("graphicsPreset",0);
        auto low_draft=settings_draft(this);
        require(text(low_draft,"graphicsPreset")=="low"&&text(low_draft,"celestialEffects")=="off"&&!flag(low_draft,"showShadows"),"low graphics preset stages performance values");
        choose("graphicsPreset",3);
        auto ultra_draft=settings_draft(this);
        require(text(ultra_draft,"graphicsPreset")=="ultra"&&number(ultra_draft,"renderScale")==1.25&&text(ultra_draft,"textureQuality")=="5x"&&text(ultra_draft,"celestialEffects")=="high","ultra graphics preset stages full quality values");
        press("SettingsTab_game");
        toggle("showSoi",false);
        require(!flag(settings_draft(this),"showSoi",true),"SOI solid-line display toggle is staged");
        toggle("showSoi",true);
        press("SettingsTab_controls");
        require(String(get_meta("settings_tab"))=="controls"&&named("SettingKey_delete_node")&&named("SettingKey_toggle_map"),"controls tab exposes rebindable keyboard controls");
        press("SettingKey_toggle_map");
        require(String(get_meta("settings_rebind_action"))=="toggle_map","clicking a key binding enters capture mode");
        Ref<InputEventKey> bind_n;bind_n.instantiate();bind_n->set_physical_keycode(KEY_N);bind_n->set_keycode(KEY_N);bind_n->set_pressed(true);_unhandled_input(bind_n);
        require(!has_meta("settings_rebind_action")&&int64_t(number(settings_draft(this)["keyBindings"],"toggle_map"))==int64_t(KEY_N),"pressing a new key stages the rebinding");
        press("settings_apply");
        require(int64_t(number(preferences["keyBindings"],"toggle_map"))==int64_t(KEY_N),"applied key binding persists in preferences");
        press("settings_reset_controls");press("settings_apply");
        require(int64_t(number(preferences["keyBindings"],"toggle_map"))==int64_t(KEY_M),"reset controls restores default M key");
        const String prev_lang=language;
        language="en";
        require(tr_text("键盘操作")=="Controls"&&tr_text("太阳")=="Sun"&&tr_text("画面与画质")=="Graphics & Quality","English translations cover new settings and solar bodies");
        language="ru";
        require(tr_text("键盘操作")==u("Управление")&&tr_text("太阳")==u("Солнце"),"Russian translations cover new settings and solar bodies");
        language=prev_lang;
        report["checks"].push_back("graphics_preset_celestial_fx_soi_controls_rebind_and_en_ru_locales");
    }
    restore();require(lunar_palette::second_sun()==original_style&&preferences==original_preferences&&page==old_page&&language==old_language&&editor.get()==original_editor_identity&&sim.get()==original_sim_identity,"test restores the original model identities and application settings");
    require(FileAccess::file_exists("user://settings.json")==had_settings_file,"test restores the original settings file presence");
    if(had_settings_file)require(read_bytes("user://settings.json")==original_settings_file,"test restores the exact original settings file bytes");
    require(!FileAccess::file_exists(created_save)&&!DirAccess::dir_exists_absolute(folder),"test removes only its own temporary save and empty folder");
    report["assertions"]=assertions;report["passed"]=true;return report;
}
}
