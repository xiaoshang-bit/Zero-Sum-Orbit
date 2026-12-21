#include "debug_overlay.hpp"
#include "godot/app.hpp"
#include "core/version.hpp"
#include "core/orbit.hpp"
#include "core/tracking.hpp"
#include "part_visual_cache.hpp"
#include "exhaust_visual_mesh.hpp"

#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/sub_viewport.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/texture_rect.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <cmath>
#include <iomanip>
#include <numeric>
#include <sstream>
#include <stdexcept>

using namespace moonflight;
namespace godot {
namespace {
String gs(const std::string& value){return String::utf8(value.c_str());}
std::string raw(const String& value){return value.utf8().get_data();}
std::string decimal(double value,int precision=2){
    if(std::isnan(value))return "N/A";
    if(!std::isfinite(value))return value<0?"-inf":"inf";
    std::ostringstream output;
    if(std::abs(value)>=1e8||(std::abs(value)>0&&std::abs(value)<1e-4))output<<std::scientific;
    else output<<std::fixed;
    output<<std::setprecision(precision)<<value;return output.str();
}
std::string metric(const Json& value,const char* key,int precision=1){
    const auto found=value.find(key);return found!=value.end()&&found->is_number()?decimal(found->get<double>(),precision):"N/A";
}
std::string bytes(double value){
    if(!std::isfinite(value)||value<0)return "N/A";
    const char* suffix[]={"B","KiB","MiB","GiB","TiB"};size_t level=0;
    while(value>=1024&&level<4){value/=1024;++level;}return decimal(value,level?1:0)+" "+suffix[level];
}
std::string memory(const Json& value,const char* key){
    const auto found=value.find(key);return found!=value.end()&&found->is_number()?bytes(found->get<double>()):"N/A";
}
std::string on(bool value){return value?"ON":"OFF";}
std::string shortened(const std::string& value,int characters=44){
    String original=gs(value);return raw(original.length()>characters?original.substr(0,characters-1)+String::utf8("…"):original);
}
std::string joined(const std::vector<std::string>& lines){
    std::string output;for(const auto& line:lines){if(!output.empty())output+='\n';output+=line;}return output;
}
Json metadata_json(const MoonFlightApp& app,const char* key){
    if(!app.has_meta(key))return Json::object();
    const Variant value=app.get_meta(key);if(value.get_type()!=Variant::STRING)return Json::object();
    auto document=Json::parse(raw(String(value)),nullptr,false);return document.is_object()?document:Json::object();
}
Json nested(const Json& value,const char* key){
    const auto found=value.find(key);return found!=value.end()&&found->is_object()?*found:Json::object();
}
size_t length(const Json& value,const char* key){
    const auto found=value.find(key);return found==value.end()?0:found->is_array()||found->is_object()?found->size():0;
}
std::string pair_ms(const Json& phase,const char* a,const char* b){return metric(phase,a,2)+" / "+metric(phase,b,2)+" ms";}

Json frame_statistics(const DebugOverlayState& state){
    Json result{{"windowSeconds",3.0},{"samples",state.frames.size()},{"averageFPS",nullptr},{"lastFrameMs",nullptr},
        {"averageFrameMs",nullptr},{"p95FrameMs",nullptr},{"p99FrameMs",nullptr},{"onePercentLowFPS",nullptr},{"maximumFrameMs",nullptr}};
    if(state.frames.empty())return result;
    std::vector<double> values;values.reserve(state.frames.size());
    for(const auto& frame:state.frames)values.push_back(frame.second);
    const double total=std::accumulate(values.begin(),values.end(),0.0);
    if(!(total>0))return result;
    result["lastFrameMs"]=values.back();std::sort(values.begin(),values.end());
    result["measuredSeconds"]=total/1000.0;
    result["averageFrameMs"]=total/double(values.size());result["averageFPS"]=1000.0*double(values.size())/total;
    result["p95FrameMs"]=values[size_t(std::ceil(double(values.size())*.95))-1];
    result["p99FrameMs"]=values[size_t(std::ceil(double(values.size())*.99))-1];
    result["maximumFrameMs"]=values.back();
    const size_t tail=std::max<size_t>(1,size_t(std::ceil(double(values.size())*.01)));
    const double tail_total=std::accumulate(values.end()-tail,values.end(),0.0);
    result["onePercentLowFPS"]=1000.0*double(tail)/tail_total;
    result["scope"]="real process frame intervals in last 3 seconds, at most 1200; frame pacing included; overlay is enabled";
    return result;
}

void draw_background(MoonFlightApp* app){
    if(!app||!app->debug_overlay||!app->debug_overlay->visible)return;
    auto& state=*app->debug_overlay;auto* root=state.root;if(!root)return;
    const Vector2 size=root->get_size();
    root->draw_rect(Rect2(Vector2(),size),Color(.018f,.027f,.035f,.92f));
    root->draw_rect(Rect2(Vector2(),size),Color(.30f,.65f,.72f,.75f),false,1);
    root->draw_line({0,1},{size.x,1},Color(.34f,.88f,.87f),2);
    const float width=(size.x-24)/4;
    for(int i=1;i<4;++i)root->draw_line({12+width*i-5,31},{12+width*i-5,state.graph_top-30},Color(.35f,.47f,.53f,.5f),1);
    root->draw_line({10,state.graph_top-29},{size.x-10,state.graph_top-29},Color(.30f,.47f,.52f,.6f),1);
    const float left=12,right=size.x-12,bottom=size.y-6,top=state.graph_top;
    const double maximum_ms=50.0;
    for(const double guide:{16.6667,33.3333}){
        const float y=bottom-float(guide/maximum_ms)*(bottom-top);
        root->draw_line({left,y},{right,y},Color(.31f,.40f,.45f,.45f),1);
    }
    const size_t count=std::min<size_t>(120,state.frames.size());if(!count)return;
    const float bar=(right-left)/120.f;size_t index=120-count;
    for(auto frame=state.frames.end()-count;frame!=state.frames.end();++frame,++index){
        const double ms=frame->second;const float x=left+float(index)*bar;
        const float height=float(std::clamp(ms/maximum_ms,0.0,1.0))*(bottom-top);
        const Color color=ms>33.334?Color(1.f,.36f,.31f,.9f):ms>16.667?Color(1.f,.77f,.34f,.85f):Color(.26f,.80f,.66f,.8f);
        root->draw_rect(Rect2({x,bottom-height},{std::max(1.f,bar-1),height}),color);
    }
}

// A Label retains its draw commands, but the main canvas still has to submit
// every glyph every frame. Rasterize the text once per diagnostic snapshot.
// Keep the live 120-frame graph on the parent canvas at full frame rate.
Node* make_text_surface(DebugOverlayState& state){
    if(DisplayServer::get_singleton()->get_name()=="headless")return state.root;
    auto* target=memnew(SubViewport);
    target->set_name("F3TextViewport");
    target->set_disable_3d(true);
    target->set_disable_input(true);
    target->set_transparent_background(true);
    target->set_clear_mode(SubViewport::CLEAR_MODE_ALWAYS);
    target->set_update_mode(SubViewport::UPDATE_DISABLED);
    state.root->add_child(target);
    Ref<Texture2D> texture=target->call("get_texture");
    if(texture.is_null()){target->queue_free();return state.root;}

    auto* layer=memnew(TextureRect);
    layer->set_name("F3CachedText");
    layer->set_expand_mode(TextureRect::EXPAND_IGNORE_SIZE);
    layer->set_stretch_mode(TextureRect::STRETCH_KEEP);
    layer->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    layer->set_focus_mode(Control::FOCUS_NONE);
    layer->set_texture_filter(CanvasItem::TEXTURE_FILTER_NEAREST);
    layer->set_texture(texture);
    // Transparent viewport edges have already been multiplied by glyph alpha.
    // Applying alpha twice would dim fine strokes, especially small Chinese text.
    Ref<Shader> shader;shader.instantiate();
    shader->set_code(R"(
shader_type canvas_item;
render_mode unshaded, blend_premul_alpha;
void fragment() { COLOR = texture(TEXTURE, UV); }
)");
    Ref<ShaderMaterial> material;material.instantiate();
    material->set_shader(shader);
    layer->set_material(material);
    state.root->add_child(layer);
    state.text_viewport=target;
    state.text_layer=layer;
    return target;
}

Label* make_label(MoonFlightApp& app,Node* root,const char* name,Color color){
    auto* label=memnew(Label);label->set_name(name);root->add_child(label);
    label->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);label->set_focus_mode(Control::FOCUS_NONE);
    label->set_autowrap_mode(TextServer::AUTOWRAP_OFF);label->set_clip_text(true);
    if(app.ui_font.is_valid())label->add_theme_font_override("font",app.ui_font);
    label->add_theme_color_override("font_color",color);
    label->add_theme_color_override("font_shadow_color",Color(0,0,0,.7f));
    label->add_theme_constant_override("shadow_offset_x",1);label->add_theme_constant_override("shadow_offset_y",1);
    label->add_theme_constant_override("line_spacing",0);
    return label;
}

void ensure_ui(MoonFlightApp& app,DebugOverlayState& state){
    if(state.root)return;
    auto* root=memnew(Control);state.root=root;root->set_name("F3DebugOverlay");app.add_child(root);
    root->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);root->set_focus_mode(Control::FOCUS_NONE);
    root->set_z_as_relative(false);root->set_z_index(4090);root->set_clip_contents(true);
    root->connect("draw",callable_mp_static(&draw_background).bind(&app));
    auto* surface=make_text_surface(state);
    state.title=make_label(app,surface,"F3Title",Color(.53f,.94f,.91f));
    state.footer=make_label(app,surface,"F3Footer",Color(.69f,.77f,.81f));
    state.footer->set_text(gs("F3 切换 · 鼠标穿透 · F2 清屏可同时使用 · 3s帧时窗口 / 4Hz文本 / 1Hz硬件 · CPU与显存均标明口径\n"
        "底图:最近120帧  绿≤16.7ms / 黄≤33.3ms / 红>33.3ms (上限50ms) · F3自身有开销 · GPU硬件帧时不可用时不作估算"));
    const char* names[]={"FrameRendering","HardwareMemory","SimulationSystems","PlayerWorld"};
    const char* headings[]={"01  帧率与渲染  /  FRAME & RENDER","02  硬件与内存  /  HARDWARE","03  世界与模拟  /  SIMULATION","04  玩家与现场  /  PLAYER & CONTEXT"};
    for(size_t i=0;i<4;++i){
        state.headings[i]=make_label(app,surface,((std::string("F3Heading")+names[i]).c_str()),Color(.98f,.82f,.48f));
        state.columns[i]=make_label(app,surface,((std::string("F3Column")+names[i]).c_str()),Color(.90f,.94f,.96f));
        state.headings[i]->set_text(gs(headings[i]));state.columns[i]->set_max_lines_visible(19);
    }
}

