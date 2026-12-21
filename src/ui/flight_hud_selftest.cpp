#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/menu_button.hpp>
#include <godot_cpp/classes/popup_menu.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include "godot/app.hpp"
#include "lunar_palette.hpp"
#include "core/navigation.hpp"
#include "core/celestial_system.hpp"
#include "core/celestial.hpp"
#include "core/projectiles.hpp"
#include "core/systems.hpp"
#include "core/time_warp.hpp"
#include "key_bindings.hpp"
#include "core/combat_benchmark.hpp"
#include "core/damage_effects.hpp"
#include "navigation_lunar.hpp"
#include "navigation_display.hpp"
#include "fleet_agent_ui.hpp"
#include "kkv_control.hpp"
#include "celestial_map_model.hpp"
#include <godot_cpp/classes/check_box.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/h_slider.hpp>
#include <godot_cpp/classes/panel.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <functional>
#include <stdexcept>

using namespace moonflight;
namespace godot {
namespace {
String u(const std::string& value){return String::utf8(value.c_str());}
std::string raw(const String& value){return value.utf8().get_data();}
Node* find_hud(Node* root,const std::function<bool(Node*)>& predicate){
    if(!root)return nullptr;if(predicate(root))return root;
    for(int i=0;i<root->get_child_count();++i)if(auto* found=find_hud(root->get_child(i),predicate))return found;
    return nullptr;
}
class HudRestore {
    std::function<void()> restore;
public:
    explicit HudRestore(std::function<void()> fn):restore(std::move(fn)){}
    ~HudRestore(){try{restore();}catch(const std::exception& error){UtilityFunctions::printerr("FLIGHT_HUD_TEST_RESTORE_ERROR ",u(error.what()));}}
};
}

Json MoonFlightApp::self_test_flight_hud(){
    Json report{{"scope","native flight control signals and simulation state, no pixel or GPU assertions"},{"checks",Json::array()}};
    size_t assertions=0;
    auto require=[&](bool okay,const std::string& detail){++assertions;if(!okay)throw std::runtime_error("Flight HUD self-test: "+detail);};
    require(catalog&&sim&&editor&&catalog->presets.size()>1,"application models and the original weapons blueprint exist");
    const Json original_preferences=preferences;
    Dictionary metadata;for(const auto& key:get_meta_list())if(get_meta(key).get_type()!=Variant::OBJECT)metadata[key]=get_meta(key);
    const String old_page=page,old_language=language,old_file_action=file_action,old_message=message,old_drawer=flight_drawer;
    const auto old_part=flight_part_id,old_focus=map_focus;const auto old_keys=flight_keys;
    const auto old_parts=flight_part_ids,old_targets=flight_target_keys,old_palette=palette_ids,old_target_ids=target_ids,
        old_materials=material_ids,old_presets=preset_names,old_saves=save_paths,old_imports=imported_save_paths;
    const auto old_camera=camera,old_pan=design_pan,old_mouse=last_mouse;
    const Vector2 old_size=get_size(),old_layout=layout_size;
    const double old_span=span_km,old_scale=ship_scale,old_design_scale=design_scale,old_transfer=transfer_seconds,old_resize_timer=resize_timer;
    const bool old_started=started,old_refit=refitting,old_pause=paused_before_menu,old_translation=translation_mode,
        old_map=map_view,old_dragging=dragging,old_pan_drag=pan_drag,old_refreshing=refreshing,
        old_window_focused=window_focused,old_resize_pending=resize_pending;
    const int old_max_fps=Engine::get_singleton()->get_max_fps();
    auto* const old_sim_identity=sim.get();auto* const old_editor_identity=editor.get();
    auto original_sim=std::move(sim);auto original_editor=std::move(editor);bool restored=false;
    auto restore=[&]{
        if(restored)return;refreshing=true;sim=std::move(original_sim);editor=std::move(original_editor);preferences=original_preferences;
        page=old_page;language=old_language;file_action=old_file_action;message=old_message;flight_drawer=old_drawer;
        flight_part_id=old_part;map_focus=old_focus;flight_keys=old_keys;flight_part_ids=old_parts;flight_target_keys=old_targets;
        palette_ids=old_palette;target_ids=old_target_ids;material_ids=old_materials;preset_names=old_presets;save_paths=old_saves;imported_save_paths=old_imports;
        camera=old_camera;design_pan=old_pan;last_mouse=old_mouse;span_km=old_span;ship_scale=old_scale;design_scale=old_design_scale;transfer_seconds=old_transfer;
        started=old_started;refitting=old_refit;paused_before_menu=old_pause;translation_mode=old_translation;map_view=old_map;
        dragging=old_dragging;pan_drag=old_pan_drag;window_focused=old_window_focused;set_size(old_size);
        for(const auto& key:get_meta_list())remove_meta(key);
        const auto keys=metadata.keys();for(int i=0;i<keys.size();++i)set_meta(keys[i],metadata[keys[i]]);
        selected_kkv_key.clear();kkv_link_lost_elapsed=0.;hit_shake_energy=0.;hit_shake_offset=Vector2();
        clear_sensor_visual_cache();refreshing=false;rebuild();refreshing=old_refreshing;layout_size=old_layout;resize_pending=old_resize_pending;resize_timer=old_resize_timer;
        Engine::get_singleton()->set_max_fps(old_max_fps);restored=true;
    };
    HudRestore restoration(restore);

    editor=std::make_unique<BlueprintEditor>(catalog.get());editor->set_blueprint(catalog->presets.at(1));
    sim=std::make_unique<Simulation>(catalog.get());sim->systems_step=update_systems;sim->settings["realtimeBudget"]=false;sim->reset(editor->blueprint,false);
    language="zh-CN";preferences["language"]="zh-CN";preferences["showPerformance"]=false;preferences["showTelemetry"]=true;
    preferences["showOrbit"]=true;preferences["showKkvOrbits"]=true;preferences["showApsides"]=true;
    started=true;refitting=false;paused_before_menu=false;sim->paused=false;map_view=false;translation_mode=false;
    flight_drawer="";flight_keys.clear();camera={};ship_scale=35;map_focus="earth";refreshing=false;
    for(const auto& key:get_meta_list())remove_meta(key);
    // This is a bounded logical layout fixture, not a claim about the actual
    // monitor, GPU presentation resolution or measured rendering performance.
    set_size({1600,900});page="flight";rebuild();
    require(sim->controllable(*sim->player()),"the original weapons blueprint can receive flight commands");
    const auto player_id=sim->player_id;
    auto button_for=[&](const String& command){return Object::cast_to<Button>(find_hud(screen,[&](Node* node){return Object::cast_to<Button>(node)&&node->has_meta("flight_command")&&String(node->get_meta("flight_command"))==command;}));};
    auto press=[&](const String& command){auto* button=button_for(command);require(button&&!button->is_disabled(),"enabled native button exists: "+raw(command));if(button->is_toggle_mode())button->set_pressed_no_signal(!button->is_pressed());button->emit_signal("pressed");};
    auto option_for=[&](const String& field){return Object::cast_to<OptionButton>(find_hud(screen,[&](Node* node){return Object::cast_to<OptionButton>(node)&&node->has_meta("flight_option")&&String(node->get_meta("flight_option"))==field;}));};
    auto choose=[&](const String& field,int index){auto* picker=option_for(field);require(picker&&index>=0&&index<picker->get_item_count(),"native option exists: "+raw(field));picker->select(index);picker->emit_signal("item_selected",index);};
    auto choose_warp=[&](double value){choose("warp",time_warp_index(value));};
    auto held=[&](Key key,bool down){auto* button=Object::cast_to<Button>(find_hud(screen,[&](Node* node){return Object::cast_to<Button>(node)&&node->has_meta("flight_hold_key")&&int64_t(node->get_meta("flight_hold_key"))==int64_t(key);}));require(button&&!button->is_disabled(),"native held button exists");button->emit_signal(down?"button_down":"button_up");};
    auto ai_task=[&](int id){
        auto* menu=Object::cast_to<MenuButton>(screen->find_child("FlightAITasks",true,false));
        require(menu!=nullptr,"AI task menu exists on the active flight HUD");
        menu->emit_signal("about_to_popup");
        auto* popup=menu->get_popup();const int index=popup->get_item_index(id);
        require(index>=0&&!popup->is_item_disabled(index),"AI task is available on the real command menu");
        popup->emit_signal("id_pressed",id);
    };
    auto abort_and_take_manual=[&]{
        press("flight_abort");
        require(friendly_ai_proxy_enabled(*sim->player()),"aborting the maneuver keeps the player-enabled AI proxy");
        press(String("flight_ai_proxy:")+u(sim->player_id));
        require(!friendly_ai_proxy_enabled(*sim->player()),"the player explicitly takes manual control using the real proxy switch");
    };
    auto object=[&](const String& key)->Object*{return has_meta(key)?get_meta(key).get_validated_object():nullptr;};
    auto keyboard=[&](Key code,bool down){Ref<InputEventKey> event;event.instantiate();event->set_physical_keycode(code);event->set_pressed(down);_unhandled_input(event);};

    require(button_for("flight_thermal")&&button_for("flight_thermal")->get_text()==u("状态"),"flight tab exposes the complete status panel");
    press("flight_weapons");require(!button_for("flight_sensor_window"),"weapon drawer no longer contains the detailed sensor observation entry");require(button_for("flight_close")&&button_for("flight_close")->get_text()==u("收起"),"weapon drawer keeps its compact collapse control");
    for(const auto& command:{String("flight_thermal"),String("parts")}){press(command);auto* collapse=Object::cast_to<Button>(screen->find_child("FlightSideDrawerCollapse",true,false));require(collapse&&collapse->get_text()==u("收起")&&collapse->get_custom_minimum_size()==Vector2(48,26)&&collapse->get_v_size_flags()==Control::SIZE_SHRINK_CENTER,"status and part drawers use the weapon-sized collapse control");press("flight_close");require(flight_drawer.is_empty(),"collapse really hides the active side drawer");}
    for(const auto& key:{"attitude_button_target","attitude_button_anti_target","attitude_button_target_normal"}){auto* b=Object::cast_to<Button>(object(key));require(b&&b->is_disabled(),"target-relative buttons disabled without designated target");}
    require(button_for("flight_route")&&button_for("flight_route")->is_disabled(),"automatic route disabled without target");
    require(!button_for("flight_rendezvous"),"rendezvous is merged into node execution without a second control");
    sim->target_id="body:moon";update_flight_hud();refresh_attitude_controls();
    const std::vector<std::string> modes={"manual","hold","prograde","retrograde","radial-out","radial-in","target","anti-target","target-normal"};
    for(const auto& mode:modes){
        press("mode:"+u(mode));require(sim->mode==mode,"attitude button changes the live mode");
        for(const auto& peer:modes){auto* control=Object::cast_to<Button>(object("attitude_button_"+u(peer).replace("-","_")));require(control&&control->is_pressed()==(peer==mode),"exactly one attitude control follows the model");}
    }
    report["checks"].push_back("nine_attitude_buttons_have_exclusive_model_highlights");

    press("engine");require(sim->engine_latched,"engine click latches ignition");press("engine");require(!sim->engine_latched,"second engine click stops ignition");
    keyboard(KEY_W,true);require(sim->engine_latched,"held W starts temporary ignition");keyboard(KEY_W,false);require(!sim->engine_latched,"releasing W stops its temporary ignition");
    press("engine");keyboard(KEY_W,true);keyboard(KEY_W,false);require(sim->engine_latched,"W release preserves a pre-existing ignition latch");press("engine");
    held(KEY_A,true);require(sim->input_turn==1&&sim->mode=="manual","left held control applies turn and releases attitude guidance");
    held(KEY_D,true);require(sim->input_turn==0,"opposing held turn controls cancel");held(KEY_A,false);require(sim->input_turn==-1,"releasing one control preserves its opposite");held(KEY_D,false);require(sim->input_turn==0&&flight_keys.empty(),"releasing all turn controls leaves no stuck input");
    held(KEY_S,true);require(flag(sim->player()->runtime,"brake"),"held S applies attitude braking");held(KEY_S,false);require(!flag(sim->player()->runtime,"brake"),"releasing S clears braking");
    press("translation");require(translation_mode,"translation button enables translation controls");held(KEY_I,true);require(sim->input_axial==1,"forward translation button applies axial input");held(KEY_I,false);held(KEY_J,true);require(sim->input_lateral==1,"left translation button applies lateral input");held(KEY_J,false);require(sim->input_axial==0&&sim->input_lateral==0&&flight_keys.empty(),"translation releases clear both axes");press("translation");
    auto* throttle=Object::cast_to<HSlider>(object("flight_throttle_slider"));require(throttle,"live throttle slider exists");throttle->set_value(.37);throttle->emit_signal("value_changed",.37);require(std::abs(sim->throttle-.37)<1e-9,"throttle signal changes canonical throttle");
    require(option_for("warp")&&option_for("warp")->get_item_count()==int(TIME_WARP_VALUES.size()),"native multiplier selector contains both slow-motion and original fast choices");
    require(option_for("warp")->get_item_text(0)==u("0.1×")&&option_for("warp")->get_item_text(1)==u("0.5×")&&option_for("warp")->get_item_text(2)==u("1×"),"slow-motion choices have exact labels and preserve normal speed");
    for(double value:{.1,.5,1.,10.}){choose_warp(value);update_flight_hud();require(sim->warp==value&&option_for("warp")->get_selected()==time_warp_index(value),"native multiplier selector and HUD retain the requested slow/normal/fast choice");}
    const Key slower=bound_key(preferences,"warp_down"),faster=bound_key(preferences,"warp_up");choose_warp(1.);keyboard(slower,true);keyboard(slower,false);require(sim->warp==.5,"slower shortcut steps from 1x to 0.5x");keyboard(slower,true);keyboard(slower,false);require(sim->warp==.1,"slower shortcut steps from 0.5x to 0.1x");keyboard(faster,true);keyboard(faster,false);require(sim->warp==.5,"faster shortcut steps from 0.1x to 0.5x");keyboard(faster,true);keyboard(faster,false);require(sim->warp==1.,"faster shortcut restores normal speed");
    action("warp:0.5");require(sim->warp==.5,"native automation action preserves the half-speed choice");action("warp:0.1");require(sim->warp==.1,"native automation action preserves the tenth-speed choice");choose_warp(1.);
    {
        const bool performance=flag(preferences,"showPerformance"),paused=sim->paused,limited=sim->physics_limited;const double actual=sim->actual_warp;
        preferences["showPerformance"]=false;sim->paused=false;sim->actual_warp=.1;sim->physics_limited=true;update_flight_hud();
        require(runtime_label&&runtime_label->get_text().begins_with(u("设定 1×"))&&runtime_label->get_text().contains(u("实际 0.1×"))&&runtime_label->get_text().contains(u("性能受限")),"HUD distinguishes the selected multiplier from measured limited progress");
        sim->paused=paused;sim->physics_limited=limited;sim->actual_warp=actual;preferences["showPerformance"]=performance;update_flight_hud();
    }
    report["checks"].push_back("manual_slow_motion_choices_shortcuts_actions_and_requested_actual_status");
    report["checks"].push_back("engine_latch_keyboard_release_held_buttons_translation_and_throttle");

    require(!button_for("flight_telemetry")&&!button_for("flight_zoom_in")&&!button_for("flight_zoom_out")&&!button_for("flight_zoom_reset"),"removed detailed-data and lower zoom controls do not occupy the HUD");
    for(const char* key:{"flight_clock","flight_status_caption","flight_engine_caption","flight_throttle_caption"}){
        auto* item=Object::cast_to<Label>(object(key));
        require(item&&item->get_theme_color("font_color").g>.67f,"star field labels retain high-contrast light ink");
    }
    auto* plate_caption=Object::cast_to<Label>(object("flight_attitude_status"));
    require(plate_caption&&plate_caption->get_theme_color("font_color").is_equal_approx(lunar_palette::color(lunar_palette::muted)),"panel labels use the active theme");
    auto* telemetry_control=Object::cast_to<Control>(screen->find_child("FlightTelemetry",true,false));require(telemetry_control&&!Object::cast_to<Panel>(telemetry_control),"telemetry is a transparent control without a panel border");
    auto* attitude_panel=Object::cast_to<Control>(screen->find_child("FlightAttitudePanel",true,false));
    for(const auto& name:{"FlightRadarPanel","FlightInfraredPanel"}){auto* sensor_panel=Object::cast_to<Control>(screen->find_child(name,true,false));require(sensor_panel&&attitude_panel&&std::abs(sensor_panel->get_position().y+sensor_panel->get_size().y-attitude_panel->get_position().y-attitude_panel->get_size().y)<.1,"sensor panel bottom aligns with the attitude panel: "+std::string(name));}
    report["checks"].push_back("transparent_telemetry_removed_controls_and_bottom_aligned_sensors");
    Vector2 side_position,side_size;
    for(const auto& item:std::vector<std::pair<String,String>>{{"flight_weapons","weapons"},{"parts","parts"},{"flight_thermal","thermal"},{"flight_save_window","save"}}){
        press(item.first);require(flight_drawer==item.second&&drawer&&screen->is_ancestor_of(drawer),"native command opens its real drawer");
        if(item.second=="weapons"){side_position=drawer->get_position();side_size=drawer->get_size();}
        if(item.second=="parts"||item.second=="thermal")require(drawer->get_position()==side_position&&drawer->get_size()==side_size,"parts and thermal use the same left-side dimensions as weapons");
        if(item.second=="save"){require(button_for("save_save")&&button_for("load_save")&&button_for("quicksave")&&button_for("quickload"),"save drawer contains the real save/load routes");}
        if(item.second=="thermal")for(auto key:{"power","low","high","crew"}){auto* chart=Object::cast_to<MoonFlightCanvas>(screen->find_child("Demand_"+u(key),true,false));require(chart&&bool(chart->get_meta("actual",false)),"thermal drawer exposes real demand chart: "+std::string(key));}
        press("flight_close");require(flight_drawer.is_empty(),"drawer close command returns to the unobscured HUD");
    }
    // The weapon-panel entry was intentionally removed. Keep coverage of the
    // retained sensor action without pretending that a visible button exists.
    require(!button_for("flight_sensor_window"),"removed detailed sensor entry stays absent after rebuilding every drawer");action("flight_sensor_window");require(flight_drawer=="sensors"&&drawer&&screen->is_ancestor_of(drawer),"retained sensor action opens its observation drawer");
    for(const char* key:{"flight_radar_overlay_canvas","flight_ir_overlay_canvas"}){auto* scope=Object::cast_to<MoonFlightCanvas>(object(key));require(scope&&drawer->is_ancestor_of(scope),"retained observation drawer contains its real sensor canvas");}
    press("flight_close");require(flight_drawer.is_empty(),"sensor observation closes through its retained drawer control");
    press("plan");require(map_view&&flight_drawer.is_empty()&&!drawer,"map maneuver command does not open the removed planning drawer");
    press("parts");press("flight_weapons");require(flight_drawer=="weapons"&&drawer&&drawer->get_name()==StringName("FlightWeaponsPanel"),"weapons replaces the open parts panel");
    press("flight_weapons");require(flight_drawer.is_empty()&&!drawer,"repeating the selected weapons button collapses all side panels");
    press("flight_thermal");press("parts");require(flight_drawer=="parts"&&!screen->find_child("FlightThermalPanel",true,false),"parts replaces the thermal panel");press("parts");require(flight_drawer.is_empty()&&!drawer,"repeating parts collapses the inspector");
    const auto selected_part=text(sim->player()->parts.front(),"id");select_flight_part(u(selected_part));rebuild();require(flight_drawer=="parts"&&flight_part_id==selected_part&&flight_detail&&!flight_detail->get_text().is_empty(),"part selection opens its status inspector and retains the highlight id");
    press("flight_thermal");require(flight_part_id.empty()&&flight_drawer=="thermal","switching from a selected part to thermal clears its highlight and cutaway");
    // Exercise the production hit-test with a rotated ship, nonzero pan and a
    // mirrored, rotated part. The separated pair has no overlapping silhouette.
    const Ship before_click_fixture=*sim->player();const auto before_click_camera=camera;const double before_click_scale=ship_scale;const bool before_click_map=map_view;const Json before_click_scene=sim->scene_state();
    auto click_tank=catalog->default_part("tank-small","hud-click-tank",3.2,-.9);click_tank["angle"]=-.37;click_tank["mirrored"]=true;
    sim->player()->parts=Json::array({catalog->default_part("tank-small","hud-click-other",-3.8,1.3),click_tank});sim->player()->state.theta=.63;sim->refresh_ship_stats(*sim->player());
    map_view=false;flight_drawer="";flight_part_id.clear();camera={1.2,-.8};ship_scale=30;rebuild();canvas->set_size(get_size());
    const auto click_com=sim->player()->stats.value("com",Json::object());Vec2d in_part{.21,-.17};if(flag(click_tank,"mirrored"))in_part.y=-in_part.y;
    auto on_ship=rotate(in_part,number(click_tank,"angle"))+Vec2d{number(click_tank,"x"),number(click_tank,"y")};auto on_screen=rotate(on_ship-Vec2d{number(click_com,"x"),number(click_com,"y")},sim->player()->state.theta)-camera;
    Ref<InputEventMouseButton> hit_part;hit_part.instantiate();hit_part->set_pressed(true);hit_part->set_button_index(MOUSE_BUTTON_LEFT);hit_part->set_position(canvas->get_size()*.5+Vector2(float(on_screen.x*ship_scale),float(-on_screen.y*ship_scale)));canvas->_gui_input(hit_part);rebuild();
    require(flight_part_id=="hud-click-tank"&&flight_drawer=="parts"&&drawer&&flight_detail&&!flight_detail->get_text().is_empty(),"actual ship-canvas click selects the rotated mirrored part and opens its live status window");
    canvas->set_size(get_size());Ref<InputEventMouseButton> empty_part;empty_part.instantiate();empty_part->set_pressed(true);empty_part->set_button_index(MOUSE_BUTTON_LEFT);empty_part->set_position({get_size().x-5,5});canvas->_gui_input(empty_part);rebuild();require(flight_part_id.empty()&&flight_drawer.is_empty()&&!drawer,"blank ship-view click closes the part status window and clears the highlight id");
    canvas->set_size(get_size());canvas->_gui_input(hit_part);rebuild();require(flight_part_id=="hud-click-tank","the same canvas hit can select the part again after blank dismissal");press("plan");require(map_view&&flight_part_id.empty()&&flight_drawer.is_empty(),"switching to maneuver planning clears part selection and its cutaway");
    *sim->player()=before_click_fixture;camera=before_click_camera;ship_scale=before_click_scale;map_view=before_click_map;sim->set_scene_state(before_click_scene);rebuild();
    require(sim->player()->parts==before_click_fixture.parts&&state_to_json(sim->player()->state)==state_to_json(before_click_fixture.state)&&(camera-before_click_camera).length()<1e-9&&ship_scale==before_click_scale&&map_view==before_click_map&&sim->scene_state()==before_click_scene,"temporary canvas hit fixture restores ship, view, camera and persisted presentation state");
    press("flight_weapons");require(flight_drawer=="weapons"&&target_picker&&target_picker->is_visible_in_tree(),"weapons can reopen after deselecting a part");
    report["checks"].push_back("exclusive_collapsible_side_panels_and_part_selection_blank_dismissal");

    auto* radar=Object::cast_to<MoonFlightCanvas>(object("flight_radar_fixed_canvas"));auto* infrared=Object::cast_to<MoonFlightCanvas>(object("flight_ir_fixed_canvas"));
    require(radar&&infrared&&radar!=infrared&&radar->is_visible_in_tree()&&infrared->is_visible_in_tree(),"radar and infrared have independent simultaneous fixed canvases");
    require(!button_for("flight_kkv_view")&&!button_for("flight_return_ship")&&!object("flight_kkv_button"),"dedicated KKV observer and return controls are removed");
    require(!button_for("flight_runtime:communicationsEnabled")&&!button_for("flight_runtime:radarEnabled"),"separate radar and communication switches are absent");
    press("flight_sensor_power");require(!flag(sim->player()->runtime,"radarEnabled",true)&&!flag(sim->player()->runtime,"communicationsEnabled",true),"single radar close disables active radar and communications together");
    require(object("flight_radar_fixed_canvas")&&object("flight_ir_fixed_canvas"),"turning radar off preserves both independent observation windows");
    press("flight_sensor_power");require(flag(sim->player()->runtime,"radarEnabled",true)&&flag(sim->player()->runtime,"communicationsEnabled",true),"single radar open restores radar and communications together");
    infrared=Object::cast_to<MoonFlightCanvas>(object("flight_ir_fixed_canvas"));radar=Object::cast_to<MoonFlightCanvas>(object("flight_radar_fixed_canvas"));require(infrared&&radar,"sensor canvases remain live after module switches");
    infrared->set_size({220,220});radar->set_size({220,220});set_meta("sensor_ir_zoom",1.);set_meta("sensor_ir_pan",Vector2());const double scale_before_sensor=ship_scale;
    Ref<InputEventMouseButton> wheel;wheel.instantiate();wheel->set_pressed(true);wheel->set_button_index(MOUSE_BUTTON_WHEEL_UP);wheel->set_position({110,100});infrared->_gui_input(wheel);
    require(double(get_meta("sensor_ir_zoom",1.))>1&&ship_scale==scale_before_sensor,"infrared wheel changes its own zoom without changing ship zoom");
    const double ir_zoom=double(get_meta("sensor_ir_zoom"));radar->_gui_input(wheel);require(double(get_meta("sensor_ir_zoom"))==ir_zoom&&ship_scale==scale_before_sensor,"radar input cannot change the separate infrared or flight zoom");
    Ref<InputEventMouseButton> removed_footer;removed_footer.instantiate();removed_footer->set_pressed(true);removed_footer->set_button_index(MOUSE_BUTTON_LEFT);removed_footer->set_position({125,207});infrared->_gui_input(removed_footer);require(double(get_meta("sensor_ir_zoom"))==ir_zoom,"the removed infrared footer has no hidden reset hit area");
    Ref<InputEventMouseButton> reset;reset.instantiate();reset->set_pressed(true);reset->set_button_index(MOUSE_BUTTON_RIGHT);reset->set_position({110,100});infrared->_gui_input(reset);
    require(double(get_meta("sensor_ir_zoom"))==1&&Vector2(get_meta("sensor_ir_pan"))==Vector2(),"infrared reset restores only its own pan and zoom");
    infrared->_gui_input(wheel);Ref<InputEventKey> reset_key;reset_key.instantiate();reset_key->set_pressed(true);reset_key->set_keycode(KEY_0);infrared->_gui_input(reset_key);require(double(get_meta("sensor_ir_zoom"))==1&&Vector2(get_meta("sensor_ir_pan"))==Vector2(),"infrared zero-key reset remains available without footer buttons");
    report["checks"].push_back("simultaneous_sensor_windows_unified_power_weapon_only_kkv_and_scope_input");

    // Launch through the production weapon button. The observer receives an
    // actual projectile created by fire_ship_weapon, not a fabricated JSON dot.
    // Contact-menu coverage uses an explicit sensor bench. Default ship designs
    // are allowed to omit radar or face their instruments in another direction.
    auto contact_search=catalog->default_part("radar-search-small","hud-contact-search",200,200);contact_search["angle"]=-PI/2;
    auto contact_tracking=catalog->default_part("radar-phased-panel","hud-contact-tracking",205,200);
    // These remote sensor benches test observation, while later tests use the
    // original ship's main engine. Keep their actual mass centres on its axis.
    for(auto* bench:{&contact_search,&contact_tracking}){const auto& d=catalog->definition(*bench);const Vec2d centre{number(d,"armorFirstMomentXKgM")/std::max(1.,number(d,"dryMassKg")),number(d,"massCenterOffsetY",number(d,"centerOffsetY"))};(*bench)["y"]=-rotate(centre,number(*bench,"angle")).y;}
    sim->player()->parts.push_back(contact_search);sim->player()->parts.push_back(contact_tracking);sim->refresh_ship_stats(*sim->player());
    auto enemy=*sim->player();enemy.id="hud-selftest-target";enemy.name="HUD self-test target";enemy.faction="enemy";enemy.ai=false;enemy.runtime.erase("combatAI");
    enemy.state.x+=10*std::cos(sim->player()->state.theta);enemy.state.y+=10*std::sin(sim->player()->state.theta);sim->ships.push_back(std::move(enemy));
    update_systems(*sim,0);sim->target_id="";rebuild();
    auto near_state=sim->ships.back().state;auto long_search=catalog->default_part("radar-search-large","hud-long-search");long_search["radarDetectionAngleDeg"]=360;
    const double tracking_range=std::max(number(catalog->definition(contact_tracking),"trackingRangeKm"),number(sim->player()->runtime.value("radar",Json::object()),"trackingRangeKm")),outside_tracking=tracking_range*1.5,long_search_range=number(catalog->definition(long_search),"searchRangeKm");
    require(tracking_range>0&&outside_tracking<long_search_range,"search-only contact fixture lies beyond the current tracking range and inside the current search range");sim->player()->parts.push_back(long_search);
    sim->ships.back().state.x=sim->player()->state.x+outside_tracking*std::cos(sim->player()->state.theta);sim->ships.back().state.y=sim->player()->state.y+outside_tracking*std::sin(sim->player()->state.theta);update_systems(*sim,0);rebuild();
    report["radarRangeBoundary"]={{"trackingRangeKm",tracking_range},{"testDistanceKm",outside_tracking},{"searchRangeKm",long_search_range}};
    auto* radar_caption=Object::cast_to<Label>(object("flight_radar_status"));require(radar_caption&&!radar_caption->get_text().contains(u("还需"))&&!radar_caption->get_text().contains(u("下次"))&&!radar_caption->get_text().contains(u("间隔")),"undesignated contacts never supply an arbitrary orbit compute countdown");
    require(!known_contact(*sim,"ship:hud-selftest-target").is_null(),"search radar detects contact beyond tracking range");show_contact_menu("ship:hud-selftest-target",{650,300});
    require(button_for("flight_lock_contact:ship:hud-selftest-target")&&button_for("flight_lock_contact:ship:hud-selftest-target")->is_disabled(),"contact menu greys lock outside actual tracking range");
    sim->ships.back().state=near_state;auto& contact_parts=sim->player()->parts;contact_parts.erase(std::remove_if(contact_parts.begin(),contact_parts.end(),[](const Json& p){return text(p,"id")=="hud-long-search";}),contact_parts.end());sim->refresh_ship_stats(*sim->player());sim->player()->runtime["sensorTracks"]=Json::object();update_systems(*sim,0);rebuild();
    require(!known_contact(*sim,"ship:hud-selftest-target").is_null(),"explicit near-contact search and tracking fixture observes the selectable point");
    show_contact_menu("ship:hud-selftest-target",{650,300});
    require(sim->target_id.empty()&&object("flight_contact_menu")&&String(get_meta("flight_contact_key"))=="ship:hud-selftest-target","contact click selects a point without changing the designated target");
    press("flight_set_contact:ship:hud-selftest-target");require(sim->target_id=="ship:hud-selftest-target","context action sets the single designated target");
    require(String(get_meta("flight_contact_key",String())).is_empty(),"target designation closes the temporary point selection");
    radar_caption=Object::cast_to<Label>(object("flight_radar_status"));require(radar_caption&&radar_caption->get_text().contains(u("还需"))&&radar_caption->get_text().contains(u("间隔")),"designated foreign contact alone supplies the radar prediction countdown");
    require(button_for("flight_route")->is_disabled(),"automatic path waits for orbit prediction rather than exposing target truth");
    show_contact_menu("ship:hud-selftest-target",{650,300});press("flight_lock_contact:ship:hud-selftest-target");
    require(text(sim->player()->runtime,"radarLockKey")==sim->target_id,"context lock changes the actual sensor lock independently");
    double compute=number(sim->player()->runtime["radar"],"predictionIntervalS",24)+1;
    sim->time+=compute;for(auto& ship:sim->ships)ship.state=conic_state_at(ship.state,sim->time);update_systems(*sim,0);rebuild();require(!button_for("flight_route")->is_disabled(),"solved designated target enables automatic planning");
    const auto launcher_ids=Json::parse(raw(String(get_meta("flight_launcher_ids",String("[]")))));int launcher_index=-1;
    for(size_t i=0;i<launcher_ids.size();++i)for(const auto& part:sim->player()->parts)if(text(part,"id")==launcher_ids[i].get<std::string>()&&catalog->definition(part).contains("weaponId")&&number(part,"ammo")>0)launcher_index=int(i);
    require(launcher_index>=0,"current weapons blueprint contains a loaded KKV launcher");choose("flight_launcher",launcher_index);rebuild();update_flight_hud();
    const auto projectile_count=sim->projectiles.size();press("flight_launcher_fire");require(sim->projectiles.size()==projectile_count+1&&selectable_projectile(sim->projectiles.back()),"weapon button creates one valid physical KKV");
    const auto projectile_id=text(sim->projectiles.back(),"id");require(text(sim->projectiles.back(),"ownerId")==player_id&&flag(sim->projectiles.back(),"linkConnected"),"launched KKV has the real owner and command link");
    const auto projectile_ids=Json::parse(raw(String(get_meta("flight_projectile_ids",String("[]")))));int projectile_index=-1;
    for(size_t i=0;i<projectile_ids.size();++i)if(projectile_ids[i]==projectile_id)projectile_index=int(i);
    require(projectile_index>0,"newly launched KKV appears in the actual projectile selector");choose("flight_projectile",projectile_index);rebuild();
    require(sim->target_id=="missile:"+projectile_id,"projectile selector sets the unified actual target");auto vehicle_ids=Json::parse(raw(String(get_meta("flight_ship_ids",String("[]")))));int vehicle_index=-1;for(size_t i=0;i<vehicle_ids.size();++i)if(vehicle_ids[i]=="missile:"+projectile_id)vehicle_index=int(i);
    require(vehicle_index>=0,"launched KKV is selectable in the actual friendly vehicle dropdown");choose("flight_ship",vehicle_index);rebuild();require(sim->controlled_kkv_id==projectile_id&&sim->player_id==player_id,"KKV selection retains one physical projectile and a real backing ship");
    vehicle_ids=Json::parse(raw(String(get_meta("flight_ship_ids",String("[]")))));int ship_index=-1;for(size_t i=0;i<vehicle_ids.size();++i)if(vehicle_ids[i]==player_id)ship_index=int(i);require(ship_index>=0,"backing ship remains a selectable friendly vehicle");choose("flight_ship",ship_index);rebuild();require(sim->controlled_kkv_id.empty()&&sim->player_id==player_id,"switching back uses the same friendly vehicle dropdown");
    report["checks"].push_back("real_launcher_projectile_selection_unified_vehicle_control");

    // Vehicle selection keeps the current map/ship presentation. The removed
    // observer button used to force ship view; enter it through the real toggle.
    if(map_view)press("toggle_map");require(!map_view,"ship wheel fixture explicitly enters the real ship presentation");canvas->set_size(get_size());
    camera={12,-8};ship_scale=35;Ref<InputEventMouseButton> world_wheel;world_wheel.instantiate();
    world_wheel->set_pressed(true);world_wheel->set_button_index(MOUSE_BUTTON_WHEEL_UP);world_wheel->set_position({800,450});
    canvas->_gui_input(world_wheel);
    require(ship_scale==35&&flight_zoom_motion.active(),"a real wheel event queues the target without snapping");
    advance_flight_zoom(1./60.);
    require(ship_scale>35&&ship_scale<40.25,"the first drawn camera frame is an intermediate scale");
    for(int i=0;i<10;++i)advance_flight_zoom(1./60.);
    require(std::abs(ship_scale-40.25)<1e-8&&!flight_zoom_motion.active(),"forward wheel settles on its exact increment");
    world_wheel->set_button_index(MOUSE_BUTTON_WHEEL_DOWN);canvas->_gui_input(world_wheel);
    for(int i=0;i<10;++i)advance_flight_zoom(1./60.);
    require(std::abs(ship_scale-35)<1e-8,"reverse ship wheel restores one increment");
    press("toggle_map");map_focus="earth";span_km=23000;camera={100,200};world_wheel->set_button_index(MOUSE_BUTTON_WHEEL_UP);canvas->_gui_input(world_wheel);require(std::abs(span_km-23000/1.15)<1e-8,"map wheel retains zoom without the removed controls");world_wheel->set_button_index(MOUSE_BUTTON_WHEEL_DOWN);canvas->_gui_input(world_wheel);require(std::abs(span_km-23000)<1e-8,"reverse map wheel restores one increment");
    require(std::abs(celestial_map::planet_draw_radius(400.,1920.,1080.,false)-400.)<1e-9,"planet radius follows physical zoom below the safety limit");
    require(celestial_map::planet_draw_radius(1000.,1920.,1080.,false)>453.,"planet radius is no longer frozen at the old 42 percent viewport cap");
    require(std::abs(celestial_map::planet_draw_radius(.1,1920.,1080.,true)-1.25)<1e-9&&std::abs(celestial_map::planet_draw_radius(.1,1920.,1080.,false)-1.25)<1e-9,"small planets share one visual floor; focus never inflates a planet");
    size_t spin_bodies=0,orbit_bodies=0;
    for(const auto& definition:celestial_bodies()){
        const double spin_period=celestial_spin_period(definition.id);
        if(spin_period!=0.){
            const double delta=std::remainder(celestial_spin_angle(definition.id,std::abs(spin_period)*.25)-celestial_spin_angle(definition.id,0.),2.*PI);
            const double expected=spin_period>0.?PI/2:-PI/2;
            require(std::abs(delta-expected)<1e-6,"celestial spin advances a signed quarter turn: "+definition.id);
            ++spin_bodies;
        }
        if(!definition.parent.empty()){
            require(definition.orbit_period_s>0.&&std::isfinite(definition.orbit_period_s),"celestial body has a finite orbital period: "+definition.id);
            const auto at_epoch=body(definition.id,0.),at_quarter=body(definition.id,definition.orbit_period_s*.25);
            require(std::hypot(at_quarter.x-at_epoch.x,at_quarter.y-at_epoch.y)>1e-3,"celestial body follows its parent-relative orbit: "+definition.id);
            ++orbit_bodies;
        }
    }
    report["celestialMotion"]={{"spinBodies",spin_bodies},{"orbitBodies",orbit_bodies},{"sample","signed quarter spin and quarter orbital period"}};
    {
        const auto& sun_def=require_celestial_body("sun");
        const auto& earth_def=require_celestial_body("earth");
        const auto& moon_def=require_celestial_body("moon");
        const auto& saturn_def=require_celestial_body("saturn");
        const auto& enceladus_def=require_celestial_body("enceladus");
        const auto& triton_def=require_celestial_body("triton");
        const auto& pluto_def=require_celestial_body("pluto");
        const auto& makemake_def=require_celestial_body("makemake");
        require(std::abs(sun_def.radius_km-696340.)<1000.&&std::abs(earth_def.radius_km-6371.)<5.&&std::abs(moon_def.radius_km-1737.4)<5.,"Sun/Earth/Moon radii match real NASA values");
        require(std::abs(earth_def.orbit_radius_km-149598261.)<100000.&&std::abs(moon_def.orbit_radius_km-384400.)<500.,"Earth/Moon orbital semi-major axes match real NASA values");
        require(std::abs(saturn_def.radius_km-58232.)<50.&&enceladus_def.orbit_radius_km*(1.-enceladus_def.eccentricity)>136775.*1.5,"Saturn main rings (136,775 km) sit cleanly inside Enceladus orbit");
        require(triton_def.spin_period_s<0.&&pluto_def.spin_period_s<0.&&std::abs(makemake_def.spin_period_s-82176.)<100.,"Triton/Pluto retrograde spins and Makemake 22.8h spin match real observations");
        // Off-center deep zoom must never cull the Sun or Saturn's rings (even when deselected).
        const auto prev_focus=map_focus;const auto prev_cam=camera;const double prev_span=span_km;const bool prev_map=map_view;
        const Variant prev_sel=get_meta("selected_celestial_body",String());
        celestial_map_action("celestial:offset:sun:690000:0:20000");
        draw_celestial_map(canvas);
        auto pres=Json::parse(raw(get_meta("celestial_presentation",String("{}"))));
        require(flag(pres,"sunVisible"),"off-center deep zoom on Sun limb keeps Sun visible");
        celestial_map_action("celestial:offset:saturn:120000:0:30000");
        celestial_map_action("celestial:deselect");
        draw_celestial_map(canvas);
        pres=Json::parse(raw(get_meta("celestial_presentation",String("{}"))));
        require(number(pres,"drawnBodies")>=1.,"off-center deep zoom on Saturn rings keeps Saturn drawn even when deselected");
        map_focus=prev_focus;camera=prev_cam;span_km=prev_span;map_view=prev_map;set_meta("selected_celestial_body",prev_sel);
    }
     // Free zoom keeps the world point under the cursor, without selecting it.
    map_focus="earth";span_km=celestial_map_span(celestial_root_id());camera={1234.,-5678.};remove_meta("selected_celestial_body");
     const auto camera_before_free=camera;const auto span_before_free=span_km;const Vector2 free_pointer(220,170);const auto world_before_free=celestial_map::Projection{map_reference()+camera,canvas->get_size().x,canvas->get_size().y,span_km}.unproject({free_pointer.x,free_pointer.y});world_wheel->set_button_index(MOUSE_BUTTON_WHEEL_UP);world_wheel->set_position(free_pointer);canvas->_gui_input(world_wheel);const auto world_after_free=celestial_map::Projection{map_reference()+camera,canvas->get_size().x,canvas->get_size().y,span_km}.unproject({free_pointer.x,free_pointer.y});require(!has_meta("selected_celestial_body")&&span_km<span_before_free,"free map zoom never selects the body under the mouse");require((world_after_free-world_before_free).length()<1e-8,"free map zoom keeps the cursor world anchor");require((camera-camera_before_free).length()>1e-8,"free map zoom pans the camera when the cursor is off-centre");
     const auto span_after_free=span_km;const Vector2 center_pointer=canvas->get_size()*.5f;const auto world_before_center=celestial_map::Projection{map_reference()+camera,canvas->get_size().x,canvas->get_size().y,span_km}.unproject({center_pointer.x,center_pointer.y});world_wheel->set_position(center_pointer);canvas->_gui_input(world_wheel);const auto world_after_center=celestial_map::Projection{map_reference()+camera,canvas->get_size().x,canvas->get_size().y,span_km}.unproject({center_pointer.x,center_pointer.y});require(span_km<span_after_free&&std::abs(span_km-span_after_free/1.15)<1e-8,"repeated free zoom remains monotonic around the current view centre");require((world_after_center-world_before_center).length()<1e-8,"centered map zoom keeps the center world anchor");
    press("toggle_map");
    require(sim->player_id==player_id,"view and zoom changes preserve physical player identity");
    report["checks"].push_back("ship_and_map_wheel_zoom_preserve_world_identity");


    // Exercise the installed map controls against this test's temporary world.
    // Only persisted camera/presentation fields may change; every other save
    // field, including world state, parts, fuel, targets and RNG, stays exact.
    {
        const auto previous_focus=map_focus;const auto previous_camera=camera;
        const double previous_span=span_km;const bool previous_map=map_view;
        const bool had_selection=has_meta("selected_celestial_body");
        const Variant previous_selection=get_meta("selected_celestial_body",String());
        auto stable_save=[&]{auto saved=sim->save();saved.erase("savedAt");return saved;};
        const auto world_before=stable_save();
        auto unchanged_world=[&](const std::string& step){
            auto after=stable_save(),before_scene=world_before.at("scene"),after_scene=after.at("scene");
            for(const auto* key:{"presentation","view","camera"}){before_scene.erase(key);after_scene.erase(key);}
            require(before_scene==after_scene,"celestial "+step+" changes only the camera and map presentation within scene");
            after["scene"]=world_before.at("scene");
            require(after==world_before,"celestial "+step+" preserves the complete saved world, projectiles, fuel, nodes, targets, settings and RNG");
        };
        auto focused=[&](const std::string& id,const std::string& step){
            require(map_view&&map_focus=="body:"+id&&map_frame_body()==id,"celestial "+step+" uses the stable catalog frame ID");
            const auto origin=body(id,sim->time);
            require((map_reference()-Vec2d{origin.x,origin.y}).length()<1e-8&&camera.length()==0,"celestial "+step+" centers the actual inertial body position");
            require(span_km==celestial_map_span(id)&&raw(get_meta("selected_celestial_body",String()))==id,"celestial "+step+" selects the body and fits its catalog extent");
            require(text(sim->scene_state(),"view")=="body:"+id,"celestial "+step+" persists its stable body ID in the real scene");
            unchanged_world(step);
        };
        if(!map_view)press("toggle_map");
        press("celestial:root");focused(celestial_root_id(),"root button");
        require(celestial_map_min_span()==1e-6,"every catalog body can zoom to an effectively unlimited close view");
        span_km=1.1e-6;world_wheel->set_pressed(true);world_wheel->set_button_index(MOUSE_BUTTON_WHEEL_UP);world_wheel->set_position({800,450});canvas->_gui_input(world_wheel);world_wheel->set_pressed(false);
        require(std::abs(span_km-1e-6)<1e-10,"map wheel reaches the universal close-view floor without an artificial one-kilometre stop");
        auto picker=[&]{return Object::cast_to<OptionButton>(screen->find_child("CelestialFocusPicker",true,false));};
        auto expected_ids=celestial_map_bodies();const auto root_id=celestial_root_id();
        if(std::find(expected_ids.begin(),expected_ids.end(),root_id)==expected_ids.end())expected_ids.insert(expected_ids.begin(),root_id);
        auto* control=picker();const auto encoded_ids=Json::parse(raw(get_meta("celestial_focus_ids",String("[]"))));
        require(control&&control->get_item_count()==int(expected_ids.size())&&encoded_ids.size()==expected_ids.size(),"celestial picker covers the complete current catalog without a fixed body limit");
        require(control->get_selected()>=0&&raw(control->get_item_metadata(control->get_selected()))==root_id,"root focus displays the full-system root item rather than the first planet");
        require(int64_t(get_meta("celestial_controls_revision",int64_t(-1)))==int64_t(celestial_catalog_revision()),"celestial picker records the catalog revision it was built from");
        for(size_t i=0;i<expected_ids.size();++i){
            require(encoded_ids[i]==expected_ids[i]&&raw(control->get_item_tooltip(int(i)))==expected_ids[i]&&raw(control->get_item_metadata(int(i)))==expected_ids[i],"celestial picker keeps a stable catalog ID independently from its display caption");
            String expected_caption=expected_ids[i]==root_id?u("全星系"):u(require_celestial_body(expected_ids[i]).name);
            if(expected_caption.length()>8)expected_caption=expected_caption.substr(0,7)+u("…");
            require(control->get_item_text(int(i))==expected_caption,"celestial picker caption comes from the live catalog, with a bounded prefix when long");
            require(control->get_item_text(int(i)).length()<=8,"long celestial picker captions are shortened without changing their IDs");
        }
        std::vector<std::string> exercise_ids={"earth","moon","mars"};
        for(const auto& id:expected_ids)if(id!=root_id&&std::find(exercise_ids.begin(),exercise_ids.end(),id)==exercise_ids.end()){exercise_ids.push_back(id);break;}
        Json exercised=Json::array();
        for(const auto& id:exercise_ids){
            const auto found=std::find(expected_ids.begin(),expected_ids.end(),id);
            require(found!=expected_ids.end(),"expected map fixture is present in the installed catalog: "+id);
            auto* live_picker=picker();const int index=int(found-expected_ids.begin());
            require(live_picker&&index<live_picker->get_item_count(),"rebuilt celestial picker remains live");
            live_picker->select(index);live_picker->emit_signal("item_selected",index);
            focused(id,"native dropdown "+id);exercised.push_back(id);
        }
        // Use the native pointer path, including release. The first click only
        // selects. The second retargets the camera without fitting the system.
        const auto original_time=sim->time;
        const auto previous_message=message;
        for(const std::string id:{"triton","moon","phobos","sun"}){
            map_focus=id=="sun"?"body:earth":"body:sun";
            const auto initial=body(id,original_time);
            const double zoom=require_celestial_body(id).radius_km*7.375;
            const auto size=canvas->get_size();
            const auto pointer=size*.5f+Vector2(52.f,-33.f);
            span_km=zoom;
            const double units=zoom/std::min(size.x,size.y);
            camera=Vec2d{initial.x-52.*units,initial.y-33.*units}-map_reference();
            const auto first_focus=map_focus;
            auto click_body=[&](bool second){
                Ref<InputEventMouseButton> e;e.instantiate();
                e->set_button_index(MOUSE_BUTTON_LEFT);e->set_position(pointer);
                e->set_pressed(true);e->set_double_click(second);canvas->_gui_input(e);
                e->set_pressed(false);e->set_double_click(false);canvas->_gui_input(e);
            };
            click_body(false);
            require(map_focus==first_focus&&span_km==zoom,"single click keeps original frame and zoom "+id);
            click_body(true);
            require(map_focus=="body:"+id&&camera.length()==0.&&span_km==zoom,"double click follows without fitting "+id);
            require(raw(picker()->get_item_metadata(picker()->get_selected()))==id,"double click updates catalog picker "+id);
            require(!bool(get_meta("navigation_has_pending",false))&&!dragging,"no pending maneuver after release "+id);
            sim->time=original_time+18732.;
            const auto moved=body(id,sim->time);
            require((map_reference()-Vec2d{moved.x,moved.y}).length()<1e-8&&span_km==zoom,"follow during warp "+id);
            camera={3.,-9.};
            sync_scene();sync_scene(true);
            require((camera-Vec2d{3.,-9.}).length()<1e-6&&span_km==zoom,"local pan survives restore "+id);
            sim->time=original_time;
            require((map_reference()-Vec2d{initial.x,initial.y}).length()<1e-8,"time rollback updates tracked body "+id);
            unchanged_world("double click "+id);
        }
        show_message(previous_message);
        report["checks"].push_back("double_click_body_preserves_zoom_tracks_time_and_restores_pan");
        // The close-view regression must cover the complete live catalog, not
        // only the three historically exercised bodies.  Drive every stable
        // ID through the same native floor action and verify that its physical
        // frame remains centered at the universal 1 km zoom floor.
        Json all_bodies=Json::array();
        for(const auto& id:expected_ids){
            require(celestial_known(id),"complete catalog body is addressable: "+id);
            action(String("celestial:floor:")+u(id));
            require(map_view&&map_focus=="body:"+id&&map_frame_body()==id&&span_km==celestial_map_min_span(),"every catalog body remains visible at the close-view floor: "+id);
            const auto origin=body(id,sim->time);
            require((map_reference()-Vec2d{origin.x,origin.y}).length()<1e-8&&camera.length()==0,"every catalog body centers its physical position at the close-view floor: "+id);
            all_bodies.push_back(id);
        }
        press("celestial:current");focused(sim->player()->frame,"current-system button");
        press("celestial:ship");
        const auto state=sim->player()->state;
        require(map_view&&map_focus=="ship"&&map_frame_body()==sim->player()->frame&&(map_reference()-Vec2d{state.x,state.y}).length()<1e-8,"celestial ship button centers the controlled physical ship in its current frame");
        unchanged_world("ship button");
        const auto before_invalid=stable_save();const auto invalid_focus=map_focus;
        action("celestial:focus:missing-selftest-body");celestial_map_choose(-1);celestial_map_choose(int(expected_ids.size()));
        require(map_focus==invalid_focus&&stable_save()==before_invalid,"missing IDs and stale picker indices cannot mutate the scene or simulation");
        report["celestialMapUI"]={{"catalogBodies",celestial_bodies().size()},{"pickerBodies",expected_ids.size()},{"selectedIds",exercised},{"allBodiesCloseViewChecked",all_bodies},{"worldUnchanged",true},{"scope","Real native map button and OptionButton signals; complete save equality apart from explicit camera/presentation fields and savedAt; rendering verified separately by Viewport captures."}};
        map_focus=previous_focus;camera=previous_camera;span_km=previous_span;map_view=previous_map;
        sim->set_scene_state(world_before.at("scene"));
        if(had_selection)set_meta("selected_celestial_body",previous_selection);else remove_meta("selected_celestial_body");
        rebuild();require(stable_save()==world_before,"celestial control fixture restores the exact original saved world and camera");
    }
    report["checks"].push_back("celestial_catalog_native_focus_buttons_and_stable_id_picker_preserve_saved_world");

    // The freshly launched KKV from the weapon test above is still ejecting and
    // must keep warp capped at 10x until cleared for open-orbit coast checks.
    require(sim->warp_limit()==10.&&sim->warp_limit_reason()=="kkv-physics","ejecting launched KKV caps warp to 10x");
    sim->projectiles.clear();
    auto prepare_coast=[&](double requested_warp,double delay=10000.){
        auto& plan=maneuver_plan(*sim->player());plan={{"nodes",Json::array({Json{{"id","hud-coast-node"},{"time",sim->time+delay},{"prograde",10.},{"radial",0.},{"committed",true},{"state","pending"}}})},{"active",true},{"manual",true},{"coastWarp",true},{"status","滑行等待节点"}};
        sim->executing=true;sim->paused=false;sim->engine_latched=false;sim->player()->runtime["lastNetThrustN"]=0;sim->warp=requested_warp;flight_keys.clear();
        set_meta("flight_coast_owns_warp",false);set_meta("flight_coast_manual_override",false);
    };
    sim->throttle=1;prepare_coast(10);require(number(sim->drive(*sim->player()),"netThrustN")>0,"coast scheduler uses a real fueled engine");update_flight_coast_warp();
    require(sim->warp==1000&&bool(get_meta("flight_coast_owns_warp",false))&&double(get_meta("flight_coast_original_warp",0.))==10,"long committed coast temporarily accelerates and remembers the selected multiplier");
    press("flight_coast_warp");require(sim->warp==10&&!flag(maneuver_plan(*sim->player()),"coastWarp")&&!bool(get_meta("flight_coast_owns_warp",false)),"coast checkbox cancels acceleration and restores its original multiplier");
    press("flight_coast_warp");require(sim->warp==1000&&flag(maneuver_plan(*sim->player()),"coastWarp"),"coast checkbox resumes eligible automatic acceleration");
    choose_warp(100.);update_flight_coast_warp();require(sim->warp==100&&!bool(get_meta("flight_coast_owns_warp",false))&&bool(get_meta("flight_coast_manual_override",false)),"manual multiplier choice wins over the automatic scheduler");
    update_flight_coast_warp();require(sim->warp==100,"manual multiplier override remains stable during the same coast segment");
    {
        auto& hull=*sim->player();
        const auto previous_mode=sim->mode;
        const double previous_hold=hull.hold_angle;
        prepare_coast(1.,5288.);
        auto& plan=maneuver_plan(hull);
        auto& node=plan["nodes"][0];
        node["time"]=hull.state.t+5288.;
        node["vector"]={{"x",10.},{"y",0.}};
        plan["active"]=false;plan["alignId"]=node["id"];
        sim->executing=false;sim->mode="hold";
        sim->input_axial=sim->input_lateral=0.;
        record_manual_maneuver_impulse(*sim,hull,{-2e-8,5e-8},1.);
        require(text(node,"state")=="pending"&&number(node,"deliveredX")==0.&&number(node,"deliveredY")==0.,
            "attitude-only RCS drift must not claim a manual burn before AI execution");
        hull.runtime["lastNetThrustN"]=100.;
        record_manual_maneuver_impulse(*sim,hull,{.0001,0.},1.);
        require(text(node,"state")=="executing"&&std::abs(number(node,"deliveredX")-.1)<1e-9,
            "a real manual burn still credits its delivered impulse");
        // Reproduce an old save or a restart with partial credit on a future node.
        hull.runtime["lastNetThrustN"]=0.;
        plan.erase("alignId");plan["active"]=true;sim->executing=true;
        manual_maneuver_control(*sim,hull,.01);update_flight_coast_warp();
        require(text(node,"state")=="pending"&&std::abs(number(node,"deliveredX")-.1)<1e-9&&sim->warp==1000.,
            "a future node resumes automatic coast without losing previously delivered impulse");
        sim->settings["warpPolicy"]={{"crashOrbit",true}};
        sim->warp=1.;update_flight_coast_warp();
        require(sim->warp==1.&&!bool(get_meta("flight_coast_manual_override",false)),
            "temporary safety cap stays in force without being recorded as a player override");
        sim->settings.erase("warpPolicy");update_flight_coast_warp();
        require(sim->warp==1000.,"coast resumes once the temporary cap clears");
        sim->mode=previous_mode;hull.hold_angle=previous_hold;
        report["checks"].push_back("ai_coast_after_manual_alignment_and_transient_cap");
    }
    prepare_coast(10);update_flight_coast_warp();sim->paused=true;update_flight_coast_warp();require(sim->warp==10&&!bool(get_meta("flight_coast_owns_warp",false)),"pause releases automatic acceleration and restores the selected multiplier");
    prepare_coast(10);update_flight_coast_warp();maneuver_plan(*sim->player())["nodes"][0]["time"]=sim->time+100;update_flight_coast_warp();require(sim->warp==10,"approaching ignition exits accelerated coast before the guard boundary");
    {
        auto& hull=*sim->player();
        const auto original_state=hull.state;
        const double hold=hull.hold_angle;
        // This HUD fixture has a different engine from the training craft.
        // Pick a time inside the 60 s minimum alignment lead for any ship.
        prepare_coast(1.,55.);
        auto& plan=maneuver_plan(hull);
        auto& node=plan["nodes"][0];
        node["time"]=hull.state.t+55.;
        const auto drive=sim->drive(hull);
        const double target=wrap_angle(-std::atan2(number(drive,"fy"),number(drive,"fx")));
        node["vector"]={{"x",633.06},{"y",0.}};
        plan["status"]="预先对准 · 等待点火";
        hull.state.theta=target+.3;hull.state.omega=0.;
        update_flight_coast_warp();
        require(sim->warp==1.,"AI keeps the selected speed during an active turn");
        hull.state.theta=target;hull.state.omega=.001;
        update_flight_coast_warp();
        require(sim->warp==1.,"passing the right heading with residual spin cannot start fast coast");
        hull.state.omega=0.;
        update_flight_coast_warp();
        require(sim->warp==100.&&sim->executing,"settled AI resumes coast even with the old prealignment caption");
        node["time"]=hull.state.t+40.;update_flight_coast_warp();
        require(sim->warp==10.,"settled AI selects 10x near ignition");
        node["time"]=hull.state.t+4.;update_flight_coast_warp();
        require(sim->warp==1.&&!bool(get_meta("flight_coast_owns_warp",false)),"AI restores 1x in the final seconds");
        node["time"]=hull.state.t+55.;hull.state.theta=target+.3;
        choose_warp(.5);hull.state.theta=target;update_flight_coast_warp();
        require(sim->warp==.5,"a player selection during alignment overrides automatic coast");
        hull.state=original_state;hull.hold_angle=hold;
        report["checks"].push_back("ai_coast_after_settling_then_restore_before_ignition");
    }
    prepare_coast(10000);update_flight_coast_warp();require(sim->warp==10000&&!bool(get_meta("flight_coast_owns_warp",false)),"coast assistance never reduces a user-selected higher multiplier");
    prepare_coast(10);update_flight_coast_warp();update_flight_hud();
    {auto* turn_left=Object::cast_to<Button>(find_hud(screen,[&](Node* node){return Object::cast_to<Button>(node)&&node->has_meta("flight_hold_key")&&int64_t(node->get_meta("flight_hold_key"))==int64_t(KEY_A);}));require(turn_left&&turn_left->is_disabled(),"high-warp (>10x) coast disables held turn buttons");}
    keyboard(KEY_A,true);require(sim->input_turn==0&&flight_keys.empty(),"high-warp (>10x) coast blocks held manual turn inputs");keyboard(KEY_A,false);
    choose_warp(10.);sim->tick(.016);update_flight_hud();update_flight_coast_warp();held(KEY_A,true);update_flight_coast_warp();require(sim->warp==10&&!sim->executing&&!flag(maneuver_plan(*sim->player()),"active"),"real held manual input at <=10x cancels guidance and restores the original multiplier");held(KEY_A,false);
    // High-warp (>10x) control lock, clean unlock back to <=10x, and physics-window caps.
    sim->engine_latched=true;sim->throttle=.75;sim->mode="prograde";choose_warp(100.);update_flight_hud();
    require(sim->player_controls_locked()&&!sim->engine_latched&&sim->throttle==0&&sim->mode=="manual","selecting >10x warp locks controls and clears active pilot inputs");
    require(button_for("translation")&&button_for("translation")->is_disabled(),"high warp disables translation control button");
    choose_warp(10.);sim->tick(.016);update_flight_hud();
    require(!sim->player_controls_locked()&&button_for("translation")&&!button_for("translation")->is_disabled(),"lowering warp back to <=10x immediately unlocks controls and re-enables buttons");
    sim->settings["warpPolicy"]={{"crashOrbit",true}};require(sim->warp_limit()==1.&&sim->warp_limit_reason()=="crash-orbit","crash-orbit policy caps warp to 1x");
    sim->settings["warpPolicy"]={{"aiAttack",true}};require(sim->warp_limit()==10.&&sim->warp_limit_reason()=="ai-attack","ai-attack policy caps warp to 10x");
    sim->settings["warpPolicy"]={{"incomingKkv",true}};require(sim->warp_limit()==10.&&sim->warp_limit_reason()=="incoming-kkv","incoming-kkv policy caps warp to 10x");
    sim->settings["warpPolicy"]={{"aiKkvPhysics",true}};require(sim->warp_limit()==10.&&sim->warp_limit_reason()=="kkv-physics","kkv-physics policy caps warp to 10x");
    sim->settings.erase("warpPolicy");
    // Verify high-warp Kepler coast reaches 10000x and 1000000x without melting or stalling.
    const auto warp_ships=sim->ships;const double warp_time=sim->time;
    for(double expected:{10000.,1000000.}){
        choose_warp(expected);sim->paused=false;
        const double t0=sim->time;sim->tick(.016);
        require(sim->time-t0>=expected*.012&&!sim->player()->crashed,"high-warp Kepler coast advances full requested multiplier safely");
    }
    sim->ships=warp_ships;sim->time=warp_time;choose_warp(1.);sim->tick(.016);sim->ships=warp_ships;sim->time=warp_time;sim->throttle=1;update_flight_hud();
    report["checks"].push_back("coast_auto_multiplier_checkbox_manual_override_pause_ignition_and_takeover");

    // The popup is anchored to the measured contact, including while paused.
    sim->ship("hud-selftest-target")->faction="friendly";map_view=true;map_focus="earth";span_km=23000;camera={};rebuild();show_contact_menu("ship:hud-selftest-target",{650,300},canvas);
    auto* popup=Object::cast_to<Control>(object("flight_contact_menu"));require(popup&&popup->is_visible()&&popup->get_size().x<=170&&popup->get_size().y<=115,"contact menu is compact and visible");
    const auto popup_before=popup->get_position();camera.x+=500;update_contact_menu();require(popup->get_position().x<popup_before.x-10,"map pan moves the popup with its selected point");
    const auto pan_position=popup->get_position();sim->ship("hud-selftest-target")->state.x+=500;update_contact_menu();require(popup->get_position().x>pan_position.x+10,"contact motion moves the open menu with the measured point");
    Ref<InputEventMouseButton> blank;blank.instantiate();blank->set_button_index(MOUSE_BUTTON_LEFT);blank->set_pressed(true);blank->set_position({canvas->get_size().x*.6f,180});canvas->_gui_input(blank);require(!popup->is_visible()&&String(get_meta("flight_contact_key")).is_empty(),"blank canvas click dismisses the contact menu");
    // A large requested impulse is visibly red, and returns to neutral when affordable.
    navigation_action("stop");maneuver_plan(*sim->player())["nodes"]=Json::array();sim->nodes=Json::array();
    auto budget_node=maneuver_add_node(*sim,sim->time+351);maneuver_edit_node(*sim,text(budget_node,"id"),{{"prograde",5000}});update_navigation_panel();
    auto* dv=Object::cast_to<Label>(object("flight_dv_summary"));require(dv&&dv->get_theme_color("font_color").is_equal_approx(lunar_palette::second_sun()?lunar_palette::color("#aa2321"):Color(1,.28,.28))&&dv->get_text().contains(u("不足")),"insufficient executable delta-v is visibly red");
    maneuver_edit_node(*sim,text(budget_node,"id"),{{"prograde",2}});update_navigation_panel();require(dv->get_theme_color("font_color").is_equal_approx(lunar_palette::color(lunar_palette::muted))&&!dv->get_text().contains(u("不足")),"affordable delta-v restores normal text");
    {
        sim->target_id="";sim->paused=true;update_flight_hud();
        auto& node_plan=maneuver_plan(*sim->player());
        node_plan["selectedId"]=nullptr;
        update_flight_hud();
        for(auto command:{"flight_node_execute","flight_node_align","flight_node_reverse"}){
            auto* b=button_for(command);
            require(b&&b->is_visible_in_tree()&&!b->is_disabled(),"committed node exposes a direct bottom control without a target: "+std::string(command));
        }
        map_view=true;set_meta("navigation_dragging",true);
        Json drag={{"shipId",sim->player_id},{"kind","prograde"},{"id",budget_node["id"]},
            {"initial",2.},{"startX",100},{"startY",100},{"axis",{{"x",1.},{"y",0.}}}};
        set_meta("navigation_drag",u(drag.dump()));
        Ref<InputEventMouseMotion> motion;motion.instantiate();motion->set_position({110,100});
        canvas_navigation_input(canvas,motion);
        require(number(sim->nodes[0],"prograde")==22.,"normal maneuver handle gains 20 m/s in 10 px");
        motion->set_shift_pressed(true);motion->set_position({120,100});canvas_navigation_input(canvas,motion);
        require(number(sim->nodes[0],"prograde")==24.,"Shift reduces sensitivity tenfold without a jump");
        set_meta("navigation_dragging",false);set_meta("navigation_drag_moved",false);
        maneuver_edit_node(*sim,text(budget_node,"id"),{{"prograde",2.}});
        const auto initial=state_to_json(sim->player()->state);
        press("flight_node_align");
        const double forward=sim->player()->hold_angle;
        require(sim->mode=="hold"&&!sim->engine_latched&&!sim->executing,"manual alignment commands attitude only");
        press("flight_node_reverse");
        require(std::abs(std::abs(wrap_angle(sim->player()->hold_angle-forward))-PI)<1e-8&&
            !sim->engine_latched&&state_to_json(sim->player()->state)==initial,"reverse button commands the opposite heading without instant rotation or ignition");
        press("flight_node_execute");
        require(sim->executing&&!sim->paused&&friendly_ai_proxy_enabled(*sim->player())&&
            button_for("flight_abort")->is_visible_in_tree()&&!button_for("flight_node_execute")->is_visible(),
            "direct AI execution resumes guidance and switches to abort");
        auto* prograde=button_for("mode:prograde");
        auto* thrust=button_for("engine");
        auto* trim=Object::cast_to<HSlider>(object("flight_throttle_slider"));
        auto still_running=[&]{
            return sim->executing&&flag(maneuver_plan(*sim->player()),"active")&&friendly_ai_proxy_enabled(*sim->player());
        };
        require(prograde&&thrust&&trim&&trim->is_editable()&&!thrust->is_disabled(),"AI pilot exposes temporary manual controls");
        prograde->emit_signal("button_down");
        require(still_running()&&sim->pilot_override()&&sim->pilot_attitude=="prograde","hold prograde overrides without cancelling AI");
        prograde->emit_signal("button_up");prograde->emit_signal("pressed");
        require(still_running()&&!sim->pilot_override(),"releasing prograde hands back to AI without latching");
        trim->emit_signal("drag_started");trim->set_value(.31);trim->emit_signal("drag_ended",true);
        require(still_running()&&!sim->engine_latched&&std::abs(pilot_throttle-.31)<1e-6,"idle throttle is a preset, not an ignition");
        thrust->emit_signal("button_down");
        require(still_running()&&sim->pilot_override()&&sim->engine_latched&&std::abs(sim->throttle-.31)<1e-6,"held engine uses manual throttle");
        thrust->emit_signal("button_up");thrust->emit_signal("pressed");
        require(still_running()&&!sim->pilot_override()&&!sim->engine_latched,"engine released without tail thrust");
        keyboard(KEY_A,true);keyboard(KEY_W,true);keyboard(KEY_A,false);
        require(still_running()&&sim->input_turn==0&&sim->engine_latched,"each held key releases independently");
        keyboard(KEY_W,false);
        require(still_running()&&!sim->pilot_override(),"both keys released to AI");
        held(KEY_D,true);release_proxy_input();
        require(still_running()&&!sim->pilot_override()&&flight_keys.empty(),"focus loss drops held controls and keeps AI");
        pilot_throttle=1.;
        report["checks"].push_back("temporary_proxy_pilot_steer_thrust_release");
        abort_and_take_manual();
        require(!sim->executing&&!sim->nodes.empty(),"abort keeps pending nodes for editing");
        report["checks"].push_back("direct_maneuver_forward_reverse_execute_abort_without_target");
    }
    sim->target_id="";sim->paused=true;update_flight_hud();ai_task(1);require(sim->executing&&!sim->paused&&friendly_ai_proxy_enabled(*sim->player()),"executing the real AI menu command starts finite maneuver guidance, resumes flight and enables the proxy");auto* proxy_frame=Object::cast_to<Panel>(screen->find_child("FlightPauseFrame",true,false));Ref<StyleBoxFlat> proxy_edge;if(proxy_frame)proxy_edge=proxy_frame->get_theme_stylebox("panel");require(proxy_frame&&proxy_frame->is_visible()&&proxy_edge.is_valid()&&proxy_edge->get_border_color().g>proxy_edge->get_border_color().r+.2,"active guidance displays the green proxy border");abort_and_take_manual();
    maneuver_plan(*sim->player())["nodes"]=Json::array();sim->nodes=Json::array();auto* near_target_ship=sim->ship("hud-selftest-target");near_target_ship->faction="friendly";near_target_ship->state=sim->player()->state;near_target_ship->state.x+=.5;sim->target_id="ship:hud-selftest-target";update_systems(*sim,0);rebuild();ai_task(1);require(flag(sim->player()->runtime.value("rendezvous",Json::object()),"active"),"merged execute starts nearby target rendezvous without a separate button");abort_and_take_manual();
    report["checks"].push_back("compact_contact_anchor_blank_dismiss_red_dv_and_unified_execution");

    preferences["showTelemetry"]=false;preferences["showPerformance"]=true;rebuild();update_flight_hud();
    auto* summary=Object::cast_to<Control>(screen->find_child("FlightTelemetry",true,false));
    require(summary&&!summary->is_visible(),"telemetry setting hides the actual HUD window");
    require(runtime_label&&runtime_label->get_text().contains("GPU")&&runtime_label->get_text().contains("MiB"),"performance overlay reports actual memory and adapter");
    preferences["showTelemetry"]=true;preferences["showPerformance"]=false;update_flight_hud();
    require(summary->is_visible()&&runtime_label&&!runtime_label->get_text().contains("FPS"),"display settings restore telemetry and remove performance text");
    show_message(u("测试飞行提示"));rebuild();
    auto* toast=Object::cast_to<Label>(screen->find_child("FlightToast",true,false));
    require(toast&&toast->is_visible()&&toast->get_text()==u("测试飞行提示"),"flight feedback remains visible after an action rebuild");
    report["checks"].push_back("effective_telemetry_performance_and_action_feedback_visibility");
    set_size({960,540});sim->paused=true;rebuild();auto* pause_badge=Object::cast_to<Control>(screen->find_child("FlightPauseBadge",true,false));
    require(pause_badge&&button_for("flight_save_window")&&!pause_badge->get_global_rect().intersects(button_for("flight_save_window")->get_global_rect()),"compact pause badge does not overlap the top save button");
    // F2 cinematic clear-screen must keep top banners, frame, toast and telemetry hidden across HUD refreshes.
    toggle_clear_screen();show_message(u("清屏抑制测试"));update_flight_hud();update_fleet_agent_frame(this);
    auto* pause_frame=Object::cast_to<Control>(screen->find_child("FlightPauseFrame",true,false));
    require(bool(get_meta("cinematic_clear_screen",false))&&pause_badge&&!pause_badge->is_visible()&&(!pause_frame||!pause_frame->is_visible()),"F2 clear-screen suppresses top pause/warp badge and frame across refreshes");
    if(auto* clear_toast=Object::cast_to<Control>(screen->find_child("FlightToast",true,false)))require(!clear_toast->is_visible(),"F2 clear-screen suppresses flight toast");
    if(auto* clear_summary=Object::cast_to<Control>(screen->find_child("FlightTelemetry",true,false)))require(!clear_summary->is_visible(),"F2 clear-screen suppresses flight telemetry");
    toggle_clear_screen();update_flight_hud();update_fleet_agent_frame(this);
    pause_badge=Object::cast_to<Control>(screen->find_child("FlightPauseBadge",true,false));
    require(!bool(get_meta("cinematic_clear_screen",false))&&pause_badge&&pause_badge->is_visible(),"exiting F2 clear-screen restores top pause badge");

    auto* compact_planning=Object::cast_to<Control>(screen->find_child("FlightAutoPlanning",true,false));require(compact_planning&&compact_planning->get_size().y<=140&&compact_planning->get_position().y+compact_planning->get_size().y<=get_size().y-18,"compact planning panel fits near the bottom without a tall empty area");
    // The lunar approach remains a physical flyby until a real finite burn is
    // executed. Test the same map marker and bottom-button signals the player uses.
    set_size({1600,900});navigation_action("stop");auto* lunar_ship=sim->player();lunar_ship->frame="moon";lunar_ship->runtime.erase("maneuverPlan");sim->nodes=Json::array();const auto moon_now=body("moon",0);double rp=R_MOON+200,ecc=1.15,nu=-1.3,p=rp*(1+ecc),radius=p/(1+ecc*std::cos(nu)),h=std::sqrt(MU_MOON*p),vr=MU_MOON/h*ecc*std::sin(nu),vt=MU_MOON/h*(1+ecc*std::cos(nu));lunar_ship->state={moon_now.x+radius*std::cos(nu),moon_now.y+radius*std::sin(nu),moon_now.vx+vr*std::cos(nu)-vt*std::sin(nu),moon_now.vy+vr*std::sin(nu)+vt*std::cos(nu),0,0,0};sim->time=0;sim->target_id="body:moon";sim->paused=true;map_view=true;map_focus="moon";span_km=8000;camera={};update_systems(*sim,0);navigation_lunar_preview(this,true,true);rebuild();canvas->set_size({1600,900});update_navigation_panel();
    auto* lunar_block=Object::cast_to<Control>(object("flight_lunar_block"));auto* lunar_summary=Object::cast_to<Label>(object("flight_lunar_summary"));const auto& approach=navigation_lunar_preview(this);require(lunar_block&&lunar_block->is_visible()&&lunar_summary&&lunar_summary->get_text().contains(u("参考系 月球"))&&lunar_summary->get_text().contains(u("尚未捕获")),"lunar bottom summary distinguishes actual hyperbolic flyby from capture");require(flag(approach,"periapsisFound")&&number(approach,"periapsisAltitudeKm")>150&&number(approach,"circularizeDvMS")>0,"lunar summary is backed by the predicted physical periapsis and braking budget");
    const auto* shared_forecast=&approach;const auto* shared_points=&approach.at("segments").front().at("points");bool shared_reads=true;for(int i=0;i<8;++i){const auto& again=navigation_lunar_preview(this);shared_reads=shared_reads&&(&again==shared_forecast)&&(&again.at("segments").front().at("points")==shared_points);}require(shared_reads,"paused map and HUD reads reuse one forecast and sampled-state array");
    const auto before_countdown=lunar_ship->state;const auto before_countdown_time=sim->time;double initial_countdown=number(approach,"periapsisTimeS");lunar_ship->state=rk4(lunar_ship->state,.125);sim->time=lunar_ship->state.t;double countdown_once=number(navigation_lunar_preview(this),"periapsisTimeS"),countdown_twice=number(navigation_lunar_preview(this),"periapsisTimeS");require(std::abs(countdown_once-(initial_countdown-.125))<.02&&std::abs(countdown_twice-countdown_once)<1e-9,"cached countdown follows simulation time exactly once across repeated reads");lunar_ship->state=before_countdown;sim->time=before_countdown_time;navigation_lunar_preview(this,true,true);update_navigation_panel();
    auto* lunar_strip=Object::cast_to<Control>(screen->find_child("FlightAutoPlanning",true,false));require(lunar_strip&&lunar_strip->get_size().y<=200&&lunar_strip->get_position().y>get_size().y-230&&lunar_strip->get_position().y+lunar_strip->get_size().y<=get_size().y-18,"lunar controls extend only the occupied bottom planning strip");const auto before_lunar_plan=state_to_json(lunar_ship->state);auto pe=approach.at("periapsisState");auto map_frame=map_focus=="moon"?"moon":"earth";auto future_moon=body(map_frame,number(pe,"t")),current_moon=body(map_frame,sim->time);auto base=map_reference()+camera;double map_scale=std::min(canvas->get_size().x,canvas->get_size().y)/span_km;Vector2 pe_point=canvas->get_size()*.5+Vector2(float((number(pe,"x")+current_moon.x-future_moon.x-base.x)*map_scale),float(-(number(pe,"y")+current_moon.y-future_moon.y-base.y)*map_scale));
    Ref<InputEventMouseButton> pe_click;pe_click.instantiate();pe_click->set_button_index(MOUSE_BUTTON_LEFT);pe_click->set_position(pe_point);pe_click->set_pressed(true);require(canvas_navigation_input(canvas,pe_click),"clicking the visible lunar Pe marker begins real node selection");pe_click->set_pressed(false);require(canvas_navigation_input(canvas,pe_click),"releasing the lunar Pe marker creates the local maneuver node");require(sim->nodes.size()==1&&!flag(sim->nodes[0],"committed")&&text(sim->nodes[0]["anchor"],"body")=="moon","lunar Pe marker creates an editable temporary Moon-frame node");require(state_to_json(lunar_ship->state)==before_lunar_plan,"adding the lunar Pe node preserves the physical state");
    navigation_lunar_preview(this,true,true);update_navigation_panel();
    auto* capture=Object::cast_to<Button>(object("flight_lunar_capture_button"));require(capture&&!capture->is_disabled(),"safe lunar flyby enables the bottom capture action");capture->emit_signal("pressed");require(sim->nodes.size()==1&&flag(sim->nodes[0],"committed")&&number(sim->nodes[0],"prograde")<0,"capture button replaces the temporary site with an actual retrograde maneuver");require(state_to_json(lunar_ship->state)==before_lunar_plan&&number(orbital_elements(lunar_ship->state,"moon"),"e")>1,"planning capture never changes position or velocity or grants capture");auto capture_preview=maneuver_preview(*sim,true);require(!capture_preview["nodes"].empty()&&number(capture_preview["nodes"][0],"seconds")>0&&number(capture_preview["nodes"][0],"dv")>0,"lunar capture is budgeted as a finite main-engine burn");navigation_lunar_preview(this,true,true);update_navigation_panel();lunar_summary=Object::cast_to<Label>(object("flight_lunar_summary"));require(lunar_summary&&lunar_summary->get_text().contains(u("尚未捕获")),"planned lunar capture stays labelled as a current flyby until execution");ai_task(1);require(sim->executing&&!sim->paused&&state_to_json(lunar_ship->state)==before_lunar_plan,"normal execute starts lunar guidance without teleporting the ship: "+Json{{"message",raw(message)},{"executing",sim->executing},{"paused",sim->paused},{"unchangedState",state_to_json(lunar_ship->state)==before_lunar_plan},{"controllable",sim->controllable(*lunar_ship)},{"unsafe",flag(capture_preview,"unsafe")},{"totalDv",capture_preview.value("totalDv",Json())},{"availableDv",capture_preview.value("availableDv",Json())},{"power",capture_preview.value("power",Json())},{"reachable",capture_preview["nodes"][0].value("reachable",Json())},{"planActive",flag(maneuver_plan(*lunar_ship),"active")},{"nodeState",text(sim->nodes[0],"state")}}.dump());abort_and_take_manual();report["checks"].push_back("lunar_soi_flyby_periapsis_marker_capture_node_and_finite_execution");
    {
        // Reproduce the 400 km training-ship report through the real planner,
        // renderer sampling and mouse handler, including the far return arc.
        auto* ship=sim->player();
        auto plan_from_leo=[&](double prograde){
            ship->frame="earth";ship->runtime.erase("maneuverPlan");sim->nodes=Json::array();
            ship->state=circular_state("earth",400.,.35);sim->time=0;sim->target_id="";sim->paused=true;
            auto node=maneuver_add_node(*sim,500.);
            maneuver_edit_node(*sim,text(node,"id"),{{"prograde",prograde},{"radial",0.}});
            return maneuver_preview(*sim,true);
        };
        map_view=true;map_focus="body:earth";span_km=480000.;camera={};flight_drawer="";
        const auto plan=plan_from_leo(3000.);
        const auto departure=state_from_json(plan.at("nodes").front().at("after"));
        const auto el=orbital_elements(departure,"earth");
        const auto period=number(el,"period");
        const auto earth=body("earth",0);
        const navigation_display::Frame frame{{{earth.x,earth.y},1600,900,span_km},"earth",0};
        const auto curve=navigation_display::maneuver(plan,frame);
        require(!curve.points.empty()&&!curve.limited&&period>3*86400&&number(plan,"end")<7200,
            "a multi-day map must not lengthen the underlying short execution forecast");
        require(std::abs(curve.points.back().time-departure.t-period)<.01&&
            (curve.points.back().screen-frame.screen(departure)).length()<.001,
            "the gold LEO plan closes at one post-burn period");
        const auto powered=maneuver_burn_preview(*sim,*ship,plan);
        const auto visible=navigation_display::node_path(plan,powered,frame);
        const auto& leg=powered.at("legs").front();
        const auto start=frame.screen(state_from_json(plan.at("nodes").front().at("before")));
        const auto first=std::find_if(visible.points.begin(),visible.points.end(),[](const auto& p){return p.planned;});
        require(first!=visible.points.end()&&std::abs(first->time-500.)<.001&&(first->screen-start).length()<.001,
            "finite course begins at the node instead of an earlier ignition");
        const auto& arc=leg.at("coast").front();
        const auto source=state_from_json(arc.at("start"));
        const auto return_time=source.t+(number(arc,"endTime")-source.t)*.55;
        const auto target=frame.screen(conic_state_at(source,return_time,text(arc,"reference")));
        const auto hit=navigation_display::nearest(visible,target,0.,1);
        require(hit.distance<.31&&std::abs(hit.time-return_time)<400,"the rendered finite return arc is selectable");
        rebuild();canvas->set_size({1600,900});navigation_lunar_preview(this,true,true);
        set_meta("navigation_hits",String("[]"));set_meta("navigation_lunar_hit",String("{}"));
        Ref<InputEventMouseButton> click;click.instantiate();click->set_button_index(MOUSE_BUTTON_LEFT);
        click->set_position({float(target.x),float(target.y)});click->set_pressed(true);
        canvas_navigation_input(canvas,click);click->set_pressed(false);
        require(canvas_navigation_input(canvas,click)&&sim->nodes.size()==2&&
            std::abs(number(sim->nodes.back(),"time")-return_time)<400,"clicking the rendered return arc creates the second node");
        auto later=maneuver_preview(*sim);
        const auto next_burn=maneuver_burn_preview(*sim,*ship,later);
        apply_maneuver_sites(later,next_burn);
        const auto second_center=frame.screen(state_from_json(later.at("nodes").back().at("before")));
        require(!navigation_display::node_path(later,next_burn,frame).points.empty()&&(second_center-target).length()<.6,
            "the next node stays on the clicked finite coast "+Json{{"gapPx",(second_center-target).length()},{"wantedS",return_time},{"pickedS",number(sim->nodes.back(),"time")},{"cachedS",number(later.at("nodes").back().at("before"),"t")},{"actualS",hit.time},{"span",span_km},{"frame",map_frame_body()},{"width",canvas->get_size().x},{"reason",text(next_burn,"reason")}}.dump());
        report["nodeStart"]={{"startTime",first->time},{"centerGapPx",(first->screen-start).length()},
            {"pickErrorPx",hit.distance},{"secondGapPx",(second_center-target).length()},{"secondTime",return_time}};
        const auto impact=plan_from_leo(-500.);
        const auto fall=navigation_display::maneuver(impact,frame);
        require(!impact.at("impacts").empty()&&!fall.points.empty()&&
            std::abs(fall.points.back().time-number(impact.at("impacts").back(),"t"))<.01,
            "a surface crossing stops the plan without a fictitious return arc");
        const auto escape=plan_from_leo(3500.);
        const auto& legs=escape.at("displaySegments");
        require(legs.size()==3&&text(legs[1],"endReason")=="soi-exit"&&text(legs[2],"reference")==celestial_root_id(),
            "an Earth escape continues under the Sun");
        const auto join=state_from_json(legs[2].at("start"));
        const auto local=conic_state_at(state_from_json(legs[1].at("start")),number(legs[1],"endTime"),"earth");
        const auto center=body("earth",join.t);
        require(state_to_json(join)==state_to_json(local)&&std::abs(std::hypot(join.x-center.x,join.y-center.y)-celestial_soi_radius("earth"))<.001,
            "outward transition preserves the inertial state and crosses Earth's SOI within one meter");
        auto sun=body(celestial_root_id(),0.);
        const navigation_display::Frame solar{{{sun.x,sun.y},1600,900,5e8},celestial_root_id(),0};
        const auto heliocentric=navigation_display::maneuver(escape,solar);
        require(!heliocentric.limited&&heliocentric.points.back().time>join.t+86400.*90,
            "Earth departure is visible for months on the solar map");
        auto second=maneuver_add_node(*sim,join.t+86400.*30,text(sim->nodes.front(),"id"));
        require(text(second.at("anchor"),"body")==celestial_root_id(),"a node on the outgoing solar arc has a solar anchor");
        report["orbitPreview"]={{"integratedEndS",number(plan,"end")},{"postBurnPeriodS",period},
            {"apoapsisRadiusKm",number(el,"ra")},{"returnPickErrorPx",hit.distance},{"returnPickErrorS",std::abs(hit.time-return_time)},
            {"soiExitS",join.t},{"solarEndS",heliocentric.points.back().time},{"impactEndS",fall.points.back().time}};
        report["checks"].push_back("leo_full_postburn_orbit_click_impact_and_solar_continuation");
    }
    {
        // Solar-system maneuver nodes (heliocentric + planetary) must display,
        // compute full planned curves, execute, and delete via Delete key even
        // when the navigation drawer is closed.
        auto* solar_ship=sim->player();
        const auto star_now=body(celestial_root_id(),0),earth_now=body("earth",0);
        const Vec2d earth_from_star{earth_now.x-star_now.x,earth_now.y-star_now.y};
        const Vec2d anti_sun=earth_from_star/std::max(1.,earth_from_star.length());
        require(sunlight_visibility(Vec2d{earth_now.x,earth_now.y}-anti_sun*(earth_now.r+500.),0.)>.99,"sunlit side of Earth receives full sunlight");
        require(sunlight_visibility(Vec2d{earth_now.x,earth_now.y}+anti_sun*(earth_now.r+500.),0.)<.01,"anti-sunward side of Earth is in eclipse");
        const double r_helio=1.4959787e8,v_helio=std::sqrt(body("sun",0).mu/r_helio);
        solar_ship->frame="sun";solar_ship->runtime.erase("maneuverPlan");sim->nodes=Json::array();
        solar_ship->state={0.,r_helio,-v_helio,0.,0.,0.,0.};sim->time=0;sim->target_id="";sim->paused=true;
        map_view=true;map_focus="sun";span_km=4e8;camera={};flight_drawer="";
        update_systems(*sim,0);rebuild();
        auto solar_node=maneuver_add_node(*sim,sim->time+864000.);
        maneuver_edit_node(*sim,text(solar_node,"id"),{{"prograde",150.}});
        auto solar_preview=maneuver_preview(*sim,true);
        require(!solar_preview["nodes"].empty()&&flag(solar_preview["nodes"][0],"reachable"),"solar-system maneuver node 10 days ahead is reachable");
        size_t planned_pts=0;for(const auto& pt:solar_preview.value("displayPoints",Json::array()))if(flag(pt,"planned"))++planned_pts;
        require(planned_pts>=100&&!flag(solar_preview,"longTransfer"),"solar-system maneuver node generates full planned trajectory without lunar fallback");
        maneuver_execute(*sim);
        require(sim->executing&&flag(maneuver_plan(*solar_ship),"active"),"solar-system maneuver node starts execution cleanly");
        maneuver_stop(*sim,"test stop");
        maneuver_plan(*solar_ship)["selectedId"]=solar_node["id"];
        flight_drawer="";
        Ref<InputEventKey> del_key;del_key.instantiate();del_key->set_physical_keycode(KEY_DELETE);del_key->set_keycode(KEY_DELETE);del_key->set_pressed(true);
        _unhandled_input(del_key);
        require(sim->nodes.empty(),"pressing Delete with a selected maneuver node and closed drawer deletes the node");
        report["checks"].push_back("solar_system_maneuver_nodes_execution_delete_key_and_heliocentric_sunlight");
    }
    {
        // Tracking / phased-array radars (e.g. radar-phased-medium on ships
        // without a separate search dish) must directly acquire incoming enemy
        // KKVs in their physical sector & range and label them as incoming KKVs.
        Simulation phased_sim(catalog.get());
        const Json& preset=catalog->presets.size()>5?catalog->presets[5]:catalog->presets[0];
        phased_sim.start_flight(preset,false);
        auto* own=phased_sim.player();
        require(own!=nullptr,"phased-array KKV acquisition fixture has a player ship");
        // Ensure a tracking-only phased-array sensor with no search dish.
        own->parts.erase(std::remove_if(own->parts.begin(),own->parts.end(),[&](const Json& part){
            const auto& def=catalog->definition(part);
            return number(def,"searchRangeKm")>0||number(def,"trackingRangeKm")>0;
        }),own->parts.end());
        auto phased=catalog->default_part("radar-phased-medium","selftest-phased-only",0,0);
        phased["radarDetectionAngleDeg"]=360;
        own->parts.push_back(phased);
        phased_sim.refresh_ship_stats(*own);
        State kkv_st=own->state;
        kkv_st.x+=20.*std::cos(own->state.theta);
        kkv_st.y+=20.*std::sin(own->state.theta);
        phased_sim.projectiles.push_back({
            {"id","phased-incoming-kkv"},
            {"kind","missile"},
            {"kkvSizeId","kkv-small"},
            {"ownerId","enemy-launcher"},
            {"ownerFaction","enemy"},
            {"targetId",own->id},
            {"targetKey","ship:"+own->id},
            {"status","active"},
            {"state",state_to_json(kkv_st)}
        });
        update_systems(phased_sim,0);
        const auto detected=known_contact(phased_sim,"missile:phased-incoming-kkv");
        require(!detected.is_null()&&flag(detected,"incoming")&&text(detected,"name").rfind("来袭 KKV ",0)==0,
            "phased-array radar directly acquires incoming enemy KKV without a separate search dish");
        // Verify AI-launched KKVs during Simulation::advance() spawn at sim.time
        // inside/beside the carrier's VLS bay rather than double-integrating into
        // sim.time + dt (hundreds of metres ahead along orbital velocity).
        Simulation ai_sync_sim(catalog.get());
        ai_sync_sim.systems_step=update_systems;
        setup_combat_benchmark(ai_sync_sim,"ballistic-production-ai",0x5b5e2026u,1);
        bool launched_checked=false;
        for(int step=0;step<40&&!launched_checked;++step){
            ai_sync_sim.advance(0.1);
            for(const auto& proj:ai_sync_sim.projectiles){
                if(!proj.contains("kkvSizeId")||text(proj,"ownerId")!=ai_sync_sim.player_id)continue;
                const auto kst=state_from_json(proj.at("state"));
                const auto* carrier=ai_sync_sim.player();
                const double dist_m=std::hypot(kst.x-carrier->state.x,kst.y-carrier->state.y)*1000.;
                require(std::abs(kst.t-ai_sync_sim.time)<1e-6,"AI-launched KKV stays synchronized with sim.time on birth step");
                require(dist_m<number(carrier->stats,"radius",30.)+40.,"AI-launched KKV spawns at the VLS bay instead of teleporting ahead along orbital velocity");
                launched_checked=true;break;
            }
        }
        require(launched_checked,"friendly AI proxy launches a KKV in the birth-synchronization regression fixture");
        report["checks"].push_back("phased_array_incoming_kkv_acquisition_and_ai_launch_epoch_sync");
    }
    {
        // Regression test: (1) CIWS bullets, KKVs, and fragments never drift
        // ahead of sim.time during Simulation::advance; (2) bullet-vs-KKV
        // interception checks exact matching epochs regardless of projectile
        // vector ordering (no phantom air hits 200+ m away); (3) mega-joule
        // KKV impact ejecta stay visible near the hull rather than flying off-
        // screen at >10 km/s in a single frame.
        Simulation epoch_sim(catalog.get());
        epoch_sim.systems_step=update_systems;
        setup_combat_benchmark(epoch_sim,"ballistic-production-ai",0x5b5e2026u,1);
        bool saw_bullet=false;
        for(int step=0;step<240;++step){
            epoch_sim.advance(1./60.);
            for(const auto& proj:epoch_sim.projectiles){
                if(!proj.contains("state"))continue;
                const auto st=state_from_json(proj.at("state"));
                require(st.t<=epoch_sim.time+1e-6&&std::abs(st.t-epoch_sim.time)<1e-3,
                    "every live projectile (bullet, KKV, fragment) remains epoch-aligned with sim.time");
                if(text(proj,"kind")=="bullet")saw_bullet=true;
            }
            if(saw_bullet&&step>=120)break;
        }
        require(saw_bullet,"ballistic-production-ai fired CIWS/gun bullets during epoch-alignment verification");

        // Bullet at index 0, enemy KKV at index 1 in LEO (~7.67 km/s):
        // Case A: parallel 200 m apart -> must NEVER intercept empty air.
        Simulation pair_sim(catalog.get());
        pair_sim.systems_step=update_systems;
        const Json& preset=catalog->presets.size()>5?catalog->presets[5]:catalog->presets[0];
        pair_sim.start_flight(preset,false);
        const State leo=pair_sim.player()->state;
        pair_sim.ships.clear();
        State bullet_st=leo;bullet_st.x+=1.0;bullet_st.y+=0.200; // 200 m away
        State kkv_st=leo;kkv_st.x+=1.0;
        pair_sim.projectiles.push_back({{"id","b-miss"},{"kind","bullet"},{"gunId","ciws-phalanx"},{"ownerId","ship-a"},{"ownerFaction","friendly"},{"state",state_to_json(bullet_st)},{"massKg",.1},{"dryMassKg",.1},{"radiusM",.02},{"age",0.},{"maxAgeS",10.},{"health",1.},{"status","ballistic"},{"guidanceFailed",true},{"remainingDvMS",0.},{"temperatureK",285.}});
        pair_sim.projectiles.push_back({{"id","k-miss"},{"kind","kkv-small"},{"kkvSizeId","small"},{"ownerId","ship-b"},{"ownerFaction","enemy"},{"state",state_to_json(kkv_st)},{"massKg",25.},{"dryMassKg",15.},{"radiusM",.3},{"age",2.},{"maxAgeS",600.},{"health",100.},{"status","guided"},{"guidanceFailed",true},{"remainingDvMS",0.},{"temperatureK",285.},{"motorEnableAgeS",0.}});
        pair_sim.advance(0.05);
        bool kkv_survived=false;
        for(const auto& proj:pair_sim.projectiles)if(text(proj,"id")=="k-miss"&&text(proj,"status")!="spent")kkv_survived=true;
        require(kkv_survived,"bullet 200 m away at index < partner.index never phantom-intercepts an orbital KKV");

        // Case B: direct intercept at index 0 vs index 1 -> MUST intercept at t <= sim.time.
        pair_sim.projectiles.clear();pair_sim.events.clear();
        State hit_k=leo;hit_k.t=pair_sim.time;hit_k.x+=2.0;
        State hit_b=hit_k;hit_b.x-=0.025;hit_b.vx+=1.0; // closes 25 m in 0.025 s (mid-step!)
        pair_sim.projectiles.push_back({{"id","b-hit"},{"kind","bullet"},{"gunId","ciws-phalanx"},{"ownerId","ship-a"},{"ownerFaction","friendly"},{"state",state_to_json(hit_b)},{"massKg",.1},{"dryMassKg",.1},{"radiusM",.02},{"age",0.},{"maxAgeS",10.},{"health",1.},{"status","ballistic"},{"guidanceFailed",true},{"remainingDvMS",0.},{"temperatureK",285.}});
        pair_sim.projectiles.push_back({{"id","k-hit"},{"kind","kkv-small"},{"kkvSizeId","small"},{"ownerId","ship-b"},{"ownerFaction","enemy"},{"state",state_to_json(hit_k)},{"massKg",25.},{"dryMassKg",15.},{"radiusM",.3},{"age",2.},{"maxAgeS",600.},{"health",100.},{"status","guided"},{"guidanceFailed",true},{"remainingDvMS",0.},{"temperatureK",285.},{"motorEnableAgeS",0.}});
        pair_sim.advance(0.05);
        bool saw_intercept=false;
        for(const auto& ev:pair_sim.events)if(text(ev,"type")=="projectile-intercept"&&text(ev,"interceptedProjectileId")=="k-hit"){
            require(number(ev,"time")<=pair_sim.time+1e-9&&number(ev,"time")>=pair_sim.time-0.051,"intercept event timestamp falls inside the active step (age >= 0 immediately)");
            require(number(ev,"projectileMassKg")>=25.&&ev.contains("incomingRelativeVelocityMS"),"intercept event records mass and relative velocity for breakup particle clouds");
            saw_intercept=true;
        }
        require(saw_intercept,"bullet on true collision course at index < partner.index intercepts orbital KKV accurately");

        // Case C: 100 MJ KKV impact ejecta stay visible near the ship instead of flying >10 km/s off-screen.
        State impact_birth{0.,1e6,0.,0.,0.,0.,10.};
        Json kkv_site={{"kind","impact"},{"timeS",10.},{"x",0.},{"y",0.},{"radiusM",.2},{"incidentJ",1e8},{"residualJ",5e7},{"visualEjectaEnergyJ",1e6},{"effectiveEjectaMassKg",.01},{"temperatureK",900.},{"penetrated",true},{"normalLocal",{{"x",1.},{"y",0.}}},{"relativeVelocityLocalMS",{{"x",-2500.},{"y",0.}}},{"birthState",state_to_json(impact_birth)}};
        const auto kkv_cloud=impact_ejecta_particles(kkv_site,4242,32);
        require(kkv_cloud.particles.size()==32&&kkv_cloud.energy_j<=kkv_cloud.energy_budget_j*(1+1e-12),"100 MJ KKV ejecta cloud stays inside its physical energy budget");
        double max_ejecta_speed=0.,min_ejecta_temp=1e9;
        for(const auto& fp:kkv_cloud.particles){
            max_ejecta_speed=std::max(max_ejecta_speed,fp.ejection_ms.length());
            min_ejecta_temp=std::min(min_ejecta_temp,fp.temperature_k);
        }
        require(max_ejecta_speed>20.&&max_ejecta_speed<500.,"100 MJ KKV impact ejecta expand at visible macroscopic speeds instead of teleporting >10 km/s off-screen");
        require(min_ejecta_temp>=1800.,"100 MJ KKV impact ejecta retain incandescent thermal emission");
        report["checks"].push_back("combat_collision_epoch_alignment_and_kkv_impact_particles");
    }
    {
        // Regression test: KKV click-select, double-click enter KKV view,
        // panel/double-click/link-loss return to ship, and live AI difficulty switching.
        sim->reset(catalog->presets.at(0),false);
        sim->paused=false;map_view=false;camera={};ship_scale=20.;selected_kkv_key.clear();
        auto* own=sim->player();
        const std::string owner_id=own->id;
        State kst=own->state;kst.x+=0.012; // 12 m to the right of player ship -> 240 px on screen
        sim->projectiles.push_back({{"id","m-dblclick"},{"name","基础 KKV"},{"kind","basic"},{"kkvSizeId","basic"},{"kkvWarheadId","kinetic"},{"ownerId",owner_id},{"ownerFaction","friendly"},{"status","guided"},{"health",100.},{"maxHealth",100.},{"massKg",100.},{"dryMassKg",60.},{"remainingDvMS",4000.},{"ispSeconds",300.},{"age",2.},{"aiControlled",true},{"linkConnected",true},{"state",state_to_json(kst)}});
        update_systems(*sim,0);rebuild();
        const Vector2 center=canvas->get_size()*.5f;
        const Vector2 kkv_px=center+Vector2(float(12.*ship_scale),0.f);
        // Single-click friendly KKV selects it (shows box+label) without switching vehicle.
        Ref<InputEventMouseButton> click;click.instantiate();click->set_button_index(MOUSE_BUTTON_LEFT);click->set_pressed(true);click->set_position(kkv_px);click->set_double_click(false);
        canvas->_gui_input(click);
        require(selected_kkv_key=="missile:m-dblclick"&&sim->controlled_kkv_id.empty(),"single-clicking a friendly KKV selects it without switching out of the ship");
        // Double-click friendly KKV enters KKV main view.
        Ref<InputEventMouseButton> dbl;dbl.instantiate();dbl->set_button_index(MOUSE_BUTTON_LEFT);dbl->set_pressed(true);dbl->set_position(kkv_px);dbl->set_double_click(true);
        canvas->_gui_input(dbl);
        require(sim->controlled_kkv_id=="m-dblclick","double-clicking a friendly KKV enters KKV main view");
        require(screen->find_child("FlightKkvReturnShip",true,false)!=nullptr&&screen->find_child("FlightTopReturnShip",true,false)!=nullptr,"KKV main view exposes panel and top-bar return-to-ship buttons");
        // Panel return-to-ship button returns cleanly to parent ship.
        press("flight_kkv_return_ship");
        require(sim->controlled_kkv_id.empty()&&sim->player_id==owner_id,"clicking the KKV return-to-ship panel button returns to parent ship");
        // Re-enter KKV view and double-click parent ship to return.
        select_flight_vehicle(*this,"missile:m-dblclick");rebuild();
        const Vector2 ship_px=canvas->get_size()*.5f+Vector2(float(-12.*ship_scale),0.f);
        Ref<InputEventMouseButton> dbl_ship;dbl_ship.instantiate();dbl_ship->set_button_index(MOUSE_BUTTON_LEFT);dbl_ship->set_pressed(true);dbl_ship->set_position(ship_px);dbl_ship->set_double_click(true);
        canvas->_gui_input(dbl_ship);
        require(sim->controlled_kkv_id.empty()&&sim->player_id==owner_id,"double-clicking the friendly ship from KKV view returns to the ship");
        // Sustained link-loss (dt > 0, >= 2.5 s) auto-returns to parent ship.
        select_flight_vehicle(*this,"missile:m-dblclick");rebuild();
        (*controlled_kkv(this))["linkConnected"]=false;
        update_kkv_controls(*this,1.0);
        require(sim->controlled_kkv_id=="m-dblclick","brief link drop (<2.5 s) keeps KKV view");
        update_kkv_controls(*this,2.0);
        require(sim->controlled_kkv_id.empty()&&sim->player_id==owner_id,"sustained KKV link loss (>=2.5 s) automatically returns to parent ship");
        // Live friendly & enemy AI difficulty switching from AI Tasks menu.
        set_meta("selftest_suppress_pref_save",true);
        rebuild();
        auto* ai_menu=Object::cast_to<MenuButton>(screen->find_child("FlightAITasks",true,false));
        require(ai_menu!=nullptr,"AI Tasks menu is present for live AI strength switching");
        ai_menu->emit_signal("about_to_popup");
        ai_menu->get_popup()->emit_signal("id_pressed",int64_t(23)); // friendly extreme
        ai_menu->get_popup()->emit_signal("id_pressed",int64_t(32)); // enemy hard
        remove_meta("selftest_suppress_pref_save");
        require(text(preferences,"friendlyAiDifficulty")=="extreme"&&text(sim->settings,"friendlyAiDifficulty")=="extreme","AI Tasks menu switches friendly AI strength live");
        require(text(preferences,"enemyAiDifficulty")=="hard"&&text(sim->settings,"enemyAiDifficulty")=="hard","AI Tasks menu switches enemy AI strength live");
        report["checks"].push_back("kkv_selection_double_click_view_return_and_live_ai_strength");
    }
    {
        // Regression test: (1) AI rotates its hull to unmask own-hull-blocked CIWS
        // and opens fire; (2) AI ignites its main engine for real delta-v evasive
        // maneuvering against an incoming KKV; (3) KKV map orbits are dim by default
        // and brighten when selected by the player.
        Simulation ai_sim(catalog.get());
        ai_sim.systems_step=update_systems;
        const Json& warship=catalog->presets.size()>5?catalog->presets[5]:catalog->presets[0];
        ai_sim.start_flight(warship,false);
        ai_sim.settings["friendlyAiDifficulty"]="hard";
        ai_sim.settings["enemyAiDifficulty"]="hard";
        auto* own=ai_sim.player();
        own->state.theta=0.;own->state.omega=0.;own->hold_angle=0.;
        // Keep only one flank-mounted CIWS active and place an enemy directly across
        // own hull from that CIWS so the initial attitude is hull-blocked.
        Json* active_ciws=nullptr;
        for(auto& p:own->parts){
            const auto& d=catalog->definition(p);
            if(text(p,"typeId")=="tank-large")p["fuelKg"]=1000.;
            if(d.contains("gunId")&&text(d,"gunId")!="railgun"&&!active_ciws){active_ciws=&p;}
            else if(d.contains("gunId")||d.contains("laserId")||d.contains("weaponId")){p["enabled"]=false;}
        }
        ai_sim.refresh_ship_stats(*own);
        require(active_ciws!=nullptr,"warship preset provides a CIWS for own-hull unmasking regression");
        const std::string active_ciws_id=text(*active_ciws,"id");
        const std::string own_id=own->id;
        const double initial_ammo=number(*active_ciws,"ammo");
        const double blocked_dir_y=number(*active_ciws,"y")>=0.?-1.:1.;
        State enemy_st=own->state;
        enemy_st.x+=1.0;enemy_st.y+=blocked_dir_y*1.4; // ~1.72 km at +-54.5 deg: inside phased-medium beam, across own hull from active CIWS
        Simulation enemy_factory(catalog.get());
        enemy_factory.start_flight(catalog->presets.at(0),false);
        Ship enemy=*enemy_factory.player();
        enemy.id="enemy-unmask";enemy.faction="enemy";enemy.ai=false;enemy.state=enemy_st;
        ai_sim.ships.push_back(std::move(enemy));
        set_friendly_ai_proxy(ai_sim,own_id,true);
        own=ai_sim.player();
        own->runtime["radarLockKey"]="ship:enemy-unmask";
        own->runtime["aiWeaponPermissions"]={{"gun",true},{"laser",false},{"kkv",false}};
        own->runtime["aiPlanningEnabled"]=false;
        const double initial_theta=own->state.theta;
        double max_angle_delta=0.;
        bool saw_unmasked=false;
        bool ciws_fired=false;
        for(int step=0;step<760;++step){
            ai_sim.advance(0.5);
            own=ai_sim.player();
            max_angle_delta=std::max(max_angle_delta,std::abs(wrap_angle(own->state.theta-initial_theta)));
            const auto ai_it=own->runtime.find("combatAI");
            if(ai_it!=own->runtime.end()&&number(*ai_it,"unmaskedWeapons")>=1.)saw_unmasked=true;
            for(const auto& p:own->parts){
                if(text(p,"id")==active_ciws_id&&number(p,"ammo")<initial_ammo-1.){ciws_fired=true;break;}
            }
            if(ciws_fired&&max_angle_delta>0.4)break;
        }
        double final_ammo=initial_ammo;
        std::string ciws_status;
        for(const auto& p:ai_sim.player()->parts)if(text(p,"id")==active_ciws_id){final_ammo=number(p,"ammo");ciws_status=text(p,"weaponStatus");}
        require(max_angle_delta>0.4,"AI rotates ship hull to unmask a hull-blocked CIWS");
        require(saw_unmasked,"AI firing-arc solver finds an unmasked hull heading");
        require(final_ammo<initial_ammo,"unmasked CIWS clears own-hull occlusion and fires rounds (status="+ciws_status+", delta="+std::to_string(max_angle_delta)+")");

        // Case 2: Main-engine evasive maneuvering against incoming hostile KKV.
        Simulation evade_sim(catalog.get());
        evade_sim.systems_step=update_systems;
        evade_sim.start_flight(warship,false);
        evade_sim.settings["friendlyAiDifficulty"]="hard";
        auto* evader=evade_sim.player();
        evader->state.theta=0.;evader->state.omega=0.;evader->hold_angle=0.;
        set_friendly_ai_proxy(evade_sim,evader->id,true);
        evader=evade_sim.player();
        evader->runtime["aiWeaponsEnabled"]=false;
        State incoming_st=evader->state;
        incoming_st.x+=10.0;incoming_st.y+=8.0; // ~12.8 km at 38.7 deg: dead center in phased-medium beam
        incoming_st.vx-=0.78;incoming_st.vy-=0.62; // ~1.0 km/s closing -> ~12.8 s TCA
        evade_sim.projectiles.push_back({{"id","enemy-evade-kkv"},{"name","来袭 KKV"},{"kind","basic"},{"kkvSizeId","basic"},{"kkvWarheadId","kinetic"},{"ownerId","hostile-carrier"},{"ownerFaction","enemy"},{"targetId",evader->id},{"status","guided"},{"health",100.},{"maxHealth",100.},{"massKg",100.},{"dryMassKg",60.},{"remainingDvMS",2000.},{"ispSeconds",300.},{"age",3.},{"maxAgeS",600.},{"radiusM",.35},{"state",state_to_json(incoming_st)}});
        const double dv_before=number(evader->runtime,"deltaV");
        double peak_main_thrust=0.;
        bool saw_main_evasion=false;
        for(int step=0;step<100;++step){
            evade_sim.advance(0.1);
            evader=evade_sim.player();
            peak_main_thrust=std::max(peak_main_thrust,number(evader->runtime,"lastNetThrustN"));
            const auto ai_it=evader->runtime.find("combatAI");
            if(ai_it!=evader->runtime.end()&&text(*ai_it,"evasionMode")=="main-engine"&&number(*ai_it,"evadeUntilS")>evade_sim.time){
                saw_main_evasion=true;
            }
        }
        const double dv_gain_ms=(number(evade_sim.player()->runtime,"deltaV")-dv_before)*1000.;
        require(saw_main_evasion,"AI enters main-engine evasive maneuvering against incoming KKV");
        require(peak_main_thrust>50000.,"AI actually fires its main engine during evasive maneuvering");
        require(dv_gain_ms>2.0,"main-engine evasive burn delivers real evasive delta-v (>2 m/s, actual="+std::to_string(dv_gain_ms)+" m/s, peakN="+std::to_string(peak_main_thrust)+")");

        // Case 3: KKV map orbits render dimly when unselected and brighten when selected.
        sim->reset(catalog->presets.at(0),false);
        sim->paused=false;map_view=true;span_km=120.;camera={};
        preferences["showOrbit"]=true;preferences["showKkvOrbits"]=true;
        selected_kkv_key.clear();sim->target_id.clear();sim->controlled_kkv_id.clear();
        remove_meta("flight_contact_key");
        auto* own_map=sim->player();
        State kst=own_map->state;kst.x+=5.0;kst.vy+=0.05;
        sim->projectiles.push_back({{"id","m-orbit-dim"},{"name","基础 KKV"},{"kind","basic"},{"kkvSizeId","basic"},{"kkvWarheadId","kinetic"},{"ownerId",own_map->id},{"ownerFaction","friendly"},{"status","guided"},{"health",100.},{"maxHealth",100.},{"massKg",100.},{"dryMassKg",60.},{"remainingDvMS",4000.},{"ispSeconds",300.},{"age",2.},{"aiControlled",true},{"linkConnected",true},{"state",state_to_json(kst)}});
        update_systems(*sim,0);
        auto find_kkv_orbit_style=[&](const std::string& want_key)->Json{
            // Read the real measured-orbit registry and the exact style that
            // draw_canvas consumes. Calling draw_canvas here would issue
            // CanvasItem commands outside NOTIFICATION_DRAW, which is illegal.
            const auto picked_key=raw(String(get_meta("flight_contact_key",String())));
            for(const auto& contact:known_orbit_contacts(*sim))if(text(contact,"key")==want_key&&flag(contact,"orbitReady")&&contact.contains("orbit")){
                const auto style=map_orbit_contact_style(*sim,contact,sim->target_id,selected_kkv_key,picked_key);
                return {{"key",want_key},{"highlighted",style.highlighted},{"alpha",style.ink.a}};
            }
            return Json();
        };
        canvas->queue_redraw();
        const auto dim_style=find_kkv_orbit_style("missile:m-orbit-dim");
        require(dim_style.is_object()&&!flag(dim_style,"highlighted")&&number(dim_style,"alpha")<=0.30,
            "unselected KKV map orbit renders dimly (alpha <= 0.30)");
        selected_kkv_key="missile:m-orbit-dim";
        canvas->queue_redraw();
        const auto bright_style=find_kkv_orbit_style("missile:m-orbit-dim");
        require(bright_style.is_object()&&flag(bright_style,"highlighted")&&number(bright_style,"alpha")>=0.80,
            "selected KKV map orbit brightens clearly (alpha >= 0.80)");
        selected_kkv_key.clear();
        report["checks"].push_back("ai_hull_unmasking_main_engine_evasion_and_kkv_orbit_dimming");
    }
    {
        // Regression test: (1) smooth combat warp policy (distant coasting enemy does not lock warp,
        // transient kkv-physics clamps effective_warp without smashing requested warp);
        // (2) friendly-fire safety for weapons & nuclear KKVs; (3) multi-ship line-abreast formation;
        // (4) 45-degree bow-angled combat posture; (5) beyond-nominal-range orbital KKV strike &
        // emergency-only nuclear authorization.
        Simulation strat_sim(catalog.get());
        strat_sim.systems_step=update_systems;
        const Json& warship=catalog->presets.size()>5?catalog->presets[5]:catalog->presets[0];
        strat_sim.start_flight(warship,false);
        strat_sim.settings["friendlyAiDifficulty"]="normal";
        strat_sim.settings["enemyAiDifficulty"]="normal";
        strat_sim.paused=false;

        // 1. Distant coasting enemy (300 km away) does NOT lock warp to 10x.
        Simulation enemy_fac(catalog.get());
        enemy_fac.start_flight(warship,false);
        Ship far_enemy=*enemy_fac.player();
        far_enemy.id="far-enemy-warp";far_enemy.faction="enemy";far_enemy.ai=true;
        far_enemy.state=strat_sim.player()->state;
        far_enemy.state.x+=300.0;
        far_enemy.runtime["combatAI"]={{"active",true},{"eligible",true},{"phase","attack"},{"targetKey","ship:"+strat_sim.player()->id},{"nextLaunchS",1000.}};
        strat_sim.ships.push_back(far_enemy);
        strat_sim.advance(0.01);
        require(strat_sim.warp_limit()>10.,"distant coasting enemy (300 km) does not lock combat warp down to 10x");

        // Transient kkv-physics clamps effective warp cleanly without permanently overwriting requested warp=100.
        strat_sim.warp=100.;
        strat_sim.settings["warpPolicy"]={{"locked",true},{"aiKkvPhysics",true},{"maxWarp",10.}};
        strat_sim.tick(0.016);
        require(strat_sim.warp==100.,"transient kkv-physics preserves player requested warp for smooth resume");
        // Genuine incoming-kkv emergency DOES drop requested warp to 10x.
        strat_sim.settings["warpPolicy"]={{"locked",true},{"incomingKkv",true},{"maxWarp",10.}};
        strat_sim.tick(0.016);
        require(strat_sim.warp==10.,"imminent incoming-kkv emergency drops requested warp to 10x");
        strat_sim.settings.erase("warpPolicy");
        strat_sim.warp=1.;

        // 2. Multi-ship line-abreast formation & 45-degree bow posture & friendly-fire hold.
        Simulation fleet_sim(catalog.get());
        fleet_sim.systems_step=update_systems;
        fleet_sim.start_flight(warship,false);
        fleet_sim.settings["friendlyAiDifficulty"]="hard";
        const std::string lead_id=fleet_sim.player()->id;
        State base_st=fleet_sim.player()->state;
        base_st.theta=0.;base_st.omega=0.;
        fleet_sim.player()->state=base_st;

        // Add two friendly wingmen (one directly on the line of fire to test friendly-fire hold!)
        Ship ally1=*enemy_fac.player();
        ally1.id="ally-wing-1";ally1.faction="friendly";ally1.state=base_st;
        ally1.state.x+=0.8;ally1.state.y+=0.4; // directly between lead and enemy at (1.6, 0.8)
        Ship ally2=*enemy_fac.player();
        ally2.id="ally-wing-2";ally2.faction="friendly";ally2.state=base_st;
        ally2.state.y-=2.0;
        Ship close_enemy=*enemy_fac.player();
        close_enemy.id="fleet-enemy";close_enemy.faction="enemy";close_enemy.ai=false;
        close_enemy.state=base_st;close_enemy.state.x+=1.6;close_enemy.state.y+=0.8; // 1.79 km at 26.6 deg
        fleet_sim.ships.push_back(ally1);
        fleet_sim.ships.push_back(ally2);
        fleet_sim.ships.push_back(close_enemy);
        set_friendly_ai_proxy(fleet_sim,lead_id,true);
        set_friendly_ai_proxy(fleet_sim,"ally-wing-1",true);
        set_friendly_ai_proxy(fleet_sim,"ally-wing-2",true);
        for(auto& s:fleet_sim.ships)if(s.faction=="friendly"){
            s.runtime["radarLockKey"]="ship:fleet-enemy";
            s.runtime["aiWeaponPermissions"]={{"gun",true},{"laser",true},{"kkv",false}};
        }
        for(int i=0;i<15;++i)fleet_sim.advance(0.1);
        const auto* lead=fleet_sim.ship(lead_id);
        const auto lead_ai=lead->runtime.value("combatAI",Json::object());
        require(text(lead_ai,"formation")=="line-abreast"&&int(number(lead_ai,"formationSize"))==3,
            "multi-ship AI group automatically forms a 3-ship line-abreast formation");
        std::set<int> slots;
        for(const auto* id:{lead_id.c_str(),"ally-wing-1","ally-wing-2"}){
            const auto* s=fleet_sim.ship(id);
            slots.insert(int(number(s->runtime.value("combatAI",Json::object()),"formationSlot",-1)));
        }
        require(slots.size()==3,"all 3 ships in the line-abreast formation receive distinct lateral slots");
        bool saw_ff_hold=false;
        for(const auto& p:lead->parts){
            if(text(p,"weaponStatus")=="Friendly unit in line of fire"&&!flag(p,"gunFiring")&&!flag(p,"laserFiring"))saw_ff_hold=true;
        }
        require(saw_ff_hold,"AI holds gun/laser fire when an allied ship lies directly in the firing corridor");

        // 3. 45-degree bow posture, beyond-nominal-range KKV strike (>350 km on normal), and emergency-only nuclear KKV.
        Simulation bvr_sim(catalog.get());
        bvr_sim.systems_step=update_systems;
        bvr_sim.start_flight(warship,false);
        bvr_sim.settings["friendlyAiDifficulty"]="normal"; // nominal rangeKm = 350
        const std::string bvr_id=bvr_sim.player()->id;
        State bvr_base=bvr_sim.player()->state;bvr_base.theta=0.;bvr_base.omega=0.;
        bvr_sim.player()->state=bvr_base;
        // Put enemy at 520 km (beyond normal 350 km nominal range!) closing steadily with clear LOS.
        State bvr_enemy_st=bvr_base;
        bvr_enemy_st.x+=460.0;bvr_enemy_st.y+=240.0; // ~519 km at ~27.5 deg (inside phased-medium beam)
        bvr_enemy_st.vx-=0.40;bvr_enemy_st.vy-=0.20;
        Ship bvr_enemy=*enemy_fac.player();
        bvr_enemy.id="bvr-enemy";bvr_enemy.faction="enemy";bvr_enemy.ai=false;bvr_enemy.state=bvr_enemy_st;
        bvr_sim.ships.push_back(bvr_enemy);
        set_friendly_ai_proxy(bvr_sim,bvr_id,true);
        auto* bvr_ship=bvr_sim.player();
        bvr_ship->runtime["radarLockKey"]="ship:bvr-enemy";
        // Convert one VLS launcher to nuclear warhead to test emergency-only nuclear authorization.
        std::string nuke_part_id;
        for(auto& p:bvr_ship->parts){
            const auto& d=catalog->definition(p);
            if(d.contains("weaponId")&&text(d,"weaponId")!="small"&&nuke_part_id.empty()){
                p["kkvWarheadId"]="nuclear";
                nuke_part_id=text(p,"id");
            }
        }
        require(!nuke_part_id.empty(),"warship preset has an offensive VLS launcher for nuclear authorization check");
        bool saw_bvr_attack=false,saw_bow45=false,saw_nuke_hold=false;
        int conventional_launched=0,nuclear_launched_healthy=0;
        for(int i=0;i<60;++i){
            bvr_sim.advance(0.1);
            bvr_ship=bvr_sim.player();
            const auto ai_obj=bvr_ship->runtime.value("combatAI",Json::object());
            if(flag(ai_obj,"beyondRangeAttack"))saw_bvr_attack=true;
            if(flag(ai_obj,"nuclearHold"))saw_nuke_hold=true;
            if(text(ai_obj,"combatPosture").rfind("bow-45",0)==0){
                const double bearing=std::atan2(240.,460.);
                const double bow_off=std::abs(wrap_angle(number(ai_obj,"attackHeading")-bearing));
                if(std::abs(bow_off-PI*.25)<0.22)saw_bow45=true;
            }
            for(const auto& pr:bvr_sim.projectiles){
                if(text(pr,"ownerId")!=bvr_id||!pr.contains("kkvSizeId"))continue;
                if(text(pr,"kkvWarheadId")=="nuclear")++nuclear_launched_healthy;
                else ++conventional_launched;
            }
            if(saw_bvr_attack&&saw_bow45&&saw_nuke_hold&&conventional_launched>0)break;
        }
        require(saw_bvr_attack&&conventional_launched>0,"AI evaluates KKV delta-v and launches beyond nominal range (520 km > 350 km on normal)");
        require(saw_bow45,"AI adopts a ~45-degree bow-angled combat posture toward the enemy");
        require(saw_nuke_hold&&nuclear_launched_healthy==0,"healthy ship holds nuclear KKVs in reserve instead of firing them casually");

        // Now damage ship below 45% HP (critical emergency) -> AI authorizes and launches nuclear KKV!
        bvr_sim.projectiles.clear();
        bvr_ship=bvr_sim.player();
        for(auto& p:bvr_ship->parts){
            const auto& d=catalog->definition(p);
            if(text(p,"id")==nuke_part_id)continue;
            if(d.contains("weaponId")){
                p["ammo"]=0;
                if(p.contains("ammoSlots")&&p["ammoSlots"].is_array())for(auto& slot_val:p["ammoSlots"])slot_val=false;
            }
            if(!d.contains("controllerKind")&&!d.contains("trackingRangeKm")&&!d.contains("generatorKind")&&text(d,"category")!="battery"&&text(p,"id")!=nuke_part_id){
                p["health"]=number(d,"hp",100.)*0.15;
            }
        }
        bvr_ship->runtime["combatAI"]["nextLaunchS"]=bvr_sim.time;
        bool launched_emergency_nuke=false;
        for(int i=0;i<30&&!launched_emergency_nuke;++i){
            bvr_sim.advance(0.1);
            for(const auto& pr:bvr_sim.projectiles){
                if(text(pr,"ownerId")==bvr_id&&text(pr,"kkvWarheadId")=="nuclear"){launched_emergency_nuke=true;break;}
            }
        }
        require(launched_emergency_nuke,"critically damaged ship releases nuclear KKV in emergency when no friendlies are in blast zone");

        report["checks"].push_back("combat_warp_friendly_fire_line_abreast_bow45_bvr_dv_and_emergency_nuclear");
    }
    restore();require(sim.get()==old_sim_identity&&editor.get()==old_editor_identity&&preferences==original_preferences&&page==old_page,"self-test restores original model ownership and preferences");
    require(get_size()==old_size&&language==old_language&&flight_drawer==old_drawer&&flight_keys==old_keys,"self-test restores original UI size, language and held controls");
    report["assertions"]=assertions;report["passed"]=true;return report;
}
}
