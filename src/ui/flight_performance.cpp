#include "flight_performance.hpp"
#include "core/systems.hpp"
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/time.hpp>
#include <limits>

namespace godot {
using namespace moonflight;
namespace {
struct Frame {
    double wall_ms,simulation_delta,physics_ms,draw_ms;
    size_t bodies,parts;
    int drawn,culled;
    bool limited;
};
struct Measurement {
    MoonFlightApp* owner=nullptr;
    std::string kind;
    Json families=Json::object();
    Vec2d minimum,maximum;
    Vector2 fitted_viewport;
    double opening_ms=0,previous_sim_time=0;
    std::vector<Frame> frames;
};
Measurement measurement;
bool live_part(const Json& part){return !flag(part,"destroyed")&&flag(part,"attached",true);}
Json live_families(const Ship& ship){
    std::map<std::string,size_t> counts;
    for(const auto& part:ship.parts)if(live_part(part))++counts[text(part,"typeId")];
    return counts;
}
void fit_camera(MoonFlightApp& app,const Vector2& viewport){
    auto* player=app.sim->player();
    if(!player||viewport.x<=80||viewport.y<=80)return;
    const auto& box=measurement;
    const auto& cm=player->stats.at("com");
    app.camera={(box.minimum.x+box.maximum.x)*.5-number(cm,"x"),(box.minimum.y+box.maximum.y)*.5-number(cm,"y")};
    app.ship_scale=std::min((viewport.x-64.)/(box.maximum.x-box.minimum.x),(viewport.y-64.)/(box.maximum.y-box.minimum.y));
    measurement.fitted_viewport=viewport;
}
}
bool apply_flight_performance_fixture(MoonFlightApp& app,const std::string& command){
    const auto kind=command.rfind("fixture:",0)==0?command.substr(8):command;
    if(kind!="flight10000-catalog"&&kind!="flight10000-same")return false;
    const auto begin=Time::get_singleton()->get_ticks_usec();
    const auto path=kind=="flight10000-same"?"res://data/performance/flight10000-same.json":"res://data/performance/flight10000-catalog.json";
    const auto file=FileAccess::open(path,FileAccess::READ);
    if(file.is_null())throw std::runtime_error(std::string("Missing flight benchmark blueprint: ")+path);
    const auto blueprint=Json::parse(file->get_as_text().utf8().get_data());
    if(blueprint.at("parts").size()!=10000)throw std::runtime_error("Flight benchmark requires 10000 authored parts");
    app.cancel_laboratory();
    auto& sim=*app.sim;
    sim.systems_step=update_systems;
    sim.start_flight(blueprint,false);
    auto* player=sim.player();
    if(sim.ships.size()!=1||!player||player->parts.size()!=10000||player->crashed)
        throw std::runtime_error("Flight fixture failed its connected live-body requirement");
    player->state.theta=0;player->hold_angle=0;
    sim.paused=false;sim.warp=1;sim.throttle=0;sim.fire_latched=false;sim.engine_latched=false;
    if(player->ai||friendly_ai_proxy_enabled(*player))throw std::runtime_error("Unexpected autonomous flight");
    app.started=true;app.page="flight";app.map_view=false;app.flight_drawer="";app.flight_part_id.clear();app.flight_keys.clear();
    measurement={};measurement.owner=&app;measurement.kind=kind;
    measurement.families=live_families(*player);
    if(measurement.families.size()!=(kind=="flight10000-same"?1:app.catalog->parts.size()))
        throw std::runtime_error("Flight fixture catalog coverage mismatch");
    const auto inf=std::numeric_limits<double>::infinity();
    measurement.minimum={inf,inf};measurement.maximum={-inf,-inf};
    for(const auto& part:player->parts)for(const auto& ring:app.catalog->collision_polygons(part))for(const auto point:ring){
        measurement.minimum.x=std::min(measurement.minimum.x,point.x);measurement.minimum.y=std::min(measurement.minimum.y,point.y);
        measurement.maximum.x=std::max(measurement.maximum.x,point.x);measurement.maximum.y=std::max(measurement.maximum.y,point.y);
    }
    measurement.previous_sim_time=sim.time;measurement.frames.reserve(4096);
    fit_camera(app,app.get_size());
    app.set_meta("flight_performance",true);
    const Json initial={{"case","fixture:"+kind},{"partCount",player->parts.size()},{"familyCounts",measurement.families},{"physicalEdges",player->connections.size()},{"initialShips",sim.ships.size()}};
    app.set_meta("fixture_verification",String::utf8(initial.dump().c_str()));
    app.rebuild();
    measurement.opening_ms=(Time::get_singleton()->get_ticks_usec()-begin)/1000.;
    return true;
}
void tick_flight_performance_fixture(MoonFlightApp& app){
    if(measurement.owner!=&app||app.page!="flight"||!app.canvas)return;
    const auto size=app.canvas->get_size();
    if(size!=measurement.fitted_viewport)fit_camera(app,size);
    app.canvas->queue_redraw();
    const auto& sim=*app.sim;
    if(app.run_elapsed>=3&&!app.frame_times.empty()&&measurement.frames.size()<40000){
        const auto& counters=app.canvas->effect_counts;
        const auto* player=sim.player();
        measurement.frames.push_back({app.frame_times.back(),sim.time-measurement.previous_sim_time,app.last_physics_ms,app.last_draw_ms,sim.ships.size(),player?player->parts.size():0,int(number(counters,"drawnParts")),int(number(counters,"culledParts")),sim.physics_limited});
    }
    measurement.previous_sim_time=sim.time;
}
Json flight_performance_report(MoonFlightApp& app){
    if(measurement.owner!=&app||!app.has_meta("flight_performance"))return Json();
    const auto& sim=*app.sim;
    const auto* player=sim.player();
    Json frames=Json::array();
    for(const auto& f:measurement.frames)frames.push_back({{"frameMs",f.wall_ms},{"simulationDelta",f.simulation_delta},{"physicsMs",f.physics_ms},{"previousDrawPreparationMs",f.draw_ms},{"bodies",f.bodies},{"parts",f.parts},{"drawnParts",f.drawn},{"culledParts",f.culled},{"limited",f.limited}});
    const auto size=app.canvas?app.canvas->get_size():Vector2{};
    const auto& b=measurement;
    return {{"case",b.kind},{"initialPartCount",10000},{"familyCounts",b.families},{"liveFamilyCounts",player?live_families(*player):Json::object()},{"actualParts",player?player->parts.size():0},{"actualBodies",sim.ships.size()},{"visibleParts",app.canvas?number(app.canvas->effect_counts,"drawnParts"):0},{"culledParts",app.canvas?number(app.canvas->effect_counts,"culledParts"):0},{"visibleBodies",app.canvas?number(app.canvas->effect_counts,"visibleShips"):0},{"actualEdges",player?player->connections.size():0},{"catalogPartTypes",app.catalog->parts.size()},{"requestedWarp",sim.warp},{"simulationSeconds",sim.time},{"paused",sim.paused},{"engineFiring",sim.engine_latched},{"autopilot",player&&(player->ai||friendly_ai_proxy_enabled(*player))},{"realSystems",bool(sim.systems_step)},{"openingMs",b.opening_ms},{"viewportWidth",size.x},{"viewportHeight",size.y},{"pixelsPerMetre",app.ship_scale},{"cameraX",app.camera.x},{"cameraY",app.camera.y},{"physicalBoundsM",{{"xMin",b.minimum.x},{"xMax",b.maximum.x},{"yMin",b.minimum.y},{"yMax",b.maximum.y}}},{"samples",std::move(frames)}};
}
}