void layout(MoonFlightApp& app,DebugOverlayState& state){
    const Vector2 viewport=app.get_size();
    if(state.layout_size==viewport)return;
    state.layout_size=viewport;
    const float width=std::max(320.f,viewport.x-16);
    int font=std::clamp(int(viewport.x/125.f),10,16);
    float line=app.ui_font.is_valid()?std::ceil(app.ui_font->get_height(font)):float(font+4);
    // All 76 rows remain in the screenshot. Small windows reduce type size,
    // rather than moving diagnostics off the top edge or requiring scrolling.
    while(line*19+108>viewport.y*.70f&&font>8){--font;line=app.ui_font.is_valid()?std::ceil(app.ui_font->get_height(font)):float(font+4);}
    state.font_size=font;state.line_height=line;
    const float content_top=51,content_height=line*19;
    state.graph_top=content_top+content_height+34;
    state.root->set_position({8,8});state.root->set_size({width,state.graph_top+30});
    if(state.text_viewport){
        // Keep both footer lines visible when the font exceeds the nominal 30 px.
        const Vector2i pixels{int(std::ceil(width)),int(std::ceil(state.root->get_size().y))};
        state.text_viewport->set_size(pixels);
        state.text_layer->set_size(Vector2(pixels));
    }
    state.title->add_theme_font_size_override("font_size",font+1);state.title->set_position({12,5});state.title->set_size({width-24,24});
    const float column_width=(width-24)/4;
    for(size_t i=0;i<4;++i){
        const float x=12+column_width*float(i);
        state.headings[i]->add_theme_font_size_override("font_size",font);state.headings[i]->set_position({x,29});state.headings[i]->set_size({column_width-12,21});
        state.columns[i]->add_theme_font_size_override("font_size",font);state.columns[i]->set_position({x,content_top});state.columns[i]->set_size({column_width-12,content_height+2});
    }
    state.footer->add_theme_font_size_override("font_size",std::max(8,font-1));state.footer->set_position({12,content_top+content_height+3});state.footer->set_size({width-24,30});
}

