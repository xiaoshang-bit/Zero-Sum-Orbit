#pragma once
#include "core/common.hpp"
#include "core/flight_zoom_motion.hpp"
#include "ui/flight_optical_frame.hpp"
#include <future>
#include <atomic>
#include <set>
#include "core/catalog.hpp"
#include "core/simulation.hpp"
#include "core/tracking.hpp"
#include "core/editing.hpp"
#include "core/packages.hpp"
#include "godot/runtime_probe.hpp"
#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/spin_box.hpp>
#include <godot_cpp/classes/text_edit.hpp>
#include <godot_cpp/classes/file_dialog.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/input_event.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <deque>
#include <set>

namespace moonflight {class Catalog;class Simulation;class BlueprintEditor;class PartProjectEditor;class LaboratorySession;}
namespace godot {
void celestial_planet_cleanup();
void clear_part_visual_cache();
void clear_designer_visual_cache();
void clear_sensor_visual_cache();
class MoonFlightApp;class MoonFlightCanvas;
struct DebugOverlayState;
class FlightOpticalScene;
class ProgressBar;class SubViewport;
bool assembly_workspace_input(MoonFlightApp*,MoonFlightCanvas*,const Ref<InputEvent>&);
void draw_assembly_workspace_overlay(MoonFlightApp*,MoonFlightCanvas*);
class MoonFlightCanvas : public Control {
    GDCLASS(MoonFlightCanvas,Control)
protected: static void _bind_methods() {}
public:
    ~MoonFlightCanvas();
    std::vector<RID> designer_material_items;
    size_t designer_material_item_cursor=0;
    std::vector<RID> celestial_planet_items;
    size_t celestial_planet_item_cursor=0;
    MoonFlightApp* app=nullptr;
    String context;
    bool first_draw=true;
    MoonFlightCanvas* render_target=nullptr;
    std::vector<std::vector<moonflight::Vec2d>> orbit_preview;
    struct ContactOrbit {std::string key;moonflight::OrbitPath path;bool friendly=false;};
    std::vector<ContactOrbit> contact_orbits;
    uint64_t orbit_refresh_us=0;
    struct ShadowOccluder {std::string id;std::vector<std::vector<moonflight::Vec2d>> rings;double lo=0,hi=0,bottom=0,top=0;};
    struct ShadowGeometry {std::vector<ShadowOccluder> occluders;uint64_t used=0;size_t bytes=0;};
    std::map<std::string,ShadowGeometry> shadow_geometry_cache;
    const std::vector<ShadowOccluder>* shadow_occluders=nullptr;
    size_t shadow_cache_bytes=0;
    uint64_t shadow_use_serial=0;
    struct SilhouetteRing {Ref<ArrayMesh> fill;PackedVector2Array outline;};
    struct SilhouetteGeometry {std::vector<SilhouetteRing> rings;size_t bytes=0;uint64_t used=0;};
    std::map<std::string,SilhouetteGeometry> silhouette_cache;
    size_t silhouette_cache_bytes=0;uint64_t silhouette_use_serial=0;
    std::string shadow_key;
    moonflight::Vec2d shadow_sun{1,0};
    const moonflight::Json* lighting_parts=nullptr;
    moonflight::State lighting_state;
    moonflight::Vec2d lighting_com;
    // CanvasItem retains mesh RIDs in its draw list. Keep the corresponding
    // resources alive even if the shared geometry LRU evicts them meanwhile.
    std::vector<Ref<ArrayMesh>> part_visual_meshes;
    int effect_particle_count=0;
    moonflight::FlightOpticalFrame optical_frame;
    std::vector<Ref<ArrayMesh>> effect_meshes;
    struct ProjectilePointBatch {RID instances;int capacity=0;PackedFloat32Array buffer;};
    RID projectile_canvas_item;
    RID tactical_overlay_item;
    Ref<ArrayMesh> projectile_point_mesh;
    Ref<ArrayMesh> projectile_trail_mesh;
    std::vector<ProjectilePointBatch> projectile_point_batches;
    Ref<ArrayMesh> background_star_mesh;
    Vector2 background_star_size;
    moonflight::Json blueprint_preview_parts;
    moonflight::Json effect_counts=moonflight::Json::object();
    void _draw() override;
    void _gui_input(const Ref<InputEvent>& event) override;
};

class MoonFlightApp : public Control {
    GDCLASS(MoonFlightApp,Control)
protected: static void _bind_methods();
public:
    void show_contact_menu(String key,Vector2 position,MoonFlightCanvas* source=nullptr);
    void update_contact_menu();
    void close_contact_menu();
    std::unique_ptr<moonflight::Catalog> catalog;
    std::unique_ptr<moonflight::Simulation> sim;
    std::unique_ptr<moonflight::BlueprintEditor> editor;
    std::unique_ptr<moonflight::PartProjectEditor> designer;
    std::unique_ptr<moonflight::diagnostics::RuntimeProbe> runtime_probe;
    std::unique_ptr<DebugOverlayState> debug_overlay;
    Ref<Font> ui_font;
    Ref<Font> menu_title_font;
    Ref<Texture2D> earth_texture,moon_texture,earth_clouds_texture;
    Vector2 celestial_pointer;
    bool celestial_pointer_valid=false;
    std::map<std::string,Ref<Texture2D>> planet_texture_levels;
    std::deque<std::string> planet_texture_lru;
    std::map<std::string,size_t> planet_texture_entry_bytes;
    std::set<std::string> planet_texture_loading;
    size_t planet_texture_resident_bytes=0;
    // Keep the 14 reference bodies plus Earth night/cloud and Saturn ring
    // layers resident, but bound the high-resolution tiers by actual bytes.
    // 900 MiB allows an 8K planet (with mips) plus several 4K/2K layers while
    // preventing a full-map sweep from retaining every 8K texture at once.
    size_t planet_texture_budget=24;
    // Earth alone needs three 8K layers (surface, night, clouds) at extreme
    // close range.  A 2 GiB budget holds that working set plus other 4K/2K
    // bodies without reloading the same 8K texture every frame.
    size_t planet_texture_budget_bytes=2048ull*1024ull*1024ull;
    Control *screen=nullptr,*hud=nullptr,*drawer=nullptr;
    MoonFlightCanvas *canvas=nullptr;
    Label *status_label=nullptr,*telemetry=nullptr,*selection_label=nullptr,*runtime_label=nullptr,*flight_detail=nullptr;
    OptionButton *part_picker=nullptr,*preset_picker=nullptr,*target_picker=nullptr,*material_picker=nullptr,*language_picker=nullptr;
    SpinBox *property_x=nullptr,*property_y=nullptr,*property_angle=nullptr,*property_width=nullptr,*property_height=nullptr;
    TextEdit *json_editor=nullptr,*lab_output=nullptr;
    FileDialog *file_dialog=nullptr;
    String page="menu",file_action,language="zh-CN";
    String flight_drawer;
    std::string flight_part_id;
    std::string selected_kkv_key;
    double kkv_link_lost_elapsed=0.;
    double hit_shake_energy=0.,hit_shake_clock=0.,hit_shake_last_event_t=-1e9;
    size_t hit_shake_event_count=0;
    Vector2 hit_shake_offset;
    std::vector<std::string> flight_part_ids,flight_target_keys;
    bool refitting=false;
    bool translation_mode=false;
    std::string map_focus="earth";
    // Keep one inertial map reference for the whole zoom/pan session.
    mutable moonflight::Vec2d map_reference_origin{};
    mutable std::string map_reference_body_id;
    mutable bool map_reference_locked=false;
    mutable bool map_reference_last_map_view=false;
    std::set<int64_t> flight_keys;
    double transfer_seconds=3600;
    bool refreshing=false,started=false,map_view=false,dragging=false,pan_drag=false,paused_before_menu=true;
    // Assembly: a click only selects, parts move once the pointer passes the drag
    // threshold; palette parts are dragged out of the library instead of clicked.
    Vector2 assembly_press_at;
    bool assembly_move_started=false;
    String assembly_palette_type;
    Vector2 assembly_palette_press,assembly_palette_pointer;
    double span_km=23000,ship_scale=35,design_scale=52,ui_timer=0,run_elapsed=0,benchmark_seconds=0;
    moonflight::FlightZoomMotion flight_zoom_motion;
    std::string zoom_observer;
    uint64_t zoom_animation_frames=0;
    double zoom_min_ppm=0,zoom_max_ppm=0,zoom_largest_frame_ratio=1;
    void advance_flight_zoom(double seconds);
    double last_physics_ms=0,last_draw_ms=0;
    double last_process_ms=0,last_nonphysics_ms=0,last_telemetry_update_ms=0,last_demand_charts_ms=0;
    double preview_redraw_timer=0,health_timer=0,resize_timer=0;
    bool resize_pending=false,window_focused=true,benchmark_redraw=false;
    bool startup_loading=false;
    int startup_stage=0,startup_presented_frames=0;
    size_t startup_preload_index=0;
    uint64_t startup_draw_serial=0;
    Control* startup_overlay=nullptr;
    Label* startup_status=nullptr;
    ProgressBar* startup_progress=nullptr;
    SubViewport* startup_viewport=nullptr;
    MoonFlightCanvas* startup_material_canvas=nullptr;
    moonflight::Json startup_preload_jobs=moonflight::Json::array();
    String startup_destination="menu";
    int diagnostic_frame_limit=0;
    uint64_t rebuild_count=0,process_count=0;
    uint64_t render_pre_draw_count=0,render_post_draw_count=0,render_started_us=0;
    double last_render_signal_ms=0,peak_frame_ms=0;
    Vector2 layout_size;
    moonflight::Json canvas_draw_counts=moonflight::Json::object();
    moonflight::Json canvas_draw_timings=moonflight::Json::object();
    moonflight::Vec2d camera,design_pan,last_mouse;
    moonflight::Json lab_parameters,developer_project,preferences;
    moonflight::Json armor_material_comparisons=moonflight::Json::object();
    std::shared_ptr<moonflight::LaboratorySession> lab_session;
    std::future<moonflight::Json> lab_job;std::shared_ptr<std::atomic<bool>> lab_cancel;
    double lab_elapsed=0;bool lab_running=false;
    std::vector<std::string> palette_ids,target_ids,material_ids,preset_names;
    std::vector<std::string> save_paths,imported_save_paths;
    std::deque<double> frame_times;
    struct CombatFrameSample {double frame_ms,physics_ms,draw_ms,simulation_delta,simulation_time;size_t ships,projectiles,debris,beams,original_ships_alive,original_ships_armed;bool limited;std::array<double,7> simulation_ms;std::array<double,5> systems_ms;std::array<double,7> combat_totals;
        double measured_wall_s,warp,pixels_per_m,pan_x,pan_y;bool paused,focused;int frame_limit;int64_t consumed_wheel,consumed_pan,issued_inputs;
        std::array<size_t,2> side_alive{},side_armed{};std::array<std::array<double,9>,2> side_events{};std::array<double,5> previous_visible{};
    };
    std::vector<CombatFrameSample> combat_frame_samples;
    moonflight::Json process_phase_profile=moonflight::Json::object();
    String message="";
    MoonFlightApp();
    ~MoonFlightApp();
    void _ready() override;
    void initialize_runtime();
    void announce_runtime_ready();
    void begin_startup_loading();
    void process_startup_loading();
    void draw_startup_materials(MoonFlightCanvas* view);
    void _process(double dt) override;
    void _unhandled_input(const Ref<InputEvent>& event) override;
    void toggle_clear_screen();
    void _input(const Ref<InputEvent>& event) override;
    void _notification(int what);
    void navigate(String destination);
    void action(String command);
    void numeric_changed(double value,String field);
    void option_changed(int64_t index,String field);
    void path_selected(String path);
    void show_file(String operation,bool save);
    void show_message(String text);
    void build_menu();
    void build_start();
    void build_savegames();
    void build_blueprints();
    void fit_assembly_view();
    void refresh_save_files();
    bool menu_action(String command);
    void return_to_previous_page();
    void draw_menu_backdrop(MoonFlightCanvas* view);
    void build_flight();
    void update_flight_hud();
    void update_flight_coast_warp();
    void build_flight_control_panel(Control* parent);
    void build_flight_sensor_windows();
    void build_flight_drawer();
    void select_flight_part(String id);
    void build_demand_charts(Control* parent,bool actual);
    void draw_demand_chart(MoonFlightCanvas* view);
    void update_demand_charts();
    void draw_planet_lighting(MoonFlightCanvas* view,const std::string& id,Vector2 center,double radius);
    void draw_rotating_planet(MoonFlightCanvas* view,const std::string& id,Vector2 center,double radius);
    void draw_celestial_map(MoonFlightCanvas* view);
    void build_celestial_map_controls(Control* parent,Vector2 at,Vector2 size);
    void celestial_map_choose(int index);
    bool celestial_map_action(const std::string& command);
    bool celestial_map_click(MoonFlightCanvas* view,Vector2 pointer,bool focus);
    double celestial_map_span(const std::string& id) const;
    double celestial_map_min_span() const;
    double celestial_map_limit() const;
    void draw_celestial_system(MoonFlightCanvas* view);
    void draw_solar_system(MoonFlightCanvas* view);
    void prepare_ship_lighting(MoonFlightCanvas* view,const moonflight::Json& parts,const moonflight::State* state,bool build_shadows=true);
    void draw_ship_exhaust(MoonFlightCanvas* view,const moonflight::Ship& ship,Vector2 origin,double scale);
    bool flight_action(String command);
    bool flight_numeric(double value,String field);
    bool flight_option(int64_t index,String field);
    void update_flight_detail();
    void refresh_attitude_controls();
    void update_flight_keys();
    void build_navigation_panel(Control* parent);
    void navigation_action(String command);
    void navigation_numeric(double value,String field);
    void navigation_option(int64_t index,String field);
    void update_navigation_panel();
    void draw_navigation_overlay(MoonFlightCanvas* view);
    bool canvas_navigation_input(MoonFlightCanvas* view,const Ref<InputEvent>& event);
    void sync_scene(bool restore=false);
    void enter_player_map();
    std::string map_frame_body() const;
    moonflight::Vec2d map_reference() const;
    void build_assembly_inspector(Control* parent);
    void build_assembly_armor(Control* parent,const moonflight::Json& part);
    void draw_assembly_armor(MoonFlightCanvas* view);
    void draw_part_effects(MoonFlightCanvas* view,const moonflight::Json& parts,Vector2 origin,double scale,double angle,double time);
    void draw_damage_debris(MoonFlightCanvas* view,const moonflight::Json& debris,Vector2 center,double scale,moonflight::Vec2d base,double time,const FlightOpticalScene* optical=nullptr);
    void draw_burst_effects(MoonFlightCanvas* view,const moonflight::Json& events,Vector2 center,double scale,moonflight::Vec2d base,double time,const FlightOpticalScene* optical=nullptr);
    void draw_laser_effects(MoonFlightCanvas* view,const moonflight::Json& beams,Vector2 center,double scale,moonflight::Vec2d base,double time,const FlightOpticalScene* optical=nullptr);
    void refresh_assembly_armor();
    bool assembly_armor_action(String command);
    bool assembly_action(String command);
    bool assembly_numeric(double value,String field);
    bool assembly_option(int64_t index,String field);
    void refresh_assembly_inspector();
    void assembly_name_changed(String value);
    void assembly_category_changed(String category);
    void assembly_palette_hover(String type_id);
    void assembly_palette_input(const Ref<InputEvent>& event,String type_id);
    void refresh_assembly_preview();
    void build_assembly();
    void build_lab();
    void build_laboratory_workspace();
    void laboratory_action(String command);
    void update_laboratory(double dt);
    void cancel_laboratory();
    void invalidate_laboratory();
    void laboratory_numeric(double value,String field);
    void laboratory_option(int64_t index,String field);
    void draw_laboratory(MoonFlightCanvas* view,String context);
    void laboratory_input(MoonFlightCanvas* view,String context,const Ref<InputEvent>& event);
    void build_designer();
    void build_designer_workspace();
    void designer_action(String command);
    void designer_numeric(double value,String field);
    void designer_option(int64_t index,String field);
    void draw_designer(MoonFlightCanvas* view,String context);
    void designer_input(MoonFlightCanvas* view,String context,const Ref<InputEvent>& event);
    void build_materials();
    void build_settings();
    bool settings_action(String command);
    bool settings_option(int64_t index,String field);
    void settings_toggle(bool enabled,String field);
    bool settings_path_selected(String path);
    void apply_render_preferences();
    Ref<Texture2D> planet_texture(const std::string& body_id,double radius);
    void capture_ui_frame();
    void build_help();
    void rebuild();
    void apply_frame_policy();
    void record_runtime_health(String stage);
    void start_runtime_probe();
    void probe_event(const std::string& name,const moonflight::Json& fields=moonflight::Json::object());
    void probe_phase(const std::string& name);
    void probe_render_pre_draw();
    void probe_render_post_draw();
    void update_telemetry();
    void update_properties();
    void apply_json();
    void export_part_zip(String path);
    void save_preferences();
    void write_diagnostics();
    void self_test();
    moonflight::Json self_test_ui_restore1();
    moonflight::Json self_test_settings();
    moonflight::Json self_test_flight_hud();
    void draw_canvas(MoonFlightCanvas* view,String context);
    void draw_sensor_scope(MoonFlightCanvas* view,String context);
    void sensor_scope_input(MoonFlightCanvas* view,String context,const Ref<InputEvent>& event);
    void canvas_input(MoonFlightCanvas* view,String context,const Ref<InputEvent>& event);
    void draw_ship(MoonFlightCanvas* view,const moonflight::Json& parts,Vector2 center,double scale,double angle,bool selected=false,const moonflight::State* lighting_state=nullptr,const moonflight::Vec2d* precise_center=nullptr);
    void draw_part_detail(MoonFlightCanvas* view,const moonflight::Json& part,Vector2 center,double scale,double ship_angle,bool frame_rear=false,const moonflight::Vec2d* precise_center=nullptr);
    String tr_text(const std::string& text) const;
    String unit_value(double value,const std::string& unit,int digits=2) const;
    String money_value(double usd) const;
    std::string chosen_unit(const std::string& base) const;
    double convert_unit(double value,const std::string& from,const std::string& to) const;
    double canonical_input(double value,String field) const;
    void set_spin_canonical(SpinBox* spin,String field,double value);
    Label* label(Control* parent,String text,int font_size=16);
    Button* button(Control* parent,String text,String command,Vector2 minimum={0,38});
    OptionButton* option(Control* parent,String field);
    SpinBox* spin(Control* parent,String label,String field,double value,double minimum,double maximum,double step);
    Control* panel(Control* parent,Vector2 position,Vector2 size);
    MoonFlightCanvas* make_canvas(Control* parent,String context);
    void place(Control* control,Vector2 pos,Vector2 size);
};
}
