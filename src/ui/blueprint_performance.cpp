#include "blueprint_performance.hpp"
#include "blueprint_performance_layout.hpp"
#include "view_camera.hpp"
#include "core/armor_frame.hpp"
#include "core/part_limits.hpp"
#include "assembly_assessments.hpp"
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
using namespace moonflight;
namespace godot {
namespace {
struct State {
    MoonFlightApp* app=nullptr;std::string kind;double load_ms=0,construction_ms=0,scale=1,cycle_start=-1;uint64_t creation_begin=0;bool opening_recorded=false;int presses=0,motions=0,releases=0;bool held=false,changed=false;Vector2 press;size_t initial_count=0;uint64_t initial_draws=0;
    std::string anchor_id="p-blueprint-perf-500";double fit_width=330,fit_height=205;bool large=false;Vec2d anchor_local_hit{};Json family_counts=Json::object();
    double initial_x=0,initial_y=0;std::vector<double> edit_ms,draw_ms;Json samples=Json::array();
};
State state;
String s(const std::string& value){return String::utf8(value.c_str());}
Json distribution(std::vector<double> values){if(values.empty())return {{"samples",0}};std::sort(values.begin(),values.end());double sum=0;for(double value:values)sum+=value;return {{"samples",values.size()},{"meanMs",sum/values.size()},{"p95Ms",values[size_t((values.size()-1)*.95)]},{"p99Ms",values[size_t((values.size()-1)*.99)]},{"maximumMs",values.back()}};}
const Json* anchor(MoonFlightApp& app){for(const auto& part:app.editor->blueprint["parts"])if(text(part,"id")==state.anchor_id)return &part;return nullptr;}
void click(MoonFlightApp& app,Vector2 position,bool down){Ref<InputEventMouseButton> event;event.instantiate();event->set_button_index(MOUSE_BUTTON_LEFT);event->set_position(position);event->set_pressed(down);if(!assembly_workspace_input(&app,app.canvas,event))throw std::runtime_error("Blueprint performance pointer was not handled");}
}
bool apply_blueprint_performance_fixture(MoonFlightApp& app,const std::string& kind){
    const bool large=kind=="assembly10000-catalog-static"||kind=="assembly10000-catalog-zoom"||kind=="assembly10000-catalog-drag"||kind=="assembly10000-same-static"||kind=="assembly10000-same-zoom"||kind=="assembly10000-same-drag";
    if(!large&&kind!="assembly1000-static"&&kind!="assembly1000-zoom"&&kind!="assembly1000-drag"&&kind!="assembly1000-mirror-drag")return false;
    const bool mirror=kind=="assembly1000-mirror-drag";
    const auto begin=Time::get_singleton()->get_ticks_usec();Json parts=Json::array();std::set<std::string> families;
    const std::vector<std::string> types={"tank-small","crew-cabin","battery-5kwh","rcs-hydrazine-180mm","rcs-large-methalox-500mm","rcs-hall-xenon-200mm","radar-search-small","engine-chemical-rs25","radar-phased-panel","antenna-comm-medium","radiator-panel","solar-panel","generator-fission-100","laser-sphere-small","laser-side","engine-ntr-h2-standard-5m","gun-ciws-phalanx","vls-basic","tank-small","armor-frame"};
    const std::vector<std::string> finishes={"white","orange","metal","aluminum-foil","gold-foil","carbon-fiber","sic","hdpe","aluminum-reinforced"};
    const size_t source_count=large?0:(mirror?500:1000);
    for(size_t i=0;i<source_count;++i){const bool gesture_anchor=i==(mirror?250:500);const auto type=i==0?std::string("crew-cabin"):gesture_anchor?std::string("tank-small"):types[i%types.size()];auto p=app.catalog->default_part(type,"p-blueprint-perf-"+std::to_string(gesture_anchor?500:i),(int(i%40)-19.5)*8,mirror?(double(i/40)+.5)*8:(int(i/40)-12)*8);const auto category=text(app.catalog->definition(p),"category");
        if(category=="tank"||category=="crew")p["tankMaterial"]=finishes[(i/20)%finishes.size()];
        if(is_armor_frame(p)){fit_armor_frame(*app.catalog,p,parts.back());p["armor"]=Json::array({{{"id","a-perf"},{"materialId","M-14"},{"thicknessMm",3},{"gapMm",0}}});}
        families.insert(type);parts.push_back(std::move(p));
    }
    BlueprintPerformanceLayout layout;if(large)layout=blueprint_performance_layout(*app.catalog,10000,kind.find("-same-")!=std::string::npos);
    if(large)app.editor->set_blueprint(layout.blueprint);else app.editor->set_blueprint({{"name","1000零件 · 真实混合装配"},{"rootId","p-blueprint-perf-0"},{"parts",std::move(parts)}});if(mirror){app.editor->select_all();app.editor->set_mirror_mode(true);}app.editor->selection=Json::array();
    app.page="assembly";app.design_scale=2.5;app.design_pan={};app.set_meta("assembly_fit_pending",false);app.set_meta("assembly_surface_snap",true);app.set_meta("assembly_grid_lock",true);app.set_meta("assembly_grid_step",.25);app.set_meta("assembly_budget_open",true);
    state={};state.large=large;if(large){state.anchor_id="p-blueprint-perf-"+std::to_string(layout.anchor_index);state.anchor_local_hit=layout.anchor_local_hit;state.fit_width=layout.width;state.fit_height=layout.height;state.family_counts=layout.family_counts;for(const auto& item:layout.family_counts.items())families.insert(item.key());}else for(const auto& part:app.editor->blueprint["parts"]){const auto type=text(part,"typeId");state.family_counts[type]=number(state.family_counts,type)+1;}state.app=&app;state.kind=kind;state.initial_count=app.editor->blueprint["parts"].size();state.creation_begin=begin;state.construction_ms=(Time::get_singleton()->get_ticks_usec()-begin)/1000.;state.load_ms=state.construction_ms;app.remove_meta("assembly_first_draw_preparation_ms");
    if(const auto* p=anchor(app)){state.initial_x=number(*p,"x");state.initial_y=number(*p,"y");}
    size_t armor_frames=0;for(const auto& p:app.editor->blueprint["parts"])armor_frames+=is_armor_frame(p);
    app.set_meta("blueprint_performance",true);app.set_meta("fixture_verification",s(Json{{"case","fixture:"+kind},{"partCount",state.initial_count},{"armorFrames",armor_frames},{"partLimit",MAX_BLUEPRINT_PARTS},{"mixedFamilies",families},{"familyCounts",state.family_counts},{"catalogPartTypes",app.catalog->parts.size()},{"layoutWidthM",state.fit_width},{"layoutHeightM",state.fit_height},{"nonOverlappingLayout",large},{"sameType",large&&kind.find("-same-")!=std::string::npos?"battery-5kwh":""},{"materialVariants",finishes},{"constructionMs",state.load_ms},{"surfaceSnap",true},{"gridLock",true},{"usesRealPointerHandlers",true},{"dropsNoPartsForRendering",true}}.dump()));return true;
}
void tick_blueprint_performance_fixture(MoonFlightApp& app){
    if(state.app!=&app||!app.has_meta("blueprint_performance")||app.page!="assembly"||!app.canvas)return;
    if(!state.opening_recorded){state.load_ms=(Time::get_singleton()->get_ticks_usec()-state.creation_begin)/1000.;state.opening_recorded=true;}if(app.run_elapsed<3)return;
    const auto begin=Time::get_singleton()->get_ticks_usec();const double elapsed=app.run_elapsed-3;
    if(state.initial_draws==0){state.scale=std::min((double(app.canvas->get_size().x)-40)/state.fit_width,(double(app.canvas->get_size().y)-40)/state.fit_height);app.design_scale=state.scale;app.design_pan={};state.initial_draws=1;}
    if(state.kind.size()>=5&&state.kind.compare(state.kind.size()-5,5,"-zoom")==0){
        const double target=state.scale*std::exp(std::log(12.)*(.5-.5*std::cos(elapsed*1.4)));
        zoom_blueprint_camera(app.design_scale,app.design_pan,app.canvas->get_size()*.5,app.canvas->get_size(),target/app.design_scale);
    }else if(state.kind.size()>=5&&state.kind.compare(state.kind.size()-5,5,"-drag")==0){
        if(!state.held){const auto* p=anchor(app);if(!p)throw std::runtime_error("Blueprint gesture anchor disappeared");const auto at=state.large?Vec2d{number(*p,"x"),number(*p,"y")}+state.anchor_local_hit:assembly_part_center(*app.catalog,*p);state.press=app.canvas->get_size()*.5+Vector2(float(app.design_pan.x+at.x*app.design_scale),float(app.design_pan.y-at.y*app.design_scale));click(app,state.press,true);state.held=app.editor->placement_dragging();if(!state.held)throw std::runtime_error("Blueprint pointer press failed to select its actual hull");state.cycle_start=elapsed;++state.presses;}
        const double age=elapsed-state.cycle_start;Vector2 delta(float(24*std::sin(age*3.5)),float(16*(1-std::cos(age*3.5))));Ref<InputEventMouseMotion> motion;motion.instantiate();motion->set_position(state.press+delta);motion->set_button_mask(BitField<MouseButtonMask>(MOUSE_BUTTON_MASK_LEFT));if(!assembly_workspace_input(&app,app.canvas,motion))throw std::runtime_error("Blueprint live drag was not handled");++state.motions;
        if(age>=1.1){click(app,state.press+delta,false);state.held=false;++state.releases;}
        if(const auto* p=anchor(app))state.changed=state.changed||std::abs(number(*p,"x")-state.initial_x)>1e-8||std::abs(number(*p,"y")-state.initial_y)>1e-8;
    }
    app.canvas->queue_redraw();const double cpu=(Time::get_singleton()->get_ticks_usec()-begin)/1000.;state.edit_ms.push_back(cpu);const double draw=double(app.get_meta("assembly_last_draw_preparation_ms",0.));state.draw_ms.push_back(draw);
    if(state.samples.size()<40000){Json sample={{"frameMs",app.frame_times.empty()?0:app.frame_times.back()},{"editCpuMs",cpu},{"drawCpuMs",draw},{"scalePixelsPerM",app.design_scale},{"dragging",app.editor->placement_dragging()},{"parts",app.editor->blueprint["parts"].size()}};for(const char* key:{"drawScalePixelsPerM","prepareDefinitionsMs","preparePanelRootsMs","prepareComMs","drawDetailMs","drawSilhouetteMs","smallHullCacheMisses","drawnParts","culledParts"})sample[key]=number(app.canvas->effect_counts,key);state.samples.push_back(std::move(sample));}
}
Json blueprint_performance_report(MoonFlightApp& app){
    if(state.app!=&app||!app.has_meta("blueprint_performance"))return Json();
    Json counters=app.canvas?app.canvas->effect_counts:Json::object();
    counters["bodyAssessmentCache"]=assembly_assessments().statistics();
    counters["warningReportCache"]=assembly_warning_cache().statistics();
    counters["connectionMemo"]=app.catalog->connection_cache_statistics();
    counters["normalizationPhasesMs"]=app.catalog->normalization_profile();
    if(app.has_meta("assembly_cpu_stages")){Dictionary stages=app.get_meta("assembly_cpu_stages");Json measured=Json::object();for(auto key:stages.keys()){const String name=key;Dictionary stage=stages[key];std::vector<double> samples;Array values=stage["samplesMs"];for(int i=0;i<values.size();++i)samples.push_back(double(values[i]));auto stats=distribution(std::move(samples));stats["count"]=int64_t(stage["count"]);stats["totalMs"]=double(stage["totalMs"]);stats["lastMs"]=double(stage["lastMs"]);measured[std::string(name.utf8().get_data())]=std::move(stats);}counters["editorStages"]=std::move(measured);}
    counters["warningRendering"]={{"fullSummaryChars",int64_t(app.get_meta("assembly_warning_summary_chars",int64_t(0)))},{"visibleSummaryChars",int64_t(app.get_meta("assembly_warning_visible_chars",int64_t(0)))},{"tooltipChars",int64_t(app.get_meta("assembly_warning_tooltip_chars",int64_t(0)))},{"issues",int64_t(app.get_meta("assembly_warning_issue_count",int64_t(0)))},{"bodies",int64_t(app.get_meta("assembly_warning_body_count",int64_t(0)))},{"summaryTruncated",bool(app.get_meta("assembly_warning_summary_truncated",false))}};
    return {{"case",state.kind},{"authoredParts",app.editor->blueprint["parts"].size()},{"initialPartCount",state.initial_count},{"familyCounts",state.family_counts},{"catalogPartTypes",app.catalog->parts.size()},{"viewportWidth",app.canvas?double(app.canvas->get_size().x):0.},{"viewportHeight",app.canvas?double(app.canvas->get_size().y):0.},{"layoutWidthM",state.fit_width},{"layoutHeightM",state.fit_height},{"fixtureConstructionMs",state.construction_ms},{"blueprintOpenCpuMs",state.load_ms},{"firstCanvasDrawMs",double(app.get_meta("assembly_first_draw_preparation_ms",0.))},{"realPointerPresses",state.presses},{"realPointerMotions",state.motions},{"realPointerReleases",state.releases},{"anchorActuallyMoved",state.changed},{"surfaceSnap",bool(app.get_meta("assembly_surface_snap",true))},{"gridLock",bool(app.get_meta("assembly_grid_lock",true))},{"mirrorMode",app.editor->mirror_enabled()},{"lastCanvasCounters",counters},{"interactionCpu",distribution(state.edit_ms)},{"canvasPreparationCpu",distribution(state.draw_ms)},{"samples",state.samples}};
}
}
