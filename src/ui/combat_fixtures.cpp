#include "combat_fixtures.hpp"
#include "private_fleet_fixtures.hpp"
#include "core/combat_benchmark.hpp"
#include "core/debris.hpp"
#include "godot/app.hpp"
#include <godot_cpp/classes/os.hpp>
#include <algorithm>
using namespace moonflight;
namespace godot {
namespace {
void start(MoonFlightApp& app,const std::string& id){
    const auto args=OS::get_singleton()->get_cmdline_user_args();
    int ships_per_side=1;for(int i=0;i+1<args.size();++i)if(args[i]=="--benchmark-ships-per-side")ships_per_side=String(args[i+1]).to_int();
    setup_combat_benchmark(*app.sim,id,0x5b5e2026u,ships_per_side);
    bool overview=false;for(int i=0;i+1<args.size();++i)if(args[i]=="--benchmark-view")overview=args[i+1]=="overview";
    const double distance=number(app.sim->settings["combatBenchmark"]["initial"],"distanceKm",10);
    app.camera=overview?Vec2d{distance*500,0}:Vec2d{};app.ship_scale=overview?std::min(.4,1150./(distance*1000+300.)):35.;
    if(!overview)if(const auto* own=app.sim->player())for(const auto& part:own->parts)if(text(part,"id")==own->id){const auto com=own->stats.value("com",Json::object());app.camera=rotate(Vec2d{number(part,"x")-number(com,"x"),number(part,"y")-number(com,"y")},own->state.theta);break;}
    app.sim->settings["combatBenchmark"]["renderView"]=overview?"both-ships-overview":"player-impact-closeup";
    // Identical post-combat load for both observation points. No changes to
    // ordinary missions or existing benchmark views.
    for(int i=0;i+1<args.size();++i)if(args[i]=="--benchmark-view"){
        const String view=args[i+1];
        if(view!="enemy-paused"&&view!="player-paused"&&view!="enemy-live"&&view!="player-live")continue;
        auto& world=*app.sim;
        auto* player=world.player();auto* enemy=world.ship("p-bench-e0-root");
        if(!player||!enemy)throw std::runtime_error("Missing observation target");
        auto& at=view.begins_with("enemy")?enemy->state:player->state;
        app.camera={(at.x-player->state.x)*1000.,(at.y-player->state.y)*1000.};
        app.ship_scale=2.108;
        world.paused=view.ends_with("paused");
        for(int j=0;j<2;++j){
            Ship spent;spent.id="bench-spent-"+std::to_string(j);spent.faction="neutral";
            spent.state=player->state;spent.state.y+=1.5+j*.2;
            auto p=app.catalog->default_part("tank-large",spent.id);
            p["fuelKg"]=0.;spent.parts=Json::array({p});world.refresh_ship_stats(spent);
            spent.parts[0]["destroyed"]=true;
            emit_destroyed_debris(world,spent,spent.stats);
        }
        world.settings["combatBenchmark"]["renderView"]=std::string(view.utf8().get_data());
        break;
    }
    app.sim->settings["combatBenchmark"]["renderCameraInitialOffsetM"]={{"x",app.camera.x},{"y",app.camera.y}};
    app.sim->settings["combatBenchmark"]["renderScalePixelsPerMetre"]=app.ship_scale;
    for(int i=0;i<args.size();++i)if(args[i]=="--profile-combat")app.sim->settings["profileCombatSystems"]=true;
    app.combat_frame_samples.clear();app.combat_frame_samples.reserve(4096);
    app.set_meta("combat_previous_simulation_time",0.);
    app.set_meta("fixture_verification",String::utf8(combat_benchmark_summary(*app.sim).dump().c_str()));
}
}
bool apply_combat_fixture(MoonFlightApp& app,const std::string& kind){
    if(apply_private_fleet_fixture(app,kind))return true;
    if(kind.rfind("combat-",0)!=0)return false;
    const std::string id=kind.substr(7);start(app,id);
    app.cancel_laboratory();app.started=true;app.page="flight";app.map_view=false;
    app.flight_drawer="";app.flight_part_id.clear();
    app.preferences["materialDetail"]="ultra";app.preferences["renderScale"]=1.;
    app.preferences["showEffects"]=true;app.preferences["showParticles"]=true;app.preferences["showShadows"]=true;app.preferences["showPartBoxes"]=false;
    double capture_seconds=10.;
    const auto args=OS::get_singleton()->get_cmdline_user_args();
    for(int i=0;i+1<args.size();++i)if(args[i]=="--benchmark-capture-seconds")capture_seconds=std::clamp(double(String(args[i+1]).to_float()),0.,120.);
    app.set_meta("combat_benchmark_case",String::utf8(id.c_str()));app.set_meta("capture_ui_after_simulation_seconds",capture_seconds);
    app.rebuild();return true;
}
void restart_combat_measurement(MoonFlightApp& app){
    if(begin_private_fleet_fixture(app))return;
    if(!app.has_meta("combat_benchmark_case"))return;
    auto id=std::string(String(app.get_meta("combat_benchmark_case")).utf8().get_data());start(app,id);
}
}