Json engine_counts(){
    Json counters={{"objects",nullptr},{"resources",nullptr},{"nodes",nullptr},{"orphans",nullptr}};
    auto* monitor=Engine::get_singleton()->get_singleton("Performance");if(!monitor)return counters;
    int index=7;for(const char* name:{"objects","resources","nodes","orphans"}){
        const Variant value=monitor->call("get_monitor",index++);
        if(value.get_type()==Variant::FLOAT||value.get_type()==Variant::INT)counters[name]=double(value);
    }return counters;
}

std::string vsync_name(DisplayServer::VSyncMode mode){
    switch(mode){case DisplayServer::VSYNC_DISABLED:return "OFF";case DisplayServer::VSYNC_ENABLED:return "ON";
        case DisplayServer::VSYNC_ADAPTIVE:return "ADAPT";case DisplayServer::VSYNC_MAILBOX:return "MAILBOX";default:return "N/A";}
}
}

bool debug_overlay_visible(const MoonFlightApp& app){return app.debug_overlay&&app.debug_overlay->visible;}

void set_debug_overlay(MoonFlightApp& app,bool visible){
    if(!visible){
        if(app.debug_overlay){
            auto& state=*app.debug_overlay;
            state.visible=false;
            if(state.text_viewport)state.text_viewport->set_update_mode(SubViewport::UPDATE_DISABLED);
            if(state.root)state.root->hide();
        }
        return;
    }
    if(!app.debug_overlay)app.debug_overlay=std::make_unique<DebugOverlayState>();
    auto& state=*app.debug_overlay;ensure_ui(app,state);
    if(!state.visible){state.shown_at=double(Time::get_singleton()->get_ticks_usec())/1e6;state.frames.clear();state.last_sample=-1e30;}
    state.visible=true;state.root->show();app.move_child(state.root,app.get_child_count()-1);
    update_debug_overlay(app,0,true);
}

