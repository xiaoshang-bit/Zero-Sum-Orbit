#include "../core/part_limits.hpp"
#include "decal_tools.hpp"
#include "decal_palette.hpp"
#include "core/time_warp.hpp"
#include "core/fusion_selftest.hpp"
#include "core/truss_selftest.hpp"
#include "core/separation_selftest.hpp"
#include "lunar_palette.hpp"
#include "ui/kkv_control.hpp"
#include "core/kkv_geometry.hpp"
#include "ui/blueprint_performance.hpp"
#include "ui/flight_performance.hpp"
#include "ui/fragment_performance.hpp"
#include "ui/flight_pan_input.hpp"
#include "ui/flight_input_storage_selftest.hpp"
#include "core/storage_names.hpp"
#include "ui/frame_cone_ui.hpp"
#include "ui/ntr_update_ui.hpp"
#include "ui/ntr_visuals.hpp"
#include "ui/chemical_engine_update.hpp"
#include "ui/chemical_engine_visuals.hpp"
#include "ui/engine_indexed_mesh.hpp"
#include "ui/assembly_palette_selftest.hpp"
#include "ui/launch_feedback_ui.hpp"
#include "ui/assembly_warnings_ui.hpp"
#include "ui/blueprint_mirror_ui.hpp"
#include "ui/panel_root_preview.hpp"
#include "ui/hardware_ui.hpp"
#include "ui/battery_visuals.hpp"
#include "ui/rtg_visuals.hpp"
#include "ui/kkv_visuals.hpp"
#include "ui/infrared_visuals.hpp"
#include "ui/infrared_reference_fixtures.hpp"
#include "ui/orbit_display_selftest.hpp"
#include "ui/orbit_display_fixtures.hpp"
#include "ui/catalog_info_fixtures.hpp"
#include "ui/reference_plumes.hpp"
#include "ui/plume_control_preview.hpp"
#include "ui/plume_control_fixtures.hpp"
#include "ui/kkv_launch_fixtures.hpp"
#include "ui/vls_loadout_ui_selftest.hpp"
#include "ui/rcs_visuals.hpp"
#include "ui/rcs_reference_preview.hpp"
#include "ui/ciws_reference_preview.hpp"
#include "ui/scale_reference_fixtures.hpp"
#include "ui/ciws_visuals.hpp"
#include "ui/laser_visuals.hpp"
#include "ui/laser_reference_preview.hpp"
#include "ui/radar_reference_preview.hpp"
#include "ui/zoom_collision_ui.hpp"
#include "ui/rcs_selection_ui.hpp"
#include "ui/part_visual_cache.hpp"
#include "ui/fleet_agent_ui.hpp"
#include "ui/custom_campaign_ui.hpp"
#include "ui/custom_campaign_selftest.hpp"
#include "ui/flight_update_fixtures.hpp"
#include "ui/armor_frame_ui.hpp"
#include "ui/frame_visual_preview.hpp"
#include "ui/blueprint_frame_ui_selftest.hpp"
#include "ui/surface_snap_fixtures.hpp"
#include "ui/armor_audio.hpp"
#include "ui/radar_audio.hpp"
#include "ui/lab_audio_probe.hpp"
#include "ui/fragment_material_fixtures.hpp"
#include "ui/impact_effect_visuals.hpp"
#include "ui/radar_scope.hpp"
#include "ui/radar_scope_fixtures.hpp"
#include "core/projectiles.hpp"
#include "core/blueprint_design.hpp"
#include "core/version.hpp"
#include "godot/app.hpp"
#include "ui/debug_overlay.hpp"
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/display_server.hpp>
#include "compact_numbers.hpp"
#include "lunar_ui.hpp"
#include "lunar_slots.hpp"
#include "lunar_slot_screen.hpp"
#include "ui/armor_material_picker.hpp"
#include "ui/celestial_canvas.hpp"
#include "ui/navigation_lunar.hpp"
#include "ui/assembly_restore_selftest.hpp"
#include "ui/structures_selftest.hpp"
#include "ui/structures_fixtures.hpp"
#include "ui/panel_state_fixtures.hpp"
#include "ui/thermal_fixtures.hpp"
#include "ui/part_view.hpp"
#include "ui/designer_exports.hpp"
#include "ui/live_inputs.hpp"
#include "ui/live_edit_sessions.hpp"
#include "ui/designer_selftest.hpp"
#include "ui/designer_gesture_state.hpp"
#include "ui/designer_interaction_test.hpp"
#include "godot/runtime_probe.hpp"
#include "core/catalog.hpp"
#include "core/celestial_system.hpp"
#include "core/orbit.hpp"
#include "core/simulation.hpp"
#include "core/systems.hpp"
#include "core/combat_benchmark.hpp"
#include "ui/combat_fixtures.hpp"
#include "ui/private_fleet_fixtures.hpp"
#include "core/navigation.hpp"
#include "core/editing.hpp"
#include "core/packages.hpp"
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/font_file.hpp>
#include <godot_cpp/classes/system_font.hpp>
#include <godot_cpp/classes/font_variation.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/theme.hpp>
#include <godot_cpp/classes/panel.hpp>
#include <godot_cpp/classes/text_server.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/grid_container.hpp>
#include <godot_cpp/classes/h_slider.hpp>
#include <godot_cpp/classes/check_button.hpp>
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/zip_reader.hpp>
#include <godot_cpp/classes/zip_packer.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/sub_viewport.hpp>
#include <godot_cpp/classes/texture_rect.hpp>
#include <godot_cpp/classes/json.hpp>
#include "key_bindings.hpp"
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/memory.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <sstream>
#include <iomanip>

using namespace moonflight;
namespace godot {
bool apply_performance_fixture(MoonFlightApp& app,String command);
static std::string utf8(const String& s){return s.utf8().get_data();}
static String gs(const std::string& s){return String::utf8(s.c_str());}
static Json load_resource_json(const String& path){auto f=FileAccess::open(path,FileAccess::READ);if(f.is_null())throw std::runtime_error("Cannot read "+utf8(path));return Json::parse(utf8(f->get_as_text()));}
static void save_resource_json(const String& path,const Json& j,bool compact=false){auto f=FileAccess::open(path,FileAccess::WRITE);if(f.is_null())throw std::runtime_error("Cannot save "+utf8(path));f->store_string(gs((compact||path=="user://developer_draft.json")?j.dump():j.dump(2)));}
static String fixed(double x,int digits=2){return gs(compact_number(x,digits));}
static Ref<StyleBoxFlat> box(Color background,Color edge=Color(.29f,.29f,.29f),int radius=8){Ref<StyleBoxFlat> b;b.instantiate();b->set_bg_color(background);b->set_border_color(edge);b->set_border_width_all(1);b->set_corner_radius_all(radius);b->set_content_margin_all(10);return b;}
static uint64_t flight_visual_stamp(MoonFlightApp& app){
    uint64_t h=1469598103934665603ULL;auto mix=[&](int64_t value){h^=uint64_t(value);h*=1099511628211ULL;};auto quant=[&](double value,double scale){mix(int64_t(std::llround(value*scale)));};
    quant(app.ship_scale,1000);quant(app.camera.x,1000);quant(app.camera.y,1000);auto* player=app.sim->player();if(!player)return h;const auto observed=controlled_vehicle_state(&app);mix(std::hash<std::string>{}(app.sim->controlled_kkv_id));quant(observed.theta,1000000);
    auto size=app.get_size();for(const auto& ship:app.sim->ships){double dx=(ship.state.x-observed.x)*1000-app.camera.x,dy=(ship.state.y-observed.y)*1000-app.camera.y;double radius=number(ship.stats,"radius",10)*app.ship_scale;if(std::abs(dx*app.ship_scale)>size.x*.5+radius||std::abs(dy*app.ship_scale)>size.y*.5+radius)continue;
        mix(std::hash<std::string>{}(ship.id));mix(ship.crashed);quant(dx*app.ship_scale,4);quant(dy*app.ship_scale,4);quant(ship.state.theta,1000000);auto cm=ship.stats.value("com",Json::object());quant(number(cm,"x")*app.ship_scale,4);quant(number(cm,"y")*app.ship_scale,4);
        double sunlight=1;
        {
            const auto root_id=celestial_root_id();const auto star=body(root_id,ship.state.t);
            const Vec2d to_star{star.x-ship.state.x,star.y-ship.state.y};const double star_dist=to_star.length();
            quant(star_dist>1e-9?std::atan2(to_star.y,to_star.x):0.,1000);
            if(star_dist>1e-6){
                const Vec2d sun_dir=to_star/star_dist;
                for(const auto& def_b:celestial_bodies()){
                    if(def_b.id==root_id)continue;
                    const auto b=body(def_b.id,ship.state.t);const Vec2d to_body{b.x-ship.state.x,b.y-ship.state.y};
                    const double along=to_body.dot(sun_dir);if(along<=0.||along>=star_dist)continue;
                    const double edge=std::abs(to_body.x*sun_dir.y-to_body.y*sun_dir.x)-b.r;
                    if(edge<8.){const double u=std::clamp(.5+edge/8.,0.,1.);sunlight*=u*u*(3-2*u);if(sunlight<=1e-6){sunlight=0.;break;}}
                }
            }
        }
        quant(sunlight,8);
        for(const auto& p:ship.parts){for(auto key:{"id","typeId","size","x","y","angle","mirrored","tankModel","tankFinish","tankMaterial","tankFrame","crewFrame","crewFinish","reactorStatus","reactorCoreExposed","reactorCoolantLost","solarShape","solarMaterialId","panelFrameMaterialId","plateMaterialId","radiatorMaterialId","panelCount","ammo","ammoSlots","cellCount","kkvSizeId","kkvWarheadId","vlsLastLaunchS","vlsHatchFraction","vlsHatchFractions","destroyed","attached","electronicsFailed","enabled","breached","thermalRunaway","cppPulseAbsorbedJ","cppPulseTimeS","cppPulseTemperatureK","cppPulseFace","cppImpactSites"}){auto it=p.find(key);if(it!=p.end())mix(std::hash<std::string>{}(it->dump()));}
            if(p.contains("vlsLastLaunchS")||p.contains("vlsHatchFraction"))for(int cell=0,cells=int(std::clamp(number(p,"cellCount",1),1.,16.));cell<cells;++cell)quant(vls_hatch_fraction(p,app.sim->time,cell),1000);
            for(auto key:{"solarDeployment","radiatorDeployment","gunAimAngle","laserAimAngle","infraredAimAngle","health"})quant(number(p,key),1000);
            // A clear miss has no hit/beam effect to force redraw. Preserve the
            // real optical shutter transition in the otherwise idle flight view.
            quant(number(p,"lastLaserOpticalW")>0?1.:0.,1);
            quant(number(p,"chargeWh"),.1);if(number(p,"temperatureK")>590)quant(number(p,"temperatureK"),.1);for(auto key:{"armor","shellDamageSites","frameNodes","frameTaperProfile","frameBraceProfile","frameVisualStyle","frameDamage","cppArmorWreck","cppFrameOpenings","frameTornLeft","frameTornRight"})if(p.contains(key))mix(std::hash<std::string>{}(p[key].dump()));if(p.contains("cppPanelThermal"))for(const auto& temperature:p["cppPanelThermal"]["nodesK"]){double t=temperature.get<double>();quant(t>590?t:0.,4.);}
        }
    }return h;
}

MoonFlightApp::MoonFlightApp()=default;
MoonFlightApp::~MoonFlightApp(){celestial_planet_cleanup();clear_lab_audio_probe(this);clear_radar_audio(this);clear_armor_audio(this);cancel_laboratory();clear_lunar_navigation_preview(this);probe_event("application_teardown");clear_reference_plume_visual_cache();clear_part_visual_cache();clear_designer_visual_cache();clear_sensor_visual_cache();if(runtime_probe)runtime_probe->stop();}
void MoonFlightApp::_bind_methods(){ClassDB::bind_method(D_METHOD("rebuild"),&MoonFlightApp::rebuild);ClassDB::bind_method(D_METHOD("action","command"),&MoonFlightApp::action);}
String MoonFlightApp::tr_text(const std::string& source)const{
    static const std::map<std::string,std::pair<std::string,std::string>> fields{{"x",{"X","m"}},{"y",{"Y","m"}},{"width",{"宽度","m"}},{"height",{"高度","m"}},{"dryMassKg",{"干质量","kg"}},{"hp",{"生命值",""}},{"powerW",{"耗电","W"}},{"maxTemperatureK",{"最高工作温度","K"}},{"emissivity",{"发射率",""}},{"thrustN",{"推力","N"}},{"forceN",{"推力","N"}},{"ispSeconds",{"比冲","s"}},{"capacityWh",{"电容量","Wh"}},{"capacityKg",{"储量","kg"}},{"angle",{"角度","°"}},{"scale",{"缩放",""}},{"roughness",{"粗糙度",""}},{"vignette",{"边缘暗化",""}},{"relief",{"表面起伏",""}},{"scaleM",{"纹理尺寸","m"}},{"searchRangeKm",{"搜索范围","km"}},{"trackingRangeKm",{"跟踪范围","km"}},{"communicationRangeKm",{"通信范围","km"}}};
    auto field=fields.find(source);if(field!=fields.end())return tr_text(field->second.first)+(field->second.second.empty()?String():gs(" / "+field->second.second));
    if(language=="zh-CN"||!catalog)return gs(source);
    auto it=catalog->locales.find(source);int index=language=="ru"?1:0;
    if(it!=catalog->locales.end()&&it->is_array()&&it->size()>size_t(index)&&(*it)[index].is_string())return gs((*it)[index].get<std::string>());
    auto separator=source.rfind(" / ");if(separator!=std::string::npos)return tr_text(source.substr(0,separator))+gs(source.substr(separator));
    return gs(source);
}
void MoonFlightApp::place(Control* item,Vector2 p,Vector2 s){item->set_position(p);item->set_size(s);}
Label* MoonFlightApp::label(Control* parent,String text,int size){auto* l=memnew(Label);l->set_text(tr_text(utf8(text)));l->add_theme_font_size_override("font_size",size);parent->add_child(l);return l;}
Button* MoonFlightApp::button(Control* parent,String text,String command,Vector2 minimum){auto* b=memnew(Button);b->set_text(tr_text(utf8(text)));b->set_custom_minimum_size(minimum);b->set_focus_mode(Control::FOCUS_NONE);parent->add_child(b);b->connect("pressed",callable_mp(this,&MoonFlightApp::action).bind(command));return b;}
OptionButton* MoonFlightApp::option(Control* parent,String field){auto* o=memnew(OptionButton);o->set_custom_minimum_size({120,36});parent->add_child(o);o->connect("item_selected",callable_mp(this,&MoonFlightApp::option_changed).bind(field));return o;}
SpinBox* MoonFlightApp::spin(Control* parent,String caption,String field,double v,double lo,double hi,double step){auto source=utf8(caption);auto split=source.rfind(" / ");set_meta("input_units_"+field.sha256_text(),String());if(split!=std::string::npos){auto base=source.substr(split+3),unit=chosen_unit(base);if(unit!=base){set_meta("input_units_"+field.sha256_text(),gs(Json::array({base,unit}).dump()));caption=gs(source.substr(0,split+3)+unit);v=convert_unit(v,base,unit);lo=convert_unit(lo,base,unit);hi=convert_unit(hi,base,unit);step=convert_unit(step,base,unit)-convert_unit(0,base,unit);}}label(parent,caption,13);auto* s=memnew(SpinBox);s->set_min(lo);s->set_max(hi);for(int i=0;i<8&&step>1e-9&&std::abs(lo/step-std::round(lo/step))>1e-6;++i)step/=10;s->set_step(step);s->set_value(v);s->set_custom_minimum_size({110,34});parent->add_child(s);wire_live_spin(s,callable_mp(this,&MoonFlightApp::numeric_changed).bind(field),callable_mp_static(&begin_live_model_edit).bind(this),callable_mp_static(&end_live_model_edit).bind(this));return s;}
Control* MoonFlightApp::panel(Control* parent,Vector2 p,Vector2 s){auto* item=memnew(Panel);item->add_theme_stylebox_override("panel",box(Color::html(lunar_palette::second_sun()?lunar_palette::panel:"#1b1b1aed"),Color::html(lunar_palette::edge),9));parent->add_child(item);place(item,p,s);return item;}
MoonFlightCanvas* MoonFlightApp::make_canvas(Control* parent,String context){
    auto* view=memnew(MoonFlightCanvas);view->app=this;view->context=context;parent->add_child(view);view->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);view->set_mouse_filter(Control::MOUSE_FILTER_STOP);view->set_focus_mode(Control::FOCUS_ALL);
    if(context=="assembly")view->connect("mouse_exited",callable_mp_static(&clear_decal_pointer).bind(this));
    if(context=="flight")view->connect("mouse_exited",callable_mp_static(&clear_celestial_hover).bind(this));
    const double sampling=number(preferences,"renderScale",1);
    if(context=="flight"&&(sampling==.75||sampling==1.25)){
        auto* target=memnew(SubViewport);view->add_child(target);auto size=get_size();target->set_size({int(std::clamp(size.x*sampling,16.,8192.)),int(std::clamp(size.y*sampling,16.,8192.))});target->set_disable_3d(true);target->set_update_mode(SubViewport::UPDATE_WHEN_VISIBLE);target->set_canvas_transform(Transform2D(float(sampling),0,0,float(sampling),0,0));
        auto* rendering=memnew(MoonFlightCanvas);target->add_child(rendering);rendering->app=this;rendering->context=context;rendering->set_size(size);rendering->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);view->render_target=rendering;
        auto* picture=memnew(TextureRect);view->add_child(picture);picture->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);picture->set_expand_mode(TextureRect::EXPAND_IGNORE_SIZE);picture->set_stretch_mode(TextureRect::STRETCH_SCALE);Ref<Texture2D> viewport_texture=target->call("get_texture");picture->set_texture(viewport_texture);picture->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);picture->set_texture_filter(CanvasItem::TEXTURE_FILTER_LINEAR);
    }
    if(context=="flight"){
        // Planet materials draw on child items. Give navigation its own
        // unscaled layer above them, below the HUD, with input on the map.
        auto* markers=memnew(MoonFlightCanvas);
        markers->app=this;markers->context="map_navigation";
        markers->set_name("MapNavigation");
        markers->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
        view->add_child(markers);
        markers->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);
    }
    return view;
}

