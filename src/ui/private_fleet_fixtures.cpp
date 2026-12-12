#include "private_fleet_fixtures.hpp"
#include "combat_fixtures.hpp"
#include "core/combat_benchmark.hpp"
#include "core/part_limits.hpp"
#include "core/systems.hpp"
#include "core/view_zoom.hpp"
#include "godot/app.hpp"
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>
using namespace moonflight;
namespace godot {
namespace {
std::string bytes(const String& s){return s.utf8().get_data();}
String gs(const std::string& s){return String::utf8(s.c_str());}
Json read(const String& path,size_t limit){auto file=FileAccess::open(path,FileAccess::READ);if(file.is_null()||file->get_length()>limit)throw std::invalid_argument("Missing or oversized private fleet input");return Json::parse(bytes(file->get_as_text()));}
void write(const String& path,const Json& value){auto file=FileAccess::open(path,FileAccess::WRITE);if(file.is_null())throw std::runtime_error("Cannot write private fixture self-test");file->store_string(gs(value.dump()));}
void checksum(const String& path,const std::string& expected){if(expected.size()!=64||bytes(FileAccess::get_sha256(path))!=expected)throw std::invalid_argument("Private fleet SHA256 mismatch");}
std::string private_material_detail(const Json& request){
    const auto quality=request.find("quality");
    if(quality==request.end())return "ultra"; // Original v3 fixture contract.
    if(!quality->is_object())throw std::invalid_argument("Invalid private fleet quality request");
    const auto detail=quality->find("materialDetail");
    if(detail==quality->end())return "ultra";
    if(!detail->is_string()||(detail->get_ref<const std::string&>()!="high"&&detail->get_ref<const std::string&>()!="ultra"))
        throw std::invalid_argument("Private fleet material detail must be high or ultra");
    return detail->get<std::string>();
}
void configure_private_quality(MoonFlightApp& app,const Json& request){
    const auto detail=private_material_detail(request); // Validate before mutation.
    app.preferences["materialDetail"]=detail;app.preferences["renderScale"]=1.;
    app.preferences["showEffects"]=app.preferences["showParticles"]=app.preferences["showShadows"]=true;app.preferences["showPartBoxes"]=false;
}
void load(MoonFlightApp& app,const Json& request,const String& save_path,const String& source_path){
    const auto requested_detail=private_material_detail(request);
    if(const auto save=request.find("saveFinalState");save!=request.end()&&!save->is_boolean())throw std::invalid_argument("Private fleet saveFinalState must be boolean");
    if(text(request,"format")!="moonflight-private-fleet-request"||number(request,"version")!=1)throw std::invalid_argument("Unsupported private fleet request");
    if(text(request,"saveFile")!="private_fleet.save.json"||text(request,"sourceFile")!="private_source.ship.json")throw std::invalid_argument("Private fleet inputs must use fixed isolated user filenames");
    checksum(save_path,text(request,"saveSHA256"));checksum(source_path,text(request,"sourceSHA256"));
    const auto mode=text(request,"mode");if(mode!="mixed"&&mode!="static"&&mode!="kkv"&&mode!="laser")throw std::invalid_argument("Invalid private fleet mode");
    const int per_side=int(number(request,"shipsPerSide",5));if(per_side<1||per_side>10)throw std::invalid_argument("Private fleet count is outside the tested limit");
    // Validate the bounded event schedule before touching the live world.
    const auto events=request.value("inputEvents",Json::array());if(!events.is_array()||events.size()>1000)throw std::invalid_argument("Invalid private fleet input schedule");
    Array schedule;double previous=-1;for(const auto& e:events){const auto kind=text(e,"kind");const double at=number(e,"atS",-1),x=number(e,"x",.5),y=number(e,"y",.5);
        if((kind!="wheel-in"&&kind!="wheel-out"&&kind!="pan-begin"&&kind!="pan-move"&&kind!="pan-end")||!std::isfinite(at)||at<previous||at<0||at>120||!std::isfinite(x)||!std::isfinite(y)||x<.05||x>.95||y<.05||y>.95)throw std::invalid_argument("Invalid private fleet event");
        previous=at;Dictionary d;d["atS"]=at;d["kind"]=gs(kind);d["x"]=x;d["y"]=y;schedule.push_back(d);
    }
    Simulation candidate(app.catalog.get());candidate.systems_step=update_systems;candidate.restore(read(save_path,MAX_FLIGHT_SAVE_BYTES));
    if(candidate.time!=0||!candidate.projectiles.empty()||!candidate.debris.empty()||!candidate.beams.empty()||candidate.warp!=1)throw std::invalid_argument("Private fleet save is not a pristine x1 scenario");
    int friendly=0,enemy=0;const int expected_parts=int(number(request,"partsPerShip",0));
    for(auto& ship:candidate.ships){if(ship.crashed)throw std::invalid_argument("Private fleet starts with a crashed ship");if(ship.faction=="friendly")++friendly;else if(ship.faction=="enemy")++enemy;else throw std::invalid_argument("Unexpected private fleet faction");
        if(expected_parts>0&&ship.parts.size()!=size_t(expected_parts))throw std::invalid_argument("Private fleet part count differs from audited input");
        // Only discharge permission changes. Every physical part, capacity,
        // resource and production AI navigation/targeting rule stays loaded.
        ship.runtime["aiWeaponPermissions"]={{"gun",mode=="mixed"},{"laser",mode=="mixed"||mode=="laser"},{"kkv",mode=="mixed"||mode=="kkv"}};
        ship.runtime["aiWeaponsEnabled"]=mode!="static";
    }
    if(friendly!=per_side||enemy!=per_side)throw std::invalid_argument("Private fleet must have the requested real bodies on both sides");
    candidate.paused=true;candidate.settings.erase("combatBenchmark");
    if(flag(request,"profile"))candidate.settings["profileCombatSystems"]=true;
    *app.sim=std::move(candidate);
    Json audit=request;audit["resolvedMaterialDetail"]=requested_detail;audit["saveFinalState"]=flag(request,"saveFinalState");audit.erase("inputEvents");audit["loadedBodyCount"]=app.sim->ships.size();audit["inputEventCount"]=events.size();audit["sourceSHA256Verified"]=true;audit["saveSHA256Verified"]=true;
    app.set_meta("private_fleet_request",gs(audit.dump()));app.set_meta("private_fleet_input_schedule",schedule);app.set_meta("private_fleet_input_index",0);
    app.set_meta("private_fleet_loaded_us",int64_t(Time::get_singleton()->get_ticks_usec()));app.set_meta("flight_zoom_input_events",int64_t(0));app.set_meta("flight_pan_input_events",int64_t(0));
    app.set_meta("combat_benchmark_case",String("private-fleet"));app.combat_frame_samples.clear();app.combat_frame_samples.reserve(8192);app.set_meta("combat_previous_simulation_time",app.sim->time);
    if(app.has_meta("combat_measurement_restarted"))app.remove_meta("combat_measurement_restarted");
    app.map_view=false;app.flight_zoom_motion.cancel();app.camera={};
    app.ship_scale=std::clamp(number(request,"initialPixelsPerM",20.),VIEW_SCALE_MIN,VIEW_SCALE_MAX);
    if(text(request,"view","closeup")=="overview"){
        const auto* own=app.sim->player();if(!own)throw std::invalid_argument("Private fleet has no player");Vec2d center{};
        for(const auto& ship:app.sim->ships)center=center+Vec2d{(ship.state.x-own->state.x)*1000,(ship.state.y-own->state.y)*1000};app.camera=center*(1./app.sim->ships.size());
    }
    app.set_meta("fixture_verification",gs(audit.dump()));
}
}
bool apply_private_fleet_fixture(MoonFlightApp& app,const std::string& kind){
    if(kind!="slot1-5v5-private")return false;
    if(app.benchmark_seconds<=0)throw std::invalid_argument("Private fleet fixture requires bounded benchmark mode");
    const auto request=read("user://slot1_benchmark_request.json",256*1024);
    load(app,request,"user://private_fleet.save.json","user://private_source.ship.json");
    app.cancel_laboratory();app.started=true;app.page="flight";app.flight_drawer="";app.flight_part_id.clear();
    configure_private_quality(app,request);
    app.rebuild();return true;
}
bool begin_private_fleet_fixture(MoonFlightApp& app){
    if(!app.has_meta("private_fleet_request"))return false;
    const auto request=Json::parse(bytes(String(app.get_meta("private_fleet_request"))));
    begin_private_fleet_measurement(*app.sim,request);
    app.sim->settings["combatBenchmark"]["loadingWallMs"]=double(Time::get_singleton()->get_ticks_usec()-uint64_t(int64_t(app.get_meta("private_fleet_loaded_us"))))/1000.;
    app.combat_frame_samples.clear();app.set_meta("combat_previous_simulation_time",app.sim->time);app.sim->paused=false;return true;
}
void tick_private_fleet_input(MoonFlightApp& app){
    if(!app.has_meta("private_fleet_request")||!app.has_meta("combat_measurement_restarted")||!app.canvas)return;
    const double elapsed=app.run_elapsed-3.;const Array schedule=app.get_meta("private_fleet_input_schedule");int index=app.get_meta("private_fleet_input_index",0);
    while(index<schedule.size()){
        const Dictionary e=schedule[index];if(double(e["atS"])>elapsed)break;
        const String kind=e["kind"];const auto rect=app.canvas->get_global_rect();const Vector2 point=rect.position+Vector2(float(double(e["x"])*rect.size.x),float(double(e["y"])*rect.size.y));
        if(kind=="pan-move"){
            const Vector2 prior=app.get_meta("private_fleet_pan_point",point);Ref<InputEventMouseMotion> event;event.instantiate();event->set_position(point);event->set_global_position(point);event->set_relative(point-prior);event->set_button_mask(MOUSE_BUTTON_MASK_MIDDLE);app.get_viewport()->push_input(event,true);
        }else{
            Ref<InputEventMouseButton> event;event.instantiate();event->set_position(point);event->set_global_position(point);event->set_button_index(kind=="wheel-in"?MOUSE_BUTTON_WHEEL_UP:kind=="wheel-out"?MOUSE_BUTTON_WHEEL_DOWN:MOUSE_BUTTON_MIDDLE);event->set_pressed(kind!="pan-end");if(kind=="pan-begin")event->set_button_mask(MOUSE_BUTTON_MASK_MIDDLE);app.get_viewport()->push_input(event,true);
        }
        app.set_meta("private_fleet_pan_point",point);++index;app.set_meta("private_fleet_input_index",index);
    }
}
Json self_test_private_fleet_measurement(MoonFlightApp& app){
    int checks=0;auto check=[&](bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);};
    const String save_path="user://private_fleet_selftest.save.json",source_path="user://private_fleet_selftest.ship.json";
    Simulation staged(app.catalog.get());setup_combat_benchmark(staged,"single-laser-sphere-small");staged.paused=true;staged.settings.erase("combatBenchmark");write(save_path,staged.save());write(source_path,staged.player()->blueprint);
    Json request={{"format","moonflight-private-fleet-request"},{"version",1},{"caseId","native-private-test"},{"mode","mixed"},{"shipsPerSide",1},{"distanceKm",10},{"saveFile","private_fleet.save.json"},{"sourceFile","private_source.ship.json"},{"saveSHA256",bytes(FileAccess::get_sha256(save_path))},{"sourceSHA256",bytes(FileAccess::get_sha256(source_path))}};
    auto original=std::move(app.sim);app.sim=std::make_unique<Simulation>(app.catalog.get());const auto camera=app.camera;const double scale=app.ship_scale;const auto preferences=app.preferences;
    auto restore=[&]{app.sim=std::move(original);app.camera=camera;app.ship_scale=scale;app.preferences=preferences;for(const auto* key:{"private_fleet_request","private_fleet_input_schedule","private_fleet_input_index","private_fleet_loaded_us","combat_benchmark_case","fixture_verification"})if(app.has_meta(key))app.remove_meta(key);DirAccess::remove_absolute(save_path);DirAccess::remove_absolute(source_path);};
    try{
        check(private_material_detail(request)=="ultra","legacy private request retains ultra default");
        auto high=request;high["quality"]={{"materialDetail","high"}};configure_private_quality(app,high);
        check(text(app.preferences,"materialDetail")=="high"&&number(app.preferences,"renderScale")==1&&flag(app.preferences,"showShadows")&&flag(app.preferences,"showParticles")&&flag(app.preferences,"showEffects"),"validated private high request changes only requested material tier and retains full effects");
        auto ultra=request;ultra["quality"]={{"materialDetail","ultra"}};configure_private_quality(app,ultra);check(text(app.preferences,"materialDetail")=="ultra","explicit private ultra request is applied");
        auto snapshot=[&]{Json ships=Json::array();for(const auto& ship:app.sim->ships)ships.push_back(ship.to_json());return Json{{"ships",ships},{"time",app.sim->time},{"settings",app.sim->settings},{"player",app.sim->player_id},{"projectiles",app.sim->projectiles},{"debris",app.sim->expanded_debris_records()},{"beams",app.sim->beams},{"events",app.sim->events},{"nodes",app.sim->nodes},{"rng",app.sim->rng_state},{"nextId",app.sim->next_id}};};
        const auto untouched=snapshot(),unchanged_preferences=app.preferences;
        for(const auto& quality:std::vector<Json>{Json::array(),Json{{"materialDetail","low"}},Json{{"materialDetail",1}}}){auto invalid=request;invalid["quality"]=quality;bool denied=false;try{load(app,invalid,save_path,source_path);}catch(const std::invalid_argument&){denied=true;}check(denied&&snapshot()==untouched&&app.preferences==unchanged_preferences,"invalid private quality is rejected before world or preference mutation");}
        for(const auto& value:std::vector<Json>{Json(1),Json("true"),Json::array()}){auto invalid=request;invalid["saveFinalState"]=value;bool denied=false;try{load(app,invalid,save_path,source_path);}catch(const std::invalid_argument&){denied=true;}check(denied&&snapshot()==untouched&&app.preferences==unchanged_preferences,"saveFinalState must be a boolean before world restoration");}
        auto bad=request;bad["saveSHA256"]=std::string(64,'0');bool rejected=false;try{load(app,bad,save_path,source_path);}catch(const std::invalid_argument&){rejected=true;}check(rejected,"private fleet must reject bad SHA before restoration");
        bad=request;bad["saveFile"]="../private_fleet.save.json";rejected=false;try{load(app,bad,save_path,source_path);}catch(const std::invalid_argument&){rejected=true;}check(rejected,"private fleet must reject path escape");
        auto save_request=request;save_request["saveFinalState"]=true;load(app,save_request,save_path,source_path);check(flag(Json::parse(bytes(String(app.get_meta("private_fleet_request")))),"saveFinalState"),"validated final-state opt-in propagates to measurement audit");
        load(app,request,save_path,source_path);check(!flag(Json::parse(bytes(String(app.get_meta("private_fleet_request")))),"saveFinalState"),"legacy requests do not save final state");const auto before=app.sim->player()->to_json();for(int i=0;i<10;++i)app.sim->tick(.25);check(app.sim->paused&&app.sim->time==0&&app.sim->projectiles.empty(),"private fleet stays paused through normal loading");
        restart_combat_measurement(app);check(!app.sim->paused&&app.sim->time==0&&app.sim->player()->to_json()==before,"measurement epoch does not reset or advance private fleet");
        app.sim->tick(1./60);check(app.sim->time>0&&number(app.sim->settings["combatBenchmark"],"integrationSteps")>0,"first real private fleet step is recorded");
        restore();return {{"passed",true},{"checks",checks}};
    }catch(...){restore();throw;}
}
}