void update_debug_overlay(MoonFlightApp& app,double dt,bool force){
    if(!debug_overlay_visible(app))return;
    auto& state=*app.debug_overlay;const uint64_t started=Time::get_singleton()->get_ticks_usec();
    const double now=double(started)/1e6;
    if(dt>0&&std::isfinite(dt)){
        state.frames.emplace_back(now,dt*1000.0);
        while(!state.frames.empty()&&(now-state.frames.front().first>3.0||state.frames.size()>1200))state.frames.pop_front();
    }
    if(!force&&now-state.last_sample<.25&&state.layout_size==app.get_size()){state.root->queue_redraw();return;}
    state.last_sample=now;ensure_ui(app,state);layout(app,state);
    auto* render=RenderingServer::get_singleton();auto* engine=Engine::get_singleton();auto* os=OS::get_singleton();auto* display=DisplayServer::get_singleton();
    const std::string adapter=render?raw(render->get_video_adapter_name()):"";
    const auto hardware=state.hardware.sample(now,adapter),frames=frame_statistics(state),objects=engine_counts();
    const Vector2i window=display->window_get_size();const Vector2 view=app.get_size();
    auto rendering_info=[&](RenderingServer::RenderingInfo item){return render?render->get_rendering_info(item):uint64_t(0);};
    const Json rendering={{"drawCalls",rendering_info(RenderingServer::RENDERING_INFO_TOTAL_DRAW_CALLS_IN_FRAME)},
        {"objects",rendering_info(RenderingServer::RENDERING_INFO_TOTAL_OBJECTS_IN_FRAME)},
        {"primitives",rendering_info(RenderingServer::RENDERING_INFO_TOTAL_PRIMITIVES_IN_FRAME)},
        {"textureBytes",rendering_info(RenderingServer::RENDERING_INFO_TEXTURE_MEM_USED)},
        {"bufferBytes",rendering_info(RenderingServer::RENDERING_INFO_BUFFER_MEM_USED)},
        {"videoBytes",rendering_info(RenderingServer::RENDERING_INFO_VIDEO_MEM_USED)},
        {"driver",render?raw(render->get_current_rendering_driver_name()):"N/A"},
        {"method",render?raw(render->get_current_rendering_method()):"N/A"},
        {"gpuFrameMs",nullptr},{"gpuFrameTimeReason","Not exposed by this GL Compatibility timing path; CPU draw-preparation is not GPU time"},
        {"adapter",adapter},{"api",render?raw(render->get_video_adapter_api_version()):"N/A"},
        {"window",{{"width",window.x},{"height",window.y}}},{"viewport",{{"width",view.x},{"height",view.y}}}};
    const Json preferences={{"renderScale",number(app.preferences,"renderScale",1)},{"uiScale",number(app.preferences,"uiScale",1)},
        {"graphicsPreset",text(app.preferences,"graphicsPreset","high")},{"textureQuality",text(app.preferences,"textureQuality","auto")},
        {"showEffects",flag(app.preferences,"showEffects",true)},{"showParticles",flag(app.preferences,"showParticles",true)},
        {"showShadows",flag(app.preferences,"showShadows",true)},{"materialDetail",text(app.preferences,"materialDetail","high")}};
    const Json radar=metadata_json(app,"radar_scope_stats"),effects=metadata_json(app,"effects_stats");
    const Json visual_cache=part_visual_cache_stats(),exhaust_cache=reference_exhaust_cache_stats();
    const Json phases=app.sim?nested(app.sim->settings,"lastPerformanceMs"):Json::object();
    const bool detailed=app.sim&&app.sim->settings.contains("combatBenchmark")&&flag(app.sim->settings,"profileCombatSystems");
    const Json systems=detailed?nested(app.sim->settings,"lastSystemsPerformanceMs"):Json::object();
    size_t total_parts=0,active_parts=0,ai_ships=0,live_ships=0,wrecks=0;
    if(app.sim)for(const auto& ship:app.sim->ships){total_parts+=ship.parts.size();ai_ships+=ship.ai?1:0;live_ships+=ship.crashed?0:1;wrecks+=is_orbital_debris(ship)?1:0;for(const auto& part:ship.parts)if(!flag(part,"destroyed")&&flag(part,"attached",true))++active_parts;}
    Json simulation=Json::object(),player=Json::object();
    if(app.sim){
        const auto& sim=*app.sim;
        simulation={{"timeSeconds",sim.time},{"requestedWarp",sim.warp},{"actualWarp",sim.actual_warp},{"warpLimit",sim.warp_limit()},
            {"warpLimitReason",sim.warp_limit_reason()},{"paused",sim.paused},{"physicsLimited",sim.physics_limited},{"playerControlsLocked",sim.player_controls_locked()},
            {"ships",sim.ships.size()},{"liveShips",live_ships},{"aiShips",ai_ships},{"wreckShips",wrecks},{"parts",total_parts},{"activeParts",active_parts},
            {"projectiles",sim.projectiles.size()},{"debris",sim.debris.size()},{"beams",sim.beams.size()},{"predictionPoints",sim.prediction.size()},
            {"nodes",sim.nodes.size()},{"events",sim.events.size()},{"rngState",sim.rng_state},{"nextId",sim.next_id},
            {"engineLatched",sim.engine_latched},{"fireLatched",sim.fire_latched},{"executing",sim.executing},
            {"phasesMs",phases},{"systemsMs",systems},{"detailedSystemsProfileEnabled",detailed},
            {"phaseSampleState",sim.paused?"retained from last simulation step (paused)":"last completed simulation step"}};
        if(const auto* own=sim.player()){
            const auto reference=primary_body(own->state);const auto orbit=orbital_elements(own->state,reference);
            const auto contacts=known_contacts(sim,own->id);
            player={{"id",own->id},{"name",own->name},{"frame",own->frame},{"referenceBody",reference},{"worldState",state_to_json(own->state)},
                {"orbit",orbit},{"stats",own->stats},{"remainingDvMS",sim.remaining_dv(*own)},{"controllable",sim.controllable(*own)},
                {"mode",sim.mode},{"throttle",sim.throttle},{"inputTurn",sim.input_turn},{"inputAxial",sim.input_axial},{"inputLateral",sim.input_lateral},
                {"shipAI",own->ai},{"targetId",sim.target_id},{"ownTargetId",own->target_id},{"parts",own->parts.size()},
                {"radarOnline",radar_observations_available(*own)},{"knownContacts",contacts.size()},{"crashed",own->crashed}};
        }
    }
    // The map layer draws separately from flight. Its orbit-data timer is
    // included in the layer timer. Never add the two to estimate frame time.
    const bool flight=app.page=="flight"&&app.sim&&app.sim->player();
    const bool show_nav=flight&&app.map_view&&app.sim->controlled_kkv_id.empty()&&!bool(app.get_meta("cinematic_clear_screen",false));
    const auto nav=show_nav?nested(app.canvas_draw_timings,"map_navigation"):Json::object();
    // Sensor canvases have independent draw callbacks. Keep their CPU times
    // separate from both HUD refresh and the simulation's sensor update.
    const bool ship_view=flight&&!app.map_view;
    auto scope_timings=[&](const char* meta,const char* key){
        if(!flight||!app.has_meta(meta))return Json::object();
        const auto* control=Object::cast_to<Control>(app.get_meta(meta).get_validated_object());
        return control&&control->is_visible_in_tree()?nested(app.canvas_draw_timings,key):Json::object();
    };
    const auto radar_scope=scope_timings("sensor_radar_canvas","radar_scope");
    const auto infrared_scope=scope_timings("sensor_infrared_canvas","infrared_scope");
    const auto infrared_frame=infrared_scope.empty()?Json::object():metadata_json(app,"infrared_frame_stats");
    const bool has_plan=show_nav&&(!app.sim->nodes.empty()||bool(app.get_meta("navigation_selected",false)));
    const double orbit_ms=has_plan?double(app.get_meta("nav_map_prepare_ms",-1.)):-1.;
    const bool sampled=nav.contains("lastMs")&&orbit_ms>=0&&std::isfinite(orbit_ms)&&app.has_meta("nav_map_cache_hit");
    const bool hit=sampled&&bool(app.get_meta("nav_map_cache_hit",false));
    const Json cpu={{"processCallbackMs",app.last_process_ms},{"nonPhysicsMs",app.last_nonphysics_ms},{"physicsMs",app.last_physics_ms},
        {"drawPreparationMs",app.last_draw_ms},{"renderSignalSpanMs",app.last_render_signal_ms},{"telemetryMs",app.last_telemetry_update_ms},
        {"flightDrawMs",flight?Json(app.last_draw_ms):Json(nullptr)},
        {"infraredScopeMs",infrared_scope.value("lastMs",Json(nullptr))},{"infraredScopePeakMs",infrared_scope.value("peakMs",Json(nullptr))},
        {"radarScopeMs",radar_scope.value("lastMs",Json(nullptr))},{"radarScopePeakMs",radar_scope.value("peakMs",Json(nullptr))},
        {"infraredFrame",infrared_frame},
        {"mapNavigationMs",nav.value("lastMs",Json(nullptr))},{"mapNavigationPeakMs",nav.value("peakMs",Json(nullptr))},
        {"mapOrbitDataMs",sampled?Json(orbit_ms):Json(nullptr)},{"mapOrbitCacheHit",sampled?Json(hit):Json(nullptr)},
        {"demandChartsMs",app.last_demand_charts_ms},{"previousOverlaySampleMs",state.last_cost_ms},
        {"scope","Latest completed CPU draw callbacks. mapOrbitDataMs is part of mapNavigationMs. Peak is the session high for that map layer. GPU time unavailable."}};
    const Json lod={{"entries",app.planet_texture_levels.size()},{"pendingLoads",app.planet_texture_pending},
        {"residentBytes",app.planet_texture_resident_bytes},{"budgetBytes",app.planet_texture_budget_bytes},{"entryBudget",app.planet_texture_budget},
        {"partVisualCache",visual_cache},{"exhaustCache",exhaust_cache}};
    const std::string local_time=raw(Time::get_singleton()->get_datetime_string_from_system(false,true));
    state.snapshot={{"schemaVersion",1},{"visible",true},{"version",APP_VERSION},{"page",raw(app.page)},
        {"localTime",local_time},{"monotonicSeconds",now},{"uptimeSeconds",app.run_elapsed},{"processFrame",app.process_count},
        {"textRefreshSeconds",.25},{"hardware",hardware},{"frames",frames},{"cpu",cpu},{"rendering",rendering},{"engineObjects",objects},
        {"engineTrackedMemoryBytes",os->get_static_memory_usage()},{"engineTrackedPeakBytes",os->get_static_memory_peak_usage()},
        {"simulation",simulation},{"player",player},{"lod",lod},{"preferences",preferences},{"cachedRadar",radar},{"cachedEffects",effects},
        {"camera",{{"mapView",app.map_view},{"focus",app.map_focus},{"pixelsPerMeter",app.ship_scale},{"spanKm",app.span_km},{"x",app.camera.x},{"y",app.camera.y}}},
        {"measurementNote","F3 adds measurement/drawing overhead; frame statistics include overlay and frame pacing; unavailable data is null"}};
    state.title->set_text(gs(std::string("F3  运行诊断  |  ")+APP_VERSION+"  |  "+local_time+"  |  page="+raw(app.page)+"  frame="+std::to_string(app.process_count)+"  [F3 关闭]"));
    const std::string phase_hint=app.sim&&app.sim->paused?"暂停:以下阶段为上次值":"阶段:最后完成的模拟步";
    const auto style=nested(visual_cache,"runtimeMaterialCache");
    std::vector<std::string> render_lines={
        "FPS "+decimal(engine->get_frames_per_second(),1)+"  均值 "+metric(frames,"averageFPS")+
            "  ("+metric(frames,"measuredSeconds",2)+"s / "+std::to_string(state.frames.size())+"帧)",
        "帧时 当前/均值 "+metric(frames,"lastFrameMs",2)+" / "+metric(frames,"averageFrameMs",2)+" ms",
        "p95 / p99  "+pair_ms(frames,"p95FrameMs","p99FrameMs"),
        "1% low "+metric(frames,"onePercentLowFPS")+" FPS  max "+metric(frames,"maximumFrameMs",2)+" ms",
        "限帧 "+std::to_string(engine->get_max_fps())+"  焦点 "+on(app.window_focused)+"  VSync "+vsync_name(display->window_get_vsync_mode()),
        "CPU app/physics "+decimal(app.last_process_ms)+" / "+decimal(app.last_physics_ms)+" ms",
        (app.page=="flight"&&app.sim&&app.sim->paused&&!app.map_view?"CPU 主画布上次/HUD ":"CPU 主画布/HUD ")+pair_ms(cpu,"flightDrawMs","telemetryMs"),
        ship_view?"红外/雷达画布 "+pair_ms(cpu,"infraredScopeMs","radarScopeMs"):
            "导航层 "+metric(cpu,"mapNavigationMs",2)+" ms  会话峰值 "+metric(cpu,"mapNavigationPeakMs",2)+" ms",
        ship_view?"红外光栅 "+metric(infrared_frame,"rasterMs",2)+" ms  暂停复用 "+metric(infrared_frame,"pausedHits",0):
            std::string("其中轨道数据  ")+(sampled?(hit?"缓存命中  ":"重算  ")+decimal(orbit_ms)+" ms":"N/A"),
        "CPU render跨度 "+decimal(app.last_render_signal_ms)+" ms | GPU时长 N/A",
        "drawCalls "+metric(rendering,"drawCalls",0)+"  对象 "+metric(rendering,"objects",0)+"  图元 "+metric(rendering,"primitives",0),
        "显存 "+memory(rendering,"videoBytes")+"  纹理 "+memory(rendering,"textureBytes")+"  缓冲 "+memory(rendering,"bufferBytes"),
        "窗口 "+std::to_string(window.x)+"x"+std::to_string(window.y)+"  视口 "+decimal(view.x,0)+"x"+decimal(view.y,0),
        "driver "+shortened(text(rendering,"driver"),14)+" / "+shortened(text(rendering,"method"),19),
        "渲染缩放 "+metric(preferences,"renderScale",2)+"  UI "+metric(preferences,"uiScale",2),
        "引擎内存 "+bytes(double(os->get_static_memory_usage()))+"  peak "+bytes(double(os->get_static_memory_peak_usage())),
        "对象/资源/节点/孤儿 "+metric(objects,"objects",0)+"/"+metric(objects,"resources",0)+"/"+metric(objects,"nodes",0)+"/"+metric(objects,"orphans",0),
        "星体LOD "+std::to_string(app.planet_texture_levels.size())+"  加载中 "+std::to_string(app.planet_texture_pending)+"  材质缓存 "+metric(style,"entries",0),
        "LOD "+bytes(double(app.planet_texture_resident_bytes))+" / "+bytes(double(app.planet_texture_budget_bytes))
    };
    std::vector<std::string> hardware_lines={
        "CPU "+shortened(text(hardware,"cpuName","N/A"),45),
        "逻辑线程 "+metric(hardware,"logicalProcessors",0)+"  PID "+metric(hardware,"processId",0),
        "CPU 本进程/系统 "+metric(hardware,"processCpuPercent")+" / "+metric(hardware,"systemCpuPercent")+" %",
        "工作集 "+memory(hardware,"processWorkingSetBytes")+"  私有 "+memory(hardware,"processPrivateBytes"),
        "工作集峰值 "+memory(hardware,"processPeakWorkingSetBytes"),
        "系统RAM "+memory(hardware,"systemPhysicalUsedBytes")+" / "+memory(hardware,"systemPhysicalTotalBytes"),
        "可用 "+memory(hardware,"systemPhysicalAvailableBytes")+"  占用 "+metric(hardware,"systemPhysicalLoadPercent",0)+" %",
        "GPU "+shortened(text(hardware,"gpuName","N/A"),45),
        "进程GPU 3D/最高引擎 "+metric(hardware,"processGpu3DEnginePercent")+" / "+metric(hardware,"processGpuBusiestEnginePercent")+" %",
        "本地显存(进程) "+memory(hardware,"processGpuLocalUsageBytes"),
        "独显容量/预算 "+memory(hardware,"gpuDedicatedTotalBytes")+" / "+memory(hardware,"gpuLocalBudgetBytes"),
        "共享(进程) "+memory(hardware,"processGpuNonLocalUsageBytes"),
        "共享预算/上限 "+memory(hardware,"gpuNonLocalBudgetBytes")+" / "+memory(hardware,"gpuSharedLimitBytes"),
        "API "+shortened(text(rendering,"api","N/A"),49),
        "适配器匹配 "+on(flag(hardware,"gpuAdapterMatchesRenderer"))+"  OS "+raw(os->get_name()),
        "CPU采样窗口 "+metric(hardware,"cpuSampleWindowSeconds",2)+" s  年龄 "+metric(hardware,"sampleAgeSeconds",2)+" s",
        "GPU利用率=本进程选中适配器最高引擎",
        "显存使用=本进程; N/A=不可用或预热",
        "本面板采样 "+decimal(state.last_cost_ms,2)+" ms  打开 "+decimal(now-state.shown_at,1)+" s"
    };
    std::vector<std::string> simulation_lines={
        "t "+metric(simulation,"timeSeconds",2)+" s  程序 "+decimal(app.run_elapsed,1)+" s",
        "warp 请求/实际 "+metric(simulation,"requestedWarp",2)+" / "+metric(simulation,"actualWarp",2),
        "warp 上限 "+metric(simulation,"warpLimit",1)+" "+shortened(text(simulation,"warpLimitReason"),26),
        "暂停 "+on(flag(simulation,"paused"))+"  物理限速 "+on(flag(simulation,"physicsLimited"))+"  锁控 "+on(flag(simulation,"playerControlsLocked")),
        "舰船 "+metric(simulation,"ships",0)+"  存活 "+std::to_string(live_ships)+"  AI "+std::to_string(ai_ships)+"  残骸 "+std::to_string(wrecks),
        "零件 有效/总数 "+std::to_string(active_parts)+" / "+std::to_string(total_parts),
        "弹丸/碎片/光束 "+metric(simulation,"projectiles",0)+" / "+metric(simulation,"debris",0)+" / "+metric(simulation,"beams",0),
        "预测/节点/事件 "+metric(simulation,"predictionPoints",0)+" / "+metric(simulation,"nodes",0)+" / "+metric(simulation,"events",0),
        phase_hint,
        "模拟 total/schedule "+pair_ms(phases,"total","scheduling"),
        "integration / systems "+pair_ms(phases,"integration","systems"),
        "collision / separate "+pair_ms(phases,"collision","separation"),
        "statistics "+metric(phases,"statistics",2)+" ms  子步 "+metric(phases,"integrationSteps",0),
        "sensors / AI "+pair_ms(systems,"sensors","ai"),
        "weapons / projectile "+pair_ms(systems,"weapons","projectiles"),
        "系统细分 "+std::string(detailed?"PROFILE ON":"N/A (未启用基准profile)"),
        "RNG "+(simulation.contains("rngState")?simulation["rngState"].dump():"N/A")+"  nextID "+metric(simulation,"nextId",0),
        "engine/fire/execute "+on(flag(simulation,"engineLatched"))+" / "+on(flag(simulation,"fireLatched"))+" / "+on(flag(simulation,"executing")),
        "特效/粒子/阴影 "+on(flag(preferences,"showEffects"))+"/"+on(flag(preferences,"showParticles"))+"/"+on(flag(preferences,"showShadows"))
    };
    const auto world=nested(player,"worldState"),orbit=nested(player,"orbit"),stats=nested(player,"stats");
    auto* rendered=app.canvas&&app.canvas->render_target?app.canvas->render_target:app.canvas;
    const Json counts=rendered?rendered->effect_counts:Json::object();
    std::vector<std::string> player_lines={
        shortened(text(player,"id","N/A")+" | "+text(player,"name"),51),
        "world X/Y "+metric(world,"x",3)+" / "+metric(world,"y",3)+" km",
        "world Vx/Vy "+metric(world,"vx",5)+" / "+metric(world,"vy",5)+" km/s",
        "高度 "+metric(orbit,"altitudeKm",3)+" km  速度 "+metric(orbit,"speedKmS",4),
        "参考系 "+text(player,"referenceBody","N/A")+"  e "+metric(orbit,"e",6),
        "近/远点 "+metric(orbit,"periapsisAltitudeKm",1)+" / "+metric(orbit,"apoapsisAltitudeKm",1)+" km",
        "theta "+decimal(number(world,"theta",NAN)*180/PI,2)+"°  omega "+decimal(number(world,"omega",NAN)*180/PI,3)+"°/s",
        "质量/干重 "+metric(stats,"massKg",1)+" / "+metric(stats,"dryMassKg",1)+" kg",
        "燃料 "+metric(stats,"fuelKg",2)+" kg  电量 "+metric(stats,"energyWh",1)+" Wh",
        "剩余Δv "+decimal(number(player,"remainingDvMS",NAN)/1000,3)+" km/s  可控 "+on(flag(player,"controllable")),
        "模式 "+text(player,"mode","N/A")+"  油门 "+decimal(number(player,"throttle",NAN)*100,1)+" %",
        "输入 turn/axial/lateral "+metric(player,"inputTurn",2)+"/"+metric(player,"inputAxial",2)+"/"+metric(player,"inputLateral",2),
        "玩家AI "+on(flag(player,"shipAI"))+"  坠毁 "+on(flag(player,"crashed"))+"  选中KKV "+shortened(app.selected_kkv_key,17),
        "目标 "+shortened(text(player,"targetId","N/A"),48),
        "雷达 "+on(flag(player,"radarOnline"))+"  已知接触 "+metric(player,"knownContacts",0)+"  显示 "+metric(radar,"visibleContacts",0),
        "当前船零件 "+metric(player,"parts",0)+"  绘制 "+metric(counts,"drawnParts",0)+"  裁剪 "+metric(counts,"culledParts",0),
        "显示舰/碎片 "+metric(counts,"visibleShips",0)+" / "+metric(counts,"visiblePhysicalFragments",0),
        "视角 "+std::string(app.map_view?"MAP":"SHIP")+"  focus="+shortened(app.map_focus,15)+"  "+decimal(app.ship_scale,3)+" px/m",
        "地图跨度 "+decimal(app.span_km,1)+" km  编辑零件 "+std::to_string(app.editor?length(app.editor->blueprint,"parts"):0)
    };
    const std::array<std::vector<std::string>*,4> text_columns={&render_lines,&hardware_lines,&simulation_lines,&player_lines};
    for(size_t i=0;i<4;++i)state.columns[i]->set_text(gs(joined(*text_columns[i])));
    if(state.text_viewport)state.text_viewport->set_update_mode(SubViewport::UPDATE_ONCE);
    state.last_cost_ms=double(Time::get_singleton()->get_ticks_usec()-started)/1000.;
    state.snapshot["overlaySampleMs"]=state.last_cost_ms;state.root->queue_redraw();
}