void MoonFlightApp::_ready(){
    // Window focus signals are explicit; child Control notifications alone do
    // not reliably cover native minimize/restore on every display backend.
    if(auto* window=get_window()){
        window_focused=window->has_focus();
        window->connect("focus_exited",callable_mp(this,&MoonFlightApp::_notification).bind(int(NOTIFICATION_WM_WINDOW_FOCUS_OUT)));
        window->connect("focus_entered",callable_mp(this,&MoonFlightApp::_notification).bind(int(NOTIFICATION_WM_WINDOW_FOCUS_IN)));
    }
    if(Engine::get_singleton()->is_editor_hint())return;
    start_runtime_probe();
    // Load once before the progress screen is built, so it matches the saved UI.
    try{
        preferences=Json{{"language","zh-CN"},{"showOrbit",true},{"showKkvOrbits",true},{"showApsides",true},{"showSoi",true},{"showEffects",true},{"showShadows",true},{"showParticles",true},{"simplePlumes",false},{"enhancedFusionPlumes",false},{"showTelemetry",true},{"showPerformance",false},{"showPartBoxes",false},{"graphicsPreset","high"},{"celestialEffects","high"},{"materialDetail","high"},{"patternScale",.5},{"materialReflection","normal"},{"materialRoughnessScale",1.},{"renderScale",1.},{"textureQuality","auto"},{"maxFPS",120},{"uiScale",1.0},{"uiStyle","tranquility"},{"keyBindings",default_key_bindings_json()}};
        if(FileAccess::file_exists("user://settings.json"))preferences.merge_patch(load_resource_json("user://settings.json"));
        preferences["enhancedFusionPlumes"]=flag(preferences,"enhancedFusionPlumes",false);
        const bool sun=text(preferences,"uiStyle")=="second_sun";
        preferences["uiStyle"]=sun?"second_sun":"tranquility";
        lunar_palette::select(sun);
    }catch(const std::exception& e){
        UtilityFunctions::printerr("MoonFlight settings: ",gs(e.what()));
        label(this,gs("设置加载失败：")+gs(e.what()),20);
        return;
    }
    // Native/headless assertions do not have a renderer to warm. Interactive
    // startup yields to the renderer first so loading is visible before work.
    bool native_test=false;for(const auto& arg:OS::get_singleton()->get_cmdline_user_args())if(arg=="--self-test")native_test=true;
    if(DisplayServer::get_singleton()->get_name()=="headless"||native_test)initialize_runtime();
    else begin_startup_loading();
}
void MoonFlightApp::initialize_runtime(){
    set_meta("runtime_initialization_succeeded",false);
    try{
        probe_phase("load-font");probe_event("resource_begin",{{"resource","ui_font"}});
        ui_font=ResourceLoader::get_singleton()->load("res://assets/fonts/NotoSansSC.ttf");
        probe_event("resource_end",{{"resource","ui_font"},{"loaded",ui_font.is_valid()}});
        Ref<FontFile> font_file=ui_font;if(font_file.is_valid()){font_file->set_font_weight(400);Dictionary axes;axes[int64_t(0x77676874)]=450;font_file->set_variation_coordinates(0,axes);}
        Ref<SystemFont> serif;serif.instantiate();PackedStringArray names;for(auto name:{"SimSun","Noto Serif CJK SC","Songti SC","STSong"})names.append(name);serif->set_font_names(names);TypedArray<Ref<Font>> fallbacks;fallbacks.push_back(ui_font);serif->set_fallbacks(fallbacks);Ref<FontVariation> title_font;title_font.instantiate();title_font->set_base_font(serif);title_font->set_variation_embolden(.3);menu_title_font=title_font;
        apply_ui_style(this,lunar_palette::second_sun());
        catalog=std::make_unique<Catalog>();Json documents=Json::object();
        for(const char* name:{"parts_52.json","materials_all_with_legacy.json","materials_menu_90.json","propulsion.json","blueprints_6.json","locales_zh_en_ru.json","weapons_sensors_ai.json","surface_and_developer.json","settings_and_orbit.json"}){probe_phase("load-catalog");probe_event("resource_begin",{{"resource",name}});documents[name]=load_resource_json(String("res://data/")+name);probe_event("resource_end",{{"resource",name}});}
        load_celestial_catalog(load_resource_json("res://data/celestial_bodies.json"));
        const auto celestial_material_profiles=load_resource_json("res://data/celestial_material_profiles.json");
        if(celestial_material_profiles.is_object()&&celestial_material_profiles.contains("profiles"))set_meta("celestial_material_profiles",int64_t(celestial_material_profiles["profiles"].size()));
        const auto custom_celestials=OS::get_singleton()->get_executable_path().get_base_dir().path_join("Data/CelestialSystems");
        load_celestial_catalog_directory(utf8(custom_celestials));
        catalog->load_documents(documents);configure_package_types(catalog->surface);
        Json part_order=Json::array();for(const auto& part:documents["parts_52.json"])part_order.push_back(part["id"]);set_meta("assembly_catalog_order",gs(part_order.dump()));
        language=gs(text(preferences,"language","zh-CN"));
        // Old development preferences used 0 (unlimited). Migrate that setting.
        if(number(preferences,"maxFPS")<=0)preferences["maxFPS"]=120;
        apply_frame_policy();record_runtime_health("startup");
        sim=std::make_unique<Simulation>(catalog.get());sim->systems_step=update_systems;
        sim->difficulty=text(preferences,"aiDifficulty","normal");if(!catalog->weapons["difficulties"].contains(sim->difficulty))sim->difficulty="normal";for(auto key:{"infiniteFuel","infiniteElectricity","indestructible","neverOverheat"})sim->settings[key]=flag(preferences,key);
        for(const auto& side:{std::pair<const char*,const char*>{"friendly","friendlyAiDifficulty"},{"enemy","enemyAiDifficulty"}}){auto level=text(preferences,side.second,sim->difficulty);if(!catalog->weapons["difficulties"].contains(level))level=sim->difficulty;set_ai_difficulty(*sim,side.first,level);}
        editor=std::make_unique<BlueprintEditor>(catalog.get());editor->set_blueprint(pristine_design_blueprint(*catalog,catalog->presets.at(0)));
        sim->start_flight(editor->blueprint,false);sim->paused=true;
        auto types=developer_types();Json type=types.is_array()?types.at(0):Json{{"id","engine"}};
        developer_project=make_part_project(type);designer=std::make_unique<PartProjectEditor>(developer_project);
        if(FileAccess::file_exists("user://developer_draft.json")){try{designer->set_project(import_part_package(load_resource_json("user://developer_draft.json")));set_meta("designer_saved_draft",true);}catch(const std::exception& e){message=gs(e.what());}}
        lab_parameters=Json{{"materialId","M-02"},{"thicknessMm",10.0},{"massKg",100.0},{"speedMS",100.0},{"widthM",.6},{"heightM",.6},{"kind","block"},{"restitution",.2},{"mode","impact"},{"durationS",1.0},{"laserId","small"},{"distanceKm",1.0},{"continuousLaser",true},{"fireMode","continuous"}};
        probe_phase("load-textures");
        prepare_planet_fields();
        probe_event("resource_end",{{"resource","planet_textures"},{"layers",planet_texture_levels.size()},{"residentBytes",planet_texture_resident_bytes}});
        file_dialog=memnew(FileDialog);file_dialog->set_access(FileDialog::ACCESS_FILESYSTEM);file_dialog->set_use_native_dialog(true);add_child(file_dialog);file_dialog->connect("file_selected",callable_mp(this,&MoonFlightApp::path_selected));
        file_dialog->connect("dir_selected",callable_mp(this,&MoonFlightApp::path_selected));
        auto args=OS::get_singleton()->get_cmdline_user_args();for(int i=0;i<args.size();++i){if(args[i]=="--benchmark-seconds"&&i+1<args.size())benchmark_seconds=args[++i].to_float();else if(args[i]=="--benchmark-redraw")benchmark_redraw=true;else if(args[i]=="--frame-limit"&&i+1<args.size())diagnostic_frame_limit=std::clamp(int(args[++i].to_int()),15,240);}benchmark_redraw=benchmark_redraw&&benchmark_seconds>0;
        for(int i=0;i+1<args.size();++i)if(args[i]=="--capture-ui")set_meta("capture_ui_path",args[++i]);
        // Verification capture: hide the HUD so an automated screenshot records the
        // celestial canvas itself instead of the flight panels stacked over it.
        for(const auto& arg:args)if(arg=="--clear-screen")set_meta("cinematic_clear_screen",true);
        rebuild();set_process(true);set_process_unhandled_input(true);set_process_input(true);
        for(int i=0;i+1<args.size();++i)if(args[i]=="--page"){if(args[i+1]=="flight")started=true;navigate(args[i+1]);break;}
        for(int i=0;i+1<args.size();++i)if(args[i]=="--action"){action(args[++i]);}
        for(int i=0;i<args.size();++i)if(args[i]=="--self-test")self_test();
        if(benchmark_seconds>0){started=true;if(page=="flight"&&!benchmark_redraw&&!has_meta("private_fleet_request"))sim->paused=false;rebuild();}
        set_meta("runtime_initialization_succeeded",true);
        if(!startup_loading)announce_runtime_ready();
    }catch(const std::exception& e){probe_event("startup_exception",{{"message",e.what()}});UtilityFunctions::printerr("MoonFlight startup: ",gs(e.what()));label(this,gs("启动失败：")+gs(e.what()),20);}
}
void MoonFlightApp::_process(double dt){
    if(startup_loading){process_startup_loading();return;}
    if(!sim)return;
    finish_planet_load();
    if(page=="flight"&&bool(get_meta("cinematic_clear_screen",false))&&screen)for(int i=0;i<screen->get_child_count();++i)if(auto* child=Object::cast_to<Control>(screen->get_child(i)))if(child!=canvas)child->hide();
    const bool profile_process=flag(sim->settings,"profileCombatSystems")||debug_overlay_visible(*this);const uint64_t process_started=profile_process?Time::get_singleton()->get_ticks_usec():0;uint64_t phase_started=process_started;auto process_phase=[&](const char* name){if(profile_process){auto at=Time::get_singleton()->get_ticks_usec();process_phase_profile[name]=double(at-phase_started)/1000.;phase_started=at;}};
    // Embedded dialogs can emit a focus-out without the native app losing
    // focus. Use the root Window as the authority for foreground frame pacing.
    if(auto* native_window=get_window()){bool focused=native_window->has_focus();if(focused!=window_focused){window_focused=focused;apply_frame_policy();}}
    try{
        probe_phase("process-begin");peak_frame_ms=std::max(peak_frame_ms,dt*1000.);
        ++process_count;double clipped=std::clamp(dt,0.,.25);uint64_t now=Time::get_singleton()->get_ticks_usec();if(!has_meta("measurement_started_us"))set_meta("measurement_started_us",int64_t(now));run_elapsed=(now-uint64_t(int64_t(get_meta("measurement_started_us"))))/1e6;double warmup=benchmark_seconds>0?3.:0.;if(has_meta("measurement_previous_us")&&run_elapsed>=warmup){double frame_ms=(now-uint64_t(int64_t(get_meta("measurement_previous_us"))))/1000.;if(frame_ms>0)frame_times.push_back(frame_ms);}set_meta("measurement_previous_us",int64_t(now));if(frame_times.size()>40000)frame_times.pop_front();if(benchmark_seconds>0&&run_elapsed>=3.&&!has_meta("benchmark_measurement_sim_time"))set_meta("benchmark_measurement_sim_time",sim->time);
        if(benchmark_seconds>0&&run_elapsed>=3.&&has_meta("combat_benchmark_case")&&!has_meta("combat_measurement_restarted")){
            const auto setup_started=Time::get_singleton()->get_ticks_usec();
            restart_combat_measurement(*this);
            const auto ready=Time::get_singleton()->get_ticks_usec();
            set_meta("combat_fixture_reset_ms",double(ready-setup_started)/1000.);
            set_meta("combat_start_draws",number(canvas_draw_counts,"flight"));
            set_meta("combat_measurement_restarted",true);set_meta("benchmark_measurement_sim_time",sim->time);
            // Start the combat clock only after scene construction has finished.
            // Keep every subsequent firing, contact and rendering stall in it.
            set_meta("measurement_started_us",int64_t(ready)-3000000);set_meta("measurement_previous_us",int64_t(ready));
            set_meta("combat_reset_clock_us",int64_t(ready));frame_times.clear();run_elapsed=3.;
            if(canvas)canvas->queue_redraw();return;
        }
        if(has_meta("combat_reset_clock_us")){
            clipped=std::clamp(double(now-uint64_t(int64_t(get_meta("combat_reset_clock_us"))))/1e6,0.,.25);
            remove_meta("combat_reset_clock_us");
        }
        if(resize_pending){resize_timer+=clipped;if(resize_timer>=.15){resize_pending=false;resize_timer=0;if(get_size()!=layout_size){if(page=="designer")if(auto* line=Object::cast_to<LineEdit>(get_viewport()->gui_get_focus_owner()))line->emit_signal("text_submitted",line->get_text());if(page=="assembly"&&has_meta("assembly_name_input"))if(auto* name=Object::cast_to<LineEdit>(get_meta("assembly_name_input").get_validated_object()))assembly_name_changed(name->get_text());rebuild();}}}
        if(page=="designer"&&bool(get_meta("designer_initialized",false))&&bool(get_meta("designer_pending_draft",false))&&!designer_pointer_active(this)&&designer&&!designer->editing()){auto last=uint64_t(int64_t(get_meta("designer_last_draft_save_usec",int64_t(0))));if(now-last>=1000000){set_meta("designer_last_draft_save_usec",int64_t(now));save_resource_json("user://developer_draft.json",designer->project);set_meta("designer_pending_draft",false);set_meta("designer_saved_draft",true);}}
        process_phase("housekeepingMs");health_timer+=clipped;if(health_timer>=1){health_timer=0;record_runtime_health("running");}
        process_phase("healthFlushMs");tick_private_fleet_input(*this);tick_fragment_performance_fixture(*this);if(page=="flight"){update_kkv_controls(*this,clipped);update_flight_coast_warp();if(!sim->paused&&sim->controlled_kkv_id.empty()&&!sim->player_controls_locked()){bool up=false,down=false;for(const auto k:flight_keys){if(key_matches_binding(preferences,"throttle_up",Key(k)))up=true;if(key_matches_binding(preferences,"throttle_down",Key(k)))down=true;}double delta=(up?1.:0.)-(down?1.:0.);if(delta!=0.){
            sim->throttle=std::clamp(sim->throttle+delta*clipped*.5,0.,1.);
            if(proxy_pilot_available())pilot_throttle=sim->throttle;
        }}process_phase("flightControlsMs");probe_phase("physics");auto begin=Time::get_singleton()->get_ticks_usec();
            auto* display=canvas&&canvas->render_target?canvas->render_target:canvas;
            FlightOpticalFrame* exposure=nullptr;
            if(display&&!map_view&&!sim->paused&&sim->player()){
                exposure=&display->optical_frame;const auto size=display->get_size();
                exposure->begin(*sim,controlled_vehicle_state(this),camera,{size.x,size.y},ship_scale,double(begin)/1e6);
                exposure->show_contacts=flag(preferences,"showEffects",true);
                if(!exposure->show_contacts)exposure->lights.clear();
            }
            FlightOpticalSubscription collect(sim.get(),exposure,true);
            sim->tick(clipped);last_physics_ms=(Time::get_singleton()->get_ticks_usec()-begin)/1000.;
            if(!sim->paused){
                const double anim_prev=double(get_meta("celestial_anim_time",0.0));
                // Calm, near-realistic atmospheric & solar motion at 1x real time (~0.08x base),
                // smoothly accelerating logarithmically with time-warp so clouds, jets, and
                // solar convection stay graceful from 1x up to 1,000,000x.
                const double anim_rate=0.08+0.14*std::log1p(std::max(0.0,sim->actual_warp-1.0));
                set_meta("celestial_anim_time",std::fmod(anim_prev+clipped*anim_rate,86400.0));
            }
            // Hit screen shake (presentation-only damped viewport offset; zeroed on pause/map).
            if(map_view||sim->paused||!sim->player()){
                hit_shake_energy=0.;hit_shake_offset=Vector2();
                if(sim&&sim->events.is_array()){
                    hit_shake_event_count=sim->events.size();
                    hit_shake_last_event_t=sim->time;
                }
            }else{
                if(sim->time<hit_shake_last_event_t-1e-6||sim->events.size()<hit_shake_event_count){
                    hit_shake_event_count=sim->events.size();
                    hit_shake_last_event_t=sim->time;
                    hit_shake_energy=0.;
                }
                const auto* own=sim->player();
                const Vec2d own_pos{own->state.x,own->state.y};
                if(sim->events.is_array()){
                    for(auto it=sim->events.rbegin();it!=sim->events.rend();++it){
                        const auto& ev=*it;
                        const double et=number(ev,"time",-1e12);
                        if(et<=hit_shake_last_event_t)break;
                        const auto type=text(ev,"type");
                        if(type=="kinetic-contact"&&text(ev,"shipId")==own->id){
                            const double dep=number(ev,"depositedEnergyJ",number(ev,"energyJ",0.));
                            const double impulse=std::clamp(2.2+2.4*std::log1p(dep/8e3),2.,20.);
                            hit_shake_energy=std::min(24.,std::hypot(hit_shake_energy,impulse));
                        }else if(type=="part-breakup"&&text(ev,"shipId")==own->id){
                            const double e=number(ev,"energyJ",1e5);
                            const double impulse=std::clamp(5.5+2.0*std::log1p(e/2e4),5.,18.);
                            hit_shake_energy=std::min(24.,std::hypot(hit_shake_energy,impulse));
                        }else if((type=="fragment-burst"||type=="nuclear-burst")&&ev.contains("position")){
                            const auto& pos=ev.at("position");
                            const double dist=std::hypot(number(pos,"x")-own_pos.x,number(pos,"y")-own_pos.y);
                            const double reach=type=="nuclear-burst"?25.:2.5;
                            if(dist<reach){
                                const double falloff=1.-dist/reach;
                                const double impulse=(type=="nuclear-burst"?16.:9.)*falloff*falloff;
                                hit_shake_energy=std::min(24.,std::hypot(hit_shake_energy,impulse));
                            }
                        }
                    }
                    hit_shake_event_count=sim->events.size();
                    hit_shake_last_event_t=sim->time;
                }
                hit_shake_energy*=std::exp(-clipped*7.5);
                if(hit_shake_energy<.08){hit_shake_energy=0.;hit_shake_offset=Vector2();}
                else{
                    hit_shake_clock+=clipped;
                    const float amp=float(hit_shake_energy);
                    hit_shake_offset=Vector2(
                        amp*float(std::sin(hit_shake_clock*78.3)+0.45*std::cos(hit_shake_clock*131.7))/1.45f,
                        amp*float(std::cos(hit_shake_clock*91.1)+0.45*std::sin(hit_shake_clock*157.3))/1.45f
                    );
                }
            }
        }
        process_phase("physicsMs");if(benchmark_seconds>0&&has_meta("combat_measurement_restarted")&&combat_frame_samples.size()<40000){
            CombatFrameSample sample{};sample.frame_ms=frame_times.empty()?0:frame_times.back();sample.physics_ms=last_physics_ms;sample.draw_ms=last_draw_ms;sample.simulation_delta=sim->time-double(get_meta("combat_previous_simulation_time",0.));sample.simulation_time=sim->time;sample.ships=sim->ships.size();sample.projectiles=sim->projectiles.size();sample.debris=sim->debris.size();sample.beams=sim->beams.size();sample.limited=sim->physics_limited;const auto& original_fleet=sim->settings["combatBenchmark"]["engagementWindows"];sample.original_ships_alive=size_t(number(original_fleet,"originalShipsAlive"));sample.original_ships_armed=size_t(number(original_fleet,"originalShipsArmed"));
            auto physics=sim->settings.find("lastPerformanceMs"),systems=sim->settings.find("lastSystemsPerformanceMs");size_t index=0;
            for(auto name:{"scheduling","integration","systems","collision","separation","statistics","total"})sample.simulation_ms[index++]=physics!=sim->settings.end()?number(*physics,name):0;
            index=0;for(auto name:{"communication","sensors","ai","weapons","projectiles"})sample.systems_ms[index++]=systems!=sim->settings.end()?number(*systems,name):0;
            const auto& teams=sim->settings["combatBenchmark"]["teams"];index=0;
            for(auto name:{"gunShots","kkvLaunches","laserHitSamples","kineticHits","projectileIntercepts","payloadBursts","nuclearPartHits"}){for(auto side:{"friendly","enemy"})if(teams.contains(side))sample.combat_totals[index]+=number(teams[side],name);++index;}
            sample.measured_wall_s=run_elapsed-3.;sample.warp=sim->warp;sample.paused=sim->paused;sample.focused=window_focused;sample.frame_limit=Engine::get_singleton()->get_max_fps();sample.pixels_per_m=ship_scale;sample.pan_x=camera.x;sample.pan_y=camera.y;
            sample.consumed_wheel=int64_t(get_meta("flight_zoom_input_events",int64_t(0)));sample.consumed_pan=int64_t(get_meta("flight_pan_input_events",int64_t(0)));sample.issued_inputs=int64_t(get_meta("private_fleet_input_index",int64_t(0)));
            index=0;for(const auto* side:{"friendly","enemy"}){const auto alive=original_fleet.find("aliveBySide"),armed=original_fleet.find("armedBySide");sample.side_alive[index]=alive==original_fleet.end()?0:size_t(number(*alive,side));sample.side_armed[index]=armed==original_fleet.end()?0:size_t(number(*armed,side));size_t event_index=0;for(const auto* key:{"gunShots","kkvLaunches","laserEmissionSamples","laserElectricalJ","laserAbsorbedJ","kineticHits","kkvImpacts","payloadBursts","nuclearBursts"})sample.side_events[index][event_index++]=teams.contains(side)?number(teams[side],key):0;++index;}
            if(auto* rendered=canvas&&canvas->render_target?canvas->render_target:canvas){index=0;for(const auto* key:{"visibleShips","drawnParts","visiblePhysicalFragments","visibleKkvBodies","projectilePoints"})sample.previous_visible[index++]=number(rendered->effect_counts,key);}
            combat_frame_samples.push_back(sample);set_meta("combat_previous_simulation_time",sim->time);
        }
        advance_flight_zoom(clipped);
        process_phase("benchmarkTraceMs");if(page=="flight")update_contact_menu();
        if(page=="lab")update_laboratory(clipped);
        process_phase("contactAndLabMs");update_armor_audio(this,clipped);
        update_radar_audio(this,clipped);
        tick_lab_audio_probe(this,clipped);
        process_phase("audioMs");probe_phase("ui-update");ui_timer+=clipped;if(ui_timer>.10f){ui_timer=0;auto ui_started=profile_process?Time::get_singleton()->get_ticks_usec():0;if(page=="flight"){update_telemetry();if(bool(get_meta("cinematic_clear_screen",false))&&screen)for(int i=0;i<screen->get_child_count();++i)if(auto* child=Object::cast_to<Control>(screen->get_child(i)))if(child!=canvas)child->hide();for(auto key:{"sensor_radar_canvas","sensor_infrared_canvas"})if(has_meta(key)){Object* object=get_meta(key);if(auto* scope=Object::cast_to<MoonFlightCanvas>(object))scope->queue_redraw();}}else if(page=="assembly"){refresh_assembly_preview();update_blueprint_warnings(*this);}if(profile_process)last_telemetry_update_ms=(Time::get_singleton()->get_ticks_usec()-ui_started)/1000.;auto charts_started=profile_process?Time::get_singleton()->get_ticks_usec():0;if(page=="flight"||page=="assembly")update_demand_charts();if(profile_process)last_demand_charts_ms=(Time::get_singleton()->get_ticks_usec()-charts_started)/1000.;}
        process_phase("telemetryAndChartsMs");preview_redraw_timer+=clipped;
        if(canvas){
            bool redraw=page=="flight"||(page=="lab"&&lab_running);
            if(page=="designer"&&canvas->context=="designer_animation"&&bool(get_meta("designer_playing",true))&&preview_redraw_timer>=1./30.){redraw=true;preview_redraw_timer=0;if(screen&&designer&&designer->project["effects"].contains("plume")){if(auto* scrub=Object::cast_to<HSlider>(screen->find_child("DevPlumeScrub",true,false)))scrub->set_value_no_signal(std::fmod(double(get_meta("designer_preview_time",0.)),number(designer->project["effects"]["plume"],"loopSeconds",2)));}}
            // CanvasItem keeps its submitted drawing while the simulation is
            // frozen. A paused ship view changes on input, not on the presence
            // of debris anywhere in the solar system. Camera controls and
            // selections explicitly request redraws. A new canvas is dirty.
            const bool frozen=page=="flight"&&!map_view&&sim->paused;
            if(frozen){
                auto* display=canvas->render_target?canvas->render_target:canvas;
                auto& exposure=display->optical_frame;
                // Finish real-time shutter trails, including one final clean frame.
                if(exposure.needs_draw()&&sim->player()){
                    const auto size=display->get_size();
                    exposure.begin(*sim,controlled_vehicle_state(this),camera,{size.x,size.y},ship_scale,double(now)/1e6);
                }
                redraw=!canvas->has_meta("paused_flight_time")||
                    double(canvas->get_meta("paused_flight_time"))!=sim->time||
                    exposure.needs_draw()||flight_zoom_motion.active();
                if(redraw)canvas->set_meta("paused_flight_time",sim->time);
            }else if(canvas->has_meta("paused_flight_time")){
                canvas->remove_meta("paused_flight_time");
                if(has_meta("flight_visual_stamp"))remove_meta("flight_visual_stamp");
            }
            if(!frozen&&page=="flight"&&!map_view&&!sim->engine_latched&&sim->projectiles.empty()&&sim->beams.empty()&&sim->debris.empty()){
                bool jets=false;if(auto* player=sim->player())for(auto& s:sim->ships){double x=((s.state.x-player->state.x)*1000-camera.x)*ship_scale,y=-((s.state.y-player->state.y)*1000-camera.y)*ship_scale,radius=number(s.stats,"radius",10)*ship_scale;if(std::abs(x)<=get_size().x*.5+radius&&std::abs(y)<=get_size().y*.5+radius&&!s.runtime.value("lastRcsJets",Json::array()).empty())jets=true;}
                const auto* display=canvas->render_target?canvas->render_target:canvas;
                jets=jets||display->optical_frame.needs_draw();
                if(!jets&&!sim->paused&&flag(preferences,"showEffects",true))for(const auto& ship:sim->ships)for(const auto& part:ship.parts)if(!flag(part,"destroyed")&&((number(part,"leakKgS")>0&&number(part,"fuelKg")>0)||(number(part,"pressureLeakKPaS")>0&&number(part,"pressureKPa")>0)||flag(part,"thermalRunaway")||(part.contains("cppLastImpactS")&&sim->time-number(part,"cppLastImpactS")<1.8)||(part.contains("cppPulseTimeS")&&sim->time-number(part,"cppPulseTimeS")<.5)))jets=true;
                if(!jets){auto stamp=int64_t(flight_visual_stamp(*this));redraw=!has_meta("flight_visual_stamp")||int64_t(get_meta("flight_visual_stamp"))!=stamp;set_meta("flight_visual_stamp",stamp);}
            }
            if(redraw||benchmark_redraw)canvas->queue_redraw();
        }
        if(page=="flight"&&has_meta("navball_canvas")){Object* object=get_meta("navball_canvas");if(auto* nav=Object::cast_to<MoonFlightCanvas>(object))nav->queue_redraw();}
        process_phase("redrawSchedulingMs");tick_blueprint_performance_fixture(*this);tick_flight_performance_fixture(*this);
        tick_designer_interaction_test(this);
        tick_radar_scope_fixture(*this);
        process_phase("fixtureHooksMs");if(profile_process){last_process_ms=(Time::get_singleton()->get_ticks_usec()-process_started)/1000.;last_nonphysics_ms=std::max(0.,last_process_ms-(page=="flight"?last_physics_ms:0.));}
        if(!has_meta("f3_capture_draw_after"))update_debug_overlay(*this,dt);
        if(has_meta("capture_ui_path")&&process_count>=24&&sim->time>=double(get_meta("capture_ui_after_simulation_seconds",0.))&&(!debug_overlay_visible(*this)||(run_elapsed>=2.2&&double(now)/1e6-debug_overlay->shown_at>=2.2)))capture_ui_frame();
        if(benchmark_seconds>0&&run_elapsed>=benchmark_seconds+3.){write_diagnostics();get_tree()->quit();}
        probe_phase("process-end");
    }catch(const std::exception& e){probe_event("process_exception",{{"message",e.what()}});sim->paused=true;show_message(tr_text("操作失败：")+tr_text(e.what()));}
}
void MoonFlightApp::apply_frame_policy(){
    int requested=std::clamp(int(number(preferences,"maxFPS",120)),60,240);
    int limit=page=="flight"?requested:std::min(requested,60);
    // Explicit flight or repeated-draw diagnostics may disable frame pacing.
    if(benchmark_seconds>0&&(page=="flight"||benchmark_redraw))limit=0;
    if(diagnostic_frame_limit>0)limit=limit?std::min(limit,diagnostic_frame_limit):diagnostic_frame_limit;
    if(!window_focused&&!benchmark_redraw&&benchmark_seconds<=0)limit=limit?std::min(limit,15):15;
    Engine::get_singleton()->set_max_fps(limit);
}
void MoonFlightApp::record_runtime_health(String stage){
    try{
        Json health{{"version",APP_VERSION},{"stage",utf8(stage)},{"page",utf8(page)},{"ticksUsec",Time::get_singleton()->get_ticks_usec()},{"processFrames",process_count},{"rebuildCount",rebuild_count},{"canvasDrawCounts",canvas_draw_counts},{"frameRateLimit",Engine::get_singleton()->get_max_fps()},{"displayServer",utf8(DisplayServer::get_singleton()->get_name())},{"engineTrackedMemoryBytes",OS::get_singleton()->get_static_memory_usage()},{"peakFrameMsSinceHeartbeat",peak_frame_ms},{"lastPhysicsMs",last_physics_ms},{"lastDrawPreparationMs",last_draw_ms},{"renderPreDrawCount",render_pre_draw_count},{"renderPostDrawCount",render_post_draw_count},{"lastRenderSignalIntervalMs",last_render_signal_ms}};
        if(has_meta("effects_stats"))health["effects"]=Json::parse(utf8(String(get_meta("effects_stats"))));health["canvasDrawPreparation"]=canvas_draw_timings;health["sceneNodeCount"]=get_tree()->get_node_count();
        if(sim&&flag(sim->settings,"profileCombatSystems"))health["appCpuProfile"]={{"processMs",last_process_ms},{"nonPhysicsMs",last_nonphysics_ms},{"lastTelemetryUpdateMs",last_telemetry_update_ms},{"lastDemandChartsMs",last_demand_charts_ms}};if(sim&&flag(sim->settings,"profileCombatSystems"))health["appCpuProfile"]["phases"]=process_phase_profile;
        if(auto* renderer=RenderingServer::get_singleton())health["renderSubmission"]={{"drawCalls",renderer->get_rendering_info(RenderingServer::RENDERING_INFO_TOTAL_DRAW_CALLS_IN_FRAME)},{"primitives",renderer->get_rendering_info(RenderingServer::RENDERING_INFO_TOTAL_PRIMITIVES_IN_FRAME)},{"objects",renderer->get_rendering_info(RenderingServer::RENDERING_INFO_TOTAL_OBJECTS_IN_FRAME)}};
        if(catalog)health["data"]={{"parts",catalog->parts.size()},{"materials",catalog->materials.size()}};
        if(sim)health["simulation"]={{"ships",sim->ships.size()},{"projectiles",sim->projectiles.size()},{"debris",sim->debris.size()},{"paused",sim->paused}};
        if(sim&&sim->settings.contains("combatBenchmark")){
            const auto& combat=sim->settings["combatBenchmark"];auto& counters=health["combatBenchmark"];
            for(auto field:{"caseId","teams","weapons","entityPeaks","weaponActiveSimulationSeconds"})if(combat.contains(field))counters[field]=combat[field];
            counters["simulationSeconds"]=sim->time;health["simulation"]["time"]=sim->time;health["simulation"]["physicsLimited"]=sim->physics_limited;health["simulationMetrics"]=sim->settings.value("lastPerformanceMs",Json::object());health["systemsMetrics"]=sim->settings.value("lastSystemsPerformanceMs",Json::object());
        }
        if(editor)health["assemblyParts"]=editor->blueprint["parts"].size();
        if(designer)health["developerShapes"]=designer->project["shapes"].size();
        probe_phase("diagnostic-flush");if(runtime_probe&&runtime_probe->enabled())runtime_probe->heartbeat(health);else save_resource_json("user://runtime_health.json",health);probe_phase("diagnostic-end");
        peak_frame_ms=0;
    }catch(...){/* Diagnostics must never prevent closing the game. */}
}
void MoonFlightApp::_notification(int what){
    if(what==NOTIFICATION_WM_WINDOW_FOCUS_OUT||what==NOTIFICATION_APPLICATION_FOCUS_OUT||what==NOTIFICATION_WM_CLOSE_REQUEST){flight_zoom_motion.cancel();cancel_flight_pan(*this);}
    if((what==NOTIFICATION_WM_WINDOW_FOCUS_OUT||what==NOTIFICATION_APPLICATION_FOCUS_OUT||what==NOTIFICATION_WM_CLOSE_REQUEST)&&bool(get_meta("frame_node_drag",false))){set_meta("frame_node_drag",false);if(editor)editor->end_edit(true);}
    if(what==NOTIFICATION_WM_WINDOW_FOCUS_OUT||what==NOTIFICATION_APPLICATION_FOCUS_OUT){clear_celestial_hover(this);stop_decal_gestures(this);}
    if(what==NOTIFICATION_WM_WINDOW_FOCUS_OUT||what==NOTIFICATION_APPLICATION_FOCUS_OUT){bool active=designer_pointer_active(this);designer_cancel_pointer(this);if(active&&page=="designer"){if(canvas)canvas->queue_redraw();call_deferred("rebuild");}}
    if(what==NOTIFICATION_WM_WINDOW_FOCUS_OUT||what==NOTIFICATION_APPLICATION_FOCUS_OUT){window_focused=false;set_meta("assembly_box_select",false);set_meta("assembly_split_drag",false);if(editor&&editor->placement_dragging())editor->end_placement_drag(true);dragging=pan_drag=assembly_move_started=false;if(page=="assembly"&&canvas)canvas->queue_redraw();assembly_palette_type=String();if(has_meta("assembly_drag_canvas"))if(auto* c=Object::cast_to<Control>(get_meta("assembly_drag_canvas").get_validated_object()))c->queue_redraw();apply_frame_policy();if(sim){release_proxy_input();flight_keys.clear();update_flight_keys();}}
    if(what==NOTIFICATION_WM_WINDOW_FOCUS_IN||what==NOTIFICATION_APPLICATION_FOCUS_IN){window_focused=true;apply_frame_policy();}
    if(what==NOTIFICATION_WM_CLOSE_REQUEST){stop_decal_gestures(this);if(page=="designer")designer_cancel_pointer(this);flush_designer_color_inputs(this);finish_live_inputs(screen);end_live_model_edit(this);if(page=="designer")if(auto* line=Object::cast_to<LineEdit>(get_viewport()->gui_get_focus_owner()))line->emit_signal("text_submitted",line->get_text());record_runtime_health("close-request");save_preferences();if(designer&&bool(get_meta("designer_initialized",false))){try{save_resource_json("user://developer_draft.json",designer->project);}catch(...){}}get_tree()->quit();}
    if(what==NOTIFICATION_RESIZED&&screen&&!refreshing){resize_pending=true;resize_timer=0;}
}
void MoonFlightApp::show_message(String text){message=text;if(status_label&&page!="assembly")status_label->set_text(text);if(page=="assembly"){const bool error=text.contains(gs("失败"))||text.contains(gs("错误"))||text.contains(gs("无效"))||text.contains(gs("未应用"));update_blueprint_warnings(*this);set_meta("assembly_action_error",error?text:String());update_blueprint_warnings(*this);}if(page=="designer"){if(auto* notice=Object::cast_to<Label>(get_meta("designer_footer_status").get_validated_object()))if(screen&&screen->is_ancestor_of(notice))notice->set_text(text);}if(page=="settings"){set_meta("settings_feedback",text);if(has_meta("settings_feedback_label")){auto* notice=Object::cast_to<Label>(get_meta("settings_feedback_label").get_validated_object());if(notice&&screen&&screen->is_ancestor_of(notice))notice->set_text(text);}}if(page=="flight"&&screen){if(auto* toast=Object::cast_to<Label>(screen->find_child("FlightToast",true,false))){toast->set_text(text);toast->set_visible(!bool(get_meta("cinematic_clear_screen",false))&&!text.is_empty());set_meta("flight_toast_until",Time::get_singleton()->get_ticks_msec()+6000);}}}
void MoonFlightApp::navigate(String destination){
    flight_zoom_motion.cancel();
    if(destination!="flight")cancel_flight_pan(*this);
    if(bool(get_meta("frame_node_drag",false))){set_meta("frame_node_drag",false);if(editor)editor->end_edit(true);}
    if(page=="designer"&&destination!="designer")designer_cancel_pointer(this);
    flush_designer_color_inputs(this);finish_live_inputs(screen);end_live_model_edit(this);
    if(page=="designer"&&destination!="designer")designer_cancel_pointer(this);
    if(page=="assembly"&&destination!="assembly")close_decal_mode(this);
    if(page=="assembly"&&destination!="assembly"&&has_meta("assembly_name_input"))if(auto* name=Object::cast_to<LineEdit>(get_meta("assembly_name_input",Variant()).get_validated_object()))assembly_name_changed(name->get_text());
    if(destination=="assembly"&&page!="assembly")set_meta("assembly_fit_pending",true);
    if(destination!="flight")set_meta("flight_contact_key",String());
    if(page=="designer"&&destination!="designer")if(auto* line=Object::cast_to<LineEdit>(get_viewport()->gui_get_focus_owner()))line->emit_signal("text_submitted",line->get_text());
    if(page=="designer"&&destination!="designer"&&designer&&bool(get_meta("designer_pending_draft",false))&&bool(get_meta("designer_initialized",false))){save_resource_json("user://developer_draft.json",designer->project);set_meta("designer_pending_draft",false);set_meta("designer_saved_draft",true);}
    if(destination=="help")set_meta("help_origin",page);if(destination=="lab"&&page!="materials")set_meta("lab_origin",page);
    if(destination=="settings"&&page!="settings"){if(page!="help"&&page!="lab"&&page!="slots"&&page!="savegames")set_meta("settings_origin",page);if(page!="help"&&page!="lab"&&page!="slots"&&page!="savegames"){if(has_meta("settings_draft_json"))remove_meta("settings_draft_json");set_meta("settings_tab",String("basic"));}}
    if(sim){if(page=="flight"&&destination!="flight"){bool prior=sim->paused;sim->paused=true;update_flight_coast_warp();sim->paused=prior;sync_scene();paused_before_menu=prior;release_proxy_input();flight_keys.clear();update_flight_keys();sim->paused=true;sim->input_turn=sim->input_axial=sim->input_lateral=0;}
    if(destination=="flight"){if(!started){sim->systems_step=update_systems;sim->start_flight(editor->blueprint,false);reset_radar_scope_state(this);started=true;paused_before_menu=false;}sim->paused=paused_before_menu;}}
    if(page=="lab"&&destination!="lab"){lab_running=false;cancel_laboratory();}
    probe_event("navigate",{{"from",utf8(page)},{"to",utf8(destination)}});page=destination;dragging=pan_drag=false;record_runtime_health("navigate");rebuild();
}
void MoonFlightApp::rebuild(){
    // The old controls may be freed before their button_up signal arrives.
    if(pilot_slider_held||pilot_button_burn||(sim&&!sim->pilot_attitude.empty()))release_proxy_input();
    if(bool(get_meta("frame_node_drag",false))){set_meta("frame_node_drag",false);if(editor)editor->end_edit(true);}
    if(!catalog||refreshing)return;designer_cancel_pointer(this);flush_designer_color_inputs(this);finish_live_inputs(screen);end_live_model_edit(this);refreshing=true;
    celestial_pointer_valid=false;
    if(editor&&editor->placement_dragging())editor->end_placement_drag(true);
    set_meta("flight_contact_key",String());
    // A rebuild replaces the canvas that owns any pointer gesture. Without this the
    // stale press state kept dragging a selected part on plain pointer movement.
    designer_cancel_pointer(this);
    if(has_meta("designer_refresh_queued"))remove_meta("designer_refresh_queued");
    dragging=false;pan_drag=false;assembly_move_started=false;assembly_palette_type=String();
    for(const char* key:{"designer_dragging","designer_drag_moved","designer_mount_drag","designer_pivot_drag","designer_vertex_drag","designer_resizing","designer_part_preview_drag","designer_material_preview_drag","designer_rig_preview_drag","designer_knife","designer_creating","assembly_selection_dirty","assembly_box_select","assembly_split_drag"})if(has_meta(key))remove_meta(key);
    const bool sky_menu=page=="menu"||page=="start"||page=="create";
    if(!sky_menu && has_meta("home_active"))remove_meta("home_active");
    ++rebuild_count;probe_phase("rebuild");probe_event("rebuild_begin",{{"page",utf8(page)},{"count",rebuild_count}});apply_frame_policy();record_runtime_health("rebuild-begin");
    // Switching between the sky menus swaps just the list. Keep the live
    // backdrop, title and footer on the same canvas for the whole transition.
    const bool keep_sky=sky_menu && screen && has_meta("home_active") && layout_size==get_size()
        && screen->has_node("HomeActions") && status_label;
    if(!keep_sky){
        // Every Object metadata entry belongs to the outgoing UI tree. State metadata
        // (numbers, strings and JSON) survives; obsolete controls must not.
        for(const auto& key:get_meta_list())if(get_meta(key).get_type()==Variant::OBJECT)remove_meta(key);
        if(screen){remove_child(screen);screen->queue_free();}if(has_meta("flight_visual_stamp"))remove_meta("flight_visual_stamp");
        canvas=nullptr;hud=nullptr;drawer=nullptr;telemetry=nullptr;status_label=nullptr;selection_label=nullptr;runtime_label=nullptr;flight_detail=nullptr;json_editor=nullptr;lab_output=nullptr;
        part_picker=preset_picker=target_picker=material_picker=language_picker=nullptr;property_x=property_y=property_angle=property_width=property_height=nullptr;
        screen=memnew(Control);add_child(screen);screen->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);
    }
    // A page that throws must not leave the app half built with refreshing stuck
    // true: rebuild() would then return early for every later click, so buttons
    // (for example "创建零件") would look dead until the process restarted.
    if(lunar_palette::second_sun() && (page=="lab" || page=="materials" || page=="help" || page=="custom_campaign")){
        auto* paper=memnew(Panel);
        screen->add_child(paper);
        paper->add_theme_stylebox_override("panel",box(Color::html(lunar_palette::background),Color::html(lunar_palette::background),0));
        paper->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
        paper->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);
    }
    bool page_failed=false;
    try{
        if(page=="menu")build_menu();else if(page=="start"||page=="create")build_start();else if(page=="custom_campaign")build_custom_campaign(*this);else if(page=="slots")build_lunar_slot_screen(*this,true);else if(page=="savegames")build_savegames();else if(page=="blueprints")build_blueprints();else if(page=="flight")build_flight();else if(page=="assembly")build_assembly();else if(page=="lab")build_laboratory_workspace();else if(page=="designer")build_designer_workspace();else if(page=="materials")build_materials();else if(page=="settings")build_settings();else build_help();
    }catch(const std::exception& error){page_failed=true;message=String("页面构建失败：")+String(error.what());}
    if(keep_sky)status_label->set_text(message);
    else status_label=label(screen,message,12);
    place(status_label,{20,get_size().y-25},{get_size().x-40,23});status_label->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    if(sky_menu){
        status_label->set_clip_text(true);
        status_label->set_size({get_size().x*.54f,23});
        status_label->add_theme_color_override("font_color",Color::html("#143452"));
    }
    // The slot and blueprint dialogs float above the night sky. Their status
    // line is outside the paper panel and needs light text in either style.
    if(lunar_palette::second_sun() && (page=="blueprints" || page=="slots" || page=="savegames")){
        status_label->add_theme_color_override("font_color",Color::html("#f0f0e8"));
        status_label->add_theme_color_override("font_outline_color",Color::html("#0b3041"));
        status_label->add_theme_constant_override("outline_size",3);
    }
    if(page=="settings"||page=="flight")status_label->hide();
    // The developer page draws its own footer status line at this exact spot; the
    // shared status label would overprint it, so it stays hidden there.
    if(page=="designer")status_label->hide();
    if(page_failed)status_label->show();
    set_meta("assembly_page_failed",page=="assembly"&&page_failed);
    if(page=="assembly"&&has_meta("assembly_status_position")){place(status_label,get_meta("assembly_status_position"),get_meta("assembly_status_size"));status_label->add_theme_color_override("font_color",Color(1,.34,.29));status_label->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_RIGHT);status_label->set_clip_text(true);}
    String section=page=="settings"?String(get_meta("settings_tab",String())):page=="flight"?flight_drawer:page=="designer"?String(get_meta("designer_step",String())):String();
    present_lunar_page(this,screen,page,section);
    layout_size=get_size();resize_pending=false;refreshing=false;rebuild_armor_material_picker(this);update_telemetry();update_properties();if(debug_overlay_visible(*this)){move_child(debug_overlay->root,get_child_count()-1);update_debug_overlay(*this,0,true);}record_runtime_health("rebuild-end");probe_event("rebuild_end",{{"page",utf8(page)},{"count",rebuild_count}});
}
void MoonFlightApp::build_lab(){
    auto size=get_size();button(screen,gs("← 返回"),"menu")->set_position({16,14});place(label(screen,gs("装甲实验室"),30),{150,12},{500,50});
    auto* left=panel(screen,{16,75},{300,size.y-120});auto* col=memnew(VBoxContainer);left->add_child(col);place(col,{12,10},{276,size.y-145});label(col,gs("材料"),14);material_picker=option(col,"lab_material");material_ids.clear();for(auto it=catalog->materials.begin();it!=catalog->materials.end();++it)if(!flag(it.value(),"legacy")){material_ids.push_back(it.key());material_picker->add_item(gs(text(it.value(),"name",it.key())));if(it.key()==text(lab_parameters,"materialId"))material_picker->select(int(material_ids.size()-1));}
    spin(col,gs("装甲厚度 / mm"),"lab_thicknessMm",number(lab_parameters,"thicknessMm",10),.1f,50,.1f);spin(col,gs("弹体质量 / kg"),"lab_massKg",number(lab_parameters,"massKg",1),.00001f,10000,.1f);spin(col,gs("速度 / m/s"),"lab_speedMS",number(lab_parameters,"speedMS",3000),.1f,30000,.1f);spin(col,gs("弹体直径 / m"),"lab_widthM",number(lab_parameters,"widthM",.1),.001f,50,.001f);label(col,gs("激光种类"),13);auto* laser=option(col,"lab_laser");for(auto& item:catalog->weapons["lasers"])laser->add_item(gs(text(item,"name",text(item,"id"))));spin(col,gs("照射距离 / km"),"lab_distanceKm",number(lab_parameters,"distanceKm",1),.01f,1000,.1f);spin(col,gs("作用时间 / s"),"lab_durationS",number(lab_parameters,"durationS",1),.001f,1000,.1f);
    button(col,gs("开始撞击试验"),"lab_impact");button(col,gs("开始激光试验"),"lab_laser");button(col,gs("查看材料资料"),"materials");
    auto* center=memnew(Control);screen->add_child(center);place(center,{330,75},{size.x-350,(size.y-130)*.50f});canvas=make_canvas(center,"lab");lab_output=memnew(TextEdit);screen->add_child(lab_output);place(lab_output,{330,size.y*.52f},{size.x-350,size.y*.43f-30});lab_output->set_editable(false);lab_output->set_text(gs("独立真空试验。选择材料和参数后开始；输入统一使用显示标注的物理单位。"));
}
void MoonFlightApp::build_designer(){
    auto size=get_size();auto* top=memnew(HBoxContainer);screen->add_child(top);place(top,{14,12},{size.x-28,40});for(auto item:std::vector<std::pair<String,String>>{{gs("← 返回"),"menu"},{gs("新建零件"),"dev_new"},{gs("打开零件包"),"load_partpack"},{gs("导出 JSON"),"save_partpack"},{gs("导出 ZIP"),"save_partzip"},{gs("撤销"),"dev_undo"},{gs("重做"),"dev_redo"},{gs("保存草稿"),"dev_save"}})button(top,item.first,item.second,{100,36});
    auto* tools=panel(screen,{12,64},{200,size.y-108});auto* col=memnew(VBoxContainer);tools->add_child(col);place(col,{10,8},{180,size.y-130});label(col,gs("零件开发器"),20);auto* types=option(col,"dev_type");for(auto& t:developer_types())types->add_item(gs(text(t,"name",text(t,"id"))));
    for(auto item:std::vector<std::pair<String,String>>{{gs("矩形"),"dev_rectangle"},{gs("椭圆"),"dev_ellipse"},{gs("多边形"),"dev_polygon"},{gs("复制几何"),"dev_duplicate"},{gs("删除几何"),"dev_delete"},{gs("分组"),"dev_group"},{gs("取消分组"),"dev_ungroup"},{gs("布尔合并"),"dev_union"},{gs("布尔相减"),"dev_subtract"},{gs("添加连接点"),"dev_mount"},{gs("材质节点"),"dev_material"},{gs("尾焰 / 动画"),"dev_animation"},{gs("验证零件包"),"dev_validate"}})button(col,item.first,item.second,{180,30});
    auto* center=memnew(Control);screen->add_child(center);place(center,{224,64},{size.x*.54f-224,size.y-110});canvas=make_canvas(center,"designer");
    auto* right=panel(screen,{size.x*.54f+10,64},{size.x*.46f-22,size.y-110});auto* rcol=memnew(VBoxContainer);right->add_child(rcol);place(rcol,{10,8},{size.x*.46f-42,size.y-130});label(rcol,gs("项目参数 / 几何 / 材质 / 动画"),16);
    json_editor=memnew(TextEdit);rcol->add_child(json_editor);json_editor->set_v_size_flags(Control::SIZE_EXPAND_FILL);json_editor->set_custom_minimum_size({300,size.y-240});json_editor->add_theme_font_size_override("font_size",12);json_editor->set_text(gs(designer->project.dump(2)));button(rcol,gs("应用参数并更新预览"),"apply_json");label(rcol,gs("保留待审核状态；导入编辑不会自动登记为运行零件。"),11);
}
void MoonFlightApp::build_materials(){
    auto size=get_size();button(screen,gs("← 返回"),"menu")->set_position({16,14});place(label(screen,gs("材料目录 · 原版审核数据"),30),{150,12},{900,50});auto* scroll=memnew(ScrollContainer);screen->add_child(scroll);place(scroll,{22,78},{size.x-44,size.y-125});auto* col=memnew(VBoxContainer);scroll->add_child(col);col->set_h_size_flags(Control::SIZE_EXPAND_FILL);
    for(auto it=catalog->materials.begin();it!=catalog->materials.end();++it){auto& m=it.value();if(flag(m,"legacy"))continue;String line=gs(it.key()+"  "+text(m,"name"))+gs("　ρ ")+fixed(number(m,"densityKgM3"),0)+gs(" kg/m³　抗拉 ")+fixed(number(m,"tensileMPa"),0)+" MPa";label(col,line,15);auto* source=label(col,gs(m.dump(2)),11);source->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);source->set_custom_minimum_size({size.x-100,0});}
}
void MoonFlightApp::build_help(){
    const auto size=get_size();const float width=std::min(1040.f,size.x-64),left=(size.x-width)/2;
    auto* heading=label(screen,"FIELD MANUAL    /    FLIGHT OPERATIONS",11);
    place(heading,{left,16},{width-130,20});heading->add_theme_color_override("font_color",Color::html(lunar_palette::cream));
    place(label(screen,gs("操作与物理"),27),{left,36},{width-130,40});
    auto* back=button(screen,gs("← 返回"),"menu",{94,39});place(back,{left+width-94,28},{94,39});back->set_focus_mode(Control::FOCUS_ALL);
    auto* help=memnew(TextEdit);screen->add_child(help);help->set_name("HelpContent");place(help,{left,89},{width,size.y-134});help->set_editable(false);help->set_line_wrapping_mode(TextEdit::LINE_WRAPPING_BOUNDARY);
    auto paper=box(Color::html(lunar_palette::panel),Color::html(lunar_palette::edge),10);paper->set_content_margin_all(22);
    help->add_theme_stylebox_override("read_only",paper);help->add_theme_constant_override("line_spacing",5);
    help->add_theme_font_size_override("font_size",16);help->add_theme_color_override("font_readonly_color",Color::html(lunar_palette::text));
    const auto data=load_resource_json("res://data/help_native.json");
    String content;
    for(const auto& section:data["sections"]){
        content+=tr_text(text(section,"title"))+"\n\n";
        const auto paragraphs=gs(text(section,"text")).split("\n\n");
        for(int i=0;i<paragraphs.size();++i)content+=tr_text(utf8(paragraphs[i]))+"\n\n";
        content+="------------------------\n\n";
    }
    help->set_text(content);
}

