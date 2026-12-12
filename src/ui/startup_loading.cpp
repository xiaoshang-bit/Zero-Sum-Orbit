#include "atomic_print.hpp"
#include "lunar_palette.hpp"
#include "godot/app.hpp"
#include "core/version.hpp"
#include "core/armor_frame.hpp"
#include "core/tank_materials.hpp"
#include "core/weapon_thermal.hpp"
#include "exhaust_visual_mesh.hpp"
#include "armor_audio.hpp"
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/panel.hpp>
#include <godot_cpp/classes/progress_bar.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/sub_viewport.hpp>
#include <godot_cpp/classes/system_font.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <stdexcept>

using namespace moonflight;
namespace godot {
void prewarm_projectile_multimesh(MoonFlightCanvas* view);
namespace {
String u(const std::string& text){return String::utf8(text.c_str());}
void progress(MoonFlightApp& app,double value,const String& caption){
    app.startup_progress->set_value(value);app.startup_status->set_text(caption);
    app.set_meta("startup_progress",value);app.probe_phase("startup-loading");
    app.probe_event("startup_progress",{{"percent",value},{"caption",caption.utf8().get_data()}});
}
// A one-shot viewport update can go unacknowledged while a window changes
// visibility. Re-submit the same batch after a quiet interval. Only the
// normal post-draw and batch-index checks are allowed to advance progress.
void retry_loading_frame(MoonFlightApp& app) {
    const auto now=int64_t(Time::get_singleton()->get_ticks_usec());
    const auto waiting=int64_t(app.get_meta("startup_frame_wait_usec",int64_t(0)));
    if(!waiting || now-waiting>=500000) {
        app.set_meta("startup_frame_wait_usec",now);
        if(!waiting || !DisplayServer::get_singleton()->window_can_draw()) return;
        if(app.startup_stage==2 && app.startup_viewport && app.startup_material_canvas) {
            app.startup_material_canvas->queue_redraw();
            app.startup_viewport->set_update_mode(SubViewport::UPDATE_ONCE);
        }
        RenderingServer::get_singleton()->force_draw(true,0.);
    }
}
void collect_jobs(MoonFlightApp& app){
    for(const auto& item:app.catalog->parts.items()){
        auto part=app.catalog->default_part(item.key(),"preload-"+item.key());
        if(is_armor_frame(part)){
            auto host=app.catalog->default_part("tank-small","preload-frame-host");fit_armor_frame(*app.catalog,part,host);
            app.startup_preload_jobs.push_back(Json::array({host,part}));
            part["frameVisualStyle"]="diagonal-brace";app.startup_preload_jobs.push_back(Json::array({host,part}));part.erase("frameVisualStyle");
            part["armor"]=Json::array({{{"id","preload-armor"},{"materialId","M-14"},{"thicknessMm",5},{"gapMm",0}}});
            app.startup_preload_jobs.push_back(Json::array({host,part}));
        }else app.startup_preload_jobs.push_back(Json::array({part}));
        if(text(app.catalog->definition(part),"category")=="thermal")for(auto material:{"al-black","al-polished","graphene-tube","nb-zr","graphite-copper"}){
            part["radiatorMaterialId"]=material;part["temperatureK"]=1000.;app.startup_preload_jobs.push_back(Json::array({part}));
        }
    }
    for(const auto& material:tank_material_options()){
        auto part=app.catalog->default_part("tank-small","preload-tank");part["tankMaterial"]=text(material,"id");app.startup_preload_jobs.push_back(Json::array({part}));
    }
    // Intact blueprint previews do not exercise flight emission or fractured
    // meshes. Submit a bounded representative of every actual surface layout
    // while the loading screen is visible, including glass and local heat.
    for(const auto* type:{"tank-small","crew-cabin","solar-panel","radiator-panel","structural-side-plate","engine-chemical-rs25","rcs-hydrazine-180mm","battery-5kwh","gun-ciws-1130","gun-ciws-phalanx","gun-ciws-millennium","gun-ciws-kashtan","gun-railgun-sniper","laser-sphere-small","vls-small","generator-rtg-050","ir-optical-small"}){
        if(!app.catalog->parts.contains(type))continue;
        auto part=app.catalog->default_part(type,std::string("preload-combat-")+type);const auto& def=app.catalog->definition(part);
        const double w=number(def,"width"),h=number(def,"height");
        part["cppPreloadFlight"]=true;part["temperatureK"]=1400.;part["engineBodyTemperatureK"]=1100.;part["nozzleTemperatureK"]=1700.;
        if(weapon_thermal_active(def))part["weaponLocalExcessJ"]=weapon_thermal_capacity(part,def)*weapon_local_fraction(def)*200.;
        app.startup_preload_jobs.push_back(Json::array({part}));
        part["health"]=std::max(.1,number(def,"hp",100.)*.7);
        part["cppImpactSites"]=Json::array({{{"x",w*.08},{"y",h*.05},{"radiusM",std::min(w,h)*.075},{"penetrated",true},{"kind","impact"},{"face","front"},{"energyJ",20000.},{"timeS",0.}}});
        app.startup_preload_jobs.push_back(Json::array({part}));
        part["cppFragmentClip"]=Json::array({{{"x",-w*.45},{"y",-h*.43}},{{"x",w*.38},{"y",-h*.26}},{{"x",w*.32},{"y",h*.37}},{{"x",-w*.25},{"y",h*.42}}});
        part["cppFragmentSurfaceOnly"]=true;
        app.startup_preload_jobs.push_back(Json::array({part}));
    }
    auto frame=app.catalog->default_part("armor-frame","preload-hot-armor");auto host=app.catalog->default_part("tank-small","preload-hot-armor-host");fit_armor_frame(*app.catalog,frame,host);
    frame["cppPreloadFlight"]=true;frame["temperatureK"]=1400.;frame["armor"]=Json::array({{{"id","preload-hot-layer"},{"materialId","M-14"},{"thicknessMm",5},{"gapMm",0}}});
    armor_frame_damage(frame,{0,number(app.catalog->definition(frame),"height")*.5},.12,.5);
    app.startup_preload_jobs.push_back(Json::array({frame}));
}
}
void MoonFlightApp::announce_runtime_ready(){
    probe_event("ready",{{"parts",catalog->parts.size()},{"materials",catalog->materials.size()},{"preloadedJobs",startup_preload_index}});
    UtilityFunctions::print("MOONFLIGHT_CPP_READY parts=",catalog->parts.size()," materials=",catalog->materials.size()," version=",APP_VERSION);
}
namespace {
void startup_print(Control* panel){
    const Vector2 size=panel->get_size();
    const Vector2 mark(size.x*.5f,size.y*.54f-154);
    const float width=std::min(480.f,size.x-80.f);
    using namespace lunar_palette;
    atomic_print::stripe(panel,{},size.x,6);
    atomic_print::insignia(panel,mark,38,color(paper),color(orange));
    for(float sign:{-1.f,1.f}){
        panel->draw_line(mark+Vector2(sign*55,0),mark+Vector2(sign*width*.5f,0),color(edge),1);
        panel->draw_circle(mark+Vector2(sign*55,0),3,color(orange),true,-1,true);
    }
    for(int i=0;i<=40;++i)
        panel->draw_rect({std::round((size.x-width)*.5f+i*width/40),size.y*.54f+72,1.f,i%5?4.f:9.f},color(edge));
}
}
void MoonFlightApp::begin_startup_loading(){
    startup_loading=true;startup_stage=0;startup_presented_frames=0;startup_preload_index=0;
    set_meta("startup_loading",true);set_meta("startup_started_usec",int64_t(Time::get_singleton()->get_ticks_usec()));
    auto* rendering=RenderingServer::get_singleton();auto post=callable_mp(this,&MoonFlightApp::probe_render_post_draw);
    if(!rendering->is_connected("frame_post_draw",post))rendering->connect("frame_post_draw",post);
    auto* overlay=memnew(Panel);add_child(overlay);startup_overlay=overlay;overlay->set_name("StartupLoadingOverlay");overlay->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);overlay->set_z_index(1000);overlay->set_mouse_filter(Control::MOUSE_FILTER_STOP);
    overlay->connect("draw",callable_mp_static(&startup_print).bind(overlay));
    Ref<StyleBoxFlat> background;background.instantiate();background->set_bg_color(Color::html(lunar_palette::background));overlay->add_theme_stylebox_override("panel",background);
    Ref<SystemFont> font;font.instantiate();PackedStringArray names;names.push_back("Microsoft YaHei UI");font->set_font_names(names);font->set_font_weight(700);
    auto* overline=label(overlay,"Z E R O - S U M   O R B I T     /     2 0 3 0",12);overline->set_name("StartupSystemId");overline->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);overline->add_theme_color_override("font_color",Color::html(lunar_palette::cream));
    auto* title=label(overlay,u(APP_NAME),38);title->set_name("StartupLoadingTitle");title->add_theme_font_override("font",font);title->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);
    startup_status=label(overlay,u("正在启动……"),15);startup_status->set_name("StartupLoadingStatus");startup_status->add_theme_font_override("font",font);startup_status->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);
    startup_progress=memnew(ProgressBar);overlay->add_child(startup_progress);startup_progress->set_name("StartupLoadingProgress");startup_progress->set_max(100);startup_progress->set_show_percentage(false);startup_progress->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    startup_status->add_theme_color_override("font_color",Color::html(lunar_palette::muted));
    for(auto style:{"background","fill"}){Ref<StyleBoxFlat> box;box.instantiate();box->set_bg_color(Color::html(String(style)=="fill"?lunar_palette::fill:lunar_palette::edge_soft));box->set_corner_radius_all(0);startup_progress->add_theme_stylebox_override(style,box);}
    progress(*this,0,u("正在启动……"));set_process(true);
}
void MoonFlightApp::process_startup_loading(){
    const auto size=get_size();const float width=std::min(480.f,std::max(240.f,size.x-80));
    if(auto* overline=Object::cast_to<Control>(startup_overlay->find_child("StartupSystemId",false,false)))place(overline,{(size.x-width)/2,size.y*.54f-87},{width,24});
    if(auto* title=Object::cast_to<Control>(startup_overlay->find_child("StartupLoadingTitle",false,false)))place(title,{(size.x-width)/2,size.y*.54f-58},{width,52});
    place(startup_status,{(size.x-width)/2,size.y*.54f+8},{width,34});place(startup_progress,{(size.x-width)/2,size.y*.54f+57},{width,8});
    try{
        if(startup_stage==0){if(++startup_presented_frames<2)return;progress(*this,5,u("正在读取零件、材料与舰船数据"));startup_stage=1;return;}
        if(startup_stage==1){
            initialize_runtime();if(!bool(get_meta("runtime_initialization_succeeded",false))||!sim||!editor||!catalog)throw std::runtime_error("启动资源初始化失败");
            startup_destination=page;
            // Prewarming temporarily replaces the UI tree. Preserve an initial
            // contact selection just like the requested initial page, then
            // restore it through the normal menu route on the final canvas.
            if(page=="flight")set_meta("startup_contact_key",String(get_meta("flight_contact_key",String())));
            collect_jobs(*this);page="assembly";rebuild();
            progress(*this,20,u("正在准备蓝图与程序材质"));
            startup_viewport=memnew(SubViewport);add_child(startup_viewport);startup_viewport->set_size({512,320});startup_viewport->set_disable_3d(true);startup_viewport->set_transparent_background(true);
            startup_material_canvas=memnew(MoonFlightCanvas);startup_viewport->add_child(startup_material_canvas);startup_material_canvas->app=this;startup_material_canvas->context="startup_materials";startup_material_canvas->set_size({512,320});startup_material_canvas->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
            startup_viewport->set_update_mode(SubViewport::UPDATE_ONCE);startup_draw_serial=render_post_draw_count;startup_stage=2;return;
        }
        if(startup_stage==2){
            // Count an item only after its actual canvas submission was drawn.
            if(render_post_draw_count<=startup_draw_serial||number(startup_material_canvas->effect_counts,"preloadIndex",-1)!=double(startup_preload_index)){retry_loading_frame(*this);return;}
            set_meta("startup_frame_wait_usec",int64_t(0));
            if(bool(get_meta("capture_startup_loading",false))&&startup_preload_index>=4&&!bool(get_meta("startup_loading_captured",false))&&has_meta("capture_ui_path")){
                String path=String(get_meta("capture_ui_path")).get_basename()+"-startup.png";
                Ref<Texture2D> texture=get_viewport()->call("get_texture");auto image=texture.is_valid()?texture->get_image():Ref<Image>();if(image.is_null()||image->save_png(path)!=OK)throw std::runtime_error("Cannot save explicit loading-screen capture");
                UtilityFunctions::print("MOONFLIGHT_STARTUP_CAPTURE ",u(Json{{"path",path.utf8().get_data()},{"progress",startup_progress->get_value()},{"completed",startup_preload_index},{"total",startup_preload_jobs.size()}}.dump()));
                set_meta("startup_loading_captured",true);
            }
            const size_t drawn=size_t(number(startup_material_canvas->effect_counts,"preloadCount"));
            if(drawn==0||drawn>4||startup_preload_index+drawn>startup_preload_jobs.size())throw std::runtime_error("Invalid startup material draw count");
            startup_preload_index+=drawn;set_meta("startup_preloaded_jobs",int64_t(startup_preload_index));
            if(startup_preload_index<startup_preload_jobs.size()){
                progress(*this,20.+75.*startup_preload_index/startup_preload_jobs.size(),u("正在预加载零件与材质 ")+String::num_int64(startup_preload_index)+" / "+String::num_int64(startup_preload_jobs.size()));
                startup_material_canvas->queue_redraw();startup_viewport->set_update_mode(SubViewport::UPDATE_ONCE);startup_draw_serial=render_post_draw_count;return;
            }
            startup_stage=4;progress(*this,95,u("正在预加载程序尾焰动画"));return;
        }
        if(startup_stage==4){prewarm_armor_audio(this);const auto warmed=warm_reference_exhaust_step(4);set_meta("startup_exhaust_cache",String::utf8(warmed.dump().c_str()));progress(*this,95.+4.*number(warmed,"completed")/std::max(1.,number(warmed,"total")),u("正在预加载程序尾焰动画 ")+String::num_int64(int64_t(number(warmed,"completed")))+" / "+String::num_int64(int64_t(number(warmed,"total"))));if(!flag(warmed,"passed"))return;startup_viewport->queue_free();startup_viewport=nullptr;startup_material_canvas=nullptr;page=startup_destination;rebuild();progress(*this,100,u("加载完成"));startup_stage=3;startup_draw_serial=render_post_draw_count;return;}
        if(startup_stage==3&&render_post_draw_count<=startup_draw_serial){retry_loading_frame(*this);return;}
        if(startup_stage==3&&render_post_draw_count>startup_draw_serial){
            const double elapsed=(Time::get_singleton()->get_ticks_usec()-uint64_t(int64_t(get_meta("startup_started_usec"))))/1000.;
            set_meta("startup_loading",false);set_meta("startup_loaded_ms",elapsed);set_meta("startup_preloaded_total",int64_t(startup_preload_jobs.size()));
            probe_event("startup_loading_complete",{{"milliseconds",elapsed},{"jobs",startup_preload_jobs.size()},{"drawnJobs",startup_preload_index}});
            UtilityFunctions::print("MOONFLIGHT_STARTUP_PRELOAD ",u(Json{{"passed",startup_preload_index==startup_preload_jobs.size()},{"milliseconds",elapsed},{"jobs",startup_preload_jobs.size()},{"drawnJobs",startup_preload_index},{"renderedFrames",render_post_draw_count}}.dump()));
            startup_loading=false;startup_overlay->queue_free();startup_overlay=nullptr;startup_status=nullptr;startup_progress=nullptr;startup_preload_jobs=Json::array();
            if(has_meta("startup_contact_key")){
                const String contact=get_meta("startup_contact_key");remove_meta("startup_contact_key");
                if(page=="flight"&&canvas&&!contact.is_empty())show_contact_menu(contact,canvas->get_global_position()+canvas->get_size()*.5,canvas);
            }
            announce_runtime_ready();
        }
    }catch(const std::exception& error){startup_stage=-1;progress(*this,startup_progress->get_value(),u("加载失败：")+u(error.what()));probe_event("startup_loading_failed",{{"message",error.what()}});}
}
void MoonFlightApp::draw_startup_materials(MoonFlightCanvas* view){
    if(startup_preload_index==0)prewarm_projectile_multimesh(view);
    if(startup_preload_index>=startup_preload_jobs.size())return;
    const size_t count=std::min(size_t(4),startup_preload_jobs.size()-startup_preload_index);
    for(size_t i=0;i<count;++i){
        const auto& parts=startup_preload_jobs[startup_preload_index+i];auto mass=catalog->mass_properties(parts);const auto cm=mass.value("com",Json::object());
        double scale=std::clamp(65./std::max(.1,number(mass,"radius",2.)),.1,80.);Vector2 center=Vector2(128.f+256.f*(i%2),80.f+160.f*(i/2))-Vector2(float(number(cm,"x")*scale),float(-number(cm,"y")*scale));
        const bool flight=!parts.empty()&&flag(parts.front(),"cppPreloadFlight");
        struct RestoreContext {MoonFlightCanvas* view;String context;~RestoreContext(){view->context=context;}} restore{view,view->context};
        State lighting;lighting.y=6771.;lighting.t=sim?sim->time:0.;
        if(flight)view->context="flight";
        draw_ship(view,parts,center,scale,0,false,flight?&lighting:nullptr);
    }
    view->effect_counts["preloadCount"]=count;view->effect_counts["preloadIndex"]=startup_preload_index;
}
}