Json debug_overlay_self_test(MoonFlightApp& app){
    size_t assertions=0;auto require=[&](bool okay,const char* reason){++assertions;if(!okay)throw std::runtime_error(std::string("F3 overlay: ")+reason);};
    const bool prior_visible=debug_overlay_visible(app),prior_clear=bool(app.get_meta("cinematic_clear_screen",false));
    const String old_page=app.page;const Json preferences=app.preferences;
    // savedAt describes when the serializer was called, not simulation state.
    // Match the existing stable-save contract while comparing every game field.
    const auto saved_state=[&](){auto document=app.sim?app.sim->save():Json();if(document.is_object())document.erase("savedAt");return document;};
    const Json simulation=saved_state();
    const double scale=app.ship_scale,span=app.span_km;const auto camera=app.camera;
    const bool map=app.map_view;const auto focus=app.map_focus;
    auto key=[&](bool pressed,bool echo=false){Ref<InputEventKey> event;event.instantiate();event->set_physical_keycode(KEY_F3);event->set_keycode(KEY_F3);event->set_pressed(pressed);event->set_echo(echo);app._input(event);};
    auto restore=[&](){
        app.page=old_page;app.ship_scale=scale;app.span_km=span;app.camera=camera;app.map_view=map;app.map_focus=focus;
        app.set_meta("cinematic_clear_screen",prior_clear);app.rebuild();set_debug_overlay(app,prior_visible);
    };
    try{
        set_debug_overlay(app,false);key(true);key(false);
        require(debug_overlay_visible(app),"real F3 key opens the overlay");
        key(true,true);key(false);require(debug_overlay_visible(app),"key echo does not toggle the overlay");
        auto* root=app.debug_overlay->root;
        require(root&&root->get_parent()==&app&&root!=app.screen,"overlay belongs to the app, independently of rebuilt pages");
        require(root->get_mouse_filter()==Control::MOUSE_FILTER_IGNORE&&root->get_focus_mode()==Control::FOCUS_NONE,"overlay passes mouse and keyboard focus to gameplay");
        if(auto* target=app.debug_overlay->text_viewport){
            auto* layer=app.debug_overlay->text_layer;
            require(layer&&layer->get_mouse_filter()==Control::MOUSE_FILTER_IGNORE&&layer->get_focus_mode()==Control::FOCUS_NONE,"cached text passes pointer and keyboard focus through");
            require(target->get_update_mode()==SubViewport::UPDATE_ONCE,"F3 text renders once per sample");
            require(target->get_size()==Vector2i(layer->get_size()),"cached text matches screen pixel size");
        }
        for(auto* label:app.debug_overlay->columns)require(label&&label->get_mouse_filter()==Control::MOUSE_FILTER_IGNORE&&label->get_focus_mode()==Control::FOCUS_NONE,"all diagnostic text passes pointer and focus through");
        update_debug_overlay(app,0,true);
        if(saved_state()!=simulation)throw std::runtime_error("F3 overlay changed simulation: "+Json::diff(simulation,saved_state()).dump());
        require(app.preferences==preferences,"sampling does not change user preferences");
        const auto& snapshot=app.debug_overlay->snapshot;
        require(snapshot.contains("hardware")&&snapshot.contains("frames")&&snapshot.contains("simulation")&&snapshot.contains("player"),"snapshot carries typed hardware, frame, simulation and player parameters");
        require(snapshot["rendering"]["gpuFrameMs"].is_null(),"CPU draw timing is never presented as GPU frame time");
        require(app.debug_overlay->columns[2]->get_text().contains("warp")&&app.debug_overlay->columns[0]->get_text().contains("p95"),"screenshot text contains frame percentiles and simulation warp state");
        require(snapshot["cpu"].contains("mapNavigationMs")&&snapshot["cpu"].contains("mapOrbitDataMs")&&snapshot["cpu"].contains("mapOrbitCacheHit"),"CPU snapshot separates the flight and map draw callbacks");
        const String metrics=app.debug_overlay->columns[0]->get_text();
        require(snapshot["cpu"].contains("infraredScopeMs")&&snapshot["cpu"].contains("radarScopeMs"),"sensor canvases expose their own CPU timers");
        const bool ship_view=app.page=="flight"&&app.sim&&app.sim->player()&&!app.map_view;
        require(metrics.count("\n")==18&&metrics.contains(gs(ship_view?"红外/雷达画布":"导航层"))&&metrics.contains(gs(ship_view?"红外光栅":"轨道数据")),"active view timings fit the 19-row render column");
        app.rebuild();require(debug_overlay_visible(app)&&app.debug_overlay->root==root,"rebuilding a page preserves the independent overlay");
        app.page="assembly";app.rebuild();require(debug_overlay_visible(app)&&app.debug_overlay->root==root,"overlay survives switching to assembly");
        require(text(app.debug_overlay->snapshot,"page")=="assembly","overlay updates its page identity after a rebuild");
        const auto& idle=app.debug_overlay->snapshot.at("cpu");
        require(idle["mapNavigationMs"].is_null()&&idle["mapOrbitDataMs"].is_null()&&idle["mapOrbitCacheHit"].is_null(),"assembly hides stale orbit timings and cache state");
        const bool clear_before=bool(app.get_meta("cinematic_clear_screen",false));
        app.toggle_clear_screen();require(debug_overlay_visible(app)&&root->is_visible(),"F2 clear-screen does not hide the explicit F3 debug layer");
        app.toggle_clear_screen();require(bool(app.get_meta("cinematic_clear_screen",false))==clear_before,"clear-screen toggle state is restored");
        key(true);key(false);require(!debug_overlay_visible(app)&&!root->is_visible(),"real F3 key closes the overlay");
        const Json dormant=app.debug_overlay->snapshot;update_debug_overlay(app,.016,true);
        require(app.debug_overlay->snapshot==dormant,"closed overlay does not sample or regenerate its snapshot");
        restore();require(app.preferences==preferences&&saved_state()==simulation,"overlay and page checks preserve saved simulation and user preferences");
        return {{"passed",true},{"assertions",assertions},{"columns",4},{"rowsPerColumn",19},{"hardwareSampleSeconds",1},{"textSampleSeconds",.25},
            {"scope","actual F3 press/release/echo, app-owned layer, rebuilt assembly page, F2 coexistence, pointer passthrough, read-only simulation/preferences and unavailable GPU timing"}};
    }catch(...){restore();throw;}
}
}