void MoonFlightApp::numeric_changed(double value,String field){
    if(refreshing||!sim)return;try{
        value=canonical_input(value,field);
        if(custom_campaign_numeric(*this,value,field))return;
        if(field.begins_with("designer/")){designer_numeric(value,field.substr(9));return;}
        if(field.begins_with("laboratory/")){laboratory_numeric(value,field.substr(11));return;}
        if(field.begins_with("navigation/")){if(!controlled_kkv(this))navigation_numeric(value,field.substr(11));return;}
        if(flight_numeric(value,field)||assembly_numeric(value,field)){if(canvas)canvas->queue_redraw();return;}
        std::string f=utf8(field);
        if(kkv_control_numeric(*this,value,field))return;
        if(f=="throttle"){
            if(proxy_pilot_available()){
                if(sim->player_controls_locked()&&!proxy_warp_interruptible())return;
                pilot_throttle=std::clamp(value,0.,1.);
                if(pilot_slider_held||sim->pilot_override())sim->throttle=pilot_throttle;
                update_flight_hud();return;
            }
            if(sim->player_controls_locked()){update_flight_hud();return;}
            auto* own=sim->player();if(own&&friendly_ai_proxy_enabled(*own))return;
            bool automatic=sim->executing;
            if(own)for(const char* key:{"maneuverPlan","rendezvous","navigation"}){auto state=own->runtime.find(key);automatic=automatic||(state!=own->runtime.end()&&state->is_object()&&flag(*state,"active"));}
            // A normal slider drag must not cancel a nonexistent rendezvous:
            // that cancellation clears the last actual engine/RCS jets.
            if(automatic){
                navigation_manual_takeover(*sim,"手动调整油门");sim->executing=false;
                if(own){auto navigation=own->runtime.find("navigation");if(navigation!=own->runtime.end()&&navigation->is_object()){(*navigation)["active"]=false;(*navigation)["status"]="手动调整油门";}}
            }
            sim->throttle=value;update_flight_hud();if(canvas)canvas->queue_redraw();return;
        }
        else if(f.rfind("lab_",0)==0)lab_parameters[f.substr(4)]=value;
        else if(f.rfind("part_",0)==0&&editor&&!editor->selection.empty()){
            if(f=="part_x"||f=="part_y")editor->set_property(f=="part_x"?"x":"y",value);
            if(f=="part_angle")editor->set_property("angle",value*PI/180);
            if(f=="part_width"||f=="part_height")editor->resize_selected(canonical_input(property_width->get_value(),"part_width"),canonical_input(property_height->get_value(),"part_height"));
        }if(!live_input_editing(live_input_source()))update_properties();else if(canvas)canvas->queue_redraw();
    }catch(const std::exception& e){show_message(tr_text("操作失败：")+tr_text(e.what()));}
}
void MoonFlightApp::option_changed(int64_t index,String field){
    if(refreshing||!catalog)return;try{
        if(field=="budget_body"){set_meta("budget_body",index);rebuild();return;}
        if(settings_option(index,field))return;
        if(custom_campaign_option(*this,index,field))return;
        if(field=="blueprint_preset"){
            const bool slot=String(get_meta("blueprint_source",String("preset")))=="slots";
            const auto count=slot?8:int(catalog->presets.size());
            if(index>=0&&index<count){set_meta(slot?"blueprint_slot_index":"blueprint_preset_index",index);rebuild();}
            return;
        }
        if(field.begins_with("navigation/")){if(!controlled_kkv(this))navigation_option(index,field.substr(11));return;}
        if(flight_option(index,field)||assembly_option(index,field)){if(canvas)canvas->queue_redraw();return;}
        if(field=="preset"&&index>=0&&index<int64_t(catalog->presets.size())){editor->set_blueprint(pristine_design_blueprint(*catalog,catalog->presets[size_t(index)]));show_message(gs("已选择：")+gs(text(editor->blueprint,"name")));}
        else if(field=="warp"){if(index<0||index>=int(TIME_WARP_VALUES.size()))return;const double requested=TIME_WARP_VALUES[size_t(index)];
            // A player selection during the turn also overrides the next coast.
            if(sim->executing){
                set_meta("flight_coast_owns_warp",false);
                set_meta("flight_coast_manual_override",true);
            }
            release_proxy_input();sim->set_warp_request(requested);const auto reason=sim->warp_limit_reason();const double limit=sim->warp_limit();if(requested>limit&&!reason.empty()&&reason!="player-control"){sim->warp=limit;const char* notice=reason=="crash-orbit"?"坠毁轨道无法加速，已限速至 1×":reason=="incoming-kkv"?"来袭 KKV 物理窗口，已限速至 10×":reason=="ai-attack"?"敌方准备攻击，已限速至 10×":reason=="ai-maneuver"?"AI 机动窗口，已限速至 10×":"KKV 物理窗口，已限速至 10×";show_message(gs(notice));}else if(requested>10.){show_message(gs("高倍加速 · 操控已锁定，降回 ≤10× 恢复操控"));}flight_keys.clear();update_flight_keys();if(page=="flight")update_flight_hud();}
        else if(field=="target"&&index>=0&&index<int64_t(target_ids.size())){if(page=="flight"&&sim->player_controls_locked()){update_flight_hud();return;}sim->target_id=target_ids[size_t(index)];call_deferred("rebuild");}
        else if(field=="lab_material"&&index>=0&&index<int64_t(material_ids.size())){lab_parameters["materialId"]=material_ids[size_t(index)];}
        else if(field=="lab_laser"){auto& lasers=catalog->weapons["lasers"];if(index>=0&&index<int64_t(lasers.size()))lab_parameters["laserId"]=lasers[size_t(index)]["id"];}
        else if(field=="language"){language=index==1?"en":index==2?"ru":"zh-CN";preferences["language"]=utf8(language);save_preferences();call_deferred("rebuild");}
        else if(field=="fps_limit"){int limits[]={60,100,120,144,165,240};preferences["maxFPS"]=limits[std::clamp<int>(int(index),0,5)];apply_frame_policy();}
        else if(field.begins_with("display:")){auto key=utf8(field.substr(8));std::map<std::string,std::vector<std::string>> allowed{{"currency",{"CNY","USD","EUR","RUB"}},{"lengthUnit",{"auto","m","cm","mm","km"}},{"speedUnit",{"auto","m/s","km/s","km/h"}},{"temperatureUnit",{"K","°C","°F"}}};auto it=allowed.find(key);if(it!=allowed.end()&&index>=0&&index<int64_t(it->second.size())){preferences[key]=it->second[size_t(index)];save_preferences();}}
        else if(field=="difficulty"){auto& difficulties=catalog->weapons["difficulties"];if(index>=0&&index<int64_t(difficulties.size())){auto it=difficulties.begin();std::advance(it,index);sim->difficulty=it.key();preferences["aiDifficulty"]=sim->difficulty;}}
        else if(field=="dev_type"){auto types=developer_types();if(index>=0&&index<int64_t(types.size())){designer->set_project(make_part_project(types[size_t(index)]));if(json_editor)json_editor->set_text(gs(designer->project.dump(2)));}}
    }catch(const std::exception& e){show_message(tr_text("操作失败：")+tr_text(e.what()));}
}
void MoonFlightApp::action(String command){
    if(command=="debug_overlay"||command=="debug_overlay:on"||command=="debug_overlay:off"){set_debug_overlay(*this,command=="debug_overlay:on"||(command=="debug_overlay"&&!debug_overlay_visible(*this)));return;}
    if(!sim)return;const auto command_text=utf8(command);
    if(page=="flight"&&canvas&&canvas->has_meta("paused_flight_time"))canvas->remove_meta("paused_flight_time");
    if(page=="flight"&&proxy_input_action(command_text))return;
    if(page=="flight"&&sim->player_controls_locked()){
        const bool pilot_command=command_text=="engine"||command_text=="translation"||command_text.rfind("mode:",0)==0||command_text.rfind("rcs_",0)==0||command_text=="execute"||command_text=="plan"||command_text=="flight_route"||command_text.rfind("flight_node_",0)==0||command_text.rfind("flight_launcher",0)==0||command_text=="flight_hostility"||command_text=="flight_detonate"||command_text=="flight_kkv_ai"||command_text=="flight_kkv_detonate"||command_text.rfind("flight_ai_proxy:",0)==0||command_text.rfind("flight_takeover:",0)==0||command_text=="flight_lock_incoming"||command_text.rfind("flight_set_contact:",0)==0||command_text=="flight_clear_target"||command_text=="flight_pick_target"||command_text.rfind("flight_lock_contact:",0)==0||command_text.rfind("flight_thermal_toggle:",0)==0||command_text.rfind("flight_toggle:",0)==0||command_text=="fire_kkv"||command_text=="fire_laser"||command_text=="fire_gun";
        if(pilot_command){flight_keys.clear();sim->clear_player_controls();update_flight_keys();return;}
    }probe_event("action",{{"page",utf8(page)},{"command",utf8(command.left(256))}});try{
        if(command=="debug_overlay:self-test"){
            Json report;try{report=debug_overlay_self_test(*this);}catch(const std::exception& error){report={{"passed",false},{"error",error.what()}};get_tree()->quit(2);}
            save_resource_json("user://f3_self_test.json",report);UtilityFunctions::print("MOONFLIGHT_F3_SELF_TEST ",gs(report.dump()));return;
        }
        if(decal_shortcut(this,command))return;
        if(custom_campaign_action(*this,command))return;
        if(lunar_slot_action(*this,command))return;
        if(apply_launch_feedback_fixture(*this,command))return;
        if(apply_blueprint_warnings_fixture(*this,command))return;
        if(apply_panel_root_preview(*this,utf8(command)))return;
        if(apply_hardware_fixture(*this,command))return;
        if(apply_rcs_reference_preview(*this,utf8(command)))return;
        if(apply_scale_reference_fixture(*this,utf8(command)))return;
        if(apply_ciws_reference_preview(*this,utf8(command)))return;
        if(apply_laser_reference_preview(*this,utf8(command)))return;
        if(apply_radar_reference_preview(*this,utf8(command)))return;
        if(apply_infrared_reference_fixture(*this,utf8(command)))return;
        if(apply_orbit_display_fixture(*this,utf8(command)))return;
        if(apply_catalog_info_fixture(*this,utf8(command)))return;
        if(apply_plume_control_fixture(*this,utf8(command)))return;
        if(apply_reference_plume_fixture(*this,utf8(command)))return;
        if(apply_kkv_launch_fixture(*this,utf8(command)))return;
        if(apply_zoom_collision_fixture(*this,command))return;
        if(apply_rcs_selection_fixture(*this,command))return;
        if(apply_assembly_palette_fixture(*this,command))return;
        if(apply_chemical_engine_fixture(*this,command))return;
        if(apply_ntr_update_fixture(*this,command))return;
        if(apply_blueprint_frame_ui_fixture(*this,command))return;
        if(apply_surface_snap_fixture(*this,command))return;
        if(apply_lab_audio_probe(*this,command))return;
        if(apply_structures_fixture(*this,utf8(command)))return;
        if(command.begins_with("fixture:")&&apply_panel_state_fixture(*this,utf8(command.substr(8))))return;
        if(command.begins_with("fixture:")&&apply_thermal_fixture(*this,utf8(command.substr(8))))return;
        if(apply_flight_update_fixture(*this,command))return;
        if(apply_frame_visual_preview(*this,command))return;
        if(apply_part_view_fixture(*this,utf8(command)))return;
        if(apply_performance_fixture(*this,command))return;
        if(command.begins_with("navigation/")){if(!controlled_kkv(this))navigation_action(command.substr(11));return;}
        if(command.begins_with("designer/")){designer_action(command.substr(9));return;}
        // Legacy developer commands must share the copy-pair bookkeeping and
        // single-step Boolean undo used by the geometry workspace.
        if(command=="dev_duplicate"){designer_action("duplicate");return;}
        if(command=="dev_union"){designer_action("boolean:union");return;}
        if(command=="dev_subtract"){designer_action("boolean:subtract");return;}
        if(command.begins_with("laboratory/")){laboratory_action(command.substr(11));return;}
        if(command=="settings_apply_render"){apply_render_preferences();return;}
        if(command=="flight_clear_screen"){toggle_clear_screen();return;}
        if(settings_action(command)||menu_action(command)||kkv_control_action(*this,command)||flight_action(command)||assembly_action(command))return;
        auto cmd=utf8(command);
        if(celestial_map_action(cmd))return;
        if(cmd=="menu"&&page=="lab"){navigate("assembly");return;}
        if(cmd=="menu"&&page=="help"&&String(get_meta("help_origin",String()))=="settings"){navigate("settings");return;}
         if(cmd=="menu"||cmd=="start"||cmd=="assembly"||cmd=="designer"||cmd=="settings"||cmd=="help"||cmd=="lab"||cmd=="materials"){navigate(command);return;}
        if(cmd=="resume"){navigate("flight");return;}
        if(cmd=="launch"){sim->systems_step=update_systems;if(refitting){sim->refit_player(editor->blueprint);refitting=false;}else{sim->start_flight(editor->blueprint,false);map_view=false;camera={};}reset_radar_scope_state(this);started=true;paused_before_menu=false;navigate("flight");return;}
        if(cmd=="refit"){editor->set_blueprint(sim->editing_blueprint());refitting=true;navigate("assembly");return;}
        if(cmd=="pause"){release_proxy_input();flight_keys.clear();update_flight_keys();sim->paused=!sim->paused;rebuild();return;}
        if(cmd.rfind("warp:",0)==0){const int idx=time_warp_index(std::stod(cmd.substr(5)));if(idx>=0)option_changed(idx,"warp");return;}
        if(cmd=="toggle_map"){flight_zoom_motion.cancel();sync_scene();map_view=!map_view;auto scene=sim->scene_state();if(map_view){map_focus="ship";camera={};}else{auto pan=scene.value("shipPan",Json::object());camera={number(pan,"x"),number(pan,"y")};}sync_scene();sim->refresh_prediction();rebuild();return;}
        if(cmd.rfind("view:close:",0)==0){const auto id=cmd.substr(11);if(!celestial_known(id))return;map_view=true;map_focus="body:"+id;camera={};span_km=require_celestial_body(id).radius_km*3.6;sync_scene();sim->refresh_prediction();rebuild();return;}
        if(cmd.rfind("view:",0)==0){map_view=true;map_focus=cmd.substr(5);camera={};span_km=map_focus=="moon"?6000:map_focus=="system"?900000:map_focus=="solar"?1e10:map_focus=="ship"?300:23000;sync_scene();sim->refresh_prediction();rebuild();return;}
        if(cmd=="engine"){if(auto* own=sim->player();own&&friendly_ai_proxy_enabled(*own))return;bool burning=sim->engine_latched;navigation_manual_takeover(*sim,"手动控制发动机");sim->engine_latched=!burning;rebuild();return;}
        if(cmd=="translation"){translation_mode=!translation_mode;release_proxy_input();flight_keys.clear();update_flight_keys();sim->input_axial=sim->input_lateral=0;sync_scene();rebuild();return;}
        if(cmd=="rcs_forward")sim->input_axial=1;
        if(cmd.rfind("rcs_hold:",0)==0){int code=std::stoi(cmd.substr(9));flight_keys.insert(code);if(!proxy_pilot_available()){if(code==KEY_A||code==KEY_D)sim->mode="manual";navigation_manual_takeover(*sim);}update_flight_keys();return;}
        if(cmd.rfind("rcs_release:",0)==0){flight_keys.erase(std::stoi(cmd.substr(12)));update_flight_keys();return;}
        if(cmd=="rcs_stop")sim->input_axial=sim->input_lateral=0;
        if(cmd.rfind("mode:",0)==0){auto requested=cmd.substr(5);if((requested=="target"||requested=="anti-target"||requested=="target-normal")&&navigation_target_state(*sim,sim->target_id).is_null())return;navigation_manual_takeover(*sim,"手动选择姿态模式");if(auto* player=sim->player())maneuver_plan(*player).erase("alignId");sim->mode=cmd.substr(5);if(auto* p=sim->player()){if(sim->mode=="hold")p->hold_angle=p->state.theta;p->runtime["brake"]=false;}sim->executing=false;}
        if(cmd.rfind("add:",0)==0){editor->add_part(cmd.substr(4),0,0);update_properties();}
        if(cmd=="undo"||cmd=="redo"){armor_frame_clear_node_selection(*this);if(cmd=="undo")editor->undo();else editor->redo();if(page=="assembly"){rebuild();return;}}if(cmd=="duplicate")editor->duplicate_selected();if(cmd=="delete"){if(armor_frame_delete_selection(*this)){update_properties();return;}editor->delete_selected();}if(cmd=="mirror")editor->mirror_selected();if(cmd=="snap")editor->snap_selected(.25f,true);
        if(cmd=="root"&&!editor->selection.empty())editor->set_root(editor->selection[0].get<std::string>());
        if(cmd=="armor_add"){editor->armor_command("add",Json{{"materialId","M-02"},{"thicknessMm",5.0},{"gapMm",0.0}});rebuild();return;}
        if(cmd=="split_selected"){show_message(tr_text("请在左侧「状态」栏操作分离器。"));return;}
        if(cmd=="part_json"){Json selected=Json::array();for(auto& p:editor->blueprint["parts"])if(std::find(editor->selection.begin(),editor->selection.end(),p["id"])!=editor->selection.end())selected.push_back(p);DisplayServer::get_singleton()->clipboard_set(gs(selected.dump(2)));show_message(gs("所选部件参数已复制到剪贴板，可修改后应用。"));}
        if(cmd=="load_blueprint")show_file("load_blueprint",false);
        if(cmd=="export_blueprint")show_file("export_blueprint",true);
        if(cmd=="quicksave"){sync_scene();write_lunar_quick(sim->save());show_message(tr_text("快速存档已保存"));}
        if(cmd=="quickload"){sim->restore(read_lunar_document(lunar_quick_path()));reset_radar_scope_state(this);flight_keys.clear();refitting=false;dragging=pan_drag=false;sync_scene(true);sim->systems_step=update_systems;started=true;paused_before_menu=sim->paused;navigate("flight");show_message(tr_text("快速存档已载入"));}
        if(cmd=="plan"){enter_player_map();flight_drawer="";flight_part_id.clear();set_meta("navigation_selected",true);sync_scene();rebuild();show_message(gs("点击轨道添加节点，拖动顺行或径向拉杆规划"));return;}
        if(cmd=="execute"){execute_plan(*sim);set_friendly_ai_proxy_for_plan(*sim,sim->player_id);show_message(gs("AI 代理已启用 · 机动执行已提交"));}
        if(cmd=="sensors"){flight_drawer=flight_drawer=="sensors"?String():String("sensors");rebuild();return;}
        if(cmd=="weapons"){flight_drawer=flight_drawer=="weapons"?String():String("weapons");rebuild();return;}
        if(cmd=="fire_kkv")fire_weapon(*sim,"kkv");if(cmd=="fire_laser")fire_weapon(*sim,"laser");if(cmd=="fire_gun")fire_weapon(*sim,"gun");
        if(cmd=="parts"){flight_drawer=flight_drawer=="parts"?String():String("parts");rebuild();return;}
        if(cmd=="lab_impact"||cmd=="lab_laser"){lab_parameters["mode"]=cmd=="lab_laser"?"laser":"impact";lab_parameters["kind"]="sphere";auto part=catalog->default_part("tank-small","p-lab");part["fuelKg"]=0;part["tankFrame"]=true;part["armor"]=Json::array({Json{{"id","a-lab"},{"materialId",text(lab_parameters,"materialId","M-02")},{"thicknessMm",number(lab_parameters,"thicknessMm",10)},{"gapMm",0}}});lab_parameters["part"]=part;lab_parameters["targetPartId"]="p-lab";auto result=laboratory_trial(*catalog,lab_parameters);if(lab_output)lab_output->set_text(gs(result.dump(2)));}
        if(cmd=="load_partpack")show_file("load_partpack",false);if(cmd=="save_partpack")show_file("save_partpack",true);if(cmd=="save_partzip")show_file("save_partzip",true);
        if(cmd=="apply_json")apply_json();if(cmd=="dev_save"){apply_json();save_resource_json("user://developer_draft.json",export_part_package(designer->project));show_message(gs("开发器草稿已保存"));}
        if(cmd=="dev_new"){designer->set_project(make_part_project(developer_types().at(0)));rebuild();}
        if(cmd=="dev_validate"){apply_json();show_message(gs(validate_part_project(designer->project,true).dump()));}
        if(cmd=="dev_undo")designer->undo();if(cmd=="dev_redo")designer->redo();
        if(cmd.rfind("dev_",0)==0){
            if(cmd=="dev_rectangle")designer->execute("add_shape",Json{{"kind","rectangle"}});
            if(cmd=="dev_ellipse")designer->execute("add_shape",Json{{"kind","ellipse"}});
            if(cmd=="dev_polygon")designer->execute("add_shape",Json{{"kind","polygon"}});
            if(cmd=="dev_duplicate")designer->execute("duplicate");if(cmd=="dev_delete")designer->execute("delete");if(cmd=="dev_group")designer->execute("group");if(cmd=="dev_ungroup")designer->execute("ungroup");
            if(cmd=="dev_union")designer->execute("boolean",Json{{"operation","union"}});if(cmd=="dev_subtract")designer->execute("boolean",Json{{"operation","subtract"}});
            if(cmd=="dev_mount")designer->execute("add_mount",Json{{"x",0.0},{"y",0.0}});
            if(cmd=="dev_material")show_message(gs("材质节点在右侧 materials 的 graph 中编辑，应用后验证并更新。"));
            if(cmd=="dev_animation")show_message(gs("尾焰与关键帧在右侧 animation 中编辑，预览按模拟时间播放。"));
            if(json_editor)json_editor->set_text(gs(designer->project.dump(2)));
        }
        if(cmd=="setting_orbit"){preferences["showOrbit"]=!flag(preferences,"showOrbit",true);show_message(gs("轨道显示设置已更新"));}
        if(cmd=="setting_particles"){preferences["showParticles"]=!flag(preferences,"showParticles",true);show_message(gs("视觉粒子设置已更新"));}
        if(cmd=="cheat_fuel"){sim->settings["infiniteFuel"]=!flag(sim->settings,"infiniteFuel");preferences["infiniteFuel"]=sim->settings["infiniteFuel"];show_message(gs("无限燃料：")+String(flag(sim->settings,"infiniteFuel")?gs("开"):gs("关")));}
        if(cmd=="cheat_power"){sim->settings["infiniteElectricity"]=!flag(sim->settings,"infiniteElectricity");preferences["infiniteElectricity"]=sim->settings["infiniteElectricity"];show_message(gs("无限电力：")+String(flag(sim->settings,"infiniteElectricity")?gs("开"):gs("关")));}
        if(cmd=="save_settings"){save_preferences();show_message(gs("设置已保存"));}
        if(cmd=="diagnostics"){write_diagnostics();show_message(gs("诊断报告已保存到：")+ProjectSettings::get_singleton()->globalize_path("user://diagnostics.json"));}
        if(cmd=="quit"){save_preferences();get_tree()->quit();}
        update_properties();update_telemetry();
    }catch(const std::exception& e){probe_event("action_exception",{{"message",e.what()}});show_message(tr_text("操作失败：")+tr_text(e.what()));UtilityFunctions::printerr("Action ",command,": ",gs(e.what()));}
}

