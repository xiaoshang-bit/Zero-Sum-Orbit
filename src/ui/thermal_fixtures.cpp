#include "thermal_fixtures.hpp"
#include "godot/app.hpp"
#include "core/systems.hpp"
#include "core/panels.hpp"
#include "core/weapon_thermal.hpp"
#include "core/laser_geometry.hpp"
#include "core/radar_geometry.hpp"
#include "core/crew_model.hpp"
#include <stdexcept>

using namespace moonflight;
namespace godot {
namespace {
Json& named(Ship& ship,const std::string& id){for(auto& p:ship.parts)if(text(p,"id")==id)return p;throw std::runtime_error("Thermal fixture lost "+id);}
Json radiator(Catalog& c,const std::string& id,bool high,double x,double y){auto p=c.default_part("radiator-panel",id,x,y);p["size"]={{"width",4.},{"height",2.}};p["thermalCircuit"]=high?"high":"low";p["radiatorMaterialId"]=high?"nb-zr":"graphite-copper";p["panelFrameMaterialId"]="none";p["temperatureK"]=285.;return p;}
void weld_bench(Catalog& c,Ship& ship){for(auto& p:ship.parts){const auto& d=c.definition(p);p["health"]=number(d,"hp");p["attached"]=true;p["destroyed"]=false;p["enabled"]=true;if(!p.contains("temperatureK"))p["temperatureK"]=285.;initialize_panel_thermal(p,d);}ship.connections=Json::array();for(size_t i=1;i<ship.parts.size();++i)ship.connections.push_back(Json::array({ship.parts[0]["id"],ship.parts[i]["id"]}));ship.connectivity_stamp.clear();ship.blueprint={{"rootId",ship.parts[0]["id"]},{"parts",ship.parts}};}
Json sample(Simulation& sim){auto& ship=*sim.player();Json parts=Json::array();for(const auto& p:ship.parts){const auto& d=sim.catalog->definition(p);if(!weapon_thermal_active(d)&&text(d,"category")!="thermal")continue;Json item={{"id",text(p,"id")},{"meanK",number(p,"temperatureK",285.)},{"bodyK",weapon_body_temperature(p,d)},{"localK",weapon_local_temperature(p,d)},{"heatGeneratedJ",number(p,"weaponHeatGeneratedJ")},{"thermalTrip",flag(p,"weaponThermalTrip")},{"status",text(p,"weaponStatus")}};if(text(d,"category")=="thermal")item["nodesK"]=panel_temperature_nodes(p);parts.push_back(item);}return {{"timeS",sim.time},{"parts",parts},{"loops",ship.runtime.value("cppThermalLoops",Json::object())}};}
void source_bench(Simulation& sim,bool laser){
    auto& c=*sim.catalog;sim.player_id="thermal-observer";sim.target_id="ship:thermal-target";
    Ship own;own.id=sim.player_id;own.faction="friendly";own.name=laser?"激光低温回路热浸验证":"连续发射枪管热浸验证";own.state={0,1e9,0,0,0,0,0};
    auto emitter=c.default_part(laser?"laser-sphere-small":"gun-railgun-sniper","p-emitter",-3,0);const double aim=laser?PI/2:0;
    emitter[laser?"laserFiring":"gunFiring"]=true;emitter[laser?"laserTargetKey":"gunTargetKey"]=sim.target_id;emitter[laser?"laserAimAngle":"gunAimAngle"]=aim;emitter["temperatureK"]=laser?428.5:285.;if(!laser)emitter["ammo"]=1000.;
    auto cabin=c.default_part("crew-cabin","p-crew",-60,-40);cabin["size"]={{"width",30.},{"height",6.}};cabin["crewCount"]=crew_capacity(c.parts.at("crew-cabin"),30.,6.);cabin["crewAlive"]=cabin["crewCount"];
    own.parts=Json::array({emitter,radiator(c,"p-radiator",!laser,2,0),cabin,c.default_part("battery-5kwh","p-battery",-80,-40),c.default_part("radar-search-small","p-search",-90,-40),c.default_part("radar-phased-panel","p-tracker",-100,-40)});
    for(auto& p:own.parts){if(text(p,"id")=="p-search")p["angle"]=aim-PI/2;if(text(p,"id")=="p-tracker"){auto face=radar_geometry(c.definition(p)).faces.front();p["angle"]=aim-(face.min_angle+face.max_angle)/2;}}
    own.runtime={{"radarEnabled",true},{"communicationsEnabled",true},{"commandLink",{{"connected",true}}},{"radarLockKey",sim.target_id},{"loadW",0.},{"generationW",0.}};weld_bench(c,own);own.stats=c.mass_properties(own.parts);
    // A prescribed mechanical bench holds the emitter/target still. Infinite
    // electricity supplies a test power bus; real conversion and heat remain.
    c.parts["thermal-fixture-target"]={{"id","thermal-fixture-target"},{"category","structure"},{"width",50.},{"height",50.},{"dryMassKg",1e10},{"hp",1e12}};
    Ship target;target.id="thermal-target";target.faction="enemy";target.parts=Json::array({{{"id","p-target"},{"typeId","thermal-fixture-target"},{"x",0.},{"y",0.},{"angle",0.},{"health",1e12},{"temperatureK",285.}}});target.stats=c.mass_properties(target.parts);target.blueprint={{"rootId","p-target"},{"parts",target.parts}};sim.ships={own,target};
}
void hold_bench(Simulation& sim,bool laser){auto& own=*sim.player();own.state={0,1e9,0,0,0,0,sim.time};const auto& p=named(own,"p-emitter");const auto& d=sim.catalog->definition(p);const auto cm=own.stats.at("com");const double aim=laser?PI/2:0;auto mouth=laser?laser_muzzle(d,aim):Vec2d{};auto destination=Vec2d{number(p,"x")+mouth.x-number(cm,"x"),number(p,"y")+mouth.y-number(cm,"y")}/1000+Vec2d{std::cos(aim),std::sin(aim)}*10.;sim.ship("thermal-target")->state={destination.x,1e9+destination.y,0,0,0,0,sim.time};own.runtime["commandLink"]={{"connected",true}};}
}

bool apply_thermal_fixture(MoonFlightApp& app,const std::string& kind){
    const bool circuits=kind=="thermal-circuits",weapons=kind=="thermal-weapons",laser=kind=="thermal-laser";if(!circuits&&!weapons&&!laser)return false;
    app.cancel_laboratory();app.lab_running=false;auto& sim=*app.sim;sim.ships.clear();sim.projectiles=Json::array();sim.debris=Json::array();sim.beams=Json::array();sim.time=0;sim.settings={{"realtimeBudget",false},{"infiniteElectricity",true},{"indestructible",true}};sim.mode="manual";sim.systems_step=nullptr;sim.paused=false;
    Json trace=Json::array();double external_j=0;bool trip=false;
    if(circuits){
        sim.player_id="thermal-observer";Ship own;own.id=sim.player_id;own.faction="friendly";own.name="独立冷热回路持续热负荷";own.state={0,1e9,0,0,0,0,0};auto high=app.catalog->default_part("gun-railgun-sniper","p-ht-source",-3,2.4);auto low=app.catalog->default_part("laser-sphere-small","p-lt-source",-3,-2.4);own.parts=Json::array({high,radiator(*app.catalog,"p-ht-radiator",true,2,2.4),low,radiator(*app.catalog,"p-lt-radiator",false,2,-2.4)});weld_bench(*app.catalog,own);own.stats=app.catalog->mass_properties(own.parts);sim.ships.push_back(own);trace.push_back(sample(sim));
        for(int i=0;i<90000;++i){named(*sim.player(),"p-ht-source")["externalHeatW"]=1000000.;named(*sim.player(),"p-lt-source")["externalHeatW"]=10000.;external_j+=1010000.*.01;sim.advance_local_vacuum(.01);if(i%1000==999)trace.push_back(sample(sim));if(panel_temperature_nodes(named(*sim.player(),"p-ht-radiator"))[0]>780.)break;}
        const auto nodes=panel_temperature_nodes(named(*sim.player(),"p-ht-radiator"));if(!(nodes[0]>600&&nodes[0]>nodes[3]+20))throw std::runtime_error("HT load fixture did not develop a genuinely integrated hot-root gradient");
    }else{
        source_bench(sim,laser);trace.push_back(sample(sim));
        // Deliberate near-service-limit preconditioning for the very massive
        // laser, recorded below; gun starts cold. No Cp or weapon specs change.
        for(int i=0;i<90000;++i){hold_bench(sim,laser);update_systems(sim,.01);sim.advance_local_vacuum(.01);sim.projectiles=Json::array();sim.debris=Json::array();if(i%1000==999)trace.push_back(sample(sim));auto& p=named(*sim.player(),"p-emitter");trip=flag(p,"weaponThermalTrip");if(trip||(!laser&&number(p,"barrelTemperatureK")>800.))break;}
        auto& p=named(*sim.player(),"p-emitter");if(number(p,"weaponHeatGeneratedJ")<=0)throw std::runtime_error("Thermal firing fixture did not generate real source waste heat: "+text(p,"weaponStatus"));if(laser&&!trip)throw std::runtime_error("Sustained laser fixture did not reach genuine thermal protection");if(!laser&&number(p,"barrelTemperatureK")<650)throw std::runtime_error("Sustained railgun fixture did not heat its actual barrel");
    }
    trace.push_back(sample(sim));auto& own=*sim.player();const auto cm=own.stats.at("com");app.camera={-number(cm,"x"),-number(cm,"y")};sim.paused=true;app.paused_before_menu=true;app.page="flight";app.started=true;app.map_view=false;app.ship_scale=circuits?64:95;app.flight_drawer="thermal";app.flight_part_id.clear();sim.systems_step=update_systems;app.preferences["showEffects"]=true;app.preferences["showParticles"]=false;app.preferences["showShadows"]=false;
    Json proof={{"case",kind},{"integratedThermalPhysics",true},{"realFiring",!circuits},{"prescribedExternalHeatJ",external_j},{"mechanicalBenchWelds",true},{"heldPose",!circuits},{"testInfinitePowerBus",true},{"damageDisabled",true},{"thermalProtectionEnabled",true},{"initialSourceK",laser?428.5:285.},{"weaponSpecificationsUnchanged",true},{"cpUnchanged",true},{"thermalTrip",trip},{"trace",trace},{"final",sample(sim)},{"scope",circuits?"Prescribed external loads on genuine parts and radiators; not a weapon firing case":"Actual source conversion, local heating and thermal transport on a clamped bench; projectiles drained after birth, no projectile-flight or impact claim"}};
    proof["initialState"]=laser?"near-service-limit preconditioned laser, all other parts 285K":"cold start at 285K";if(circuits)proof["prescribedLoadW"]={{"high",1000000.},{"low",10000.}};if(weapons){proof["initialAmmunitionRounds"]=1000;proof["catalogRatedMagazineRounds"]=number(app.catalog->definition(named(own,"p-emitter")),"capacityRounds");proof["testMagazineOverride"]=true;proof["scope"]=text(proof,"scope")+"; extended 1000-round test magazine, not a standard magazine endurance claim";}
    app.set_meta("fixture_verification",String::utf8(proof.dump().c_str()));app.rebuild();return true;
}
}
