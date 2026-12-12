#include "fragment_performance.hpp"
#include "hull_fragment_performance.hpp"
#include "core/fragment_benchmark.hpp"
#include "core/debris.hpp"
#include "core/panels.hpp"
#include "core/systems.hpp"
#include "core/weapon_thermal.hpp"
#include "ciws_visuals.hpp"
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <set>

namespace godot {
using namespace moonflight;
namespace {
struct Measurement {
    MoonFlightApp* owner=nullptr;
    Vector2 viewport;
    Json frames=Json::array();
    double previous_simulation=0,trigger_ms=0,opening_ms=0;
    uint64_t trigger_process=0;
    uint64_t bounds_requested_draw=0,bounds_requested_post=0;
    bool bounds_capture_saved=false;
};
Measurement current;
// Independent visual oracle. It is never entered by either scored fracture
// fixture, and prescribed temperatures are not a thermal-physics result.
struct ThermalOracle {
    MoonFlightApp* owner=nullptr;
    int phase=0;
    uint64_t requested_draw=0,requested_post=0;
    bool ready=false,complete=false;
    double width=1,height=1;
    Json phases=Json::array(),generated=Json::array(),selected=Json::array(),ready_record;
};
ThermalOracle thermal;
void thermal_json(const char* path,const Json& value){
    auto file=FileAccess::open(String::utf8(path),FileAccess::WRITE);
    if(file.is_null())throw std::runtime_error("Cannot write fragment thermal oracle evidence");
    file->store_string(String::utf8(value.dump().c_str()));
}
Json capture_qa_viewport(MoonFlightApp& app,const std::string& name){
    // QA only, after an actual flight draw and its post-draw signal. Read the
    // renderer's texture, never the desktop or whichever application is focused.
    Ref<Texture2D> texture=app.get_viewport()->call("get_texture");
    if(texture.is_null())throw std::runtime_error("Fragment QA viewport has no rendered texture");
    const auto image=texture->get_image();const auto path="user://"+name;
    if(image.is_null()||image->is_empty()||image->save_png(String::utf8(path.c_str()))!=OK)
        throw std::runtime_error("Fragment QA viewport PNG readback failed");
    return {{"path",path},{"width",image->get_width()},{"height",image->get_height()},
        {"processFrame",app.process_count},{"drawCount",uint64_t(number(app.canvas_draw_counts,"flight"))},
        {"postDrawCount",app.render_post_draw_count},{"source","ViewportTexture.get_image"},{"desktopCapture",false}};
}
double ring_area(const std::vector<Vec2d>& ring){double area=0;for(size_t i=0;i<ring.size();++i)area+=ring[i].x*ring[(i+1)%ring.size()].y-ring[i].y*ring[(i+1)%ring.size()].x;return area*.5;}
std::vector<Vec2d> source_polygon(const Json& piece){
    std::vector<Vec2d> ring;for(const auto& q:piece.at("fragmentPolygon"))ring.push_back({number(q,"x")+number(piece,"fragmentOriginX"),number(q,"y")+number(piece,"fragmentOriginY")});
    if(ring_area(ring)<0)std::reverse(ring.begin(),ring.end());return ring;
}
double overlap_area(std::vector<Vec2d> shape,const std::vector<Vec2d>& mask){
    for(size_t edge=0;edge<mask.size()&&!shape.empty();++edge){
        const auto a=mask[edge],d=mask[(edge+1)%mask.size()]-a;std::vector<Vec2d> next;
        auto side=[&](Vec2d p){return d.x*(p.y-a.y)-d.y*(p.x-a.x);};
        for(size_t i=0;i<shape.size();++i){const auto p=shape[i],q=shape[(i+1)%shape.size()];const double x=side(p),y=side(q);if(x>=0)next.push_back(p);if((x>=0)!=(y>=0))next.push_back(p+(q-p)*(x/(x-y)));}shape=std::move(next);
    }
    return std::abs(ring_area(shape));
}
Json thermal_report(){
    return {{"caseId","fragment-thermal-qa"},{"scored",false},{"scope","Paused visual cache transition oracle; prescribed temperatures, not heating/cooling physics or FPS acceptance"},
        {"phase",thermal.phase},{"ready",thermal.ready},{"complete",thermal.complete},{"phases",thermal.phases},
        {"readyRecord",thermal.ready_record},{"selected",thermal.selected},{"generationEvidenceFile","user://fragment_thermal_inputs.json"}};
}
void set_thermal_phase(MoonFlightApp& app){
    const bool hot=thermal.phase==1||thermal.phase==3;
    for(auto& piece:app.sim->debris){
        auto& source=app.sim->edit_debris_visual_source(piece);const auto& def=app.catalog->definition(source);const auto type=text(source,"typeId");
        double temperature=hot?1800.:285.;
        if(type=="gun-ciws-millennium"){
            const double f=weapon_local_fraction(def),capacity=weapon_thermal_capacity(source,def),delta=hot?1515.:0.;
            temperature=285.+f*delta;source["weaponLocalExcessJ"]=capacity*f*(1-f)*delta;
        }else if(type=="radiator-panel"){
            const std::array<double,4> nodes=hot?std::array<double,4>{1800.,900.,400.,285.}:std::array<double,4>{285.,285.,285.,285.};
            source["cppPanelThermal"]={{"version",1},{"nodesK",nodes}};temperature=(nodes[0]+nodes[1]+nodes[2]+nodes[3])*.25;
        }
        source["temperatureK"]=piece["temperatureK"]=temperature;
    }
    thermal.ready=false;thermal.ready_record=Json();
    thermal.requested_draw=uint64_t(number(app.canvas_draw_counts,"flight"));thermal.requested_post=app.render_post_draw_count;
    thermal_json("user://fragment_thermal_qa.json",thermal_report());
    app.canvas->queue_redraw();
}
void fit_thermal(MoonFlightApp& app){
    const auto size=app.canvas->get_size();if(size.x<200||size.y<200)return;
    app.ship_scale=std::min((size.x-240.)/thermal.width,(size.y-240.)/thermal.height);
    app.camera={30.+thermal.width*.5,0};
}
bool apply_thermal_oracle(MoonFlightApp& app,const std::string& kind){
    if(kind!="fragment-thermal-qa")return false;
    app.cancel_laboratory();auto& sim=*app.sim;auto& catalog=*app.catalog;
    const auto blueprint=[](Json part){const auto id=text(part,"id");return Json{{"name","Fragment thermal oracle"},{"rootId",id},{"parts",Json::array({std::move(part)})}};};
    sim.settings=Json::object();sim.start_flight(blueprint(catalog.default_part("probe-1u","p-thermal-observer")),false);
    sim.paused=true;sim.warp=1;sim.engine_latched=sim.fire_latched=false;sim.throttle=0;sim.projectiles=sim.beams=sim.debris=Json::array();
    sim.settings["profileCombatSystems"]=true;sim.settings["realtimeBudget"]=false;
    const State observer=sim.player()->state;thermal={};thermal.owner=&app;current={};
    Simulation factory(&catalog);Json chosen=Json::array();double width=0,height=0;
    const std::array<std::string,3> types={"tank-medium","gun-ciws-millennium","radiator-panel"};
    for(size_t index=0;index<types.size();++index){
        auto raw=catalog.default_part(types[index],"p-thermal-source-"+std::to_string(index));
        if(types[index]=="radiator-panel"){raw["panelCount"]=1;raw["size"]={{"width",4.},{"height",4.}};raw["radiatorMaterialId"]="nb-zr";raw["panelFrameMaterialId"]="none";}
        factory.start_flight(blueprint(raw),false);if(factory.ships.size()!=1||factory.ships[0].parts.size()!=1)throw std::runtime_error("Thermal oracle needs one real source part per family");
        auto body=std::move(factory.ships[0]);body.id="thermal-source-"+std::to_string(index);body.state=observer;body.state.theta=0;body.faction="friendly";body.ai=false;
        auto& part=body.parts[0];const auto definition=catalog.definition(part);const auto pristine=part;const auto before=body.stats;
        const double energy=100*std::max(250.,number(definition,"dryMassKg")*45.)+1e6;
        Json hit={{"kind","impact"},{"timeS",sim.time},{"face","front"},{"positionLocalM",{{"x",0.},{"y",number(definition,"centerOffsetY")}}},
            {"normalLocal",{{"x",-1.},{"y",0.}}},{"relativeVelocityLocalMS",{{"x",std::sqrt(2*energy)},{"y",0.}}},{"massKg",1.},{"speedMS",std::sqrt(2*energy)}};
        impact_damage_at(catalog,part,energy,std::max(.001,number(definition,"width")*number(definition,"height")*.2),hit);
        if(!flag(part,"destroyed"))throw std::runtime_error("Thermal oracle real impact did not destroy source");
        sim.ships.push_back(std::move(body));const auto start=sim.debris.size();emit_destroyed_debris(sim,sim.ships.back(),before);sim.ships.back().crashed=true;
        Json generated=Json::array();for(size_t i=start;i<sim.debris.size();++i)generated.push_back(sim.debris[i]);
        thermal.generated.push_back({{"typeId",types[index]},{"pristine",pristine},{"impact",hit},{"impactEnergyJ",energy},{"debris",generated}});
        const auto barrels=types[index]=="gun-ciws-millennium"?ciws_barrel_visual_triangles(definition,true):std::vector<NtrVisualTriangle>();
        double best=-1;Json selection;
        for(const auto& piece:generated){if(!flag(piece,"cppFragment"))continue;const auto polygon=source_polygon(piece);double score=std::abs(ring_area(polygon));
            if(types[index]=="gun-ciws-millennium"){score=0;for(const auto& triangle:barrels){std::vector<Vec2d> posed;for(const auto& vertex:triangle)posed.push_back(ciws_layer_point(definition,CiwsLayer::Elevating,vertex.point,number(*sim.debris_visual_source(piece),"gunAimAngle")));score+=overlap_area(std::move(posed),polygon);}}
            if(types[index]=="radiator-panel"){const double w=number(definition,"width"),h=number(definition,"height"),root=panel_root_sign(*sim.debris_visual_source(piece));const double low=root<0?-h*.5:h*.1,high=root<0?-h*.1:h*.5;score=overlap_area({{-w*.5,low},{w*.5,low},{w*.5,high},{-w*.5,high}},polygon);}
            if(score>best){best=score;selection=piece;}
        }
        if(selection.is_null()||!(best>1e-9))throw std::runtime_error("No real shard intersects the thermal oracle's selected artwork");
        double left=INFINITY,right=-INFINITY,bottom=INFINITY,top=-INFINITY;
        for(const auto& q:selection.at("fragmentPolygon")){left=std::min(left,number(q,"x"));right=std::max(right,number(q,"x"));bottom=std::min(bottom,number(q,"y"));top=std::max(top,number(q,"y"));}
        const double span=right-left;auto pose=observer;pose.theta=0;pose.omega=0;pose.x+=(30.+width-left)/1000.;pose.y-=(top+bottom)*.5/1000.;const auto displayed_state=state_to_json(pose);selection["s"]=displayed_state;for(const auto& field:displayed_state.items())selection[field.key()]=field.value();
        thermal.selected.push_back({{"typeId",types[index]},{"pieceId",text(selection,"id")},{"sourcePartId",text(selection,"sourcePartId")},{"selectionAreaM2",best},{"method",types[index]=="gun-ciws-millennium"?"maximum intersection with actual exposed barrel triangles":types[index]=="radiator-panel"?"maximum root-side intersection":"largest real shell shard"},{"originalFragmentPolygon",selection.at("fragmentPolygon")}});
        chosen.push_back(std::move(selection));width+=span+2.;height=std::max(height,top-bottom);
    }
    sim.debris=std::move(chosen);thermal.width=std::max(1.,width-2.);thermal.height=std::max(1.,height);
    app.started=true;app.page="flight";app.map_view=false;app.paused_before_menu=true;app.flight_drawer="";app.flight_part_id.clear();app.flight_keys.clear();
    app.preferences["verifyFragmentThermalMasks"]=true;app.preferences["materialDetail"]="ultra";app.preferences["renderScale"]=1.;
    for(const auto* key:{"showEffects","showParticles","showShadows"})app.preferences[key]=true;app.preferences["showPartBoxes"]=false;
    app.set_meta("fragment_performance",true);app.set_meta("fixture_verification",String::utf8(thermal_report().dump().c_str()));app.rebuild();fit_thermal(app);
    thermal_json("user://fragment_thermal_inputs.json",{{"generated",thermal.generated},{"selected",thermal.selected},{"displayedShards",sim.debris},{"note","Three actual generated fragments selected for a stationary visual oracle; other fragments are outside this non-scoring sample. Geometry/UV/artwork are unchanged; pose and temperature are prescribed."}});
    set_thermal_phase(app);return true;
}
void tick_thermal_oracle(MoonFlightApp& app){
    fit_thermal(app);app.canvas->queue_redraw();if(thermal.complete)return;
    if(thermal.ready){
        const auto path=String("user://fragment_thermal_ack.json");if(!FileAccess::file_exists(path))return;
        auto file=FileAccess::open(path,FileAccess::READ);if(file.is_null())return;
        const auto ack=Json::parse(std::string(file->get_as_text().utf8().get_data()),nullptr,false);
        if(!ack.is_object()||number(ack,"phase",-1)!=thermal.phase||number(ack,"drawCount")!=number(thermal.ready_record,"drawCount")||number(ack,"postDrawCount")!=number(thermal.ready_record,"postDrawCount")||text(ack,"screenshotSHA256").size()!=64)return;
        thermal.ready_record["captureAck"]=ack;thermal.phases.push_back(thermal.ready_record);
        if(thermal.phase==3){thermal.complete=true;thermal_json("user://fragment_thermal_qa.json",thermal_report());app.write_diagnostics();app.get_tree()->quit();return;}
        ++thermal.phase;set_thermal_phase(app);return;
    }
    const auto draws=uint64_t(number(app.canvas_draw_counts,"flight"));
    if(draws<=thermal.requested_draw||app.render_post_draw_count<=thermal.requested_post)return;
    const auto examples=app.canvas->effect_counts.value("fragmentThermalMaskExamples",Json::array());
    const bool hot=thermal.phase==1||thermal.phase==3;Json checks=Json::object();
    for(const auto& expected:thermal.selected){const auto type=text(expected,"typeId"),id=text(expected,"sourcePartId");const Json* found=nullptr;for(const auto& row:examples)if(text(row,"id")==id&&text(row,"typeId")==type)found=&row;
        bool passed=found!=nullptr;if(found){const bool local=type=="gun-ciws-millennium";const int channels=hot?(local?2:1):0;
            passed=number(*found,"channels")==channels&&flag(*found,"bodyMaskValid")==bool(channels&1)&&flag(*found,"localMaskValid")==bool(channels&2)&&
                (number(*found,"bodySubmitted")>0)==bool(channels&1)&&(number(*found,"localSubmitted")>0)==bool(channels&2);
        }checks[type]=passed;
    }
    thermal.ready_record={{"phase",thermal.phase},{"name",thermal.phase==0?"cold-1":thermal.phase==1?"hot-1":thermal.phase==2?"cold-2":"hot-2"},
        {"requestedDrawCount",thermal.requested_draw},{"requestedPostDrawCount",thermal.requested_post},{"drawCount",draws},{"postDrawCount",app.render_post_draw_count},
        {"processFrame",app.process_count},{"simulationTimeS",app.sim->time},{"paused",app.sim->paused},{"examples",examples},{"checks",checks},{"sourceInputs",app.sim->debris}};
    thermal.ready_record["renderedViewportCapture"]=capture_qa_viewport(app,"fragment_thermal_phase_"+std::to_string(thermal.phase)+".png");
    thermal.ready=true;thermal_json("user://fragment_thermal_qa.json",thermal_report());app.probe_event("fragment_thermal_qa_phase",thermal.ready_record);
}
void fit(MoonFlightApp& app){
    if(!app.canvas||!app.sim->player())return;
    const auto size=app.canvas->get_size();if(size.x<=120||size.y<=120||size==current.viewport)return;
    const auto& box=app.sim->settings["fragmentBenchmark"]["layoutBoundsM"];
    const double width=number(box,"right")-number(box,"left"),height=number(box,"top")-number(box,"bottom");
    const auto& offset=app.sim->settings["fragmentBenchmark"]["observerOffsetM"];
    app.camera={-number(offset,"x")+(number(box,"left")+number(box,"right"))*.5,
                -number(offset,"y")+(number(box,"bottom")+number(box,"top"))*.5};
    app.ship_scale=std::min((size.x-48.)/std::max(1.,width),(size.y-48.)/std::max(1.,height));
    current.viewport=size;
}
Json debris_visibility(MoonFlightApp& app){
    const auto* observer=app.sim->player();if(!observer||!app.canvas)return Json::object();
    const auto size=app.canvas->get_size();size_t in_view=0,resolved=0;std::set<std::string> sources,primary,secondary;
    const auto& benchmark=app.sim->settings.at("fragmentBenchmark");
    for(const auto& piece:app.sim->debris){
        if(!flag(piece,"cppFragment")||flag(piece,"destroyed")||!piece.contains("s"))continue;
        const auto& s=piece["s"];const double radius=number(piece,"fragmentRadiusM")*app.ship_scale;
        const double x=((number(s,"x")-observer->state.x)*1000-app.camera.x)*app.ship_scale;
        const double y=((number(s,"y")-observer->state.y)*1000-app.camera.y)*app.ship_scale;
        if(std::abs(x)>size.x*.5+radius+12||std::abs(y)>size.y*.5+radius+12)continue;
        ++in_view;resolved+=radius>=2.;const auto id=text(piece,"sourcePartId");sources.insert(id);
        if(benchmark.at("primaryIds").contains(id))primary.insert(id);
        if(benchmark.at("receiverIds").contains(id))secondary.insert(id);
    }
    return {{"inViewFragments",in_view},{"resolvedInViewFragments",resolved},{"inViewSourceCoverage",sources.size()},
        {"inViewPrimarySourceCoverage",primary.size()},{"inViewSecondarySourceCoverage",secondary.size()}};
}
}

bool apply_fragment_performance_fixture(MoonFlightApp& app,const std::string& command){
    const auto kind=command.rfind("fixture:",0)==0?command.substr(8):command;
    if(apply_hull_fragment_performance_fixture(app,kind)){thermal={};current={};return true;}
    if(apply_thermal_oracle(app,kind))return true;
    if(kind!="fragment100-same"&&kind!="fragment100-catalog"&&kind!="fragment1000-same"&&kind!="fragment1000-catalog")return false;
    thermal={};
    const auto begin=Time::get_singleton()->get_ticks_usec();
    app.cancel_laboratory();setup_fragment_benchmark(*app.sim,kind);
    app.started=true;app.page="flight";app.map_view=false;app.flight_drawer="";
    app.flight_part_id.clear();app.flight_keys.clear();
    app.preferences["materialDetail"]="ultra";app.preferences["renderScale"]=1.;
    for(const auto* key:{"showShadows","showParticles","showEffects"})app.preferences[key]=true;
    app.preferences["showPartBoxes"]=false;
    current={};current.owner=&app;
    app.set_meta("fragment_performance",true);app.set_meta("fixture_verification",String::utf8(fragment_benchmark_summary(*app.sim).dump().c_str()));
    app.rebuild();fit(app);
    current.opening_ms=(Time::get_singleton()->get_ticks_usec()-begin)/1000.;
    return true;
}

void tick_fragment_performance_fixture(MoonFlightApp& app){
    if(tick_hull_fragment_performance_fixture(app))return;
    if(thermal.owner==&app&&app.page=="flight"&&app.canvas){tick_thermal_oracle(app);return;}
    if(current.owner!=&app||app.page!="flight"||!app.canvas)return;
    fit(app);app.canvas->queue_redraw();
    if(flag(app.preferences,"verifyFragmentClipBounds")&&!current.bounds_capture_saved&&current.trigger_process&&
       uint64_t(number(app.canvas_draw_counts,"flight"))>current.bounds_requested_draw&&app.render_post_draw_count>current.bounds_requested_post&&
       number(app.canvas->effect_counts,"liveFragmentRecordsVisited")>0){
        auto proof=capture_qa_viewport(app,"fragment_bounds_viewport.png");
        proof["requestedDrawCount"]=current.bounds_requested_draw;proof["requestedPostDrawCount"]=current.bounds_requested_post;
        proof["liveFragmentRecordsVisited"]=number(app.canvas->effect_counts,"liveFragmentRecordsVisited");
        thermal_json("user://fragment_bounds_capture.json",proof);current.bounds_capture_saved=true;
    }
    if(app.run_elapsed>=3&&!app.frame_times.empty()&&current.frames.size()<40000){
        auto row=debris_visibility(app);
        row["frameMs"]=app.frame_times.back();row["physicsMs"]=app.last_physics_ms;
        row["previousDrawPreparationMs"]=app.last_draw_ms;
        row["simulationDelta"]=app.sim->time-current.previous_simulation;row["simulationTime"]=app.sim->time;
        row["processFrame"]=app.process_count;row["elapsedWallS"]=app.run_elapsed-3.;
        row["breakupFrame"]=current.trigger_process&&app.process_count==current.trigger_process+1;
        row["breakupWindow"]=current.trigger_process&&app.process_count>current.trigger_process&&app.process_count<=current.trigger_process+4;
        row["bodyCount"]=app.sim->ships.size();row["debrisRecords"]=app.sim->debris.size();
        row["observerSurvived"]=app.sim->player()&&!app.sim->player()->crashed;
        row["limited"]=app.sim->physics_limited;row["effects"]=app.canvas->effect_counts;
        const auto& contact=app.sim->settings["fragmentBenchmark"]["contacts"];
        for(const auto* key:{"total","receiverHits","sweptReceiverHits","secondaryDestroyed"})row["contacts"][key]=number(contact,key);
        if(app.sim->settings.contains("lastPerformanceMs"))row["physicsStages"]=app.sim->settings["lastPerformanceMs"];
        current.frames.push_back(std::move(row));
    }
    current.previous_simulation=app.sim->time;
    if(app.run_elapsed>=4&&!flag(app.sim->settings["fragmentBenchmark"],"triggered")){
        current.trigger_process=app.process_count;
        const auto start=Time::get_singleton()->get_ticks_usec();
        trigger_fragment_benchmark(*app.sim);
        current.trigger_ms=(Time::get_singleton()->get_ticks_usec()-start)/1000.;
        app.sim->settings["fragmentBenchmark"]["initialVisibility"]=debris_visibility(app);
        app.sim->settings["fragmentBenchmark"]["triggerProcessFrame"]=app.process_count;
        app.sim->settings["fragmentBenchmark"]["triggerWallSeconds"]=app.run_elapsed-3.;
        if(flag(app.preferences,"verifyFragmentClipBounds")){current.bounds_requested_draw=uint64_t(number(app.canvas_draw_counts,"flight"));current.bounds_requested_post=app.render_post_draw_count;}
    }
}

Json fragment_performance_report(MoonFlightApp& app){
    if(auto result=hull_fragment_performance_report(app);!result.is_null())return result;
    if(thermal.owner==&app)return thermal_report();
    if(current.owner!=&app||!app.has_meta("fragment_performance"))return Json();
    auto result=fragment_benchmark_summary(*app.sim);
    result["samples"]=current.frames;result["openingMs"]=current.opening_ms;result["damageAndEmissionMs"]=current.trigger_ms;
    result["viewportWidth"]=current.viewport.x;result["viewportHeight"]=current.viewport.y;
    result["pixelsPerMetre"]=app.ship_scale;
    double peak=0;for(const auto& frame:current.frames)if(flag(frame,"breakupWindow"))peak=std::max(peak,number(frame,"frameMs"));
    result["maxBreakupFrameMs"]=peak;
    result["timingProtocol"]="Native frame wall intervals. The full damage/emission and first fragment draw complete before the next recorded breakupFrame. Four subsequent intervals form breakupWindow.";
    return result;
}
}