void MoonFlightApp::update_properties(){
    if(canvas&&page=="assembly")canvas->queue_redraw();
    if(page=="assembly")refresh_assembly_preview();
    refresh_assembly_inspector();
    if(!editor||!selection_label)return;refreshing=true;
    Json selected;for(auto& p:editor->blueprint["parts"])if(std::find(editor->selection.begin(),editor->selection.end(),p["id"])!=editor->selection.end()){selected=p;break;}
    if(!selected.is_null()){
        const auto& d=catalog->definition(selected);selection_label->set_text(tr_text(text(d,"name"))+"\n"+gs(text(selected,"id"))+gs("　选择 ")+String::num_int64(editor->selection.size())+gs(" 项"));
        set_spin_canonical(property_x,"part_x",number(selected,"x"));set_spin_canonical(property_y,"part_y",number(selected,"y"));if(property_angle)property_angle->set_value(number(selected,"angle")*180/PI);set_spin_canonical(property_width,"part_width",number(d,"designWidth",number(d,"width",1)));set_spin_canonical(property_height,"part_height",number(d,"designHeight",number(d,"height",1)));
    }else{auto stats=catalog->mass_properties(editor->blueprint["parts"]);selection_label->set_text(gs("部件 ")+String::num_int64(editor->blueprint["parts"].size())+gs("　总质量 ")+fixed(number(stats,"massKg")/1000,2)+gs(" t\n选择部件查看属性。"));}
    refreshing=false;
}
void MoonFlightApp::update_telemetry(){
    // One synchronous UI read pass may query the same hardware for several
    // panels. Reuse validated definitions within that pass, as drawing does.
    struct TelemetryDefinitions {
        Catalog* catalog;
        explicit TelemetryDefinitions(Catalog* value):catalog(value){if(catalog)catalog->begin_tick_cache();}
        ~TelemetryDefinitions(){if(catalog)catalog->end_tick_cache();}
    } definitions(page=="flight"&&sim&&!sim->is_advancing?catalog.get():nullptr);
    if(page=="assembly")update_blueprint_warnings(*this);
    refresh_attitude_controls();
    update_flight_detail();
    update_flight_hud();
    if(!sim||!sim->player())return;auto* p=sim->player();auto ref=primary_body(p->state);auto elems=orbital_elements(p->state,ref);
    if(telemetry){
        static const std::map<std::string,std::string> names{{"manual","手动"},{"hold","保持"},{"prograde","顺行"},{"retrograde","逆行"},{"radial-out","径向+"},{"radial-in","径向−"},{"target","目标"},{"anti-target","背向目标"},{"target-normal","目标法向"}};
        auto name=names.find(sim->mode);String info=gs(p->name)+"\n"+tr_text(celestial_name(ref))+" / "+tr_text("参考系")+"\n";
        info+=tr_text("时间")+"  "+fixed(sim->time,1)+" s\n";
        info+=tr_text("高度")+"  "+unit_value(number(elems,"altitudeKm",number(elems,"altitude")),"km",1)+"\n";
        info+=tr_text("速度")+"  "+unit_value(number(elems,"speedKmS",number(elems,"speed")),"km/s",3)+"\n";
        info+=tr_text("总质量")+"  "+fixed(number(p->stats,"massKg")/1000,2)+" t\n";
        info+=tr_text("燃料")+"  "+fixed(number(p->stats,"fuelKg"),1)+" kg\n";
        info+=tr_text("电量")+"  "+fixed(number(p->stats,"energyWh"),1)+" Wh\n";
        info+=tr_text("可控")+"  "+tr_text(sim->controllable(*p)?"是":"否")+"\n";
        info+=tr_text("姿态")+"  "+tr_text(name==names.end()?sim->mode:name->second)+"\n";
        info+=tr_text("油门")+"  "+fixed(sim->throttle*100,0)+" %";telemetry->set_text(info);
    }

    if(status_label&&page!="assembly"){String text=message;if(page=="flight"&&!sim->events.empty()){auto& e=sim->events.back();if(e.is_string())text=gs(e.get<std::string>());else if(e.is_object())text=gs(moonflight::text(e,"message",moonflight::text(e,"text")));}status_label->set_text(text);}
}
void MoonFlightApp::apply_json(){if(!json_editor)return;designer->set_project(import_part_package(Json::parse(utf8(json_editor->get_text()))));json_editor->set_text(gs(designer->project.dump(2)));show_message(gs("项目参数已校验并应用"));}
void MoonFlightApp::save_preferences(){try{preferences["language"]=utf8(language);save_resource_json("user://settings.json",preferences);}catch(const std::exception& e){UtilityFunctions::printerr(gs(e.what()));}}
void MoonFlightApp::show_file(String operation,bool save){
    file_action=operation;file_dialog->clear_filters();
    if(operation=="save_dev_svg"||operation=="save_dev_png"||operation=="save_dev_plumesheet"){file_dialog->set_file_mode(FileDialog::FILE_MODE_SAVE_FILE);bool svg=operation=="save_dev_svg";file_dialog->add_filter(svg?"*.svg":"*.png",svg?"SVG":"PNG");file_dialog->set_current_file(svg?"part.svg":operation=="save_dev_png"?"preview.png":"plume-spritesheet.png");file_dialog->popup_centered_ratio(.75f);return;}
    const bool package=operation=="save_partzip"||operation=="load_partpack";
    file_dialog->add_filter(package?"*.json,*.zip":"*.json",package?"JSON / ZIP":"JSON");
    file_dialog->set_file_mode(save?FileDialog::FILE_MODE_SAVE_FILE:FileDialog::FILE_MODE_OPEN_FILE);
    if(operation=="export_blueprint"){
        const auto data=page=="blueprints"?Json::parse(utf8(String(get_meta("gallery_blueprint_json",String())))):editor->blueprint;
        file_dialog->set_current_dir(OS::get_singleton()->get_executable_path().get_base_dir());
        file_dialog->set_current_file(gs(storage_basename(text(data,"name","ship"))+".ship.json"));
    }else file_dialog->set_current_file(operation=="save_partzip"?"part.partpack.zip":operation=="save_partpack"?"part.partpack.json":operation=="load_blueprint"?"ship.ship.json":"flight.save.json");
    file_dialog->popup_centered_ratio(.75f);
}
void MoonFlightApp::path_selected(String path){
    try{
        if(settings_path_selected(path))return;
        if(designer_export_asset(this,file_action,path))return;
        if(file_action=="export_blueprint"){auto data=page=="blueprints"&&has_meta("gallery_blueprint_json")?Json::parse(utf8(String(get_meta("gallery_blueprint_json")))):editor->blueprint;auto stem=path.get_file().get_basename();if(stem.ends_with(".ship"))stem=stem.substr(0,stem.length()-5);path=path.get_base_dir().path_join(gs(storage_basename(utf8(stem))+".ship.json"));save_resource_json(path,data);}
        else if(file_action=="save_lab_report")save_resource_json(path,lab_parameters.at("lastReport"));
        
        else if(file_action=="save_partpack"){apply_json();save_resource_json(path,export_part_package(designer->project),true);}
        else if(file_action=="save_partzip"){
            apply_json();export_part_zip(path);
        }else{
            Json data;
            if(path.get_extension().to_lower()=="zip"){
                Ref<ZIPReader> zip;zip.instantiate();if(zip->open(path)!=OK)throw std::runtime_error("Cannot open ZIP");auto files=zip->get_files();String chosen;for(int i=0;i<files.size();++i)if(files[i].ends_with(".partpack.json")){chosen=files[i];break;}if(chosen.is_empty())throw std::runtime_error("ZIP contains no part.partpack.json");auto bytes=zip->read_file(chosen);if(bytes.size()>8*1024*1024)throw std::runtime_error("Part JSON too large");data=Json::parse(utf8(bytes.get_string_from_utf8()));zip->close();
            }else if(file_action=="load_save"||file_action=="import_save"||file_action=="load_blueprint")data=read_lunar_document(path);
            else{auto file=FileAccess::open(path,FileAccess::READ);if(file.is_null())throw std::runtime_error("Cannot open file");if(file->get_length()>(file_action=="load_save"?MAX_FLIGHT_SAVE_BYTES:MAX_BLUEPRINT_TEXT_BYTES))throw std::runtime_error("File exceeds configured size limit");data=Json::parse(utf8(file->get_as_text()));}
            if(file_action=="load_blueprint"){auto blueprint=pristine_design_blueprint(*catalog,data);if(page=="blueprints"){set_meta("imported_blueprint_preview",gs(blueprint.dump()));set_meta("blueprint_source",String("imported"));rebuild();}else{editor->set_blueprint(blueprint);navigate("assembly");}}
            else if(file_action=="load_lab_blueprint"){invalidate_laboratory();auto bp=catalog->normalize_blueprint(data);lab_parameters["sourceBlueprint"]=bp;lab_parameters["blueprint"]=bp;lab_parameters["targetPartId"]=text(bp,"rootId");set_meta("lab_source",String("imported"));navigate("lab");}
            else if(file_action=="load_save"){sim->restore(data);reset_radar_scope_state(this);flight_keys.clear();refitting=false;dragging=pan_drag=false;sync_scene(true);sim->systems_step=update_systems;started=true;paused_before_menu=sim->paused;navigate("flight");}
            else if(file_action=="import_save"){Simulation check(catalog.get());check.restore(data);set_meta("lunar_import_save_json",gs(data.dump()));action("store_imported_save");return;}
            else if(file_action=="load_partpack"){designer->set_project(import_part_package(data));set_meta("designer_initialized",true);set_meta("designer_gate",false);navigate("designer");}
        }show_message(tr_text("文件操作完成：")+path.get_file());
    }catch(const std::exception& e){show_message(tr_text("文件未应用：")+tr_text(e.what()));}
}
void MoonFlightApp::write_diagnostics(){
    if(debug_overlay_visible(*this))update_debug_overlay(*this,0,true);
    Json result{{"version",APP_VERSION},{"engine","4.7.2"},{"page",utf8(page)},{"elapsedSeconds",run_elapsed},{"frameCount",frame_times.size()},{"requestedWarp",sim?sim->warp:0},{"actualWarp",sim?sim->actual_warp:0},{"warpLimit",sim?sim->warp_limit():0},{"warpLimitReason",sim?sim->warp_limit_reason():""},{"playerControlsLocked",sim?sim->player_controls_locked():false},{"warpPolicy",sim&&sim->settings.contains("warpPolicy")?sim->settings["warpPolicy"]:Json::object()},{"memoryBytes",OS::get_singleton()->get_static_memory_usage()}};
    if(!frame_times.empty()){std::vector<double> samples(frame_times.begin(),frame_times.end());std::sort(samples.begin(),samples.end());double total=0;for(auto n:samples)total+=n;result["averageFPS"]=1000*samples.size()/total;result["measuredSeconds"]=total/1000;result["p95FrameMs"]=samples[size_t((samples.size()-1)*.95f)];result["p99FrameMs"]=samples[size_t((samples.size()-1)*.99f)];result["maxFrameMs"]=samples.back();size_t tail=std::max(size_t(1),size_t(std::ceil(samples.size()*.01)));double worst=0;for(size_t i=samples.size()-tail;i<samples.size();++i)worst+=samples[i];result["onePercentLowFPS"]=1000*tail/worst;}
    auto window_size=DisplayServer::get_singleton()->window_get_size();result["windowSize"]={{"width",window_size.x},{"height",window_size.y}};result["warmupSeconds"]=benchmark_seconds>0?3.:0.;result["engineTrackedMemoryBytes"]=OS::get_singleton()->get_static_memory_usage();result.erase("memoryBytes");
    // Pixel readback is reserved for explicit benchmarks, never the automatic
    // probe or a user's diagnostic button while investigating a GPU hang.
    if(benchmark_seconds>0&&DisplayServer::get_singleton()->get_name()!="headless"){Ref<Texture2D> target=get_viewport()->call("get_texture");if(target.is_valid()){auto pixels=target->get_image();if(pixels.is_valid()){result["renderTargetSize"]={{"width",pixels->get_width()},{"height",pixels->get_height()}};if(has_meta("private_fleet_request")){const auto saved=pixels->save_png("user://private_fleet_final.png");result["privateFleetFinalImage"]={{"path","user://private_fleet_final.png"},{"saved",saved==OK},{"timing","after measurement; same existing viewport readback"}};}}}}
    result["lastPhysicsMs"]=last_physics_ms;result["lastDrawPreparationMs"]=last_draw_ms;result["simulationMetrics"]=sim?sim->settings.value("lastPerformanceMs",Json::object()):Json::object();
    if(debug_overlay){result["debugOverlay"]=debug_overlay->snapshot;result["debugOverlay"]["visible"]=debug_overlay_visible(*this);}
    result["benchmarkRedraw"]=benchmark_redraw;result["canvasDrawCounts"]=canvas_draw_counts;
    if(has_meta("combat_start_draws")){
        result["combatMeasuredFlightDraws"]=number(canvas_draw_counts,"flight")-double(get_meta("combat_start_draws"));
        result["combatClientSize"]={get_size().x,get_size().y};
    }
    result["partVisualCache"]=part_visual_cache_stats();
    result["wheelZoom"]={{"consumedEvents",int64_t(get_meta("flight_zoom_input_events",int64_t(0)))},{"animatedFrames",zoom_animation_frames},{"largestFrameRatio",zoom_largest_frame_ratio},{"minimumPixelsPerM",zoom_min_ppm>0?zoom_min_ppm:ship_scale},{"maximumPixelsPerM",zoom_max_ppm>0?zoom_max_ppm:ship_scale},{"currentPixelsPerM",ship_scale},{"mapView",map_view},{"mapFocus",map_focus},{"spanKm",span_km},{"panX",camera.x},{"panY",camera.y}};
    if(auto blueprint=blueprint_performance_report(*this);!blueprint.is_null())result["blueprintPerformance"]=std::move(blueprint);
    if(auto flight=flight_performance_report(*this);!flight.is_null())result["flightPerformance"]=std::move(flight);
    if(auto fragments=fragment_performance_report(*this);!fragments.is_null())result["fragmentPerformance"]=std::move(fragments);
    if(benchmark_seconds>0&&has_meta("benchmark_measurement_sim_time")){double advanced=sim->time-double(get_meta("benchmark_measurement_sim_time"));result["lastStepActualWarp"]=sim->actual_warp;result["simulationSecondsAdvanced"]=advanced;result["actualWarp"]=advanced/std::max(1e-9,number(result,"measuredSeconds"));result["physicsLimited"]=sim->physics_limited;}
    result["fixture"]=has_meta("performance_fixture")?utf8(String(get_meta("performance_fixture"))):"";
    result["objects"]={{"ships",sim->ships.size()},{"projectiles",sim->projectiles.size()},{"debris",sim->debris.size()},{"assemblyParts",editor->blueprint["parts"].size()},{"developerShapes",designer->project["shapes"].size()}};
    result["frameRateLimit"]=Engine::get_singleton()->get_max_fps();
    result["renderSettings"]={{"uiStyle",text(preferences,"uiStyle","tranquility")},{"materialDetail",text(preferences,"materialDetail","high")},{"renderScale",number(preferences,"renderScale",1)},{"showEffects",flag(preferences,"showEffects",true)},{"enhancedFusionPlumes",flag(preferences,"enhancedFusionPlumes")},{"showParticles",flag(preferences,"showParticles",true)},{"showShadows",flag(preferences,"showShadows",true)}};
    result["displayServer"]=utf8(DisplayServer::get_singleton()->get_name());
    if(has_meta("fixture_verification"))result["fixtureVerification"]=Json::parse(std::string(String(get_meta("fixture_verification")).utf8().get_data()));
    if(benchmark_seconds>0&&page=="lab"&&lab_parameters.contains("lastReport")){
        const auto& last=lab_parameters.at("lastReport");
        if(last.contains("ballistics")){
            const auto& b=last.at("ballistics");
            result["labSalvo"]={{"timeS",lab_elapsed},{"running",lab_running},{"fired",number(b,"fired")},
                {"scheduled",number(b,"scheduled")},{"contacts",number(b,"contacts")}};
        }
    }
    if(has_meta("effects_stats"))result["effects"]=Json::parse(utf8(String(get_meta("effects_stats"))));
    if(has_meta("infrared_stats"))result["infrared"]=Json::parse(utf8(String(get_meta("infrared_stats"))));
    if(has_meta("radar_scope_stats"))result["radarScope"]=Json::parse(utf8(String(get_meta("radar_scope_stats"))));
    if(has_meta("navigation_display_stats")&&sim&&!sim->nodes.empty()&&map_view)
        result["navigationDisplay"]=Json::parse(utf8(String(get_meta("navigation_display_stats"))));
    if(has_meta("orbit_display_stats"))result["orbitDisplay"]=Json::parse(utf8(String(get_meta("orbit_display_stats"))));
    result["canvasDrawCounts"]=canvas_draw_counts;result["rebuildCount"]=rebuild_count;result["processFrames"]=process_count;
    if(runtime_probe&&runtime_probe->enabled())result["probeSessionDirectory"]=utf8(String::utf16(reinterpret_cast<const char16_t*>(runtime_probe->session_directory().c_str())));
    result["systemsMetrics"]=sim->settings.value("lastSystemsPerformanceMs",Json::object());
    if(sim->settings.contains("combatBenchmark")){
        result["combatBenchmark"]=combat_benchmark_summary(*sim);Json trace=Json::array();
        for(const auto& sample:combat_frame_samples)trace.push_back({{"frameMs",sample.frame_ms},{"physicsMs",sample.physics_ms},{"previousDrawPreparationMs",sample.draw_ms},{"simulationDelta",sample.simulation_delta},{"simulationTime",sample.simulation_time},{"ships",sample.ships},{"originalShipsAlive",sample.original_ships_alive},{"originalShipsArmed",sample.original_ships_armed},{"projectiles",sample.projectiles},{"debris",sample.debris},{"beams",sample.beams},{"limited",sample.limited},{"simulationStagesMs",sample.simulation_ms},{"systemsStagesMs",sample.systems_ms},{"combatEventTotals",sample.combat_totals},{"measuredWallS",sample.measured_wall_s},{"paused",sample.paused},{"warp",sample.warp},{"windowFocused",sample.focused},{"frameLimit",sample.frame_limit},{"pixelsPerM",sample.pixels_per_m},{"panX",sample.pan_x},{"panY",sample.pan_y},{"consumedWheelEvents",sample.consumed_wheel},{"consumedPanEvents",sample.consumed_pan},{"issuedInputEvents",sample.issued_inputs},{"aliveBySide",sample.side_alive},{"armedBySide",sample.side_armed},{"eventsBySide",sample.side_events},{"previousVisibleWorkload",sample.previous_visible}});
        result["combatFrameEventFields"]={"gunShots","kkvLaunches","laserHitSamples","kineticHits","projectileIntercepts","payloadBursts","nuclearPartHits"};
        result["combatFrameSideOrder"]={"friendly","enemy"};result["combatFrameSideEventFields"]={"gunShots","kkvLaunches","laserEmissionSamples","laserElectricalJ","laserAbsorbedJ","kineticHits","kkvImpacts","payloadBursts","nuclearBursts"};result["combatFrameVisibleFields"]={"visibleShips","drawnParts","visiblePhysicalFragments","visibleKkvBodies","projectilePoints"};
        result["combatFrameTimingContract"]="frameMs is the complete wall interval ending at this process start (including previous physics/draw/presentation); physics/events/simulationTime describe the current tick. Include the following frame when attributing a firing/contact stall.";
        if(flag(sim->settings["combatBenchmark"],"privateFleet")){save_resource_json("user://slot1_battle_frames.json",trace);save_resource_json("user://slot1_battle_events.json",sim->settings["combatBenchmark"]["timeline"]);result["privateFleetFrameTraceFile"]="user://slot1_battle_frames.json";result["privateFleetEventTraceFile"]="user://slot1_battle_events.json";}

        save_resource_json("user://combat_frame_trace.json",trace);result["combatFrameTraceFile"]="user://combat_frame_trace.json";result["combatMeasurementRestarted"]=bool(get_meta("combat_measurement_restarted",false));result["combatFixtureResetMs"]=double(get_meta("combat_fixture_reset_ms",0.));
    }
    result["projectileKinds"]=Json::object();for(const auto& p:sim->projectiles){auto kind=text(p,"kind");result["projectileKinds"][kind]=number(result["projectileKinds"],kind)+1;}
    // A private diagnostic checkpoint is written only after the bounded score
    // window. It never enters frame_times, changes the source blueprint/save,
    // or runs for a normal user's diagnostics action.
    if(benchmark_seconds>0&&run_elapsed>=benchmark_seconds+3.&&has_meta("private_fleet_request")){
        Json checkpoint={{"requested",false},{"saved",false},{"timing","post-measurement; excluded from all scored frame samples"}};
        const auto began=Time::get_singleton()->get_ticks_usec();
        try{
            const auto request=Json::parse(utf8(String(get_meta("private_fleet_request"))));
            if(flag(request,"saveFinalState")){
                checkpoint["requested"]=true;checkpoint["path"]="user://private_fleet_final.save.json";
                checkpoint["simulationTime"]=sim->time;checkpoint["measuredFrames"]=frame_times.size();
                const auto serialized=sim->save().dump();
                auto file=FileAccess::open("user://private_fleet_final.save.json",FileAccess::WRITE);
                if(file.is_null())throw std::runtime_error("Cannot open private fleet final checkpoint");
                file->store_string(gs(serialized));file->flush();
                if(file->get_error()!=OK||file->get_length()!=serialized.size())throw std::runtime_error("Incomplete private fleet final checkpoint write");
                file.unref();const auto digest=utf8(FileAccess::get_sha256("user://private_fleet_final.save.json"));
                if(digest.size()!=64)throw std::runtime_error("Cannot hash private fleet final checkpoint");
                checkpoint["saved"]=true;checkpoint["bytes"]=serialized.size();checkpoint["sha256"]=digest;
            }
        }catch(const std::exception& e){checkpoint["error"]=e.what();}
        checkpoint["writeWallMs"]=double(Time::get_singleton()->get_ticks_usec()-began)/1000.;
        result["privateFleetFinalState"]=std::move(checkpoint);
    }
    save_resource_json("user://diagnostics.json",result);UtilityFunctions::print("MOONFLIGHT_DIAGNOSTICS ",gs(result.dump()));
}
void MoonFlightApp::self_test(){
    Json report=Json::object();auto require=[](bool okay,const char* message){if(!okay)throw std::runtime_error(message);};
    try{
        const auto backup=sim->save(),blueprint=editor->blueprint,project=designer->project,options=preferences;String original_page=page;
        report["privateFleetMeasurement"]=self_test_private_fleet_measurement(*this);
        report["fusionPropulsion"]=fusion_propulsion_self_test(*catalog);
        report["trussStructures"]=truss_self_test(*catalog);
        report["separation"]=separation_self_test(*catalog);
        report["chemicalUpdate"]=chemical_engine_update_self_test(this);
        report["chemicalVisuals"]=chemical_engine_visual_self_test();
        report["engineIndexing"]=engine_indexed_mesh_self_test();
        report["lunarMotion"]=verify_lunar_motion(this);
        report["plumeControls"]=plume_control_preview_self_test(this);
        report["ntrUpdate"]=ntr_update_ui_self_test(this);
        report["ntrVisuals"]=ntr_visual_self_test();
        report["ntrInterpolation"]=ntr_interpolation_self_test();
        report["assemblyPalette"]=assembly_palette_ui_self_test(this);
        report["launchFeedbackUI"]=launch_feedback_ui_self_test(this);
        report["blueprintWarningsUI"]=blueprint_warnings_ui_self_test(this);
        report["blueprintMirrorUI"]=blueprint_mirror_ui_self_test(this);
        report["hardwareUI"]=hardware_ui_self_test(this);
        report["zoomCollisionUI"]=zoom_collision_ui_self_test(this);
        report["rcsSelectionUI"]=rcs_selection_ui_self_test(this);
        report["batteryVisuals"]=battery_visual_self_test();
        report["rtgVisuals"]=rtg_visual_self_test();
        report["kkvVisuals"]=kkv_visual_self_test();
        report["vlsLoadoutUI"]=vls_loadout_ui_self_test(this);
        report["kkvControlUI"]=kkv_control_ui_self_test(*this);
        report["rcsVisuals"]=rcs_visual_self_test();
        report["ciwsVisuals"]=ciws_visual_self_test();
        report["laserVisuals"]=laser_visual_self_test();
        report["infraredVisuals"]=infrared_visual_self_test();
        report["infraredReferenceUI"]=infrared_reference_ui_self_test(this);
        report["orbitDisplay"]=orbit_display_self_test();
        report["referencePlumes"]=reference_plume_self_test();
        report["flightUpdate"]=flight_update_self_test(this);
        report["frameVisualUpdate"]=frame_visual_self_test(this);
        report["frameCones"]=frame_cone_ui_self_test(this);
        report["friendlyPilotUI"]=fleet_agent_ui_self_test(this);
        report["customCampaignUI"]=self_test_custom_campaign(*this);
        report["htmlUiRestore1"]=self_test_ui_restore1();report["assemblyRestoration"]=assembly_restore_ui_self_test(this);report["partView"]=part_view_self_test(this);report["structures"]=structures_self_test(this);
        report["settingsWindow"]=self_test_settings();report["materialPicker"]=armor_material_picker_self_test(this);
        report["armorAudio"]=armor_audio_self_test(this);
        report["laboratoryAudio"]=laboratory_audio_self_test(this);
        report["fragmentMaterials"]=fragment_material_mesh_self_test();
        report["impactSurface"]=impact_surface_mesh_self_test();
        report["impactEffects"]=impact_effect_visuals_self_test(*catalog);
        report["weaponThermalVisual"]=weapon_thermal_visual_self_test();
        report["flightHud"]=self_test_flight_hud();
        report["flightInputStorage"]=self_test_flight_input_storage(*this);
        report["designerWindow"]=designer_ui_self_test(this);
        {auto license=FileAccess::open("user://Godot-LICENSE.txt",FileAccess::WRITE);require(license.is_valid(),"Cannot save engine license");license->store_string(Engine::get_singleton()->get_license_text());Dictionary notices;notices["components"]=Engine::get_singleton()->get_copyright_info();notices["licenseTexts"]=Engine::get_singleton()->get_license_info();license=FileAccess::open("user://Godot-third-party.json",FileAccess::WRITE);require(license.is_valid(),"Cannot save engine notices");license->store_string(JSON::stringify(notices,"  "));report["engineLicenseNotices"]=true;}
        sim->paused=false;sim->advance(.05);save_resource_json("user://self_test.save.json",sim->save());sim->restore(load_resource_json("user://self_test.save.json"));report["saveRoundtrip"]=true;
        editor->set_blueprint(catalog->presets[0]);auto count=editor->blueprint["parts"].size();editor->add_part(catalog->parts.begin().key(),15,0);editor->undo();require(editor->blueprint["parts"].size()==count,"Editor undo failed");report["editorUndo"]=true;
        auto draft=make_part_project(developer_types().at(0));designer->set_project(draft);designer->execute("add_shape",{{"kind","rectangle"}});export_part_zip("user://self_test.partpack.zip");
        Ref<ZIPReader> zip;zip.instantiate();require(zip->open("user://self_test.partpack.zip")==OK,"Cannot reopen native ZIP");require(zip->get_files().size()==8,"Part ZIP must contain eight members");auto package=Json::parse(utf8(zip->read_file("part.partpack.json").get_string_from_utf8()));auto restored=import_part_package(package);require(restored["shapes"].size()==1,"Package geometry roundtrip failed");Ref<Image> image;image.instantiate();require(image->load_png_from_buffer(zip->read_file("preview.png"))==OK&&image->get_width()==512&&image->get_height()==512,"Invalid package preview PNG");require(image->load_png_from_buffer(zip->read_file("plume-spritesheet.png"))==OK&&image->get_width()==1536&&image->get_height()==768,"Invalid plume spritesheet PNG");auto sheet_manifest=Json::parse(utf8(zip->read_file("plume-spritesheet.png.json").get_string_from_utf8()));require(number(sheet_manifest,"frames")==32&&number(sheet_manifest,"columns")==8&&number(sheet_manifest,"rows")==4&&flag(sheet_manifest,"loop"),"Invalid package animation timing manifest");zip->close();report["partZipEightMembers"]=true;
        auto* temporary=memnew(Control);add_child(temporary);preferences["lengthUnit"]="mm";auto* length=spin(temporary,"X / m","qa_length",1,-5,5,.01);require(std::abs(length->get_value()-1000)<1e-8&&std::abs(canonical_input(length->get_value(),"qa_length")-1)<1e-10,"Length display changed canonical input");preferences["temperatureUnit"]="°C";auto* temperature=spin(temporary,"T / K","qa_temperature",285,3,20000,.1);require(std::abs(temperature->get_value()-11.85)<1e-8&&std::abs(canonical_input(temperature->get_value(),"qa_temperature")-285)<1e-10,"Temperature input conversion failed");temporary->queue_free();preferences=options;report["canonicalDisplayInputs"]=true;
        page="flight";sim->paused=false;sim->engine_latched=false;flight_keys.clear();translation_mode=false;
        auto send_key=[&](Key code,bool pressed){Ref<InputEventKey> key;key.instantiate();key->set_physical_keycode(code);key->set_pressed(pressed);_unhandled_input(key);};
        send_key(KEY_A,true);send_key(KEY_D,true);require(sim->input_turn==0,"Opposing turn keys must cancel");send_key(KEY_A,false);require(sim->input_turn==-1,"Releasing one turn key must retain the other");send_key(KEY_D,false);
        send_key(KEY_W,true);require(sim->engine_latched,"Held W must burn");send_key(KEY_W,false);require(!sim->engine_latched,"Releasing W must stop held burn");sim->engine_latched=true;send_key(KEY_W,true);send_key(KEY_W,false);require(sim->engine_latched,"Held W must preserve a prior engine latch");sim->engine_latched=false;
        send_key(KEY_I,true);require(sim->input_axial==0,"Translation keys require translation mode");send_key(KEY_I,false);translation_mode=true;send_key(KEY_I,true);send_key(KEY_K,true);require(sim->input_axial==0,"Opposing translation keys must cancel");send_key(KEY_K,false);require(sim->input_axial==1,"Remaining translation key stays active");_notification(NOTIFICATION_WM_WINDOW_FOCUS_OUT);require(sim->input_axial==0&&sim->input_turn==0&&flight_keys.empty(),"Window focus loss clears held controls");report["flightHeldControls"]=true;
        map_view=true;map_focus="moon";camera={12,34};span_km=6000;sync_scene();auto saved_scene=sim->scene_state();map_focus="earth";translation_mode=false;camera={};sync_scene(true);require(map_focus=="moon"&&translation_mode&&std::abs(camera.x-12)<1e-7&&std::abs(camera.y-34)<1e-7,"Map focus/pan/translation scene restore");report["mapFocusRoundtrip"]=true;
        sim->nodes=Json::array();navigation_action("add");require(sim->nodes.size()==1,"Navigation add action");numeric_changed(25,"navigation/prograde");require(std::abs(number(sim->nodes[0],"prograde")-25)<1e-8,"Navigation native numeric route");action("execute");require(sim->executing&&flag(maneuver_plan(*sim->player()),"active"),"Global execute routes canonical manual nodes");navigation_action("stop");navigation_action("delete");require(sim->nodes.empty(),"Navigation delete action");report["navigationControls"]=true;
        Json cross_body={{"nodes",Json::array({Json{{"id","n9"},{"time",sim->time+120.},{"prograde",0.},{"radial",0.},{"state","pending"},{"deliveredX",0.},{"deliveredY",0.},{"committed",false},{"anchor",Json{{"body","mars"},{"epoch",sim->time},{"x",1000.},{"y",0.},{"vx",0.},{"vy",1.},{"period",nullptr}}}}})},{"active",false},{"selectedId","n9"},{"status","cross-body"}};
        auto cross_normalized=normalize_maneuver_plan(cross_body,sim->player()->state);require(text(cross_normalized["nodes"][0]["anchor"],"body")=="mars","Maneuver anchors accept any registered celestial body");
        send_key(KEY_F2,true);require(bool(get_meta("cinematic_clear_screen",false)),"F2 enables cinematic clear-screen mode");send_key(KEY_F2,false);send_key(KEY_F2,true);require(!bool(get_meta("cinematic_clear_screen",false)),"F2 toggles cinematic clear-screen mode off");send_key(KEY_F2,false);report["navigationControls"]=true;report["maneuverCrossBodyAndClearScreen"]=true;
        set_meta("designer_initialized",true);set_meta("designer_gate",false);designer->set_project(make_part_project("structure"));designer->execute("add_shape",{{"kind","rectangle"}});designer_action("convert_polygon");design_scale=100;design_pan={};canvas->set_size({800,600});
        auto geometry=designer->project;auto vertex=geometry["shapes"][0]["rings"][0][0];auto& shape=geometry["shapes"][0];auto point=rotate({number(vertex,"x")*number(shape,"w"),number(vertex,"y")*number(shape,"h")},number(shape,"rotation")*PI/180)+Vec2d{number(shape,"x"),number(shape,"y")};Vector2 at{400+float(point.x*100),300+float(point.y*100)};
        auto mouse=[&](Vector2 position,bool pressed){Ref<InputEventMouseButton> event;event.instantiate();event->set_button_index(MOUSE_BUTTON_LEFT);event->set_position(position);event->set_pressed(pressed);designer_input(canvas,"designer_geometry",event);};
        mouse(at,true);Ref<InputEventMouseMotion> motion;motion.instantiate();motion->set_position(at+Vector2(8,8));designer_input(canvas,"designer_geometry",motion);mouse(at+Vector2(8,8),false);require(designer->project!=geometry,"Vertex drag changes geometry");designer->undo();require(designer->project==geometry,"Vertex drag is one undo transaction");
        designer_action("tool:knife");mouse({400,200},true);mouse({400,400},false);require(designer->project["shapes"].size()==2,"Native knife pointer interaction");designer->undo();require(designer->project==geometry,"Knife undo restores original geometry");
        auto bindings=default_shortcuts();bindings["rectangle"]="Alt+Digit2";designer->execute("set_shortcuts",{{"shortcuts",bindings}});Ref<InputEventKey> shortcut;shortcut.instantiate();shortcut->set_physical_keycode(KEY_2);shortcut->set_alt_pressed(true);shortcut->set_pressed(true);designer_input(canvas,"designer_geometry",shortcut);require(String(get_meta("designer_tool"))=="rectangle","Custom shortcut dispatch uses project bindings");designer_action("shortcut_capture:fit");shortcut->set_physical_keycode(KEY_F6);shortcut->set_alt_pressed(false);designer_input(canvas,"designer_geometry",shortcut);require(text(designer->project["shortcuts"],"fit")=="F6","Native shortcut capture");report["designerPointerAndShortcuts"]=true;
        report["f3DebugOverlay"]=debug_overlay_self_test(*this);
        Json pages=Json::array();for(const char* name:{"menu","start","assembly","designer","lab","settings","materials","flight"}){page=name;rebuild();pages.push_back(name);}for(const char* tab:{"parts","weapons","navigation","sensors"}){flight_drawer=tab;rebuild();}flight_drawer="";report["nativePages"]=pages;
        editor->set_blueprint(blueprint);designer->set_project(project);sim->restore(backup);sync_scene(true);page=original_page;rebuild();report["parts"]=catalog->parts.size();report["materials"]=catalog->materials.size();report["passed"]=true;save_resource_json("user://self_test.json",report);UtilityFunctions::print("MOONFLIGHT_SELF_TEST ",gs(report.dump()));
    }catch(const std::exception& e){report["passed"]=false;report["error"]=e.what();save_resource_json("user://self_test.json",report);UtilityFunctions::printerr("MOONFLIGHT_SELF_TEST ",gs(report.dump()));get_tree()->quit(2);}
}
}

