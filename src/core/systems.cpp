#include "vls_storage.hpp"
#include "json_storage.hpp"
#include "systems.hpp"
#include "reactor.hpp"
#include "damage_effects.hpp"
#include "truss_geometry.hpp"
#include "truss_loading.hpp"
#include "fusion_damage.hpp"
#include "armor_frame.hpp"
#include "debris.hpp"
#include "cheats.hpp"
#include "orbit.hpp"
#include "navigation.hpp"
#include "projectiles.hpp"
#include "flight_optical_sink.hpp"
#include "projectile_contact.hpp"
#include "projectile_contact_cache.hpp"
#include "projectile_broadphase.hpp"
#include "projectile_pair_bounds.hpp"
#include "projectile_reach.hpp"
#include "ciws_munition.hpp"
#include "ciws_geometry.hpp"
#include "laser_geometry.hpp"
#include "laser_optics.hpp"
#include "collision.hpp"
#include "weapon_thermal.hpp"
#include "radar_geometry.hpp"
#include "infrared_geometry.hpp"
#include "communication.hpp"
#include "kkv.hpp"
#include "kkv_intercept.hpp"
#include "engine_thermal.hpp"
#include "kkv_geometry.hpp"
#include "combat_benchmark.hpp"
#include "control_query.hpp"
#include "panels.hpp"
#include <array>
#include <limits>
#include <set>
#include <queue>
#include <stdexcept>
#include <chrono>
#include <cstring>
#include <exception>
#include <unordered_map>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>

namespace moonflight {
namespace {
constexpr double EPS = 1e-10;
constexpr double SIGMA = 5.670374419e-8;
bool alive(const Json& p) { return !flag(p,"destroyed") && flag(p,"attached",true); }
bool active(const Json& p) { return alive(p) && !flag(p,"electronicsFailed") && flag(p,"enabled",true); }
Vec2d position(const State& s) {return {s.x,s.y};}
Vec2d velocity(const State& s) {return {s.vx,s.vy};}
Vec2d point(const Json& p) {return p.is_array()&&p.size()>=2?Vec2d{p[0].get<double>(),p[1].get<double>()}:Vec2d{number(p,"x"),number(p,"y")};}
Vec2d center_of_mass(const Ship& ship){auto at=ship.stats.find("com");return at==ship.stats.end()?Vec2d{}:point(*at);}
Json point_json(Vec2d p) {Json out=Json::object();auto& fields=out.get_ref<Json::object_t&>();fields.emplace_hint(fields.end(),"x",p.x);fields.emplace_hint(fields.end(),"y",p.y);return out;}
double cross(Vec2d a,Vec2d b) {return a.x*b.y-a.y*b.x;}
double clamp(double v,double a,double b) {return std::clamp(v,a,b);}
double safe_number(const Json& p,const std::string& k,double d) {double v=number(p,k,d);if(!std::isfinite(v))throw std::invalid_argument("Nonfinite "+k);return v;}
double bounded(const Json& p,const std::string& k,double d,double a,double b) {double v=safe_number(p,k,d);if(v<a||v>b)throw std::invalid_argument("Out of range "+k);return v;}
std::string bare_id(std::string id) {if(id.rfind("ship:",0)==0)return id.substr(5);if(id.rfind("missile:",0)==0)return id.substr(8);return id;}
std::string_view text_view(const Json& value,std::string_view key){auto at=value.find(key);return at!=value.end()&&at->is_string()?std::string_view(at->get_ref<const std::string&>()):std::string_view{};}
bool canonical_key_equals(std::string_view key,std::string_view canonical){if(key.empty()||key.find(':')!=std::string_view::npos)return key==canonical;return canonical.size()>=5&&canonical.substr(0,5)=="ship:"&&canonical.substr(5)==key;}
const Json& specs(const Catalog& c,const std::string& category) {
    static const Json empty=Json::array();auto it=c.weapons.find(category);
    if(it==c.weapons.end()&&category=="kkv")it=c.weapons.find("weapons");
    return it==c.weapons.end()?empty:*it;
}
const Json& spec(const Catalog& c,const std::string& category,const std::string& id) {
    const auto& list=specs(c,category);
    if(list.is_object()&&list.contains(id))return list.at(id);
    for(const auto& v:list)if(text(v,"id")==id)return v;
    throw std::invalid_argument("Unknown "+category+" id: "+id);
}
bool cheat(const Simulation& s,const Ship& ship,const std::string& key) {return flight_cheat(s.settings,ship,key);}
enum class SystemsHotspot {readiness,prediction,rays,geometry,pay_energy,refresh_stats,control,propagation,conic,projectile_setup,projectile_copy,guidance,integration,contacts,fragment_advance,cleanup,sensor_targets,sensor_observation,sensor_tracking,laser_deposit,weapon_heat,infrared_signature,infrared_step,first_hit,weapon_steps,count};
struct SystemsProfile {
    static thread_local SystemsProfile* current;
    SystemsProfile* previous;int phase=0;
    static constexpr size_t count=static_cast<size_t>(SystemsHotspot::count);
    std::array<double,4*count> milliseconds{};std::array<uint64_t,4*count> calls{};
    Json projectile_bounds;
    explicit SystemsProfile(bool enabled):previous(current){current=enabled?this:nullptr;}
    ~SystemsProfile(){current=previous;}
    void append(Json& output) const {
        const char* phases[]={"sensors","ai","weapons","projectiles"};
        const char* names[]={"readiness","prediction","rays","geometry","payEnergy","refreshStats","control","propagation","conic","setup","copy","guidance","integration","contacts","fragmentAdvance","cleanup","sensorTargets","sensorObservation","sensorTracking","laserDeposit","weaponHeat","infraredSignature","infraredStep","firstHit","weaponSteps"};
        for(size_t i=0;i<milliseconds.size();++i)if(calls[i]){auto key=std::string("profile.")+phases[i/count]+"."+names[i%count];output[key+"Ms"]=milliseconds[i];output[key+"Calls"]=calls[i];}
        if(!projectile_bounds.is_null())output["projectileBodyIndex"]=projectile_bounds;
    }
};
thread_local SystemsProfile* SystemsProfile::current=nullptr;
struct SystemsHotspotTimer {
    SystemsProfile* profile;size_t index;std::chrono::steady_clock::time_point started;
    explicit SystemsHotspotTimer(SystemsHotspot key):profile(SystemsProfile::current),index(0){if(profile){index=profile->phase*SystemsProfile::count+static_cast<size_t>(key);started=std::chrono::steady_clock::now();}}
    void stop(){if(profile){profile->milliseconds[index]+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();++profile->calls[index];profile=nullptr;}}
    void restart(SystemsHotspot key){stop();profile=SystemsProfile::current;if(profile){index=profile->phase*SystemsProfile::count+static_cast<size_t>(key);started=std::chrono::steady_clock::now();}}
    ~SystemsHotspotTimer(){stop();}
};
struct PublicSensorQueryTimer {
    Simulation& simulation;const char* name;bool enabled;std::chrono::steady_clock::time_point started;
    PublicSensorQueryTimer(Simulation& sim,const char* key):simulation(sim),name(key),enabled(sim.settings.contains("combatBenchmark")&&flag(sim.settings,"profileCombatSystems")){if(enabled)started=std::chrono::steady_clock::now();}
    ~PublicSensorQueryTimer(){if(enabled){auto& values=simulation.settings["combatQueryProfile"];auto milliseconds=std::string(name)+"Ms",calls=std::string(name)+"Calls";values[milliseconds]=number(values,milliseconds)+std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();values[calls]=number(values,calls)+1;}}
};
struct Target {std::string id,key,owner;State state;Ship* ship=nullptr;Json* projectile=nullptr;bool valid=false;bool sensor_state_ready=false;};
// IDs remain fixed while a systems phase appends rounds and updates their live
// fields. Store indices, never array pointers, so a growing salvo cannot leave
// stale references. The scope ends before any caller can refit/restore a world.
struct ProjectileLookupScope {
    static thread_local ProjectileLookupScope* current;
    ProjectileLookupScope* previous;Simulation* simulation;
    std::unordered_map<std::string,size_t> indices;size_t indexed=0;
    explicit ProjectileLookupScope(Simulation& sim):previous(current),simulation(&sim){current=this;}
    ~ProjectileLookupScope(){current=previous;}
    void sync(){auto& packets=simulation->projectiles;if(packets.size()<indexed){indices.clear();indexed=0;}
        for(;indexed<packets.size();++indexed)indices.emplace(text(packets[indexed],"id"),indexed);}
    Json* find(const std::string& id){sync();auto at=indices.find(id);if(at==indices.end())return nullptr;
        auto& packets=simulation->projectiles;if(at->second<packets.size()&&text_view(packets[at->second],"id")==id)return &packets[at->second];
        indices.clear();indexed=0;sync();at=indices.find(id);return at==indices.end()?nullptr:&packets[at->second];}
};
thread_local ProjectileLookupScope* ProjectileLookupScope::current=nullptr;
Json* lookup_projectile(Simulation& sim,const std::string& id){auto* scope=ProjectileLookupScope::current;if(scope&&scope->simulation==&sim)return scope->find(id);for(auto& p:sim.projectiles)if(text_view(p,"id")==id)return &p;return nullptr;}

struct PartCapability {
    const Json* part;
    const Json* definition;
    size_t index=0;
    double search_range=0,tracking_range=0,search_min_echo=0,tracking_min_echo=0;
    const std::vector<RadarFace>* radar_faces=nullptr;
    double battery_limit=0;
};
// Immutable catalog facts are shared by identical parts throughout a fleet.
// Keep only this pure classification inside the query scope; every mutable
// alive/enabled/charge/crew field is still read from the actual part.
struct CapabilityDefinition {
    bool battery=false,radio=false,crew=false,controller=false,infrared=false,weapon=false,ai_weapon=false;
    double battery_limit=0,search_range=0,tracking_range=0,search_min_echo=0,tracking_min_echo=0,crew_capacity=2,crew_demand=0,dry_mass=0;
    const std::vector<RadarFace>* radar_faces=nullptr;
    CapabilityDefinition()=default;
    explicit CapabilityDefinition(const Json& d){
        battery=number(d,"capacityWh")>0;if(battery)battery_limit=number(d,"maxDischargeW",number(d,"dischargePowerW",number(d,"batteryDischargeW",number(d,"capacityWh")*100)));
        search_range=number(d,"searchRangeKm");tracking_range=number(d,"trackingRangeKm");search_min_echo=std::max(0.,number(d,"radarMinEchoStrength"));tracking_min_echo=std::max(0.,number(d,"radarLockMinEchoStrength"));
        if((search_range>0||tracking_range>0)&&is_radar_definition(d))radar_faces=&radar_geometry(d).faces;
        radio=number(d,"communicationPowerW")>0;crew=text_view(d,"category")=="crew";controller=crew||d.contains("controllerKind");
        crew_capacity=number(d,"crewCapacity",2);crew_demand=number(d,"crewDemand");dry_mass=number(d,"dryMassKg");
        infrared=d.contains("infraredId");weapon=d.contains("gunId")||d.contains("laserId");ai_weapon=weapon||d.contains("weaponId");
    }
};
using CapabilityDefinitions=std::unordered_map<const Json*,CapabilityDefinition>;
struct ShipCapabilities {
    std::vector<PartCapability> all,batteries,radars,radios,crew,controllers,infrared,weapons,ai_weapons;
    double crew_manifest=0,crew_required=0;
    ShipCapabilities()=default;
    ShipCapabilities(const Catalog& catalog,const Ship& ship,CapabilityDefinitions* shared=nullptr) {
        double workload=.5,dry_mass=0;all.reserve(ship.parts.size());
        for(size_t i=0;i<ship.parts.size();++i) {
            const auto& p=ship.parts[i];const auto& d=catalog.definition(p);CapabilityDefinition local;const CapabilityDefinition* facts;
            if(shared){auto at=shared->find(&d);if(at==shared->end())at=shared->try_emplace(&d,d).first;facts=&at->second;}else{local=CapabilityDefinition(d);facts=&local;}
            PartCapability unit{&p,&d};unit.index=i;all.push_back(unit);
            if(facts->battery){unit.battery_limit=facts->battery_limit;batteries.push_back(unit);}
            unit.search_range=facts->search_range;unit.tracking_range=facts->tracking_range;unit.search_min_echo=facts->search_min_echo;unit.tracking_min_echo=facts->tracking_min_echo;
            if(unit.search_range>0||unit.tracking_range>0){unit.radar_faces=facts->radar_faces;radars.push_back(unit);}
            if(facts->radio)radios.push_back(unit);
            if(facts->crew){crew.push_back(unit);crew_manifest+=number(p,"crewCount",facts->crew_capacity);}
            if(facts->controller)controllers.push_back(unit);
            if(alive(p)){workload+=facts->crew_demand;dry_mass+=facts->dry_mass;}
            if(facts->infrared)infrared.push_back(unit);
            if(facts->weapon)weapons.push_back(unit);
            // AI also considers loaded launchers. Preserve source part order;
            // enabled/failed/destroyed flags and ammunition remain live reads.
            if(facts->ai_weapon)ai_weapons.push_back(unit);
        }crew_required=crew_manifest>0?std::max(1.,std::ceil(workload+dry_mass/40000-1e-9)):0;
    }
};
// Capability lists live for one systems step or one public query. Battery charge,
// enabled/failure flags and runtime power are read afresh, including after a shot.
// No pointer or derived result survives to the next step or a save/restore/refit.
struct CapabilityScope {
    static thread_local CapabilityScope* current;
    const Simulation* simulation;
    CapabilityScope* previous;
    std::map<const Ship*,ShipCapabilities> ships;
    CapabilityDefinitions definitions;
    const std::map<const Ship*,ShipCapabilities>* borrowed_ships=nullptr;
    // Ship membership and identity are stable throughout this capability
    // batch, even when weapon flags change. State is refreshed before use.
    std::vector<Target> sensor_ships;bool sensor_ships_ready=false;
    // An offline receiver can publish illumination warnings, but only a hull
    // with installed tracking radar can pass the original can_lock test.
    // Membership lasts only through this read-only query phase; all actual
    // requests, power, sector and line-of-sight predicates remain live.
    std::vector<Ship*> sensor_illuminators;bool sensor_illuminators_ready=false;
    const std::vector<Ship*>* borrowed_illuminators=nullptr;
    explicit CapabilityScope(const Simulation& sim):simulation(&sim),previous(current) {
        if(current&&current->simulation==&sim)return;
        current=this;
    }
    ~CapabilityScope(){if(current==this)current=previous;}
};
thread_local CapabilityScope* CapabilityScope::current=nullptr;
const ShipCapabilities& capabilities(const Catalog& catalog,const Ship& ship,ShipCapabilities& fallback) {
    auto* scope=CapabilityScope::current;
    if(scope&&scope->simulation->catalog==&catalog){if(scope->borrowed_ships)return scope->borrowed_ships->at(&ship);auto found=scope->ships.find(&ship);if(found==scope->ships.end())found=scope->ships.emplace(&ship,ShipCapabilities(catalog,ship,&scope->definitions)).first;return found->second;}
    fallback=ShipCapabilities(catalog,ship);return fallback;
}
const std::vector<Ship*>& sensor_illumination_candidates(Simulation& sim){
    auto& scope=*CapabilityScope::current;
    if(scope.borrowed_illuminators)return *scope.borrowed_illuminators;
    if(!scope.sensor_illuminators_ready){
        scope.sensor_illuminators_ready=true;
        for(auto& ship:sim.ships){
            ShipCapabilities fallback;const auto& radar=capabilities(*sim.catalog,ship,fallback).radars;
            if(std::any_of(radar.begin(),radar.end(),[](const PartCapability& part){return part.tracking_range>0;}))scope.sensor_illuminators.push_back(&ship);
        }
    }
    return scope.sensor_illuminators;
}
// This phase changes charge, thermal telemetry and optical aim only. None is
// a catalog definition key. Release pins before AI launches or gun ammunition
// changes, and never disturb the caller's outer integration cache scope.
struct SensorDefinitionPins {
    Catalog* catalog=nullptr;
    explicit SensorDefinitionPins(Simulation& sim){if(sim.is_advancing){catalog=sim.catalog;for(const auto& ship:sim.ships)catalog->prime_readonly_definitions(ship.parts);}}
    ~SensorDefinitionPins(){if(catalog)catalog->clear_readonly_definitions();}
};
struct WeaponsStatsWriterContext {
    static thread_local Simulation* simulation;
    Simulation* previous;
    explicit WeaponsStatsWriterContext(Simulation& sim):previous(simulation){simulation=&sim;}
    ~WeaponsStatsWriterContext(){simulation=previous;}
};
thread_local Simulation* WeaponsStatsWriterContext::simulation=nullptr;
void mark_weapon_stats(Simulation& sim,Ship& ship,size_t index,StatsMutationKind kind){if(WeaponsStatsWriterContext::simulation==&sim)if(auto* scope=StatsMutationScope::current(sim))scope->mark_part(ship,index,kind);}
void mark_weapon_pose(Simulation& sim,Ship& ship){if(WeaponsStatsWriterContext::simulation==&sim)if(auto* scope=StatsMutationScope::current(sim))scope->mark_pose(ship);}
void refresh_weapon_stats(Simulation& sim,Ship& ship){if(WeaponsStatsWriterContext::simulation==&sim)if(auto* scope=StatsMutationScope::current(sim)){scope->refresh(ship);return;}sim.refresh_ship_stats(ship);}
void invalidate_part_stats(const Catalog& catalog,const Json& part){
    // Generic damage helpers know a Catalog and part, rather than their owning
    // simulation. This rare path resolves identity by address and distrusts the
    // whole affected ship, including self-hits and targets processed later.
    auto* sim=WeaponsStatsWriterContext::simulation;if(!sim||sim->catalog!=&catalog)return;
    if(auto* scope=StatsMutationScope::current(*sim))for(auto& ship:sim->ships)for(const auto& candidate:ship.parts)if(&candidate==&part){scope->invalidate(ship);return;}
}
double battery_power(const Catalog& c,const Ship& s,double dt) {
    double result=0;
    ShipCapabilities fallback;const auto& units=capabilities(c,s,fallback).batteries;
    for(const auto& unit:units)if(active(*unit.part))result+=std::min(unit.battery_limit,number(*unit.part,"chargeWh")*3600/std::max(.001,dt));
    return result;
}
double available_power(const Simulation& sim,const Ship& ship,double dt=.05) {
    if(cheat(sim,ship,"infiniteElectricity"))return 1e30;
    return std::max(0.,number(ship.runtime,"generationW")-number(ship.runtime,"loadW"))+battery_power(*sim.catalog,ship,dt);
}
bool has_controller(const Catalog& c,const Ship& ship) {
    ShipCapabilities fallback;const auto& units=capabilities(c,ship,fallback).controllers;
    for(const auto& unit:units)if(active(*unit.part)){const auto& p=*unit.part;const auto& d=*unit.definition;if(d.contains("controllerKind"))return true;if(!flag(p,"crewDisabled")&&number(p,"crewAlive",number(p,"crewCount",number(d,"crewCapacity",2)))>0)return true;}return false;
}
bool has_power(const Simulation& sim,const Ship& ship) {
    if(cheat(sim,ship,"infiniteElectricity"))return true;
    if(number(ship.runtime,"generationW")>=std::max(1.,number(ship.runtime,"basePowerW")))return true;
    ShipCapabilities fallback;for(const auto& unit:capabilities(*sim.catalog,ship,fallback).batteries)if(active(*unit.part)&&number(*unit.part,"chargeWh")>1e-8)return true;return false;
}
bool can_operate(const Simulation& sim,const Ship& ship) {
    SystemsHotspotTimer timer(SystemsHotspot::control);
    if(ship.crashed||is_orbital_debris(ship)||!has_power(sim,ship)||!has_controller(*sim.catalog,ship))return false;
    ShipCapabilities fallback;const auto& units=capabilities(*sim.catalog,ship,fallback).controllers;
    return detail::controllable_from_units(sim,ship,units)||(ship.ai&&ship.runtime.contains("combatAI")&&flag(ship.runtime["combatAI"],"active")&&flag(ship.runtime,"autonomous",true));
}
struct CrewFactors {double slew=1,precision=1;};
CrewFactors crew_factors(const Catalog& c,const Ship& ship) {
    ShipCapabilities fallback;const auto& profile=capabilities(c,ship,fallback);if(profile.crew_manifest<=0)return {};
    double available=0;for(const auto& unit:profile.crew){const auto& p=*unit.part;if(alive(p)&&!flag(p,"crewDisabled")&&!flag(p,"electronicsFailed"))available+=number(p,"crewAlive",number(p,"crewCount",number(*unit.definition,"crewCapacity",2)));}
    double fraction=clamp(std::min(available/profile.crew_manifest,available/std::max(1.,profile.crew_required)),0,1);return {available<=0?0:.2+.8*fraction,fraction};
}
struct EnergyPayment {bool funded=false;double credit=0,generated=0,stored=0;};
EnergyPayment impulse_budget(const Simulation& sim,const Ship& ship,double joules,double dt,const std::vector<PartCapability>& batteries) {
    EnergyPayment budget;
    if(!std::isfinite(joules)||available_power(sim,ship,dt)*dt+1e-7<joules)return budget;
    budget.credit=number(ship.runtime,"unstoredGenerationJ");
    budget.generated=std::min(joules,budget.credit);
    for(const auto& unit:batteries)if(active(*unit.part))budget.stored+=number(*unit.part,"chargeWh")*3600;
    budget.funded=budget.stored+1e-8>=joules-budget.generated;
    return budget;
}
bool launcher_powered(const Simulation& sim,const Ship& ship) {
    if(cheat(sim,ship,"infiniteElectricity"))return true;
    ShipCapabilities fallback;
    return impulse_budget(sim,ship,24,.2,capabilities(*sim.catalog,ship,fallback).batteries).funded;
}
bool pay_energy(Simulation& sim,Ship& ship,double joules,double dt) {
    SystemsHotspotTimer timer(SystemsHotspot::pay_energy);
    if(joules<=0||cheat(sim,ship,"infiniteElectricity"))return true;
    ShipCapabilities fallback;const auto& batteries=capabilities(*sim.catalog,ship,fallback).batteries;
    const auto budget=impulse_budget(sim,ship,joules,dt,batteries);
    if(!budget.funded)return false;
    const double credit=budget.credit,from_generation=budget.generated,stored=budget.stored,needed=joules-from_generation;
    ship.runtime["unstoredGenerationJ"]=credit-from_generation;
    for(const auto& unit:batteries)if(active(*unit.part)) {auto& p=ship.parts[unit.index];
        double fraction=stored>0?number(p,"chargeWh")*3600/stored:0;
        p["chargeWh"]=std::max(0.,number(p,"chargeWh")-needed*fraction/3600);
        mark_weapon_stats(sim,ship,unit.index,StatsMutationKind::charge);
    }
    {SystemsHotspotTimer refresh_timer(SystemsHotspot::refresh_stats);refresh_weapon_stats(sim,ship);}return true;
}
double heat_capacity(Catalog& c,const Json& part) {return weapon_thermal_capacity(part,c.definition(part));}
void heat_part(Catalog& c,Json& p,double joules) {const auto& d=c.definition(p);apply_weapon_body_heat(p,d,weapon_thermal_capacity(p,d),joules);}
void heat_weapon_local(Catalog& c,Json& p,double joules) {const auto& d=c.definition(p);apply_weapon_local_heat(p,d,weapon_thermal_capacity(p,d),joules);p["weaponHeatGeneratedJ"]=number(p,"weaponHeatGeneratedJ")+joules;}
void heat_weapon_body(Catalog& c,Json& p,double joules) {heat_part(c,p,joules);p["weaponHeatGeneratedJ"]=number(p,"weaponHeatGeneratedJ")+joules;}
bool crew_source(const Catalog& c,const Ship& s) {
    if(s.crashed)return false;
    ShipCapabilities fallback;const auto& units=capabilities(c,s,fallback).crew;
    for(const auto& unit:units){const auto& p=*unit.part;if(active(p)&&!flag(p,"crewDisabled")&&number(p,"crewAlive",number(p,"crewCount",1))>0)return true;}
    return false;
}
Json radio_power(Simulation& sim,const Ship& s,double supplied_power=NAN,std::vector<CommunicationTerminal>* terminals=nullptr) {
    double range=0,power=0;int installed=0,online_units=0;
    if(terminals)terminals->clear();
    ShipCapabilities fallback;const auto& units=capabilities(*sim.catalog,s,fallback).radios;
    for(const auto& unit:units)if(alive(*unit.part)) {
        const auto& p=*unit.part;const auto& d=*unit.definition;if(flag(p,"electronicsFailed"))continue;
        ++installed;if(!active(p)||!flag(s.runtime,"communicationsEnabled",true))continue;
        auto terminal=communication_terminal(d);if(!valid_communication_terminal(terminal))continue;
        range=std::max(range,communication_budget(terminal,terminal,0).range_km);
        if(terminals)terminals->push_back(terminal);
        power+=number(d,"communicationPowerW",number(d,"powerW"));
        ++online_units;
    }
    bool on=!s.crashed&&online_units>0&&(std::isnan(supplied_power)?available_power(sim,s):supplied_power)>=power;
    if(!on&&terminals)terminals->clear();
    // This is a like-for-like terminal reference, not a hard limit: a more
    // sensitive ground station can close a longer real pairwise link.
    return {{"online",on},{"rangeKm",on?range:0},{"requestedW",power},{"loadW",on?power:0},{"installed",installed},
      {"reason",!installed?"No communication antenna":!online_units?"Communication disabled":!on?"Insufficient radio power":"Radio online"}};
}
struct Network {
    std::map<std::string,Json> power;
    std::map<std::string,std::vector<CommunicationTerminal>> terminals;
    std::map<std::pair<std::string,std::string>,CommunicationBudget> budgets;
    std::map<std::string,std::vector<std::string>> edges,paths;
};
CommunicationBudget best_radio_link(const std::vector<CommunicationTerminal>& a,const std::vector<CommunicationTerminal>& b,double distance){
    CommunicationBudget best;for(const auto& tx:a)for(const auto& rx:b){auto link=communication_budget(tx,rx,distance);if(link.range_km>best.range_km)best=link;}return best;
}
Network communication_network(Simulation& sim) {
    Network n;struct RadioNode {std::string id;Vec2d p;bool source;};std::vector<RadioNode> nodes;
    auto earth=body("earth",sim.time);
    nodes.push_back({"ground-earth",{earth.x+(earth.r+.05)*std::cos(.35),earth.y+(earth.r+.05)*std::sin(.35)},true});
    n.terminals["ground-earth"]={ground_communication_terminal()};
    for(const auto& s:sim.ships) {
        auto p=radio_power(sim,s,NAN,&n.terminals[s.id]);n.power[s.id]=p;
        if(s.faction=="friendly"&&flag(p,"online"))nodes.push_back({s.id,position(s.state),crew_source(*sim.catalog,s)});
    }
    for(const auto& p:nodes)n.edges[p.id]={};
    for(size_t i=0;i<nodes.size();++i)for(size_t j=i+1;j<nodes.size();++j){const double distance=(nodes[i].p-nodes[j].p).length();auto link=best_radio_link(n.terminals.at(nodes[i].id),n.terminals.at(nodes[j].id),distance);if(link.connected&&line_of_sight(nodes[i].p,nodes[j].p,sim.time)) {
        n.edges[nodes[i].id].push_back(nodes[j].id);n.edges[nodes[j].id].push_back(nodes[i].id);
        n.budgets[{nodes[i].id,nodes[j].id}]=link;std::swap(link.received_ab_dbw,link.received_ba_dbw);n.budgets[{nodes[j].id,nodes[i].id}]=link;
    }}
    std::queue<std::string> queue;for(const auto& p:nodes)if(p.source){n.paths[p.id]={p.id};queue.push(p.id);}
    while(!queue.empty()){auto id=queue.front();queue.pop();for(const auto& next:n.edges[id])if(!n.paths.count(next)){n.paths[next]=n.paths[id];n.paths[next].push_back(next);queue.push(next);}}
    return n;
}
Json communication_result(Simulation& sim,const Ship& s,const Network& n) {
    Json result=n.power.at(s.id);auto path=n.paths.find(s.id);bool connected=flag(result,"online")&&path!=n.paths.end();
    result["connected"]=connected;result["path"]=path==n.paths.end()?Json::array():Json(path->second);
    auto edges=n.edges.find(s.id);result["peers"]=edges==n.edges.end()?Json::array():Json(edges->second);
    result["controlMode"]=crew_source(*sim.catalog,s)?"crew":"probe";
    if(connected&&path->second.size()>1){const auto& peer=path->second[path->second.size()-2];const auto& link=n.budgets.at({s.id,peer});result["linkPeer"]=peer;result["linkMarginDb"]=link.margin_db;result["linkRangeKm"]=link.range_km;result["receivedPowerDbW"]=link.received_ba_dbw;}
    if(flag(result,"online"))result["reason"]=connected?"Command link connected":"No reachable command node: signal below threshold or planet occlusion";
    return result;
}
Target projectile_target(Json& p) {
    if(!selectable_projectile(p))return {};
    auto id=text(p,"id");Json fallback;const Json* state=nullptr;
    if(p.contains("state"))state=&p.at("state");else if(p.is_object()){auto at=p.find("s");if(at!=p.end())state=&*at;}
    if(!state){fallback=p.value("s",Json::object());state=&fallback;}
    return {id,"missile:"+id,text(p,"ownerId",text(p,"owner")),state_from_json(*state),nullptr,&p,true};
}
Target target(Simulation& sim,const std::string& key) {
    std::string id=bare_id(key);
    if(key.rfind("missile:",0)!=0)if(auto* s=sim.ship(id);s&&!s->crashed)return {id,"ship:"+id,s->id,s->state,s,nullptr,true};
    if(auto* p=lookup_projectile(sim,id);p&&selectable_projectile(*p))return projectile_target(*p);
    // Invalid public duplicate IDs retain the old first-selectable precedence.
    else if(p)for(auto& packet:sim.projectiles)if(text_view(packet,"id")==id&&selectable_projectile(packet))return projectile_target(packet);
    if(key.rfind("body:",0)==0) {auto b=body(key.substr(5),sim.time);State s;s.x=b.x;s.y=b.y;s.vx=b.vx;s.vy=b.vy;s.t=sim.time;return {key.substr(5),key,"",s,nullptr,nullptr,true};}
    return {};
}
bool hostile(const Simulation& sim,const Ship& own,const Target& t) {
    if(t.ship)return t.ship->faction!=own.faction&&t.ship->faction!="neutral";
    if(!t.projectile)return false;
    const auto faction=projectile_faction(sim,*t.projectile);return faction!=own.faction&&faction!="neutral";
}
Vec2d radar_face_position(const Ship& ship,const Json& part,Vec2d phase_center){
    if(flag(part,"mirrored"))phase_center.y=-phase_center.y;
    auto local=rotate(phase_center,number(part,"angle"))+Vec2d{number(part,"x"),number(part,"y")}-center_of_mass(ship);
    return position(ship.state)+rotate(local,ship.state.theta)/1000;
}
bool radar_angle_in_sector(double angle,double minimum,double maximum){
    const double span=maximum-minimum;
    return span>=2*PI-1e-12||span>=0&&std::abs(wrap_angle(angle-(minimum+maximum)*.5))<=span*.5+1e-12;
}
// A sensor query phase cannot move a radar or recenter a hull. Decode its
// world face centers and user crop once; range/echo arithmetic stays in the
// exact target order and every active flag is still read at observation time.
struct RadarObservationInput {
    double angle=0,arc=360,heading=0,falloff=0;
    bool mirrored=false,custom_crop=false;
    std::vector<Vec2d> origins;
    RadarObservationInput()=default;
    RadarObservationInput(const Ship& ship,const PartCapability& unit){
        const auto& p=*unit.part;const auto& d=*unit.definition;
        angle=number(p,"angle");mirrored=flag(p,"mirrored");
        arc=std::clamp(number(p,"radarDetectionAngleDeg",unit.radar_faces?360:number(d,"detectionAngleDeg",360)),0.,360.);
        heading=number(p,"radarHeadingDeg",unit.radar_faces?0:number(d,"detectionHeadingDeg"))*PI/180;
        custom_crop=!unit.radar_faces||p.contains("radarDetectionAngleDeg")||p.contains("radarHeadingDeg");falloff=number(d,"radarFalloffKm");
        if(unit.radar_faces){origins.reserve(unit.radar_faces->size());for(const auto& face:*unit.radar_faces)origins.push_back(radar_face_position(ship,p,face.origin));}
    }
};
const RadarObservationInput& radar_observation_input(const Ship&,const PartCapability&,RadarObservationInput&);
double radar_echo_strength(const Ship& ship,const PartCapability& unit,const Target& t,bool tracking,double time){
    const auto& p=*unit.part;if(!active(p))return 0;
    const double range=tracking?unit.tracking_range:unit.search_range;if(range<=0)return 0;
    RadarObservationInput fallback;const auto& input=radar_observation_input(ship,unit,fallback);
    auto sample=[&](Vec2d origin,const RadarFace* face){
        const auto delta=position(t.state)-origin;const double distance=delta.length();
        if(!std::isfinite(distance)||distance>range)return 0.;
        double bearing=wrap_angle(std::atan2(delta.y,delta.x)-ship.state.theta-input.angle);if(input.mirrored)bearing=-bearing;
        // The drawing defines fixed electronic sectors. Heading/scan controls
        // may narrow those sectors, but cannot rotate or bridge their blind gap.
        if(face&&!radar_angle_in_sector(bearing,face->min_angle,face->max_angle))return 0.;
        if(input.custom_crop&&input.arc<360&&std::abs(wrap_angle(bearing-input.heading))>input.arc*PI/360+1e-12)return 0.;
        if(face&&!line_of_sight(origin,position(t.state),time))return 0.;
        const double falloff=input.falloff;if(falloff<=0)return 1.;
        // Normalized monostatic radar echo: two-way spreading has R^-4 tail.
        // Absolute aperture/RCS/noise calibration remains a gameplay estimate.
        const double ratio=distance/falloff;if(ratio>1e75)return 0.;
        return 1/(1+std::pow(ratio,4));
    };
    if(unit.radar_faces){double best=0;for(size_t index=0;index<unit.radar_faces->size();++index)best=std::max(best,sample(input.origins[index],&(*unit.radar_faces)[index]));return best;}
    return sample(position(ship.state),nullptr);
}
bool radar_echo_usable(const PartCapability& unit,double echo,bool tracking){
    return echo>0&&echo>=(tracking?unit.tracking_min_echo:unit.search_min_echo);
}
// Sensor queries do not spend energy or change radar/ship poses. Share their
// electrical result only inside that read-only phase/query, never across AI,
// firing, damage or another simulation step.
struct SensorPairGeometry {int8_t search=-1,tracking=-1,line_of_sight=-1,lockable=-1;double search_echo=0,tracking_echo=0;};
using SensorPairKey=std::array<uint64_t,9>;
struct SensorPowerScope {
    static thread_local SensorPowerScope* current;
    SensorPowerScope* previous;const Simulation* simulation;
    std::map<const Ship*,Json> powers;
    const std::map<const Ship*,Json>* borrowed_powers=nullptr;
    std::map<const Ship*,std::set<std::string>> weapon_locks;
    std::unordered_map<const Json*,RadarObservationInput> radar_inputs;
    // A public lock request observes the same fleet twice; ordinary sensor
    // updates use stack-local facts instead of allocating an N-by-N cache.
    bool memo_geometry=false;std::map<SensorPairKey,SensorPairGeometry> geometry;
    std::vector<Target> ships,projectiles;bool ships_ready=false,projectiles_ready=false;
    explicit SensorPowerScope(const Simulation& sim,bool memo=false):previous(current),simulation(&sim),memo_geometry(memo){if(!current||current->simulation!=&sim)current=this;}
    ~SensorPowerScope(){if(current==this)current=previous;}
};
thread_local SensorPowerScope* SensorPowerScope::current=nullptr;
const RadarObservationInput& radar_observation_input(const Ship& ship,const PartCapability& unit,RadarObservationInput& fallback){
    if(auto* scope=SensorPowerScope::current){auto at=scope->radar_inputs.find(unit.part);if(at==scope->radar_inputs.end())at=scope->radar_inputs.try_emplace(unit.part,ship,unit).first;return at->second;}
    fallback=RadarObservationInput(ship,unit);return fallback;
}
std::vector<Target>& sensor_targets(Simulation& sim,bool projectiles){
    auto& scope=*SensorPowerScope::current;auto* capabilities_scope=CapabilityScope::current;
    bool borrow=!projectiles&&capabilities_scope&&capabilities_scope->simulation==&sim;
    auto& ready=projectiles?scope.projectiles_ready:borrow?capabilities_scope->sensor_ships_ready:scope.ships_ready;auto& result=projectiles?scope.projectiles:borrow?capabilities_scope->sensor_ships:scope.ships;
    if(!ready){SystemsHotspotTimer timer(SystemsHotspot::sensor_targets);ready=true;result.reserve(projectiles?sim.projectiles.size():sim.ships.size());
        if(projectiles){for(auto& p:sim.projectiles)if(selectable_projectile(p)){auto id=text(p,"id");result.push_back({id,"missile:"+id,text(p,"ownerId",text(p,"owner")),{},nullptr,&p,true});}}
        else for(auto& ship:sim.ships)result.push_back({ship.id,"ship:"+ship.id,ship.id,{},&ship,nullptr,true});
    }return result;
}
Json calculate_radar_power(Simulation& sim,const Ship& ship) {
    double search=0,tracking=0,power=0,strength=0;int count=0;
    ShipCapabilities fallback;const auto& units=capabilities(*sim.catalog,ship,fallback).radars;
    for(const auto& unit:units)if(active(*unit.part)){++count;search=std::max(search,unit.search_range);tracking=std::max(tracking,unit.tracking_range);power+=number(*unit.definition,"powerW");strength+=std::sqrt(std::max(0.,number(*unit.definition,"powerW"))/100)+unit.search_range/15000+unit.tracking_range/10000;}
    bool on=false;if(!ship.crashed&&flag(ship.runtime,"radarEnabled",true)&&count>0){double available=available_power(sim,ship);double radio=number(radio_power(sim,ship,available),"loadW");on=available>=power+radio;}
    return {{"online",on},{"installed",count},{"strength",on?strength:0},{"rangeKm",on?std::max(search,tracking):0},{"requestedW",power},{"loadW",on?power:0},{"searchRangeKm",on?search:0},{"trackingRangeKm",on?tracking:0},{"searchOnline",on&&search>0},{"trackingOnline",on&&tracking>0}};
}
const Json& query_radar_power(Simulation& sim,const Ship& ship,Json& fallback) {
    auto* scope=SensorPowerScope::current;
    if(scope&&scope->simulation==&sim){if(scope->borrowed_powers)return scope->borrowed_powers->at(&ship);auto it=scope->powers.find(&ship);if(it==scope->powers.end())it=scope->powers.emplace(&ship,calculate_radar_power(sim,ship)).first;return it->second;}
    fallback=calculate_radar_power(sim,ship);return fallback;
}
Json radar_power(Simulation& sim,const Ship& ship) {
    if(!SensorPowerScope::current)return calculate_radar_power(sim,ship);
    Json fallback;return query_radar_power(sim,ship,fallback);
}
SensorPairGeometry* sensor_pair_geometry(const Simulation& sim,const Ship& ship,const Target& target){
    auto* scope=SensorPowerScope::current;if(!scope||scope->simulation!=&sim||!scope->memo_geometry)return nullptr;
    // Exact floating-point keys preserve signed zero and direction. Live
    // position/theta/time changes therefore never borrow an old geometric
    // result, even though the surrounding sensor scope is read-only.
    SensorPairKey key{};key[0]=static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&ship));key[1]=static_cast<uint64_t>(reinterpret_cast<uintptr_t>(target.ship));key[2]=static_cast<uint64_t>(reinterpret_cast<uintptr_t>(target.projectile));
    const std::array<double,6> values{ship.state.x,ship.state.y,ship.state.theta,target.state.x,target.state.y,sim.time};for(double value:values)if(!std::isfinite(value))return nullptr;static_assert(sizeof(double)==sizeof(uint64_t));std::memcpy(key.data()+3,values.data(),values.size()*sizeof(double));
    return &scope->geometry.try_emplace(key).first->second;
}
bool sensor_pair_visible(const Simulation& sim,const Ship& ship,const Target& target,SensorPairGeometry* cached){
    if(cached&&cached->line_of_sight>=0)return cached->line_of_sight!=0;
    bool visible=false,reference=false;ShipCapabilities fallback;
    for(const auto& unit:capabilities(*sim.catalog,ship,fallback).radars)if(active(*unit.part)){
        if(unit.radar_faces){reference=true;for(const auto& face:*unit.radar_faces)visible=visible||line_of_sight(radar_face_position(ship,*unit.part,face.origin),position(target.state),sim.time);}
        else visible=visible||line_of_sight(position(ship.state),position(target.state),sim.time);
    }
    if(!reference)visible=line_of_sight(position(ship.state),position(target.state),sim.time);
    if(cached)cached->line_of_sight=visible;return visible;
}
std::pair<bool,bool> sensor_pair_coverage(const Simulation& sim,const Ship& ship,const Target& target,const std::vector<PartCapability>& units,SensorPairGeometry* cached){
    bool calculate_search=!cached||cached->search<0,calculate_tracking=!cached||cached->tracking<0;
    bool search=!calculate_search&&cached->search!=0,tracking=!calculate_tracking&&cached->tracking!=0;
    if(!calculate_search&&!calculate_tracking)return {search,tracking};
    double search_echo=0,tracking_echo=0;for(const auto& unit:units){if(calculate_search){double echo=radar_echo_strength(ship,unit,target,false,sim.time);search_echo=std::max(search_echo,echo);search=search||radar_echo_usable(unit,echo,false);}if(calculate_tracking){double echo=radar_echo_strength(ship,unit,target,true,sim.time);tracking_echo=std::max(tracking_echo,echo);tracking=tracking||radar_echo_usable(unit,echo,true);}}
    if(cached){if(calculate_search)cached->search_echo=search_echo;if(calculate_tracking)cached->tracking_echo=tracking_echo;}
    if(cached){cached->search=search;cached->tracking=tracking;}return {search,tracking};
}
bool sensor_pair_tracking(const Simulation& sim,const Ship& ship,const Target& target,const std::vector<PartCapability>& units,SensorPairGeometry* cached){
    if(cached&&cached->tracking>=0)return cached->tracking!=0;
    bool tracking=false;double best=0;for(const auto& unit:units){double echo=radar_echo_strength(ship,unit,target,true,sim.time);best=std::max(best,echo);tracking=tracking||radar_echo_usable(unit,echo,true);}if(cached){cached->tracking=tracking;cached->tracking_echo=best;}return tracking;
}
bool can_lock(Simulation& sim,const Ship& ship,const Target& t,SensorPairGeometry* cached=nullptr) {
    if(!t.valid||t.id==ship.id||t.key.rfind("body:",0)==0||t.owner==ship.id||(t.ship&&t.ship->faction==ship.faction))return false;
    Json power_fallback;if(!flag(query_radar_power(sim,ship,power_fallback),"trackingOnline"))return false;
    if(!cached)cached=sensor_pair_geometry(sim,ship,t);if(cached&&cached->lockable>=0)return cached->lockable!=0;
    if(!sensor_pair_visible(sim,ship,t,cached)){if(cached)cached->lockable=0;return false;}
    ShipCapabilities fallback;const auto& units=capabilities(*sim.catalog,ship,fallback).radars;
    bool lockable=sensor_pair_tracking(sim,ship,t,units,cached);if(cached)cached->lockable=lockable;return lockable;
}
bool lock_requested(const Ship& ship,const Target& t){
    if(canonical_key_equals(text_view(ship.runtime,"radarLockKey"),t.key))return true;
    if(ship.ai&&canonical_key_equals(text_view(ship.runtime,"automaticRadarLockKey"),t.key))return true;
    if(ship.ai&&canonical_key_equals(ship.target_id,t.key))return true;
    // Sensor observations do not change weapon mode/firing/target fields. Cache
    // just those keys in the read-only query scope. Global requested lock keys
    // above remain fresh, including between radar_lock_target's two observations.
    if(auto* scope=SensorPowerScope::current){auto found=scope->weapon_locks.find(&ship);if(found==scope->weapon_locks.end()){std::set<std::string> keys;for(const auto& p:ship.parts)if(active(p))for(auto type:{"gun","laser"})if((ship.ai||text(p,std::string(type)+"Mode")=="auto")&&flag(p,std::string(type)+"Firing"))keys.insert(canonical_target_key(text(p,std::string(type)+"TargetKey")));found=scope->weapon_locks.emplace(&ship,std::move(keys)).first;}return found->second.count(t.key)!=0;}
    for(const auto& p:ship.parts)if(active(p))for(auto type:{"gun","laser"})if((ship.ai||text(p,std::string(type)+"Mode")=="auto")&&flag(p,std::string(type)+"Firing")&&canonical_target_key(text(p,std::string(type)+"TargetKey"))==t.key)return true;
    return false;
}
double local_damage(const Json& layer,const std::string& face,double at) {
    double value=0;if(!std::isfinite(at))return 0;
    Json fallback;const Json* sites=nullptr;if(layer.is_object()){auto at=layer.find("damageSites");if(at!=layer.end())sites=&*at;}
    if(!sites){fallback=layer.value("damageSites",Json::array());sites=&fallback;}
    for(const auto& site:*sites)if(text(site,"face")==face){double r=number(site,"radiusM"),dist=std::abs(number(site,"atM")-at);if(r>0&&dist<r)value+=number(site,"damage")*(1-dist*dist/(r*r));}
    return std::min(1.,value);
}
void wear(Json& layer,const std::string& face,double at,double radius,double amount) {
    if(std::isfinite(at)&&radius>0) {
        if(!layer.contains("damageSites"))layer["damageSites"]=Json::array();
        auto& sites=layer["damageSites"];
        for(auto& site:sites)if(text(site,"face")==face&&std::abs(number(site,"atM")-at)<std::min(radius,number(site,"radiusM"))*.5){site["damage"]=clamp(number(site,"damage")+amount,0,1);site["radiusM"]=std::max(radius,number(site,"radiusM"));return;}
        if(sites.size()<256){sites.push_back({{"face",face},{"atM",at},{"radiusM",radius},{"damage",clamp(amount,0,1)}});return;}
    }
    if(!layer.contains("integrity"))layer["integrity"]={{"front",1.},{"back",1.},{"top",1.},{"bottom",1.}};
    layer["integrity"][face]=std::max(0.,number(layer["integrity"],face,1)-amount);
}
double integrity(const Json& layer,const std::string& face,double at) {return clamp(layer.contains("integrity")?number(layer["integrity"],face,1):1,0,1)*(1-local_damage(layer,face,at));}
std::string face_for(Vec2d local) {return std::abs(local.x)>=std::abs(local.y)?(local.x>=0?"front":"back"):(local.y>=0?"top":"bottom");}
struct Hit {double fraction=std::numeric_limits<double>::infinity();std::string ship_id,part_id,projectile_id;Vec2d local,world,normal;bool planet=false;double ccd_margin_m=0;size_t ccd_queries=0;
    int passed_walls=0;
    bool rear_wall=false;
};
// A vent starts at the first pinhole. For the single-ray laser model, let
// the beam continue only when its effective illuminated area fits through
// the local aperture. Never use the sum of unrelated leakage areas.
struct LaserTrace {
    const Json& weapon;
    double range_m;
    struct Crossing {double t;const Ship* ship;const Json* part;};
    std::vector<Crossing> passed;

    bool clears(const Ship& ship,const Json& p,Vec2d local,double t,double incidence){
        const auto sites=p.find("cppImpactSites");
        if(sites==p.end())return false;
        const auto spot=laser_footprint(weapon,t*range_m);
        const double radius=std::sqrt(spot.effective_area_m2/(PI*std::max(.02,std::abs(incidence))));
        for(const auto& site:*sites){
            if(!flag(site,"tankMelt")||!flag(site,"penetrated"))continue;
            if((local-point(site)).length()+radius>number(site,"radiusM")+1e-8)continue;
            // Two consecutive edges may intersect at the same vertex.
            for(const auto& prior:passed)
                if(prior.part==&p&&std::abs(prior.t-t)*range_m<1e-6)return true;
            passed.push_back({t,&ship,&p});
            return true;
        }
        return false;
    }
};
struct PartHull {const Json* part;std::vector<std::vector<Vec2d>> polygons;double min_x=INFINITY,min_y=INFINITY,max_x=-INFINITY,max_y=-INFINITY;bool dirty=false;};
bool segment_box(Vec2d at,Vec2d direction,double min_x,double min_y,double max_x,double max_y){double first=0,last=1;for(int axis=0;axis<2;++axis){double p=axis?at.y:at.x,d=axis?direction.y:direction.x,lo=axis?min_y:min_x,hi=axis?max_y:max_x;if(std::abs(d)<1e-12){if(p<lo||p>hi)return false;}else{double a=(lo-p)/d,b=(hi-p)/d;if(a>b)std::swap(a,b);first=std::max(first,a);last=std::min(last,b);if(first>last)return false;}}return true;}
struct RayGeometryScope {
    static thread_local RayGeometryScope* current;
    struct Entry{std::vector<PartHull> values;const Json* base=nullptr;size_t count=0;};
    RayGeometryScope* previous;const Catalog* catalog;std::map<const Ship*,Entry> hulls;
    projectile_contact_detail::PartBoundsCache continuation;
    RayGeometryScope* borrowed=nullptr;bool prior_continuation=false,continuation_allowed=false;
    explicit RayGeometryScope(const Catalog* c,bool allow_continuation=false):previous(current),catalog(c){
        if(!current||current->catalog!=c){continuation_allowed=allow_continuation;current=this;}
        else{borrowed=current;prior_continuation=borrowed->continuation_allowed;borrowed->continuation_allowed=allow_continuation;
            // A new projectile phase starts with fresh bindings even when its
            // ordinary ray geometry is borrowed from an outer systems phase.
            if(allow_continuation)borrowed->continuation.clear();}
    }
    ~RayGeometryScope(){if(current==this)current=previous;else if(borrowed)borrowed->continuation_allowed=prior_continuation;}
    static PartHull gather_part(const Catalog& c,const Json& p){PartHull hull{&p,{}};if(alive(p))hull.polygons=c.collision_polygons(p,true);for(const auto& ring:hull.polygons)for(auto v:ring){hull.min_x=std::min(hull.min_x,v.x);hull.min_y=std::min(hull.min_y,v.y);hull.max_x=std::max(hull.max_x,v.x);hull.max_y=std::max(hull.max_y,v.y);}return hull;}
    static std::vector<PartHull> gather(const Catalog& c,const Ship& ship){SystemsHotspotTimer timer(SystemsHotspot::geometry);std::vector<PartHull> result;result.reserve(ship.parts.size());for(const auto& p:ship.parts)if(alive(p))result.push_back(gather_part(c,p));return result;}
    const std::vector<PartHull>& get(const Ship& ship){const auto& parts=ship.parts.get_ref<const Json::array_t&>();const Json* base=parts.empty()?nullptr:parts.data();auto found=hulls.find(&ship);if(found!=hulls.end()&&(found->second.base!=base||found->second.count!=parts.size())){hulls.erase(found);found=hulls.end();}if(found==hulls.end())found=hulls.emplace(&ship,Entry{gather(*catalog,ship),base,parts.size()}).first;else{SystemsHotspotTimer timer(SystemsHotspot::geometry);for(auto& h:found->second.values)if(h.dirty)h=gather_part(*catalog,*h.part);}return found->second.values;}
    projectile_contact_detail::LocalBounds continuation_bounds(const Ship& ship,const Json& part){
        SystemsHotspotTimer timer(SystemsHotspot::geometry);
        const auto& parts=ship.parts.get_ref<const Json::array_t&>();auto found=hulls.find(&ship);
        if(alive(part)&&found!=hulls.end()&&found->second.base==(parts.empty()?nullptr:parts.data())&&found->second.count==parts.size())
            for(const auto& hull:found->second.values)if(hull.part==&part&&!hull.dirty&&!hull.polygons.empty())
                return {hull.min_x,hull.min_y,hull.max_x,hull.max_y};
        // Dead records are absent from the ray list, but continuation used
        // their exact Catalog geometry before this optimization too.
        projectile_contact_detail::LocalBounds bounds;
        for(const auto& ring:catalog->collision_polygons(part,true))for(auto vertex:ring){
            bounds.min_x=std::min(bounds.min_x,vertex.x);bounds.min_y=std::min(bounds.min_y,vertex.y);
            bounds.max_x=std::max(bounds.max_x,vertex.x);bounds.max_y=std::max(bounds.max_y,vertex.y);
        }
        return bounds;
    }
    void invalidate(const Ship& ship){hulls.erase(&ship);continuation.invalidate(&ship);}
    void invalidate_part(const Json& part){continuation.invalidate_part(part);for(auto& entry:hulls)for(auto& h:entry.second.values)if(h.part==&part)h.dirty=true;}
};
thread_local RayGeometryScope* RayGeometryScope::current=nullptr;
double ray_circle(Vec2d origin,Vec2d delta,Vec2d center,double radius) {
    auto rel=origin-center;double a=delta.dot(delta),b=2*rel.dot(delta),c=rel.dot(rel)-radius*radius;
    if(c<=0)return 0;if(a<EPS)return INFINITY;double disc=b*b-4*a*c;if(disc<0)return INFINITY;
    double t=(-b-std::sqrt(disc))/(2*a);return t>=0&&t<=1?t:INFINITY;
}
bool member_contact(const Catalog& catalog,const Json& part){
    if(flag(part,"cppFragment"))return false;
    const auto style=truss_kind(part);
    return style==TrussKind::Giant||style==TrussKind::Adapter||catalog.definition(part).contains("fusionVariant");
}
double member_work(const Json& part,const Json& def,Json& contact){
    const bool fusion=def.contains("fusionVariant");
    const double work=fusion?fusion_contact_work(def,contact):truss_contact_work(part,def,contact);
    contact[fusion?"fusionContactWorkJ":"trussContactWorkJ"]=work;
    return work;
}
Hit ray_ship(Catalog& c,const Ship& ship,Vec2d a,Vec2d b,double radius_m=0,const std::string& skip_part="",bool skip_start_only=false,LaserTrace* light=nullptr) {
    SystemsHotspotTimer timer(SystemsHotspot::rays);
    Hit result;
    // The mass radius encloses every armored collision vertex about the COM.
    // Reject distant rays before copying/transforming any part polygons; all
    // potential contacts still use the unchanged exact polygon narrow phase.
    // Allow a turret to slew between mass-stat refreshes: its pivot lies inside
    // the original sphere, so any rotated endpoint remains within 3R.
    double bound=(number(ship.stats,"collisionRadius",number(ship.stats,"radius"))*3+std::max(0.,radius_m)+.002)/1000;
    if(!std::isfinite(ray_circle(a,b-a,position(ship.state),bound)))return result;
    Vec2d center=center_of_mass(ship);
    // Keep absolute orbital coordinates in double. Polygon coordinates are local
    // metres, so a submillimetre edge survives even near the Moon.
    Vec2d local_a=rotate((a-position(ship.state))*1000,-ship.state.theta)+center;
    Vec2d local_b=rotate((b-position(ship.state))*1000,-ship.state.theta)+center;
    Vec2d movement=local_b-local_a;
    std::vector<PartHull> temporary;auto* scope=RayGeometryScope::current;const auto* hulls=scope&&scope->catalog==&c?&scope->get(ship):&(temporary=RayGeometryScope::gather(c,ship));
    for(const auto& entry:*hulls){
        // Most local parts miss this swept ray. Reject their numeric bounds
        // before touching JSON flags or resolving a rarely used contact ID.
        double pad=std::max(0.,radius_m)+1e-6;if(!segment_box(local_a,movement,entry.min_x-pad,entry.min_y-pad,entry.max_x+pad,entry.max_y+pad))continue;
        const auto& p=*entry.part;if(!alive(p))continue;const bool same_part=!skip_part.empty()&&text_view(p,"id")==skip_part;
        if(!skip_start_only&&same_part)continue;const bool skip_start=skip_start_only&&same_part;
        // Use the actual caps and end fittings for the optical path. The
        // simplified convex collision proxy can be wider than a melt hole.
        CollisionGeometry surface;
        if(light&&!flag(p,"cppFragment")){
            const auto& def=c.definition(p);
            if(text_view(def,"category")=="tank"&&text_view(def,"shape")=="capsule"&&!def.contains("sphereVariant"))
                surface=part_surface_geometry(c,p,true);
        }
        const bool capsule=!surface.empty();
        const bool mirrored_member=flag(p,"mirrored")&&(capsule||member_contact(c,p));
        const auto& polygons=capsule?surface:entry.polygons;
        for(const auto& polygon:polygons) {
            if(polygon.size()<3)continue;
            const auto& poly=polygon;
            // A mirrored strip can reverse the winding. Offset a swept disc
            // toward the outside wall, not into the section.
            const bool inward=mirrored_member&&cross(poly[1]-poly[0],poly[2]-poly[1])<0.;
            bool inside=false;for(size_t i=0,j=poly.size()-1;i<poly.size();j=i++)if(((poly[i].y>local_a.y)!=(poly[j].y>local_a.y))&&(local_a.x<(poly[j].x-poly[i].x)*(local_a.y-poly[i].y)/(poly[j].y-poly[i].y)+poly[i].x))inside=!inside;
            Vec2d overlap_normal{};if(radius_m>0)for(size_t i=0;i<poly.size();++i){auto a0=poly[i],edge=poly[(i+1)%poly.size()]-a0;double u=clamp((local_a-a0).dot(edge)/std::max(1e-20,edge.dot(edge)),0,1);auto gap=local_a-(a0+edge*u);if(gap.dot(gap)<=radius_m*radius_m){inside=true;overlap_normal=gap;}}
            // Truss strips and engine cells are individually convex. Ignore
            // only the cell already overlapping the projectile.
            if(inside&&skip_start&&member_contact(c,p))continue;
            double first=inside&&!skip_start?0:INFINITY;Vec2d normal=overlap_normal;
            for(size_t i=0;i<poly.size();++i){
                Vec2d p0=poly[i],p1=poly[(i+1)%poly.size()],edge=p1-p0,n{edge.y,-edge.x};
                if(inward)n=n*-1.;
                n=n/std::max(1e-20,n.length());
                auto offset=p0+n*radius_m;
                double determinant=cross(movement,edge);
                if(std::abs(determinant)>EPS){
                    double t=cross(offset-local_a,edge)/determinant,u=cross(offset-local_a,movement)/determinant;
                    if(t>=0&&t<=1&&u>=0&&u<=1&&t<first&&(!skip_start||n.dot(movement)<0)){
                        // Only the pressure shell is hollow. Test the far
                        // wall independently, and retain any intervening part.
                        if(capsule && &polygon==&polygons.front() && p.contains("cppImpactSites")){
                            const auto local=rotate(local_a+movement*t-Vec2d{number(p,"x"),number(p,"y")},-number(p,"angle"));
                            if(light->clears(ship,p,local,t,n.dot(movement)/light->range_m))continue;
                        }
                        first=t;normal=n;
                    }
                }
                if(radius_m>0){
                    double t=ray_circle(local_a,movement,p0,radius_m);
                    if(t<first&&(!skip_start||((local_a+movement*t)-p0).dot(movement)<0)){
                        first=t;normal=(local_a+movement*t)-p0;
                    }
                }
            }
            if(first<result.fraction){result.fraction=first;result.ship_id=ship.id;result.part_id=text(p,"id");result.world=a+(b-a)*first;Vec2d hit=local_a+movement*first;result.local=rotate(hit-Vec2d{number(p,"x"),number(p,"y")},-number(p,"angle"));result.normal=rotate(normal/std::max(EPS,normal.length()),ship.state.theta);}
        }
    }
    return result;
}
bool polygon_contains(const std::vector<Vec2d>& poly,Vec2d p) {
    bool inside=false;for(size_t i=0,j=poly.size()-1;i<poly.size();j=i++)if(((poly[i].y>p.y)!=(poly[j].y>p.y))&&p.x<(poly[j].x-poly[i].x)*(p.y-poly[i].y)/(poly[j].y-poly[i].y)+poly[i].x)inside=!inside;return inside;
}
bool point_on_segment(Vec2d p,Vec2d a,Vec2d b) {return std::abs(cross(p-a,b-a))<=1e-9&&p.x>=std::min(a.x,b.x)-1e-9&&p.x<=std::max(a.x,b.x)+1e-9&&p.y>=std::min(a.y,b.y)-1e-9&&p.y<=std::max(a.y,b.y)+1e-9;}
bool segments_intersect(Vec2d a,Vec2d b,Vec2d c,Vec2d d) {
    double ab_c=cross(b-a,c-a),ab_d=cross(b-a,d-a),cd_a=cross(d-c,a-c),cd_b=cross(d-c,b-c);
    return (ab_c*ab_d<0&&cd_a*cd_b<0)||point_on_segment(c,a,b)||point_on_segment(d,a,b)||point_on_segment(a,c,d)||point_on_segment(b,c,d);
}
std::vector<Vec2d> laboratory_polygon(Json& parameters) {
    auto it=parameters.find("polygon");if(it==parameters.end()||!it->is_array()||it->size()<3||it->size()>64)throw std::invalid_argument("Projectile polygon requires 3 to 64 vertices");
    std::vector<Vec2d> vertices;for(const auto& vertex:*it){if(!vertex.is_object()||!vertex.contains("x")||!vertex.contains("y")||!vertex["x"].is_number()||!vertex["y"].is_number())throw std::invalid_argument("Invalid projectile polygon vertex");vertices.push_back({bounded(vertex,"x",0,-50,50),bounded(vertex,"y",0,-50,50)});}
    for(size_t i=0;i<vertices.size();++i){auto a=vertices[i],b=vertices[(i+1)%vertices.size()];if((b-a).length()<1e-7)throw std::invalid_argument("Projectile polygon has a zero-length edge");for(size_t j=i+1;j<vertices.size();++j)if(j!=i+1&&!(i==0&&j==vertices.size()-1)&&segments_intersect(a,b,vertices[j],vertices[(j+1)%vertices.size()]))throw std::invalid_argument("Projectile polygon is self-intersecting");}
    double area_twice=0;Vec2d centroid{};for(size_t i=0;i<vertices.size();++i){auto a=vertices[i],b=vertices[(i+1)%vertices.size()];double k=cross(a,b);area_twice+=k;centroid=centroid+(a+b)*k;}
    if(std::abs(area_twice)<1e-8)throw std::invalid_argument("Projectile polygon has zero area");centroid=centroid/(3*area_twice);
    double min_x=INFINITY,max_x=-INFINITY,min_y=INFINITY,max_y=-INFINITY;Json normalized=Json::array();for(auto& vertex:vertices){vertex=vertex-centroid;min_x=std::min(min_x,vertex.x);max_x=std::max(max_x,vertex.x);min_y=std::min(min_y,vertex.y);max_y=std::max(max_y,vertex.y);normalized.push_back(point_json(vertex));}
    double width=max_x-min_x,height=max_y-min_y;if(width<.001||height<.001||width>50||height>50)throw std::invalid_argument("Projectile polygon bounds must be 0.001 to 50 metres");
    parameters["polygon"]=std::move(normalized);parameters["widthM"]=width;parameters["heightM"]=height;parameters["polygonInputCentroidM"]=point_json(centroid);return vertices;
}
// Earliest boundary contact for a translated projectile polygon, including
// concave outlines. Both moving-vertex/target-edge and target-vertex/moving-edge
// events are tested, so a thin edge cannot skip a small target between samples.
Hit swept_polygon_ship(Catalog& catalog,const Ship& ship,const State& old_ship,const State& old_projectile,const State& projectile,const std::vector<Vec2d>& outline,const std::string& previous_member_part) {
    Hit result;auto center=center_of_mass(ship);std::vector<Vec2d> from,to;
    for(auto vertex:outline){auto start=position(old_projectile)+rotate(vertex,old_projectile.theta)/1000,finish=position(projectile)+rotate(vertex,projectile.theta)/1000;from.push_back(rotate((start-position(old_ship))*1000,-old_ship.theta)+center);to.push_back(rotate((finish-position(ship.state))*1000,-ship.state.theta)+center);}
    auto record=[&](double fraction,Vec2d at,Vec2d normal,const Json& part){if(fraction<0||fraction>1||fraction>=result.fraction)return;auto movement=to[0]-from[0];if(normal.length()<EPS)normal=movement*-1;if(normal.dot(movement)>0)normal=normal*-1;double theta=old_ship.theta+wrap_angle(ship.state.theta-old_ship.theta)*fraction;auto origin=position(old_ship)+(position(ship.state)-position(old_ship))*fraction;result.fraction=fraction;result.ship_id=ship.id;result.part_id=text(part,"id");result.local=rotate(at-Vec2d{number(part,"x"),number(part,"y")},-number(part,"angle"));result.normal=rotate(normal/std::max(EPS,normal.length()),theta);result.world=origin+rotate(at-center,theta)/1000;};
    for(const auto& part:ship.parts)if(alive(part))for(const auto& poly:catalog.collision_polygons(part,true))if(poly.size()>=3){
        // After a through contact skip only the strip the outline is
        // already crossing, never the rest of the frame's polygons.
        if(!previous_member_part.empty()&&text_view(part,"id")==previous_member_part){
            bool overlaps=false;
            for(auto vertex:from)if(polygon_contains(poly,vertex)){overlaps=true;break;}
            if(!overlaps)for(auto vertex:poly)if(polygon_contains(from,vertex)){overlaps=true;break;}
            for(size_t i=0;i<poly.size()&&!overlaps;++i)for(size_t j=0;j<from.size();++j)
                if(segments_intersect(poly[i],poly[(i+1)%poly.size()],from[j],from[(j+1)%from.size()])){overlaps=true;break;}
            if(overlaps)continue;
        }
        for(auto vertex:from)if(polygon_contains(poly,vertex))record(0,vertex,{},part);
        for(auto vertex:poly)if(polygon_contains(from,vertex))record(0,vertex,{},part);
        for(size_t v=0;v<from.size();++v){auto movement=to[v]-from[v];for(size_t e=0;e<poly.size();++e){auto a=poly[e],edge=poly[(e+1)%poly.size()]-a;double determinant=cross(movement,edge);if(std::abs(determinant)<EPS)continue;double fraction=cross(a-from[v],edge)/determinant,u=cross(a-from[v],movement)/determinant;if(u>=0&&u<=1)record(fraction,from[v]+movement*fraction,{edge.y,-edge.x},part);}}
        for(auto vertex:poly)for(size_t e=0;e<from.size();++e){size_t next=(e+1)%from.size();auto a=from[e],edge=from[next]-a,da=to[e]-a,de=(to[next]-from[next])-da,relative=vertex-a;double c0=cross(relative,edge),c1=cross(relative,de)-cross(da,edge),c2=-cross(da,de);std::array<double,2> roots{INFINITY,INFINITY};
            if(std::abs(c2)<EPS){if(std::abs(c1)>EPS)roots[0]=-c0/c1;}else{double disc=c1*c1-4*c2*c0;if(disc>=0){roots[0]=(-c1-std::sqrt(disc))/(2*c2);roots[1]=(-c1+std::sqrt(disc))/(2*c2);}}
            for(double fraction:roots)if(fraction>=0&&fraction<=1&&fraction<result.fraction){auto at=a+da*fraction,segment=edge+de*fraction;double length=segment.dot(segment);if(length<=EPS)continue;double u=(vertex-at).dot(segment)/length;if(u>=-1e-9&&u<=1+1e-9)record(fraction,vertex,{segment.y,-segment.x},part);}
        }
    }return result;
}
// Firing can append rounds and heat existing targets, but does not integrate
// their trajectories. Decode target positions once for this weapon phase.
// Live status is still checked for every ray and no result crosses a phase.
struct LaserRayTargetsScope {
    struct Entry{size_t index;std::string owner;Vec2d center;double radius=0;bool decoded=false;};
    static thread_local LaserRayTargetsScope* current;LaserRayTargetsScope* previous;Simulation* sim;
    std::vector<Entry> targets;size_t indexed=0;
    explicit LaserRayTargetsScope(Simulation& s):previous(current),sim(&s){current=this;}
    ~LaserRayTargetsScope(){current=previous;}
    void sync(){if(sim->projectiles.size()<indexed){targets.clear();indexed=0;}for(;indexed<sim->projectiles.size();++indexed){const auto& p=sim->projectiles[indexed];if(!ballistic_round(p))targets.push_back({indexed,text(p,"ownerId")});}}
};
thread_local LaserRayTargetsScope* LaserRayTargetsScope::current=nullptr;
Hit first_laser_hit(Simulation& sim,Vec2d a,Vec2d b,const std::string& owner,const std::string& skip_part,const Json& weapon) {SystemsHotspotTimer phase_timer(SystemsHotspot::first_hit);
    Hit result;
    constexpr double radius_m=0.;
    LaserTrace trace{weapon,std::max(EPS,(b-a).length()*1000.),{}};
    for(const auto& ship:sim.ships)if(!ship.crashed) {
        auto hit=ray_ship(*sim.catalog,ship,a,b,radius_m,ship.id==owner?skip_part:"",false,&trace);if(hit.fraction<result.fraction)result=hit;
    }
    auto packet_center=[&](const Json& p){auto ps=state_from_json(p.contains("state")?p["state"]:p["s"]);Vec2d c=position(ps);if(std::isfinite(sim.time)&&std::isfinite(ps.t)&&std::abs(sim.time-ps.t)>1e-12)c=c+velocity(ps)*(sim.time-ps.t);return c;};
    auto hit_packet=[&](const Json& p,Vec2d center,double radius){double f=ray_circle(a,b-a,center,(radius_m+radius)/1000);if(f<result.fraction){result={};result.fraction=f;result.projectile_id=text(p,"id");result.world=a+(b-a)*f;}};
    auto* packets=LaserRayTargetsScope::current;
    if(packets&&packets->sim==&sim){packets->sync();for(auto& entry:packets->targets){const auto& p=sim.projectiles[entry.index];auto status=text_view(p,"status");if(status=="spent"||status=="expired"||entry.owner==owner)continue;
        if(!entry.decoded){entry.center=packet_center(p);entry.radius=number(p,"radiusM",.1);entry.decoded=true;}hit_packet(p,entry.center,entry.radius);}}
    else for(const auto& p:sim.projectiles)if(!ballistic_round(p)&&text_view(p,"status")!="spent"&&text_view(p,"status")!="expired"&&text_view(p,"ownerId")!=owner)hit_packet(p,packet_center(p),number(p,"radiusM",.1));
    for(auto id:{"earth","moon"}){auto planet=body(id,sim.time);double f=ray_circle(a,b-a,{planet.x,planet.y},planet.r);if(f<result.fraction){result={};result.fraction=f;result.planet=true;}}
    // Ship order and polygon winding are arbitrary. Count only openings
    // before the nearest solid wall, projectile or planet.
    for(const auto& gap:trace.passed)if(gap.t<result.fraction){
        ++result.passed_walls;
        if(gap.ship->id==result.ship_id&&text_view(*gap.part,"id")==result.part_id&&result.normal.dot(b-a)>0.)
            result.rear_wall=true;
    }
    return result;
}
Json* find_part(Ship& ship,const std::string& id) {for(auto& p:ship.parts)if(text_view(p,"id")==id)return &p;return nullptr;}
Json* find_projectile(Simulation& sim,const std::string& id) {return lookup_projectile(sim,id);}
Vec2d part_position(const Ship& ship,const Json& p) {return position(ship.state)+rotate(Vec2d{number(p,"x"),number(p,"y")}-center_of_mass(ship),ship.state.theta)/1000;}
void mark_failed(Catalog& c,Json& part,double residual,const std::string& kind) {
    invalidate_part_stats(c,part);
    const auto& d=c.definition(part);part["lastDamageEnergyJ"]=residual;part["lastDamageKind"]=kind;double hp=number(d,"hp",100);double damage=residual/std::max(250.,number(d,"coreDryMassKg",number(d,"dryMassKg",1))*45)*hp;
    part["health"]=std::max(0.,number(part,"health",hp)-damage);
    // Frames erode at the actual contact, rather than becoming a flying solid
    // hull or creating ordinary destroyed-part fragments.
    if(is_armor_frame(part)){part["health"]=std::max(1.,number(part,"health"));return;}
    if(number(part,"health")<=0){part["destroyed"]=true;part["attached"]=false;reactor_shutdown(part,d,"destroyed",true);return;}
    if(number(part,"health")<hp*.5&&residual>0){part["breached"]=true;reactor_shutdown(part,d,"shell-failure",true);if(text(d,"category")=="tank")part["leakKgS"]=std::max(number(part,"leakKgS"),std::min(number(part,"fuelKg")/20,2.));if(text(d,"category")=="crew")part["pressureLeakKPaS"]=std::max(number(part,"pressureLeakKPaS"),2.);if(number(d,"capacityWh")>0){part["electronicsFailed"]=true;part["chargeWh"]=0;}else if(text(d,"category")=="sensor"||d.contains("laserId"))part["electronicsFailed"]=true;}
    part["lastDamageKind"]=kind;
}
}

bool line_of_sight(Vec2d a,Vec2d b,double time) {
    Vec2d delta=b-a;double length=delta.dot(delta);if(length<1e-20)return true;
    // Ephemerides depend only on this exact time. Preserve all intersection
    // arithmetic while avoiding repeated lunar trigonometry for fleet pairs.
    static thread_local double cached_time=std::numeric_limits<double>::quiet_NaN();
    static thread_local std::array<Body,2> planets;
    if(time!=cached_time){planets={body("earth",time),body("moon",time)};cached_time=time;}
    for(const auto& planet:planets){double t=clamp((Vec2d{planet.x,planet.y}-a).dot(delta)/length,0,1);if(t>0&&t<1&&(a+delta*t-Vec2d{planet.x,planet.y}).length()<planet.r)return false;}return true;
}
void with_capability_queries(Simulation& sim,const std::function<void()>& queries){CapabilityScope scope(sim);queries();}
Json communication_state(Simulation& sim,const std::string& id) {
    auto* ship=sim.ship(id);if(!ship)throw std::invalid_argument("Unknown ship: "+id);CapabilityScope scope(sim);return communication_result(sim,*ship,communication_network(sim));
}
void set_sensor_power(Simulation& sim,const std::string& id,bool enabled){
    auto* ship=sim.ship(id);if(!ship)throw std::invalid_argument("Unknown sensor observer: "+id);
    const bool was_enabled=flag(ship->runtime,"radarEnabled",true);
    ship->runtime["radarEnabled"]=enabled;ship->runtime["communicationsEnabled"]=enabled;
    if(!enabled||!was_enabled)invalidate_sensor_tracks(sim,*ship);
    sim.refresh_ship_stats(*ship);ship->runtime["radar"]=sensor_state(sim,id);
    ship->runtime["commandLink"]=communication_state(sim,id);
}
static Json observe_radar_contacts(Simulation& sim,Ship& observer,const std::string& id) {
    auto* ship=&observer;CapabilityScope scope(sim);SensorPowerScope power_queries(sim);Json out=radar_power(sim,*ship);out["contacts"]=Json::array();int locked=0;
    ShipCapabilities fallback;const auto& units=capabilities(*sim.catalog,*ship,fallback).radars;
    const bool online=flag(out,"online");out["illuminationWarnings"]=Json::array();Target receiver{id,"ship:"+id,id,ship->state,ship,nullptr,true};
    // Reuse only immutable identity strings and vector order inside this sensor
    // query phase. Actual state, crash/selectability and faction remain fresh
    // for each observation; the scope ends before AI, firing or damage.
    auto observe=[&](Target& t){
        if(t.ship){if(t.ship->id==id||t.ship->crashed)return;t.state=t.ship->state;if(!online&&!(hostile(sim,*ship,t)&&lock_requested(*t.ship,receiver)))return;}
        else{if(!online||!selectable_projectile(*t.projectile))return;if(!t.sensor_state_ready){const Json& packet=*t.projectile;const auto& st=packet.contains("state")?packet.at("state"):packet.at("s");t.state=state_from_json(st);t.sensor_state_ready=true;}}
        SensorPairGeometry local_geometry;auto* geometry=online?sensor_pair_geometry(sim,*ship,t):nullptr;if(!geometry)geometry=&local_geometry;
        bool search=false,tracking=false;if(online){auto coverage=sensor_pair_coverage(sim,*ship,t,units,geometry);search=coverage.first;tracking=coverage.second;}
        // Tracking / phased-array radars (e.g. radar-phased-panel/medium/large)
        // can directly acquire active KKV projectiles within their physical
        // sector and range even on ships without a separate search dish, while
        // preserving search-vs-tracking separation for distant ship contacts.
        bool direct_candidate=search||tracking&&(t.projectile!=nullptr||canonical_key_equals(text_view(ship->runtime,"radarLockKey"),t.key)||canonical_key_equals(ship->target_id,t.key));
        bool direct=direct_candidate&&sensor_pair_visible(sim,*ship,t,geometry);
        bool warning=t.ship&&hostile(sim,*ship,t)&&lock_requested(*t.ship,receiver)&&can_lock(sim,*t.ship,receiver);
        if(!online){
            // A radiation warning is not a measured position, range or orbit.
            // Never feed target truth from passive illumination to the fitter.
            if(warning)out["illuminationWarnings"].push_back({{"kind","radar-illumination"},{"enemy",true}});
            return;
        }
        if(!direct&&!warning)return;
        bool lockable=tracking&&can_lock(sim,*ship,t,geometry),lock=lockable&&lock_requested(*ship,t);
        // Direct object writes avoid the temporary two-element JSON arrays
        // produced for every field by a nested initializer-list object.
        Json detection=Json::object();detection["id"]=t.id;detection["key"]=t.key;detection["kind"]=t.ship?(is_orbital_debris(*t.ship)?"debris":"ship"):"missile";detection["distanceKm"]=(position(t.state)-position(ship->state)).length();detection["enemy"]=hostile(sim,*ship,t);detection["incoming"]=t.projectile&&bare_id(text(*t.projectile,"targetId",text(*t.projectile,"targetKey")))==id;detection["locked"]=lock;detection["lockable"]=lockable;detection["passiveOnly"]=!direct;detection["echoStrength"]=direct?std::max(geometry->search_echo,geometry->tracking_echo):0.;detection["illuminating"]=warning;detection["state"]=state_to_json(t.state);
        out["contacts"].push_back(std::move(detection));locked+=lock;
    };
    {SystemsHotspotTimer timer(SystemsHotspot::sensor_observation);
    if(online){for(auto& t:sensor_targets(sim,false))observe(t);for(auto& t:sensor_targets(sim,true))observe(t);}
    else for(auto* source:sensor_illumination_candidates(sim)){
        Target t{source->id,"ship:"+source->id,source->id,{},source,nullptr,true};observe(t);
    }}
    out["lockedCount"]=locked;return out;
}
static Json sensor_state_for_ship(Simulation& sim,Ship& ship,const std::string& id) {
    auto observed=observe_radar_contacts(sim,ship,id);
    SystemsHotspotTimer tracking_timer(SystemsHotspot::sensor_tracking);return update_sensor_tracks(sim,ship,std::move(observed));
}
Json sensor_state(Simulation& sim,const std::string& id) {
    auto* ship=sim.ship(id);if(!ship)throw std::invalid_argument("Unknown ship: "+id);
    return sensor_state_for_ship(sim,*ship,id);
}
bool radar_can_lock(Simulation& sim,const std::string& observer,const std::string& key){auto* ship=sim.ship(observer);if(!ship)return false;CapabilityScope capabilities_scope(sim);SensorPowerScope power_scope(sim);Json power_fallback;if(!flag(query_radar_power(sim,*ship,power_fallback),"trackingOnline"))return false;return !known_contact(sim,key,observer).is_null()&&can_lock(sim,*ship,target(sim,key));}
void radar_lock_target(Simulation& sim,const std::string& observer,const std::string& key){
    PublicSensorQueryTimer total_timer(sim,"radarLock");auto* ship=sim.ship(observer);if(!ship)throw std::invalid_argument("Unknown radar observer");if(key.empty()){ship->runtime["radarLockKey"]="";return;}
    // Both observations are still committed. Changing only the requested lock
    // does not change classifications or electrical power, so those pure inputs
    // may be shared across the before/check/after query sequence.
    CapabilityScope capabilities_scope(sim);SensorPowerScope power_scope(sim,true);
    {PublicSensorQueryTimer first_timer(sim,"radarFirstObservation");ship->runtime["radar"]=sensor_state(sim,observer);}
    bool lockable;{PublicSensorQueryTimer check_timer(sim,"radarLockCheck");lockable=radar_can_lock(sim,observer,key);}
    if(!lockable)throw std::runtime_error("目标超出跟踪雷达范围/射界、回波过弱或被星球遮挡");ship->runtime["radarLockKey"]=canonical_target_key(key);
    {PublicSensorQueryTimer second_timer(sim,"radarSecondObservation");ship->runtime["radar"]=sensor_state(sim,observer);}
}

Json whipple_critical_diameter(const Json& p) {
    double tw=bounded(p,"rearMm",0,.000001,1e6)/10,tb=bounded(p,"bumperMm",0,.000001,1e6)/10,spacing=bounded(p,"spacingMm",0,.000001,1e9)/10;
    double sigma=bounded(p,"rearYieldMPa",0,.000001,1e9)/6.894757293168,rhob=bounded(p,"bumperDensityKgM3",0,.000001,1e9)/1000,rhop=bounded(p,"projectileDensityKgM3",0,.000001,1e9)/1000;
    double angle=bounded(p,"angleDeg",0,0,60),cs=std::cos(angle*PI/180),speed=bounded(p,"speedMS",0,.000001,1e9)/1000,vn=speed*cs;
    auto low=[&](double v){return std::pow((tw*std::sqrt(sigma/40)+tb)/(.6*std::pow(cs,5./3)*std::sqrt(rhop)*std::pow(v,2./3)),18./19);};
    auto high=[&](double v){return 3.918*std::pow(tw,2./3)*std::pow(rhop,-1./3)*std::pow(rhob,-1./9)*std::pow(v*cs,-2./3)*std::pow(spacing,1./3)*std::pow(sigma/70,1./3);};
    double cm=vn<=3?low(speed):vn>=7?high(speed):low(3/cs)*(7-vn)/4+high(7/cs)*(vn-3)/4;
    return {{"diameterM",cm/100},{"normalSpeedMS",speed*1000*cs},{"regime",vn<=3?"low":vn>=7?"hypervelocity":"transition"},{"source","NASA SN3-91-42 eq18-20 (1991)"}};
}

namespace {
// One synchronous impact only: residual preview is read-only, and its caller
// changes no part/catalog inputs before commit. This is not a cross-hit cache.
// A successful preview certifies preparation, never its energy-dependent result.
struct ImpactPreparation {
    const Catalog* catalog=nullptr;const Json* part=nullptr;const Json* contact=nullptr;const Json* definition=nullptr;
    uint64_t epoch=0;bool ready=false,discard_tank_protection=false,open_end=false;
    std::string face,kind;double at=0,area=0,contact_area=0;bool contact_area_ready=false;Vec2d frame_local;int frame_lost=0;
    std::array<const Json*,8> materials{};
    const Json* projectile_material=nullptr;const Json* tank_material=nullptr;
    bool matches(const Catalog& c,const Json& p,const Json& hit,double footprint) const {
        return ready&&catalog==&c&&part==&p&&contact==&hit&&area==footprint&&epoch==c.definition_epoch();
    }
};
const Json* checked_tank_material_protection(const Catalog& c,const Json& part){
    if(!part.contains("tankMaterialProtection"))return nullptr;
    const auto& d=c.definition(part);const auto& state=part["tankMaterialProtection"];
    const auto material=text(d,"tankProtectionMaterialId");
    const auto category=text(d,"category");
    if(flag(part,"cppFragment")||(category!="tank"&&category!="crew")||material.empty()||number(d,"tankProtectionMm")<=0)return nullptr;
    if(!state.is_object())throw std::invalid_argument("Invalid tank material protection state");
    if(text(state,"materialId")!=material)return nullptr;
    auto valid_face=[](const std::string& face){return face=="front"||face=="back"||face=="top"||face=="bottom";};
    auto quantity=[](const Json& object,const char* key,double low,double high){auto it=object.find(key);return it!=object.end()&&it->is_number()&&std::isfinite(it->get<double>())&&it->get<double>()>=low&&it->get<double>()<=high;};
    if(state.contains("integrity")){
        if(!state["integrity"].is_object())throw std::invalid_argument("Invalid tank material integrity");
        for(const auto& kv:state["integrity"].items())if(!valid_face(kv.key())||!quantity(state["integrity"],kv.key().c_str(),0,1))throw std::invalid_argument("Invalid tank material integrity");
    }
    if(state.contains("damageSites")){
        if(!state["damageSites"].is_array()||state["damageSites"].size()>256)throw std::invalid_argument("Invalid tank material damage sites");
        for(const auto& site:state["damageSites"])if(!site.is_object()||!valid_face(text(site,"face"))||!quantity(site,"atM",-1e6,1e6)||!quantity(site,"radiusM",1e-12,1e6)||!quantity(site,"damage",0,1))throw std::invalid_argument("Invalid tank material damage site");
    }
    return &state;
}
}
void validate_tank_material_protection(const Catalog& c,Json& part){
    if(part.contains("tankMaterialProtection")&&!checked_tank_material_protection(c,part))part.erase("tankMaterialProtection");
}

namespace {
double impact_damage_residual_prepared(Catalog& c,const Json& part,double energy,double area,const Json& contact,ImpactPreparation* preparation){
    if(preparation)preparation->ready=false;
    if(!std::isfinite(energy)||energy<0||!std::isfinite(area)||area<=0)throw std::invalid_argument("Invalid damage energy or contact area");
    const auto* tank_state=checked_tank_material_protection(c,part);
    const auto& d=c.definition(part);std::string face=text(contact,"face","front"),kind=text(contact,"kind","impact");
    if(face!="front"&&face!="back"&&face!="top"&&face!="bottom")throw std::invalid_argument("Invalid armor face");
    double at=number(contact,"atM",std::numeric_limits<double>::quiet_NaN());int frame_lost=0;Vec2d frame_local;
    if(is_armor_frame(part)){
        auto profile=armor_frame_profile(part);double radius=0;for(auto q:profile)radius=std::max(radius,q.y);
        if(contact.contains("positionLocalM"))frame_local=point(contact["positionLocalM"]);
        else if(face=="front"||face=="back")frame_local={face=="front"?profile.back().x:profile.front().x,std::isfinite(at)?at:radius};
        else frame_local={std::isfinite(at)?at:(profile.front().x+profile.back().x)/2,face=="bottom"?-radius:radius};
        frame_lost=armor_frame_layers_lost(part,frame_local);face=frame_local.y<0?"bottom":"top";at=frame_local.x;
    }
    double remaining=energy;bool whipple_valid=false;
    const bool open_end=!is_armor_frame(part)&&flag(d,"armorSideOnly")&&(face=="front"||face=="back");
    const Json empty_layers=Json::array();const auto& layers=part.contains("armor")&&!open_end?part["armor"]:empty_layers;
    if(layers.size()>8)throw std::invalid_argument("Too many armor layers");
    size_t material_index=0;for(const auto& layer:layers){
        auto material=c.materials.find(text(layer,"materialId"));if(material==c.materials.end())throw std::invalid_argument("Unknown armor material");
        if(preparation)preparation->materials[material_index++]=&*material;
    }
    // Same restricted BLE and arithmetic as the committing impact path. Wear
    // follows the residual calculation, so its copies/reports are unnecessary.
    if(kind=="impact"&&layers.size()==2&&frame_lost==0&&flag(contact,"spherical")){
        const auto& rear=c.materials.at(text(layers[0],"materialId"));const auto& bumper=c.materials.at(text(layers[1],"materialId"));std::string material=text(contact,"projectileMaterialId","M-14");
        if(!c.materials.contains(material))throw std::invalid_argument("Unknown projectile material");const auto& projectile=c.materials.at(material);
        if(preparation)preparation->projectile_material=&projectile;
        double diameter=number(contact,"diameterM"),speed=number(contact,"speedMS"),angle=number(contact,"angleDeg"),spacing=(number(layers[0],"thicknessMm")/2+number(layers[1],"gapMm")+number(layers[1],"thicknessMm")/2)/1000;
        if(flag(rear,"ble")&&flag(bumper,"ble")&&flag(projectile,"ble")&&diameter>=.0004&&diameter<=.019&&speed>=500&&speed<=15000&&angle>=0&&angle<=60&&spacing/diameter>=15&&number(layers[1],"thicknessMm")/1000/diameter>=.15&&number(layers[1],"thicknessMm")/1000/diameter<=.5&&std::min(number(d,"width"),number(d,"height"))/diameter>=20&&integrity(layers[0],face,at)>=.99&&integrity(layers[1],face,at)>=.99){
            const auto whipple=whipple_critical_diameter({{"rearMm",number(layers[0],"thicknessMm")},{"bumperMm",number(layers[1],"thicknessMm")},{"spacingMm",spacing*1000},{"rearYieldMPa",number(rear,"yieldMPa")},{"bumperDensityKgM3",number(bumper,"densityKgM3")},{"projectileDensityKgM3",number(projectile,"densityKgM3")},{"speedMS",speed},{"angleDeg",angle}});
            double ratio=diameter/number(whipple,"diameterM");remaining=ratio<1?0:energy*std::max(.05,1-1/std::pow(ratio,3));whipple_valid=true;
        }
    }
    double prepared_contact_area=0;bool contact_area_ready=false;
    auto absorb_layer=[&](const Json& layer,const Json& material,double thickness_mm){
        double before=integrity(layer,face,at),thick=thickness_mm/1000;
        double flow=material.contains("yieldMPa")&&number(material,"yieldMPa")>0?(number(material,"yieldMPa")+number(material,"tensileMPa"))/2:number(material,"tensileMPa");
        if(!contact_area_ready){double face_area=(face=="front"||face=="back"?number(d,"height",1):number(d,"width",1))*number(d,"armorDepthM",1);prepared_contact_area=std::min(face_area,std::max(1e-6,area));contact_area_ready=true;}
        double contact_area=prepared_contact_area;
        double work=flow*1e6*thick*number(material,"gameFailureStrain",.02);
        double capacity=work*contact_area*before;
        if(kind=="laser")capacity=number(material,"densityKgM3",2700)*thick*contact_area*(900.*900+400000)*before;
        double take=std::min(remaining,std::max(0.,capacity));remaining-=take;
    };
    if(!whipple_valid)for(auto it=layers.rbegin();it!=layers.rend()&&remaining>0;++it){
        const auto& layer=*it;if(is_armor_frame(part)&&size_t(std::distance(layers.rbegin(),it))<size_t(frame_lost))continue;
        const auto* material=preparation?preparation->materials[layers.size()-1-size_t(std::distance(layers.rbegin(),it))]:nullptr;
        absorb_layer(layer,material?*material:c.materials.at(text(layer,"materialId")),number(layer,"thicknessMm"));
    }
    const auto tank_material=text(d,"tankProtectionMaterialId");const double tank_thickness=number(d,"tankProtectionMm");
    if(!flag(part,"cppFragment")&&(text(d,"category")=="tank"||text(d,"category")=="crew")&&!tank_material.empty()&&tank_thickness>0){
        auto material=c.materials.find(tank_material);if(material==c.materials.end())throw std::invalid_argument("Unknown reinforced tank material");
        if(preparation)preparation->tank_material=&*material;
        if(kind!="laser"&&remaining>0){const Json undamaged=Json::object();absorb_layer(tank_state?*tank_state:undamaged,*material,tank_thickness);}
    }
    if(preparation&&layers.is_array()){
        preparation->catalog=&c;preparation->part=&part;preparation->contact=&contact;preparation->definition=&d;
        preparation->epoch=c.definition_epoch();preparation->discard_tank_protection=part.contains("tankMaterialProtection")&&!tank_state;
        preparation->face=face;preparation->kind=kind;preparation->at=at;preparation->area=area;preparation->contact_area=prepared_contact_area;preparation->contact_area_ready=contact_area_ready;preparation->frame_local=frame_local;
        preparation->frame_lost=frame_lost;preparation->open_end=open_end;preparation->ready=true;
    }
    return remaining;
}
}
double impact_damage_residual_at(Catalog& c,const Json& part,double energy,double area,const Json& contact){return impact_damage_residual_prepared(c,part,energy,area,contact,nullptr);}

namespace {
// Numeric transaction for canonical live armor. Unusual public-API inputs
// retain the original JSON-copy transaction, including its exception boundary.
struct ArmorDamageScratch {
    struct Site {double at=0,radius=0,damage=0;int face=0;bool changed=false;};
    struct Layer {Json* source=nullptr;double integrity[4]={1,1,1,1};bool integrity_changed[4]={};bool had_integrity=false;size_t original_sites=0;std::vector<Site> sites;};
    std::array<Layer,8> layers;size_t count=0;bool valid=false;
    static int face_id(std::string_view face){return face=="front"?0:face=="back"?1:face=="top"?2:face=="bottom"?3:-1;}
    static const char* face_name(int face){static const char* names[]={"front","back","top","bottom"};return names[face];}
    static bool numeric(const Json& value,double& out){if(!value.is_number())return false;out=value.get<double>();return std::isfinite(out);}
    explicit ArmorDamageScratch(Json* armor){
        if(!armor||!armor->is_array()||armor->size()>layers.size())return;count=armor->size();
        for(size_t i=0;i<count;++i){auto& input=(*armor)[i];auto& layer=layers[i];if(!input.is_object())return;layer.source=&input;
            auto global=input.find("integrity");if(global!=input.end()){if(!global->is_object())return;layer.had_integrity=true;for(const auto& item:global->items()){int face=face_id(item.key());if(face<0||!numeric(item.value(),layer.integrity[face]))return;}}
            auto sites=input.find("damageSites");if(sites==input.end())continue;if(!sites->is_array()||sites->size()>256)return;
            layer.original_sites=sites->size();layer.sites.reserve(sites->size()+1);
            for(const auto& item:*sites){if(!item.is_object()||item.size()!=4)return;const auto& fields=item.get_ref<const Json::object_t&>();auto field=fields.begin();Site site;
                if(field->first!="atM"||!numeric(field->second,site.at))return;++field;
                if(field->first!="damage"||!numeric(field->second,site.damage))return;++field;
                if(field->first!="face"||!field->second.is_string())return;site.face=face_id(field->second.get_ref<const std::string&>());if(site.face<0)return;++field;
                if(field->first!="radiusM"||!numeric(field->second,site.radius))return;layer.sites.push_back(site);
            }
        }valid=true;
    }
    Layer* find(const Json& input){if(valid)for(size_t i=0;i<count;++i)if(layers[i].source==&input)return &layers[i];return nullptr;}
    double integrity_at(const Json& input,const std::string& face,double at){
        auto* layer=find(input);if(!layer)return moonflight::integrity(input,face,at);
        int side=face_id(face);double damage=0;if(std::isfinite(at))for(const auto& site:layer->sites)if(site.face==side){double r=site.radius,dist=std::abs(site.at-at);if(r>0&&dist<r)damage+=site.damage*(1-dist*dist/(r*r));}
        return clamp(layer->integrity[side],0,1)*(1-std::min(1.,damage));
    }
    void wear_at(Json& input,const std::string& face,double at,double radius,double amount){
        auto* layer=find(input);if(!layer){moonflight::wear(input,face,at,radius,amount);return;}int side=face_id(face);
        if(std::isfinite(at)&&radius>0){for(auto& site:layer->sites)if(site.face==side&&std::abs(site.at-at)<std::min(radius,site.radius)*.5){site.damage=clamp(site.damage+amount,0,1);site.radius=std::max(radius,site.radius);site.changed=true;return;}
            if(layer->sites.size()<256){layer->sites.push_back({at,radius,clamp(amount,0,1),side,true});return;}}
        layer->integrity[side]=std::max(0.,layer->integrity[side]-amount);layer->integrity_changed[side]=true;
    }
    void commit(){if(!valid)return;for(size_t i=0;i<count;++i){auto& layer=layers[i];auto& output=*layer.source;
        for(size_t j=0;j<layer.sites.size();++j){const auto& site=layer.sites[j];if(!site.changed)continue;if(j<layer.original_sites){auto& target=output["damageSites"][j];target["damage"]=site.damage;target["radiusM"]=site.radius;}
            else{if(!output.contains("damageSites"))output["damageSites"]=Json::array();output["damageSites"].push_back({{"face",face_name(site.face)},{"atM",site.at},{"radiusM",site.radius},{"damage",site.damage}});}}
        for(int face=0;face<4;++face)if(layer.integrity_changed[face]){if(!layer.had_integrity){output["integrity"]={{"front",1.},{"back",1.},{"top",1.},{"bottom",1.}};layer.had_integrity=true;}output["integrity"][face_name(face)]=layer.integrity[face];}
        layer.original_sites=layer.sites.size();for(auto& site:layer.sites)site.changed=false;for(auto& changed:layer.integrity_changed)changed=false;
    }}
};

// This synchronous projectile phase owns all ordinary armor wear. The public
// damage API and unusual records continue to build an independent transaction.
struct ArmorDamageScope {
    static thread_local ArmorDamageScope* current;
    ArmorDamageScope* previous;const Catalog* catalog;
    std::unordered_map<Json*,std::unique_ptr<ArmorDamageScratch>> values;
    explicit ArmorDamageScope(const Catalog* c):previous(current),catalog(c){current=this;}
    ~ArmorDamageScope(){current=previous;}
    static ArmorDamageScratch* acquire(const Catalog& c,const Json& part,Json* armor){
        auto* scope=current;if(!scope||scope->catalog!=&c||!armor||is_armor_frame(part))return nullptr;
        auto found=scope->values.find(armor);if(found!=scope->values.end())return found->second.get();
        auto value=std::make_unique<ArmorDamageScratch>(armor);if(!value->valid)return nullptr;
        return scope->values.emplace(armor,std::move(value)).first->second.get();
    }
    struct ExceptionGuard {
        ArmorDamageScope* scope;Json* armor;int exceptions=std::uncaught_exceptions();
        ExceptionGuard(ArmorDamageScope* s,Json* a):scope(s),armor(a){}
        ~ExceptionGuard(){if(scope&&std::uncaught_exceptions()>exceptions)scope->values.erase(armor);}
    };
};
thread_local ArmorDamageScope* ArmorDamageScope::current=nullptr;
}
namespace {
Json impact_damage_prepared(Catalog& c,Json& part,double energy,double area,const Json& contact,ImpactPreparation* preparation) {
    invalidate_part_stats(c,part);
    if(!std::isfinite(energy)||energy<0||!std::isfinite(area)||area<=0)throw std::invalid_argument("Invalid damage energy or contact area");
    const bool reuse=preparation&&preparation->matches(c,part,contact,area);if(preparation)preparation->ready=false;
    if(reuse){if(preparation->discard_tank_protection)part.erase("tankMaterialProtection");}
    else validate_tank_material_protection(c,part);
    const auto& d=reuse?*preparation->definition:c.definition(part);std::string face=reuse?preparation->face:text(contact,"face","front"),kind=reuse?preparation->kind:text(contact,"kind","impact");
    if(face!="front"&&face!="back"&&face!="top"&&face!="bottom")throw std::invalid_argument("Invalid armor face");
    double at=reuse?preparation->at:number(contact,"atM",std::numeric_limits<double>::quiet_NaN());Vec2d frame_local=reuse?preparation->frame_local:Vec2d{};int frame_lost=reuse?preparation->frame_lost:0;
    if(!reuse&&is_armor_frame(part)){
        auto profile=armor_frame_profile(part);double radius=0;for(auto q:profile)radius=std::max(radius,q.y);
        if(contact.contains("positionLocalM"))frame_local=point(contact["positionLocalM"]);
        else if(face=="front"||face=="back")frame_local={face=="front"?profile.back().x:profile.front().x,std::isfinite(at)?at:radius};
        else frame_local={std::isfinite(at)?at:(profile.front().x+profile.back().x)/2,face=="bottom"?-radius:radius};
        frame_lost=armor_frame_layers_lost(part,frame_local);face=frame_local.y<0?"bottom":"top";at=frame_local.x;
    }
    double remaining=energy,absorbed=0;Json changes=Json::array(),whipple={{"valid",false},{"reason","Layered uncalibrated energy model"}};
    bool open_end=reuse?preparation->open_end:!is_armor_frame(part)&&flag(d,"armorSideOnly")&&(face=="front"||face=="back");
    Json* original_layers=part.contains("armor")&&!open_end?&part["armor"]:nullptr;
    auto* cached_armor=ArmorDamageScope::acquire(c,part,original_layers);
    ArmorDamageScope::ExceptionGuard armor_guard(cached_armor?ArmorDamageScope::current:nullptr,original_layers);
    ArmorDamageScratch local_armor(cached_armor?nullptr:original_layers);auto& armor_transaction=cached_armor?*cached_armor:local_armor;
    Json copied_layers=armor_transaction.valid?Json::array():original_layers?*original_layers:Json::array();
    auto& layers=armor_transaction.valid?*original_layers:copied_layers;
    if(layers.size()>8)throw std::invalid_argument("Too many armor layers");
    if(!reuse)for(const auto& layer:layers)if(!c.materials.contains(text(layer,"materialId")))throw std::invalid_argument("Unknown armor material");
    // Preserve the HTML model's explicitly restricted two-layer aluminium BLE.
    if(kind=="impact"&&layers.size()==2&&frame_lost==0&&flag(contact,"spherical")) {
        const auto& rear=reuse?*preparation->materials[0]:c.materials.at(text(layers[0],"materialId"));const auto& bumper=reuse?*preparation->materials[1]:c.materials.at(text(layers[1],"materialId"));std::string material=text(contact,"projectileMaterialId","M-14");
        const bool bound_projectile=reuse&&preparation->projectile_material;
        if(!bound_projectile&&!c.materials.contains(material))throw std::invalid_argument("Unknown projectile material");const auto& projectile=bound_projectile?*preparation->projectile_material:c.materials.at(material);
        double diameter=number(contact,"diameterM"),speed=number(contact,"speedMS"),angle=number(contact,"angleDeg"),spacing=(number(layers[0],"thicknessMm")/2+number(layers[1],"gapMm")+number(layers[1],"thicknessMm")/2)/1000;
        if(flag(rear,"ble")&&flag(bumper,"ble")&&flag(projectile,"ble")&&diameter>=.0004&&diameter<=.019&&speed>=500&&speed<=15000&&angle>=0&&angle<=60&&spacing/diameter>=15&&number(layers[1],"thicknessMm")/1000/diameter>=.15&&number(layers[1],"thicknessMm")/1000/diameter<=.5&&std::min(number(d,"width"),number(d,"height"))/diameter>=20&&armor_transaction.integrity_at(layers[0],face,at)>=.99&&armor_transaction.integrity_at(layers[1],face,at)>=.99) {
            whipple=whipple_critical_diameter({{"rearMm",number(layers[0],"thicknessMm")},{"bumperMm",number(layers[1],"thicknessMm")},{"spacingMm",spacing*1000},{"rearYieldMPa",number(rear,"yieldMPa")},{"bumperDensityKgM3",number(bumper,"densityKgM3")},{"projectileDensityKgM3",number(projectile,"densityKgM3")},{"speedMS",speed},{"angleDeg",angle}});whipple["valid"]=true;
            double ratio=diameter/number(whipple,"diameterM");remaining=ratio<1?0:energy*std::max(.05,1-1/std::pow(ratio,3));
            for(auto& layer:layers)armor_transaction.wear_at(layer,face,at,0,std::min(1.,.08*std::pow(ratio,3)));
        }
    }
    // Tank material reinforcement uses exactly the ordinary kinetic layer work
    // calculation. Its damage belongs to the vessel, not the editable armor list.
    double prepared_contact_area=reuse?preparation->contact_area:0;bool contact_area_ready=reuse&&preparation->contact_area_ready;
    auto absorb_layer=[&](Json& layer,const Json& material,double thickness_mm){
        double before=armor_transaction.integrity_at(layer,face,at),thick=thickness_mm/1000;
        double flow=material.contains("yieldMPa")&&number(material,"yieldMPa")>0?(number(material,"yieldMPa")+number(material,"tensileMPa"))/2:number(material,"tensileMPa");
        if(!contact_area_ready){double face_area=(face=="front"||face=="back"?number(d,"height",1):number(d,"width",1))*number(d,"armorDepthM",1);prepared_contact_area=std::min(face_area,std::max(1e-6,area));contact_area_ready=true;}
        double contact_area=prepared_contact_area;
        double work=flow*1e6*thick*number(material,"gameFailureStrain",.02);
        double capacity=work*contact_area*before;
        if(kind=="laser")capacity=number(material,"densityKgM3",2700)*thick*contact_area*(900.*900+400000)*before;
        double take=std::min(remaining,std::max(0.,capacity));remaining-=take;
        if(take>0)armor_transaction.wear_at(layer,face,at,std::sqrt(contact_area/PI),clamp(take/std::max(1e-12,capacity/std::max(EPS,before)),0,1));
        Json change=Json::object();auto& fields=change.get_ref<Json::object_t&>();
        fields.emplace_hint(fields.end(),"absorbedJ",take);
        fields.emplace_hint(fields.end(),"after",armor_transaction.integrity_at(layer,face,at));
        fields.emplace_hint(fields.end(),"before",before);
        fields.emplace_hint(fields.end(),"face",face);
        fields.emplace_hint(fields.end(),"id",text(layer,"id"));
        fields.emplace_hint(fields.end(),"local",std::isfinite(at));
        fields.emplace_hint(fields.end(),"materialId",text(layer,"materialId"));return change;
    };
    if(!flag(whipple,"valid"))for(auto it=layers.rbegin();it!=layers.rend()&&remaining>0;++it) {
        auto& layer=*it;if(is_armor_frame(part)&&size_t(std::distance(layers.rbegin(),it))<size_t(frame_lost))continue;
        const auto* material=reuse?preparation->materials[layers.size()-1-size_t(std::distance(layers.rbegin(),it))]:nullptr;
        changes.push_back(absorb_layer(layer,material?*material:c.materials.at(text(layer,"materialId")),number(layer,"thicknessMm")));
    }
    const auto layer_count=layers.size();
    if(armor_transaction.valid)armor_transaction.commit();else if(part.contains("armor")&&!open_end)part["armor"]=std::move(layers);
    const auto tank_material=text(d,"tankProtectionMaterialId");const double tank_thickness=number(d,"tankProtectionMm");
    Json tank_protection={{"enabled",false},{"absorbedJ",0.}};
    if(!flag(part,"cppFragment")&&(text(d,"category")=="tank"||text(d,"category")=="crew")&&!tank_material.empty()&&tank_thickness>0){
        const auto* bound_material=reuse?preparation->tank_material:nullptr;
        if(!bound_material&&!c.materials.contains(tank_material))throw std::invalid_argument("Unknown reinforced tank material");
        auto state=part.value("tankMaterialProtection",Json::object());
        if(!state.is_object()||text(state,"materialId")!=tank_material)state=Json::object();
        state["materialId"]=tank_material;
        // This is a ballistic strength bonus. It does not add the heat capacity,
        // thermal ablation or collision geometry of a real 5 mm armor jacket.
        tank_protection={{"enabled",kind!="laser"},{"materialId",tank_material},{"equivalentThicknessMm",tank_thickness},{"gapMm",0.},{"absorbedJ",0.},{"before",integrity(state,face,at)},{"after",integrity(state,face,at)}};
        if(kind!="laser"&&remaining>0){tank_protection.update(absorb_layer(state,bound_material?*bound_material:c.materials.at(tank_material),tank_thickness));tank_protection.erase("id");}
        if(kind!="laser")part["tankMaterialProtection"]=std::move(state);
    }else part.erase("tankMaterialProtection");
    absorbed=std::max(0.,energy-remaining);heat_part(c,part,absorbed*.15);
    const double health_before=number(part,"health",number(d,"hp",100));
    auto visual_contact=contact;visual_contact["areaM2"]=area;
    if(!flag(contact,"armorOnly")){
        const double fraction=remaining/std::max(250.,number(d,"coreDryMassKg",number(d,"dryMassKg",1))*45);
        bool opened=false;
        const double contact_work=number(contact,"fusionContactWorkJ",number(contact,"trussContactWorkJ",number(d,"hp",100)*15));
        if(d.contains("fusionVariant")&&contact.contains("depositedEnergyJ"))
            visual_contact["depositedEnergyJ"]=std::clamp(number(contact,"depositedEnergyJ")-absorbed,0.,remaining);
        if(!local_part_damage(c,part,visual_contact,fraction,remaining>contact_work,&opened))
            mark_failed(c,part,remaining,kind);
        else if(auto* scope=RayGeometryScope::current)scope->invalidate_part(part);
        if(opened)visual_contact["sectionOpened"]=true;
    }
    // Direct damage API calls lack an outgoing projectile. Bound the fracture
    // work by the health loss actually committed by mark_failed's game model;
    // an already-destroyed shell cannot manufacture another energy reservoir.
    visual_contact["bodyDamageEnergyJ"]=std::clamp((health_before-number(part,"health",health_before))/std::max(1.,number(d,"hp",100))*std::max(250.,number(d,"coreDryMassKg",number(d,"dryMassKg",1))*45),0.,remaining);
    record_surface_impact(c,part,visual_contact,energy,remaining);
    if(is_armor_frame(part)){
        double erosion=0;for(const auto& change:changes)erosion+=std::max(0.,number(change,"before")-number(change,"after"));
        if(layer_count)erosion/=layer_count;
        if(flag(whipple,"valid")&&remaining>0)erosion=1;
        double radius=std::sqrt(area/PI);bool geometry_changed=false;
        const FrameContactArt art{number(contact,"diameterM",2.*radius)*.5,kind=="laser"};
        if(erosion>0){armor_frame_damage(part,frame_local,radius,erosion,false,false,1.,art);geometry_changed=true;}
        if(remaining>0&&!flag(contact,"armorOnly")){
            const auto& material=c.materials.at(text(part,"frameMaterialId","M-06"));double flow=number(material,"yieldMPa")>0?(number(material,"yieldMPa")+number(material,"tensileMPa"))/2:number(material,"tensileMPa");
            double rail_work=flow*1e6*number(part,"frameBeamM",.025)*std::max(1e-6,area)*number(material,"gameFailureStrain",.02);
            if(kind=="laser")rail_work=number(material,"densityKgM3",2700)*number(part,"frameBeamM",.025)*std::max(1e-6,area)*1210000.;
            armor_frame_damage(part,frame_local,radius,remaining/std::max(1.,rail_work),false,true,kind=="laser"?1:number(d,"frameMechanicalLoadFactor",1),art);geometry_changed=true;
        }
        if(geometry_changed)if(auto* scope=RayGeometryScope::current)scope->invalidate_part(part);
    }
    Json report=Json::object();auto& fields=report.get_ref<Json::object_t&>();
    const bool calibrated=flag(whipple,"valid");
    fields.emplace_hint(fields.end(),"absorbedJ",absorbed);
    fields.emplace_hint(fields.end(),"changes",std::move(changes));
    fields.emplace_hint(fields.end(),"energyJ",energy);
    fields.emplace_hint(fields.end(),"face",face);
    fields.emplace_hint(fields.end(),"kind",kind);
    fields.emplace_hint(fields.end(),"model",calibrated?"Restricted NASA aluminium BLE + game damage":"HTML layered equivalent energy approximation (uncalibrated)");
    fields.emplace_hint(fields.end(),"penetrated",remaining>1e-9);
    fields.emplace_hint(fields.end(),"residualJ",remaining);
    fields.emplace_hint(fields.end(),"stopped",energy>0&&remaining<=1e-9);
    fields.emplace_hint(fields.end(),"tankProtection",std::move(tank_protection));
    fields.emplace_hint(fields.end(),"transmittedFraction",energy>0?remaining/energy:0);
    fields.emplace_hint(fields.end(),"whipple",std::move(whipple));
    reuse_json_storage(part["lastArmorImpact"],report);return report;
}
}
Json impact_damage_at(Catalog& c,Json& part,double energy,double area,const Json& contact){return impact_damage_prepared(c,part,energy,area,contact,nullptr);}
Json impact_damage(Catalog& c,Json& p,double energy,double area,std::string kind) {return impact_damage_at(c,p,energy,area,{{"kind",kind}});}

namespace {
Json infrared_signature(Catalog& catalog,const Target& target,const State& observer,double minimum=.0001) {SystemsHotspotTimer phase_timer(SystemsHotspot::infrared_signature);
    if(!target.valid||!line_of_sight(position(observer),position(target.state),observer.t))return {{"valid",false}};
    // Keep the original strict comparison and part order. The winning live
    // state is serialized once, rather than allocating JSON for every new best.
    bool valid=false;State best_state;std::string best_part;double best_power=0,best_temperature=0,best_signal=0,best_distance=0;
    auto consider=[&](const State& state,double power,double temperature,const std::string& part_id){double distance=std::max(.001,(position(state)-position(observer)).length()),signal=power/(distance*distance);if(signal<minimum||!line_of_sight(position(observer),position(state),observer.t))return;if(!valid||signal>best_signal){valid=true;best_state=state;best_part=part_id;best_power=power;best_temperature=temperature;best_signal=signal;best_distance=distance;}};
    if(target.projectile){const auto& p=*target.projectile;double temperature=std::max(3.,number(p,"temperatureK",285)),area=4*PI*std::pow(number(p,"radiusM",.3),2);consider(target.state,.8*SIGMA*area*std::max(0.,std::pow(temperature,4)-81),temperature,"");}
    else if(target.ship){const auto center=center_of_mass(*target.ship);ShipCapabilities fallback;const auto& units=capabilities(catalog,*target.ship,fallback).all;for(const auto& unit:units){const auto& part=*unit.part;if(alive(part)){const auto& d=*unit.definition;double temperature=std::max(3.,number(part,"temperatureK",285)),area=std::max(.001,2*number(d,"width")*number(d,"height")),power=number(d,"emissivity",.8)*SIGMA*area*std::max(0.,std::pow(temperature,4)-81);if(d.contains("ntrVariant")){area=number(d,"radiatingAreaM2")*number(d,"emissivity")+number(d,"builtInCoolingAreaM2")*number(d,"builtInCoolingEmissivity");power=SIGMA*area*std::max(0.,std::pow(temperature,4)-81);}if(number(d,"panelAreaM2")>0){power=panel_radiated_power_w(part,d);const auto cells=panel_temperature_nodes(part);temperature=*std::max_element(cells.begin(),cells.end());}State state=target.state;auto offset=rotate(Vec2d{number(part,"x"),number(part,"y")}-center,state.theta);state.x+=offset.x/1000;state.y+=offset.y/1000;state.vx-=state.omega*offset.y/1000;state.vy+=state.omega*offset.x/1000;consider(state,power,temperature,text(part,"id"));}}}
    return valid?Json{{"valid",true},{"state",state_to_json(best_state)},{"partId",best_part},{"powerW",best_power},{"temperatureK",best_temperature},{"signal",best_signal},{"distanceKm",best_distance}}:Json{{"valid",false}};
}
bool projectile_link(Simulation& sim,const Json& projectile,const Network& network) {
    static const std::vector<CommunicationTerminal> missile_radios{missile_communication_terminal()};
    auto* owner=sim.ship(text(projectile,"ownerId"));if(!owner||flag(projectile,"guidanceFailed"))return false;
    auto own=network.power.find(owner->id);if(own==network.power.end()||!flag(own->second,"online")||(!crew_source(*sim.catalog,*owner)&&!network.paths.count(owner->id)))return false;
    State state=state_from_json(projectile["state"]);
    std::set<std::string> visited{owner->id};std::queue<std::string> queue;queue.push(owner->id);
    while(!queue.empty()){auto id=queue.front();queue.pop();auto* relay=sim.ship(id);if(relay){auto power=network.power.find(id);if(power!=network.power.end()&&flag(power->second,"online")&&best_radio_link(network.terminals.at(id),missile_radios,(position(relay->state)-position(state)).length()).connected&&line_of_sight(position(relay->state),position(state),sim.time))return true;}auto edges=network.edges.find(id);if(edges!=network.edges.end())for(const auto& peer:edges->second)if(visited.insert(peer).second)queue.push(peer);}
    return false;
}
Vec2d aim_point(Simulation& sim,const Target& t,const std::string& part_id) {
    if(t.ship&&!part_id.empty())if(auto* p=find_part(*t.ship,part_id);p&&alive(*p))return part_position(*t.ship,*p);
    return position(t.state);
}
struct KkvRelease {State state;Vec2d normal;double clearance_s;};
KkvRelease kkv_release(const Ship& ship,const Json& part,const Json& definition,int slot) {
    const auto geometry=vls_launch_geometry(definition,part,slot);
    auto offset=geometry.stored_center,normal=geometry.eject_normal;
    const bool mirrored=flag(part,"mirrored");if(mirrored){offset.y=-offset.y;normal.y=-normal.y;}
    const double angle=ship.state.theta+number(part,"angle");
    normal=rotate(normal,angle);const auto muzzle=part_position(ship,part)+rotate(offset,angle)/1000;
    const auto lever=(muzzle-position(ship.state))*1000;State state=ship.state;
    state.x=muzzle.x;state.y=muzzle.y;state.vx+=normal.x*.015-ship.state.omega*lever.y/1000;
    state.vy+=normal.y*.015+ship.state.omega*lever.x/1000;
    state.theta=angle+(mirrored?-1:1)*geometry.heading_angle;state.omega=0;
    return {state,normal,geometry.clearance_m/15.};
}
State part_state(const Ship& ship,const Json& part) {
    State state=ship.state;auto pose=part_position(ship,part),offset=(pose-position(ship.state))*1000;state.x=pose.x;state.y=pose.y;state.vx-=ship.state.omega*offset.y/1000;state.vy+=ship.state.omega*offset.x/1000;state.theta=ship.state.theta+number(part,"angle");return state;
}
State weapon_aim_state(const Ship& ship,const Json& part,const Json& definition){
    auto state=part_state(ship,part);if(!is_ciws_definition(definition)&&!is_laser_definition(definition))return state;auto pivot=is_laser_definition(definition)?laser_pivot(definition):ciws_pivot(definition);if(flag(part,"mirrored"))pivot.y=-pivot.y;pivot=rotate(pivot,state.theta);state.x+=pivot.x/1000;state.y+=pivot.y/1000;state.vx-=state.omega*pivot.y/1000;state.vy+=state.omega*pivot.x/1000;return state;
}
Vec2d laser_world_point(const Ship& ship,const Json& part,Vec2d local){if(flag(part,"mirrored"))local.y=-local.y;return part_position(ship,part)+rotate(local,ship.state.theta+number(part,"angle"))/1000;}
double laser_axis_correction(const Json& definition,double distance_km){if(!is_laser_definition(definition))return 0;const double lateral=(laser_muzzle(definition,0)-laser_pivot(definition)).y;return std::asin(clamp(lateral/std::max(1e-9,distance_km*1000),-1,1));}
double railgun_axis_correction(const Json& definition,double distance_km){if(text(definition,"ciwsVariant")!="railgun-sniper")return 0;const double lateral=(ciws_muzzle(definition,0)-ciws_pivot(definition)).y;return std::asin(clamp(lateral/std::max(1e-9,distance_km*1000),-1,1));}
double joint_angle_near_sector(double angle,double minimum,double maximum){const double center=(minimum+maximum)/2;return center+wrap_angle(angle-center);}
struct GunPrediction {bool valid=false;double time=0,angle=0;Vec2d position{};};
GunPrediction predict_gun_intercept(State observer,State goal,double speed_ms,double max_age) {
    SystemsHotspotTimer timer(SystemsHotspot::prediction);
    if(std::isfinite(observer.t)&&std::isfinite(goal.t)&&std::abs(observer.t-goal.t)>1e-12){
        const double dh=observer.t-goal.t;goal.x+=goal.vx*dh;goal.y+=goal.vy*dh;goal.theta+=goal.omega*dh;goal.t=observer.t;
    }
    auto relative=position(goal)-position(observer),v=velocity(goal)-velocity(observer);double speed=speed_ms/1000,a=v.dot(v)-speed*speed,b=2*relative.dot(v),c=relative.dot(relative),time=INFINITY;
    if(c<1e-12)return {true,0,std::atan2(relative.y,relative.x),position(goal)};
    if(std::abs(a)<1e-12){if(b<0)time=-c/b;}else{double disc=b*b-4*a*c;if(disc<0)return {};double d=std::sqrt(disc);for(auto root:{(-b-d)/(2*a),(-b+d)/(2*a)})if(root>0)time=std::min(time,root);}
    if(!std::isfinite(time)||time>max_age)return {};double angle=std::atan2(relative.y+v.y*time,relative.x+v.x*time);State future;
    for(int i=0;i<4;++i){future=rk4(goal,time);auto bullet=observer;bullet.vx+=speed*std::cos(angle);bullet.vy+=speed*std::sin(angle);bullet=rk4(bullet,time);auto error=position(future)-position(bullet);double along=error.x*std::cos(angle)+error.y*std::sin(angle),side=-error.x*std::sin(angle)+error.y*std::cos(angle);angle+=side/std::max(speed*time,1e-9);time+=along/std::max(speed-v.x*std::cos(angle)-v.y*std::sin(angle),.01);if(time<=0||time>max_age)return {};}
    return {true,time,wrap_angle(angle),position(future)};
}
struct WeaponStatus {
    // A status is consumed synchronously, before the catalog can be reloaded.
    // The laboratory's longer-lived source specification remains an owned Json.
    bool ready=false;std::string reason="Ready",kind;const Json* weapon=nullptr;std::shared_ptr<const Json> owned_weapon;Target target;State pose;Vec2d aim;double distance=0,desired=0,offset=0,spread=0;GunPrediction prediction;
};
Json kkv_target_observation(const Simulation& sim,const std::string& key,const std::string& observer){
    if(key.empty())return nullptr;const auto contact=known_contact(sim,key,observer);
    if(contact.is_null()||flag(contact,"passiveOnly")||flag(contact,"stale"))return nullptr;
    if(flag(contact,"orbitReady")&&contact.contains("orbit")&&contact["orbit"].is_object())return contact["orbit"];
    if(contact.contains("state")&&contact["state"].is_object())return contact["state"];
    return nullptr;
}
WeaponStatus readiness(Simulation& sim,const Ship& ship,const Json& part,const Target& selected,bool automatic=false) {
    SystemsHotspotTimer timer(SystemsHotspot::readiness);
    WeaponStatus status;const auto& d=sim.catalog->definition(part);status.kind=d.contains("laserId")?"laser":d.contains("gunId")?"gun":d.contains("weaponId")?"kkv":"";if(status.kind.empty()){status.reason="Part is not a weapon";return status;}
    if(status.kind=="kkv"){status.owned_weapon=std::make_shared<Json>(kkv_spec(*sim.catalog,d));status.weapon=status.owned_weapon.get();}else status.weapon=&spec(*sim.catalog,status.kind=="laser"?"lasers":"guns",text(d,status.kind=="laser"?"laserId":"gunId"));const auto& weapon=*status.weapon;status.target=selected;status.pose=weapon_aim_state(ship,part,d);status.aim=selected.valid?aim_point(sim,selected,text(part,status.kind=="laser"?"laserAimPartId":"gunAimPartId")):position(status.pose);
    // Launch readiness is independent of target acquisition. Any displayed KKV
    // range/aim comes only from a real observation, never hidden target truth.
    if(status.kind=="kkv"){auto observation=kkv_target_observation(sim,selected.key,ship.id);status.aim=observation.is_object()?position(state_from_json(observation)):position(status.pose);}
    State goal=selected.state;
    if(selected.projectile&&selected.valid&&std::isfinite(status.pose.t)&&std::isfinite(goal.t)&&std::abs(status.pose.t-goal.t)>1e-12){
        const double dh=status.pose.t-goal.t;goal.x+=goal.vx*dh;goal.y+=goal.vy*dh;goal.theta+=goal.omega*dh;goal.t=status.pose.t;status.aim=position(goal);
    }
    if(selected.ship&&selected.valid){auto aim=status.aim;goal.x=aim.x;goal.y=aim.y;auto lever=(aim-position(selected.ship->state))*1000;goal.vx=selected.ship->state.vx-selected.ship->state.omega*lever.y/1000;goal.vy=selected.ship->state.vy+selected.ship->state.omega*lever.x/1000;}
    status.distance=(status.aim-position(status.pose)).length();double aim_angle=std::atan2(status.aim.y-status.pose.y,status.aim.x-status.pose.x);
    if(status.kind=="gun"&&selected.valid){const double speed=is_ciws_weapon_spec(weapon)?ciws_ammunition(weapon,part).speed_ms:number(weapon,"speedMS");status.prediction=predict_gun_intercept(status.pose,goal,speed,number(weapon,"lifetimeS",45));if(status.prediction.valid)aim_angle=status.prediction.angle;status.aim=position(status.pose)+Vec2d{std::cos(aim_angle),std::sin(aim_angle)}*std::max(.001,status.distance);auto crew=crew_factors(*sim.catalog,ship);status.spread=number(weapon,"spreadRad")*(1+std::pow(status.distance/std::max(.001,number(weapon,"spreadScaleKm",number(weapon,"rangeKm",1))),2))*(1+4*(1-crew.precision));}
    double minimum=number(weapon,"gimbalMinDeg",-180)*PI/180,maximum=number(weapon,"gimbalMaxDeg",180)*PI/180;status.offset=wrap_angle(aim_angle-status.pose.theta)*(flag(part,"mirrored")?-1:1);if(status.kind=="laser")status.offset-=laser_axis_correction(d,status.distance);else if(status.kind=="gun")status.offset-=railgun_axis_correction(d,status.distance);status.offset=joint_angle_near_sector(status.offset,minimum,maximum);status.desired=clamp(status.offset,minimum,maximum);
    if(!active(part))status.reason="Weapon disabled or damaged";
    else if(!can_operate(sim,ship))status.reason="Controller, command link or electrical power unavailable";
    else if(status.kind!="laser"&&number(part,"ammo")<1)status.reason="Ammunition depleted";
    else if(status.kind!="kkv"&&(!selected.valid||!can_lock(sim,ship,selected)||(!automatic&&!lock_requested(ship,selected))))status.reason="No valid tracking-radar lock";
    else if(status.kind!="kkv"&&status.distance>number(weapon,"rangeKm")&&!flag(part,"ignoreWeaponRange"))status.reason="Target outside effective weapon range";
    else if(status.kind=="gun"&&!status.prediction.valid)status.reason="No ballistic intercept before round expiry";
    else if(status.kind!="kkv"&&(status.offset<minimum-1e-8||status.offset>maximum+1e-8))status.reason="Predicted aim outside mechanical traverse";
    else if(status.kind!="kkv"&&weapon_thermal_protected(part,d,weapon)&&!cheat(sim,ship,"neverOverheat"))status.reason="Weapon thermal protection";
    else if(status.kind=="laser"&&available_power(sim,ship)<number(weapon,"electricalPowerW")+number(weapon,"servoPowerW"))status.reason="Insufficient laser electrical power";
    else if(status.kind=="gun"&&available_power(sim,ship)<number(weapon,"servoW"))status.reason="Insufficient turret servo power";
    else if(status.kind=="kkv"&&!launcher_powered(sim,ship))status.reason="Insufficient launcher energy";
    else if(status.kind=="kkv"&&sim.projectiles.size()>=256&&std::count_if(sim.projectiles.begin(),sim.projectiles.end(),[](const Json& p){
        return is_kkv(p)&&number(p,"health",100)>0&&text(p,"status")!="spent"&&text(p,"status")!="expired";
    })>=256)status.reason="Active KKV limit reached";
    
    else status.ready=true;return status;
}
WeaponStatus automatic_readiness(Simulation& sim,const Ship& ship,const Json& part) {
    std::vector<Target> list;
    for(auto& p:sim.projectiles)if(text(p,"kind")!="bullet"&&text(p,"kind")!="fragment-piece"&&text(p,"ownerId")!=ship.id&&projectile_faction(sim,p)!=ship.faction){auto t=projectile_target(p);if(t.valid)list.push_back(std::move(t));}
    for(auto& other:sim.ships)if(other.id!=ship.id&&!other.crashed&&
        (!is_orbital_debris(other)||text(other.runtime,"orbitalDebrisOriginFaction")==(ship.faction=="friendly"?"enemy":"friendly")))
        list.push_back({other.id,"ship:"+other.id,other.id,other.state,&other,nullptr,true});
    std::stable_sort(list.begin(),list.end(),[&](const Target& a,const Target& b){bool ai=a.projectile&&bare_id(text(*a.projectile,"targetId",text(*a.projectile,"targetKey")))==ship.id,bi=b.projectile&&bare_id(text(*b.projectile,"targetId",text(*b.projectile,"targetKey")))==ship.id;if(ai!=bi)return ai;const bool debris_a=a.ship&&is_orbital_debris(*a.ship),debris_b=b.ship&&is_orbital_debris(*b.ship);if(debris_a!=debris_b)return !debris_a;return (position(a.state)-position(ship.state)).length()<(position(b.state)-position(ship.state)).length();});
    // Selection has no side effects. Keep the successful status rather than
    // repeating its ballistic prediction and lock/power checks immediately.
    for(auto& t:list){auto status=readiness(sim,ship,part,t,true);if(status.ready)return status;}return readiness(sim,ship,part,{},true);
}
bool orient_weapon(Simulation& sim,Ship& ship,Json& part,size_t index,const Json& d,const Json& weapon,Vec2d aim,double dt,const std::string& field,double slew_default,double slew_scale=1) {
    auto delta=aim-position(weapon_aim_state(ship,part,d));double desired=wrap_angle(std::atan2(delta.y,delta.x)-ship.state.theta-number(part,"angle"));if(flag(part,"mirrored"))desired=-desired;
    double minimum=number(weapon,"gimbalMinDeg",number(d,"gimbalMinDeg",-180))*PI/180,maximum=number(weapon,"gimbalMaxDeg",number(d,"gimbalMaxDeg",180))*PI/180;
    if(field=="laserAimAngle")desired-=laser_axis_correction(d,delta.length());else if(field=="gunAimAngle")desired-=railgun_axis_correction(d,delta.length());desired=joint_angle_near_sector(desired,minimum,maximum);
    if(desired<minimum-1e-10||desired>maximum+1e-10){part["weaponStatus"]="Outside mechanical arc";return false;}
    double previous=number(part,field),step=number(weapon,"slewRadS",number(d,"slewRadS",slew_default))*slew_scale*dt;
    part[field]=previous+clamp(desired-previous,-step,step);
    // Both reference laser heads and guns rotate physical collision proxies.
    if((field=="gunAimAngle"||field=="laserAimAngle")&&number(part,field)!=previous){mark_weapon_stats(sim,ship,index,StatsMutationKind::aim);if(auto* scope=RayGeometryScope::current)scope->invalidate_part(part);}
    return std::abs(number(part,field)-desired)<(field=="laserAimAngle"?std::max(1e-6,2*number(weapon,"pointingJitterRad",1.5e-6)):.01);
}
State linear_state_at(State state,double time) {
    double h=time-state.t;state.x+=state.vx*h;state.y+=state.vy*h;state.theta+=state.omega*h;state.t=time;return state;
}
State segment_state(const State& a,const State& b,double fraction) {
    State state;state.x=a.x+(b.x-a.x)*fraction;state.y=a.y+(b.y-a.y)*fraction;state.vx=a.vx+(b.vx-a.vx)*fraction;state.vy=a.vy+(b.vy-a.vy)*fraction;state.theta=a.theta+wrap_angle(b.theta-a.theta)*fraction;state.omega=a.omega+(b.omega-a.omega)*fraction;state.t=a.t+(b.t-a.t)*fraction;return state;
}
int projectile_fragments(Simulation& sim,const Json& p,Json& output,int count,double cone,double speed_km_s,double mass_fraction=1,double ejection_budget_j=INFINITY) {
    int existing=0;for(const auto& q:sim.projectiles)if(text(q,"kind")=="fragment-piece"&&text(q,"status")!="spent"&&text(q,"status")!="expired")++existing;
    count=std::min(count,std::max(0,512-existing-static_cast<int>(output.size())));if(count<=0)return 0;
    auto state=state_from_json(p["state"]);double aim=number(p,"burstHeadingRad",number(p,"aimAngle",state.theta));
    // A directional payload retains a physical casing to balance the forward
    // cloud's momentum. Isotropic breakup subtracts the small sampled mean.
    bool directional=cone<PI*.75&&count>1;int cloud_count=directional?count-1:count;
    std::vector<Vec2d> eject;Vec2d mean;for(int i=0;i<cloud_count;++i){double angle=aim+(sim.random01()-.5)*2*cone,speed=speed_km_s*(.65+sim.random01()*.7);eject.push_back({std::cos(angle)*speed,std::sin(angle)*speed});mean=mean+eject.back();}mean=mean/cloud_count;
    if(directional)eject.push_back(mean*-4);else for(auto& v:eject)v=v-mean;
    double relative_j=0;for(int i=0;i<count;++i){const double share=directional?(i==count-1?.2:.8/cloud_count):1./count;relative_j+=.5*number(p,"massKg")*mass_fraction*share*eject[i].dot(eject[i])*1e6;}if(std::isfinite(ejection_budget_j)&&relative_j>std::max(0.,ejection_budget_j)){double scale=std::sqrt(std::max(0.,ejection_budget_j)/relative_j);for(auto& v:eject)v=v*scale;}
    const auto faction=projectile_faction(sim,p);
    for(int i=0;i<count;++i){auto relative=eject[i];State s=state;s.vx+=relative.x;s.vy+=relative.y;s.theta=std::atan2(s.vy,s.vx);s.omega=0;
        bool casing=directional&&i==count-1;double mass=number(p,"massKg")*mass_fraction*(directional?(casing?.2:.8/cloud_count):1./count);
        output.push_back({{"id","w"+std::to_string(sim.next_id++)},{"kind","fragment-piece"},{"fragmentRole",casing?"casing":"shard"},{"ownerId",text(p,"ownerId")},{"ownerFaction",faction},{"targetId",""},{"sourceProjectileId",text(p,"id")},{"state",state_to_json(s)},{"massKg",mass},{"dryMassKg",mass},{"remainingDvMS",0},{"temperatureK",number(p,"temperatureK",285)},{"health",20},{"radiusM",.025},{"bornS",state.t},{"ownerCollisionGraceUntilS",state.t+1},{"age",0},{"maxAgeS",6.},{"status","ballistic"},{"guidanceFailed",true},{"color","#ffc976"}});
    }return count;
}
struct ChemicalCloud {int fragments=0;double mass_kg=0,kinetic_j=0,solid_heat_j=0;};
ChemicalCloud chemical_cloud(Simulation& sim,Json& output,State birth,double solid_mass,double chemical_j,double kinetic_fraction,const std::string& source,const std::string& owner,const std::string& faction){
    ChemicalCloud result;if(solid_mass<=0||chemical_j<=0)return result;
    int existing=0;for(const auto& q:sim.projectiles)if(text(q,"kind")=="fragment-piece"&&text(q,"status")!="spent"&&text(q,"status")!="expired")++existing;
    int pending=&output==&sim.projectiles?0:int(output.size());const int available=std::max(0,512-existing-pending);
    const int count=std::min(available,std::clamp(int(std::ceil(std::cbrt(solid_mass)*8)),2,24));if(count==0)return result;
    const double mass=solid_mass/count;std::vector<Vec2d> velocities;Vec2d mean;for(int i=0;i<count;++i){double angle=2*PI*(i+(sim.random01()-.5)*.35)/count;Vec2d v{std::cos(angle),std::sin(angle)};velocities.push_back(v);mean=mean+v;}mean=mean/count;
    double raw_energy=0;for(auto& v:velocities){v=v-mean;raw_energy+=.5*mass*v.dot(v);}const double kinetic=count>1?chemical_j*kinetic_fraction:0,scale=raw_energy>0?std::sqrt(kinetic/raw_energy):0;
    const double radius=std::cbrt(3*mass/(4*PI*7800.)),solid_heat=chemical_j*.1,temperature=285+solid_heat/(solid_mass*700.);
    for(int i=0;i<count;++i){auto relative=velocities[size_t(i)]*scale;State state=birth;state.vx+=relative.x/1000;state.vy+=relative.y/1000;state.theta=std::atan2(relative.y,relative.x);state.omega=0;const auto direction=relative/std::max(1.,relative.length());state.x+=direction.x*(radius+.0002)/1000;state.y+=direction.y*(radius+.0002)/1000;
        output.push_back({{"id","w"+std::to_string(sim.next_id++)},{"kind","fragment-piece"},{"fragmentRole","chemical-casing"},{"chemicalFragment",true},{"ownerId",owner},{"ownerFaction",faction},{"targetId",""},{"sourceProjectileId",source},{"state",state_to_json(state)},{"massKg",mass},{"dryMassKg",mass},{"radiusM",radius},{"health",1},{"age",0},{"bornS",birth.t},{"maxAgeS",6.},{"status","ballistic"},{"remainingDvMS",0},{"guidanceFailed",true},{"allowOwnerCollision",true},{"ownerCollisionGraceUntilS",birth.t-.001},{"temperatureK",temperature},{"coolingInitialTemperatureK",temperature},{"coolingHeatCapacityJK",mass*700.},{"coolingEmissivity",.75}});
    }result.fragments=count;result.mass_kg=solid_mass;result.kinetic_j=kinetic;result.solid_heat_j=solid_heat;return result;
}
void record_chemical_burst(Simulation& sim,const State& birth,const ChemicalCloud& cloud,double chemical_j,double gas_mass,double retained_mass,const std::string& source,const std::string& owner,const std::string& reason,double target_heat){
    sim.event(reason=="magazine"?"Ammunition magazine reaction":"CIWS high-explosive impact");auto& event=sim.events.back();event["type"]="fragment-burst";event["reason"]=reason;event["time"]=birth.t;event["position"]=point_json(position(birth));event["velocity"]=point_json(velocity(birth));event["headingRad"]=birth.theta;event["coneRad"]=PI;event["projectileId"]=source;event["ownerId"]=owner;if(auto* body=sim.ship(owner))event["ownerFaction"]=body->faction;event["fragments"]=cloud.fragments;event["sourceMassKg"]=cloud.mass_kg+gas_mass+retained_mass;event["chemicalEnergyJ"]=chemical_j;event["kineticEnergyJ"]=cloud.kinetic_j;event["solidHeatJ"]=cloud.solid_heat_j;event["targetHeatJ"]=target_heat;event["gasAndRadiationJ"]=std::max(0.,chemical_j-cloud.kinetic_j-cloud.solid_heat_j-target_heat);event["gasMassKg"]=gas_mass;event["fragmentMassKg"]=cloud.mass_kg;event["retainedResidueKg"]=retained_mass;event["ejectionSpeedMS"]=cloud.mass_kg>0?std::sqrt(2*cloud.kinetic_j/cloud.mass_kg):0;
    if(auto* optics=FlightOpticalSubscription::for_world(sim)){
        Json flash={{"time",birth.t},{"position",event["position"]},{"targetSurfaceVelocityMS",point_json(velocity(birth)*1000.)},{"normal",point_json({std::cos(birth.theta),std::sin(birth.theta)})},{"opticalEnergyScaleJ",std::max(chemical_j,1e5)}};
        optics->contact(flash);
    }
}
void burst(Simulation& sim,Json& p,Json& spawned,const std::string& reason="remote") {
    if(text(p,"status")=="spent")return;p["status"]="spent";p["burning"]=false;auto state=state_from_json(p["state"]);auto kind=kkv_payload_kind(p);
    auto selected=target(sim,text(p,"targetId",text(p,"targetKey")));double heading=state.theta;
    if(selected.valid){auto goal=linear_state_at(selected.state,state.t);auto delta=position(goal)-position(state);if(delta.length()>EPS)heading=std::atan2(delta.y,delta.x);}p["burstHeadingRad"]=heading;
    const auto faction=projectile_faction(sim,p);
    auto record=[&](const std::string& type,const std::string& description,int fragments){sim.event(description);auto& event=sim.events.back();event["type"]=type;event["time"]=state.t;event["position"]=point_json(position(state));event["velocity"]=point_json(velocity(state));event["headingRad"]=heading;event["projectileId"]=text(p,"id");event["ownerId"]=text(p,"ownerId");event["ownerFaction"]=faction;event["targetId"]=text(p,"targetId",text(p,"targetKey"));event["reason"]=reason;event["fragments"]=fragments;event["sourceMassKg"]=number(p,"massKg");event["burstDistanceKm"]=number(p,"burstDistanceKm");if(sim.settings.contains("combatBenchmark"))combat_benchmark_record_event(sim,"payload-burst",event);};
    if(kind=="fragment"){const auto profile=kkv_spec(*sim.catalog,p);const size_t first=spawned.size();const double budget=number(profile,"fragmentEnergyJ",number(p,"massKg")*10000);int count=projectile_fragments(sim,p,spawned,int(number(profile,"fragmentCount",40)),number(profile,"fragmentConeRad",.7),number(profile,"fragmentSpeedMS",180)/1000,1,budget);double kinetic=0,mass=0;for(size_t i=first;i<spawned.size();++i){const auto q=state_from_json(spawned[i]["state"]);auto relative=velocity(q)-velocity(state);mass+=number(spawned[i],"massKg");kinetic+=.5*number(spawned[i],"massKg")*relative.dot(relative)*1e6;}record("fragment-burst","Fragment payload burst: "+text(p,"id"),count);sim.events.back()["coneRad"]=number(profile,"fragmentConeRad",.7);sim.events.back()["ejectionSpeedMS"]=mass>0?std::sqrt(2*kinetic/mass):0.;sim.events.back()["ejectionKineticEnergyJ"]=kinetic;sim.events.back()["ejectionBudgetJ"]=budget;sim.events.back()["kkvSizeId"]=kkv_size_id(p);if(auto* optics=FlightOpticalSubscription::for_world(sim)){Json flash={{"time",state.t},{"position",point_json(position(state))},{"targetSurfaceVelocityMS",point_json(velocity(state)*1000.)},{"normal",point_json({std::cos(heading),std::sin(heading)})},{"opticalEnergyScaleJ",std::max(budget,1e5)}};optics->contact(flash);}return;}
    if(kind=="he"){const auto weapon=kkv_spec(*sim.catalog,p);const double energy=number(weapon,"chemicalEnergyJ"),mass=number(p,"massKg");auto cloud=chemical_cloud(sim,spawned,state,mass*.65,energy,.35,text(p,"id"),text(p,"ownerId"),faction);record_chemical_burst(sim,state,cloud,energy,std::max(0.,mass-cloud.mass_kg),0,text(p,"id"),text(p,"ownerId"),reason,0);sim.events.back()["kkvWarheadId"]="he";sim.events.back()["text"]="KKV high-explosive payload burst: "+text(p,"id");return;}
    if(kind!="nuclear")return;
    const auto weapon=kkv_spec(*sim.catalog,p);double scale=number(weapon,"pulseFalloffKm",8),strength=number(weapon,"pulseStrength",.85);
    for(auto& ship:sim.ships)if(!ship.crashed) {auto body_state=linear_state_at(ship.state,state.t);if(!line_of_sight(position(state),position(body_state),state.t))continue;
      auto pose_at=[&](const Json& part){auto offset=rotate(part_position(ship,part)-position(ship.state),-ship.state.theta);return position(body_state)+rotate(offset,body_state.theta);};
      for(auto& part:ship.parts)if(alive(part)) {
        const auto& d=sim.catalog->definition(part);auto pose=pose_at(part);double distance=(pose-position(state)).length(),flux=strength/(1+std::pow(distance/scale,2));if(flux<.0001)continue;
        double exposed=1;Vec2d toward=(position(state)-pose)/std::max(EPS,distance);
        for(const auto& front:ship.parts)if(alive(front)&&text(front,"id")!=text(part,"id")){auto fp=pose_at(front)-pose;const auto& fd=sim.catalog->definition(front);if(fp.dot(toward)>0&&std::abs(cross(fp,toward))*1000<std::min(number(fd,"width"),number(fd,"height"))*.5)exposed*=.6;}
        flux*=exposed;Vec2d local=rotate(toward,-body_state.theta-number(part,"angle"));std::string face=face_for(local);
        double shield=0;for(auto& layer:part.value("armor",Json::array()))shield+=number(layer,"thicknessMm")*integrity(layer,face,NAN);
        double transmitted=flux*std::exp(-shield*.025),pulse_absorbed_j=0;
        if(!cheat(sim,ship,"neverOverheat")){double previous_temperature=number(part,"temperatureK",285),capacity=heat_capacity(*sim.catalog,part);heat_part(*sim.catalog,part,transmitted*capacity*650);
            pulse_absorbed_j=std::max(0.,number(part,"temperatureK",285)-previous_temperature)*capacity;part["cppPulseAbsorbedJ"]=pulse_absorbed_j;part["cppPulseTimeS"]=state.t;part["cppPulseFace"]=face;part["cppPulseTemperatureK"]=number(part,"temperatureK",285);if(sim.settings.contains("combatBenchmark")&&number(part,"cppPulseAbsorbedJ")>0)combat_benchmark_record_event(sim,"nuclear-hit",{{"projectileId",text(p,"id")},{"ownerId",text(p,"ownerId")},{"partId",text(part,"id")},{"targetShipId",ship.id},{"absorbedJ",part["cppPulseAbsorbedJ"]}});}
        if(!cheat(sim,ship,"indestructible")){double electrical=number(d,"powerW")>0||d.contains("controllerKind")||d.contains("capacityWh");if(electrical&&transmitted>.25)part["electronicsFailed"]=true;mark_failed(*sim.catalog,part,transmitted*number(d,"dryMassKg",1)*80,"radiation");
            if(is_armor_frame(part)&&pulse_absorbed_j>0){
                // Broad exposure uses deposited energy and the actual stack
                // mass. This is the same uncalibrated ablation work used by
                // the layered laser model, rather than a forced orange skin.
                auto profile=armor_frame_profile(part);double length=profile.back().x-profile.front().x,area=0;for(size_t i=1;i<profile.size();++i){auto a=profile[i-1],b=profile[i];area+=PI*(a.y+b.y)*std::hypot(b.x-a.x,b.y-a.y);}
                double mass_per_area=0;for(const auto& l:part.value("armor",Json::array()))mass_per_area+=number(sim.catalog->materials.at(text(l,"materialId")),"densityKgM3",2700)*number(l,"thicknessMm")/1000;
                if(mass_per_area<=0)mass_per_area=2700*number(part,"frameBeamM",.025);
                double erosion=pulse_absorbed_j/std::max(1.,area*mass_per_area*1210000.);
                if(number(part,"temperatureK",285)>800&&erosion>0){armor_frame_damage(part,{(profile.front().x+profile.back().x)/2,0},length/2,erosion,true);if(auto* scope=RayGeometryScope::current)scope->invalidate(ship);}
            }
        }
      }
    }
    for(auto& other:sim.projectiles)if(text(other,"id")!=text(p,"id")&&text(other,"status")!="spent") {auto os=linear_state_at(state_from_json(other["state"]),state.t);if(!line_of_sight(position(state),position(os),state.t))continue;double flux=strength/(1+std::pow((position(os)-position(state)).length()/scale,2));other["temperatureK"]=std::min(20000.,number(other,"temperatureK",285)+flux*650);if(flux>.25)other["guidanceFailed"]=true;}
    record("nuclear-burst","Nuclear gameplay radiation pulse: "+text(p,"id"),0);sim.events.back()["pulseFalloffKm"]=scale;sim.events.back()["pulseStrength"]=strength;
}
void deposit_laser(Simulation& sim,Ship& owner,Json& emitter,const Json& weapon,const Hit& hit,Vec2d source,double optical_j,double dt) {SystemsHotspotTimer phase_timer(SystemsHotspot::laser_deposit);
    if(hit.planet||!std::isfinite(hit.fraction))return;
    const double distance=(hit.world-source).length();const auto footprint=laser_footprint(weapon,distance*1000);
    auto beam_direction=(hit.world-source)/std::max(EPS,distance);auto surface_normal=hit.normal.length()>EPS?hit.normal/hit.normal.length():beam_direction*-1;
    const double incidence=std::max(.02,std::abs(surface_normal.dot(beam_direction)));double capture=1,target_area=INFINITY;
    if(auto* body=sim.ship(hit.ship_id))if(auto* part=find_part(*body,hit.part_id)){
        const auto& definition=sim.catalog->definition(*part);const double depth=number(definition,"laserTargetDepthM",std::max(.001,std::min(number(definition,"width",1),number(definition,"height",1))));
        // Project the struck part's real 2D silhouette onto the beam transverse
        // axis. Unresolved out-of-plane depth is an explicit game estimate.
        auto transverse=rotate(Vec2d{-beam_direction.y,beam_direction.x},-body->state.theta);
        auto local_hit=rotate((hit.world-position(body->state))*1000,-body->state.theta)+center_of_mass(*body);
        double lo=INFINITY,hi=-INFINITY;std::vector<PartHull> temporary;auto* geometry=RayGeometryScope::current;
        const auto& hulls=geometry&&geometry->catalog==sim.catalog?geometry->get(*body):(temporary=RayGeometryScope::gather(*sim.catalog,*body));
        for(const auto& hull:hulls)if(hull.part==part){for(const auto& ring:hull.polygons)for(auto vertex:ring){double coordinate=(vertex-local_hit).dot(transverse);lo=std::min(lo,coordinate);hi=std::max(hi,coordinate);}break;}
        capture=laser_rectangular_capture(footprint,lo,hi,depth);target_area=std::max(1e-8,(hi-lo)*depth/incidence);
    }
    if(auto* projectile=find_projectile(sim,hit.projectile_id)){const double radius=number(*projectile,"radiusM",.1);capture=laser_circular_capture(footprint,radius);target_area=PI*radius*radius/incidence;}
    const double intercepted=std::max(0.,optical_j)*capture,absorptivity=clamp(number(weapon,"surfaceAbsorptivity",.6),0,1),absorbed=intercepted*absorptivity;
    const double surface_area=std::min(footprint.effective_area_m2/incidence,target_area),spot_radius=std::sqrt(std::max(1e-12,surface_area)/PI);
    if(!hit.ship_id.empty())if(auto* ship=sim.ship(hit.ship_id))if(auto* p=find_part(*ship,hit.part_id)) {
        if(auto* scope=StatsMutationScope::current(sim))scope->invalidate(*ship);
        const auto& d=sim.catalog->definition(*p);auto previous_site=p->value("laserSurfaceSite",Json::object());const bool same_site=previous_site.is_object()&&flag(previous_site,"valid")&&(hit.local-point(previous_site)).length()<=std::max(spot_radius,number(previous_site,"radiusM"));
        const double exposure=same_site?number(*p,"laserSurfaceExposureS")+dt:dt;
        const double local_capacity=laser_surface_capacity(surface_area,exposure,number(d,"laserSurfaceDensityKgM3",2700),number(d,"heatCapacityJKgK",700),number(d,"laserThermalDiffusivityM2S",1e-5),number(d,"laserSkinThicknessM",.01));
        (*p)["laserSurfaceSite"]={{"valid",true},{"x",hit.local.x},{"y",hit.local.y},{"radiusM",spot_radius}};(*p)["laserSurfaceExposureS"]=exposure;(*p)["laserSurfaceCapacityJK"]=local_capacity;
        if(!cheat(sim,*ship,"neverOverheat")){double capacity=weapon_thermal_capacity(*p,d);apply_weapon_body_heat(*p,d,capacity,absorbed);(*p)["laserSurfaceEnergyJ"]=(same_site?number(*p,"laserSurfaceEnergyJ"):0)+absorbed;}
        // The local dose describes a hot skin inside the part's total stored
        // heat; it is never added to the mean energy budget a second time.
        (*p)["laserSurfaceTemperatureK"]=cheat(sim,*ship,"neverOverheat")?285:std::min(20000.,number(*p,"temperatureK",285)+number(*p,"laserSurfaceEnergyJ")/local_capacity);
        if(!cheat(sim,*ship,"indestructible")&&number(*p,"laserSurfaceTemperatureK")>900){const auto& d=sim.catalog->definition(*p);double damage=std::min(number(d,"hp",100)*dt*.35,absorbed/25000);
            if(text(d,"category")=="tank"&&text(d,"shape")=="capsule"&&!d.contains("sphereVariant")){
                // Tank skin failure is local. The existing bulk heat and collision
                // passes still own destruction of the complete part.
                const Vec2d normal=rotate(hit.normal,-ship->state.theta-number(*p,"angle"));
                apply_capsule_heat(*sim.catalog,*p,hit.local,normal,damage/std::max(1.,number(d,"hp")),spot_radius,sim.time);
            }else{
                auto material_pos=hit.local;if(flag(*p,"mirrored"))material_pos.y=-material_pos.y;
                Json surface={{"kind","laser"},{"positionLocalM",point_json(material_pos)},{"timeS",sim.time},{"diameterM",spot_radius*2},{"depositedEnergyJ",absorbed}};
                bool opened=false;
                const bool section=local_part_damage(*sim.catalog,*p,surface,damage/std::max(1.,number(d,"hp")),false,&opened);
                if(section){invalidate_part_stats(*sim.catalog,*p);if(auto* scope=RayGeometryScope::current)scope->invalidate_part(*p);}
                else{(*p)["health"]=std::max(is_armor_frame(*p)?1.:0.,number(*p,"health",number(d,"hp",100))-damage);if(number(*p,"health")<=0){(*p)["destroyed"]=true;(*p)["attached"]=false;}else if(number(*p,"health")<number(d,"hp",100)*.5)mark_failed(*sim.catalog,*p,1,"laser");}
                if(is_armor_frame(*p)){auto local=hit.local;if(flag(*p,"mirrored"))local.y=-local.y;auto layers=p->value("armor",Json::array());bool bare=armor_frame_layers_lost(*p,local)>=int(layers.size());double areal=0;for(const auto& l:layers)areal+=number(sim.catalog->materials.at(text(l,"materialId")),"densityKgM3",2700)*number(l,"thicknessMm")/1000;if(bare||areal<=0)areal=number(sim.catalog->materials.at(text(*p,"frameMaterialId","M-06")),"densityKgM3",2700)*number(*p,"frameBeamM",.025);armor_frame_damage(*p,local,spot_radius,absorbed/std::max(1.,surface_area*areal*1210000.),false,bare,1.,{spot_radius,true});if(auto* scope=RayGeometryScope::current)scope->invalidate_part(*p);}
                // Local surface records are kept independently from global armor faces.
                std::string face=face_for(hit.normal.length()>EPS?rotate(hit.normal,-ship->state.theta-number(*p,"angle")):hit.local);double at=(face=="front"||face=="back")?hit.local.y:hit.local.x;
                if(!p->contains("shellDamageSites"))(*p)["shellDamageSites"]=Json::array();Json shell={{"damageSites",(*p)["shellDamageSites"]}};wear(shell,face,at,spot_radius,damage/std::max(1.,number(d,"hp")));(*p)["shellDamageSites"]=shell["damageSites"];if(sim.time-number(*p,"cppLastImpactS",-1)>.12)record_surface_impact(*sim.catalog,*p,{{"face",face},{"atM",at},{"positionLocalM",point_json(material_pos)},{"sectionOpened",opened},{"timeS",sim.time},{"kind","laser"},{"diameterM",spot_radius*2}},absorbed,number(*p,"health")<number(d,"hp")*.5?number(d,"hp")*16:0);
            }
        }
    }
    if(!hit.projectile_id.empty())if(auto* p=find_projectile(sim,hit.projectile_id)){(*p)["temperatureK"]=std::min(20000.,number(*p,"temperatureK",285)+absorbed/std::max(1.,number(*p,"massKg",1)*700));(*p)["laserSurfaceEnergyJ"]=number(*p,"laserSurfaceEnergyJ")+absorbed;(*p)["laserSurfaceCapacityJK"]=laser_surface_capacity(surface_area,dt);(*p)["laserSurfaceTemperatureK"]=std::min(20000.,number(*p,"temperatureK",285)+number(*p,"laserSurfaceEnergyJ")/number(*p,"laserSurfaceCapacityJK"));(*p)["health"]=std::max(0.,number(*p,"health",100)-absorbed/25000);}
    double temperature=285;Vec2d motion;
    if(auto* body=sim.ship(hit.ship_id)){motion=velocity(body->state)+Vec2d{-body->state.omega*(hit.world.y-body->state.y),body->state.omega*(hit.world.x-body->state.x)};if(auto* p=find_part(*body,hit.part_id))temperature=number(*p,"laserSurfaceTemperatureK",number(*p,"temperatureK",285));}
    else if(auto* p=find_projectile(sim,hit.projectile_id)){motion=velocity(state_from_json(p->value("state",Json::object())));temperature=number(*p,"laserSurfaceTemperatureK",number(*p,"temperatureK",285));}
    sim.beams.push_back({{"ownerId",owner.id},{"partId",text(emitter,"id")},{"targetId",hit.ship_id.empty()?hit.projectile_id:hit.ship_id},{"targetPartId",hit.part_id},{"from",point_json(source)},{"to",point_json(hit.world)},{"direction",point_json(beam_direction)},{"normal",point_json(surface_normal)},{"opticalJ",optical_j},{"interceptedJ",intercepted},{"reflectedJ",intercepted-absorbed},{"missedJ",std::max(0.,optical_j-intercepted)},{"absorbedJ",absorbed},{"absorbedW",dt>0?absorbed/dt:0},{"powerW",dt>0?intercepted/dt:0},{"spotRadiusM",footprint.radius_m},{"surfaceAreaM2",surface_area},{"wavelengthM",number(weapon,"wavelengthM",1.07e-6)},{"visibleBeam",false},{"temperatureK",temperature},{"vx",motion.x},{"vy",motion.y},{"time",sim.time},{"color",text(weapon,"indicatorColor","#b5a7f6")}});
    if(sim.settings.contains("combatBenchmark"))combat_benchmark_record_event(sim,"laser-hit",sim.beams.back());
}
Hit swept_ship_hit(Catalog&,const Ship&,const State&,const State&,double,const std::string&,bool=false);
bool allied_hull(const Ship& source,const Ship& other){
    return source.faction!="neutral"&&source.faction==other.faction&&!is_orbital_debris(other);
}
const Ship* gun_corridor_obstruction(Simulation& sim,const Ship& source,const std::string& emitter,
                                     Vec2d pivot,Vec2d direction,double range,const State& shot,
                                     double flight_time,double radius_m){
    const auto muzzle=position(shot);
    const auto end=linear_state_at(shot,shot.t+flight_time);
    for(const auto& hull:sim.ships){
        const bool own=hull.id==source.id;
        if(hull.crashed||(!own&&!allied_hull(source,hull)))continue;
        const auto skip=own?emitter:std::string{};
        // Protect both the present sight line and a hull crossing the round's
        // future path. Only the firing assembly may surround its own muzzle.
        if(std::isfinite(ray_ship(*sim.catalog,hull,pivot,muzzle,radius_m,skip).fraction)||
           std::isfinite(ray_ship(*sim.catalog,hull,muzzle,muzzle+direction*range,radius_m,skip).fraction)||
           std::isfinite(swept_ship_hit(*sim.catalog,hull,shot,end,radius_m,skip,own).fraction))return &hull;
    }
    return nullptr;
}

// At axial distance x the optical model has w(x)^2 = floor^2 + slope^2*x^2.
// On one side of the axis, |y|-w(x) is concave on each straight polygon
// edge, so its minimum is at a clipped endpoint or an axis crossing.
bool beam_edge_overlap(Vec2d a,Vec2d b,double length,double floor2,double slope2){
    const auto delta=b-a;double lo=0,hi=1;
    if(delta.x==0){if(a.x<0||a.x>length)return false;}
    else{
        double first=-a.x/delta.x,last=(length-a.x)/delta.x;
        if(first>last)std::swap(first,last);
        lo=std::max(0.,first);hi=std::min(1.,last);
        if(lo>hi)return false;
    }
    const auto left=a+delta*lo,right=a+delta*hi;
    auto within=[&](Vec2d q){return q.y*q.y<=floor2+slope2*q.x*q.x;};
    return within(left)||within(right)||(left.y<0)!=(right.y<0);
}
bool optical_corridor_overlap(Catalog& catalog,const Ship& hull,const std::string& emitter,
                              Vec2d muzzle,Vec2d direction,double range_km,double near_radius,double far_radius){
    const auto end=muzzle+direction*range_km;
    if(!std::isfinite(ray_ship(catalog,hull,muzzle,end,far_radius,emitter).fraction))return false;
    const double length=range_km*1000.,floor2=near_radius*near_radius;
    if(length<=1e-9)return false;
    const double slope2=std::max(0.,far_radius*far_radius-floor2)/(length*length);
    const auto local_start=rotate((muzzle-position(hull.state))*1000,-hull.state.theta)+center_of_mass(hull);
    const auto axis=rotate(direction,-hull.state.theta);
    const auto beam_coords=[&](Vec2d vertex){auto delta=vertex-local_start;return Vec2d{delta.dot(axis),cross(axis,delta)};};
    std::vector<PartHull> scratch;auto* cache=RayGeometryScope::current;
    const auto& parts=cache&&cache->catalog==&catalog?cache->get(hull):(scratch=RayGeometryScope::gather(catalog,hull));
    for(const auto& part:parts){
        if(!alive(*part.part)||(!emitter.empty()&&text_view(*part.part,"id")==emitter))continue;
        for(const auto& polygon:part.polygons){
            if(polygon.size()<3)continue;
            auto previous=beam_coords(polygon.back());
            for(auto vertex:polygon){
                const auto next=beam_coords(vertex);
                if(beam_edge_overlap(previous,next,length,floor2,slope2))return true;
                previous=next;
            }
        }
    }
    return false;
}
const Ship* laser_corridor_obstruction(Simulation& sim,const Ship& source,const std::string& emitter,
                                       Vec2d pivot,Vec2d muzzle,Vec2d direction,double range_km,const Json& weapon){
    const double near_radius=laser_footprint(weapon,0).radius_m;
    const double far_radius=laser_footprint(weapon,range_km*1000).radius_m;
    for(const auto& hull:sim.ships){
        const bool own=hull.id==source.id;
        if(hull.crashed||(!own&&!allied_hull(source,hull)))continue;
        const auto skip=own?emitter:std::string{};
        if(std::isfinite(ray_ship(*sim.catalog,hull,pivot,muzzle,near_radius,skip).fraction)||
           optical_corridor_overlap(*sim.catalog,hull,skip,muzzle,direction,range_km,near_radius,far_radius))return &hull;
    }
    return nullptr;
}
void step_continuous_weapons(Simulation& sim,Ship& ship,double dt) {SystemsHotspotTimer phase_timer(SystemsHotspot::weapon_steps);
    if(ship.crashed||dt<=0)return;
    ShipCapabilities fallback;const auto& weapons=capabilities(*sim.catalog,ship,fallback).weapons;
    if(weapons.empty())return;
    bool controlled=can_operate(sim,ship);auto crew=controlled?crew_factors(*sim.catalog,ship):CrewFactors{};
    for(const auto& unit:weapons) {auto& p=ship.parts[unit.index];
        const double infrared_servo=number(p,"lastInfraredServoW");p["lastLaserPowerW"]=infrared_servo;p["lastLaserOpticalW"]=0;p["lastLaserWasteHeatW"]=infrared_servo;p["lastGunPowerW"]=0;if(!active(p)||!controlled)continue;const auto& d=*unit.definition;
        bool is_laser=d.contains("laserId"),is_gun=d.contains("gunId");if(!is_laser&&!is_gun)continue;
        bool firing=flag(p,is_laser?"laserFiring":"gunFiring",sim.fire_latched&&ship.id==sim.player_id);if(!firing)continue;
        const auto& weapon=spec(*sim.catalog,is_laser?"lasers":"guns",text(d,is_laser?"laserId":"gunId"));
        p["weaponThermalCutoffK"]=weapon_thermal_cutoff(d,weapon);
        if(!cheat(sim,ship,"neverOverheat")&&weapon_thermal_protected(p,d,weapon)){p["weaponThermalTrip"]=true;p["weaponStatus"]="Weapon thermal protection";continue;}
        const double thermal_output=cheat(sim,ship,"neverOverheat")?1:weapon_thermal_output_fraction(p,d,weapon);p["weaponThermalOutputFraction"]=thermal_output;
        std::string mode=text(p,is_laser?"laserMode":"gunMode","manual"),key=text(p,is_laser?"laserTargetKey":"gunTargetKey",ship.id==sim.player_id?sim.target_id:ship.target_id);
        auto status=mode=="auto"?automatic_readiness(sim,ship,p):readiness(sim,ship,p,target(sim,key));const auto& t=status.target;p["weaponStatus"]=status.reason;if(!status.ready)continue;
        if(mode=="auto")p[is_laser?"laserTargetKey":"gunTargetKey"]=t.key;
        double distance=status.distance;auto origin=part_position(ship,p);
        bool aligned=orient_weapon(sim,ship,p,unit.index,d,weapon,status.aim,dt,is_laser?"laserAimAngle":"gunAimAngle",is_laser?1.8:2.4,crew.slew);
        double angle=ship.state.theta+number(p,"angle")+(flag(p,"mirrored")?-1:1)*number(p,is_laser?"laserAimAngle":"gunAimAngle");
        if(is_laser) {
            const double servo=number(weapon,"servoPowerW");if(!pay_energy(sim,ship,servo*dt,dt)){p["weaponStatus"]="Insufficient laser servo power";continue;}
            p["lastLaserPowerW"]=servo;p["lastLaserWasteHeatW"]=servo;heat_weapon_body(*sim.catalog,p,servo*dt);mark_weapon_stats(sim,ship,unit.index,StatsMutationKind::thermal);
            if(!aligned){p["weaponStatus"]="Laser slewing";continue;}
            if(crew.precision<1){if(!p.contains("weaponAimBias"))p["weaponAimBias"]=(sim.random01()-.5)*.006;angle+=number(p,"weaponAimBias")*(1-crew.precision);}
            Vec2d dir{std::cos(angle),std::sin(angle)};auto muzzle=laser_world_point(ship,p,laser_muzzle(d,number(p,"laserAimAngle")));double range=flag(p,"ignoreWeaponRange")?std::max(distance*1.1,number(weapon,"rangeKm")):number(weapon,"rangeKm");
            auto hit=first_laser_hit(sim,muzzle+dir*.000001,muzzle+dir*range,ship.id,text(p,"id"),weapon);
            if(hit.ship_id==ship.id){p["weaponStatus"]="Own hull blocks laser; shutter closed";continue;}
            if(!hit.ship_id.empty()){const auto* obstruction=sim.ship(hit.ship_id);if(obstruction&&allied_hull(ship,*obstruction)){p["weaponStatus"]="Friendly hull blocks laser";continue;}}
            if(!hit.projectile_id.empty()){const auto* obstruction=find_projectile(sim,hit.projectile_id);if(obstruction&&projectile_faction(sim,*obstruction)==ship.faction){p["weaponStatus"]="Friendly interceptor blocks laser";continue;}}
            const double clear_range=std::isfinite(hit.fraction)?(hit.world-muzzle).length():range;
            if(const auto* blocker=laser_corridor_obstruction(sim,ship,text(p,"id"),position(weapon_aim_state(ship,p,d)),muzzle,dir,clear_range,weapon)){
                p["weaponStatus"]=blocker==&ship?"Own hull blocks laser; shutter closed":"Friendly hull blocks laser";continue;
            }
            const auto budget=laser_energy_budget(weapon,number(weapon,"electricalPowerW")*dt*thermal_output);if(!pay_energy(sim,ship,budget.electrical_j,dt)){p["weaponStatus"]="Insufficient laser source power";continue;}
            p["lastLaserPowerW"]=servo+budget.electrical_j/dt;p["lastLaserOpticalW"]=budget.optical_j/dt;p["lastLaserWasteHeatW"]=servo+budget.waste_heat_j/dt;heat_weapon_local(*sim.catalog,p,budget.waste_heat_j);
            deposit_laser(sim,ship,p,weapon,hit,muzzle,budget.optical_j,dt);p["weaponStatus"]="Firing";
        } else {
            const bool ciws=is_ciws_weapon_spec(weapon);const auto ammunition=ciws?ciws_ammunition(weapon,p):CiwsAmmunition{};
            double rate=number(weapon,"rateHz",1)*thermal_output,shot_energy=number(weapon,"shotEnergyJ"),servo=number(weapon,"servoW"),charge=number(p,"gunChargeJ");
            aligned=aligned&&std::abs(number(p,"gunAimAngle")-status.desired)<.003;
            double electrical_w=aligned&&(shot_energy<=0||charge<shot_energy*1.5)?number(weapon,"electricalPowerW")*thermal_output:servo;
            electrical_w=std::max(servo,electrical_w);
            if(shot_energy>0)electrical_w=servo+std::min(std::max(0.,electrical_w-servo),std::max(0.,shot_energy*2-charge)/dt);
            if(!pay_energy(sim,ship,electrical_w*dt,dt)){p["weaponStatus"]="Insufficient gun charging power";continue;}
            p["lastGunPowerW"]=electrical_w;
            if(shot_energy>0)p["gunChargeJ"]=std::min(shot_energy*2,charge+std::max(0.,electrical_w-servo)*dt);
            // The capacitor is stored electrical energy. Conversion losses occur
            // when a round is launched; counting them here as well creates heat.
            heat_weapon_body(*sim.catalog,p,(shot_energy>0?servo:electrical_w)*dt);
            mark_weapon_stats(sim,ship,unit.index,StatsMutationKind::thermal);
            p["gunCooldownS"]=std::max(-dt,number(p,"gunCooldownS")-dt);
            if(!aligned){p["weaponStatus"]="Turret slewing";continue;}
            bool fired_any=false;
            for(int i=0;i<(ciws?64:8)&&number(p,"gunCooldownS")<=1e-8&&number(p,"ammo",0)>=1&&sim.projectiles.size()<2048;++i) {
                if(shot_energy>0&&number(p,"gunChargeJ")<shot_energy){p["weaponStatus"]="Capacitor charging";break;}
                const auto rng_before=sim.rng_state;
                double shot_angle=angle+(sim.random01()+sim.random01()-1)*status.spread;
                Vec2d direction{std::cos(shot_angle),std::sin(shot_angle)};double speed=ciws?ammunition.speed_ms:number(weapon,"speedMS"),mass=ciws?ammunition.mass_kg:number(weapon,"massKg");State st=part_state(ship,p);auto muzzle=position(st)+direction*(number(weapon,"width",number(d,"width",1))*.55+.02)/1000;
                Vec2d muzzle_local;int barrel_index=0;
                if(ciws){const auto ordinal=size_t(std::fmod(std::floor(std::max(0.,number(p,"ciwsFiredRounds"))),1024.));auto local=ciws_muzzle_for_shot(d,number(p,"gunAimAngle"),ordinal);muzzle_local=local;barrel_index=text(d,"ciwsVariant")=="kashtan"?int(ordinal%2):0;if(flag(p,"mirrored"))local.y=-local.y;muzzle=position(st)+rotate(local,ship.state.theta+number(p,"angle"))/1000+direction*.00002;}
                if(ciws){const auto offset=(muzzle-position(st))*1000;st.vx-=st.omega*offset.y/1000;st.vy+=st.omega*offset.x/1000;}st.x=muzzle.x;st.y=muzzle.y;st.vx+=direction.x*speed/1000;st.vy+=direction.y*speed/1000;st.theta=shot_angle;
                // Use this specific barrel and dispersed launch velocity against moving
                // friendly silhouettes out to the effective range of the shot.
                const double range=std::max(distance,number(weapon,"rangeKm"));
                const double horizon=std::min(number(weapon,"lifetimeS",20),range*1000/std::max(1.,speed));
                if(const auto* blocker=gun_corridor_obstruction(sim,ship,text(p,"id"),position(weapon_aim_state(ship,p,d)),
                                        direction,range,st,horizon,ciws?ammunition.radius_m:number(weapon,"radiusM",.01))){
                    sim.rng_state=rng_before;p["gunCooldownS"]=0.;
                    p["weaponStatus"]=blocker==&ship?"Own hull blocks gun":"Friendly hull blocks gun";break;
                }
                p["ammo"]=number(p,"ammo")-1;
                fired_any=true;
                if(shot_energy>0)p["gunChargeJ"]=std::max(0.,number(p,"gunChargeJ")-shot_energy);
                if(ciws){p["lastGunMuzzleLocalM"]=point_json(muzzle_local);p["lastGunBarrelIndex"]=barrel_index;}
                sim.projectiles.push_back({{"id","r"+std::to_string(sim.next_id++)},{"kind","bullet"},{"gunId",text(weapon,"id")},{"ownerFaction",ship.faction},{"firedAtS",st.t},{"muzzleWorldKm",point_json(muzzle)},{"ownerId",ship.id},{"contactSkipShipId",ship.id},{"contactSkipPartId",text(p,"id")},{"targetId",t.key},{"state",state_to_json(st)},{"massKg",mass},{"dryMassKg",mass},{"radiusM",number(weapon,"radiusM",.01)},{"age",0},{"maxAgeS",number(weapon,"lifetimeS",20)},{"health",1},{"status","ballistic"},{"guidanceFailed",true},{"temperatureK",285},{"remainingDvMS",0},{"color",text(weapon,"color","#ffdba0")}});
                if(ciws){auto& packet=sim.projectiles.back();const auto payload=ciws_projectile_payload(ammunition);for(const auto& field:payload.items())packet[field.key()]=field.value();packet["radiusM"]=ammunition.radius_m;packet["muzzleLocalM"]=p["lastGunMuzzleLocalM"];packet["barrelIndex"]=p["lastGunBarrelIndex"];packet["allowOwnerCollision"]=true;packet["ownerCollisionGraceUntilS"]=st.t+.00001;p["ciwsFiredRounds"]=number(p,"ciwsFiredRounds")+1;p["ciwsExpelledProjectileKg"]=number(p,"ciwsExpelledProjectileKg")+ammunition.mass_kg;p["ciwsSpentCaseKg"]=number(p,"ciwsSpentCaseKg")+ammunition.cartridge_mass_kg-ammunition.mass_kg-ammunition.propellant_mass_kg;p["ciwsPropellantExpelledKg"]=number(p,"ciwsPropellantExpelledKg")+ammunition.propellant_mass_kg;}
                if(sim.settings.contains("combatBenchmark"))combat_benchmark_record_event(sim,"gun-shot",{{"projectileId",text(sim.projectiles.back(),"id")},{"partId",text(p,"id")},{"ownerId",ship.id}});
                const double expelled_kg=ciws?ammunition.cartridge_mass_kg:mass;
                const double ship_mass=std::max(1.,number(ship.stats,"massKg")-expelled_kg);
                ship.stats["massKg"]=ship_mass;
                auto recoil=direction*(mass*speed);ship.state.vx-=recoil.x/ship_mass/1000;ship.state.vy-=recoil.y/ship_mass/1000;const auto recoil_origin=ciws?position(weapon_aim_state(ship,p,d)):origin;Vec2d lever=(recoil_origin-position(ship.state))*1000;ship.state.omega-=cross(lever,recoil)/std::max(1.,number(ship.stats,"inertiaKgM2",number(ship.stats,"inertia",1)));
                const double kinetic=.5*mass*speed*speed;
                const double waste=shot_energy>0?std::max(0.,shot_energy-kinetic):kinetic*number(weapon,"chemicalHeatFraction",.1);
                if(shot_energy<=0)p["gunChemicalHeatJ"]=number(p,"gunChemicalHeatJ")+waste;
                p["gunConversionHeatJ"]=number(p,"gunConversionHeatJ")+waste;heat_weapon_local(*sim.catalog,p,waste);
                p["lastGunShotS"]=sim.time;p["gunCooldownS"]=number(p,"gunCooldownS")+1/rate;p["weaponStatus"]="Firing";
                if(!cheat(sim,ship,"neverOverheat")&&weapon_thermal_protected(p,d,weapon)){p["weaponThermalTrip"]=true;p["weaponStatus"]="Weapon thermal protection";break;}
            }
            if(fired_any){
                mark_weapon_stats(sim,ship,unit.index,StatsMutationKind::definition);
                mark_weapon_stats(sim,ship,unit.index,StatsMutationKind::thermal);
                refresh_weapon_stats(sim,ship);
                mark_weapon_pose(sim,ship);
            }
            if(number(p,"ammo")<=0){p["gunFiring"]=false;p["weaponStatus"]="Ammunition depleted";}
            else if(ciws&&sim.projectiles.size()>=2048)p["weaponStatus"]="Ballistic processing capacity reached; ammunition retained";
        }
    }
}
void launch_weapon(Simulation& sim,Ship& ship,Json& part,const Target& t) {
    if(ship.ai&&t.valid&&can_lock(sim,ship,t))ship.runtime["automaticRadarLockKey"]=t.key;
    const auto d=sim.catalog->definition(part);const auto weapon=kkv_spec(*sim.catalog,d);std::string kind=text(weapon,"id");
    if(!active(part)||number(part,"ammo")<1)throw std::runtime_error("Launcher unavailable or empty");
    const int cells=int(number(part,"cellCount",1));auto normalized=part;normalize_vls_loadout(*sim.catalog,normalized,sim.catalog->parts.at(text(part,"typeId")));Json slots=normalized["ammoSlots"];int loaded=0,cell=-1;for(int i=0;i<cells;++i)if(slots[i].get<bool>()){++loaded;if(cell<0)cell=i;}
    auto status=readiness(sim,ship,part,t);if(!status.ready)throw std::runtime_error(status.reason);
    const auto observation=kkv_target_observation(sim,t.key,ship.id);const auto target_key=observation.is_object()?t.key:std::string();
    const bool uplink=flag(radio_power(sim,ship),"online");
    if(!pay_energy(sim,ship,24,.2))throw std::runtime_error("Insufficient launcher energy");
    const auto release=kkv_release(ship,part,d,cell);const auto& st=release.state;const auto dir=release.normal;
    const double mass=number(weapon,"massKg"),dv=number(weapon,"dvMS"),isp=number(weapon,"ispSeconds"),enable_age=release.clearance_s;
    sim.projectiles.push_back({{"id","w"+std::to_string(sim.next_id++)},{"kind",kind},{"kkvSizeId",kind},{"kkvWarheadId",kkv_warhead_id(part)},{"name",text(weapon,"name")},{"ownerId",ship.id},{"ownerFaction",ship.faction},{"targetId",target_key},{"targetKey",target_key},{"state",state_to_json(st)},{"massKg",mass},{"dryMassKg",mass*std::exp(-dv/(G0*isp))},{"remainingDvMS",dv},{"ispSeconds",isp},{"radiusM",number(weapon,"radiusM")},{"bodyLengthM",number(weapon,"width")},{"bodyDiameterM",number(weapon,"height")},{"age",0},{"maxAgeS",number(weapon,"maxAgeS",5400)},{"temperatureK",285},{"health",100},{"maxHealth",100},{"status","ejecting"},{"guidanceFailed",false},{"irLocked",false},{"guidancePhase","ejecting"},{"aimPartId",""},{"aimPowerW",0},{"aimBias",(sim.random01()-.5)*.006},{"aimAngle",st.theta},{"closestKm",1e12},{"burstDistanceKm",number(part,"burstDistanceKm",number(weapon,"burstDistanceKm"))},{"linkConnected",uplink},{"aiControlled",true},{"commandThrottle",0.},{"commandTurn",0.},{"commandRcsX",0.},{"commandRcsY",0.},{"motorEnableAgeS",enable_age},{"coldEjectionSpeedMS",15.},{"ejectDirectionWorld",point_json(dir)},{"launchHeadingRad",st.theta},{"ownerCollisionGraceUntilS",st.t+enable_age},{"allowOwnerCollision",true},{"launchCellIndex",cell},{"launcherPartId",text(part,"id")},{"launchSafetyTimeoutAgeS",std::max(2.,enable_age*4)},{"launcherVariant",text(d,"vlsVariant")},{"color",text(weapon,"payloadColor","#c9d2db")}});
    if(observation.is_object())sim.projectiles.back()["targetMemory"]=observation;
    slots[cell]=false;part["ammoSlots"]=std::move(slots);part["ammo"]=loaded-1;
    Json launch_times=part.value("vlsLastLaunchS",Json::array());if(!launch_times.is_array())launch_times=Json::array();launch_times.get_ref<Json::array_t&>().resize(vls_module_count(d,part));launch_times[vls_slot_module_index(d,part,cell)]=sim.time;part["vlsLastLaunchS"]=std::move(launch_times);
    sync_vls_hatches(*sim.catalog,ship.parts,sim.time);
    // Firing changes live bay occupancy and hatch geometry. Any outer optical
    // phase must rebuild this hull before another ray observes the opened bay.
    if(auto* geometry=RayGeometryScope::current)geometry->invalidate(ship);
    sim.refresh_ship_stats(ship);
    Vec2d impulse=dir*(mass*15);ship.state.vx-=impulse.x/std::max(1.,number(ship.stats,"massKg"))/1000;ship.state.vy-=impulse.y/std::max(1.,number(ship.stats,"massKg"))/1000;
    const auto cell_position=position(st);
    ship.state.omega-=cross((cell_position-position(ship.state))*1000,impulse)/std::max(1.,number(ship.stats,"inertiaKgM2",number(ship.stats,"inertia",1)));
    sim.event("Launch "+kind+" from "+ship.id+(target_key.empty()?" without target":" at "+target_key));
    if(sim.settings.contains("combatBenchmark"))combat_benchmark_record_event(sim,"kkv-launch",{{"projectileId",text(sim.projectiles.back(),"id")},{"partId",text(part,"id")},{"ownerId",ship.id}});
}
Hit swept_ship_hit(Catalog& catalog,const Ship& ship,const State& from,const State& to,double radius_m,const std::string& skip_part,bool ignore_emitter) {
    const auto begin=linear_state_at(ship.state,from.t),end=linear_state_at(ship.state,to.t);
    const Vec2d q0=(position(from)-position(begin))*1000,q1=(position(to)-position(end))*1000,travel=q1-q0;
    // Rotation preserves the distance to the body's COM. Reject only relative
    // straight paths entirely outside the same conservative 3R sphere used by
    // ray_ship. Otherwise a distant fast spinner's curvature margin can expand
    // the angular chord by kilometres and trigger pointless CCD refinement.
    const double bound=3*std::max(0.,number(ship.stats,"collisionRadius",number(ship.stats,"radius")))+std::max(0.,radius_m)+.002;
    const double travel_squared=travel.dot(travel),closest=travel_squared>0?clamp(-q0.dot(travel)/travel_squared,0,1):0;
    // L1 norms bound the previous Euclidean rounding allowance from above.
    // Squared distance avoids three hypot calls for each distant body, while
    // every surviving candidate still enters the unchanged angular CCD below.
    const double rounding=32*std::numeric_limits<double>::epsilon()*(std::abs(q0.x)+std::abs(q0.y)+std::abs(q1.x)+std::abs(q1.y)+bound+1);
    const auto nearest=q0+travel*closest;const double expanded=bound+rounding;
    if(nearest.dot(nearest)>expanded*expanded)return {};
    const double turn=ship.state.omega*(to.t-from.t),curvature=2*std::abs(turn)*travel.length()+turn*turn*std::max(q0.length(),q1.length());
    auto in_current_pose=[&](double f){auto pose=linear_state_at(ship.state,from.t+(to.t-from.t)*f);auto point=position(from)+(position(to)-position(from))*f;return position(ship.state)+rotate(rotate(point-position(pose),-pose.theta),ship.state.theta);};
    size_t queries=0;
    // For a rotating linear relative trajectory, |q''| <= curvature. Its
    // departure from any interval chord is therefore <= curvature*h^2/8.
    // Sweep the radius-expanded edge/vertex hull with that conservative margin,
    // then refine only possible hits, visiting the earliest time interval first.
    auto search=[&](auto&& self,double lo,double hi,int depth)->Hit {
        double margin=curvature*(hi-lo)*(hi-lo)/8;++queries;
        auto hit=ray_ship(catalog,ship,in_current_pose(lo),in_current_pose(hi),std::max(0.,radius_m)+margin,skip_part,!skip_part.empty()&&!ignore_emitter);
        if(!std::isfinite(hit.fraction))return hit;
        if(margin>0.00005&&depth<28&&queries<4096){double mid=(lo+hi)/2;auto early=self(self,lo,mid,depth+1);if(std::isfinite(early.fraction))return early;if(queries<4096)return self(self,mid,hi,depth+1);}
        hit.fraction=lo+(hi-lo)*hit.fraction;hit.world=position(from)+(position(to)-position(from))*hit.fraction;auto contact=linear_state_at(ship.state,from.t+(to.t-from.t)*hit.fraction);hit.normal=rotate(hit.normal,contact.theta-ship.state.theta);hit.ccd_margin_m=margin;return hit;
    };
    auto result=search(search,0,1,0);result.ccd_queries=queries;return result;
}
std::string projectile_contact_skip(Catalog& catalog,const Ship& ship,Json& p,const State& from){
    if(text(p,"contactSkipShipId")!=ship.id)return "";auto id=text(p,"contactSkipPartId");const auto pose=linear_state_at(ship.state,from.t);auto center=center_of_mass(ship);auto local=rotate((position(from)-position(pose))*1000,-pose.theta)+center;double pad=number(p,"radiusM",.01)+.0001;
    auto* geometry=RayGeometryScope::current;
    if(geometry&&geometry->continuation_allowed&&geometry->catalog==&catalog&&ship.parts.is_array()){
        if(geometry->continuation.contains(&ship,ship.parts,catalog.definition_epoch(),id,local,pad,
            [&](const Json& part,size_t){return geometry->continuation_bounds(ship,part);}))return id;
    }else for(const auto& candidate:ship.parts)if(text(candidate,"id")==id){const auto* part=&candidate;double x0=INFINITY,x1=-INFINITY,y0=INFINITY,y1=-INFINITY;for(const auto& ring:catalog.collision_polygons(*part,true))for(auto v:ring){x0=std::min(x0,v.x);x1=std::max(x1,v.x);y0=std::min(y0,v.y);y1=std::max(y1,v.y);}if(local.x>=x0-pad&&local.x<=x1+pad&&local.y>=y0-pad&&local.y<=y1+pad)return id;}
    p.erase("contactSkipShipId");p.erase("contactSkipPartId");return "";
}
ProjectileBroadphaseBody projectile_body_bounds(const Ship& ship){return {ship.state,number(ship.stats,"collisionRadius",number(ship.stats,"radius")),!ship.crashed};}
struct ProjectileBodyScope {
    static thread_local ProjectileBodyScope* current;
    Simulation& simulation;ProjectileBodyScope* previous;
    std::vector<ProjectileBroadphaseBody> initial;ProjectileBroadphase index;std::vector<size_t> candidates;
    static std::vector<ProjectileBroadphaseBody> bodies(const Simulation& sim){std::vector<ProjectileBroadphaseBody> result;result.reserve(sim.ships.size());for(const auto& ship:sim.ships)result.push_back(projectile_body_bounds(ship));return result;}
    ProjectileBodyScope(Simulation& sim,double minimum,double maximum):simulation(sim),previous(current),initial(bodies(sim)),index(initial,minimum,maximum){current=this;}
    ~ProjectileBodyScope(){current=previous;}
};
thread_local ProjectileBodyScope* ProjectileBodyScope::current=nullptr;
template<class Visitor>void visit_projectile_bodies(Simulation& sim,const State& from,const State& to,double radius,Visitor&& visit,const std::string& contact_skip={}){
    auto* scope=ProjectileBodyScope::current;
    if(scope && &scope->simulation==&sim && scope->index.query(from,to,radius,scope->candidates)){
        // Even a distant skipped body must get its original flag-clearing
        // query. A stale contactSkipPartId is physical continuation state, not
        // merely a narrow-phase hint that can be omitted by the spatial index.
        if(!contact_skip.empty())for(size_t i=0;i<sim.ships.size();++i)if(sim.ships[i].id==contact_skip){auto at=std::lower_bound(scope->candidates.begin(),scope->candidates.end(),i);if(at==scope->candidates.end()||*at!=i)scope->candidates.insert(at,i);}
        for(size_t index:scope->candidates)visit(sim.ships[index]);
    }else for(const auto& ship:sim.ships)visit(ship);
}
void refit_projectile_body(Simulation& sim,const Ship& ship){auto* scope=ProjectileBodyScope::current;if(scope && &scope->simulation==&sim)scope->index.refit(static_cast<size_t>(&ship-sim.ships.data()),projectile_body_bounds(ship));}
// Material-conditioned coherence budget for a macroscopic round. It is a
// game constitutive approximation, not a universal impact-speed threshold.
// Hard/thick layers affect absorbed work through impact_damage_at; hard strike
// faces also place a larger share of that dissipated work into projectile crush.
double projectile_fracture_work(const Catalog& catalog,const Json& part,const Json& projectile){
    const auto ammo=text_view(projectile,"ammoType");const double base=number(projectile,"fractureWorkJkg",ammo=="he"?65000.:ammo=="spent-casing"?25000.:180000.);
    double strength=300;auto layers=part.find("armor");
    if(layers!=part.end())for(const auto& layer:*layers)if(number(layer,"thicknessMm")>0){auto material=catalog.materials.find(text(layer,"materialId"));if(material!=catalog.materials.end())strength=std::max(strength,number(*material,"yieldMPa",number(*material,"tensileMPa",300)));}
    return std::max(1000.,base/(.6+.4*std::sqrt(std::max(1.,strength)/500.)));
}
int residual_projectile_packets(Simulation& sim,Json& projectile,Json& output,const State& outgoing,const Hit& hit,Vec2d normal,bool through){
    int existing=0;for(const auto& p:sim.projectiles)if(text_view(p,"kind")=="fragment-piece"&&text_view(p,"status")!="spent"&&text_view(p,"status")!="expired")++existing;
    const int pending=&output==&sim.projectiles?0:static_cast<int>(output.size());const int count=std::min(1,std::max(0,512-existing-pending));
    auto packet=[&](State state,double mass,double radius,const std::string& id){return Json{{"id",id},{"kind","fragment-piece"},{"fragmentRole","impact-residual"},{"ownerId",text(projectile,"ownerId")},{"ownerFaction",text(projectile,"ownerFaction")},{"sourceProjectileId",text(projectile,"id")},{"state",state_to_json(state)},{"massKg",mass},{"dryMassKg",mass},{"radiusM",radius},{"health",1},{"age",0.},{"bornS",outgoing.t},{"lastKineticContactS",outgoing.t},{"maxAgeS",6.},{"ballisticImpactRetireAtS",outgoing.t+2.},{"ballisticIntegrity",0.},{"ballisticContactCount",number(projectile,"ballisticContactCount")},{"remainingDvMS",0.},{"temperatureK",number(projectile,"temperatureK",285)},{"status","ballistic"},{"guidanceFailed",true},{"allowOwnerCollision",true},{"ownerCollisionGraceUntilS",outgoing.t-.001},{"contactSkipShipId",hit.ship_id},{"contactSkipPartId",hit.part_id}};};
    const double mass=number(projectile,"massKg"),radius=number(projectile,"radiusM",.01);
    if(count==0){auto original_id=text(projectile,"id");projectile=packet(outgoing,mass,radius,original_id);return 1;}
    // One aggregate cloud carries all remaining mass, momentum, angular
    // momentum and kinetic energy. Four co-moving copies supplied no physical
    // dispersion, but quadrupled CCD and damage transactions during a salvo.
    // The original radius is the cloud footprint, not a solid spherical grain;
    // visible sparks/dust are independent and do not create physical energy.
    output.push_back(packet(outgoing,mass,radius,"w"+std::to_string(sim.next_id++)));
    projectile["status"]="spent";projectile["ballisticRetireReason"]="fragmented";return count;
}
// Disc sweeps return the centre of the disc at contact. Move the damage
// sample to the actual beam wall. Polygon sweeps already return that wall.
void mark_swept_member(Json& contact,const Json& part,Vec2d material_local,double disc_radius){
    const auto& normal=contact.at("normalLocal");
    const Vec2d outward{number(normal,"x"),number(normal,"y")*(flag(part,"mirrored")?-1.:1.)};
    contact["positionLocalM"]=point_json(material_local-outward*disc_radius);
    contact["sweptMember"]=true;
}
void deposit_projectile_impact(Simulation& sim,Json& p,const State& contact,const Hit& hit,Json& chemical_spawn) {
    p["status"]="spent";p["ballisticContactCount"]=number(p,"ballisticContactCount")+1;p["lastKineticContactS"]=contact.t;
    if(auto* ship=sim.ship(hit.ship_id))if(auto* part=find_part(*ship,hit.part_id)) {
        auto body_state=linear_state_at(ship->state,contact.t);auto lever=(hit.world-position(body_state))*1000;
        auto surface_velocity=velocity(body_state)*1000+Vec2d{-body_state.omega*lever.y,body_state.omega*lever.x};auto incoming=velocity(contact)*1000,relative=incoming-surface_velocity;
        Vec2d normal=hit.normal.length()>EPS?hit.normal:relative*(-1/std::max(EPS,relative.length()));normal=normal/std::max(EPS,normal.length());if(normal.dot(relative)>0)normal=normal*-1;
        double speed=relative.length(),mass=std::max(1e-9,number(p,"massKg",.01)),normal_speed=std::max(0.,-relative.dot(normal));
        double body_mass=std::max(1e-9,number(ship->stats,"massKg")),inertia=std::max(1e-9,number(ship->stats,"inertiaKgM2",number(ship->stats,"inertia",1)));
        auto normal_response=kinetic_contact_response(incoming,velocity(body_state)*1000,body_state.omega,mass,body_mass,inertia,lever,normal,1);
        double incident=normal_response.available_normal_j,angle=speed>0?std::acos(clamp(normal_speed/speed,0,1))*180/PI:0;std::string face=face_for(rotate(normal,-body_state.theta-number(*part,"angle")));double at=face=="front"||face=="back"?hit.local.y:hit.local.x;
        auto impact_contact=with_impact_kinematics({{"timeS",contact.t},{"face",face},{"atM",at},{"kind","impact"},{"massKg",mass},{"speedMS",speed},{"angleDeg",angle},{"diameterM",number(p,"radiusM",.01)*2},{"spherical",text(p,"kind")=="bullet"}},body_state,*part,ship->stats,normal,relative);Json damage=Json::object();
        auto material_local=hit.local;if(flag(*part,"mirrored"))material_local.y=-material_local.y;impact_contact["positionLocalM"]=point_json(material_local);
        const bool member=member_contact(*sim.catalog,*part);
        if(member)mark_swept_member(impact_contact,*part,material_local,number(p,"radiusM",.01));
        const auto& target_definition=sim.catalog->definition(*part);const bool liquid_target=text(target_definition,"category")=="tank"&&number(*part,"fuelKg")>0;
        // Compute once on uncut geometry. Both previews and the outgoing
        // packet must use this same member even if it breaks on this hit.
        const double contact_work=member?member_work(*part,target_definition,impact_contact):number(target_definition,"hp",100)*15;
        const bool massive=ballistic_round(p)&&text(p,"projectileModel")!="particle-beam";const double integrity_before=clamp(number(p,"ballisticIntegrity",1),0,1),restitution=.12*std::sqrt(integrity_before);bool planned_ricochet=false,preview_ready=false;double damage_energy=incident,preview_residual=0;
        ImpactPreparation preparation;
        if(massive&&speed>1&&normal_speed>0&&normal_speed/speed<std::cos(65*PI/180)){
            if(cheat(sim,*ship,"indestructible"))planned_ricochet=true;
            else {preview_residual=impact_damage_residual_prepared(*sim.catalog,*part,incident,PI*std::pow(number(p,"radiusM",.01)*3,2),impact_contact,&preparation);preview_ready=true;planned_ricochet=preview_residual<=contact_work+1e-9;}
            if(planned_ricochet)damage_energy=incident*(1-restitution*restitution);
        }
        if((liquid_target||member)&&!cheat(sim,*ship,"indestructible")){
            if(!preview_ready)preview_residual=impact_damage_residual_prepared(*sim.catalog,*part,incident,PI*std::pow(number(p,"radiusM",.01)*3,2),impact_contact,&preparation);
            double leftover=preview_residual,transmitted=incident>0?clamp((leftover-std::min(leftover,contact_work))/incident,0,1):0;
            bool exits=massive&&transmitted>1e-9;
            auto predicted=kinetic_contact_response(incoming,velocity(body_state)*1000,body_state.omega,mass,body_mass,inertia,lever,normal,planned_ricochet?-restitution:exits?std::sqrt(transmitted):0);
            if(!planned_ricochet&&!exits)predicted=kinetic_contact_response(incoming,velocity(body_state)*1000,body_state.omega,mass,body_mass,inertia,lever,relative*(-1/std::max(EPS,speed)),0);
            impact_contact["depositedEnergyJ"]=predicted.deposited_j;
        }
        // Preview never mutates the live part. Commit wear, heat and damage
        // exactly once, using the actual normal energy lost on a rebound.
        // Between preview and this single commit, only depositedEnergyJ metadata
        // was added to contact. No part, definition, layer or material writer ran.
        // The token dies with this hit; subsequent rounds re-read live damage.
        if(!cheat(sim,*ship,"indestructible"))damage=impact_damage_prepared(*sim.catalog,*part,damage_energy,PI*std::pow(number(p,"radiusM",.01)*3,2),impact_contact,&preparation);
        // Armor's residual enters the component itself. Reserve its existing
        // shell-perforation work before allowing any kinetic packet to emerge;
        // damage and the continuing round cannot both spend the same energy.
        double residual=number(damage,"residualJ"),shell_work=std::min(residual,contact_work),transmission=incident>0?clamp((residual-shell_work)/incident,0,1):0;
        const bool perforated=transmission>1e-9,through=massive&&perforated,ricochet=planned_ricochet&&!perforated;
        const double dissipated_normal=incident*(through?1-transmission:ricochet?1-restitution*restitution:1.);
        const double integrity_after=massive?clamp(integrity_before-dissipated_normal/std::max(1e-9,mass*projectile_fracture_work(*sim.catalog,*part,p)),0,1):0;
        if(massive)p["ballisticIntegrity"]=integrity_after;
        const bool fragmented=massive&&integrity_after<=.04;
        double retention=through?std::sqrt(transmission):ricochet?-restitution:0;
        auto response=kinetic_contact_response(incoming,velocity(body_state)*1000,body_state.omega,mass,body_mass,inertia,lever,normal,retention);
        if(!through&&!ricochet){auto capture_normal=relative*(-1/std::max(EPS,speed));response=kinetic_contact_response(incoming,velocity(body_state)*1000,body_state.omega,mass,body_mass,inertia,lever,capture_normal,0);}
        // Ejecta are a share of energy actually lost at this contact, never a
        // second allocation of the still-flying packet's incident energy.
        if(part->contains("cppImpactSites"))for(auto& site:(*part)["cppImpactSites"])if(number(site,"timeS",-1)==contact.t&&text(site,"kind")=="impact"){site["depositedEnergyJ"]=response.deposited_j;site["visualEjectaEnergyJ"]=std::min(number(site,"visualEjectaEnergyJ"),.01*response.deposited_j);site["breakupEnergyBudgetJ"]=std::min(number(site,"breakupEnergyBudgetJ"),.03*response.deposited_j);}
        // Apply the equal/opposite impulse to the body's current endpoint state;
        // the hit pose is interpolated solely to obtain its rotating surface.
        ship->state.vx+=(response.body_ms.x-body_state.vx*1000)/1000;ship->state.vy+=(response.body_ms.y-body_state.vy*1000)/1000;ship->state.omega+=response.body_omega-body_state.omega;
        State outgoing=contact;outgoing.vx=response.projectile_ms.x/1000;outgoing.vy=response.projectile_ms.y/1000;outgoing.theta=std::atan2(outgoing.vy,outgoing.vx);
        auto after_relative=response.projectile_ms-response.body_ms-Vec2d{-response.body_omega*lever.y,response.body_omega*lever.x};
        if(through||ricochet){outgoing.x=hit.world.x+(through?-1:1)*normal.x*.0002/1000;outgoing.y=hit.world.y+(through?-1:1)*normal.y*.0002/1000;p["state"]=state_to_json(outgoing);p["status"]="ballistic";p["ballisticImpactRetireAtS"]=std::min(number(p,"ballisticImpactRetireAtS",INFINITY),contact.t+2.);if(through){p["contactSkipShipId"]=ship->id;p["contactSkipPartId"]=hit.part_id;}else{p.erase("contactSkipShipId");p.erase("contactSkipPartId");}if(ricochet)p["ricochetCount"]=int(number(p,"ricochetCount"))+1;}
        const double residual_kinetic=(through||ricochet)? .5*mass*after_relative.dot(after_relative):0.;
        const bool chemical_detonation=number(p,"explosiveEnergyJ")>0&&!flag(p,"chemicalReacted")&&number(p,"age")>=number(p,"fuzeArmS",.02)&&response.deposited_j>100;
        int fragment_packets=0;if(fragmented&&(through||ricochet)&&residual_kinetic>1&&!chemical_detonation)fragment_packets=residual_projectile_packets(sim,p,chemical_spawn,outgoing,hit,normal,through);
        const bool powdered=fragmented&&fragment_packets==0&&!chemical_detonation;
        if(powdered){p["status"]="spent";p["ballisticRetireReason"]="fragmented";}
        sim.event("Impact: "+ship->id+" / "+hit.part_id);auto& event=sim.events.back();for(auto& field:damage.items())event[field.key()]=std::move(field.value());event["type"]="kinetic-contact";event["time"]=contact.t;event["projectileId"]=text(p,"id");event["sourceProjectileId"]=text(p,"sourceProjectileId");event["partId"]=hit.part_id;event["shipId"]=ship->id;event["position"]=point_json(hit.world);event["normal"]=point_json(normal);event["incomingRelativeVelocityMS"]=point_json(relative);event["outgoingRelativeVelocityMS"]=point_json(after_relative);event["outgoingVelocityMS"]=point_json(response.projectile_ms);event["energyJ"]=incident;event["depositedEnergyJ"]=response.deposited_j;event["damageEnergyJ"]=damage_energy;event["retainedNormalEnergyJ"]=std::max(0.,incident-response.deposited_j);event["ccdQueries"]=hit.ccd_queries;event["ccdMarginM"]=hit.ccd_margin_m;event["structuralAbsorbedJ"]=shell_work;event["impulseNs"]=response.impulse_ns.length();event["ricochet"]=ricochet;event["penetrated"]=perforated;event["projectileFragmented"]=fragmented;event["projectilePowdered"]=powdered;event["projectileIntegrityBefore"]=integrity_before;event["projectileIntegrityAfter"]=integrity_after;event["fragmentPackets"]=fragment_packets;event["fragmentMassKg"]=fragment_packets?mass:0.;event["residualKineticJ"]=residual_kinetic;event["speedMS"]=speed;event["angleDeg"]=angle;event["outgoingSpeedMS"]=(through||ricochet)?after_relative.length():0;event["targetVelocityMS"]=point_json(velocity(body_state)*1000);event["targetSurfaceVelocityMS"]=point_json(surface_velocity);event["projectileMassKg"]=mass;event["diameterM"]=number(p,"radiusM",.01)*2;event["bodyVelocityMS"]=std::hypot(ship->state.vx,ship->state.vy)*1000;event["bodyOmega"]=ship->state.omega;event["consequence"]=ricochet?"掠射跳弹":flag(*part,"destroyed")?"零件损毁":flag(*part,"breached")?"船壳击穿 / 资源泄漏":"装甲阻挡 / 局部损伤";
        if(auto* optics=FlightOpticalSubscription::for_world(sim))optics->contact(event);
        if(sim.settings.contains("combatBenchmark"))combat_benchmark_record_event(sim,"kinetic-hit",event);
        // Impact fuzes and magazines use this real contact, after the kinetic
        // impulse/wear transaction. They never add a second copy of incident KE.
        if(number(p,"explosiveEnergyJ")>0&&!flag(p,"chemicalReacted")&&number(p,"age")>=number(p,"fuzeArmS",.02)&&response.deposited_j>100){
            const double chemical=number(p,"explosiveEnergyJ"),gas_mass=std::min(mass,number(p,"explosiveMassKg")),solid_mass=mass-gas_mass;const auto source=text(p,"id"),owner=text(p,"ownerId");
            p["chemicalReacted"]=true;p["explosiveEnergyJ"]=0;p["explosiveMassKg"]=0;p["tracerBurnS"]=0;
            auto cloud=chemical_cloud(sim,chemical_spawn,outgoing,solid_mass,chemical,.12,source,owner,projectile_faction(sim,p));double heat=cheat(sim,*ship,"neverOverheat")?0:chemical*.3;if(heat>0)heat_part(*sim.catalog,*part,heat);
            if(cloud.fragments==0&&solid_mass>0){p["massKg"]=p["dryMassKg"]=solid_mass;p["state"]=state_to_json(outgoing);p["status"]="ballistic";p["contactSkipShipId"]=ship->id;p["contactSkipPartId"]=hit.part_id;p["ammoType"]="spent-casing";}
            else p["status"]="spent";
            record_chemical_burst(sim,outgoing,cloud,chemical,gas_mass,cloud.fragments?0:solid_mass,source,owner,"ciws-he-impact",heat);
        }
        auto material_normal=rotate(normal,-body_state.theta-number(*part,"angle"));if(flag(*part,"mirrored"))material_normal.y=-material_normal.y;const auto magazine_contact=material_local-material_normal*number(p,"radiusM",.01);
        if(is_ciws_definition(target_definition)&&perforated&&!cheat(sim,*ship,"indestructible")&&!flag(*part,"ciwsMagazineReacted")&&number(*part,"ammo")>=1&&ciws_magazine_contains(target_definition,magazine_contact,number(*part,"gunAimAngle"))){
            const auto& gun=spec(*sim.catalog,"guns",text(target_definition,"gunId"));const auto ammunition=ciws_ammunition(gun,*part);const double rounds=std::floor(number(*part,"ammo")),probability=ciws_magazine_reaction_probability(ammunition,rounds,number(target_definition,"capacityRounds"),response.deposited_j);
            if(sim.random01()<probability){
                auto birth=linear_state_at(part_state(*ship,*part),contact.t);auto center=ciws_magazine_center(target_definition);if(flag(*part,"mirrored"))center.y=-center.y;center=rotate(center,birth.theta);birth.x+=center.x/1000;birth.y+=center.y/1000;birth.vx-=birth.omega*center.y/1000;birth.vy+=birth.omega*center.x/1000;
                const double gas_mass=rounds*(ammunition.propellant_mass_kg+ammunition.explosive_mass_kg),solid_mass=std::max(0.,rounds*ammunition.cartridge_mass_kg-gas_mass),chemical=rounds*(ammunition.propellant_mass_kg*3e6+ammunition.explosive_mass_kg*4.184e6);const auto source=ship->id+":"+hit.part_id;
                // Consume once, before any born shard can hit another magazine.
                (*part)["ciwsMagazineReacted"]=true;(*part)["ammo"]=0;(*part)["gunFiring"]=false;(*part)["ciwsCookoffRounds"]=rounds;(*part)["health"]=0;(*part)["destroyed"]=true;(*part)["attached"]=false;
                auto cloud=chemical_cloud(sim,chemical_spawn,birth,solid_mass,chemical,ammunition.explosive_mass_kg>0?.12:.05,source,ship->id,ship->faction);if(cloud.fragments==0)(*part)["ciwsMagazineResidueKg"]=solid_mass;
                const double heat=cheat(sim,*ship,"neverOverheat")?0:chemical*.3;if(heat>0)heat_part(*sim.catalog,*part,heat);(*part)["ciwsMagazineReaction"]={{"timeS",contact.t},{"rounds",rounds},{"chemicalEnergyJ",chemical},{"gasMassKg",gas_mass},{"fragmentMassKg",cloud.mass_kg},{"retainedResidueKg",cloud.fragments?0:solid_mass}};
                record_chemical_burst(sim,birth,cloud,chemical,gas_mass,cloud.fragments?0:solid_mass,source,ship->id,"magazine",heat);
            }
        }
        // The impulse changed velocity/omega. Future linear_state_at queries
        // must use the new sweep even when the packet perforates or ricochets.
        refit_projectile_body(sim,*ship);
    }
}
void continue_ballistic_round(Simulation& sim,Json& p,double frame_end,Json& chemical_spawn){
    for(int contacts=0;contacts<4&&text(p,"status")!="spent";++contacts){auto from=state_from_json(p["state"]);double h=frame_end-from.t;if(h<=1e-10){p.erase("cppCollisionCarryS");return;}auto next=rk4(from,h);Hit best;
        const auto owner=text(p,"ownerId"),skip_ship=text(p,"contactSkipShipId");const bool ignore_owner=next.t<number(p,"ownerCollisionGraceUntilS",-INFINITY)||(!flag(p,"allowOwnerCollision")&&number(p,"age")<1);const double radius=number(p,"radiusM",.01);
        visit_projectile_bodies(sim,from,next,radius,[&](const Ship& ship){if(!ship.crashed&&!(ignore_owner&&ship.id==owner)){auto skip=ship.id==skip_ship?projectile_contact_skip(*sim.catalog,ship,p,from):std::string{};auto hit=swept_ship_hit(*sim.catalog,ship,from,next,radius,skip);if(hit.fraction<best.fraction)best=hit;}},skip_ship);
        for(auto id:{"earth","moon"}){auto planet=body(id,next.t);double f=ray_circle(position(from),position(next)-position(from),{planet.x,planet.y},planet.r);if(f<best.fraction){best={};best.fraction=f;best.planet=true;}}
        if(auto* optics=FlightOpticalSubscription::for_world(sim))optics->round_segment(p,from,std::isfinite(best.fraction)?segment_state(from,next,best.fraction):next);
        if(!std::isfinite(best.fraction)){p["state"]=state_to_json(next);p["age"]=number(p,"age")+h;p.erase("cppCollisionCarryS");return;}
        auto contact=segment_state(from,next,best.fraction);p["state"]=state_to_json(contact);p["age"]=number(p,"age")+h*best.fraction;if(best.planet){p["status"]="spent";return;}deposit_projectile_impact(sim,p,contact,best,chemical_spawn);
    }
    if(text(p,"status")!="spent")p["cppCollisionCarryS"]=std::max(0.,frame_end-number(p["state"],"t"));
}
void record_projectile_intercept(Simulation& sim,const Json& round,const Json& target,const State& at){
    sim.event("Projectile intercepted: "+text(target,"id"));
    const auto target_state=state_from_json(target.at("state"));
    const Vec2d incoming{at.vx*1000.,at.vy*1000.},surface{target_state.vx*1000.,target_state.vy*1000.};
    const auto relative=incoming-surface;
    const double normal_speed=relative.length(),m=number(round,"massKg"),n=number(target,"massKg");
    auto& event=sim.events.back();
    event["type"]="projectile-intercept";event["time"]=at.t;event["position"]=point_json(position(at));
    event["projectileId"]=text(round,"id");event["interceptedProjectileId"]=text(target,"id");
    event["normal"]=point_json(normal_speed>0?relative*(-1./normal_speed):Vec2d{1,0});
    event["targetSurfaceVelocityMS"]=point_json(m+n>0?(incoming*m+surface*n)/(m+n):surface);
    event["incomingRelativeVelocityMS"]=point_json(relative);
    event["projectileMassKg"]=std::max({1e-3,m,n});
    event["diameterM"]=std::max(number(round,"radiusM",.01),number(target,"radiusM",.1))*2.;
    // Relative kinetic energy sets the brightness scale only. Damage, fragment
    // momentum, and material energy deposition remain the collision solver's.
    event["opticalEnergyScaleJ"]=m+n>0?.5*(m*n/(m+n))*relative.dot(relative):0.;
    if(auto* optics=FlightOpticalSubscription::for_world(sim))optics->contact(event);
}
struct ProjectilePartner {size_t index;std::string owner;double radius_m;};
void advance_spawned_fragments(Simulation& sim,Json& spawned,double frame_end,const std::vector<ProjectilePartner>& partners) {
    // New children start at their actual birth time. Move the remainder of this
    // very step so a fast cloud cannot materialize beyond its target next frame.
    // A local value avoids invalid references if an interception appends shards.
    // Move the owned child after all early exits; copying its full JSON tree is
    // unnecessary because the array slot is restored before the next child.
    for(size_t index=0;index<spawned.size();++index){const auto& seed=spawned[index];if(text_view(seed,"status")=="spent"||text_view(seed,"kind")!="fragment-piece")continue;
        State from=state_from_json(seed["state"]);double h=frame_end-from.t;if(h<=1e-12)continue;Json p=std::move(spawned[index]);auto next=rk4(from,h);p["age"]=number(p,"age")+h;Hit best;
        const auto owner=text(p,"ownerId"),skip_ship=text(p,"contactSkipShipId");const bool ignore_owner=next.t<number(p,"ownerCollisionGraceUntilS",-INFINITY)||(!flag(p,"allowOwnerCollision")&&number(p,"age")<1);const double radius=number(p,"radiusM",.025);
        visit_projectile_bodies(sim,from,next,radius,[&](const Ship& ship){if(!ship.crashed&&!(ignore_owner&&ship.id==owner)){auto skip=ship.id==skip_ship?projectile_contact_skip(*sim.catalog,ship,p,from):std::string{};auto hit=swept_ship_hit(*sim.catalog,ship,from,next,radius,skip);if(hit.fraction<best.fraction)best=hit;}},skip_ship);
        for(auto id:{"earth","moon"}){auto planet=body(id,next.t);double f=ray_circle(position(from),position(next)-position(from),{planet.x,planet.y},planet.r);if(f<best.fraction){best={};best.fraction=f;best.planet=true;}}
        for(const auto& partner:partners){const auto& other=sim.projectiles[partner.index];auto status=text_view(other,"status");if(partner.owner==owner||status=="spent"||status=="expired")continue;
            auto state=state_from_json(other["state"]),a=linear_state_at(state,from.t),b=linear_state_at(state,next.t);auto relative_start=position(from)-position(a),relative_end=position(next)-position(b);double f=ray_circle(relative_start,relative_end-relative_start,{},(radius+partner.radius_m)/1000);if(f<best.fraction){best={};best.fraction=f;best.projectile_id=text(other,"id");}}
        if(std::isfinite(best.fraction)){auto contact=segment_state(from,next,best.fraction);p["state"]=state_to_json(contact);
            if(!best.projectile_id.empty()){if(auto* other=find_projectile(sim,best.projectile_id)){(*other)["state"]=state_to_json(linear_state_at(state_from_json((*other)["state"]),contact.t));(*other)["status"]="spent";projectile_fragments(sim,*other,spawned,12,PI,.045);record_projectile_intercept(sim,p,*other,contact);}p["status"]="spent";}
            else if(best.planet)p["status"]="spent";else deposit_projectile_impact(sim,p,contact,best,spawned);
        }else p["state"]=state_to_json(next);spawned[index]=std::move(p);
    }
}
// Lifecycle limits are a combat simulation budget, never a change to impact
// energy or tracer temperature. A packet is retired only after its entire
// current swept interval (including deferred penetration contacts) is solved.
struct BallisticRetirement {
    struct Body {State state;double radius=0,acceleration=0,dv=INFINITY;std::string id;};
    Simulation& sim;std::vector<Body> candidates;bool ready=false;
    explicit BallisticRetirement(Simulation& world):sim(world){}
    void prepare(){if(ready)return;ready=true;
        for(const auto& ship:sim.ships)if(!ship.crashed){double force=0;ShipCapabilities fallback;
            for(const auto& unit:capabilities(*sim.catalog,ship,fallback).all)if(alive(*unit.part)){
                const auto& d=*unit.definition;force+=std::max(0.,number(d,"thrustN"));
                force+=std::max(0.,number(d,"forceN"))*std::max(1.,number(d,"rcsDirectionCount",3));
            }
            candidates.push_back({ship.state,(3*number(ship.stats,"collisionRadius",number(ship.stats,"radius"))+.05)/1000,force/std::max(1.,number(ship.stats,"dryMassKg",number(ship.stats,"massKg")))/1000,INFINITY,ship.id});
        }
        std::map<std::string,double> acceleration_caps;
        for(const auto& p:sim.projectiles)if(selectable_projectile(p)){
            auto at=p.find("state");if(at==p.end()||!at->is_object())continue;
            const auto key=kkv_size_id(p)+":"+kkv_warhead_id(p);auto found=acceleration_caps.find(key);
            if(found==acceleration_caps.end()){const auto weapon=kkv_spec(*sim.catalog,p);const double main=number(weapon,"accelerationMS2",NAN),rcs=number(weapon,"rcsAccelerationMS2",NAN);found=acceleration_caps.emplace(key,std::isfinite(main)&&std::isfinite(rcs)&&main>=0&&rcs>=0?main+rcs:INFINITY).first;}
            // AI acceleration and simultaneous manual main+RCS controls share
            // this fixed physical cap; no instantaneous use of all delta-v.
            const double fuel=number(p,"remainingDvMS",NAN);auto* owner=sim.ship(text(p,"ownerId"));const bool unlimited=owner&&cheat(sim,*owner,"infiniteFuel");
            const bool known=std::isfinite(fuel)&&fuel>=0;
            candidates.push_back({state_from_json(*at),number(p,"radiusM",.3)/1000,known||unlimited?found->second/1000:INFINITY,unlimited||!known?INFINITY:fuel/1000,text(p,"id")});
        }
    }
    bool future_contact(const Json& p,const State& state,double horizon){
        prepare();if(!std::isfinite(horizon)||horizon<0)return true;const double radius=std::max(0.,number(p,"radiusM"))/1000;
        for(const auto& body:candidates){if(body.id==text_view(p,"id"))continue;
            const auto target=linear_state_at(body.state,state.t);const auto at=position(state)-position(target),v=velocity(state)-velocity(target);
            const double speed2=v.dot(v),when=speed2>1e-20?clamp(-at.dot(v)/speed2,0,horizon):0;
            // Full installed thrust and every legal KKV control direction are
            // retained. Tighten gravity only after proving the entire joining
            // segment remains outside both celestial spheres; otherwise retain
            // the previous conservative exterior-acceleration envelope.
            const double epoch_delta=state.t-body.state.t;
            // A future snapshot cannot certify its unknown past impulse history.
            if(epoch_delta<0||!std::isfinite(epoch_delta)||!std::isfinite(body.acceleration))return true;
            // The body's linear extrapolation from its stored epoch has bounded
            // position and velocity errors under all legal future controls.
            constexpr double exterior_g=MU_EARTH/(R_EARTH*R_EARTH)+MU_MOON/(R_MOON*R_MOON);
            const double epoch_padding=(exterior_g+body.acceleration)*(.5*epoch_delta*epoch_delta+epoch_delta*horizon)*(1+1e-12);
            const double maneuver=ballistic_maneuver_reach(body.acceleration,body.dv,horizon);
            const double gravity_bound=ballistic_relative_gravity_bound(state,position(target),velocity(target),horizon,maneuver,epoch_padding);
            if(ballistic_projection_separated(at,v,horizon,body.acceleration,gravity_bound,body.radius+radius+epoch_padding))continue;
            const double margin=body.radius+radius+epoch_padding+(.5*gravity_bound*horizon*horizon+maneuver)*(1+1e-12)+1e-9;
            const auto closest=at+v*when;if(!std::isfinite(margin)||!std::isfinite(closest.dot(closest))||closest.dot(closest)<=margin*margin)return true;
        }
        return false;
    }
    void retire(Json& p,const char* reason){p["status"]="expired";p["ballisticRetireReason"]=reason;}
    void finish(Json& p){
        const auto kind=text_view(p,"kind");if(kind!="bullet"&&kind!="railgun"&&kind!="fragment-piece")return;
        if(text_view(p,"status")=="spent"||text_view(p,"status")=="expired"||number(p,"cppCollisionCarryS")>1e-10)return;
        const auto state=state_from_json(p.at("state"));const double age=number(p,"age"),limit=kind=="fragment-piece"?std::min(6.,number(p,"maxAgeS",6.)):number(p,"maxAgeS",20.);
        if(age>=limit){retire(p,"lifetime");return;}
        const double impact_due=number(p,"ballisticImpactRetireAtS",INFINITY);
        if(state.t>=impact_due){retire(p,"post-impact-tail");return;}
        const double due=number(p,"ballisticRetireAtS",INFINITY);
        if(age<.35||state.t<number(p,"ballisticNextRetireCheckS",-INFINITY)&&state.t<due)return;
        p["ballisticNextRetireCheckS"]=state.t+.25;
        const double remaining=std::min(limit-age,impact_due-state.t);
        if(future_contact(p,state,remaining)){p.erase("ballisticRetireAtS");return;}
        if(state.t>=due){retire(p,"no-future-contact");return;}
        if(!std::isfinite(due))p["ballisticRetireAtS"]=state.t+.35;
    }
};
void record_ballistic_retirement(Simulation& sim,const Json& p){
    const auto kind=text_view(p,"kind");if(!sim.settings.contains("combatBenchmark")||(kind!="bullet"&&kind!="railgun"&&kind!="fragment-piece"))return;
    auto reason=text(p,"ballisticRetireReason",text_view(p,"status")=="spent"?"impact-consumed":"lifetime");
    combat_benchmark_record_event(sim,"ballistic-retired",{{"projectileId",text(p,"id")},{"sourceProjectileId",text(p,"sourceProjectileId")},{"ownerId",text(p,"ownerId")},{"kind",std::string(kind)},{"reason",reason},{"ageS",number(p,"age")},{"contacts",number(p,"ballisticContactCount")},{"integrity",number(p,"ballisticIntegrity",1)}});
}
void update_projectiles(Simulation& sim,double dt,const Network& network,size_t skip_begin=0,size_t skip_end=0,bool lab_clock=false) {
    SystemsHotspotTimer stage_timer(SystemsHotspot::projectile_setup);
    if(sim.projectiles.empty())return;
    // Part poses/outer armor do not change in this loop. Alive/failure flags are
    // still read on each query, including after a preceding round's impact.
    RayGeometryScope geometry(sim.catalog,FlightOpticalSubscription::continuation_cache_allowed(sim));ArmorDamageScope armor_damage_scope(sim.catalog);
    // Solved target memories and clamped intercept epochs are often identical
    // across a salvo. Reuse only bit-identical inputs; unique states/epochs run
    // the unchanged conic propagator, including its same-epoch rounding.
    std::map<std::array<uint64_t,8>,State> propagated;
    auto coast_at=[&](State state,double time){SystemsHotspotTimer query_timer(SystemsHotspot::propagation);std::array<double,8> values{state.x,state.y,state.vx,state.vy,state.theta,state.omega,state.t,time};std::array<uint64_t,8> key;static_assert(sizeof(key)==sizeof(values));std::memcpy(key.data(),values.data(),sizeof(key));auto found=propagated.find(key);if(found!=propagated.end())return found->second;SystemsHotspotTimer compute_timer(SystemsHotspot::conic);return propagated.emplace(key,conic_state_at(state,time)).first->second;};
    Json spawned=Json::array();size_t initial=sim.projectiles.size();
    std::vector<size_t> non_ballistic;non_ballistic.reserve(initial);std::vector<ProjectilePartner> partners;partners.reserve(initial);
    for(size_t i=0;i<initial;++i){const auto& p=sim.projectiles[i];auto kind=text_view(p,"kind");if(kind!="bullet"){non_ballistic.push_back(i);if(kind!="fragment-piece")partners.push_back({i,text(p,"ownerId"),number(p,"radiusM",.3)});}}
    std::vector<State> collision_states(initial);for(size_t i:non_ballistic)collision_states[i]=state_from_json(sim.projectiles[i]["state"]);
    // No append to sim.projectiles occurs in this loop; stable IDs, not pointers,
    // identify targets so interception and payload spawning cannot invalidate them.
    double frame_end=sim.time,min_time=sim.time,max_time=sim.time;bool finite_domain=std::isfinite(sim.time);
    for(size_t i=0;i<initial;++i){if(i>=skip_begin&&i<skip_end)continue;const auto& p=sim.projectiles[i];const auto state=p.find("state");double start=state==p.end()?0:number(*state,"t"),carry=ballistic_round(p)?std::max(0.,number(p,"cppCollisionCarryS")):0,end=start+(dt+carry);if(sim.is_advancing&&std::isfinite(start)&&start<=sim.time+1e-9&&end>sim.time+1e-9)end=sim.time;if(!sim.is_advancing)frame_end=std::max(frame_end,start+dt);min_time=std::min(min_time,start);max_time=std::max(max_time,end);finite_domain=finite_domain&&std::isfinite(start)&&std::isfinite(carry)&&std::isfinite(end);}
    max_time=std::max(max_time,frame_end);
    if(!finite_domain)min_time=max_time=std::numeric_limits<double>::quiet_NaN();
    // Cover every original packet, collision carry, and the complete remainder
    // of fragments born during this phase. Invalid/out-of-domain queries fall
    // back to the full original body loop instead of discarding a candidate.
    ProjectileBodyScope body_queries(sim,min_time,max_time);
    const std::array<Body,2> phase_planets={body("earth",sim.time),body("moon",sim.time)};
    stage_timer.stop();
    std::map<std::string,Json> kkv_profiles;
    for(size_t index=0;index<initial;++index) {
        if(index>=skip_begin&&index<skip_end)continue;
        SystemsHotspotTimer particle_timer(SystemsHotspot::projectile_copy);
        auto& p=sim.projectiles[index];auto status=text_view(p,"status");if(status=="spent"||status=="expired")continue;
        const auto kind=text_view(p,"kind");const bool round=kind=="bullet"||kind=="railgun";
        State previous=state_from_json(p["state"]),next;
        double carry=round?number(p,"cppCollisionCarryS"):0,step_dt=dt+std::max(0.,carry);
        // In the laboratory step_rounds may just have spawned a fragment
        // part way into this tick. Do not advance it past the displayed time.
        if((sim.is_advancing||lab_clock)&&std::isfinite(previous.t)&&previous.t<=sim.time+1e-9&&previous.t+step_dt>sim.time+1e-9){
            step_dt=std::max(0.,sim.time-previous.t);
            if(step_dt<=1e-12)continue;
        }
        p.erase("cppCollisionCarryS");double age=number(p,"age")+step_dt;p["age"]=age;if(flag(p,"chemicalFragment"))p["temperatureK"]=chemical_fragment_temperature_k(p,step_dt,true);
        if(!round&&kind!="fragment-piece"&&age>number(p,"maxAgeS",5400)){p["status"]="expired";continue;}
        Vec2d acceleration{};bool guided=kind!="bullet"&&kind!="fragment-piece";const Json* weapon=nullptr;
        if(guided){const auto key=kkv_size_id(p)+":"+kkv_warhead_id(p);auto it=kkv_profiles.find(key);if(it==kkv_profiles.end())it=kkv_profiles.emplace(key,kkv_spec(*sim.catalog,p)).first;weapon=&it->second;}
        particle_timer.restart(SystemsHotspot::guidance);
        if(guided){double hottest=std::max(number(p,"temperatureK",285),number(p,"laserSurfaceTemperatureK"));if(number(p,"health",100)<=0||hottest>=number(*weapon,"heatLimitK",950)*1.6){p["status"]="spent";projectile_fragments(sim,p,spawned,16,PI,.045);continue;}if(hottest>=number(*weapon,"heatLimitK",950)){p["guidanceFailed"]=true;p["status"]="disabled";p["remainingDvMS"]=0;}}
        Target t;if(guided)t=target(sim,text(p,"targetId",text(p,"targetKey")));bool link=guided&&projectile_link(sim,p,network);p["linkConnected"]=link;
        bool motor_clear=!guided||age-step_dt>=number(p,"motorEnableAgeS",.5);
        if(guided&&motor_clear&&!text(p,"launcherPartId").empty())if(auto* carrier=sim.ship(text(p,"ownerId")))if(auto* bay=find_part(*carrier,text(p,"launcherPartId"));bay&&alive(*bay)){
            // Check the current rotating opening, not just elapsed eject time.
            // The motor cannot light while any portion of its body remains
            // below the bay plane, even when the carrier slews during release.
            const auto& bay_definition=sim.catalog->definition(*bay);const auto bay_state=linear_state_at(carrier->state,previous.t);const double bay_angle=bay_state.theta+number(*bay,"angle");
            const int slot=int(number(p,"launchCellIndex"));
            if(!is_vls_definition(bay_definition)||slot<0||slot>=int(number(*bay,"cellCount",1)))motor_clear=false;
            else{
                const auto opening=vls_launch_geometry(bay_definition,*bay,slot);auto hatch=opening.hatch_point,normal=opening.eject_normal;if(flag(*bay,"mirrored")){hatch.y=-hatch.y;normal.y=-normal.y;}normal=rotate(normal,bay_angle);
                const auto plane=position(bay_state)+rotate(Vec2d{number(*bay,"x"),number(*bay,"y")}-center_of_mass(*carrier),bay_state.theta)/1000+rotate(hatch,bay_angle)/1000;
                const auto body_axis=rotate(Vec2d{1,0},previous.theta),body_side=rotate(Vec2d{0,1},previous.theta);const double support=(std::abs(body_axis.dot(normal))*number(p,"bodyLengthM",number(*weapon,"width"))+std::abs(body_side.dot(normal))*number(p,"bodyDiameterM",number(*weapon,"height")))*.5;
                motor_clear=(position(previous)-plane).dot(normal)*1000>=support+.1;
            }
        }
        const double start_heading=previous.theta;
        if(guided){p["rcsBurning"]=false;p["rcsCommandLocal"]=point_json({});p["actualThrustN"]=0.;p["throttle"]=0.;if(!motor_clear){previous.theta=number(p,"launchHeadingRad",previous.theta);previous.omega=0;p["status"]="ejecting";p["guidancePhase"]="ejecting";}else p["status"]=flag(p,"guidanceFailed")?"disabled":kkv_ai_enabled(p)?"guided":"manual";}
        p["irLocked"]=false;
        if(guided&&motor_clear&&!flag(p,"guidanceFailed")&&number(p,"remainingDvMS")>0&&kkv_ai_enabled(p)) {
            // Lock is optional: uploads use an observed position or solved
            // orbit. Without either, coast until retasked or a real IR return.
            auto* owner=sim.ship(text(p,"ownerId"));bool terminal=flag(p,"seekerAcquired")||text(p,"guidancePhase")=="infrared"||text(p,"guidancePhase")=="terminal";
            bool uploaded=false;
            if(link&&owner&&!terminal){auto observation=kkv_target_observation(sim,text(p,"targetId"),owner->id);if(observation.is_object()){p["targetMemory"]=observation;uploaded=true;}}
            bool memory=p.contains("targetMemory")&&p["targetMemory"].is_object();State goal;if(memory){goal=state_from_json(p["targetMemory"]);goal=coast_at(goal,previous.t);}
            double predictedRange=memory?(position(goal)-position(previous)).length():INFINITY;
            double seekerRange=number(*weapon,"seekerRangeKm",30.);
            if(t.valid&&(!memory||predictedRange<=seekerRange*1.5)){
                auto delta=position(t.state)-position(previous);auto signature=infrared_signature(*sim.catalog,t,previous);
                bool seeker=delta.length()<=seekerRange&&flag(signature,"valid")&&line_of_sight(position(previous),position(t.state),sim.time)&&std::abs(wrap_angle(std::atan2(delta.y,delta.x)-previous.theta))<=PI/2;
                if(seeker){p["irLocked"]=true;p["seekerAcquired"]=true;p["targetMemory"]=signature["state"];p["aimPartId"]=text(signature,"partId");p["aimPowerW"]=number(signature,"powerW");goal=state_from_json(signature["state"]);goal=coast_at(goal,previous.t);terminal=true;memory=true;}
            }
            if(!memory){p["guidancePhase"]="awaiting-target";p["burning"]=false;}else{
            const double range=(position(goal)-position(previous)).length();
            p["guidancePhase"]=flag(p,"irLocked")?(range<1?"terminal":"infrared"):terminal?"inertial":uploaded?"radar":"inertial";
            p["closestKm"]=std::min(number(p,"closestKm",1e12),range);
            acceleration=steer_kkv_intercept(p,previous,goal,*weapon,terminal,dt);
            }
        }else p["burning"]=false;
        if(guided&&motor_clear&&!flag(p,"guidanceFailed")&&!kkv_ai_enabled(p)){
            if(!link){p["commandThrottle"]=0.;p["commandTurn"]=0.;p["commandRcsX"]=0.;p["commandRcsY"]=0.;}
            double fuel=number(p,"remainingDvMS");const double turn=link&&fuel>0?std::clamp(number(p,"commandTurn"),-1.,1.):0.,turn_cost=std::max(.001,number(*weapon,"height")*.25),actual_turn=std::clamp(turn*number(*weapon,"turnRate",.3)*dt,-fuel/turn_cost,fuel/turn_cost),attitude_dv=std::abs(actual_turn)*turn_cost;
            previous.theta=wrap_angle(previous.theta+actual_turn);previous.omega=0;fuel=std::max(0.,fuel-attitude_dv);p["remainingDvMS"]=fuel;p["massKg"]=std::max(number(p,"dryMassKg"),number(p,"massKg")*std::exp(-attitude_dv/(G0*number(p,"ispSeconds",400))));
            const double throttle=link&&fuel>0?std::clamp(number(p,"commandThrottle"),0.,1.):0.;Vec2d rcs{link?std::clamp(number(p,"commandRcsX"),-1.,1.):0.,link?std::clamp(number(p,"commandRcsY"),-1.,1.):0.};if(rcs.length()>1)rcs=rcs/rcs.length();
            const double main_a=number(*weapon,"accelerationMS2")*throttle,rcs_a=number(*weapon,"rcsAccelerationMS2",5);const double requested=(main_a+rcs.length()*rcs_a)*dt,share=requested>0?std::min(1.,fuel/requested):0.;
            acceleration=rotate(Vec2d{main_a,0}+rcs*rcs_a,previous.theta)*(share/1000.);const double delivered=requested*share;
            p["remainingDvMS"]=std::max(0.,fuel-delivered);p["massKg"]=std::max(number(p,"dryMassKg"),number(p,"massKg")*std::exp(-delivered/(G0*number(p,"ispSeconds",400))));p["burning"]=main_a*share>1e-8;p["throttle"]=throttle*share;p["rcsBurning"]=rcs.length()*share>1e-8;p["rcsCommandLocal"]=point_json(rcs*share);
        }
        if(guided&&motor_clear){
            if(std::abs(wrap_angle(previous.theta-start_heading))>1e-12){p["rcsBurning"]=true;p["rcsTurn"]=wrap_angle(previous.theta-start_heading)>0?1.:-1.;}else p["rcsTurn"]=0.;
            if(kkv_ai_enabled(p)&&flag(p,"burning"))p["throttle"]=std::min(1.,acceleration.length()*1000/std::max(1e-9,number(*weapon,"accelerationMS2")));p["actualThrustN"]=number(p,"massKg")*number(*weapon,"accelerationMS2")*number(p,"throttle");
        }
        particle_timer.restart(SystemsHotspot::integration);
        next=(guided&&step_dt>5.&&acceleration.x==0.&&acceleration.y==0.)?conic_state_at(previous,previous.t+step_dt):rk4(previous,step_dt,acceleration);if(kind!="bullet")collision_states[index]=next;
        auto& stored=p["state"];if(stored.size()==7){
            // state_from_json above validated every required field. With seven
            // keys this is exactly the canonical sorted object, so replace its
            // scalar nodes directly instead of seven more map lookups.
            const double values[]={next.omega,next.t,next.theta,next.vx,next.vy,next.x,next.y};size_t field=0;for(auto& value:stored.get_ref<Json::object_t&>())value.second=values[field++];
        }else stored=state_to_json(next);
        particle_timer.restart(SystemsHotspot::contacts);
        double burst_fraction=INFINITY;
        if(guided&&motor_clear&&t.valid&&(kkv_payload_kind(p)=="he"||kkv_payload_kind(p)=="fragment"||kkv_payload_kind(p)=="nuclear")&&number(p,"burstDistanceKm")>0) {
            auto begin=linear_state_at(t.state,previous.t),end=linear_state_at(t.state,next.t);Vec2d relative_start=position(previous)-position(begin),relative_end=position(next)-position(end);
            burst_fraction=ray_circle(relative_start,relative_end-relative_start,{},number(p,"burstDistanceKm"));
        }
        Hit best;
        // These packet fields cannot change while visiting bodies. Contact-skip
        // geometry still runs against the matching body and may clear its flags;
        // continuing/ricocheting rounds take a fresh snapshot on the next pass.
        const auto owner=text(p,"ownerId"),skip_ship=text(p,"contactSkipShipId");const bool ignore_owner=(guided&&!motor_clear&&age<number(p,"launchSafetyTimeoutAgeS",2.))||next.t<number(p,"ownerCollisionGraceUntilS",-INFINITY)||(!flag(p,"allowOwnerCollision")&&age<1);const double radius=number(p,"radiusM",.01);
        visit_projectile_bodies(sim,previous,next,radius,[&](const Ship& ship){if(!ship.crashed&&!(ignore_owner&&ship.id==owner)) {
            auto skip=ship.id==skip_ship?projectile_contact_skip(*sim.catalog,ship,p,previous):std::string{};auto hit=swept_ship_hit(*sim.catalog,ship,previous,next,radius,skip);if(hit.fraction<best.fraction)best=hit;
        }},skip_ship);
        for(const auto& planet:phase_planets){double f=ray_circle(position(previous),position(next)-position(previous),{planet.x,planet.y},planet.r);if(f<best.fraction){best={};best.fraction=f;best.planet=true;}}
        if(guided&&t.projectile&&t.id!=text(p,"id")&&text(*t.projectile,"status")!="spent") {
            auto begin=linear_state_at(t.state,previous.t),end=linear_state_at(t.state,next.t);Vec2d a=position(previous)-position(begin),b=position(next)-position(end);double f=ray_circle(a,b-a,{},(number(p,"radiusM")+number(*t.projectile,"radiusM",.3))/1000);
            if(f<best.fraction){best={};best.fraction=f;best.projectile_id=t.id;}
        } else if(kind=="bullet"||kind=="fragment-piece"){const double packet_radius=number(p,"radiusM");for(const auto& partner:partners)if(partner.index!=index){if(partner.owner==owner)continue;const auto& os=collision_states[partner.index];const double h0=previous.t-os.t,h1=next.t-os.t;const Vec2d a=position(previous)-(position(os)+velocity(os)*h0),b=position(next)-(position(os)+velocity(os)*h1);const double combined_radius=(packet_radius+partner.radius_m)/1000;if(!projectile_pair_may_overlap(a,b,combined_radius))continue;auto& other=sim.projectiles[partner.index];auto status=text_view(other,"status");if(status=="spent"||status=="expired")continue;double f=ray_circle(a,b-a,{},combined_radius);if(f<best.fraction){best={};best.fraction=f;best.projectile_id=text(other,"id");}}}
        if(round)if(auto* optics=FlightOpticalSubscription::for_world(sim))optics->round_segment(p,previous,std::isfinite(best.fraction)?segment_state(previous,next,best.fraction):next);
        if(std::isfinite(burst_fraction)&&burst_fraction<=best.fraction){p["state"]=state_to_json(segment_state(previous,next,burst_fraction));p["age"]=age-step_dt+step_dt*burst_fraction;burst(sim,p,spawned,"proximity");continue;}
        if(!std::isfinite(best.fraction))continue;auto contact=segment_state(previous,next,best.fraction);p["state"]=state_to_json(contact);p["age"]=age-step_dt+step_dt*best.fraction;
        if(kkv_payload_kind(p)=="he"||kkv_payload_kind(p)=="fragment"||kkv_payload_kind(p)=="nuclear"){burst(sim,p,spawned,"impact");continue;}
        if(!best.projectile_id.empty()){if(auto* other=find_projectile(sim,best.projectile_id)){(*other)["state"]=state_to_json(linear_state_at(state_from_json((*other)["state"]),contact.t));(*other)["status"]="spent";projectile_fragments(sim,*other,spawned,12,PI,.045);record_projectile_intercept(sim,p,*other,contact);}p["status"]="spent";if(sim.settings.contains("combatBenchmark"))combat_benchmark_record_event(sim,"projectile-intercept",{{"projectileId",text(p,"id")},{"sourceProjectileId",text(p,"sourceProjectileId")},{"ownerId",text(p,"ownerId")},{"interceptedProjectileId",best.projectile_id}});continue;}
        if(best.planet){p["status"]="spent";continue;}deposit_projectile_impact(sim,p,contact,best,spawned);if(round&&text_view(p,"status")!="spent")continue_ballistic_round(sim,p,next.t,spawned);
    }
    stage_timer.restart(SystemsHotspot::fragment_advance);advance_spawned_fragments(sim,spawned,frame_end,partners);
    stage_timer.restart(SystemsHotspot::cleanup);BallisticRetirement retirement(sim);
    // Candidate positions must be captured before moving any projectile JSON.
    // Pure guided salvos and newborn ballistics never enter the miss test.
    auto needs_candidates=[](const Json& p){const auto kind=text_view(p,"kind");return (kind=="bullet"||kind=="railgun"||kind=="fragment-piece")&&!(number(p,"age")<.35);};
    if(std::any_of(sim.projectiles.begin(),sim.projectiles.end(),needs_candidates)||std::any_of(spawned.begin(),spawned.end(),needs_candidates))retirement.prepare();
    Json survivors=Json::array();auto retain=[&](Json& p){retirement.finish(p);if(text_view(p,"status")!="spent"&&text_view(p,"status")!="expired")survivors.push_back(std::move(p));else record_ballistic_retirement(sim,p);};for(auto& p:sim.projectiles)retain(p);for(auto& p:spawned)retain(p);sim.projectiles=std::move(survivors);
    if(auto* profile=SystemsProfile::current){const auto& counts=body_queries.index.stats();profile->projectile_bounds={{"queries",counts.queries},{"refits",counts.refits},{"fallbacks",counts.fallbacks},{"nodeTests",counts.node_tests},{"bodyCandidates",counts.body_candidates}};}
}
void step_infrared(Simulation& sim,Ship& ship,double dt,bool publish_observation=true) {SystemsHotspotTimer phase_timer(SystemsHotspot::infrared_step);
    Json best={{"signal",false},{"reason","No infrared optical module installed"}};double best_score=-INFINITY,load=0;
    ShipCapabilities fallback;const auto& units=capabilities(*sim.catalog,ship,fallback).infrared;
    if(units.empty()){ship.runtime["infrared"]=std::move(best);ship.runtime["infraredLoadW"]=0.;return;}
    const auto selected_key=ship.ai&&ship.runtime.contains("combatAI")?text(ship.runtime.at("combatAI"),"targetKey"):ship.id==sim.player_id?sim.target_id:ship.target_id;
    auto observed=known_contact(sim,selected_key,ship.id);
    auto t=target(sim,observed.is_null()?std::string{}:selected_key);
    bool locked=t.valid&&can_lock(sim,ship,t)&&lock_requested(ship,t),operable=can_operate(sim,ship);auto crew=crew_factors(*sim.catalog,ship);
    for(const auto& unit:units){auto& p=ship.parts[unit.index];if(!alive(p))continue;const auto& d=*unit.definition;const bool integrated=is_laser_definition(d)&&d.contains("infraredId"),reference=is_infrared_optical_definition(d);double power=integrated?number(d,"infraredPowerW"):number(d,"powerW");
        const bool baseline_served=cheat(sim,ship,"infiniteElectricity")||(ship.runtime.contains("deliveredW")?number(ship.runtime,"deliveredW")+1e-6>=number(ship.runtime,"basePowerW"):available_power(sim,ship)>=power);
        bool operational=active(p)&&operable&&baseline_served;auto pose=integrated?weapon_aim_state(ship,p,d):part_state(ship,p);if(dt>0)p["lastInfraredServoW"]=0;
        auto pivot=reference?laser_world_point(ship,p,infrared_pivot(d)):position(pose);auto delta=position(t.state)-pivot;double range=t.valid?delta.length():0,minimum=number(d,"gimbalMinDeg",-90)*PI/180,maximum=number(d,"gimbalMaxDeg",90)*PI/180;if(reference){const auto limits=infrared_aim_limits(d);minimum=limits[0];maximum=limits[1];}
        double offset=t.valid?wrap_angle(std::atan2(delta.y,delta.x)-pose.theta)*(flag(p,"mirrored")?-1:1):reference?infrared_rest_aim(d):0.;
        if(reference&&t.valid){const auto aperture=rotate(infrared_optical_center(d)-infrared_pivot(d),-infrared_rest_aim(d));offset-=std::asin(clamp(aperture.y/std::max(.000000001,range*1000.),-1.,1.));}
        offset=joint_angle_near_sector(offset,minimum,maximum);const double desired=clamp(offset,minimum,maximum);bool in_sector=offset>=minimum&&offset<=maximum;
        const double previous_infrared_angle=number(p,"infraredAimAngle",reference?infrared_rest_aim(d):0.);
        if(reference)p["infraredAimAngle"]=infrared_clamp_aim(d,number(p,"infraredAimAngle",infrared_rest_aim(d)));
        if(operational&&t.valid){
            if(integrated){
                const bool laser_requested=flag(p,"laserFiring",sim.fire_latched&&ship.id==sim.player_id);
                // An IR-only observation slews the very same optical head.
                // During firing the weapon phase alone advances that joint.
                if(!laser_requested&&dt>0&&in_sector){const auto& laser=spec(*sim.catalog,"lasers",text(d,"laserId"));const double servo=number(laser,"servoPowerW");if(pay_energy(sim,ship,servo*dt,dt)){p["lastInfraredServoW"]=servo;heat_weapon_body(*sim.catalog,p,servo*dt);orient_weapon(sim,ship,p,unit.index,d,laser,position(t.state),dt,"laserAimAngle",1.4,crew.slew);}else operational=false;}
            }else{double turn=number(d,"slewRadS",1.4)*crew.slew*dt;p["infraredAimAngle"]=number(p,"infraredAimAngle",reference?infrared_rest_aim(d):0.)+clamp(desired-number(p,"infraredAimAngle",reference?infrared_rest_aim(d):0.),-turn,turn);}
        }
        if(number(p,"infraredAimAngle",reference?infrared_rest_aim(d):0.)!=previous_infrared_angle)if(auto* geometry=RayGeometryScope::current)geometry->invalidate_part(p);
        if(operational)load+=power;
        // The certified post-weapon pass publishes these observations. All
        // preceding actuator, electrical, thermal and geometry writes still run.
        if(!publish_observation)continue;
        if(integrated){auto optical_center=laser_world_point(ship,p,laser_ir_optical_center(d,number(p,"laserAimAngle")));pose.x=optical_center.x;pose.y=optical_center.y;range=t.valid?(position(t.state)-optical_center).length():0;}
        if(reference){const auto optical_center=laser_world_point(ship,p,infrared_optical_center(d,number(p,"infraredAimAngle",infrared_rest_aim(d))));pose.x=optical_center.x;pose.y=optical_center.y;range=t.valid?(position(t.state)-optical_center).length():0;}
        const bool own_occluded=(integrated||reference)&&operational&&locked&&std::isfinite(ray_ship(*sim.catalog,ship,position(pose),position(t.state),0,text(p,"id")).fraction);
        // Exact own-hull occlusion means this aperture has no target radiance
        // measurement. Publish unknown, never a fabricated zero temperature.
        // The existing physical ray and actuator/energy calculations still run.
        auto thermal=own_occluded?Json{{"valid",false},{"unknown",true},{"reason","Own hull blocks infrared optics"}}:
            operational&&t.valid?infrared_signature(*sim.catalog,t,pose,number(d,"minSignal",.0001)):Json{{"valid",false}};
        std::string reason="Infrared image acquired";
        if(!active(p))reason="Infrared lens disabled or failed";else if(!operational)reason="Infrared control or power unavailable";else if(t.valid&&!line_of_sight(position(pose),position(t.state),sim.time))reason="Infrared target occluded by planet";else if(own_occluded)reason="Own hull blocks infrared optics";else if(!t.valid||!locked)reason="Lock an enemy or incoming projectile target";else if(!in_sector)reason="Target outside infrared mechanical traverse";else if(std::abs(number(p,integrated?"laserAimAngle":"infraredAimAngle")-desired)>.025)reason="Infrared lens slewing";else if(!flag(thermal,"valid"))reason="Target infrared radiation below detection floor";
        bool visible=reason=="Infrared image acquired";double attenuation=1/(1+std::pow(range/std::max(.001,number(d,"falloffKm",120)),2));double resolution=clamp(std::round(number(d,"resolutionPixels",320)/(1+range/std::max(.001,number(d,"angularFalloffKm",80)))),4,number(d,"resolutionPixels",320));
        double rank=(visible?1e6:0)+(operational?1e5:0)+(in_sector?1e4:0)+resolution+attenuation;
        if(rank>best_score){best_score=rank;best={{"signal",visible},{"partId",text(p,"id")},{"targetId",t.key},{"distanceKm",range},{"attenuation",attenuation},{"resolution",resolution},{"radiantSignal",own_occluded?Json():Json(number(thermal,"signal"))},{"thermal",thermal},{"moduleName",text(d,"name",text(d,"id"))},{"gimbalRangeDeg",(maximum-minimum)*180/PI},{"desiredAngle",desired},{"integratedLaser",integrated},{"opticalCenter",point_json(position(pose))},{"rotationCenter",point_json(pivot)},{"headingRad",pose.theta+(flag(p,"mirrored")?-1:1)*number(p,integrated?"laserAimAngle":"infraredAimAngle")},{"reason",reason}};}
    }
    if(publish_observation)ship.runtime["infrared"]=std::move(best);ship.runtime["infraredLoadW"]=load;
}
bool enemy_ai_eligible(const Ship& ship) {
    if(is_orbital_debris(ship))return false;
    static const Json empty=Json::object();auto found=ship.runtime.find("combatAI");const auto& ai=found==ship.runtime.end()?empty:*found;
    if(text(ai,"shipClass")=="tanker")return false;
    if(flag(ai,"eligible"))return true;
    auto origin=text(ship.runtime,"origin");
    if(origin.size()!=17||origin.rfind("orbit-",0)!=0||origin[14]!='-'||(origin[15]!='e'&&origin[15]!='m')||origin[16]<'1'||origin[16]>'3')return false;
    return std::all_of(origin.begin()+6,origin.begin()+14,[](char c){return c>='0'&&c<='9'||c>='a'&&c<='f';});
}
void stop_enemy_ai(Simulation& sim,Ship& ship,const std::string& reason,bool retain_hostile=true) {
    auto& ai=ship.runtime["combatAI"];if(!ai.is_object())ai=Json::object();
    ai["active"]=false;ai["disabled"]=true;ai["phase"]="neutral";ai["reason"]=reason;ai["locked"]=false;
    ship.ai=false;ship.runtime["autonomous"]=false;ship.runtime["mode"]="manual";ship.runtime["commandThrottle"]=0;ship.runtime["turn"]=0;ship.runtime["rcsAxial"]=0;ship.runtime["rcsLateral"]=0;ship.runtime.erase("desiredAngle");
    if(ship.runtime.contains("friendlyAIProxy")){ship.runtime["friendlyAIProxy"]["enabled"]=false;ship.runtime["friendlyAIProxy"]["reason"]=reason;}
    if(auto plan=ship.runtime.find("maneuverPlan");plan!=ship.runtime.end()&&flag(*plan,"active")){
        (*plan)["active"]=false;(*plan)["status"]=reason;
        if(ship.id==sim.player_id){sim.executing=false;sim.engine_latched=false;}
    }
    if(ship.runtime.contains("rendezvous")&&ship.runtime["rendezvous"].is_object()&&flag(ship.runtime["rendezvous"],"active"))cancel_rendezvous(sim,ship.id,reason);
    for(auto& p:ship.parts){p["gunFiring"]=false;p["laserFiring"]=false;p["lastGunPowerW"]=0;p["lastLaserPowerW"]=0;p["lastLaserOpticalW"]=0;p["lastLaserWasteHeatW"]=0;}
    if(!retain_hostile)ship.faction=text(ship.runtime,"factionBeforeHostile","neutral");
    sim.event("AI stopped: "+ship.id+" / "+reason);
}
void activate_enemy_ai(Simulation& sim,Ship& ship,const Json& profile) {
    double now=sim.time,reaction=number(profile,"reactionS",.65);auto& ai=ship.runtime["combatAI"];if(!ai.is_object())ai=Json::object();
    ai["eligible"]=true;ai["active"]=true;ai["autonomous"]=true;ai["disabled"]=false;ai["phase"]="positioning";ai["targetKey"]="";ai["startedAtS"]=now;ai["readyToAttackS"]=now+reaction*2;ai["nextLaunchS"]=now+reaction*2;ai["nextDefenseS"]=now;ai["nextPursuitS"]=now;ai["nextDecisionS"]=now;ai["nextAssessS"]=now;ai["launchedIds"]=Json::array();ai["defendedIds"]=Json::array();ai["reason"]="Autonomous target acquisition";ai["locked"]=false;
    if(ship.faction!="enemy")ship.runtime["factionBeforeHostile"]=ship.faction;
    ship.ai=true;ship.faction="enemy";ship.runtime["autonomous"]=true;
    sim.event("Military patrol enters combat: "+ship.id);
}
struct IncomingThreat {std::string key,id;State state;double distance=0,time=0,closest=0;bool warned=false;bool fitted=false;bool approaching=true;};
// Radar contacts publish measured positions. Until two observations yield a
// velocity fit, assume co-motion; a single return cannot reveal orbital speed.
State ai_observed_state(const Ship& observer,const Json& contact,bool& has_velocity) {
    State measured=state_from_json(contact.at("state"));
    const Json* fit=nullptr;
    if(auto tracks=observer.runtime.find("sensorTracks");tracks!=observer.runtime.end()){
        const auto track=tracks->find(text(contact,"key"));
        if(track!=tracks->end()&&track->contains("fit"))fit=&track->at("fit");
    }
    if(!fit&&flag(contact,"orbitReady")&&contact.contains("orbit"))fit=&contact.at("orbit");
    has_velocity=fit!=nullptr;
    measured.vx=fit?number(*fit,"vx"):observer.state.vx;
    measured.vy=fit?number(*fit,"vy"):observer.state.vy;
    return measured;
}

struct TacticalPicture {
    std::vector<IncomingThreat> threats;
    Target chosen;
    bool tracking=false;
    bool velocity_known=false;
};

TacticalPicture ai_picture(Simulation& sim,const Ship& ship,const std::string& previous) {
    TacticalPicture picture;
    const auto radar=ship.runtime.find("radar");
    if(radar==ship.runtime.end()||!flag(*radar,"online")||!radar->contains("contacts"))return picture;
    double best=INFINITY;
    for(const auto& contact:radar->at("contacts")){
        const bool debris=text_view(contact,"kind")=="debris";
        if((!debris&&!flag(contact,"enemy"))||flag(contact,"passiveOnly")||flag(contact,"stale")||!contact.contains("state"))continue;
        bool fitted=false;
        State observed=ai_observed_state(ship,contact,fitted);
        const Vec2d displacement=position(observed)-position(ship.state);
        const Vec2d relative=velocity(observed)-velocity(ship.state);
        const double distance=displacement.length();
        const double v2=relative.dot(relative);
        const double tca=v2>1e-14?clamp(-displacement.dot(relative)/v2,0.,90.):90.;
        const double closest=(displacement+relative*tca).length();
        const auto id=text(contact,"id"),key=text(contact,"key");
        if(text_view(contact,"kind")=="missile"){
            if(!flag(contact,"lockable"))continue;
            const bool warned=flag(contact,"incoming");
            if(!warned&&!(fitted&&closest<.3&&tca<60.))continue;
            const double closing_speed=fitted?(-displacement.dot(relative)/std::max(distance,1e-9)):0.;
            const bool approaching=!fitted||closing_speed>-.12||distance<.8;
            // A close incoming warning still warrants defense before its orbit
            // is fitted. Use the measured bearing for that initial maneuver.
            const bool close_warning=warned&&distance<2.&&(!fitted||v2<=1e-14);
            const double effective_time=close_warning?2.:(warned&&!fitted&&distance<35.?clamp(distance/1.5,2.,22.):tca);
            picture.threats.push_back({key,id,observed,distance,effective_time,close_warning?0.:closest,warned,fitted,approaching});
            continue;
        }
        if(!debris&&text_view(contact,"kind")!="ship")continue;
        auto* other=sim.ship(id);
        const auto adversary=ship.faction=="friendly"?"enemy":"friendly";
        if(!other||other->crashed)continue;
        if(debris){
            if(!is_orbital_debris(*other)||text(other->runtime,"orbitalDebrisOriginFaction")!=adversary)continue;
            if(picture.chosen.ship&&!is_orbital_debris(*picture.chosen.ship))continue;
        }else{
            if(other->faction!=adversary)continue;
            if(picture.chosen.ship&&is_orbital_debris(*picture.chosen.ship))best=INFINITY;
        }
        // Rank observable near-term passes and stable locks. The player's
        // identity and the target's hidden equipment/health are irrelevant.
        double score=.65*distance+.35*closest;
        if(key==previous)score*=.85;
        if(flag(contact,"illuminating"))score*=.8;
        if(score>best||(score==best&&picture.chosen.valid&&key>=picture.chosen.key))continue;
        best=score;
        picture.chosen={id,key,id,observed,other,nullptr,true};
        picture.tracking=flag(contact,"lockable");
        picture.velocity_known=fitted;
    }
    std::sort(picture.threats.begin(),picture.threats.end(),[](const auto& a,const auto& b){
        return std::tie(a.time,a.closest,a.key)<std::tie(b.time,b.closest,b.key);
    });
    return picture;
}

std::string ai_sensor_aim_part(const Ship& ship,const std::string& key) {
    const auto optical=ship.runtime.find("infrared");
    if(optical==ship.runtime.end()||!flag(*optical,"signal")||text(*optical,"targetId")!=key)return {};
    auto thermal=optical->find("thermal");
    return thermal!=optical->end()&&flag(*thermal,"valid")?text(*thermal,"partId"):"";
}
Json ai_attack_window(const Ship& ship,const Target& target) {
    State own=ship.state,goal=target.state;double best=INFINITY,at=0;
    for(double elapsed=0;elapsed<=600;elapsed+=40){double distance=(position(goal)-position(own)).length();if(distance<best&&line_of_sight(position(own),position(goal),own.t)){best=distance;at=elapsed;}own=rk4(own,40);goal=rk4(goal,40);}
    return {{"distanceKm",std::isfinite(best)?best:1e9},{"timeS",at}};
}
double rcs_torque(Catalog&,const Ship&);
bool ai_assigned_route(const Ship& ship) {
    auto plan=ship.runtime.find("maneuverPlan"),route=ship.runtime.find("rendezvous");
    return (plan!=ship.runtime.end()&&flag(*plan,"active"))||
           (route!=ship.runtime.end()&&flag(*route,"active")&&!flag(*route,"tacticalAI"));
}

bool friendly_ship_in_corridor(const Simulation& sim,const Ship& ship,Vec2d origin,Vec2d dir,double max_dist_km,double margin_m) {
    const double dir_len=dir.length();
    if(dir_len<1e-9||max_dist_km<=0.)return false;
    const Vec2d unit=dir/dir_len;
    for(const auto& other:sim.ships){
        if(other.id==ship.id||other.crashed||!allied_hull(ship,other))continue;
        const Vec2d rel=position(other.state)-origin;
        const double proj=rel.dot(unit);
        if(proj<=0.||proj>=max_dist_km)continue;
        const double clearance_km=(number(other.stats,"collisionRadius",number(other.stats,"radius",20.))+margin_m)/1000.;
        if(std::abs(cross(rel,unit))<clearance_km)return true;
    }
    return false;
}

int first_loaded_vls_cell(const Catalog& catalog,const Json& part) {
    const int cells=int(number(part,"cellCount",1));
    auto normalized=part;
    normalize_vls_loadout(catalog,normalized,catalog.parts.at(text(part,"typeId")));
    const auto& slots=normalized["ammoSlots"];
    for(int i=0;i<cells&&size_t(i)<slots.size();++i)if(slots[i].get<bool>())return i;
    return -1;
}

bool kkv_ejection_friendly_safe(const Simulation& sim,const Ship& ship,const Json& part,const Json& def,int cell) {
    if(cell<0)return false;
    const auto release=kkv_release(ship,part,def,cell);
    const Vec2d origin=position(release.state);
    for(const auto& other:sim.ships){
        if(other.id==ship.id||other.crashed||!allied_hull(ship,other))continue;
        const double safe_r=(number(other.stats,"collisionRadius",number(other.stats,"radius",20.))+100.)/1000.;
        if((position(other.state)-origin).length()<std::max(.18,safe_r))return false;
    }
    return !friendly_ship_in_corridor(sim,ship,origin,release.normal,.8,120.);
}

bool kkv_target_friendly_safe(const Simulation& sim,const Ship& ship,Vec2d target_pos,const std::string& warhead_id,double pulse_falloff_km) {
    const bool is_nuke=warhead_id=="nuclear";
    const bool is_area=warhead_id=="fragment"||warhead_id=="he";
    const double blast_safe_km=is_nuke?std::max(12.,pulse_falloff_km*2.2):(is_area?1.2:.30);
    for(const auto& other:sim.ships){
        if(other.crashed)continue;
        const bool is_self=other.id==ship.id;
        if(!is_self&&!allied_hull(ship,other))continue;
        if(is_self&&!is_nuke)continue;
        const double dist=(position(other.state)-target_pos).length();
        if(dist<blast_safe_km)return false;
    }
    const Vec2d to_target=target_pos-position(ship.state);
    const double range_km=to_target.length();
    if(range_km>1e-6&&range_km<6.&&friendly_ship_in_corridor(sim,ship,position(ship.state),to_target,range_km,140.))return false;
    return true;
}

double compute_line_abreast_offset(const Simulation& sim,const Ship& ship,double stand_off_km,int& slot_out,int& count_out) {
    std::vector<std::string> group;
    group.reserve(8);
    for(const auto& other:sim.ships){
        if(other.crashed||is_orbital_debris(other))continue;
        if(other.id!=ship.id&&!allied_hull(ship,other))continue;
        if((position(other.state)-position(ship.state)).length()>150.)continue;
        group.push_back(other.id);
    }
    std::sort(group.begin(),group.end());
    count_out=static_cast<int>(group.size());
    slot_out=0;
    for(int i=0;i<count_out;++i)if(group[size_t(i)]==ship.id){slot_out=i;break;}
    if(count_out<2)return 0.;
    const double spacing_km=clamp(std::max(1.5,stand_off_km*.22),1.5,6.0);
    return (double(slot_out)-.5*double(count_out-1))*spacing_km;
}

bool own_hull_occludes_local_segment(const std::vector<PartHull>& hulls,std::string_view skip_part,Vec2d local_a,Vec2d local_b,double radius_m) {
    const Vec2d movement=local_b-local_a;
    const double pad=std::max(0.,radius_m)+1e-6;
    for(const auto& entry:hulls){
        if(!segment_box(local_a,movement,entry.min_x-pad,entry.min_y-pad,entry.max_x+pad,entry.max_y+pad))continue;
        const auto& p=*entry.part;
        if(!alive(p)||text_view(p,"id")==skip_part)continue;
        for(const auto& poly:entry.polygons){
            if(poly.size()<3)continue;
            if(polygon_contains(poly,local_a))return true;
            if(radius_m>0){
                for(size_t i=0;i<poly.size();++i){
                    const auto a0=poly[i],edge=poly[(i+1)%poly.size()]-a0;
                    const double u=clamp((local_a-a0).dot(edge)/std::max(1e-20,edge.dot(edge)),0.,1.);
                    const auto gap=local_a-(a0+edge*u);
                    if(gap.dot(gap)<=radius_m*radius_m)return true;
                }
            }
            for(size_t i=0;i<poly.size();++i){
                const Vec2d p0=poly[i],p1=poly[(i+1)%poly.size()],edge=p1-p0;
                Vec2d n{edge.y,-edge.x};
                n=n/std::max(1e-20,n.length());
                const auto offset=p0+n*radius_m;
                const double determinant=cross(movement,edge);
                if(std::abs(determinant)>EPS){
                    const double t=cross(offset-local_a,edge)/determinant;
                    const double u=cross(offset-local_a,movement)/determinant;
                    if(t>=0&&t<=1&&u>=0&&u<=1)return true;
                }
                if(radius_m>0&&std::isfinite(ray_circle(local_a,movement,p0,radius_m)))return true;
            }
        }
    }
    return false;
}

struct WeaponArcGoal {
    const Json* def=nullptr;
    std::string_view skip_id;
    bool laser=false;
    bool is_ciws=false;
    bool defense=false;
    bool mirrored=false;
    double part_angle=0;
    double minimum=-PI;
    double maximum=PI;
    double axis_corr=0;
    double muzzle_reach=0.57;
    double radius_m=.02;
    Vec2d part_xy{};
    Vec2d local_pivot{};
    double aim_world=0;
    double weight=1;
    double center_heading=0;
};

struct HeadingArcScore {
    double score=-1e18;
    int unblocked_count=0;
    double unblocked_weight=0;
};

HeadingArcScore evaluate_weapon_heading(const Ship& ship,const std::vector<PartHull>& hulls,
                                        const std::vector<WeaponArcGoal>& goals,double cand_theta,double ray_span_m,
                                        bool has_enemy_bearing,double enemy_bearing) {
    HeadingArcScore out{};
    out.score=0.;
    for(const auto& g:goals){
        double desired=wrap_angle(g.aim_world-cand_theta-g.part_angle);
        if(g.mirrored)desired=-desired;
        desired-=g.axis_corr;
        desired=joint_angle_near_sector(desired,g.minimum,g.maximum);
        if(desired<g.minimum-1e-6||desired>g.maximum+1e-6)continue;

        const double local_angle=g.aim_world-cand_theta;
        const Vec2d local_dir{std::cos(local_angle),std::sin(local_angle)};
        Vec2d local_muzzle;
        if(g.laser){
            Vec2d moff=laser_muzzle(*g.def,desired);
            if(g.mirrored)moff.y=-moff.y;
            local_muzzle=g.part_xy+rotate(moff,g.part_angle);
        }else if(g.is_ciws){
            Vec2d moff=ciws_muzzle(*g.def,desired);
            if(g.mirrored)moff.y=-moff.y;
            local_muzzle=g.part_xy+rotate(moff,g.part_angle);
        }else{
            local_muzzle=g.part_xy+local_dir*g.muzzle_reach;
        }
        if(own_hull_occludes_local_segment(hulls,g.skip_id,g.local_pivot,local_muzzle,g.radius_m))continue;
        if(own_hull_occludes_local_segment(hulls,g.skip_id,local_muzzle,local_muzzle+local_dir*ray_span_m,g.radius_m+.06))continue;

        ++out.unblocked_count;
        out.unblocked_weight+=g.weight;
        out.score+=g.weight;
        // Prefer headings with comfortable angular clearance and centered gimbal travel
        // so barrel offsets, turret slew and spread never clip own hull edges.
        const Vec2d left_dir{std::cos(local_angle+.14),std::sin(local_angle+.14)};
        const Vec2d right_dir{std::cos(local_angle-.14),std::sin(local_angle-.14)};
        if(!own_hull_occludes_local_segment(hulls,g.skip_id,local_muzzle,local_muzzle+left_dir*ray_span_m,g.radius_m+.03)&&
           !own_hull_occludes_local_segment(hulls,g.skip_id,local_muzzle,local_muzzle+right_dir*ray_span_m,g.radius_m+.03)){
            out.score+=g.weight*.35;
        }
        const double mid=(g.minimum+g.maximum)*.5;
        out.score+=g.weight*.08*std::cos(desired-mid);
    }
    if(has_enemy_bearing){
        // Prefer a 45-degree bow-angled combat posture toward the enemy: slopes
        // forward armor, shields rear main engines, centers phased-array beams,
        // unmasks engaged flank weapons, and keeps main thrust 45 deg from lateral evade.
        const double bow_off=std::abs(wrap_angle(cand_theta-enemy_bearing));
        const double dev45=bow_off-PI*.25;
        out.score+=.85*std::exp(-(dev45*dev45)/(.42*.42));
        if(bow_off>2.25)out.score-=.45;
    }
    const double slew=std::abs(wrap_angle(cand_theta-ship.state.theta));
    out.score-=.12*slew;
    return out;
}

void step_ai(Simulation& sim,Ship& ship,double) {
    if(flag(sim.settings,"scenarioInitializing")||is_orbital_debris(ship))return;
    const bool friendly_proxy=friendly_ai_proxy_enabled(ship);
    if(ship.faction=="friendly"&&!friendly_proxy)return;
    if(!friendly_proxy&&!enemy_ai_eligible(ship))return;
    auto& ai=ship.runtime["combatAI"];
    if(!ai.is_object())ai=Json::object();
    if(flag(ai,"disabled"))return;
    const double now=sim.time;
    const bool was_active=flag(ai,"active");
    const bool tactical=flag(ship.runtime,"aiCombatEnabled",true);
    const bool weapons_enabled=flag(ship.runtime,"aiWeaponsEnabled",true);
    // Fire permissions leave hardware, targeting, navigation and resource scans
    // intact. Missing fields preserve the normal AI's full weapon repertoire.
    const auto permission=ship.runtime.find("aiWeaponPermissions");
    auto permits=[&](const char* kind){return permission==ship.runtime.end()||!permission->is_object()||flag(*permission,kind,true);};
    const bool gun_allowed=permits("gun"),laser_allowed=permits("laser"),kkv_allowed=permits("kkv");
    const bool planning=flag(ship.runtime,"aiPlanningEnabled",true);
    auto active_route=ship.runtime.find("rendezvous");
    if((!planning||!tactical)&&active_route!=ship.runtime.end()&&flag(*active_route,"active")&&flag(*active_route,"tacticalAI"))
        cancel_rendezvous(sim,ship.id,"Autonomous pursuit disabled");
    if(!tactical)ai.erase("evadeUntilS");
    if(ship.crashed||!has_controller(*sim.catalog,ship)||!has_power(sim,ship)){
        if(was_active)stop_enemy_ai(sim,ship,ship.crashed?"Ship destroyed":!has_controller(*sim.catalog,ship)?"Controller disabled":"Electrical power lost",true);
        return;
    }
    // Permissions and usable-hardware checks must run between decision ticks.
    // Candidate membership belongs to the existing query-scoped capability
    // cache, while only an actual decision needs temporary selection vectors.
    const bool decision_due=!(now<number(ai,"nextDecisionS"));
    bool usable_weapon=false;
    std::vector<Json*> weapons,guns;
    ShipCapabilities fallback;
    for(const auto& unit:capabilities(*sim.catalog,ship,fallback).ai_weapons){
        const auto& d=*unit.definition;auto& p=ship.parts[unit.index];
        if((!weapons_enabled||!laser_allowed)&&d.contains("laserId"))p["laserFiring"]=false;
        if((!weapons_enabled||!gun_allowed)&&d.contains("gunId"))p["gunFiring"]=false;
        if(!active(p)||(!d.contains("laserId")&&(!d.contains("gunId")&&!d.contains("weaponId")||number(p,"ammo")<1)))continue;
        usable_weapon=true;
        if(decision_due){weapons.push_back(&p);if(d.contains("gunId"))guns.push_back(&p);}
    }
    const bool assigned=ai_assigned_route(ship);
    if(!usable_weapon&&!friendly_proxy){if(was_active)stop_enemy_ai(sim,ship,"Usable weapons depleted or destroyed");return;}
    if(!decision_due)return;
    const auto level=ai_difficulty(sim,ship);
    const auto& profile=sim.catalog->weapons.at("difficulties").at(level);
    const double reaction=number(profile,"reactionS",.65);
    uint32_t ship_slot=2166136261u;
    for(unsigned char c:ship.id)ship_slot=(ship_slot^c)*16777619u;
    const auto previous=text(ai,"targetKey");
    auto picture=ai_picture(sim,ship,previous);
    if(weapons.empty())picture.chosen={};
    const auto& chosen=picture.chosen;
    const auto& threats=picture.threats;
    const std::string key=chosen.key;
    ai["difficulty"]=level;
    // Stagger multi-ship AI decision ticks smoothly across frames to prevent frame-time spikes.
    const double phase_jitter=ai.contains("decisionStaggered")?0.:double(ship_slot%16)*(reaction/16.);
    ai["decisionStaggered"]=true;
    ai["nextDecisionS"]=now+reaction+phase_jitter;
    if(weapons.empty()&&threats.empty()){
        ai["phase"]=assigned?"navigation":"hold";
        ai["reason"]=assigned?"Executing assigned route":"Friendly pilot: attitude hold / coast";
        ai["locked"]=false;ai["targetKey"]="";ship.runtime["automaticRadarLockKey"]="";
        if(!assigned){ship.target_id.clear();ship.runtime["mode"]="hold";ship.runtime["desiredAngle"]=ship.hold_angle;ship.runtime["commandThrottle"]=0.;}
        return;
    }
    if(!was_active){
        if(!chosen.valid&&threats.empty()){ai["contactSinceS"]=-1;ai["targetKey"]="";ai["reason"]="Patrol: no valid radar contact";return;}
        if(chosen.valid&&previous!=key){ai["targetKey"]=key;ai["contactSinceS"]=now;}
        ai["reason"]="Contact acquired: building attack solution";
        if(threats.empty()&&now-number(ai,"contactSinceS",now)<number(profile,"aggressionS",8))return;
        activate_enemy_ai(sim,ship,profile);
        ai["nextDecisionS"]=now+reaction+phase_jitter;
    }
    // Scan own loaded KKV delta-v and nuclear/conventional stock once per decision.
    double best_kkv_dv=0.,best_kkv_max_age=3600.;
    int non_nuclear_attack_ammo=0,nuclear_ammo=0;
    for(auto* p:weapons){
        const auto& d=sim.catalog->definition(*p);
        if(!d.contains("weaponId"))continue;
        const int ammo=int(number(*p,"ammo"));
        if(ammo<=0)continue;
        const auto wspec=kkv_spec(*sim.catalog,d);
        const bool is_nuke=kkv_warhead_id(*p)=="nuclear";
        if(is_nuke)nuclear_ammo+=ammo;
        else if(text_view(d,"weaponId")!="small")non_nuclear_attack_ammo+=ammo;
        if(!is_nuke||non_nuclear_attack_ammo==0){
            best_kkv_dv=std::max(best_kkv_dv,number(wspec,"dvMS",6000.));
            best_kkv_max_age=std::max(best_kkv_max_age,number(wspec,"maxAgeS",3600.));
        }
    }
    const Vec2d to_chosen=chosen.valid?(position(chosen.state)-position(ship.state)):Vec2d{};
    const double distance=chosen.valid?to_chosen.length():INFINITY;
    const Vec2d rel_v_chosen=chosen.valid?(velocity(chosen.state)-velocity(ship.state)):Vec2d{};
    const double relative_speed=chosen.valid?rel_v_chosen.length()*1000.:0.;
    const double closing_ms=(chosen.valid&&distance>1e-9)?(-to_chosen.dot(rel_v_chosen)/distance*1000.):0.;
    const double lateral_v_ms=std::sqrt(std::max(0.,relative_speed*relative_speed-closing_ms*closing_ms));
    const double nominal_range_km=number(profile,"rangeKm",350.);
    const double kkv_boost_ms=best_kkv_dv>0.?clamp(best_kkv_dv*.42,600.,2600.):0.;
    const double eff_closing_ms=std::max(280.,closing_ms+kkv_boost_ms);
    const double est_kkv_tof_s=std::isfinite(distance)?(distance*1000./eff_closing_ms):INFINITY;
    const double required_intercept_dv=lateral_v_ms*1.12+std::max(0.,-closing_ms)+kkv_boost_ms+450.;
    const double kkv_dv_margin=required_intercept_dv>1.?best_kkv_dv/required_intercept_dv:0.;
    const double bvr_mult=level=="extreme"?3.5:level=="hard"?2.8:level=="normal"?2.2:1.0;
    const double bvr_max_tof=level=="extreme"?1800.:level=="hard"?1400.:level=="normal"?950.:0.;
    const double bvr_min_margin=level=="extreme"?1.15:level=="hard"?1.25:level=="normal"?1.35:99.;
    const bool beyond_range_attack=chosen.valid&&picture.velocity_known&&best_kkv_dv>0.&&bvr_mult>1.01&&
        distance>nominal_range_km&&distance<=nominal_range_km*bvr_mult&&
        est_kkv_tof_s<=std::min(bvr_max_tof,best_kkv_max_age*.55)&&
        kkv_dv_margin>=bvr_min_margin&&
        line_of_sight(position(ship.state),position(chosen.state),now);
    const bool attack=chosen.valid&&now>=number(ai,"readyToAttackS")&&(distance<=nominal_range_km||beyond_range_attack);
    ai["bestKkvDvMS"]=best_kkv_dv;
    ai["requiredInterceptDvMS"]=std::isfinite(required_intercept_dv)?required_intercept_dv:0.;
    ai["beyondRangeAttack"]=beyond_range_attack;
    ai["targetKey"]=key;ai["targetId"]=key;ai["locked"]=picture.tracking;
    ship.runtime["automaticRadarLockKey"]=picture.tracking?key:"";
    if(!assigned)ship.target_id=key;
    const auto route=ship.runtime.find("rendezvous");
    bool pursuing=route!=ship.runtime.end()&&flag(*route,"active")&&flag(*route,"tacticalAI");
    if(pursuing&&text(*route,"targetKey")!=key){cancel_rendezvous(sim,ship.id,"Tactical radar contact changed");pursuing=false;}
    if(!chosen.valid){
        ai["aimPartId"]="";ai["phase"]=assigned?"navigation":threats.empty()?"acquire":"defense";
        ai["reason"]=assigned?"Executing assigned route":"Awaiting measured radar contact";
        if(!assigned){ship.runtime["commandThrottle"]=0.;ship.runtime["mode"]="hold";ship.runtime["desiredAngle"]=ship.hold_angle;}
    }else{
        ai["aimPartId"]=flag(profile,"aimParts")?ai_sensor_aim_part(ship,key):"";
        if(tactical&&planning&&!assigned&&(previous!=key||now>=number(ai,"nextAssessS"))){
            // Strategic planning is slower than weapon decisions and operates
            // on measured orbital fits. A new contact can be fired on earlier.
            ai["nextAssessS"]=now+(flag(profile,"coordination")?6.:10.);
            double range=0.;
            for(auto* p:weapons){
                const auto& d=sim.catalog->definition(*p);
                if(d.contains("weaponId"))continue;
                const bool laser=d.contains("laserId");
                const auto& w=spec(*sim.catalog,laser?"lasers":"guns",text(d,laser?"laserId":"gunId"));
                if(!weapon_thermal_protected(*p,d,w))range=std::max(range,number(w,"rangeKm"));
            }
            if(range==0.)range=nominal_range_km;
            const double stand_off=clamp(number(profile,"standOffFactor",.55)*std::min(range,nominal_range_km),.3,100.);
            ai["standOffKm"]=stand_off;
            int formation_slot=0,formation_size=1;
            const double formation_lateral=compute_line_abreast_offset(sim,ship,stand_off,formation_slot,formation_size);
            ai["formation"]=formation_size>=2?"line-abreast":"single";
            ai["formationSlot"]=formation_slot;
            ai["formationSize"]=formation_size;
            ai["formationLateralKm"]=formation_lateral;
            if(picture.velocity_known&&(previous!=key||now>=number(ai,"nextWindowAtS",-1e9))){
                const auto window=ai_attack_window(ship,chosen);
                ai["windowDistanceKm"]=window.at("distanceKm");ai["windowTimeS"]=window.at("timeS");
                ai["nextWindowAtS"]=now+12.;
            }else if(!picture.velocity_known){ai.erase("windowDistanceKm");ai.erase("windowTimeS");}
            const bool valid_orbit=picture.velocity_known&&target_orbit_available(sim,key,ship.id);
            bool formation_misaligned=false;
            if(formation_size>=2&&distance<25.){
                const Vec2d los=distance>1e-9?to_chosen/distance:Vec2d{1,0};
                const Vec2d trans{-los.y,los.x};
                const Vec2d desired_pos=position(chosen.state)-los*stand_off+trans*formation_lateral;
                formation_misaligned=(desired_pos-position(ship.state)).length()>.85;
            }
            const bool in_range=!formation_misaligned&&distance<=range*.85&&distance>=stand_off*.6&&relative_speed<50.;
            const bool coasting_pass=!formation_misaligned&&valid_orbit&&number(ai,"windowTimeS")>0&&number(ai,"windowTimeS")<=120&&number(ai,"windowDistanceKm")<range*.75;
            const double dv=sim.remaining_dv(ship);
            if(!ai.contains("reserveDvMS"))ai["reserveDvMS"]=std::min(dv*.2,150.);
            ai["availableDvMS"]=dv;
            const bool kkv_standoff_viable=best_kkv_dv>0.&&kkv_dv_margin>=1.4&&
                (beyond_range_attack||(distance<=nominal_range_km&&dv<std::max(450.,relative_speed*1.35)));
            if(!valid_orbit||in_range||coasting_pass){
                if(pursuing){cancel_rendezvous(sim,ship.id,"Coast through measured firing window");pursuing=false;}
                ai["strategy"]=valid_orbit?(coasting_pass?"coast-to-intercept":"hold-range"):"await-orbit-fit";
            }else if(kkv_standoff_viable&&!formation_misaligned){
                if(pursuing){cancel_rendezvous(sim,ship.id,"Conserving ship delta-v for KKV orbital strike");pursuing=false;}
                ai["strategy"]=beyond_range_attack?"bvr-kkv-standoff":"kkv-dv-conserve";
            }else{
                const bool reserve=dv<=number(ai,"reserveDvMS")+1.;
                const bool opposite=primary_body(ship.state)==primary_body(chosen.state)&&
                    number(orbital_elements(ship.state,primary_body(ship.state)),"h")*number(orbital_elements(chosen.state,primary_body(chosen.state)),"h")<0;
                const bool unfundable=relative_speed>std::max(0.,dv-number(ai,"reserveDvMS"));
                if(reserve||(unfundable&&!opposite)){
                    if(pursuing){cancel_rendezvous(sim,ship.id,"Preserving maneuver reserve");pursuing=false;}
                    ai["strategy"]="conserve-delta-v";
                }else{
                    ai["strategy"]=opposite&&unfundable?"counter-pass":(formation_size>=2?"line-abreast-rendezvous":"rendezvous");
                    if(!pursuing)try{
                        start_rendezvous(sim,ship.id,key,{{"ai",true},{"standOffKm",stand_off},{"orbitMatchOnly",opposite&&unfundable},{"formationLateralKm",formation_lateral}});
                        pursuing=true;
                    }catch(const std::exception& e){ai["navigationReason"]=e.what();}
                    else{
                        ship.runtime["rendezvous"]["standOffKm"]=stand_off;
                        ship.runtime["rendezvous"]["formationLateralKm"]=formation_lateral;
                    }
                }
            }
        }
        ai["phase"]=assigned?"navigation":attack?"attack":"positioning";
        ai["reason"]=assigned?"Executing assigned route":beyond_range_attack?"Beyond-range orbital KKV engagement":attack?"Engaging observed contact":"Waiting for a firing solution";
    }

    const IncomingThreat* urgent=nullptr;
    const double evasion_window=number(profile,"evasionWindowS",flag(profile,"evasion")?18.:0.);
    const double jink_interval=number(profile,"jinkIntervalS",4.5);
    const double ship_radius_km=number(ship.stats,"radius")/1000.;
    if(tactical&&flag(profile,"evasion")&&evasion_window>0.)for(const auto& threat:threats){
        const bool hit_course=threat.approaching&&threat.time<evasion_window&&threat.closest<std::max(.85,ship_radius_km+.60);
        const bool homing_close=threat.warned&&threat.approaching&&
            ((threat.fitted&&threat.time<evasion_window&&threat.distance<55.)||
             (!threat.fitted&&threat.distance<25.));
        if(hit_course||homing_close){urgent=&threat;break;}
    }
    bool under_fire=false;
    if(tactical&&flag(profile,"underFireEvade")&&chosen.valid&&!urgent){
        for(const auto& part:ship.parts)if(part.contains("cppLastImpactS")&&now-number(part,"cppLastImpactS",-1e9)<=2.5){under_fire=true;break;}
    }
    const auto drive=sim.drive(ship);
    const bool has_main_drive=number(drive,"netThrustN")>0.;
    const double local_thrust_angle=has_main_drive?std::atan2(number(drive,"fy"),number(drive,"fx")):0.;
    if((urgent||under_fire)&&!assigned){
        const bool was_evading=now<number(ai,"evadeUntilS",-1e9);
        const bool need_new_leg=!was_evading||now>=number(ai,"evadeJinkAtS",-1e9);
        if(need_new_leg){
            Vec2d approach=urgent
                ?(urgent->fitted&&(velocity(urgent->state)-velocity(ship.state)).length()>.05
                    ?(velocity(urgent->state)-velocity(ship.state))
                    :(position(ship.state)-position(urgent->state)))
                :(position(chosen.state)-position(ship.state));
            if(approach.length()<1e-7)approach=urgent?(position(ship.state)-position(urgent->state)):Vec2d{1,0};
            if(approach.length()<1e-7)approach=Vec2d{1,0};
            const Vec2d approach_dir=approach/approach.length();
            const double approach_angle=std::atan2(approach_dir.y,approach_dir.x);

            const auto planet=body(primary_body(ship.state),ship.state.t);
            const Vec2d radial=position(ship.state)-Vec2d{planet.x,planet.y};
            const double altitude_km=radial.length()-planet.r;
            const bool low_altitude=altitude_km<(primary_body(ship.state)=="earth"?260.:40.);
            const double current_thrust_world=wrap_angle(ship.state.theta+local_thrust_angle);

            auto side_for=[&](double s){return Vec2d{-approach_dir.y*s,approach_dir.x*s};};
            double sign=number(ai,"evadeSign",1.)>=0?1.:-1.;
            if(!was_evading){
                // Start evading toward the lateral hemisphere closest to the current
                // main-engine thrust vector so the main drive can ignite quickly.
                const Vec2d pos_side=side_for(1.),neg_side=side_for(-1.);
                const bool pos_safe=!low_altitude||pos_side.dot(radial)>=0.;
                const bool neg_safe=!low_altitude||neg_side.dot(radial)>=0.;
                if(pos_safe&&!neg_safe)sign=1.;
                else if(neg_safe&&!pos_safe)sign=-1.;
                else{
                    const double err_pos=std::abs(wrap_angle(std::atan2(pos_side.y,pos_side.x)-current_thrust_world));
                    const double err_neg=std::abs(wrap_angle(std::atan2(neg_side.y,neg_side.x)-current_thrust_world));
                    sign=err_pos<=err_neg?1.:-1.;
                }
            }else if(now>=number(ai,"evadeJinkAtS",-1e9)){
                // Only reverse evasion hemisphere after the ship has had time to
                // align and actually deliver a main-engine burn on the current leg.
                const double prev_heading=wrap_angle(number(ai,"evasionAngle",current_thrust_world)-local_thrust_angle);
                const double align_err=std::abs(wrap_angle(prev_heading-ship.state.theta));
                const double leg_elapsed=now-number(ai,"evadeLegStartS",now);
                if(!has_main_drive||align_err<.85||leg_elapsed>=7.5)sign=-sign;
            }
            Vec2d side=side_for(sign);
            // Never jink downward into a planetary atmosphere or low-altitude crash trajectory.
            if(low_altitude&&side.dot(radial)<0){side=side*(-1);sign=-sign;}
            const double evade_angle=std::atan2(side.y,side.x);
            const double target_heading=wrap_angle(evade_angle-local_thrust_angle);
            const double slew_rad=has_main_drive?std::abs(wrap_angle(target_heading-ship.state.theta)):0.;
            const double actual_tau=rcs_torque(*sim.catalog,ship);
            const double ship_inertia=std::max(1.,number(ship.stats,"inertiaKgM2",number(ship.stats,"inertia",1e6)));
            const double actual_alpha=clamp(actual_tau/ship_inertia,1e-5,12.*PI/180.);
            const double est_slew_s=has_main_drive?clamp(2.2*std::sqrt(slew_rad/actual_alpha),1.2,12.):0.;
            const double min_burn_s=clamp(jink_interval>0.?jink_interval:4.5,2.8,6.5);
            const double leg=urgent
                ?clamp(std::max(est_slew_s+min_burn_s,3.5),3.5,std::max(4.5,std::min(12.,urgent->time*.75)))
                :clamp(est_slew_s+min_burn_s*.75,3.0,8.5);
            ai["evadeSign"]=sign;
            ai["evasionAngle"]=evade_angle;
            ai["evasionApproachAngle"]=approach_angle;
            ai["evasionMode"]=has_main_drive?"main-engine":"rcs";
            ai["evadeLegStartS"]=now;
            ai["evadeUntilS"]=now+leg;
            ai["evadeJinkAtS"]=now+leg;
            ai["reason"]=urgent?(has_main_drive?"Main-engine evasive burn against incoming KKV":"RCS evasive maneuver against incoming KKV")
                               :(has_main_drive?"Main-engine evasive maneuver under fire":"Evading incoming ballistic fire");
        }
    }

    // Allocate sustained electrical output once per decision. Physical
    // readiness, servo travel, thermal protection and energy payment still
    // execute at each weapon tick.
    if(!weapons_enabled)return;
    const double base=number(ship.runtime,"basePowerW")+number(ship.runtime,"externalPowerW");
    const double reserve_j=std::max(0.,number(ship.stats,"energyWh")*3600.-base*4.);
    double usable_w=std::max(0.,number(ship.runtime,"generationW")-base)+
        std::min(battery_power(*sim.catalog,ship,reaction),reserve_j/reaction);
    if(cheat(sim,ship,"infiniteElectricity"))usable_w=1e30;
    double facing=NAN;
    Vec2d facing_vec{};
    std::vector<WeaponArcGoal> arc_goals;
    bool any_weapon_blocked=false;
    const bool has_enemy_bearing=chosen.valid&&distance>1e-6;
    const double enemy_bearing=has_enemy_bearing?std::atan2(to_chosen.y,to_chosen.x):ship.state.theta;
    Json* rail=nullptr;
    for(auto* p:guns)if(text(sim.catalog->definition(*p),"gunId")=="railgun"&&(!rail||number(*p,"gunChargeJ")>number(*rail,"gunChargeJ")))rail=p;
    std::set<std::string> beam_targets;
    std::map<std::string,int> gun_threat_load;
    const int ciws_count=int(std::count_if(guns.begin(),guns.end(),[&](Json* g){return text(sim.catalog->definition(*g),"gunId")!="railgun";}));
    const int max_ciws_per_threat=(flag(profile,"coordination")&&!threats.empty())?std::max(1,(ciws_count+int(threats.size())-1)/int(threats.size())):std::max(1,ciws_count);
    for(int pass=0;pass<2;++pass)for(auto* p:weapons){
        const auto& d=sim.catalog->definition(*p);
        if(d.contains("weaponId"))continue;
        const bool laser=d.contains("laserId");
        const auto& w=spec(*sim.catalog,laser?"lasers":"guns",text(d,laser?"laserId":"gunId"));
        const bool is_rail=text_view(w,"id")=="railgun";
        const IncomingThreat* defense=nullptr;
        if(!is_rail){
            for(const auto& threat:threats){
                if(threat.distance>number(w,"rangeKm"))continue;
                if(laser&&beam_targets.count(threat.key))continue;
                if(!laser&&gun_threat_load[threat.key]>=max_ciws_per_threat)continue;
                defense=&threat;break;
            }
            if(!defense&&!laser){
                for(const auto& threat:threats)if(threat.distance<=number(w,"rangeKm")){defense=&threat;break;}
            }
        }
        if(pass==0){
            (*p)[laser?"laserFiring":"gunFiring"]=false;
            if(!defense)continue;
        }else if(flag(*p,laser?"laserFiring":"gunFiring")||defense)continue;
        const bool engage=defense||(attack&&picture.tracking&&distance<=number(w,"rangeKm"));
        const double power=laser?number(w,"electricalPowerW")+number(w,"servoPowerW"):
            is_rail&&number(*p,"gunChargeJ")>=number(w,"shotEnergyJ")?number(w,"servoW"):std::max(number(w,"servoW"),number(w,"electricalPowerW"));
        const bool cool=cheat(sim,ship,"neverOverheat")||(!weapon_thermal_protected(*p,d,w)&&(defense||weapon_thermal_output_fraction(*p,d,w)>.4));
        (*p)[laser?"laserMode":"gunMode"]="manual";
        (*p)[laser?"laserTargetKey":"gunTargetKey"]=defense?defense->key:key;
        (*p)[laser?"laserAimPartId":"gunAimPartId"]=defense?"":text(ai,"aimPartId");
        if(!engage||!cool||power>usable_w||(is_rail&&p!=rail))continue;
        const Vec2d weapon_origin=part_position(ship,*p);
        const Vec2d aim_delta=position(defense?defense->state:chosen.state)-weapon_origin;
        const double aim_dist_km=std::max(.01,aim_delta.length());
        double angle=std::atan2(aim_delta.y,aim_delta.x);
        if(!laser){
            const double speed=is_ciws_weapon_spec(w)?ciws_ammunition(w,*p).speed_ms:number(w,"speedMS");
            if(defense&&defense->fitted){
                const auto predicted=predict_gun_intercept(weapon_aim_state(ship,*p,d),defense->state,speed,number(w,"lifetimeS",45));
                if(predicted.valid)angle=predicted.angle;
            }else if(!defense&&picture.velocity_known){
                const auto predicted=predict_gun_intercept(weapon_aim_state(ship,*p,d),chosen.state,speed,number(w,"lifetimeS",45));
                if(predicted.valid)angle=predicted.angle;
            }
        }
        bool fire_permitted=laser?laser_allowed:gun_allowed;
        if(fire_permitted&&friendly_ship_in_corridor(sim,ship,weapon_origin,{std::cos(angle),std::sin(angle)},aim_dist_km,laser?25.:45.)){
            fire_permitted=false;
            (*p)["weaponStatus"]="Friendly unit in line of fire";
        }
        (*p)[laser?"laserFiring":"gunFiring"]=fire_permitted;
        if(fire_permitted){
            usable_w-=power;
            if(defense&&laser)beam_targets.insert(defense->key);
            if(defense&&!laser)++gun_threat_load[defense->key];
        }
        if(tactical&&!assigned&&(flag(profile,"defensiveFacing",true)||!std::isfinite(facing))){
            const double part_angle=number(*p,"angle");
            const bool mirrored=flag(*p,"mirrored");
            const double minimum=number(w,"gimbalMinDeg",number(d,"gimbalMinDeg",-180.))*PI/180.;
            const double maximum=number(w,"gimbalMaxDeg",number(d,"gimbalMaxDeg",180.))*PI/180.;
            const double center=(minimum+maximum)*.5*(mirrored?-1.:1.);
            const double candidate=wrap_angle(angle-part_angle-center);
            const double weight=defense?3.2:(is_rail?2.0:1.3);
            if(!flag(profile,"defensiveFacing",true)){
                facing=candidate;
            }else{
                facing_vec=facing_vec+Vec2d{std::cos(candidate)*weight,std::sin(candidate)*weight};
                if(facing_vec.length()>1e-6)facing=std::atan2(facing_vec.y,facing_vec.x);
                if(fire_permitted){
                    const Vec2d part_xy{number(*p,"x"),number(*p,"y")};
                    Vec2d pivot_off{};
                    if(is_laser_definition(d))pivot_off=laser_pivot(d);
                    else if(is_ciws_definition(d))pivot_off=ciws_pivot(d);
                    if(mirrored)pivot_off.y=-pivot_off.y;
                    WeaponArcGoal goal;
                    goal.def=&d;
                    goal.skip_id=text_view(*p,"id");
                    goal.laser=laser;
                    goal.is_ciws=!laser&&is_ciws_definition(d);
                    goal.defense=defense!=nullptr;
                    goal.mirrored=mirrored;
                    goal.part_angle=part_angle;
                    goal.minimum=minimum;
                    goal.maximum=maximum;
                    goal.axis_corr=laser?laser_axis_correction(d,aim_dist_km):railgun_axis_correction(d,aim_dist_km);
                    goal.muzzle_reach=number(w,"width",number(d,"width",1.))*.55+.02;
                    goal.radius_m=laser?.03:.02;
                    goal.part_xy=part_xy;
                    goal.local_pivot=part_xy+rotate(pivot_off,part_angle);
                    goal.aim_world=angle;
                    goal.weight=weight;
                    goal.center_heading=candidate;
                    arc_goals.push_back(goal);
                    const auto wstatus=text_view(*p,"weaponStatus");
                    if(wstatus.rfind("Own hull blocks",0)==0||wstatus=="Outside mechanical arc"||wstatus=="Predicted aim outside mechanical traverse"){
                        any_weapon_blocked=true;
                    }
                }
            }
        }
    }
    if(tactical&&!assigned&&flag(profile,"defensiveFacing",true)&&!arc_goals.empty()){
        // Solve an unobstructed hull attitude favoring a 45-degree bow-angled combat
        // posture, caching full multi-angle sweeps for ~0.75 s to keep frame rates high.
        std::vector<PartHull> temporary_hulls;
        auto* scope=RayGeometryScope::current;
        const auto& hulls=(scope&&scope->catalog==sim.catalog)?scope->get(ship):(temporary_hulls=RayGeometryScope::gather(*sim.catalog,ship));
        const double ray_span_m=std::max(80.,number(ship.stats,"collisionRadius",number(ship.stats,"radius"))*3.5+20.);
        const double primary_aim=arc_goals.front().aim_world;
        const bool has_cached=ai.contains("attackHeading")&&ai["attackHeading"].is_number()&&ai.contains("headingSolveAtS");
        const double solve_age=now-number(ai,"headingSolveAtS",-1e9);
        const double aim_shift=std::abs(wrap_angle(primary_aim-number(ai,"headingSolveAim",primary_aim)));
        const bool goal_count_changed=int(number(ai,"activeArcWeapons",-1))!=static_cast<int>(arc_goals.size());
        const bool need_full_solve=!has_cached||any_weapon_blocked||solve_age>=.75||aim_shift>.12||goal_count_changed;

        const auto current_eval=evaluate_weapon_heading(ship,hulls,arc_goals,ship.state.theta,ray_span_m,has_enemy_bearing,enemy_bearing);
        if(!need_full_solve){
            const double prev_h=wrap_angle(number(ai,"attackHeading"));
            const auto prev_eval=evaluate_weapon_heading(ship,hulls,arc_goals,prev_h,ray_span_m,has_enemy_bearing,enemy_bearing);
            facing=(prev_eval.unblocked_count>=current_eval.unblocked_count&&prev_eval.score>=current_eval.score-.25)?prev_h:ship.state.theta;
            ai["unmaskedWeapons"]=std::max(prev_eval.unblocked_count,current_eval.unblocked_count);
        }else{
            std::vector<double> candidates;
            candidates.reserve(28);
            candidates.push_back(ship.state.theta);
            if(ai.contains("attackHeading")&&ai["attackHeading"].is_number())candidates.push_back(wrap_angle(number(ai,"attackHeading")));
            if(has_enemy_bearing){
                // Prioritize exact +-45 deg bow-to-enemy combat posture candidates.
                for(double off:{PI*.25,-PI*.25,PI/3.,-PI/3.,PI/6.,-PI/6.})
                    candidates.push_back(wrap_angle(enemy_bearing+off));
            }
            for(int k=0;k<12;++k)candidates.push_back(wrap_angle(primary_aim+k*(2.*PI/12.)));
            for(size_t i=0;i<arc_goals.size()&&i<4;++i)candidates.push_back(arc_goals[i].center_heading);

            double best_heading=ship.state.theta;
            HeadingArcScore best_eval=current_eval;
            for(double cand:candidates){
                const auto eval=evaluate_weapon_heading(ship,hulls,arc_goals,cand,ray_span_m,has_enemy_bearing,enemy_bearing);
                const bool strictly_more_weapons=eval.unblocked_count>best_eval.unblocked_count&&eval.unblocked_weight>best_eval.unblocked_weight+1e-6;
                const bool better_score=eval.unblocked_count==best_eval.unblocked_count&&eval.score>best_eval.score+1e-6;
                const bool much_heavier=eval.unblocked_weight>best_eval.unblocked_weight+.5;
                if(strictly_more_weapons||much_heavier||better_score){
                    best_eval=eval;
                    best_heading=cand;
                }
            }
            if(best_eval.unblocked_count>current_eval.unblocked_count||
               best_eval.unblocked_weight>current_eval.unblocked_weight+.25||
               best_eval.score>current_eval.score+(any_weapon_blocked?.08:.30)){
                facing=best_heading;
            }else if(ai.contains("attackHeading")&&ai["attackHeading"].is_number()){
                const double prev_h=wrap_angle(number(ai,"attackHeading"));
                const auto prev_eval=evaluate_weapon_heading(ship,hulls,arc_goals,prev_h,ray_span_m,has_enemy_bearing,enemy_bearing);
                facing=(prev_eval.unblocked_count>=current_eval.unblocked_count&&prev_eval.score>=current_eval.score-.25)?prev_h:ship.state.theta;
            }else{
                facing=ship.state.theta;
            }
            ai["headingSolveAtS"]=now;
            ai["headingSolveAim"]=primary_aim;
            ai["unmaskedWeapons"]=best_eval.unblocked_count;
        }
        ai["activeArcWeapons"]=static_cast<int>(arc_goals.size());
        ai["combatPosture"]=has_enemy_bearing?"bow-45-unmask":"unmask";
    }else if(tactical&&!assigned&&flag(profile,"defensiveFacing",true)&&has_enemy_bearing){
        // Even outside close-in gun/laser range, present a 45-degree bow-angled
        // combat posture toward the enemy instead of idling broadside or tail-on.
        const double bow_pos=wrap_angle(enemy_bearing+PI*.25);
        const double bow_neg=wrap_angle(enemy_bearing-PI*.25);
        facing=std::abs(wrap_angle(bow_pos-ship.state.theta))<=std::abs(wrap_angle(bow_neg-ship.state.theta))?bow_pos:bow_neg;
        ai["combatPosture"]="bow-45";
    }
    const bool main_evading=has_main_drive&&(urgent||under_fire||now<number(ai,"evadeUntilS",-1e9));
    const bool pursuit_coasting=!pursuing||text(*route,"phase")=="coast"||text(*route,"phase")=="holding";
    if(!assigned&&std::isfinite(facing)&&!main_evading&&(pursuit_coasting||!threats.empty())){
        ship.hold_angle=facing;ai["attackHeading"]=facing;
        if(!pursuing){
            ship.runtime["mode"]="hold";
            ship.runtime["desiredAngle"]=facing;ship.runtime["commandThrottle"]=0;
        }
    }
    if(threats.empty()&&!attack)return;
    // Evaluate nuclear emergency authorization: nuclear warheads are strictly
    // reserved for critical survival situations and must never endanger allies.
    bool critical_emergency=false;
    if(nuclear_ammo>0){
        double live_hp=0.,max_hp=0.;
        for(const auto& part:ship.parts){
            const double hp=std::max(1.,number(sim.catalog->definition(part),"hp",100.));
            max_hp+=hp;
            if(alive(part))live_hp+=clamp(number(part,"health",hp),0.,hp);
        }
        const double hull_ratio=max_hp>0.?live_hp/max_hp:1.;
        critical_emergency=(hull_ratio<.50)||(threats.size()>=3)||
            (chosen.valid&&distance<45.&&non_nuclear_attack_ammo==0)||
            (hull_ratio<.72&&threats.size()>=2&&chosen.valid&&distance<90.);
        ai["hullIntegrityRatio"]=hull_ratio;
    }
    ai["criticalEmergency"]=critical_emergency;
    ai["nuclearHold"]=nuclear_ammo>0&&!critical_emergency;

    std::map<std::string,int> defended_counts;
    int attacks=0;
    for(const auto& p:sim.projectiles){
        if(text_view(p,"ownerId")!=ship.id||!is_kkv(p)||!selectable_projectile(p)||flag(p,"guidanceFailed"))continue;
        const auto target_key=text(p,"targetId",text(p,"targetKey"));
        if(target_key.rfind("missile:",0)==0)++defended_counts[target_key];
        else ++attacks;
    }
    if(!ai.contains("launchedIds")||!ai["launchedIds"].is_array())ai["launchedIds"]=Json::array();if(!ai.contains("defendedIds")||!ai["defendedIds"].is_array())ai["defendedIds"]=Json::array();
    const bool allow_double_intercept=flag(profile,"doubleIntercept");
    if(kkv_allowed&&now>=number(ai,"nextDefenseS"))for(const auto& threat:threats){
        const int needed=(allow_double_intercept&&(threat.time<12.||threat.distance<15.))?2:1;
        if(defended_counts[threat.key]>=needed)continue;
        Json* interceptor=nullptr;
        for(auto* p:weapons){
            const auto& d=sim.catalog->definition(*p);
            if(text(d,"weaponId")!="small"||number(*p,"ammo")<=0)continue;
            const auto wh=kkv_warhead_id(*p);
            const auto wspec=kkv_spec(*sim.catalog,d);
            if(wh=="nuclear"&&!critical_emergency)continue;
            const int cell=first_loaded_vls_cell(*sim.catalog,*p);
            if(!kkv_ejection_friendly_safe(sim,ship,*p,d,cell))continue;
            if(!kkv_target_friendly_safe(sim,ship,position(threat.state),wh,number(wspec,"pulseFalloffKm",5.)))continue;
            interceptor=p;break;
        }
        if(!interceptor)break;
        try{launch_weapon(sim,ship,*interceptor,target(sim,threat.key));ai["launchedIds"].push_back(text(sim.projectiles.back(),"id"));ai["defendedIds"].push_back(threat.id);ai["nextDefenseS"]=now+number(profile,"defenseIntervalS",1.6);ai["reason"]="Layered laser, CIWS and KKV defense";}catch(const std::exception& error){ai["reason"]=error.what();ai["nextDefenseS"]=now+reaction;}break;
    }
    // A repeatable launch slot coordinates armed vessels without reading an
    // allied pilot's private target, including across a disconnected radio.
    bool team_ready=!flag(profile,"coordination")||std::fmod(now+(ship_slot%12)*.25,3.)<1.4;
    if(kkv_allowed&&attack&&team_ready&&attacks<number(profile,"maxAttack",4)&&now>=number(ai,"nextLaunchS")){
        int launched=0;
        bool launched_nuclear=false;
        bool blocked_by_friendly=false;
        const int limit=std::min(static_cast<int>(number(profile,"salvo",2)),static_cast<int>(number(profile,"maxAttack",4))-attacks);
        for(int i=0;i<limit;++i){
            const std::string preferred=(distance>120.&&i%2==0)?"basic":(i%3==2?"large":"basic");
            Json* launcher=nullptr;
            double best_score=-1e9;
            for(auto* p:weapons){
                const auto& d=sim.catalog->definition(*p);
                const auto kind=text(d,"weaponId");
                if((kind!="small"&&kind!="basic"&&kind!="large")||number(*p,"ammo")<=0)continue;
                const auto wh=kkv_warhead_id(*p);
                if(wh=="nuclear"&&!critical_emergency)continue;
                const auto wspec=kkv_spec(*sim.catalog,d);
                const double kkv_dv=number(wspec,"dvMS",6000.);
                // Verify this KKV has sufficient orbital delta-v for the intercept.
                if(picture.velocity_known&&kkv_dv<required_intercept_dv*(beyond_range_attack?1.10:.90))continue;
                const int cell=first_loaded_vls_cell(*sim.catalog,*p);
                if(!kkv_ejection_friendly_safe(sim,ship,*p,d,cell)){blocked_by_friendly=true;continue;}
                if(!kkv_target_friendly_safe(sim,ship,position(chosen.state),wh,number(wspec,"pulseFalloffKm",8.))){blocked_by_friendly=true;continue;}
                double score=kkv_dv/1000.;
                if(kind==preferred)score+=2.5;
                if(kind=="small")score-=2.0; // conserve small KKVs for point defense
                if(wh=="nuclear")score+=critical_emergency?5.0:-100.;
                if(score>best_score){best_score=score;launcher=p;}
            }
            if(!launcher)break;
            try{
                const bool is_nuke=kkv_warhead_id(*launcher)=="nuclear";
                launch_weapon(sim,ship,*launcher,chosen);
                ai["launchedIds"].push_back(text(sim.projectiles.back(),"id"));
                ++launched;
                if(is_nuke)launched_nuclear=true;
            }catch(const std::exception& error){ai["reason"]=error.what();break;}
        }
        ai["nextLaunchS"]=now+(launched?number(profile,"launchIntervalS",7):reaction*2);
        if(launched){
            ai["reason"]=launched_nuclear?"Emergency nuclear KKV release"
                :beyond_range_attack?"Beyond-range orbital KKV strike"
                :flag(profile,"coordination")?"Coordinated saturation salvo":"KKV salvo";
        }else if(blocked_by_friendly){
            ai["reason"]="Holding KKV fire: friendly unit in launch/blast zone";
        }
    }
    for(const auto* field:{"launchedIds","defendedIds"})while(ai[field].size()>20)ai[field].erase(ai[field].begin());
}
}

// Publish the physical windows that require the normal <=10x integration
// cadence. The simulation tick owns the final clamp. This summary keeps the
// policy inputs in one place so UI and diagnostics can explain why a high
// multiplier is unavailable without duplicating combat-state inspection.
void update_warp_policy(Simulation& sim) {
    bool ai_maneuver=false, ai_attack=false, ai_kkv_physics=false, incoming_kkv=false;
    const std::string player_key="ship:"+sim.player_id;
    const auto* player=sim.player();
    for(const auto& ship:sim.ships){
        if(ship.crashed)continue;
        const auto combat=ship.runtime.find("combatAI");
        if(combat==ship.runtime.end()||!combat->is_object())continue;
        const auto target_key=text(*combat,"targetKey");
        const bool combat_active=flag(*combat,"active");
        const double player_dist=player?std::hypot(ship.state.x-player->state.x,ship.state.y-player->state.y):INFINITY;
        // Only pull warp down before engagement when an enemy is genuinely inside
        // close tactical approach range (<=65 km), not while 450 km away coasting.
        const bool preparing_solution=!combat_active&&ship.faction=="enemy"&&flag(*combat,"eligible")&&
            number(*combat,"contactSinceS",-1.)>=0.&&player_dist<=65.&&canonical_key_equals(target_key,player_key);
        if(!combat_active){
            if(preparing_solution)ai_attack=true;
            continue;
        }
        const auto phase=text(*combat,"phase");
        const auto rendezvous=ship.runtime.find("rendezvous");
        const auto plan=ship.runtime.find("maneuverPlan");
        const bool rendezvous_active=rendezvous!=ship.runtime.end()&&rendezvous->is_object()&&flag(*rendezvous,"active");
        const bool rendezvous_burning=rendezvous_active&&number(*rendezvous,"commandThrottle")>.02;
        const bool plan_active=plan!=ship.runtime.end()&&plan->is_object()&&flag(*plan,"active");
        const bool plan_burning=plan_active&&(number(*plan,"commandThrottle")>.02||
            text(*plan,"status").find("点火")!=std::string::npos);
        const bool evading=number(*combat,"evadeUntilS",-1.)>sim.time;
        const bool tactical_route=rendezvous_burning&&flag(*rendezvous,"tacticalAI");
        const bool route_targets_player=canonical_key_equals(target_key,player_key)||
            (rendezvous_active&&canonical_key_equals(text(*rendezvous,"targetKey"),player_key))||
            (plan_active&&canonical_key_equals(text(*plan,"targetKey"),player_key));
        const bool route_physics=route_targets_player&&player_dist<=120.&&(tactical_route||plan_burning||evading);
        const double next_launch=number(*combat,"nextLaunchS",1e100);
        const bool attack_prep=canonical_key_equals(target_key,player_key)&&player_dist<=120.&&std::isfinite(next_launch)&&next_launch-sim.time<=1.5;
        bool active_weapon_fire=false;
        if(canonical_key_equals(target_key,player_key)){
            for(const auto& part:ship.parts)if(alive(part)&&(flag(part,"gunFiring")||flag(part,"laserFiring"))){active_weapon_fire=true;break;}
        }
        ai_maneuver|=route_physics||attack_prep||(phase=="navigation"&&tactical_route&&player_dist<=120.);
        ai_attack|=canonical_key_equals(target_key,player_key)&&(active_weapon_fire||((phase=="attack"||phase=="defense")&&player_dist<=55.));
    }
    for(const auto& projectile:sim.projectiles){
        if(!is_kkv(projectile))continue;
        const auto status=text(projectile,"status");
        if(status=="spent"||status=="expired"||status=="disabled")continue;
        const auto* owner=sim.ship(text(projectile,"ownerId"));
        const auto faction=text(projectile,"ownerFaction",owner?owner->faction:"");
        const auto target_key=text(projectile,"targetId",text(projectile,"targetKey"));
        const auto phase=text(projectile,"guidancePhase");
        const auto propulsion=text(projectile,"propulsionPhase");
        const auto plan=projectile.find("interceptPlan");
        const bool planned_burn=plan!=projectile.end()&&plan->is_object()&&number(*plan,"burnLeftMS")>1e-6&&propulsion!="coast";
        const bool direct_physics=status=="ejecting"||phase=="ejecting"||phase=="motor-clear"||
            flag(projectile,"burning")||(flag(projectile,"rcsBurning")&&propulsion!="coast")||
            propulsion=="turning"||propulsion=="intercept-burn"||
            phase=="turning"||phase=="intercept-burn"||phase=="terminal"||phase=="infrared"||planned_burn;
        ai_kkv_physics|=direct_physics;
        bool incoming_physics=direct_physics||flag(projectile,"irLocked")||flag(projectile,"seekerAcquired");
        if(!incoming_physics&&player&&canonical_key_equals(target_key,player_key)&&projectile.contains("state")){
            const auto state=state_from_json(projectile.at("state"));
            const Vec2d relative=position(player->state)-position(state),relative_velocity=velocity(player->state)-velocity(state);
            const double distance=relative.length();
            const double speed2=relative_velocity.dot(relative_velocity);
            const double closing=-relative.dot(relative_velocity);
            const double tca=closing>0.&&speed2>1e-12?closing/speed2:std::numeric_limits<double>::infinity();
            incoming_physics=(distance<=15.&&closing>0.)||tca<=16.;
        }
        incoming_kkv|=faction=="enemy"&&canonical_key_equals(target_key,player_key)&&incoming_physics;
    }
    const bool locked=ai_maneuver||ai_attack||ai_kkv_physics||incoming_kkv;
    std::string reason="coast";
    if(incoming_kkv)reason="incoming-kkv";
    else if(ai_kkv_physics)reason="ai-kkv-physics";
    else if(ai_attack)reason="ai-attack";
    else if(ai_maneuver)reason="ai-maneuver";
    sim.settings["warpPolicy"]={{"locked",locked},{"maxWarp",locked?10.:1000000.},
        {"aiManeuver",ai_maneuver},{"aiAttack",ai_attack},{"aiKkvPhysics",ai_kkv_physics},
        {"incomingKkv",incoming_kkv},{"reason",reason},{"updatedAtS",sim.time}};
}

bool friendly_ai_proxy_enabled(const Ship& ship) {
    auto found=ship.runtime.find("friendlyAIProxy"),combat=ship.runtime.find("combatAI");
    return ship.faction=="friendly"&&found!=ship.runtime.end()&&found->is_object()&&flag(*found,"enabled")&&ship.ai&&combat!=ship.runtime.end()&&flag(*combat,"active");
}
void set_ai_difficulty(Simulation& sim,const std::string& faction,const std::string& level) {
    if(faction!="friendly"&&faction!="enemy")throw std::invalid_argument("Unknown AI faction");
    if(!sim.catalog->weapons.at("difficulties").contains(level))throw std::invalid_argument("Unknown AI difficulty");
    sim.settings[faction=="friendly"?"friendlyAiDifficulty":"enemyAiDifficulty"]=level;
}
std::string ai_difficulty(const Simulation& sim,const Ship& ship) {
    const auto& levels=sim.catalog->weapons.at("difficulties");
    const auto local=text(ship.runtime,"aiDifficulty");
    if(levels.contains(local))return local;
    const auto side=text(sim.settings,ship.faction=="friendly"?"friendlyAiDifficulty":"enemyAiDifficulty");
    if(levels.contains(side))return side;
    return levels.contains(sim.difficulty)?sim.difficulty:"normal";
}

static void assign_friendly_ai(Simulation& sim,const std::string& id,bool enabled,bool keep_route) {
    auto* ship=sim.ship(bare_id(id));
    if(!ship||ship->faction!="friendly")throw std::invalid_argument("AI proxy requires a friendly vessel");
    CapabilityScope scope(sim);
    if(enabled&&(ship->crashed||!has_controller(*sim.catalog,*ship)||!has_power(sim,*ship)))throw std::runtime_error("Friendly pilot needs an intact controller and electrical power");
    if(keep_route&&!ai_assigned_route(*ship)&&!(ship->id==sim.player_id&&sim.executing))throw std::runtime_error("No accepted maneuver to execute");
    if(enabled==friendly_ai_proxy_enabled(*ship))return;
    const std::string reason=enabled?"Friendly AI pilot enabled":"Player assumed manual control";
    if(!keep_route){
        if(ship->id==sim.player_id)navigation_manual_takeover(sim,reason);
        else{
            auto p=ship->runtime.find("maneuverPlan");
            if(p!=ship->runtime.end()&&p->is_object()){(*p)["active"]=false;(*p)["status"]=reason;}
            cancel_rendezvous(sim,ship->id,reason);
        }
        ship->target_id.clear();
    }else if(ship->id==sim.player_id)ship->target_id=sim.target_id;
    ship->runtime["automaticRadarLockKey"]="";
    ship->runtime["commandThrottle"]=0;ship->runtime["turn"]=0;ship->runtime["rcsAxial"]=0;ship->runtime["rcsLateral"]=0;ship->runtime.erase("desiredAngle");
    ship->runtime["lastAppliedThrottle"]=0.;ship->runtime["brake"]=false;
    if(ship->id==sim.player_id){sim.pilot_attitude.clear();sim.pilot_hold_angle=0.;}
    for(auto& p:ship->parts){p["gunFiring"]=false;p["laserFiring"]=false;p["lastGunPowerW"]=0;p["lastLaserPowerW"]=0;p["lastLaserOpticalW"]=0;p["lastLaserWasteHeatW"]=0;}
    if(!enabled){stop_enemy_ai(sim,*ship,"Friendly AI pilot manually stopped",true);}
    else{
        const auto& profile=sim.catalog->weapons.at("difficulties").at(ai_difficulty(sim,*ship));double reaction=number(profile,"reactionS",.65);
        ship->runtime["friendlyAIProxy"]={{"enabled",true},{"startedAtS",sim.time},{"reason","Friendly AI pilot enabled"}};
        ship->runtime["combatAI"]={{"active",true},{"autonomous",true},{"disabled",false},{"phase","acquire"},{"reason","Friendly AI pilot: searching for hostile contacts"},{"targetKey",""},{"locked",false},{"startedAtS",sim.time},{"readyToAttackS",sim.time+reaction*2},{"nextDecisionS",sim.time},{"nextPursuitS",sim.time},{"nextAssessS",sim.time},{"nextLaunchS",sim.time+reaction*2},{"nextDefenseS",sim.time},{"launchedIds",Json::array()},{"defendedIds",Json::array()}};
        ship->ai=true;ship->hold_angle=ship->state.theta;ship->runtime["autonomous"]=true;ship->runtime["mode"]="hold";ship->runtime["desiredAngle"]=ship->hold_angle;
        sim.event("Friendly AI pilot enabled: "+ship->id);
    }
    if(ship->id==sim.player_id){sim.throttle=0;sim.input_turn=0;sim.input_axial=0;sim.input_lateral=0;sim.engine_latched=false;sim.fire_latched=false;sim.mode=enabled?"hold":"manual";}
}
void set_friendly_ai_proxy(Simulation& sim,const std::string& id,bool enabled) {assign_friendly_ai(sim,id,enabled,false);}
void set_friendly_ai_proxy_for_plan(Simulation& sim,const std::string& id) {assign_friendly_ai(sim,id,true,true);}
bool mark_enemy(Simulation& sim,const std::string& key,bool enemy) {
    auto selected=target(sim,key);if(!selected.ship||selected.id==sim.player_id)throw std::invalid_argument("Select another ship to mark hostile");auto& ship=*selected.ship;
    if(is_orbital_debris(ship))throw std::invalid_argument("Orbital debris has no faction");
    if(!enemy&&ship.runtime.contains("combatAI")&&ship.runtime["combatAI"].is_object()&&flag(ship.runtime["combatAI"],"active"))throw std::runtime_error("Autonomous military AI remains hostile while active");
    if(enemy){if(friendly_ai_proxy_enabled(ship))set_friendly_ai_proxy(sim,ship.id,false);if(ship.faction!="enemy")ship.runtime["factionBeforeHostile"]=ship.faction;ship.faction="enemy";}
    else ship.faction=text(ship.runtime,"factionBeforeHostile","neutral");
    sim.event(std::string(enemy?"Marked hostile: ":"Hostile marking removed: ")+ship.id);return enemy;
}
void set_enemy_ai(Simulation& sim,const std::string& key,bool enabled) {
    auto selected=target(sim,key);if(!selected.ship||selected.id==sim.player_id)throw std::invalid_argument("Select another military ship");auto& ship=*selected.ship;
    if(!enemy_ai_eligible(ship))throw std::runtime_error("Autonomous combat AI is limited to eligible military patrols");
    CapabilityScope scope(sim);if(enabled){if(ship.crashed||!has_controller(*sim.catalog,ship)||!has_power(sim,ship))throw std::runtime_error("Military ship lacks a usable controller or power");const auto& profile=sim.catalog->weapons.at("difficulties").at(ai_difficulty(sim,ship));activate_enemy_ai(sim,ship,profile);}else stop_enemy_ai(sim,ship,"Autonomous combat manually stopped",true);
}
Json kkv_launch_advisory(const Simulation& sim,const std::string& ship_id,const std::string& part_id,const std::string& key) {
    const auto* ship=sim.ship(ship_id);if(!ship||key.empty())return {{"available",false}};
    const auto contact=known_contact(sim,key,ship_id);
    if(!flag(contact,"orbitReady")||flag(contact,"stale")||flag(contact,"passiveOnly")||!contact.contains("orbit"))return {{"available",false}};
    const auto& parts=ship->parts;
    const auto part=std::find_if(parts.begin(),parts.end(),[&](const Json& p){return text(p,"id")==part_id;});
    if(part==parts.end())return {{"available",false}};
    const auto& d=sim.catalog->definition(*part);if(!is_vls_definition(d))return {{"available",false}};
    const auto spec=kkv_spec(*sim.catalog,d);int slot=0;
    if(part->contains("ammoSlots")){const auto& slots=part->at("ammoSlots");const auto loaded=std::find(slots.begin(),slots.end(),Json(true));if(loaded!=slots.end())slot=int(loaded-slots.begin());}
    const auto release=kkv_release(*ship,*part,d,slot);
    const auto coast=conic_state_at(release.state,release.state.t+release.clearance_s);
    const auto track=state_from_json(contact.at("orbit"));
    const double radius=5.+number(spec,"radiusM"),budget=number(spec,"dvMS");
    const auto result=plan_kkv_approach(coast,track,budget,number(spec,"accelerationMS2"),number(spec,"turnRate",.3),
        number(spec,"maxAgeS",5400)-release.clearance_s,radius,std::max(.001,number(spec,"height")*.25));
    if(!result.valid)return {{"available",false}};
    return {{"available",true},{"reachable",result.reachable},{"timeS",release.clearance_s+result.time_s},
        {"passSpeedMS",result.relative_speed_ms},{"missM",result.miss_m},{"burnMS",result.burn_dv_ms},{"budgetMS",budget},
        {"hitFraction",kkv_estimated_hit_fraction(result,radius,coast.t-track.t,number(contact,"echoStrength",1))}};
}
Json weapon_readiness(Simulation& sim,const std::string& ship_id,const std::string& part_id,const std::string& key) {
    auto* ship=sim.ship(ship_id);if(!ship)throw std::invalid_argument("Unknown ship");auto* part=find_part(*ship,part_id);if(!part)throw std::invalid_argument("Unknown weapon part");CapabilityScope scope(sim);auto status=readiness(sim,*ship,*part,target(sim,key));
    Json result={{"ready",status.ready},{"reason",status.reason},{"kind",status.kind},{"partId",part_id},{"targetKey",key},{"distanceKm",status.distance},{"desiredAngle",status.desired},{"offset",status.offset},{"spreadRad",status.spread}};
    if(status.prediction.valid)result["prediction"]={{"timeS",status.prediction.time},{"angle",status.prediction.angle},{"x",status.prediction.position.x},{"y",status.prediction.position.y}};return result;
}
void fire_ship_weapon(Simulation& sim,const std::string& ship_id,const std::string& kind,const std::string& target_id,const std::string& part_id) {
    auto* ship=sim.ship(ship_id);if(!ship)throw std::invalid_argument("Unknown firing ship");if(!can_operate(sim,*ship))throw std::runtime_error("Ship lacks control, command link or power");
    CapabilityScope scope(sim);
    auto t=target(sim,target_id);if(ship->ai&&t.valid&&can_lock(sim,*ship,t))ship->runtime["automaticRadarLockKey"]=t.key;std::string failure="No available weapon of type: "+kind;
    bool changed=false;for(auto& p:ship->parts)if(active(p)&&(part_id.empty()||text(p,"id")==part_id)){const auto& d=sim.catalog->definition(p);bool laser=(kind=="laser"||kind=="continuous")&&d.contains("laserId"),gun=(kind=="gun"||kind=="continuous"||kind==text(d,"gunId"))&&d.contains("gunId");
        if(laser||gun){std::string firing=laser?"laserFiring":"gunFiring",mode=laser?"laserMode":"gunMode",target_key=laser?"laserTargetKey":"gunTargetKey";if(flag(p,firing)){p[firing]=false;p[laser?"lastLaserPowerW":"lastGunPowerW"]=0;if(laser){p["lastLaserOpticalW"]=0;p["lastLaserWasteHeatW"]=0;}changed=true;continue;}
            if(text(p,mode,"manual")=="auto"){if(!flag(radar_power(sim,*ship),"trackingOnline")){failure="Automatic weapons need an online tracking radar";continue;}if(gun&&number(p,"ammo")<1){failure="Ammunition depleted";continue;}p[target_key]="";}
            else{auto status=readiness(sim,*ship,p,t);if(!status.ready){failure=status.reason;continue;}p[target_key]=t.key;}
            p[firing]=true;if(gun)p["gunCooldownS"]=0;changed=true;
        }else if(d.contains("weaponId")&&(kind==text(d,"weaponId")||kind=="kkv")){
            if(part_id.empty()&&number(p,"ammo")<1){failure="Ammunition depleted";continue;}
            launch_weapon(sim,*ship,p,t);return;
        }
    }
    if(!changed)throw std::runtime_error(failure);
}
void fire_weapon(Simulation& sim,std::string kind) {fire_ship_weapon(sim,sim.player_id,kind,sim.target_id);}
void detonate_projectile(Simulation& sim,const std::string& id) {
    CapabilityScope scope(sim);
    auto* p=find_projectile(sim,id);if(!p||text(*p,"ownerId")!=sim.player_id)throw std::invalid_argument("Unknown owned projectile");
    if(kkv_payload_kind(*p)!="fragment"&&kkv_payload_kind(*p)!="nuclear"&&kkv_payload_kind(*p)!="he")throw std::runtime_error("Projectile has no remote payload");
    if(!projectile_link(sim,*p,communication_network(sim)))throw std::runtime_error("Projectile command link unavailable");Json spawn=Json::array();burst(sim,*p,spawn);for(auto& q:spawn)sim.projectiles.push_back(std::move(q));
}
namespace {
// The workers compute only observation JSON. Fleet state, catalog facts and
// electrical availability remain immutable until all workers have finished.
// Track fitting, contact IDs and IR energy/servo updates commit in ship order.
class SensorObservationWorkers {
    std::mutex run_mutex_,mutex_;std::condition_variable wake_,done_;std::vector<std::thread> workers_;
    std::function<void(size_t)> task_;std::atomic<size_t> next_{0};size_t count_=0,generation_=0,remaining_=0;bool stopping_=false;
    void consume(const std::function<void(size_t)>& task){for(;;){auto index=next_.fetch_add(1,std::memory_order_relaxed);if(index>=count_)return;task(index);}}
public:
    SensorObservationWorkers(){for(int i=0;i<3;++i)workers_.emplace_back([this]{size_t seen=0;for(;;){std::unique_lock<std::mutex> lock(mutex_);wake_.wait(lock,[&]{return stopping_||generation_!=seen;});if(stopping_)return;seen=generation_;auto task=task_;lock.unlock();consume(task);lock.lock();if(--remaining_==0)done_.notify_one();}});}
    void shutdown(){std::lock_guard<std::mutex> run_lock(run_mutex_);if(workers_.empty())return;{std::lock_guard<std::mutex> lock(mutex_);stopping_=true;}wake_.notify_all();for(auto& thread:workers_)thread.join();workers_.clear();}
    ~SensorObservationWorkers(){shutdown();}
    void run(size_t count,std::function<void(size_t)> task){
        std::lock_guard<std::mutex> run_lock(run_mutex_);if(stopping_)throw std::logic_error("Sensor workers have been shut down");
        {std::lock_guard<std::mutex> lock(mutex_);task_=std::move(task);count_=count;next_=0;remaining_=workers_.size();++generation_;}
        wake_.notify_all();consume(task_);std::unique_lock<std::mutex> lock(mutex_);done_.wait(lock,[&]{return remaining_==0;});task_={};
    }
};
SensorObservationWorkers* sensor_observation_workers(bool create){
    static std::mutex ownership_mutex;static std::unique_ptr<SensorObservationWorkers> pool;
    std::lock_guard<std::mutex> lock(ownership_mutex);if(create&&!pool)pool=std::make_unique<SensorObservationWorkers>();return pool.get();
}
}
void shutdown_system_workers(){if(auto* workers=sensor_observation_workers(false))workers->shutdown();}
void update_systems(Simulation& sim,double dt) {
    if(!sim.catalog||!std::isfinite(dt)||dt<0)throw std::invalid_argument("Invalid systems timestep");
    ProjectileLookupScope projectile_queries(sim);
    CapabilityScope scope(sim);
    const bool profile_enabled=sim.settings.contains("combatBenchmark")&&flag(sim.settings,"profileCombatSystems");SystemsProfile profile(profile_enabled);
    auto mark=std::chrono::steady_clock::now();Json timings=Json::object();auto stage=[&](const char* key){auto now=std::chrono::steady_clock::now();timings[key]=std::chrono::duration<double,std::milli>(now-mark).count();mark=now;};
    for(auto& ship:sim.ships)sync_vls_hatches(*sim.catalog,ship.parts,sim.time);
    Network network;
    {
        SensorDefinitionPins comm_definitions(sim);
        network=communication_network(sim);sim.beams=Json::array();
    }
    stage("communication");
    if(dt>0&&sim.is_advancing){
        // Inside Simulation::advance(), ships and debris have already integrated
        // across [t_0, sim.time]. Advance existing projectiles across the exact
        // same interval BEFORE sensors, AI, and weapons run so every ship, KKV,
        // bullet, laser ray, and radar track shares the exact epoch sim.time,
        // and newborn KKVs/bullets launched below are never double-integrated.
        profile.phase=3;
        update_projectiles(sim,dt,network);
        update_warp_policy(sim);
        stage("projectiles");
    }
    profile.phase=0;
    // Local hull geometry is shared across sensors, firing and projectile CCD.
    // Every joint, armor or launcher writer invalidates its affected hull;
    // current state/COM and alive flags are still read by each actual ray.
    RayGeometryScope system_geometry(sim.catalog);
    // Capability membership and Ship addresses remain stable until this systems
    // callback ends. Capture the exact original post-pass predicate BEFORE any
    // weapon damage; deferred observers must refresh even if their last optical
    // module is destroyed. KKV seeker measurements use their independent path.
    std::vector<Ship*> deferred_infrared;deferred_infrared.reserve(sim.ships.size());
    {SensorDefinitionPins definitions(sim);
    // Only presentation contact lists are sampled. Guidance and weapon locking
    // continue to call the fresh sensor predicates on every simulation step.
    auto& radar_samples=sim.radar_sample_buckets_;
    {SensorPowerScope power_queries(sim);
    std::vector<Json> observations(sim.ships.size());std::vector<size_t> pending;
    // Resolve exactly the same first ID match as Simulation::ship once for
    // this phase. Retain the original query string, including ship: aliases,
    // and defer missing-ID errors until that observer is actually sampled.
    // No ship membership or ID changes before this read-only phase ends.
    std::unordered_map<std::string_view,Ship*> sensor_by_id;
    sensor_by_id.reserve(sim.ships.size());
    for(auto& ship:sim.ships)sensor_by_id.emplace(ship.id,&ship);
    // Remove retired identities without evicting samples of live observers.
    // The slack avoids a full sweep on every ordinary split or destruction.
    if(radar_samples.size()>sim.ships.size()+256)
        for(auto it=radar_samples.begin();it!=radar_samples.end();)
            if(sensor_by_id.find(it->first)==sensor_by_id.end())it=radar_samples.erase(it);else ++it;
    std::vector<Ship*> sensor_observers;sensor_observers.reserve(sim.ships.size());
    for(const auto& ship:sim.ships){std::string_view key=ship.id;if(key.rfind("ship:",0)==0)key.remove_prefix(5);
        auto found=sensor_by_id.find(key);sensor_observers.push_back(found==sensor_by_id.end()?nullptr:found->second);}
    auto sensor_observer=[&](size_t index)->Ship&{auto* ship=sensor_observers[index];
        if(!ship)throw std::invalid_argument("Unknown ship: "+sim.ships[index].id);return *ship;};
    // A real offline transition may clear requested locks. Keep that step
    // sequential. Inert detached hulls with no requests cannot change another
    // observer's input, so they must not disable the live fleet's workers.
    bool parallel=sim.ships.size()>=8&&flag(sim.settings,"parallelSensors",true);
    if(parallel)for(const auto& ship:sim.ships){Json fallback;if(flag(query_radar_power(sim,ship,fallback),"online"))continue;
        bool requests=!ship.target_id.empty()||!text_view(ship.runtime,"radarLockKey").empty()||!text_view(ship.runtime,"automaticRadarLockKey").empty();
        if(!requests)for(const auto& part:ship.parts)if(!text_view(part,"gunTargetKey").empty()||!text_view(part,"laserTargetKey").empty()||!text_view(part,"targetKey").empty()){requests=true;break;}
        if(requests){parallel=false;break;}
    }
    if(parallel){
        for(size_t index=0;index<sim.ships.size();++index){auto& ship=sim.ships[index];uint32_t phase=2166136261u;for(unsigned char ch:ship.id)phase=(phase^ch)*16777619u;
            auto bucket=int64_t(std::floor((sim.time+(phase%101)*.00099)*10));auto sample=radar_samples.find(ship.id);auto old=ship.runtime.find("radar");
            Json pending_power_fallback;const auto& pending_power=query_radar_power(sim,ship,pending_power_fallback);
            if(dt==0||sample==radar_samples.end()||sample->second!=bucket||old==ship.runtime.end()||!old->is_object()||flag(*old,"online")!=flag(pending_power,"online"))pending.push_back(index);
        }
        if(pending.size()>=4){
            timings["parallelSensorObservers"]=pending.size();
            std::vector<std::exception_ptr> errors(pending.size());auto* capabilities_scope=CapabilityScope::current;
            const auto& illuminators=sensor_illumination_candidates(sim);
            std::vector<std::array<double,4*SystemsProfile::count>> observation_times(profile_enabled?pending.size():0);
            std::vector<std::array<uint64_t,4*SystemsProfile::count>> observation_calls(profile_enabled?pending.size():0);
            auto& workers=*sensor_observation_workers(true);
            workers.run(pending.size(),[&](size_t item){try{
                SystemsProfile observation_profile(profile_enabled);
                CapabilityScope read_capabilities(sim);CapabilityScope::current=&read_capabilities;read_capabilities.borrowed_ships=&capabilities_scope->ships;
                read_capabilities.borrowed_illuminators=&illuminators;
                SensorPowerScope read_power(sim);SensorPowerScope::current=&read_power;read_power.borrowed_powers=&power_queries.powers;
                const auto index=pending[item];observations[index]=observe_radar_contacts(sim,sensor_observer(index),sim.ships[index].id);
                if(profile_enabled){observation_times[item]=observation_profile.milliseconds;observation_calls[item]=observation_profile.calls;}
            }catch(...){errors[item]=std::current_exception();}});
            for(const auto& error:errors)if(error)std::rethrow_exception(error);
            // Nested hotspot figures are accumulated CPU time across workers;
            // the enclosing sensors stage remains elapsed wall time.
            if(profile_enabled)for(size_t item=0;item<pending.size();++item)for(size_t field=0;field<profile.milliseconds.size();++field){profile.milliseconds[field]+=observation_times[item][field];profile.calls[field]+=observation_calls[item][field];}
        }
    }
    RayGeometryScope optical_geometry(sim.catalog);
    size_t sensor_index=0;
    for(auto& ship:sim.ships){const auto index=sensor_index++;ship.runtime["commandLink"]=communication_result(sim,ship,network);
        Json power_fallback;const auto& power=query_radar_power(sim,ship,power_fallback);uint32_t phase=2166136261u;for(unsigned char ch:ship.id)phase=(phase^ch)*16777619u;auto bucket=int64_t(std::floor((sim.time+(phase%101)*.00099)*10));const auto& key=ship.id;auto sample=radar_samples.find(key);auto old=ship.runtime.find("radar");
        if(dt==0||sample==radar_samples.end()||sample->second!=bucket||old==ship.runtime.end()||!old->is_object()||flag(*old,"online")!=flag(power,"online")){if(observations[index].is_object()){SystemsHotspotTimer tracking_timer(SystemsHotspot::sensor_tracking);ship.runtime["radar"]=update_sensor_tracks(sim,ship,std::move(observations[index]));}else ship.runtime["radar"]=sensor_state_for_ship(sim,sensor_observer(index),ship.id);radar_samples[key]=bucket;}
        else for(const auto& field:power.items())ship.runtime["radar"][field.key()]=field.value();
        bool refresh_after_weapons=false;if(dt>0){ShipCapabilities fallback;const auto& infrared=capabilities(*sim.catalog,ship,fallback).infrared;refresh_after_weapons=std::any_of(infrared.begin(),infrared.end(),[](const PartCapability& unit){return is_laser_definition(*unit.definition);});}
        if(refresh_after_weapons)deferred_infrared.push_back(&ship);
        step_infrared(sim,ship,dt,!refresh_after_weapons);
        // Infrared camera idlePowerW is already in Simulation's base load.
        ship.runtime["externalPowerW"]=number(network.power[ship.id],"loadW")+number(ship.runtime["radar"],"loadW");
    }
    }
    } // Catalog writes resume after the definition-invariant sensor phase.
    stage("sensors");profile.phase=1;for(auto& ship:sim.ships)step_ai(sim,ship,dt);update_warp_policy(sim);stage("ai");
    if(dt>0){
        profile.phase=2;
        // Gun and laser slew invalidate local collision geometry explicitly;
        // destroyed flags remain live. Armor damage explicitly invalidates
        // geometry before the next optical or projectile query.
        {RayGeometryScope geometry(sim.catalog);
        {StatsMutationScope statistics(sim);WeaponsStatsWriterContext writers(sim);LaserRayTargetsScope ray_targets(sim);for(auto& ship:sim.ships)step_continuous_weapons(sim,ship,dt);statistics.append_profile(timings);}
        stage("weapons");
        // Integrated IR optics share the laser head. Refresh their observation
        // after firing slewed that head, without advancing it a second time.
        for(auto* ship:deferred_infrared)step_infrared(sim,*ship,0);
        } // Geometry remains valid through the read-only optical refresh.
        stage("infraredRefresh");
        if(!sim.is_advancing){profile.phase=3;update_projectiles(sim,dt,network);update_warp_policy(sim);stage("projectiles");}
        else update_warp_policy(sim);
    }
    // Damage marks parts inactive. Simulation::split_disconnected handles the
    // resulting connected components after this callback; split_ship is the
    // explicit command for separating a live part and rejects destroyed parts.
    if(!sim.is_advancing)for(auto& ship:sim.ships)sim.refresh_ship_stats(ship);
    if(profile_enabled)profile.append(timings);
    sim.settings["lastSystemsPerformanceMs"]=std::move(timings);
}

namespace {
bool orbit_safe(const State& state) {
    for(auto id:{"earth","moon"}){auto b=body(id,state.t);double safe=b.r+(std::string(id)=="earth"?100.:0.);if((position(state)-Vec2d{b.x,b.y}).length()<=safe)return false;}return true;
}
State coast_to(State state,double end,double step=30) {
    if(!std::isfinite(end)||end<state.t-1e-8)throw std::invalid_argument("Invalid coast time");
    while(state.t<end-1e-8){state=rk4(state,std::min(step,end-state.t));if(!orbit_safe(state))throw std::runtime_error("Predicted trajectory intersects Earth atmosphere or Moon");}return state;
}
double rcs_torque(Catalog& c,const Ship& ship) {
    double positive=0,negative=0;auto center=center_of_mass(ship);
    for(const auto& p:ship.parts)if(active(p)){const auto& d=c.definition(p);if(text(d,"category")!="rcs")continue;
        auto lever=Vec2d{number(p,"x"),number(p,"y")}-center;for(const auto& angle:d.value("nozzleAngles",Json::array({0.,PI/2,-PI/2}))){double a=angle.get<double>()+number(p,"angle");double torque=cross(lever,{std::cos(a)*number(d,"forceN",600),std::sin(a)*number(d,"forceN",600)});positive+=std::max(0.,torque);negative+=std::max(0.,-torque);}}
    return std::min(positive,negative);
}
double burn_duration(double mass,double magnitude_ms,const Json& drive) {
    double thrust=std::hypot(number(drive,"fx"),number(drive,"fy")),flow=number(drive,"flowKgS");if(magnitude_ms<1e-8)return 0;
    if(thrust<=0||flow<=0)return INFINITY;double exhaust=thrust/flow;return -mass*std::expm1(-magnitude_ms/exhaust)/flow;
}
Vec2d lambert_seed(const State& start,const State& goal,const std::string& id,int branch) {
    auto b0=body(id,start.t),b1=body(id,goal.t);Vec2d from=position(start)-Vec2d{b0.x,b0.y},to=position(goal)-Vec2d{b1.x,b1.y};double r0=from.length(),r1=to.length(),cs=clamp(from.dot(to)/(r0*r1),-1,1),sn=branch*std::sqrt(std::max(0.,1-cs*cs));
    if(std::abs(1-cs)<1e-10||std::abs(sn)<1e-9)return {NAN,NAN};double A=sn*std::sqrt(r0*r1/(1-cs));
    auto value=[&](double z,double& y){double root=std::sqrt(std::abs(z));double C=std::abs(z)<1e-7?.5-z/24:z>0?(1-std::cos(root))/z:(std::cosh(root)-1)/(-z);double S=std::abs(z)<1e-7?1./6-z/120:z>0?(root-std::sin(root))/(root*root*root):(std::sinh(root)-root)/(root*root*root);if(C<=0)return -1.;y=r0+r1+A*(z*S-1)/std::sqrt(C);if(y<=0)return -1.;return (std::pow(y/C,1.5)*S+A*std::sqrt(y))/std::sqrt(b1.mu);};
    double lo=-4*PI*PI,hi=4*PI*PI-1e-5,y=0;if(value(hi,y)<goal.t-start.t)return {NAN,NAN};for(int i=0;i<75;++i){double mid=(lo+hi)/2,t=value(mid,y);if(t<0||t<goal.t-start.t)lo=mid;else hi=mid;}
    if(value((lo+hi)/2,y)<0)return {NAN,NAN};double f=1-y/r0,g=A*std::sqrt(y/b1.mu);if(std::abs(g)<1e-8)return {NAN,NAN};return Vec2d{b0.vx,b0.vy}+(to-from*f)/g;
}
bool shoot_velocity(const State& start,const State& goal,Vec2d& v,double budget_ms,State& endpoint) {
    for(int iteration=0;iteration<16;++iteration){if((v-velocity(start)).length()*1000>budget_ms*1.2)return false;State s=start;s.vx=v.x;s.vy=v.y;try{endpoint=coast_to(s,goal.t);}catch(...){return false;}auto error=position(goal)-position(endpoint);if(error.length()<.005)return true;
        constexpr double eps=.00001;State sx=start,sy=start;sx.vx=v.x+eps;sx.vy=v.y;sy.vx=v.x;sy.vy=v.y+eps;try{sx=coast_to(sx,goal.t);sy=coast_to(sy,goal.t);}catch(...){return false;}
        Vec2d dx=(position(sx)-position(endpoint))/eps,dy=(position(sy)-position(endpoint))/eps;double determinant=cross(dx,dy);if(!std::isfinite(determinant)||std::abs(determinant)<1e-7)return false;Vec2d correction{(dy.y*error.x-dy.x*error.y)/determinant,(-dx.y*error.x+dx.x*error.y)/determinant};v=v+correction*std::min(1.,.5/std::max(EPS,correction.length()));
    }return false;
}
struct FinitePrediction {State end,middle1,middle2;double duration1=0,duration2=0,mass=0;bool safe=true;};
FinitePrediction finite_transfer(State state,double mass,const Json& drive,double center1,double arrival,Vec2d v1_ms,Vec2d v2_ms,double max_step=10) {
    FinitePrediction out;out.mass=mass;out.duration1=burn_duration(mass,v1_ms.length(),drive);double flow=number(drive,"flowKgS"),mass2=mass-flow*out.duration1;out.duration2=burn_duration(mass2,v2_ms.length(),drive);
    double start1=center1-out.duration1/2,end1=start1+out.duration1,start2=arrival-out.duration2,end2=arrival;
    if(!std::isfinite(out.duration1)||!std::isfinite(out.duration2)||start1<state.t||start2<end1+1){out.safe=false;return out;}
    double thrust=std::hypot(number(drive,"fx"),number(drive,"fy"));
    std::array<double,6> boundaries{start1,center1,end1,start2,(start2+end2)/2,end2};
    for(double stop:boundaries){while(state.t<stop-1e-9){bool first=state.t>=start1-1e-8&&state.t<end1-1e-8,second=state.t>=start2-1e-8&&state.t<end2-1e-8;double h=std::min({max_step,stop-state.t,first||second?.5:30.});Vec2d a{};if(first||second){Vec2d vector=first?v1_ms:v2_ms;double middle_mass=std::max(1.,out.mass-flow*h*.5);a=vector/std::max(EPS,vector.length())*(thrust/middle_mass/1000);out.mass-=flow*h;}state=rk4(state,h,a);if(!orbit_safe(state)){out.safe=false;return out;}}
        if(std::abs(stop-center1)<1e-7)out.middle1=state;if(std::abs(stop-(start2+end2)/2)<1e-7)out.middle2=state;
    }
    out.end=state;return out;
}
bool solve4(double matrix[4][4],double rhs[4],double result[4]) {
    for(int col=0;col<4;++col){int pivot=col;for(int row=col+1;row<4;++row)if(std::abs(matrix[row][col])>std::abs(matrix[pivot][col]))pivot=row;if(std::abs(matrix[pivot][col])<1e-12)return false;for(int c=col;c<4;++c)std::swap(matrix[col][c],matrix[pivot][c]);std::swap(rhs[col],rhs[pivot]);double divisor=matrix[col][col];for(int c=col;c<4;++c)matrix[col][c]/=divisor;rhs[col]/=divisor;for(int row=0;row<4;++row)if(row!=col){double scale=matrix[row][col];for(int c=col;c<4;++c)matrix[row][c]-=scale*matrix[col][c];rhs[row]-=scale*rhs[col];}}
    for(int i=0;i<4;++i)result[i]=rhs[i];return true;
}
bool fit_finite(const State& start,const State& goal,double mass,const Json& drive,double departure,Vec2d& v1,Vec2d& v2,double budget,FinitePrediction& prediction) {
    constexpr double perturb=.01;
    for(int iteration=0;iteration<9;++iteration){prediction=finite_transfer(start,mass,drive,departure,goal.t,v1,v2);if(!prediction.safe)return false;
        double error[4]={goal.x-prediction.end.x,goal.y-prediction.end.y,(goal.vx-prediction.end.vx)*1000,(goal.vy-prediction.end.vy)*1000};
        if(std::hypot(error[0],error[1])<.005&&std::hypot(error[2],error[3])<.05)return true;
        double matrix[4][4];for(int col=0;col<4;++col){Vec2d a=v1,b=v2;if(col==0)a.x+=perturb;if(col==1)a.y+=perturb;if(col==2)b.x+=perturb;if(col==3)b.y+=perturb;auto shifted=finite_transfer(start,mass,drive,departure,goal.t,a,b);if(!shifted.safe)return false;matrix[0][col]=(shifted.end.x-prediction.end.x)/perturb;matrix[1][col]=(shifted.end.y-prediction.end.y)/perturb;matrix[2][col]=(shifted.end.vx-prediction.end.vx)*1000/perturb;matrix[3][col]=(shifted.end.vy-prediction.end.vy)*1000/perturb;}
        double correction[4];if(!solve4(matrix,error,correction))return false;double length=std::sqrt(correction[0]*correction[0]+correction[1]*correction[1]+correction[2]*correction[2]+correction[3]*correction[3]);double scale=std::min(1.,500/std::max(EPS,length));v1=v1+Vec2d{correction[0],correction[1]}*scale;v2=v2+Vec2d{correction[2],correction[3]}*scale;if(v1.length()+v2.length()>budget)return false;
    }return false;
}
void stop_navigation(Simulation& sim,Ship& ship,const std::string& reason) {ship.runtime["navigation"]={{"active",false},{"status",reason}};if(ship.id==sim.player_id){sim.executing=false;sim.engine_latched=false;sim.event(reason);}ship.runtime["commandThrottle"]=0;}
}

Json plan_transfer(Simulation& sim,std::string target_id,double duration) {
    if(!std::isfinite(duration)||duration<15||duration>172800)throw std::invalid_argument("Transfer duration must be 15 seconds to 48 hours");
    auto* own=sim.player();auto observed=navigation_target_state(sim,target_id);if(!target_orbit_available(sim,target_id)||observed.is_null())throw std::runtime_error("请先设定目标并等待轨道计算完成");auto t=target(sim,target_id);if(t.valid)t.state=state_from_json(observed["state"]);if(!own||!t.valid||t.id==own->id||t.key.rfind("body:",0)==0)throw std::invalid_argument("Select a ship or KKV rendezvous target");
    if(sim.executing)throw std::runtime_error("Stop the active maneuver before replanning");if(!sim.controllable(*own))throw std::runtime_error("Ship cannot be controlled");
    auto drive=sim.drive(*own);double thrust=std::hypot(number(drive,"fx"),number(drive,"fy")),mass=number(own->stats,"massKg");double torque=rcs_torque(*sim.catalog,*own);
    if(thrust<=0||number(drive,"flowKgS")<=0||torque<=0)throw std::runtime_error("Main engine and bidirectional RCS required");
    double budget=sim.remaining_dv(*own)*.975;double inertia=number(own->stats,"inertiaKgM2",number(own->stats,"inertia",1));double turn_lead=std::max(20.,2*std::sqrt(PI*inertia/std::max(1.,torque))+5);
    State goal=coast_to(t.state,sim.time+duration);double stand_off=std::max(.2,(number(own->stats,"radius",10)+number(observed,"radiusM",1)+80)/1000);
    auto primary_pose=body(primary_body(goal),goal.t);
    Vec2d tangent=velocity(goal)-Vec2d{primary_pose.vx,primary_pose.vy};if(tangent.length()<EPS)tangent={1,0};goal.x-=tangent.x/tangent.length()*stand_off;goal.y-=tangent.y/tangent.length()*stand_off;
    double departure=sim.time+turn_lead;for(const auto& node:sim.nodes)if(number(node,"time")>sim.time+turn_lead){departure=number(node,"time");break;}
    std::string primary=primary_body(own->state);
    Json best;double least=INFINITY;
    for(int branch:{1,-1,0}) {
        double center=departure;Vec2d first,second;FinitePrediction finite;bool valid=false;
        for(int pass=0;pass<5;++pass){if(center>=goal.t-10)break;State start;try{start=coast_to(own->state,center);}catch(...){break;}
            Vec2d guess;if(branch)guess=lambert_seed(start,goal,primary,branch);else{auto natural=coast_to(start,goal.t);guess=velocity(start)+(position(goal)-position(natural))/(goal.t-center);}
            if(!std::isfinite(guess.x)||!std::isfinite(guess.y))break;State endpoint;if(!shoot_velocity(start,goal,guess,budget,endpoint))break;first=(guess-velocity(start))*1000;second=(velocity(goal)-velocity(endpoint))*1000;
            if(first.length()+second.length()>budget)break;double burn=burn_duration(mass,first.length(),drive);double heading=wrap_angle(std::atan2(first.y,first.x)-std::atan2(number(drive,"fy"),number(drive,"fx")));double required=sim.time+2*std::sqrt(std::abs(wrap_angle(heading-own->state.theta))*inertia/std::max(1.,torque))+burn/2+6;
            if(center<required){center=required+.3;continue;}
            valid=fit_finite(own->state,goal,mass,drive,center,first,second,budget,finite);break;
        }
        if(!valid)continue;double total=first.length()+second.length();if(total>=least)continue;
        double flip=2*std::sqrt(std::abs(wrap_angle(std::atan2(second.y,second.x)-std::atan2(first.y,first.x)))*inertia/std::max(1.,torque))+2;
        if(goal.t-finite.duration2-(center+finite.duration1/2)<flip)continue;
        least=total;Json nodes=Json::array();auto make=[&](const std::string& id,double time,Vec2d vector,double seconds,const State& state){return Json{{"id",id},{"time",time},{"vector",point_json(vector)},{"dvx",vector.x/1000},{"dvy",vector.y/1000},{"burnS",seconds},{"deliveredX",0},{"deliveredY",0},{"state","pending"},{"done",false},{"committed",true},{"anchorState",state_to_json(state)}};};
        nodes.push_back(make("n1",center,first,finite.duration1,finite.middle1));nodes.push_back(make("n2",goal.t-finite.duration2/2,second,finite.duration2,finite.middle2));
        best={{"nodes",nodes},{"targetId",t.key},{"arrivalTime",goal.t},{"durationS",duration},{"deltaVMS",total},{"availableDeltaVMS",budget},{"terminalErrorM",(position(finite.end)-position(goal)).length()*1000},{"terminalVelocityErrorMS",(velocity(finite.end)-velocity(goal)).length()*1000},{"model","Earth-Moon RK4 with finite thrust, mass flow and two-burn differential correction"},{"status","planned"}};
    }
    if(best.is_null())throw std::runtime_error("No safe finite-thrust transfer within the specified time, attitude authority and delta-v budget");
    sim.nodes=best["nodes"];sim.target_id=t.key;own->target_id=t.key;own->runtime["maneuverPlan"]=best;
    // The finite-thrust planner and the map editor share one canonical plan.
    // Project inertial impulses onto their actual anchored orbital axes once.
    navigation_restore_plan(sim);own->runtime["maneuverPlan"]["selectedId"]="n1";
    best["nodes"]=sim.nodes;return best;
}
void execute_plan(Simulation& sim) {
    if(auto* ship=sim.player();ship&&flag(ship->runtime.value("maneuverPlan",Json::object()),"manual")){maneuver_execute(sim);return;}
    auto* own=sim.player();if(!own||sim.nodes.empty())throw std::runtime_error("No maneuver nodes");if(!sim.controllable(*own))throw std::runtime_error("Ship not controllable");
    double sum=0,last_end=sim.time;auto drive=sim.drive(*own);if(rcs_torque(*sim.catalog,*own)<=0||number(drive,"thrustN")<=0)throw std::runtime_error("Engine or bidirectional RCS unavailable");
    for(auto& node:sim.nodes)if(!flag(node,"done")){Vec2d vector=node.contains("vector")?point(node["vector"]):Vec2d{number(node,"dvx")*1000,number(node,"dvy")*1000};double seconds=number(node,"burnS",burn_duration(number(own->stats,"massKg"),vector.length(),drive));double start=number(node,"time")-seconds/2;if(start<sim.time||start<last_end)throw std::runtime_error("Maneuver burn intervals overlap or ignition has passed");last_end=number(node,"time")+seconds/2;node["vector"]=point_json(vector);node["state"]="pending";sum+=vector.length();}
    if(sum>sim.remaining_dv(*own)*.98)throw std::runtime_error("Insufficient delta-v for maneuver plan");
    double estimated_load=number(own->runtime,"loadW"),generation=number(own->runtime,"generationW"),energy=number(own->stats,"energyWh");if(std::max(0.,estimated_load-generation)*(last_end-sim.time)/3600>energy)throw std::runtime_error("Insufficient electrical endurance for route");
    sim.executing=true;sim.engine_latched=false;sim.mode="hold";own->runtime["navigation"]={{"active",true},{"targetId",sim.target_id},{"status","Waiting for maneuver"}};
}
Json navigation_control(Simulation& sim,Ship& ship,double dt) {
    Json result={{"active",false},{"heading",number(ship.runtime,"desiredAngle",ship.hold_angle)},{"throttle",number(ship.runtime,"commandThrottle")},{"maxStep",dt}};
    if(ship.id!=sim.player_id)return result;
    if(!sim.executing)return result;result["active"]=true;result["throttle"]=0;
    auto& navigation=ship.runtime["navigation"];std::string target_id=text(navigation,"targetId",sim.target_id);auto t=target(sim,target_id);auto observed=navigation_target_state(sim,target_id,ship.id);if(!target_id.empty()&&(observed.is_null()||!flag(observed,"orbitReady"))){stop_navigation(sim,ship,"Maneuver stopped: target orbit unavailable");return result;}if(t.valid&&observed.is_object())t.state=state_from_json(observed["state"]);
    if(!target_id.empty()&&(!t.valid||bare_id(target_id)!=bare_id(sim.target_id))){stop_navigation(sim,ship,"Maneuver stopped: target changed or lost");return result;}
    if(!sim.controllable(ship)){stop_navigation(sim,ship,"Maneuver stopped: control or power lost");return result;}
    Json* node=nullptr;for(auto& n:sim.nodes)if(!flag(n,"done")&&text(n,"state")!="done"){node=&n;break;}
    if(!node){stop_navigation(sim,ship,"Maneuver nodes completed");return result;}
    auto drive=sim.drive(ship);double force=std::hypot(number(drive,"fx"),number(drive,"fy")),mass=number(ship.stats,"massKg",1),authority=rcs_torque(*sim.catalog,ship);if(force<=0||authority<=0||sim.remaining_dv(ship)<=0){stop_navigation(sim,ship,"Maneuver stopped: engine, fuel or RCS failed");return result;}
    Vec2d vector=point((*node)["vector"]),remaining=vector-Vec2d{number(*node,"deliveredX"),number(*node,"deliveredY")};double magnitude=remaining.length();
    if(magnitude<.02){(*node)["done"]=true;(*node)["state"]="done";navigation["status"]="Node complete";return result;}
    double duration=burn_duration(mass,magnitude,drive),ignition=number(*node,"time")-number(*node,"burnS",duration)/2;
    if(ship.state.t>number(*node,"time")+std::max(30.,number(*node,"burnS",duration))&&text(*node,"state")!="executing"){stop_navigation(sim,ship,"Maneuver stopped: ignition window missed");return result;}
    double heading=wrap_angle(std::atan2(remaining.y,remaining.x)-std::atan2(number(drive,"fy"),number(drive,"fx"))),inertia=number(ship.stats,"inertiaKgM2",number(ship.stats,"inertia",1)),lead=std::max(60.,2*std::sqrt(PI*inertia/authority)+duration/2);
    if(ship.state.t<ignition-lead){result["maxStep"]=std::max(.001,ignition-lead-ship.state.t);navigation["status"]="Coasting to maneuver";return result;}
    result["heading"]=heading;result["maxStep"]=.05;ship.hold_angle=heading;
    double error=std::abs(wrap_angle(heading-ship.state.theta)),limit=number(drive,"torque")==0?1:std::min(1.,.6*authority/std::abs(number(drive,"torque")));
    if(ship.state.t>=ignition&&error<.02&&std::abs(ship.state.omega)<.008){(*node)["state"]="executing";double throttle=clamp(magnitude/(force/mass*.35),0,limit);result["throttle"]=throttle;navigation["status"]="Finite-thrust maneuver burn";}else navigation["status"]=ship.state.t<ignition?"Aligning before ignition":"Aligning: thrust inhibited";
    return result;
}
void record_navigation_impulse(Simulation& sim,const std::string& id,Vec2d acceleration,double dt) {
    if(id!=sim.player_id||!sim.executing)return;for(auto& node:sim.nodes)if(text(node,"state")=="executing"&&!flag(node,"done")){node["deliveredX"]=number(node,"deliveredX")+acceleration.x*dt*1000;node["deliveredY"]=number(node,"deliveredY")+acceleration.y*dt*1000;break;}
}

struct LaboratorySession::Impl {
    Catalog& catalog;Json parameters,blueprint,weapon,events=Json::array(),timeline=Json::array(),shots=Json::array();
    Json initial_mass,spare_report;
    Simulation world;std::string mode,kind,target_id,target_body_id,material,status="准备试验";
    Vec2d target_origin,origin,direction;std::vector<Vec2d> outline;
    double elapsed=0,duration=0,mass=1,speed=1000,width=.1,height=.1,radius=.05,restitution=.1;
    double distance_m=30,burst_m=0,rate=1,fire_duration=0,next_shot=0,next_frame=0,frame_interval=.05;
    double source_energy=0,optical_energy=0,absorbed_energy=0,waste_heat=0,source_impulse=0;
    int passed_walls=0;
    bool through_path=false;
    double on_target_power=0,peak_temperature=285,peak_surface=285,last_contact=0;
    int fired=0,contacts=0,scheduled=1,ammunition=1,peak_rounds=0;size_t discarded_events=0,total_steps=0;
    bool laser=false,gun=false,payload=false,continuous_laser=false;

    Impl(Catalog& c,Json p):catalog(c),parameters(std::move(p)),world(&c) {
        if(!parameters.is_object())throw std::invalid_argument("Laboratory parameters must be an object");
        mode=text(parameters,"mode","impact");kind=text(parameters,"kind","sphere");auto face=text(parameters,"face","front");
        if(mode!="impact"&&mode!="laser")throw std::invalid_argument("Unknown laboratory mode");
        if(face!="front"&&face!="back"&&face!="top"&&face!="bottom")throw std::invalid_argument("Unknown laboratory impact face");
        auto initial=bounded(parameters,"initialTemperatureK",285,3,20000);peak_temperature=peak_surface=initial;
        double angle=bounded(parameters,"angleDeg",0,-89,89),offset=bounded(parameters,"offsetM",0,-250,250);
        if(parameters.contains("blueprint"))blueprint=catalog.normalize_blueprint(parameters["blueprint"]);
        else {auto p=parameters.contains("part")?parameters["part"]:catalog.default_part("tank-small","p-lab");if(!parameters.contains("part")){p["fuelKg"]=0;p["tankFrame"]=true;p["armor"]=Json::array({{{"id","a1"},{"materialId","M-14"},{"thicknessMm",3},{"gapMm",0}}});}blueprint=catalog.normalize_blueprint({{"name","Armor laboratory"},{"rootId",text(p,"id")},{"parts",Json::array({p})}});}
        world.reset(blueprint,false);initial_mass=catalog.mass_properties(blueprint["parts"]);auto center=point(initial_mass.at("com"));
        target_id=text(parameters,"targetPartId",text(blueprint,"rootId"));
        for(size_t i=0;i<world.ships.size();++i){auto& body=world.ships[i];body.id=i?"lab-body-"+std::to_string(i):"lab-target";body.faction="neutral";auto cm=point(body.stats["com"]);body.state={(cm.x-center.x)/1000,1e9+(cm.y-center.y)/1000,0,0,0,0,0};for(auto& p:body.parts)p["temperatureK"]=initial;if(find_part(body,target_id))target_body_id=body.id;}
        world.player_id="lab-target";if(target_body_id.empty())throw std::invalid_argument("Unknown laboratory target part");
        auto* body=world.ship(target_body_id);auto* part=find_part(*body,target_id);target_origin=part_position(*body,*part);
        Vec2d normal=face=="front"?Vec2d{1,0}:face=="back"?Vec2d{-1,0}:face=="top"?Vec2d{0,1}:Vec2d{0,-1};normal=rotate(normal,number(*part,"angle"));direction=rotate(normal*-1,angle*PI/180);Vec2d lateral{-direction.y,direction.x};
        laser=mode=="laser";const auto requested_gun=text(parameters,"gunId",kind);gun=false;if(!laser)for(const auto& candidate:catalog.weapons.at("guns"))if(text(candidate,"id")==requested_gun){gun=true;break;}const bool kkv_shape=kind=="small"||kind=="basic"||kind=="large",legacy_payload=kind=="fragment"||kind=="nuclear"||kind=="he";const auto selected_head=text(parameters,"kkvWarheadId",legacy_payload?kind:"kinetic");payload=!laser&&!gun&&(legacy_payload||(kkv_shape&&selected_head!="kinetic"));
        if(laser){weapon=spec(catalog,"lasers",text(parameters,"laserId","small"));distance_m=bounded(parameters,"distanceKm",.03,.01,1000)*1000;duration=bounded(parameters,"durationS",1,.1,1e12);continuous_laser=flag(parameters,"continuousLaser");frame_interval=std::max(.02,std::min(1.,duration/88));}
        else {
            mass=bounded(parameters,"massKg",1,.001,1e6);speed=bounded(parameters,"speedMS",1000,.1,30000);width=bounded(parameters,"widthM",.01,.001,50);height=bounded(parameters,"heightM",width,.001,50);restitution=bounded(parameters,"restitution",.1,0,1);material=text(parameters,"materialId","M-14");if(!catalog.materials.contains(material))throw std::invalid_argument("Unknown laboratory projectile material");
            weapon=gun?spec(catalog,"guns",requested_gun):kind=="small"||kind=="basic"||kind=="large"||payload?kkv_spec(catalog,Json{{"kkvSizeId",text(parameters,"kkvSizeId",legacy_payload?"basic":kind)},{"kkvWarheadId",selected_head}}):Json::object();if(kind!="sphere"&&kind!="block"&&kind!="polygon"&&!gun&&weapon.empty())throw std::invalid_argument("Unknown laboratory projectile shape");
            if(gun&&is_ciws_weapon_spec(weapon)){const auto selected=ciws_ammunition(weapon,parameters);mass=selected.mass_kg;speed=selected.speed_ms;width=height=selected.radius_m*2;}
            if(kind=="polygon")outline=laboratory_polygon(parameters);else if(kind!="sphere"&&!gun&&!payload)outline={{-width/2,-height/2},{width/2,-height/2},{width/2,height/2},{-width/2,height/2}};
            radius=payload?std::min(width,height)/2:width/2;if(!outline.empty()){radius=0;for(auto v:outline)radius=std::max(radius,v.length());}
            burst_m=bounded(parameters,"burstDistanceM",kind=="fragment"?5:kind=="nuclear"?20:payload?number(weapon,"burstDistanceKm")*1000:0,0,500000);distance_m=gun?bounded(parameters,"shotDistanceKm",.03,.001,200)*1000:std::max(30.,number(body->stats,"radius",10)*2+10);distance_m=std::max(distance_m,burst_m*1.4);
            fire_duration=gun?bounded(parameters,"fireDurationS",2,.04,1e12):0;rate=gun?number(weapon,"rateHz",1):1;ammunition=gun?int(bounded(parameters,"ammoRounds",number(weapon,"capacityRounds"),1,number(weapon,"capacityRounds"))):1;
            scheduled=gun&&text(parameters,"fireMode","single")=="continuous"?int(std::min(double(ammunition),std::ceil(fire_duration*rate-1e-9))):1;frame_interval=std::max(.02,std::min(1.,(distance_m/speed+fire_duration+3)/88));
        }
        origin=target_origin-direction*(distance_m/1000)-lateral*(offset/1000);capture(true);
    }
    void record(Json event){events.push_back(std::move(event));if(events.size()>512){events.erase(events.begin());++discarded_events;}}
    bool source_active() const {return laser?(continuous_laser||elapsed<duration-1e-9):(fired<scheduled||!shots.empty()||!world.projectiles.empty());}
    Json body_states() const {Json out=Json::array();for(const auto& s:world.ships)out.push_back({{"id",s.id},{"state",state_to_json(s.state)},{"parts",s.parts},{"mass",s.stats},{"crashed",s.crashed}});return out;}
    Json all_parts() const {Json out=Json::array();for(const auto& s:world.ships)for(const auto& p:s.parts)out.push_back(p);return out;}
    Json laser_state() const {
        return {{"typeId",text(parameters,"laserId","small")},{"distanceKm",distance_m/1000},
            {"sourceEnergyJ",source_energy},{"sourceEnergyWh",source_energy/3600},{"opticalEnergyJ",optical_energy},
            {"wasteHeatJ",waste_heat},{"absorbedJ",absorbed_energy},{"onTargetPowerW",on_target_power},
            {"temperatureK",peak_temperature},{"surfaceTemperatureK",peak_surface},
            {"exposureS",continuous_laser?elapsed:std::min(elapsed,duration)},{"status",status},{"continuous",continuous_laser},
            {"passedWalls",passed_walls},{"throughPath",through_path},{"origin",point_json(origin)},{"direction",point_json(direction)}};
    }
    void capture(bool force=false){if(!flag(parameters,"recordTimeline"))return;if(!force&&elapsed<next_frame&&last_contact!=elapsed)return;
        Json combined=shots;for(const auto& p:world.projectiles)if(combined.size()<64)combined.push_back(p);
        Json value={{"time",elapsed},{"state",state_to_json(world.ships.front().state)},{"parts",all_parts()},{"bodies",body_states()},{"projectiles",combined},{"sourceEnergyJ",source_energy},{"contacts",contacts},{"debris",world.expanded_debris_records()},{"beams",world.beams},{"laserStatus",status}};
        if(laser){value["laser"]=laser_state();value["sourceActive"]=source_active();}
        if(timeline.size()>=127){Json compact=Json::array();compact.push_back(timeline[0]);for(size_t i=2;i+1<timeline.size();i+=2)compact.push_back(std::move(timeline[i]));timeline=std::move(compact);}
        if(!timeline.empty()&&number(timeline.back(),"time")==elapsed)timeline.back()=std::move(value);else timeline.push_back(std::move(value));next_frame=elapsed+frame_interval;
    }
    void emit_shot(){double error=gun?(world.random01()+world.random01()-1)*number(weapon,"spreadRad")*(1+std::pow(distance_m/1000/std::max(.001,number(weapon,"spreadScaleKm",1)),2)):0;auto dir=rotate(direction,error);State s;s.x=origin.x;s.y=origin.y;s.vx=dir.x*speed/1000;s.vy=dir.y*speed/1000;s.theta=std::atan2(dir.y,dir.x);s.t=elapsed;
        Json q={{"id","lab-r"+std::to_string(fired+1)},{"state",state_to_json(s)},{"massKg",mass},{"radiusM",radius},{"kind",kind},{"hitParts",Json::array()},{"bornS",elapsed},{"age",0},{"active",true}};
        if(gun){q["kind"]="bullet";q["gunId"]=text(weapon,"id");q["dryMassKg"]=mass;q["status"]="ballistic";q["health"]=1;q["maxAgeS"]=number(weapon,"lifetimeS",20);if(is_ciws_weapon_spec(weapon)){const auto payload=ciws_projectile_payload(ciws_ammunition(weapon,parameters));for(const auto& field:payload.items())q[field.key()]=field.value();}}
        if(payload){q["motorEnableAgeS"]=0.;q["id"]="w"+std::to_string(world.next_id++);q["ownerId"]="lab-source";q["targetId"]="ship:"+target_body_id;q["burstDistanceKm"]=burst_m/1000;q["health"]=100;q["temperatureK"]=285;q["status"]="ballistic";q["guidanceFailed"]=true;q["remainingDvMS"]=0;q["kkvSizeId"]=text(weapon,"kkvSizeId","basic");q["kkvWarheadId"]=text(weapon,"kkvWarheadId",kind);q["kind"]=q["kkvSizeId"];q["aiControlled"]=false;world.projectiles.push_back(q);}else shots.push_back(q);
        ++fired;next_shot=fired/rate;source_impulse+=mass*speed;source_energy+=.5*mass*speed*speed;if(gun&&is_ciws_weapon_spec(weapon))source_energy+=ciws_ammunition(weapon,parameters).explosive_mass_kg*4.184e6;peak_rounds=std::max(peak_rounds,int(shots.size()));
    }
    void step_laser(double h){
        on_target_power=0;world.beams=Json::array();
        double exposure=continuous_laser?h:std::min(h,std::max(0.,duration-(elapsed-h)));
        if(exposure<=0){status="照射完成 · 继续观察";return;}
        passed_walls=0;through_path=false;
        const auto budget=laser_energy_budget(weapon,number(weapon,"electricalPowerW")*exposure);double electric=budget.electrical_j,optical=budget.optical_j;source_energy+=electric;optical_energy+=optical;waste_heat+=budget.waste_heat_j;
        Ship emitter_ship;emitter_ship.id="lab-emitter";emitter_ship.state.x=origin.x;emitter_ship.state.y=origin.y;emitter_ship.stats={{"com",{{"x",0},{"y",0}}}};Json emitter=catalog.default_part(text(weapon,"partId"),"p-lab-emitter");emitter["x"]=0;emitter["y"]=0;
        auto hit=first_laser_hit(world,origin,origin+direction*number(weapon,"rangeKm"),emitter_ship.id,"",weapon);
        passed_walls=hit.passed_walls;
        if(std::isfinite(hit.fraction)&&!hit.planet&&(!hit.ship_id.empty()||!hit.projectile_id.empty())){
            deposit_laser(world,emitter_ship,emitter,weapon,hit,origin,optical,exposure);
            const auto& beam=world.beams.back();
            absorbed_energy+=number(beam,"absorbedJ");on_target_power=number(beam,"powerW");
            status=hit.rear_wall?"穿过前壁 · 照射后壁 "+hit.part_id:
                   passed_walls?"穿过罐壁 · 照射 "+hit.part_id:"照射 "+hit.part_id;
            if(events.empty()||text(events.back(),"partId")!=hit.part_id||text(events.back(),"type")!="laser-hit"||
               number(events.back(),"passedWalls")!=passed_walls)
                record({{"type","laser-hit"},{"partId",hit.part_id},{"time",elapsed},{"bodyId",hit.ship_id},
                        {"powerW",on_target_power},{"passedWalls",passed_walls},{"rearWall",hit.rear_wall}});
            if(auto* body=world.ship(hit.ship_id))if(auto* p=find_part(*body,hit.part_id)){
                peak_temperature=std::max(peak_temperature,number(*p,"temperatureK",285));
                peak_surface=std::max(peak_surface,number(*p,"laserSurfaceTemperatureK",285));
            }
        }else if(!std::isfinite(hit.fraction)&&passed_walls>=2&&passed_walls%2==0){
            through_path=true;
            status="已贯穿 · 光束穿出靶体";
            if(events.empty()||text(events.back(),"type")!="laser-through")
                record({{"type","laser-through"},{"time",elapsed},{"passedWalls",passed_walls}});
        }else status=distance_m/1000>number(weapon,"rangeKm")?"超出该型激光范围":"光路未命中 / 被遮挡";
        if(!source_active()){
            // The last fractional exposure has already been integrated. Its
            // energy belongs in the report, but no beam is on at frame end.
            status="照射完成 · "+status;
            world.beams=Json::array();
            on_target_power=0;
        }
    }
    bool step_rounds(double h,const std::map<std::string,State>& previous){
        if(shots.empty())return false;
        // CCD refinement, successive rounds and penetration continuations share
        // local hulls for this tick. Damage invalidates the affected part in place.
        RayGeometryScope geometry(&catalog);
        bool contacted=false;
        Json survivors=Json::array();
        survivors.get_ref<Json::array_t&>().reserve(shots.size());
        for(auto& shot:shots){
            auto st=state_from_json(shot["state"]);
            double step_h=h+std::max(0.,number(shot,"cppCollisionCarryS"));
            shot.erase("cppCollisionCarryS");
            if(gun)shot["age"]=std::max(0.,elapsed-number(shot,"bornS"));
            // Non-gun test articles can cross several strips in one lab tick.
            // Spend only the time left after each contact. The next sweep
            // starts at that contact with the actual outgoing velocity.
            for(int pass=0;pass<32;++pass){
                const auto old=st;
                st.x+=st.vx*step_h;st.y+=st.vy*step_h;st.t=elapsed;
                Hit best;
                for(auto& body:world.ships)if(!body.crashed){
                    auto at=previous.find(body.id);
                    auto old_body=at==previous.end()?body.state:at->second;
                    if(pass>0)old_body=linear_state_at(body.state,old.t);
                    const auto skip=gun?projectile_contact_skip(catalog,body,shot,old):text(shot,"lastMemberPart");
                    auto hit=gun?swept_ship_hit(catalog,body,old,st,number(shot,"radiusM"),skip):
                        outline.empty()?ray_ship(catalog,body,position(old)+position(body.state)-position(old_body),position(st),
                                                 number(shot,"radiusM"),skip,!skip.empty()):
                                        swept_polygon_ship(catalog,body,old_body,old,st,outline,skip);
                    if(outline.empty()&&std::isfinite(hit.fraction))hit.world=position(old)+(position(st)-position(old))*hit.fraction;
                    if(hit.fraction<best.fraction&&std::find(shot["hitParts"].begin(),shot["hitParts"].end(),Json(hit.part_id))==shot["hitParts"].end())best=hit;
                }
                if(std::isfinite(best.fraction))contacted=true;
                if(gun&&std::isfinite(best.fraction)){auto contact=segment_state(old,st,best.fraction);shot["state"]=state_to_json(contact);shot["age"]=contact.t-number(shot,"bornS");deposit_projectile_impact(world,shot,contact,best,world.projectiles);if(text(shot,"status")=="spent")break;continue_ballistic_round(world,shot,elapsed,world.projectiles);if(text(shot,"status")=="spent")break;st=state_from_json(shot["state"]);
                }else if(std::isfinite(best.fraction))if(auto* body=world.ship(best.ship_id))if(auto* p=find_part(*body,best.part_id)){
                    const bool member=member_contact(catalog,*p);
                    const auto contact=segment_state(old,st,best.fraction);
                    const auto contact_time=member?contact.t:elapsed;
                    const auto pose=member?linear_state_at(body->state,contact_time):body->state;
                    const auto lever=(best.world-position(pose))*1000;
                    const Vec2d contact_velocity=velocity(pose)+Vec2d{-pose.omega*lever.y,pose.omega*lever.x}/1000;
                    const Vec2d rel=velocity(st)-contact_velocity;
                    double relative_speed=rel.length()*1000,normal_speed=std::abs(rel.dot(best.normal))*1000;auto face=face_for(best.local);double at=face=="front"||face=="back"?best.local.y:best.local.x;
                    double diameter=std::min(width,height);if(kind=="polygon"){auto tangent=rotate({-best.normal.y,best.normal.x},-st.theta);double lo=INFINITY,hi=-INFINITY;for(auto v:outline){lo=std::min(lo,v.dot(tangent));hi=std::max(hi,v.dot(tangent));}diameter=std::max(.001,hi-lo);}
                    double angle=relative_speed>0?std::acos(clamp(normal_speed/relative_speed,0,1))*180/PI:0,energy=.5*mass*normal_speed*normal_speed;auto impact_contact=with_impact_kinematics({{"timeS",contact_time},{"face",face},{"atM",at},{"kind","impact"},{"massKg",mass},{"speedMS",relative_speed},{"angleDeg",angle},{"diameterM",diameter},{"spherical",kind=="sphere"},{"projectileMaterialId",material}},pose,*p,body->stats,best.normal,rel*1000);auto material_local=best.local;if(flag(*p,"mirrored"))material_local.y=-material_local.y;impact_contact["positionLocalM"]=point_json(material_local);
                    // Use the rotating surface's effective normal mass. Contact
                    // work is evaluated on intact material before committing wear.
                    const double body_mass=std::max(1e-9,number(body->stats,"massKg"));
                    const double inertia=std::max(1e-9,number(body->stats,"inertiaKgM2",number(body->stats,"inertia",1)));
                    const double vn=rel.dot(best.normal)*1000;
                    const double denom=1/mass+1/body_mass+std::pow(cross(lever,best.normal),2)/inertia;
                    const double area=PI*std::pow(diameter*1.5,2);
                    double transmitted=0;
                    bool penetrated=false;
                    Json result;
                    if(member){
                        mark_swept_member(impact_contact,*p,material_local,outline.empty()?radius:0.);
                        const double work=member_work(*p,catalog.definition(*p),impact_contact);
                        energy=.5*std::pow(std::max(0.,-vn),2)/denom;
                        ImpactPreparation prep;
                        const double residual=impact_damage_residual_prepared(catalog,*p,energy,area,impact_contact,&prep);
                        transmitted=energy>0.?clamp((residual-work)/energy,0.,1.):0.;
                        penetrated=transmitted>1.e-9;
                        const double deposited=energy*(1.-(penetrated?transmitted:restitution*restitution));
                        impact_contact["depositedEnergyJ"]=deposited;
                        result=impact_damage_prepared(catalog,*p,penetrated?energy:deposited,area,impact_contact,&prep);
                        result["energyJ"]=energy;
                        result["structuralAbsorbedJ"]=std::max(0.,deposited-number(result,"absorbedJ"));
                        result["depositedEnergyJ"]=deposited;
                        result["residualJ"]=penetrated?energy*transmitted:0.;
                        result["transmittedFraction"]=penetrated?transmitted:0.;
                        result["penetrated"]=penetrated;
                        result["stopped"]=!penetrated;
                        reuse_json_storage((*p)["lastArmorImpact"],result);
                    }else{
                        result=impact_damage_at(catalog,*p,energy,area,impact_contact);
                        penetrated=flag(result,"penetrated");
                        transmitted=clamp(number(result,"transmittedFraction"),0.,1.);
                    }
                    const double retention=penetrated?std::sqrt(transmitted):-restitution;
                    double impulse_ns=std::max(0.,-vn)*(1-retention)/denom;auto impulse=best.normal*-impulse_ns;
                    body->state.vx+=impulse.x/body_mass/1000;body->state.vy+=impulse.y/body_mass/1000;body->state.omega+=cross(lever,impulse)/inertia;st.vx-=impulse.x/(mass*1000);st.vy-=impulse.y/(mass*1000);st.theta=std::atan2(st.vy,st.vx);auto outgoing=velocity(st)-velocity(body->state);
                    if(member){
                        // Start just inside the strip on a pass, or outside on a
                        // bounce. Offset exceeds the lab origin's roundoff.
                        const double offset=(penetrated?-1.:1.)*.0002/1000;
                        st.x=contact.x+offset*best.normal.x;st.y=contact.y+offset*best.normal.y;st.t=contact.t;
                        shot["lastMemberPart"]=best.part_id;
                    }else{
                        st.x=best.world.x+(penetrated?-1:1)*best.normal.x*(radius+.0001)/1000;
                        st.y=best.world.y+(penetrated?-1:1)*best.normal.y*(radius+.0001)/1000;
                        shot["hitParts"].push_back(best.part_id);
                    }
                    shot["status"]=penetrated?"passed":"bounced";
                    result["partId"]=best.part_id;result["bodyId"]=body->id;result["time"]=contact_time;result["angleDeg"]=angle;result["speedMS"]=relative_speed;result["outgoingSpeedMS"]=outgoing.length()*1000;result["impulseNs"]=impulse_ns;result["contactNormal"]=point_json(best.normal);result["contactLeverM"]=point_json(lever);result["projectileContactSpanM"]=diameter;result["ricochet"]=!penetrated;result["bodyVelocityMS"]=std::hypot(body->state.vx,body->state.vy)*1000;result["bodyOmega"]=body->state.omega;result["consequence"]=flag(*p,"destroyed")?"零件损毁":flag(*p,"breached")?"船壳击穿 / 资源泄漏":flag(*p,"electronicsFailed")?"电子设备失效":"装甲阻挡 / 局部损伤";record(std::move(result));++contacts;last_contact=elapsed;
                    if(outgoing.length()*1000<1){shot["status"]="spent";break;}
                    if(member){
                        step_h=elapsed-st.t;
                        if(step_h>1.e-10){
                            if(pass==31)shot["cppCollisionCarryS"]=step_h;
                            continue;
                        }
                    }
                }
                break;
            }
            if(text(shot,"status")=="spent")continue;
            shot["state"]=state_to_json(st);shot["age"]=elapsed-number(shot,"bornS");bool expired=gun&&number(shot,"age")>=number(weapon,"lifetimeS",45);bool beyond=(position(st)-target_origin).length()*1000>distance_m*3+500;if(!expired&&!beyond)survivors.push_back(std::move(shot));
        }shots=std::move(survivors);return contacted;
    }
    void step(double h){
        if(!laser&&fired<scheduled&&next_shot<=elapsed+1e-9)emit_shot();
        std::map<std::string,State> previous;std::map<std::string,Vec2d> before_mass;for(auto& body:world.ships){previous[body.id]=body.state;before_mass[body.id]=point(body.stats.at("com"));}
        world.advance_local_vacuum(h);elapsed=world.time;
        // The saved CCD start pose uses the old COM frame. Local integration
        // can change that frame through resource loss, damage or separation.
        for(const auto& body:world.ships){auto start=previous.find(body.id);auto mass=before_mass.find(body.id);if(start==previous.end()||mass==before_mass.end())continue;auto shift=rotate(point(body.stats.at("com"))-mass->second,start->second.theta);start->second.x+=shift.x/1000;start->second.y+=shift.y/1000;start->second.vx-=start->second.omega*shift.y/1000;start->second.vy+=start->second.omega*shift.x/1000;}
        bool changed=laser;
        if(laser)step_laser(h);
        else{
            changed=step_rounds(h,previous);
            if(!world.projectiles.empty()){
                update_projectiles(world,h,communication_network(world),0,0,true);
                changed=true;
            }
            status=source_active()?"弹体飞行 / 接触中":"发射已完成 · 继续观察";
        }
        // The vacuum step already emitted debris, split hulls and refreshed
        // their stats. Only repeat those passes if later contacts could modify them.
        bool split_pending=false;
        if(changed)for(auto& body:world.ships){
            emit_destroyed_debris(world,body,body.stats);
            world.refresh_ship_stats(body);
            if(!split_pending)for(const auto& part:body.parts)if(flag(part,"cppTrussSplitPending")||flag(part,"cppFusionSplitPending")){split_pending=true;break;}
        }
        if(split_pending)world.split_disconnected();
        for(const auto& event:world.events){auto value=event;if(!value.is_object())value={{"text",event.dump()},{"time",elapsed}};if(!value.contains("type"))value["type"]="simulation";auto description=text(value,"text");if(description.rfind("Fragment payload burst",0)==0){if(text(value,"type")=="simulation")value["type"]="fragment-burst";value["partId"]=target_id;if(!value.contains("fragments"))value["fragments"]=world.projectiles.size();value["consequence"]="释放独立弹片，继续检测实际碰撞";}else if(description.rfind("Nuclear gameplay radiation pulse",0)==0){if(text(value,"type")=="simulation")value["type"]="nuclear-burst";value["partId"]=target_id;value["consequence"]="距离衰减辐射脉冲与热故障";}if(description.rfind("Impact: ",0)==0&&value.contains("energyJ")){++contacts;last_contact=elapsed;}record(std::move(value));}world.events=Json::array();++total_steps;capture();
    }
    Json report(bool include_timeline,Json out=Json::object()) const {
        // Keep both the flat list (audio/report export) and per-hull poses.
        // Refill disjoint trees in a recycled display snapshot without letting
        // the UI read from the worker's simulation or freeing it on each draw.
        if(!out.is_object())out=Json::object();
        out["format"]="orbital-armor-lab";out["version"]=3;
        out["model"]="local vacuum / shared native rigid-body collision, armor, payload and laser heat models";
        reuse_json_storage(out["parameters"],parameters);
        reuse_json_storage(out["blueprint"],blueprint);
        out["time"]=elapsed;out["sourceEnergyJ"]=source_energy;
        reuse_json_storage(out["events"],events);
        out["discardedEventCount"]=discarded_events;out["totalSteps"]=total_steps;
        auto array_field=[&](const char* key,size_t size)->Json::array_t&{
            auto& field=out[key];if(!field.is_array())field=Json::array();
            auto& rows=field.get_ref<Json::array_t&>();rows.resize(size);return rows;
        };
        size_t count=0;
        for(const auto& body:world.ships)count+=body.parts.size();
        auto& bodies=array_field("bodies",world.ships.size());
        auto& parts=array_field("parts",count);
        size_t bi=0,pi=0;
        for(const auto& body:world.ships){
            auto& row=bodies[bi++];
            row["id"]=body.id;row["state"]=state_to_json(body.state);row["crashed"]=body.crashed;
            reuse_json_storage(row["mass"],body.stats);
            reuse_json_storage(row["parts"],body.parts);
            for(const auto& part:body.parts)reuse_json_storage(parts[pi++],part);
        }
        out["state"]=state_to_json(world.ships.front().state);
        out["debris"]=world.expanded_debris_records();
        reuse_json_storage(out["beams"],world.beams);
        reuse_json_storage(out["weapons"],world.projectiles);
        reuse_json_storage(out["projectiles"],shots);
        out["rngState"]=world.rng_state;out["sourceActive"]=source_active();
        out["observationUnlimited"]=true;out["status"]=status;
        Json initial={{"x",origin.x},{"y",origin.y},{"vx",direction.x*speed/1000},{"vy",direction.y*speed/1000},{"theta",std::atan2(direction.y,direction.x)},{"status",source_active()?"approaching":"completed"}};out["projectile"]=shots.empty()?initial:shots.back();
        double momentum_x=0,momentum_y=0;for(const auto& body:world.ships){momentum_x+=number(body.stats,"massKg")*body.state.vx*1000;momentum_y+=number(body.stats,"massKg")*body.state.vy*1000;}out["targetMomentumNs"]=std::hypot(momentum_x,momentum_y);out["targetMomentumVectorNs"]={{"x",momentum_x},{"y",momentum_y}};
        if(laser)out["laser"]=laser_state();
        else out["ballistics"]={{"fired",fired},{"contacts",contacts},{"scheduled",scheduled},{"ammoLeft",ammunition-fired},{"capacityRounds",gun?number(weapon,"capacityRounds"):1},{"rateHz",rate},{"active",shots.size()+world.projectiles.size()},{"peak",peak_rounds},{"sourceImpulseNs",source_impulse},{"projectiles",shots}};
        if(!outline.empty()){out["projectileShape"]={{"kind",kind},{"vertices",Json::array()},{"boundingRadiusM",radius}};for(auto v:outline)out["projectileShape"]["vertices"].push_back(point_json(v));}
        if(include_timeline&&flag(parameters,"recordTimeline")){out["timeline"]=timeline;Json final={{"time",elapsed},{"state",out["state"]},{"parts",out["parts"]},{"bodies",out["bodies"]},{"projectiles",shots},{"debris",world.expanded_debris_records()},{"beams",world.beams},{"sourceEnergyJ",source_energy},{"contacts",contacts},{"laserStatus",status}};if(laser){final["laser"]=out.at("laser");final["sourceActive"]=source_active();}for(const auto& p:world.projectiles)if(final["projectiles"].size()<64)final["projectiles"].push_back(p);if(!out["timeline"].empty()&&number(out["timeline"].back(),"time")==elapsed)out["timeline"].back()=std::move(final);else out["timeline"].push_back(std::move(final));}
        return out;
    }
};
LaboratorySession::LaboratorySession(Catalog& c,Json p):impl_(std::make_unique<Impl>(c,std::move(p))){}
LaboratorySession::LaboratorySession(std::shared_ptr<Catalog> c,Json p):catalog_owner_(std::move(c)),impl_(std::make_unique<Impl>(*catalog_owner_,std::move(p))){}
LaboratorySession::~LaboratorySession()=default;
void LaboratorySession::advance(double seconds,double budget,const std::atomic<bool>* cancel){if(!std::isfinite(seconds)||seconds<0||!std::isfinite(budget)||budget<0)throw std::invalid_argument("Invalid laboratory slice");auto start=std::chrono::steady_clock::now();double left=seconds;while(left>1e-9){if(cancel&&cancel->load())throw std::runtime_error("试验已取消");double h=std::min(left,impl_->laser?.05:.01);if(!impl_->laser&&impl_->fired<impl_->scheduled&&impl_->next_shot>impl_->elapsed+1e-9)h=std::min(h,impl_->next_shot-impl_->elapsed);impl_->step(h);left-=h;if(budget>0&&std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()>=budget)break;}}
Json LaboratorySession::report(bool timeline)const{return impl_->report(timeline);}
Json LaboratorySession::live_report(){
    auto result=impl_->report(false,std::move(impl_->spare_report));
    result["live"]=true;
    result["initialMass"]=impl_->initial_mass;
    return result;
}
void LaboratorySession::recycle_live_report(Json& previous){
    impl_->spare_report=std::move(previous);
}
bool LaboratorySession::source_active()const{return impl_->source_active();}
double LaboratorySession::time()const{return impl_->elapsed;}
double LaboratorySession::presentation_rate()const {if(impl_->laser)return std::max(1.,std::min(30.,impl_->duration/15));if(impl_->gun)return std::max(1.,std::min(30.,(impl_->distance_m/impl_->speed+impl_->fire_duration+1)/10));return impl_->contacts?.2:std::max(.00005,std::min(.25,impl_->distance_m/impl_->speed/2));}
Json laboratory_trial(Catalog& catalog,Json p,const std::atomic<bool>* cancel){
    auto start=std::chrono::steady_clock::now();auto check=[&]{if(cancel&&cancel->load())throw std::runtime_error("试验已取消");double limit=number(p,"wallBudgetS");if(limit>0&&std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()>limit)throw std::runtime_error("试验离线计算预算用尽；交互实验可继续分步运行。");};check();
    LaboratorySession session(catalog,p);double duration=text(p,"mode","impact")=="laser"?number(p,"durationS",1):std::max(number(p,"fireDurationS",2),number(p,"shotDistanceKm",.03)*1000/number(p,"speedMS",1000))+std::max(3.,number(p,"shotDistanceKm",.03)*3000/number(p,"speedMS",1000));
    // Synchronous export/test helper has a caller-defined observation horizon;
    // the native workspace owns a persistent session and never uses this stop.
    duration=number(p,"observationS",duration);while(session.time()<duration-1e-9){check();session.advance(std::min(.1,duration-session.time()),0,cancel);if(text(p,"mode","impact")!="laser"&&!session.source_active())break;}return session.report();
}
}
