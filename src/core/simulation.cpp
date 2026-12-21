#include "simulation.hpp"
#include "local_vacuum_motion.hpp"
#include "fusion_damage.hpp"
#include "fusion_partition.hpp"
#include "truss_connectivity.hpp"
#include "simulation_workers.hpp"
#include "celestial_transfer.hpp"
#include "resource_part_state.hpp"
#include "stats_scalar_view.hpp"
#include <unordered_set>
#include <atomic>
#include "celestial_system.hpp"
#include "celestial_shape.hpp"
#include "custom_campaign.hpp"
#include "collision.hpp"
#include "ciws_munition.hpp"
#include "projectiles.hpp"
#include "damage_effects.hpp"
#include "systems.hpp"
#include "debris.hpp"
#include "hull_fragment_benchmark.hpp"
#include "cheats.hpp"
#include "navigation.hpp"
#include <array>
#include "thermal.hpp"
#include "thermal_scratch.hpp"
#include <optional>
#include "thermal_loop.hpp"
#include "weapon_thermal.hpp"
#include "engine_thermal.hpp"
#include "thermal_runtime.hpp"
#include "panels.hpp"
#include "armor_frame.hpp"
#include "blueprint_design.hpp"
#include "default_fleet.hpp"
#include "part_limits.hpp"
#include "tank_materials.hpp"
#include "crew_model.hpp"
#include "rcs_spec.hpp"
#include "rcs_geometry.hpp"
#include "view_zoom.hpp"
#include "reactor.hpp"
#include "rtg.hpp"
#include "kkv.hpp"
#include "json_storage.hpp"
#include <set>
#include <limits>
#include <chrono>
#include <sstream>
#include <iomanip>
#include <ctime>
#include <cstring>
#include <exception>
namespace moonflight {
namespace {
bool live(const Json& p){return !flag(p,"destroyed")&&flag(p,"attached",true);}
bool same_reactor_snapshot(const Json& a,const Json& b){
    if(a.type()!=b.type())return false;
    if(a.is_number_float()){const double x=a.get<double>(),y=b.get<double>();return std::memcmp(&x,&y,sizeof(double))==0;}
    if(a.is_array()){if(a.size()!=b.size())return false;for(size_t i=0;i<a.size();++i)if(!same_reactor_snapshot(a[i],b[i]))return false;return true;}
    if(a.is_object()){if(a.size()!=b.size())return false;auto x=a.begin(),y=b.begin();for(;x!=a.end();++x,++y)if(x.key()!=y.key()||!same_reactor_snapshot(x.value(),y.value()))return false;return true;}
    return a==b;
}
double sq(double x){return x*x;}
// Ordered fixed schemas can retain their map nodes between resource steps.
// Scalars keep their original JSON types and bits; obsolete imported fields
// are erased by the same merge rule as a complete object replacement.
void assign_ordered_fields(Json& object,std::initializer_list<std::pair<const char*,Json>> fields){
    if(!object.is_object())object=Json::object();auto& values=object.get_ref<Json::object_t&>();auto at=values.begin();
    for(const auto& field:fields){const std::string_view key=field.first;while(at!=values.end()&&std::string_view(at->first)<key)at=values.erase(at);
        if(at!=values.end()&&std::string_view(at->first)==key){reuse_json_storage(at->second,field.second);++at;}
        else {at=values.emplace_hint(at,field.first,field.second);++at;}
    }
    values.erase(at,values.end());
}

struct ResourceThermalDefinitions {
    static thread_local ResourceThermalDefinitions* current;
    Catalog* catalog;uint64_t epoch;ResourceThermalDefinitions* previous;ResourceThermalDefinitions* borrowed=nullptr;
    std::map<const Json*,ThermalDefinition> values;
    explicit ResourceThermalDefinitions(Catalog& c):catalog(&c),epoch(c.definition_epoch()),previous(current){if(current&&current->catalog==&c)borrowed=current;else current=this;}
    ~ResourceThermalDefinitions(){if(current==this)current=previous;}
    const ThermalDefinition& get(const Json& d){if(borrowed)return borrowed->get(d);if(epoch!=catalog->definition_epoch()){values.clear();epoch=catalog->definition_epoch();}return values.try_emplace(&d,d).first->second;}
};
thread_local ResourceThermalDefinitions* ResourceThermalDefinitions::current=nullptr;
// Scheduling and integrate_ship enter after a statistics refresh and mutate no
// part resource or shape until update_resources. Borrow the already-valid mass
// view for navigation/drive/RCS queries inside these synchronous read intervals.
// The owner and exact Ship identity prevent unrelated/public queries borrowing
// it; release before the first part writer, including fuel consumption.
struct ControlMassView {
    static thread_local ControlMassView* current;
    const Simulation* owner;const Ship* ship;const Json* mass;ControlMassView* previous;bool active;
    ControlMassView(const Simulation& s,const Ship& hull,const Json& value):owner(&s),ship(&hull),mass(&value),previous(current),active(s.is_advancing){if(active)current=this;}
    void release(){if(active){if(current!=this)throw std::logic_error("Control mass view scope order");current=previous;active=false;}}
    ~ControlMassView(){if(active)current=previous;}
};
thread_local ControlMassView* ControlMassView::current=nullptr;

// A certificate created only by advance's synchronous scheduling/integration
// interval. Scheduling has refreshed every live ship. Until this ship reaches
// update_resources, navigation and control read its parts without mutating them;
// earlier ships' resources, surface hazards and emission write only their own
// parts. The all-ship debris, system callback and collision writers run later.
// This is deliberately not a general cache inferred from an unchanged buffer.
struct ResourceDefinitionCertificate {
    const Simulation* owner=nullptr;const Ship* ship=nullptr;
    const Json::array_t* array=nullptr;const Json* data=nullptr;uint64_t epoch=0;
    std::vector<const Json*> definitions;
    template<class Inputs> ResourceDefinitionCertificate(const Simulation& sim,const Ship& hull,const Inputs& inputs,uint64_t generation)
        :owner(&sim),ship(&hull),array(hull.parts.get_ptr<const Json::array_t*>()),epoch(generation){
        if(!sim.is_advancing||!array||inputs.size()!=array->size()||generation!=sim.catalog->definition_epoch()){owner=nullptr;return;}
        data=array->data();definitions.reserve(inputs.size());for(const auto& input:inputs)definitions.push_back(input.definition);
    }
    const Json* get(const Simulation& sim,const Ship& hull,size_t index,const Json& part)const{
        if(owner!=&sim||ship!=&hull||!sim.is_advancing||epoch!=sim.catalog->definition_epoch())return nullptr;
        const auto* current=hull.parts.get_ptr<const Json::array_t*>();
        if(current!=array||current->data()!=data||current->size()!=definitions.size()||index>=definitions.size()||&part!=data+index)return nullptr;
        return definitions[index];
    }
};
struct ResourceDefinitionBorrow {
    static thread_local ResourceDefinitionBorrow* current;
    std::vector<ResourcePartState>* scalars=nullptr;
    const ResourceDefinitionCertificate* certificate;ResourceDefinitionBorrow* previous;bool active=true;
    explicit ResourceDefinitionBorrow(const ResourceDefinitionCertificate* proof):certificate(proof),previous(current){current=this;}
    void release(){if(active){current=previous;active=false;}}
    ~ResourceDefinitionBorrow(){release();}
};
thread_local ResourceDefinitionBorrow* ResourceDefinitionBorrow::current=nullptr;
const Json* initial_resource_definition(const Simulation& sim,const Ship& ship,size_t index,const Json& part){
    auto* scope=ResourceDefinitionBorrow::current;return scope&&scope->certificate?scope->certificate->get(sim,ship,index,part):nullptr;
}


void include_radius(double& radius,Vec2d delta){
    // The L1 distance bounds the Euclidean distance. A generous margin keeps
    // this reject conservative even at floating-point rounding boundaries;
    // every candidate that can change the maximum still uses the same hypot.
    if(std::abs(delta.x)+std::abs(delta.y)<radius*.99)return;
    radius=std::max(radius,delta.length());
}
const Json& zero_drive_output(){static const Json result={{"fx",0},{"fy",0},{"torque",0},{"thrustN",0},{"netThrustN",0},{"flowKgS",0},{"massFlowKgS",0},{"powerW",0},{"flows",Json::object()},{"fuelFlows",Json::object()},{"jets",Json::array()},{"entries",Json::array()},{"ispSeconds",0}};return result;}
const Json& zero_rcs_output(){static const Json result={{"fx",0},{"fy",0},{"torque",0},{"flows",Json::object()},{"jets",Json::array()},{"powerW",0}};return result;}
bool tank_feed(const Json& p){return propellant_tank_feeds(p);}
double liquid_of(const Ship& s,const std::string& f){return propellant_inventory_kg(s.parts,f);}
double usable(const Catalog& c,const Ship& s,const std::string& f){return available_propellant_kg(c,s.parts,f);}
// A read-only fuel result is borrowed only between the capacity query and the
// allocator in one integrate_ship call. consume/update_resources run later.
double usable_cached(const Catalog& c,const Ship& s,const std::string& fuel,std::map<std::string,double>& values){auto found=values.find(fuel);if(found!=values.end())return found->second;return values.emplace(fuel,usable(c,s,fuel)).first->second;}
void consume(const Catalog& c,Ship& s,const Json& flows,double dt){for(auto& f:flows.items()){double total=liquid_of(s,f.key()),used=std::min(total,f.value().get<double>()*dt);for(auto& p:s.parts)if(live(p)&&tank_feed(p)&&text(p,"fuelId")==f.key()){p["fuelKg"]=used>=total-1e-12?0:std::max(0.0,number(p,"fuelKg")-(total>0?used*number(p,"fuelKg")/total:0));if(p.contains("cppTankFluid"))initialize_tank_fluid(c,p,c.definition(p));}}}
void initialize_part(const Catalog& c,Json& p){
    validate_tank_material_protection(c,p);
    const auto& d=c.definition(p);if(!p.contains("health"))p["health"]=number(d,"hp");if(is_fission_reactor(d))reconcile_reactor_state(p,d);
    for(auto k:{"temperatureK","leakKgS","leakAngle","pressureKPa","pressureLeakKPaS","radiationDamage"})if(!p.contains(k))p[k]=std::string(k)=="temperatureK"?285:std::string(k)=="pressureKPa"?101.3:0;
    for(auto k:{"destroyed","crewDisabled","electronicsFailed","thermalRunaway","breached"})if(!p.contains(k))p[k]=false;if(!p.contains("attached"))p["attached"]=true;
    if(text(d,"category")=="crew"){
        const double manifest=std::floor(std::clamp(number(p,"crewCount",number(d,"crewCapacity",2)),0.,number(d,"crewCapacity",2)));
        if(p.contains("crewAlive")&&(!p["crewAlive"].is_number()||!std::isfinite(number(p,"crewAlive"))||number(p,"crewAlive")<0))throw std::invalid_argument("Invalid surviving crew count");
        p["crewAlive"]=int(std::floor(std::clamp(number(p,"crewAlive",manifest),0.,manifest)));
    }
    if(text(d,"category")=="tank"&&(p.contains("cppTankFluid")||tank_has_opening(p)||c.liquids.contains(text(p,"fuelId"))&&flag(c.liquids.at(text(p,"fuelId")),"gaseous")))initialize_tank_fluid(c,p,d);
    if(p.contains("armor"))for(auto& l:p["armor"])if(!l.contains("integrity"))l["integrity"]={{"front",1},{"back",1},{"top",1},{"bottom",1}};
    if(text(d,"category")=="thermal"||number(d,"peakPowerW")>0){std::string key=text(d,"category")=="thermal"?"radiatorDeployment":"solarDeployment";if(!p.contains(key))p[key]=!flag(d,"retractable")||flag(p,text(d,"category")=="thermal"?"radiatorDeployed":"solarDeployed",true)?1:0;}
    initialize_panel_thermal(p,d);
}
double attitude_alpha(double error,double omega,double positive,double negative){double braking=error>=0?negative:positive,rate=(error>=0?1:-1)*std::min({.16,std::sqrt(2*std::max(0.0,braking)*.55*std::abs(error)),std::abs(error)*1.1});return std::clamp((rate-omega)/.45,-std::max(0.0,negative),std::max(0.0,positive));}
Vec2d com(const Json& m){return {number(m.at("com"),"x"),number(m.at("com"),"y")};}
void recenter(State& state,Vec2d before,Vec2d after){auto d=rotate(after-before,state.theta);state.x+=d.x/1000;state.y+=d.y/1000;state.vx-=state.omega*d.y/1000;state.vy+=state.omega*d.x/1000;}
void recenter(Ship& s,const Json& before,const Json& after){recenter(s.state,com(before),com(after));}
void rebase_contact_states(const std::vector<Ship>& ships,std::map<std::string,State>& states,const std::map<std::string,Vec2d>& centers){
    // CCD's start and end poses must describe the same local body frame. Fuel,
    // ammunition and damage may move the COM between capture and contact work.
    for(const auto& ship:ships){auto state=states.find(ship.id);auto center=centers.find(ship.id);if(state!=states.end()&&center!=centers.end())recenter(state->second,center->second,com(ship.stats));}
}
double thermal_next(double t0,double capacity,double source,double area,double eps,double dt){return passive_thermal_step(t0,capacity,source,area,eps,dt);}
// All live subsystems share root-inertial coordinates. The orbital integrator
// alone converts to a primary-relative state; changing an SOI never teleports.
std::string ship_frame(const Ship& s){return celestial_frame_known(s.frame)?s.frame:primary_body(s.state);}
void update_ship_frame(Ship& s){s.frame=primary_body(s.state);}
bool frame_heat_erosion(const Catalog& catalog,Json& part,double capacity,double dt,double time){
    if(!is_armor_frame(part))return false;
    // A fairing is an open stack of rails and shell layers. Temperature never
    // converts it into the ordinary all-or-nothing destroyed-part path.
    part["health"]=std::max(1.,number(part,"health",1));part["destroyed"]=false;part["attached"]=true;part["frameThermalAblationW"]=0.;
    if(std::abs(time-number(part,"cppPulseTimeS",-1e100))<=dt*1.01)return false;
    std::string material_id=text(part,"frameMaterialId","M-06");if(part.contains("armor")&&!part["armor"].empty())material_id=text(part["armor"].back(),"materialId",material_id);
    auto material=catalog.materials.find(material_id);std::string family=material==catalog.materials.end()?"steel":text(*material,"family");
    // Complete assembly thresholds and transport time are explicit reduced
    // game estimates; neither coating service temperature nor Tg is a melt.
    double threshold=family=="polymer"||family=="composite"||family=="wood"?500:family=="aluminum"||family=="magnesium"?800:family=="copper"?1050:family=="ceramic"||family=="niobium"?1800:1400;
    double temperature=number(part,"temperatureK",285),available=capacity*std::max(0.,temperature-threshold);if(!(available>0)||!(dt>0))return false;
    auto intact=part;intact.erase("frameDamage");double complete_mass=number(catalog.definition(intact),"dryMassKg");if(!(complete_mass>0))return false;
    const double work=1210000.;double consumed=std::min(available,available*(-std::expm1(-dt/20.))),erosion=consumed/(complete_mass*work);if(!(erosion>0))return false;
    auto profile=armor_frame_profile(part);armor_frame_damage(part,{(profile.front().x+profile.back().x)/2,0},(profile.back().x-profile.front().x)/2,erosion,true);
    part["temperatureK"]=std::max(3.,temperature-consumed/std::max(1.,capacity));part["frameThermalAblationW"]=consumed/dt;part["frameThermalAblatedJ"]=number(part,"frameThermalAblatedJ")+consumed;return true;
}
void validate_tree(const Json& j,size_t depth=0){if(depth>180)throw std::invalid_argument("JSON nesting exceeds limit");if(j.is_number_float()&&!std::isfinite(j.get<double>()))throw std::invalid_argument("Nonfinite JSON number");if(j.is_object())for(auto& it:j.items()){if(it.key()=="__proto__"||it.key()=="constructor"||it.key()=="prototype")throw std::invalid_argument("Invalid JSON key");validate_tree(it.value(),depth+1);}else if(j.is_array())for(auto& v:j)validate_tree(v,depth+1);}
std::string utc_timestamp(){auto raw=std::time(nullptr);std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc,&raw);
#else
    gmtime_r(&raw,&utc);
#endif
    std::ostringstream out;out<<std::put_time(&utc,"%Y-%m-%dT%H:%M:%S.000Z");return out.str();
}
Json design_part(Json part){
    part.erase("separationTimeS");
    strip_panel_thermal(part);
    strip_reactor_runtime(part);strip_rtg_runtime(part);
    strip_tank_fluid_state(part);
    strip_thermal_runtime(part);
    part.erase("tankMaterialProtection");
    for(auto key:{"cppLastCollisionS","cppContactSolvedTimeS","cppDebrisSpawned","cppArmorWreck","cppWreckFrameId","cppPulseAbsorbedJ","cppPulseTimeS","cppPulseFace","cppPulseTemperatureK","cppDestructionCloud","frameThermalAblationW","frameThermalAblatedJ"})part.erase(key);
    for(auto key:{"health","attached","destroyed","temperatureK","crewAlive","leakKgS","leakAngle","pressureKPa","pressureLeakKPaS","crewDisabled","electronicsFailed","thermalRunaway","radiationDamage","breached","crewInjury","weaponAimBias","gunChargeJ","gunChemicalHeatJ","gunAimAngle","infraredAimAngle","shellDamageSites","cppFrameOpenings","cppImpactSites","cppSectionDamage","cppTrussDamage","cppTrussSpans","cppTrussWear","cppTrussContact","cppTrussOrigin","cppTrussSplitPending","cppFusionRings","cppFusionModules","cppFusionWear","cppFusionOrigin","cppFusionSplitPending","cppFusionEjecta","cppFusionInert","cppFusionDetached","cppFusionLostVessels","cppDamageSerial","cppLastImpactS","cppFlashRemainingKg","cppFlashInitialKg","cppFlashStartS","cppVaporKgS","lastDamageEnergyJ","lastDamageKind","lastArmorImpact","vlsLastLaunchS","radiatorDeployment","solarDeployment","externalHeatW","lastWasteHeatW","lastGeneratorPowerW","lastGeneratorWasteW","thermalSolarW","solarVisibility","armorFlashUntilS"})part.erase(key);
    if(part.contains("armor"))for(auto& layer:part["armor"]){layer.erase("integrity");layer.erase("damageSites");}
    return part;
}
}
Json Ship::to_json() const {Json design=blueprint;design["parts"]=parts;Json stored_runtime=runtime;if(friendly_ai_proxy_enabled(*this))stored_runtime.erase("brake");stored_runtime["frame"]=frame;Json out={{"design",design},{"state",state_to_json(state)},{"parts",parts},{"rootId",text(blueprint,"rootId",id)},{"bodyId",id},{"origin",text(runtime,"origin","player")},{"connections",connections},{"mode",text(runtime,"mode","manual")},{"hold",hold_angle},{"throttle",number(runtime,"throttle",1)},{"deltaV",number(runtime,"deltaV")},{"targetKey",target_id},{"radarEnabled",flag(runtime,"radarEnabled",true)},{"communicationsEnabled",flag(runtime,"communicationsEnabled",true)},{"crashed",crashed?Json(primary_body(state)):Json(nullptr)},{"crash",crashed?runtime.value("crash",Json{{"body",primary_body(state)},{"reason","breakup"}}):Json(nullptr)},{"debris",Json::array()},{"others",Json::array()},{"config",runtime.value("config",Json{{"fuelId","lox-rp1-merlin-1d"},{"engineId","chemical-merlin-1d"},{"dryMassKg",number(stats,"dryMassKg")},{"fuelMassKg",number(stats,"fuelKg")}})},{"recoilMomentum",runtime.value("recoilMomentum",Json{{"x",0},{"y",0},{"torque",0}})},{"rendezvous",runtime.value("rendezvous",Json(nullptr))},{"maneuverPlan",runtime.value("maneuverPlan",Json(nullptr))},{"combatAI",runtime.value("combatAI",Json(nullptr))},{"contactUntil",number(runtime,"contactUntil")},{"lastFuelLossKg",number(runtime,"lastFuelLossKg")},{"cppRuntime",stored_runtime},{"cppFaction",faction},{"cppAI",ai}};if(runtime.contains("aiDifficulty"))out["aiDifficulty"]=runtime.at("aiDifficulty");if(crashed){auto s=state_to_json(state);s["body"]=primary_body(state);s["reason"]=text(out["crash"],"reason","breakup");out["crash"]=s;}return out;}
Ship Ship::from_json(const Json& j){Ship s;s.blueprint=j.at("design");s.parts=j.at("parts");s.state=state_from_json(j.at("state"));s.id=text(j,"bodyId");s.name=text(s.blueprint,"name");s.connections=j.value("connections",Json::array());s.runtime=j.value("cppRuntime",Json::object());s.frame=text(s.runtime,"frame",primary_body(s.state));if(!celestial_frame_known(s.frame))throw std::invalid_argument("Saved celestial frame is missing from the loaded catalog: "+s.frame);for(auto k:{"origin","config","mode","throttle","deltaV","rendezvous","maneuverPlan","combatAI","contactUntil","lastFuelLossKg","radarEnabled","communicationsEnabled","recoilMomentum","crash"})if(j.contains(k))s.runtime[k]=j[k];if(!j.contains("cppRuntime")&&j.contains("aiDifficulty"))s.runtime["aiDifficulty"]=j.at("aiDifficulty");s.crashed=j.contains("crashed")&&!j["crashed"].is_null()&&j["crashed"]!=false;s.target_id=text(j,"targetKey");s.hold_angle=number(j,"hold",s.state.theta);s.faction=text(j,"cppFaction",text(s.runtime,"origin","player")=="player"?"friendly":"neutral");s.ai=flag(j,"cppAI",s.runtime.contains("combatAI")&&s.runtime["combatAI"].is_object()&&flag(s.runtime["combatAI"],"active"));return s;}
namespace {std::atomic<uint64_t> debris_visual_sequence{1};}
void Simulation::reset_debris_visual_sources(){
    debris_visual_sources_.clear();next_debris_visual_source_=1;debris_visual_created_=debris_visual_collected_=0;
    debris_visual_epoch_=debris_visual_sequence.fetch_add(1,std::memory_order_relaxed);
}
Simulation::Simulation(Catalog* c):catalog(c){if(!catalog)throw std::invalid_argument("Catalog is required");reset_debris_visual_sources();}
uint64_t Simulation::retain_debris_visual_source(Json source){
    if(!source.is_object())throw std::invalid_argument("A fragment appearance must be an object");
    if(next_debris_visual_source_==std::numeric_limits<uint64_t>::max())throw std::overflow_error("Fragment appearance counter exhausted");
    if(debris_visual_sources_.size()>MAX_PHYSICAL_FRAGMENTS+1024)collect_debris_visual_sources();
    const uint64_t id=next_debris_visual_source_++;debris_visual_sources_.emplace(id,std::move(source));++debris_visual_created_;return id;
}
const Json* Simulation::debris_visual_source(const Json& piece) const{
    const auto source=piece.find("fragmentSource");if(source==piece.end())return nullptr;
    if(source->is_object())return &*source;
    if(!source->is_number_unsigned())return nullptr;
    const auto found=debris_visual_sources_.find(source->get<uint64_t>());return found==debris_visual_sources_.end()?nullptr:&found->second;
}
Json& Simulation::edit_debris_visual_source(Json& piece){
    auto source=piece.find("fragmentSource");if(source!=piece.end()&&source->is_object())return *source;
    const auto* value=debris_visual_source(piece);if(!value)throw std::invalid_argument("Unknown fragment appearance");
    Json editable=*value;piece["fragmentSource"]=std::move(editable);return piece["fragmentSource"];
}
Json Simulation::expanded_debris_records() const{
    Json result=debris;for(auto& piece:result){auto source=piece.find("fragmentSource");if(source==piece.end()||!source->is_number_unsigned())continue;
        const auto* value=debris_visual_source(piece);if(!value)throw std::invalid_argument("Unknown fragment appearance in save");*source=*value;}
    return result;
}
void Simulation::collect_debris_visual_sources(){
    if(debris_visual_sources_.empty())return;
    std::unordered_set<uint64_t> retained;retained.reserve(debris_visual_sources_.size());
    for(const auto& piece:debris){auto source=piece.find("fragmentSource");if(source!=piece.end()&&source->is_number_unsigned())retained.insert(source->get<uint64_t>());}
    for(auto it=debris_visual_sources_.begin();it!=debris_visual_sources_.end();)if(!retained.count(it->first)){it=debris_visual_sources_.erase(it);++debris_visual_collected_;}else ++it;
}
void Simulation::adopt_loaded_debris_visual_sources(){
    if(debris.size()<1024)return;
    std::unordered_map<std::string,uint64_t> retained;
    for(auto& piece:debris){if(!flag(piece,"cppFragment"))continue;auto source=piece.find("fragmentSource");if(source==piece.end()||!source->is_object())continue;
        auto key=source->dump();auto entry=retained.emplace(std::move(key),uint64_t(0));
        if(entry.second)entry.first->second=retain_debris_visual_source(std::move(*source));*source=entry.first->second;}
}
Json Simulation::debris_visual_profile() const{return {{"entries",debris_visual_sources_.size()},{"created",debris_visual_created_},{"collected",debris_visual_collected_}};}

bool Simulation::MassPartState::operator==(const MassPartState& o) const {
    return definition==o.definition&&x==o.x&&y==o.y&&angle==o.angle&&fuel==o.fuel&&gun==o.gun&&infrared==o.infrared&&laser==o.laser&&attached==o.attached&&destroyed==o.destroyed&&mirrored==o.mirrored;
}
const Json& Simulation::mass_for(const Ship& s,const std::vector<StatsPartState>* prepared_inputs) const {
    if(!prepared_inputs)if(const auto* view=ControlMassView::current;view&&view->owner==this&&view->ship==&s)return *view->mass;
    if(mass_epoch_!=catalog->definition_epoch()){mass_cache_.clear();mass_epoch_=catalog->definition_epoch();}
    auto& cache=mass_cache_[&s];
    // An unrestricted caller may mutate parts, sizes, armor or catalog data directly.
    // Recompute outside advance; within a tick compare every changing mass/radius input.
    if(!is_advancing){cache.value=catalog->mass_properties(s.parts);cache.inputs.clear();cache.geometry.clear();return cache.value;}
    std::vector<MassPartState> inputs;inputs.reserve(s.parts.size());double energy=0,capacity=0;
    for(size_t index=0;index<s.parts.size();++index){const auto& p=s.parts[index];const auto* prepared=prepared_inputs?&(*prepared_inputs)[index]:nullptr;MassPartState stamp;
        // This optional view is captured immediately before this private call
        // in refresh_stats. No mutation or systems phase can intervene. Other
        // callers, including inactive parts without a view, retain all checks.
        if(prepared){stamp.definition=prepared->definition;stamp.x=prepared->values[0];stamp.y=prepared->values[1];stamp.angle=prepared->values[2];stamp.fuel=prepared->values[3];stamp.gun=prepared->values[8];stamp.infrared=prepared->values[9];stamp.laser=prepared->values[14];stamp.attached=prepared->flags[0];stamp.destroyed=prepared->flags[1];stamp.mirrored=prepared->flags[2];}
        else{stamp.definition=&catalog->definition(p);stamp.x=number(p,"x");stamp.y=number(p,"y");stamp.angle=number(p,"angle");stamp.fuel=number(p,"fuelKg");stamp.gun=number(p,"gunAimAngle");stamp.infrared=number(p,"infraredAimAngle");stamp.laser=number(p,"laserAimAngle");stamp.attached=flag(p,"attached",true);stamp.destroyed=flag(p,"destroyed");stamp.mirrored=flag(p,"mirrored");}
        // Here attached tracks carried mass. The wreck remains destroyed for
        // electrical, fuel-feed and collision checks.
        if(stamp.attached&&stamp.destroyed)stamp.attached=flag(p,"cppArmorWreck");
        if(stamp.attached&&!stamp.destroyed&&!(prepared?prepared->flags[4]:flag(p,"electronicsFailed"))){energy+=prepared?prepared->values[4]:number(p,"chargeWh");capacity+=number(*stamp.definition,"capacityWh");}inputs.push_back(stamp);
    }
    if(cache.value.empty()||inputs!=cache.inputs){
        cache.geometry.resize(inputs.size());
        double mass=0,dry=0,fuel=0,armor=0;Vec2d sum;
        for(size_t index=0;index<inputs.size();++index){const auto& stamp=inputs[index];if(!stamp.attached)continue;auto& unit=cache.geometry[index];const auto& d=*stamp.definition;
            const bool definition_changed=!unit.ready||unit.input.definition!=stamp.definition;
            if(definition_changed){unit.dry=number(d,"dryMassKg");unit.armor=number(d,"armorMassKg");unit.armor_inertia=number(d,"armorInertia");unit.first=number(d,"armorFirstMomentXKgM");unit.first_y=number(d,"armorFirstMomentYKgM");unit.center_y=number(d,"massCenterOffsetY",number(d,"centerOffsetY"));unit.core_dry=number(d,"coreDryMassKg",unit.dry);unit.has_inertia=d.contains("dryInertiaKgM2");unit.inertia=number(d,"dryInertiaKgM2");double width=number(d,"width"),height=number(d,"height");unit.shape_factor=text(d,"shape")=="circle"?sq(width)/8:(sq(width)+sq(height))/12;}
            if(!stamp.destroyed&&(unit.input.destroyed||definition_changed||unit.input.x!=stamp.x||unit.input.y!=stamp.y||unit.input.angle!=stamp.angle||unit.input.gun!=stamp.gun||unit.input.infrared!=stamp.infrared||unit.input.laser!=stamp.laser||unit.input.mirrored!=stamp.mirrored)){unit.extent=part_extent_hull(*catalog,s.parts[index]);unit.collision=part_collision_geometry(*catalog,s.parts[index],true);}
            unit.input=stamp;unit.ready=true;
            double m=unit.dry+stamp.fuel;auto off=rotate({m>0?unit.first/m:0,unit.center_y*(stamp.mirrored?-1:1)},stamp.angle);
            sum=sum+(Vec2d{stamp.x,stamp.y}+off)*m;mass+=m;dry+=unit.dry;armor+=unit.armor;if(!stamp.destroyed)fuel+=stamp.fuel;
        }
        Vec2d center=mass>0?sum/mass:Vec2d{};double inertia=0,radius=.1;
        for(size_t index=0;index<inputs.size();++index){const auto& stamp=inputs[index];if(!stamp.attached)continue;const auto& unit=cache.geometry[index];double m=unit.dry+stamp.fuel;
            auto off=rotate({m>0?unit.first/m:0,unit.center_y*(stamp.mirrored?-1:1)},stamp.angle),distance=Vec2d{stamp.x,stamp.y}+off-center;
            double own=unit.has_inertia?unit.inertia:(unit.core_dry+stamp.fuel)*unit.shape_factor;
            inertia+=own+unit.armor_inertia-(unit.first*unit.first+unit.first_y*unit.first_y)/std::max(m,1e-12)+m*distance.dot(distance);
            if(!stamp.destroyed)for(const auto& ring:unit.extent)for(auto vertex:ring)include_radius(radius,vertex-center);
        }
        double collision_radius=radius;for(size_t index=0;index<inputs.size();++index)if(inputs[index].attached&&!inputs[index].destroyed)for(const auto& ring:cache.geometry[index].collision)for(auto vertex:ring)include_radius(collision_radius,vertex-center);
        // This private value has only the fixed Catalog mass schema. Retain its
        // nodes while replacing every original double, including signed zero.
        cache.value["massKg"]=mass;cache.value["dryMassKg"]=dry;cache.value["fuelKg"]=fuel;cache.value["armorMassKg"]=armor;
        cache.value["energyWh"]=energy;cache.value["capacityWh"]=capacity;
        cache.value["com"]["x"]=center.x;cache.value["com"]["y"]=center.y;
        cache.value["inertiaKgM2"]=std::max(1.0,inertia);cache.value["inertia"]=std::max(1.0,inertia);
        cache.value["radius"]=radius;cache.value["collisionRadius"]=collision_radius;
        cache.inputs=std::move(inputs);
    }
    // Charge and electrical failure change available energy, not geometry/inertia.
    cache.value["energyWh"]=energy;cache.value["capacityWh"]=capacity;
    return cache.value;
}
thread_local StatsMutationScope* StatsMutationScope::current_=nullptr;
StatsMutationScope::StatsMutationScope(Simulation& sim):simulation_(sim),previous_(current_),active_(sim.is_advancing),profile_(sim.settings.contains("combatBenchmark")&&flag(sim.settings,"profileCombatSystems")){if(auto* outer=current(sim))outer->entries_.clear();current_=this;}
StatsMutationScope::~StatsMutationScope(){current_=previous_;if(auto* outer=current(simulation_))outer->entries_.clear();}
StatsMutationScope* StatsMutationScope::current(const Simulation& sim){for(auto* scope=current_;scope;scope=scope->previous_)if(&scope->simulation_==&sim)return scope;return nullptr;}
void StatsMutationScope::mark_part(Ship& ship,size_t index,StatsMutationKind kind){auto& entry=entries_[&ship];if(!entry.ready)return;if(index>=entry.dirty.size()){invalidate(ship);return;}entry.dirty[index]|=uint8_t(1u<<static_cast<unsigned>(kind));}
void StatsMutationScope::mark_pose(Ship& ship){entries_[&ship].pose_dirty=true;}
void StatsMutationScope::invalidate(Ship& ship){entries_[&ship]=Entry{};}
void StatsMutationScope::refresh(Ship& ship){if(!active_||!simulation_.is_advancing){simulation_.refresh_ship_stats(ship);return;}try{simulation_.refresh_stats(ship,true,this);}catch(...){invalidate(ship);throw;}}
void StatsMutationScope::append_profile(Json& timings)const{if(!profile_)return;timings["profile.weapons.statsInputsCatalogMs"]=inputs_ms_;timings["profile.weapons.statsMassMs"]=mass_ms_;timings["profile.weapons.statsReactorMs"]=reactor_ms_;timings["profile.weapons.statsAggregateMs"]=aggregate_ms_;timings["profile.weapons.statsRefreshCalls"]=refresh_calls_;timings["profile.weapons.statsHintHits"]=hint_hits_;timings["profile.weapons.statsFullFallbacks"]=full_fallbacks_;timings["profile.weapons.statsInputPartReads"]=input_part_reads_;timings["profile.weapons.statsDefinitionReads"]=definition_reads_;}
void Simulation::refresh_ship_stats(Ship& s){if(auto* scope=StatsMutationScope::current(*this))scope->invalidate(s);refresh_stats(s);}
Json Simulation::editing_blueprint() const {
    auto s=player();if(!s||s->crashed)throw std::invalid_argument("No live ship to refit");
    Json parts=Json::array();for(const auto& p:s->parts)if(live(p))parts.push_back(design_part(p));
    if(parts.empty())throw std::invalid_argument("No live parts to refit");
    return pristine_design_blueprint(*catalog,{{"name",s->name},{"rootId",text(s->blueprint,"rootId",s->id)},{"parts",parts}});
}
Json Simulation::scene_state() const {
    Json scene=scene_;
    if(!scene.contains("presentation"))scene["presentation"]="ship";
    if(!scene.contains("view"))scene["view"]="ship";
    if(!scene.contains("translationMode"))scene["translationMode"]=false;
    if(!scene.contains("shipZoom"))scene["shipZoom"]=1;
    if(!scene.contains("shipPan"))scene["shipPan"]={{"x",0},{"y",0}};
    if(!scene.contains("camera"))scene["camera"]={{"x",0},{"y",0},{"span",18000}};
    scene["warp"]=warp;scene["paused"]=paused;scene["engineLatched"]=engine_latched;
    return scene;
}
void Simulation::set_scene_state(const Json& input){
    if(!input.is_object())throw std::invalid_argument("Scene state must be an object");validate_tree(input);
    Json next=scene_state();for(const auto& kv:input.items())next[kv.key()]=kv.value();
    const auto presentation=text(next,"presentation"),view=text(next,"view");
    if(next.contains("controlledKKV")&&(!next["controlledKKV"].is_string()||text(next,"controlledKKV").size()>128))throw std::invalid_argument("Invalid controlled KKV identifier");
    if(presentation!="ship"&&presentation!="map")throw std::invalid_argument("Invalid presentation");
    if(view!="earth"&&view!="system"&&view!="solar"&&view!="ship"&&view!="moon"&&view!="free"&&!(view.rfind("body:",0)==0&&celestial_known(view.substr(5))))throw std::invalid_argument("Invalid map view");
    auto finite_value=[](const Json& j,const char* key,double lo,double hi){auto v=j.find(key);if(v==j.end()||!v->is_number()||!std::isfinite(v->get<double>())||v->get<double>()<lo||v->get<double>()>hi)throw std::invalid_argument(std::string("Invalid scene ")+key);};
    finite_value(next,"shipZoom",VIEW_SCALE_MIN/FLIGHT_SCALE_BASE,VIEW_SCALE_MAX/FLIGHT_SCALE_BASE);for(auto k:{"paused","engineLatched","translationMode","observerAutoFrame"})if(next.contains(k)&&!next[k].is_boolean())throw std::invalid_argument(std::string("Invalid scene flag ")+k);
    if(!next["shipPan"].is_object()||!next["camera"].is_object())throw std::invalid_argument("Invalid scene camera");
    finite_value(next["shipPan"],"x",-VIEW_PAN_MAX,VIEW_PAN_MAX);finite_value(next["shipPan"],"y",-VIEW_PAN_MAX,VIEW_PAN_MAX);
    finite_value(next["camera"],"x",-1e12,1e12);finite_value(next["camera"],"y",-1e12,1e12);finite_value(next["camera"],"span",1e-6,1e17);
    const int requested_index=time_warp_index(number(next,"warp",-1));if(requested_index<0)throw std::invalid_argument("Invalid scene warp");
    const double requested=TIME_WARP_VALUES[requested_index];next["warp"]=requested;
    scene_=std::move(next);warp=requested;paused=flag(scene_,"paused");engine_latched=flag(scene_,"engineLatched");if(requested<=1.)effective_warp_=requested;if(requested>10.)set_warp_request(requested);
}
Ship* Simulation::player(){return ship(player_id);}const Ship* Simulation::player() const{return ship(player_id);}
Ship* Simulation::ship(const std::string& id){auto key=id.rfind("ship:",0)==0?id.substr(5):id;for(auto& s:ships)if(s.id==key)return &s;return nullptr;}const Ship* Simulation::ship(const std::string& id) const {auto key=id.rfind("ship:",0)==0?id.substr(5):id;for(auto& s:ships)if(s.id==key)return &s;return nullptr;}
void Simulation::event(std::string m){events.push_back({{"time",time},{"text",m}});while(events.size()>160)events.erase(events.begin());}
uint32_t Simulation::random_u32(){uint32_t n=rng_state;n^=n<<13;n^=n>>17;n^=n<<5;rng_state=n;return n;}double Simulation::random01(){return random_u32()/4294967296.0;}
Ship Simulation::make_ship(const Json& bp,const State& state,std::string origin){Ship s;s.blueprint=bp;migrate_legacy_armor_frames(*catalog,s.blueprint["parts"]);s.blueprint=normalize_panel_runtime_blueprint(*catalog,s.blueprint);s.parts=expand_panel_parts(*catalog,s.blueprint["parts"]);s.blueprint["parts"]=s.parts;for(auto& p:s.parts)initialize_part(*catalog,p);update_panel_leaf_poses(s.parts);s.id=text(s.blueprint,"rootId");s.name=text(s.blueprint,"name");s.state=state;s.frame=primary_body(state);s.hold_angle=state.theta;s.connections=catalog->connections(s.parts);s.runtime={{"origin",origin},{"separatedHull",false},{"mode","manual"},{"throttle",1},{"radarEnabled",true},{"communicationsEnabled",true},{"deltaV",0},{"commandLink",{{"connected",false}}}};refresh_stats(s);return s;}
void Simulation::start_flight(const Json& input,bool populate){reset(pristine_design_blueprint(*catalog,input),populate);settings.erase("customCampaign");}
void Simulation::reset(const Json& input,bool populate){auto bp=catalog->normalize_blueprint(input);auto groups=catalog->components(bp["parts"]);size_t preferred=0;bool chosen=false;for(size_t i=0;i<groups.size();++i)for(auto& p:groups[i])if(text(p,"id")==text(bp,"rootId")){preferred=i;chosen=true;}if(!chosen)preferred=0;ships.clear();controlled_kkv_id.clear();pilot_attitude.clear();pilot_hold_angle=0;projectiles=debris=beams=nodes=events=Json::array();reset_debris_visual_sources();radar_sample_buckets_.clear();initial_blueprint_=bp;scene_=Json::object();time=0;warp=effective_warp_=1;actual_warp=0;throttle=1;mode="manual";paused=false;engine_latched=fire_latched=executing=physics_limited=false;input_turn=input_axial=input_lateral=0;target_id="";next_id=1;const auto reference=celestial_default_system();State state=circular_state(reference,require_celestial_body(reference).default_orbit_altitude_km,.35);auto main=bp;main["parts"]=groups[preferred];if(std::none_of(groups[preferred].begin(),groups[preferred].end(),[&](const Json& p){return text(p,"id")==text(bp,"rootId");}))main["rootId"]=groups[preferred][0]["id"];ships.push_back(make_ship(main,state));player_id=ships[0].id;auto base=ships[0].stats;for(size_t i=0;i<groups.size();++i)if(i!=preferred){auto b=bp;b["parts"]=groups[i];b.erase("rootId");auto s=make_ship(b,state);auto offset=rotate(com(s.stats)-com(base),state.theta);s.state.x+=offset.x/1000;s.state.y+=offset.y/1000;ships.push_back(std::move(s));}if(groups.size()>1)for(auto& hull:ships)hull.runtime["separatedHull"]=true;if(populate)fleet();refresh_orbital_roles();if(systems_step)systems_step(*this,0);refresh_prediction();event("新航行开始");}
std::string projectile_faction(const Simulation& sim,const Json& packet){
    if(auto faction=packet.find("ownerFaction");faction!=packet.end()&&faction->is_string())return faction->get<std::string>();
    const auto* owner=sim.ship(text(packet,"ownerId",text(packet,"owner")));
    return owner?text(owner->runtime,"orbitalDebrisOriginFaction",owner->faction):"neutral";
}
bool Simulation::has_control_hardware(const Ship& hull) const {
    if(hull.crashed)return false;
    // Hull identity follows installed controller hardware. Crew, power and
    // electronic failures independently determine whether it can be flown.
    if(is_advancing&&controller_cache_enabled_){
        const auto* array=hull.parts.get_ptr<const Json::array_t*>();
        const auto found=controller_cache_.find(&hull);
        if(array&&found!=controller_cache_.end()){
            const auto& known=found->second;
            if(known.array==array&&known.data==array->data()&&known.size==array->size()&&
               known.epoch==catalog->definition_epoch()&&known.ship_id==hull.id){
                for(const auto& unit:known.units)if((unit.probe||unit.crew)&&live(*unit.part))return true;
                return false;
            }
        }
    }
    for(const auto& part:hull.parts){
        if(!live(part))continue;
        const auto entry=catalog->parts.find(text(part,"typeId"));
        if(entry==catalog->parts.end())continue;
        if(text(*entry,"controllerKind")=="probe")return true;
        if(text(*entry,"category")=="crew")return true;
    }
    return false;
}

namespace {
// Previous saves can mark a complete authored ship as a wreck. Clear that
// old mark only when the original, connected design still matches every
// live part by ID. Genuine detached hulls keep their saved provenance.
void recognize_intact_saved_design(Simulation& sim,const Json& design){
    auto* hull=sim.ship(text(design,"rootId"));
    if(!hull||!is_orbital_debris(*hull)||hull->runtime.contains("separatedHull"))return;
    const auto& authored=design.at("parts");
    auto parts=expand_panel_parts(*sim.catalog,authored);
    if(parts.size()!=hull->parts.size()||sim.catalog->components(parts).size()!=1)return;
    std::set<std::string> ids;
    for(const auto& part:parts)ids.insert(text(part,"id"));
    for(const auto& part:hull->parts)if(!live(part)||!ids.erase(text(part,"id")))return;
    if(ids.empty())hull->runtime["separatedHull"]=false;
}

}
void Simulation::inherit_separated_command(const Ship& parent,Ship& child){
    child.runtime["separatedHull"]=true;
    if(parent.faction!="enemy")return;
    child.ai=parent.ai;
    // A severed military computer reacquires a contact from its own sensors.
    // It inherits its pilot policy, not the parent's target, lock or plan.
    if(auto ai=parent.runtime.find("combatAI");ai!=parent.runtime.end()&&ai->is_object()){
        for(const auto key:{"eligible","disabled","shipClass"})
            if(ai->contains(key))child.runtime["combatAI"][key]=ai->at(key);
    }
    for(const auto key:{"aiCombatEnabled","aiWeaponsEnabled","aiPlanningEnabled","aiDifficulty"})
        if(parent.runtime.contains(key))child.runtime[key]=parent.runtime.at(key);
}
void Simulation::refresh_orbital_roles(){
    for(auto& hull:ships){
        if(hull.crashed)continue;
        const bool debris=is_orbital_debris(hull);
        if(!flag(hull.runtime,"separatedHull",debris)||has_control_hardware(hull)){
            if(debris){
                hull.faction=text(hull.runtime,"orbitalDebrisOriginFaction","neutral");
                hull.runtime.erase("orbitalDebris");hull.runtime.erase("orbitalDebrisOriginFaction");
            }
            continue;
        }
        if(debris&&hull.faction=="neutral"&&!hull.ai)continue;
        if(!debris)hull.runtime["orbitalDebrisOriginFaction"]=hull.faction;
        hull.runtime["orbitalDebris"]=true;
        hull.faction="neutral";hull.ai=false;hull.target_id.clear();
        hull.runtime["autonomous"]=false;hull.runtime["commandThrottle"]=0.;
        for(auto key:{"combatAI","friendlyAIProxy","navigation","rendezvous","maneuverPlan"}){
            auto entry=hull.runtime.find(key);if(entry==hull.runtime.end()||!entry->is_object())continue;
            (*entry)[std::string(key)=="friendlyAIProxy"?"enabled":"active"]=false;
        }
        for(auto key:{"desiredAngle","turn","rcsAxial","rcsLateral","radarLockKey","automaticRadarLockKey"})hull.runtime.erase(key);
        for(auto& part:hull.parts)for(auto key:{"gunFiring","laserFiring"})if(part.contains(key))part[key]=false;
    }
    auto* current=player();if(!current||(!current->crashed&&!is_orbital_debris(*current)))return;
    for(const auto& candidate:ships)if(candidate.faction=="friendly"&&!is_orbital_debris(candidate)&&controllable(candidate)){
        const auto kkv=controlled_kkv_id;switch_player(candidate.id);controlled_kkv_id=kkv;return;
    }
    // Keep a physical reference for the camera, orbit and save root when the
    // last pilot is lost. No thrust, AI, navigation or held fire is inherited.
    engine_latched=fire_latched=executing=false;input_turn=input_axial=input_lateral=0;
    pilot_attitude.clear();pilot_hold_angle=0;
    nodes=Json::array();mode="manual";
}

bool Simulation::controllable(const Ship& s) const {
    if(s.crashed||is_orbital_debris(s)||s.faction=="enemy"&&!s.ai)return false;double crew=0,manifest=0;bool probe=false;
    auto include=[&](const Json& p,bool crew_unit,bool probe_unit,double capacity){if(!live(p))return;if(crew_unit){manifest+=number(p,"crewCount",capacity);if(!flag(p,"crewDisabled")&&!flag(p,"electronicsFailed"))crew+=number(p,"crewAlive",number(p,"crewCount",capacity));}if(probe_unit&&flag(p,"enabled",true)&&!flag(p,"electronicsFailed"))probe=true;};
    const auto* array=s.parts.get_ptr<const Json::array_t*>();
    if(is_advancing&&controller_cache_enabled_&&array){
        auto& cached=controller_cache_[&s];auto epoch=catalog->definition_epoch();
        if(cached.array!=array||cached.data!=array->data()||cached.size!=array->size()||cached.epoch!=epoch||cached.ship_id!=s.id){
            cached.units.clear();for(const auto& p:s.parts)if(live(p)){const auto& d=catalog->definition(p);const auto category=text(d,"category");bool is_crew=category=="crew",is_probe=text(d,"controllerKind")=="probe",engine=category=="engine",rcs=category=="rcs";if(is_crew||is_probe||engine||rcs)cached.units.push_back({&p,number(d,"crewCapacity"),is_crew,is_probe,engine,rcs});}
            cached.array=array;cached.data=array->data();cached.size=array->size();cached.epoch=epoch;cached.ship_id=s.id;
        }
        for(const auto& unit:cached.units)include(*unit.part,unit.crew,unit.probe,unit.capacity);
    }else for(const auto& p:s.parts)if(live(p)){const auto& d=catalog->definition(p);include(p,text(d,"category")=="crew",text(d,"controllerKind")=="probe",number(d,"crewCapacity"));}
    bool powered=flight_cheat(settings,s,"infiniteElectricity")||number(s.stats,"energyWh")>1e-8||number(s.runtime,"generationW")>=std::max(1.0,number(s.runtime,"basePowerW"));if(!powered)return false;if(crew>0)return true;bool autonomous=s.ai&&s.runtime.contains("combatAI")&&s.runtime["combatAI"].is_object()&&flag(s.runtime["combatAI"],"active");return manifest==0&&probe&&(autonomous||s.runtime.contains("commandLink")&&flag(s.runtime["commandLink"],"connected"));
}
std::vector<const Json*> Simulation::propulsion_parts(const Ship& s,bool engines) const {
    std::vector<const Json*> result;const auto* array=s.parts.get_ptr<const Json::array_t*>();
    // Reuse only a classification certified by refresh/controllable within
    // this advance. Public callbacks disable and clear the same certificate.
    auto found=controller_cache_.find(&s);
    if(is_advancing&&controller_cache_enabled_&&array&&found!=controller_cache_.end()){
        const auto& entry=found->second;
        if(entry.array==array&&entry.data==array->data()&&entry.size==array->size()&&entry.epoch==catalog->definition_epoch()&&entry.ship_id==s.id){
            for(const auto& unit:entry.units)if(engines?unit.engine:unit.rcs)result.push_back(unit.part);
            return result;
        }
    }
    // Idle callers and unrestricted edits preserve the original full scan.
    result.reserve(s.parts.size());for(const auto& part:s.parts)result.push_back(&part);return result;
}
Json Simulation::drive(const Ship& s,double level,bool allow) const {
    level=std::clamp(level,0.0,1.0);
    if(level==0)return zero_drive_output();
    double fx=0,fy=0,tau=0,thrust=0,flow=0,power=0;
    Json flows=Json::object(),jets=Json::array();
    const auto& mass=mass_for(s);auto cm=com(mass);
    for(const auto* source:propulsion_parts(s,true))if(const auto& p=*source;live(p)&&flag(p,"enabled",true)&&!flag(p,"electronicsFailed")){
        const auto& d=catalog->definition(p);
        if(text(d,"category")!="engine"||flag(p,"engineThermalFailed")||(!flight_cheat(settings,s,"neverOverheat")&&engine_thermal_protected(p,d)))continue;
        const bool fusion=d.contains("fusionVariant");
        const bool authored=fusion||d.contains("ntrVariant")||d.contains("chemicalVariant");
        const std::string f=text(p,"fuelId",text(d,"fuelId"));
        if(!allow&&usable(*catalog,s,f)<=1e-8&&!flight_cheat(settings,s,"infiniteFuel"))continue;
        const auto& e=catalog->engines.at(text(p,"engineId",text(d,"engineId"))).at("performance").at(f);
        const double isp=authored?number(d,"ispSeconds"):number(e,"ispSeconds");
        const double effective_level=fusion?level*propulsion_section_factor(p):level;
        const double force=(authored?number(d,"thrustN"):number(e,"thrustN"))*effective_level;
        if(force<=0||isp<=0)continue;
        const auto v=rotate({force,0},number(p,"angle"));
        const double rate=force/(G0*isp);
        fx+=v.x;fy+=v.y;tau+=(number(p,"x")-cm.x)*v.y-(number(p,"y")-cm.y)*v.x;
        flow+=rate;thrust+=force;power+=number(d,"powerW");
        // Fusion always draws the two physical liquids. The recipe itself is
        // never a third resource, even when previewing an empty blueprint.
        const Json recipe=!fusion&&liquid_of(s,f)>1e-8?Json{{f,1}}:catalog->fuels.at(f).value("recipe",Json{{f,1}});
        for(const auto& kv:recipe.items())flows[kv.key()]=number(flows,kv.key())+rate*kv.value().get<double>();
        Json jet={{"partId",text(p,"id")},{"forceN",force},{"level",effective_level},{"angle",number(p,"angle")},{"fuelId",f},{"ispSeconds",isp}};
        if(authored){
            // Only structural heat enters the vehicle, not jet kinetic power.
            jet["propulsionHeatW"]=number(d,"propulsionHeatW")*effective_level;
            jet["referenceMinThrottle"]=number(d,"minThrottle");
        }
        if(d.contains("ntrVariant")){
            jet["reactorThermalW"]=number(d,"reactorThermalW")*level;
            jet["jetPowerW"]=number(d,"jetPowerW")*level;
        }
        if(fusion)jet["jetPowerW"]=.5*force*G0*isp;
        jets.push_back(std::move(jet));
    }
    return {{"fx",fx},{"fy",fy},{"torque",tau},{"thrustN",thrust},{"netThrustN",std::hypot(fx,fy)},{"flowKgS",flow},{"massFlowKgS",flow},{"powerW",power},{"flows",flows},{"fuelFlows",flows},{"jets",jets},{"entries",jets},{"ispSeconds",flow>0?thrust/(flow*G0):0}};
}
double Simulation::remaining_dv(const Ship& source) const {Ship s=source;double dv=0;for(size_t i=0;i<catalog->fuels.size()*2+1;++i){auto d=drive(s);double flow=number(d,"flowKgS");if(flow<=0)break;auto before=mass_for(s);double duration=1e100;for(auto& f:d["flows"].items())if(f.value().get<double>()>0)duration=std::min(duration,liquid_of(s,f.key())/f.value().get<double>());if(duration>=1e90||duration<=1e-12)break;consume(*catalog,s,d["flows"],duration);double after=number(mass_for(s),"massKg");if(after>0&&number(before,"massKg")>after)dv+=number(d,"netThrustN")/flow*std::log1p((number(before,"massKg")-after)/after);}return dv;}
Json Simulation::allocate_rcs(const Ship& s,double torque,Vec2d force,std::map<std::string,double>* prepared_fuel,double power_budget,double dt,const Json* reserved,double maximum_nozzle_level) const {
    if(!std::isfinite(maximum_nozzle_level))throw std::invalid_argument("Nonfinite RCS actuator limit");
    const double actuator_limit=std::clamp(maximum_nozzle_level,0.,1.);
    if(actuator_limit==0||(torque==0&&force.x==0&&force.y==0))return zero_rcs_output();
    const auto& mass=mass_for(s);auto cm=com(mass);std::map<std::string,double> local;auto& fuel=prepared_fuel?*prepared_fuel:local;
    struct Unit{const Json* part;const Json* definition;Json recipe;};struct Nozzle{size_t unit,index;double angle,fx,fy,tau;};
    std::vector<Unit> units;std::vector<Nozzle> candidates;double force_scale=0;
    for(const auto* source:propulsion_parts(s,false))if(const auto& part=*source;live(part)&&flag(part,"enabled",true)&&!flag(part,"electronicsFailed")){
        const auto& d=catalog->definition(part);if(text(d,"category")!="rcs"||flag(part,"engineThermalFailed")||(!flight_cheat(settings,s,"neverOverheat")&&engine_thermal_protected(part,d))||number(d,"minimumOperatingPowerW")>power_budget+1e-8)continue;
        const auto resource=text(d,"resourceId");if(!flight_cheat(settings,s,"infiniteFuel")&&usable_cached(*catalog,s,resource,fuel)<=1e-8)continue;
        const auto recipe=catalog->fuels.at(resource).at("recipe");const auto unit=units.size();units.push_back({&part,&d,recipe});size_t index=0;
        for(const auto& nozzle:rcs_geometry(d).nozzles){const double reflection=flag(part,"mirrored")?-1.:1.,angle=number(part,"angle")+nozzle.force_angle*reflection;auto at=nozzle.outlet;at.y*=reflection;at=rotate(at,number(part,"angle"))+Vec2d{number(part,"x"),number(part,"y")};const auto f=rotate({number(d,"forceN"),0},angle);const double tau=(at.x-cm.x)*f.y-(at.y-cm.y)*f.x;candidates.push_back({unit,index++,angle,f.x,f.y,tau});force_scale+=std::abs(f.x)+std::abs(f.y);}
    }
    force_scale=std::max(.001,force_scale/4);const double torque_scale=force_scale*std::max(.01,number(mass,"radius"));double target[]={force.x/force_scale,force.y/force_scale,torque/torque_scale},sum[]={0,0,0};std::vector<std::array<double,4>> basis;
    for(const auto& nozzle:candidates){double x=nozzle.fx/force_scale,y=nozzle.fy/force_scale,z=nozzle.tau/torque_scale;basis.push_back({x,y,z,x*x+y*y+z*z});}
    std::vector<double> levels(candidates.size());for(int pass=0;pass<20;++pass){double change=0;for(size_t i=0;i<candidates.size();++i){const auto& v=basis[i];if(v[3]<1e-16)continue;double error=0;for(int k=0;k<3;++k)error+=v[k]*(target[k]-sum[k]);double next=std::clamp(levels[i]+error/v[3],0.,actuator_limit),delta=next-levels[i];levels[i]=next;change=std::max(change,std::abs(delta));for(int k=0;k<3;++k)sum[k]+=v[k]*delta;}if(change<1e-9*actuator_limit)break;}
    Json demand=Json::object();for(size_t i=0;i<candidates.size();++i)if(levels[i]>1e-8){const auto& n=candidates[i];const auto& unit=units[n.unit];double flow=std::hypot(n.fx,n.fy)*levels[i]/(G0*number(*unit.definition,"ispSeconds"));for(const auto& ingredient:unit.recipe.items())demand[ingredient.key()]=number(demand,ingredient.key())+flow*ingredient.value().get<double>();}
    // Reserve main-engine flow first; a final fractional pulse cannot create
    // more impulse than the actual remaining component inventory can supply.
    double fuel_scale=1;if(dt>0&&!flight_cheat(settings,s,"infiniteFuel"))for(const auto& ingredient:demand.items())if(ingredient.value().get<double>()>0){double available=std::max(0.,liquid_of(s,ingredient.key())-(reserved?number(*reserved,ingredient.key())*dt:0.));fuel_scale=std::min(fuel_scale,available/(ingredient.value().get<double>()*dt));}
    double fx=0,fy=0,tau=0,power=0;Json used=Json::array(),flows=Json::object();
    for(size_t i=0;i<candidates.size();++i)if(levels[i]*fuel_scale>1e-8){const auto& n=candidates[i];const auto& unit=units[n.unit];const auto& d=*unit.definition;double level=levels[i]*fuel_scale,electric=rcs_nozzle_power_w(d,level),flow=std::hypot(n.fx,n.fy)*level/(G0*number(d,"ispSeconds"));fx+=n.fx*level;fy+=n.fy*level;tau+=n.tau*level;power+=electric;
        for(const auto& ingredient:unit.recipe.items())flows[ingredient.key()]=number(flows,ingredient.key())+flow*ingredient.value().get<double>();
        used.push_back({{"partId",text(*unit.part,"id")},{"index",n.index},{"angle",n.angle},{"fx",n.fx},{"fy",n.fy},{"torque",n.tau},{"level",level},{"resourceId",text(d,"resourceId")},{"ispSeconds",number(d,"ispSeconds")},{"powerW",electric},{"propulsionHeatW",rcs_nozzle_heat_w(d,level)},{"electricalExhaustW",rcs_nozzle_electrical_export_w(d,level)}});
    }
    if(power>power_budget+1e-8)return zero_rcs_output();return {{"fx",fx},{"fy",fy},{"torque",tau},{"flows",flows},{"jets",used},{"powerW",power}};
}

bool Simulation::StatsPartState::operator==(const StatsPartState& other)const{return definition==other.definition&&values==other.values&&flags==other.flags;}
void Simulation::prepare_controllers(const Ship& s,const std::vector<StatsPartState>& inputs) const {
    const auto* array=s.parts.get_ptr<const Json::array_t*>();if(!array)return;
    auto& cached=controller_cache_[&s];auto epoch=catalog->definition_epoch();
    if(cached.array==array&&cached.data==array->data()&&cached.size==array->size()&&cached.epoch==epoch&&cached.ship_id==s.id)return;
    // These exact definitions were obtained and validated immediately above in
    // refresh_stats, before any mutation or callback. Classification therefore
    // needs no second catalog lookup for unrelated fuel, armor or ammunition.
    cached.units.clear();for(size_t i=0;i<inputs.size();++i)if(inputs[i].definition){const auto& d=*inputs[i].definition;const auto category=text(d,"category");bool crew=category=="crew",probe=text(d,"controllerKind")=="probe",engine=category=="engine",rcs=category=="rcs";if(crew||probe||engine||rcs)cached.units.push_back({&s.parts[i],number(d,"crewCapacity"),crew,probe,engine,rcs});}
    cached.array=array;cached.data=array->data();cached.size=array->size();cached.epoch=epoch;cached.ship_id=s.id;
}
void Simulation::refresh_stats(Ship& s,bool calculate_mass,StatsMutationScope* mutations,const std::vector<StatsPartState>* prepared_inputs){
    bool memo=is_advancing,has_reactor=false;uint64_t epoch=catalog->definition_epoch();StatsCache* cached=nullptr;std::vector<StatsPartState> inputs;
    struct FailedRefresh {StatsCache*& cache;int depth;~FailedRefresh(){if(cache&&std::uncaught_exceptions()>depth)cache->epoch=UINT64_MAX;}} failed_refresh{cached,std::uncaught_exceptions()};
    auto* hint=mutations?&mutations->entries_[&s]:nullptr;const auto* array=s.parts.get_ptr<const Json::array_t*>();
    bool trusted=hint&&hint->ready&&array&&hint->array==array&&hint->data==array->data()&&hint->size==array->size()&&hint->ship_id==s.id&&hint->epoch==epoch;
    bool profile=mutations&&mutations->profile_;std::chrono::steady_clock::time_point profile_stage;if(profile)profile_stage=std::chrono::steady_clock::now();double reactor_elapsed=0;
    auto boundary=[&](double& counter){if(profile){auto next=std::chrono::steady_clock::now();counter+=std::chrono::duration<double,std::milli>(next-profile_stage).count();profile_stage=next;}};
    auto remember=[&](const std::vector<StatsPartState>& values){if(!hint||!array)return;hint->array=array;hint->data=array->data();hint->size=array->size();hint->ship_id=s.id;hint->epoch=catalog->definition_epoch();hint->inputs=values;hint->dirty.assign(values.size(),0);hint->reactors.resize(values.size());for(size_t i=0;i<values.size();++i)hint->reactors[i]=values[i].definition&&is_fission_reactor(*values[i].definition);hint->pose_dirty=false;hint->ready=true;};
    auto capture=[&](const Json& p,const Json* definition){
        StatsPartState stamp;const StatsScalarView view(p);if(profile)++mutations->input_part_reads_;
        stamp.flags={view.flag(StatsScalarView::attached,true),view.flag(StatsScalarView::destroyed),view.flag(StatsScalarView::mirrored),view.flag(StatsScalarView::enabled,true),view.flag(StatsScalarView::electronicsFailed),view.flag(StatsScalarView::crewDisabled)};
        if(stamp.flags[0]&&(!stamp.flags[1]||flag(p,"cppArmorWreck"))){
            if(!definition){definition=&catalog->definition(p);if(profile)++mutations->definition_reads_;}
            const auto& d=*definition;stamp.definition=definition;
            stamp.values={view.number(StatsScalarView::x),view.number(StatsScalarView::y),view.number(StatsScalarView::angle),view.number(StatsScalarView::fuelKg),view.number(StatsScalarView::chargeWh),view.number(StatsScalarView::temperatureK,285),view.number(StatsScalarView::health,number(d,"hp")),view.number(StatsScalarView::generatorLevel,1),view.number(StatsScalarView::gunAimAngle),view.number(StatsScalarView::infraredAimAngle),view.number(StatsScalarView::solarDeployment,1),view.number(StatsScalarView::radiatorDeployment,1),view.number(StatsScalarView::reactorDecayHeatW),view.flag(StatsScalarView::reactorScrammed)?1.:0.,view.number(StatsScalarView::laserAimAngle)};
        }return stamp;
    };
    if(profile){++mutations->refresh_calls_;if(trusted)++mutations->hint_hits_;else ++mutations->full_fallbacks_;}
    if(memo){
        cached=&stats_cache_[&s];
        if(trusted){
            inputs=hint->inputs;
            for(size_t i=0;i<inputs.size();++i){auto dirty=hint->dirty[i];auto& stamp=inputs[i];const auto& p=s.parts[i];
                if(dirty&8)stamp=capture(p,nullptr);
                else if(dirty){if(profile)++mutations->input_part_reads_;if(dirty&1)stamp.values[4]=number(p,"chargeWh");if(dirty&2)stamp.values[5]=number(p,"temperatureK",285);if(dirty&4){stamp.values[8]=number(p,"gunAimAngle");stamp.values[9]=number(p,"infraredAimAngle");stamp.values[14]=number(p,"laserAimAngle");}}
                has_reactor=has_reactor||(stamp.definition&&is_fission_reactor(*stamp.definition));
            }
        }else if(prepared_inputs){
            inputs=*prepared_inputs;
            for(const auto& stamp:inputs)has_reactor=has_reactor||(stamp.definition&&is_fission_reactor(*stamp.definition));
        }else{inputs.reserve(s.parts.size());for(const auto& p:s.parts){auto stamp=capture(p,nullptr);has_reactor=has_reactor||(stamp.definition&&is_fission_reactor(*stamp.definition));inputs.push_back(stamp);}}
        if(controller_cache_enabled_)prepare_controllers(s,inputs);
        if(profile)boundary(mutations->inputs_ms_);
        bool reactor_unchanged=!has_reactor;
        const bool same_inputs=cached->epoch==epoch&&catalog->definition_epoch()==epoch&&cached->x==s.state.x&&cached->y==s.state.y&&cached->theta==s.state.theta&&cached->time==s.state.t&&cached->load==number(s.runtime,"loadW",-1)&&cached->inputs==inputs;
        if(has_reactor&&same_inputs){
            size_t reactor=0;reactor_unchanged=true;
            for(size_t i=0;i<inputs.size();++i)if(inputs[i].definition&&is_fission_reactor(*inputs[i].definition)){
                if(reactor>=cached->reactor_snapshots.size()){reactor_unchanged=false;break;}
                const auto& snapshot=cached->reactor_snapshots[reactor++];
                if(snapshot.index!=i||!same_reactor_snapshot(snapshot.part,s.parts[i])||!same_reactor_snapshot(snapshot.definition,*inputs[i].definition)){reactor_unchanged=false;break;}
            }
            reactor_unchanged=reactor_unchanged&&reactor==cached->reactor_snapshots.size();
        }
        if(same_inputs&&reactor_unchanged){reuse_json_storage(s.stats,cached->stats);for(const auto& field:cached->runtime.items())s.runtime[field.key()]=field.value();remember(inputs);if(profile)boundary(mutations->aggregate_ms_);return;}
    }
    const auto* view_inputs=memo?&inputs:prepared_inputs;
    if(calculate_mass){
        const bool positioned=s.stats.contains("com");const Vec2d previous=positioned?com(s.stats):Vec2d{};
        // Certified charge/heat writes do not change a body's mass or local
        // collider. Retain the exact existing mass reduction and only repeat
        // its energy sum, in the original source order. Unknown writes, aim,
        // ammo/geometry, epoch changes and array replacement use the full path.
        bool mass_unchanged=trusted&&std::all_of(hint->dirty.begin(),hint->dirty.end(),[](uint8_t bits){return (bits&~uint8_t(3))==0;});
        auto old_mass=mass_cache_.find(&s);
        mass_unchanged=mass_unchanged&&mass_epoch_==epoch&&old_mass!=mass_cache_.end()&&!old_mass->second.value.empty()&&old_mass->second.inputs.size()==inputs.size();
        if(mass_unchanged){double energy=0;for(const auto& input:inputs)if(input.flags[0]&&!input.flags[1]&&!input.flags[4])energy+=input.values[4];old_mass->second.value["energyWh"]=energy;s.stats=old_mass->second.value;}
        else s.stats=mass_for(s,view_inputs);
        // state is the world pose/velocity of stats.com, not the blueprint
        // origin. Replacing the COM alone teleports every surviving part.
        // Construction and restore start with empty stats: their supplied
        // state is already a COM pose and must not be translated again.
        if(positioned)recenter(s.state,previous,com(s.stats));
    }
    if(profile)boundary(mutations->mass_ms_);
    double base=0,generation=0,solar=0,weighted=0,capacity=0,maxT=3;
    auto same_contribution=[](const StatsPartState& a,const StatsPartState& b){
        if(a.definition!=b.definition||a.flags!=b.flags)return false;
        // Charge changes only electrical availability. Turret/IR aim changes
        // only the physical bounds; mass_for has already updated both exactly.
        for(size_t i=0;i<a.values.size();++i)if(i!=4&&i!=8&&i!=9&&i!=14&&a.values[i]!=b.values[i])return false;
        return true;
    };
    if(memo){if(cached->epoch!=epoch)cached->contributions.clear();cached->contributions.resize(s.parts.size());}
    for(size_t index=0;index<s.parts.size();++index){
        auto& p=s.parts[index];const auto* view=view_inputs?&(*view_inputs)[index]:nullptr;
        if(view?(!view->flags[0]||view->flags[1]):!live(p))continue;
        const auto& d=view?*view->definition:catalog->definition(p);
        std::string gen=text(d,"generatorKind");
        // A known charge/aim writer cannot alter reactor inventory, enabled
        // state or shell health. The previous reconciliation remains valid
        // until a thermal/definition writer or generic damage invalidates it.
        const bool stable_reactor=gen=="fission"&&trusted&&(hint->dirty[index]&uint8_t(2|8))==0;
        // Unrestricted refreshes still reconcile and validate every inventory.
        // Only explicitly certified internal writers can reuse that result.
        if(gen=="fission"&&!stable_reactor){std::chrono::steady_clock::time_point started;if(profile)started=std::chrono::steady_clock::now();reconcile_reactor_state(p,d);if(profile)reactor_elapsed+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();}
        bool enabled=view&&(gen!="fission"||stable_reactor)?view->flags[3]&&!view->flags[4]:flag(p,"enabled",true)&&!flag(p,"electronicsFailed");
        const bool solar_active=number(d,"peakPowerW")>0&&enabled;
        Vec2d center;if(solar_active)center=com(s.stats);
        auto* saved=memo?&cached->contributions[index]:nullptr;
        bool reuse=saved&&saved->ready&&(gen!="fission"||stable_reactor)&&same_contribution(saved->input,*view);
        if(reuse&&solar_active)reuse=saved->x==s.state.x&&saved->y==s.state.y&&saved->theta==s.state.theta&&saved->time==s.state.t&&saved->com_x==center.x&&saved->com_y==center.y;
        if(reuse&&gen=="rtg")reuse=saved->time==s.state.t;
        StatsPartContribution fresh;const StatsPartContribution* unit=saved;
        if(!reuse){
            bool crew_disabled=view?view->flags[5]:flag(p,"crewDisabled");
            fresh.base=enabled&&!(crew_disabled&&text(d,"category")=="crew")?number(d,"idlePowerW"):0;
            double t=view?view->values[5]:number(p,"temperatureK",285),health=std::clamp((view?view->values[6]:number(p,"health",number(d,"hp")))/number(d,"hp"),0.0,1.0);
            if(solar_active){
                double x=view?view->values[0]:number(p,"x"),y=view?view->values[1]:number(p,"y"),angle_local=view?view->values[2]:number(p,"angle");bool mirrored=view?view->flags[2]:flag(p,"mirrored");
                auto offset=rotate(Vec2d{x,y}-center,s.state.theta);
                double light=sunlight_visibility({s.state.x+offset.x/1000,s.state.y+offset.y/1000},s.state.t);
                double angle=angle_local+s.state.theta+number(d,"normalAngle",PI/2)*(mirrored?-1:1);
                fresh.output=number(d,"peakPowerW")*number(d,"deployment",1)*std::abs(std::cos(angle))*light*health;
                fresh.solar=fresh.output;fresh.solar_visibility=light;fresh.write_solar_visibility=true;
            }
            if(gen=="rtg"){fresh.output=rtg_electrical_power(p,d,s.state.t);fresh.waste=rtg_thermal_power(p,d,s.state.t)-fresh.output;}
            if(gen=="fission"){fresh.output=reactor_electrical_power(p,d);double input=fresh.output/std::max(.001,number(d,"conversionEfficiency",.3));fresh.waste=std::max(0.,.945*input+reactor_decay_heat(p)-fresh.output);p["reactorFissionThermalW"]=input;}
            fresh.capacity=std::max(1.0,number(d,"dryMassKg")*number(d,"heatCapacityJKgK",700)+(view?view->values[3]:number(p,"fuelKg"))*1800);
            fresh.weighted=fresh.capacity*t;fresh.temperature=t;
            if(saved){fresh.input=*view;fresh.ready=true;fresh.x=s.state.x;fresh.y=s.state.y;fresh.theta=s.state.theta;fresh.time=s.state.t;fresh.com_x=center.x;fresh.com_y=center.y;*saved=std::move(fresh);unit=saved;}else unit=&fresh;
        }
        // Preserve normalization of each source field and the exact order of
        // every fleet aggregate, even when a contribution is reused.
        // The first original refresh normalized these fields. Explicit trusted
        // charge/aim/heat writers never alter an unchanged source's fields;
        // damage/public writes discard the certificate before the next call.
        if(!trusted||!reuse||(gen=="fission"&&!stable_reactor)){
            if(unit->write_solar_visibility)p["solarVisibility"]=unit->solar_visibility;
            p["lastGeneratorPowerW"]=unit->output;p["lastGeneratorWasteW"]=unit->waste;
        }
        base+=unit->base;generation+=unit->output;solar+=unit->solar;weighted+=unit->weighted;capacity+=unit->capacity;maxT=std::max(maxT,unit->temperature);
    }
    s.runtime["basePowerW"]=base;s.runtime["generationW"]=generation;s.runtime["solarGenerationW"]=solar;s.runtime["temperatureK"]=capacity>0?weighted/capacity:285;s.runtime["maxTemperatureK"]=maxT;s.stats["generationW"]=generation;s.stats["loadW"]=number(s.runtime,"loadW",base);s.stats["temperatureK"]=number(s.runtime,"temperatureK");s.stats["maxTemperatureK"]=maxT;
    if(memo){
        // Reconciliation is idempotent for identical part+definition values.
        // Record only after the whole refresh succeeded; unknown in-place
        // writers must still differ and take the original validation path.
        size_t reactor=0;
        if(calculate_mass&&!mutations)for(size_t i=0;i<inputs.size();++i)if(inputs[i].definition&&is_fission_reactor(*inputs[i].definition)){
            if(reactor>=cached->reactor_snapshots.size())cached->reactor_snapshots.emplace_back();
            auto& snapshot=cached->reactor_snapshots[reactor++];snapshot.index=i;
            reuse_json_storage(snapshot.part,s.parts[i]);
            if(!same_reactor_snapshot(snapshot.definition,*inputs[i].definition))reuse_json_storage(snapshot.definition,*inputs[i].definition);
        }
        cached->reactor_snapshots.resize(reactor);
        cached->epoch=epoch;cached->inputs=std::move(inputs);cached->x=s.state.x;cached->y=s.state.y;cached->theta=s.state.theta;cached->time=s.state.t;cached->load=number(s.runtime,"loadW",-1);reuse_json_storage(cached->stats,s.stats);for(auto key:{"basePowerW","generationW","solarGenerationW","temperatureK","maxTemperatureK"})cached->runtime[key]=s.runtime[key];remember(cached->inputs);
    }
    if(profile){boundary(mutations->aggregate_ms_);mutations->aggregate_ms_-=reactor_elapsed;mutations->reactor_ms_+=reactor_elapsed;}
}
const Simulation::ResourceDefinition& Simulation::resource_definition(const Json& definition){
    // Catalog definitions are immutable values until its epoch changes. Ammo,
    // crew and deployment selections produce another definition, never mutate
    // the coefficients borrowed by this resource pass.
    if(resource_definition_epoch_!=catalog->definition_epoch()){resource_definitions_.clear();resource_definition_epoch_=catalog->definition_epoch();}
    auto found=resource_definitions_.find(&definition);if(found!=resource_definitions_.end())return found->second;
    const auto& d=definition;ResourceDefinition value;value.category=text(d,"category");value.circuit=text(d,"thermalCircuit");value.retractable=flag(d,"retractable");value.solar=number(d,"peakPowerW")>0;value.has_generator=d.contains("generatorKind");value.fission=is_fission_reactor(d);
    value.dry=number(d,"dryMassKg");value.hp=number(d,"hp");value.capacity_wh=number(d,"capacityWh");value.idle=number(d,"idlePowerW");value.power=number(d,"powerW");value.heat_fraction=number(d,"electricalHeatFraction",1);value.metabolic=number(d,"metabolicHeatW");
    value.search_range=number(d,"searchRangeKm");value.tracking_range=number(d,"trackingRangeKm");value.communication=number(d,"communicationPowerW")>0;value.communication_power=number(d,"communicationPowerW",value.power);
    value.normal_angle=number(d,"normalAngle",PI/2);value.panel_area=number(d,"panelAreaM2");value.deployment=number(d,"deployment",1);value.absorptivity=number(d,"absorptivity");double width=number(d,"width"),height=number(d,"height");value.radiating_area=number(d,"radiatingAreaM2",2*(width*height+width*.5+height*.5));value.emissivity=number(d,"emissivity",value.solar?.85:.025);
    if(value.category=="crew"){value.damage_temperature=430;value.critical_temperature=650;}else if(value.capacity_wh>0){value.damage_temperature=550;value.critical_temperature=850;}else if(value.category=="engine"){bool nuclear=text(d,"engineKind")=="nuclear-thermal";value.damage_temperature=nuclear?1100:950;value.critical_temperature=nuclear?1800:1500;}else if(value.has_generator){bool rtg=text(d,"generatorKind")=="rtg";value.damage_temperature=rtg?800:1000;value.critical_temperature=rtg?1300:1500;}else if(value.category=="thermal"){value.damage_temperature=850;value.critical_temperature=1200;}else if(value.category=="tank"){value.damage_temperature=800;value.critical_temperature=1200;}else if(value.solar){value.damage_temperature=550;value.critical_temperature=900;}
    if(d.contains("ntrVariant")||d.contains("chemicalVariant")||d.contains("fusionVariant")){value.damage_temperature=number(d,"damageTemperatureK",value.damage_temperature);value.critical_temperature=number(d,"criticalTemperatureK",value.critical_temperature);}
    value.vulnerable=value.capacity_wh>0||value.solar||value.has_generator||value.category=="sensor"||value.category=="control"||value.category=="rcs"||value.category=="weapon";
    return resource_definitions_.emplace(&definition,std::move(value)).first->second;
}
void Simulation::update_resources(Ship& s,double dt,const Json& main,const Json& rcs){
    ResourceThermalDefinitions thermal_definitions(*catalog);
    std::vector<ResourcePartState> resource_state;
    // The prefetch lives only across the same read-only interval as the
    // definitions. Never retain pointers after this synchronous resource pass.
    auto* scope=ResourceDefinitionBorrow::current;
    if(scope && scope->scalars && !s.parts.empty() && scope->scalars->size()==s.parts.size() &&
       initial_resource_definition(*this,s,0,s.parts[0])){
        resource_state.swap(*scope->scalars);
    }else{
        resource_state.reserve(s.parts.size());
        for(auto& part:s.parts)resource_state.emplace_back(part);
    }
    // Resource helpers below mutate parts/state/runtime only. This old mass
    // view is last consumed by recenter before s.stats is overwritten.
    const Json& before=s.stats;
    const bool infinite_power=flight_cheat(settings,s,"infiniteElectricity"),infinite_fuel=flight_cheat(settings,s,"infiniteFuel"),never_overheat=flight_cheat(settings,s,"neverOverheat"),indestructible=flight_cheat(settings,s,"indestructible");
    double generation=number(s.runtime,"generationW"),load=number(s.runtime,"basePowerW")+number(s.runtime,"externalPowerW")+number(main,"powerW")+number(rcs,"powerW");
    double energy=number(before,"energyWh"),room=std::max(0.,number(before,"capacityWh")-energy),actuator_load=0;
    struct ResourceView{const Json* definition=nullptr;const ResourceDefinition* coefficients=nullptr;bool definition_dirty=false;const ThermalDefinition* thermal=nullptr;};std::vector<ResourceView> views(s.parts.size());std::vector<std::optional<ThermalScratch>> heat_states(s.parts.size());
    // Charge/fuel consumption before the heat loop does not change definition
    // inputs. Deployment and crew changes inside that loop still acquire an
    // updated definition at their original boundary below.
    size_t live_count=0;
    bool has_panels=false,damaged_propulsion=false;
    for(size_t index=0;index<s.parts.size();++index){const auto& p=s.parts[index];auto& state=resource_state[index];if(!(!state.flag(ResourcePartState::destroyed)&&state.flag(ResourcePartState::attached,true)))continue;const Json* prepared=initial_resource_definition(*this,s,index,p);const auto& d=prepared?*prepared:catalog->definition(p);const auto& coefficient=resource_definition(d);views[index]={&d,&coefficient,false,&thermal_definitions.get(d)};
        ++live_count;
        if(!damaged_propulsion&&coefficient.category=="engine"&&propulsion_leak_pending(p))damaged_propulsion=true;
        has_panels=has_panels || coefficient.solar || coefficient.category=="thermal";
        if(!state.flag(ResourcePartState::electronicsFailed)&&coefficient.retractable){bool thermal=coefficient.category=="thermal";double target=flag(p,thermal?"radiatorDeployed":"solarDeployed",true)?1:0;if(std::abs(number(p,thermal?"radiatorDeployment":"solarDeployment",1)-target)>1e-8)actuator_load+=20*panel_actuator_share(p);}}
    // End the borrowed-definition interval before the first resource writer.
    if(auto* borrowed=ResourceDefinitionBorrow::current)borrowed->release();
    bool actuators_powered=infinite_power||energy>1e-8||generation>=load+actuator_load; if(actuators_powered)load+=actuator_load;
    double delivered=infinite_power?load:std::min(load,generation+energy*3600/dt);
    double generation_used=std::min(generation,delivered+room*3600/dt);
    double solar_used=generation>0&&!infinite_power?generation_used*number(s.runtime,"solarGenerationW")/generation:0;
    double generator_dump=(generation-generation_used)*(generation>0?1-number(s.runtime,"solarGenerationW")/generation:0);
    double change=std::clamp((generation-load)*dt/3600,-energy,room);
    s.runtime["unstoredGenerationJ"]=std::max(0.,(generation-delivered)*dt-std::max(0.,change)*3600);s.runtime["availableW"]=generation+energy*3600/dt;s.runtime["loadW"]=load;s.runtime["deliveredW"]=delivered;
    if(!infinite_power)for(size_t index=0;index<s.parts.size();++index){auto& p=s.parts[index];auto& state=resource_state[index];if((!state.flag(ResourcePartState::destroyed)&&state.flag(ResourcePartState::attached,true))&&!state.flag(ResourcePartState::electronicsFailed)){const auto& coefficient=*views[index].coefficients;if(coefficient.capacity_wh>0){double share=change>=0?coefficient.capacity_wh-state.number(ResourcePartState::chargeWh):state.number(ResourcePartState::chargeWh);state.value(ResourcePartState::chargeWh)=std::clamp(state.number(ResourcePartState::chargeWh)+change*(change>=0?(room>0?share/room:0):(energy>0?share/energy:0)),0.,coefficient.capacity_wh);}}}
    Json flows=main.value("flows",Json::object());for(auto& entry:rcs.at("flows").items())flows[entry.key()]=number(flows,entry.key())+entry.value().get<double>();
    if(!infinite_fuel)consume(*catalog,s,flows,dt);
    // Run on coast as well as powered ticks. Charge propulsive use first so
    // leaks cannot report or spend the last kilogram a second time.
    const double vented=damaged_propulsion?advance_propulsion_leaks(*catalog,s,dt,infinite_fuel):0.;
    if(vented>0.){
        consume(*catalog,s,{{"liquid-deuterium",.4*vented},{"liquid-helium3",.6*vented}},1.);
        s.runtime["lastFuelLossKg"]=number(s.runtime,"lastFuelLossKg")+vented;
    }
    if((!infinite_fuel&&!flows.empty())||vented>0.)for(auto& state:resource_state)state.pull();
    struct JetHeat{int main_count=0;double rcs_power=0,rcs_export=0,joules_per_second=0,ntr_thermal=0,jet_power=0;};std::map<std::string,JetHeat> jet_heat;
    for(const auto& j:main.at("jets")){auto& heat=jet_heat[text(j,"partId")];++heat.main_count;heat.joules_per_second+=j.contains("propulsionHeatW")?number(j,"propulsionHeatW"):.0005*.5*number(j,"forceN")*number(j,"ispSeconds")*G0;heat.ntr_thermal+=number(j,"reactorThermalW");heat.jet_power+=number(j,"jetPowerW");}
    for(const auto& j:rcs.at("jets")){auto& heat=jet_heat[text(j,"partId")];heat.rcs_power+=number(j,"powerW");heat.rcs_export+=number(j,"electricalExhaustW");heat.joules_per_second+=number(j,"propulsionHeatW");}
    // Preserve source ordering, but carry thermal state as doubles through the
    // two circuits. JSON is updated at the boundary, after the same equations.
    const bool implicit_coast_thermal=dt>30.&&!never_overheat&&main.at("jets").empty()&&rcs.at("jets").empty();
    struct HeatUnit{Json* part;const ResourceDefinition* coefficients;std::string category;double capacity,temperature,initial_temperature,source_j,source_w=0,circuit_j=0,radiated_j=0;int circuit,physical_circuit;size_t index;};
    std::vector<HeatUnit> units;units.reserve(s.parts.size());double fraction=load>0?delivered/load:0;
    auto radar=s.runtime.find("radar"),radio=s.runtime.find("commandLink");bool radar_online=radar!=s.runtime.end()&&flag(*radar,"online"),radio_online=radio!=s.runtime.end()&&flag(*radio,"online");
    Vec2d leak_force{};double leak_torque=0;
    bool wreck_vented=false;
    auto vent_tank=[&](Json& p,ResourcePartState& state,const Json& d,double temperature,double dry,bool refill){
        const auto vent=advance_tank_venting(*catalog,p,d,dt,refill);
        state.pull();
        if(vent.lost_kg>0.&&state.flag(ResourcePartState::destroyed))wreck_vented=true;
        auto local=rotate(vent.impulse_local_ns,state.number(ResourcePartState::angle)),impulse=rotate(local,s.state.theta);
        s.state.vx+=impulse.x/std::max(1.,number(before,"massKg"))/1000;
        s.state.vy+=impulse.y/std::max(1.,number(before,"massKg"))/1000;
        double angular=(state.number(ResourcePartState::x)-com(before).x)*local.y-(state.number(ResourcePartState::y)-com(before).y)*local.x+vent.local_torque_ns;
        s.state.omega+=angular/number(before,"inertiaKgM2");
        leak_force=leak_force+impulse/std::max(dt,1e-12);
        leak_torque+=angular/std::max(dt,1e-12);
        s.runtime["lastFuelLossKg"]=number(s.runtime,"lastFuelLossKg")+vent.lost_kg;
        return std::clamp(temperature-vent.cooling_j/std::max(1.,dry*number(d,"heatCapacityJKgK",700)),3.,20000.);
    };
    auto vent_cabin=[&](ResourcePartState& state){
        state.value(ResourcePartState::pressureKPa)=std::max(0.,state.number(ResourcePartState::pressureKPa,101.3)-state.number(ResourcePartState::pressureLeakKPaS)*dt);
    };
    // All panels in this heat model use the same center-of-mass illumination.
    // The separate electrical generation model keeps its per-panel offsets.
    const double illumination=has_panels?sunlight_visibility({s.state.x,s.state.y},s.state.t):0.;
    const double non_solar=number(s.runtime,"generationW")-number(s.runtime,"solarGenerationW");
    struct HeatInput { double capacity,initial_temperature,between_steps_j,temperature,q; };
    // Each job owns one part and its scratch state. Never touch the shared
    // definition cache, circuits, or accumulate impulses from worker threads.
    auto prepare_heat=[&](size_t index)->HeatInput{
        auto& p=s.parts[index];
        auto& state=resource_state[index];
        const auto& d=*views[index].definition;const auto& coefficient=*views[index].coefficients;const auto& category=coefficient.category;const auto id=text(p,"id");double electric=coefficient.idle;if(!state.flag(ResourcePartState::enabled,true)||state.flag(ResourcePartState::electronicsFailed)||category=="crew"&&state.flag(ResourcePartState::crewDisabled))electric=0;
        auto jet=jet_heat.find(id);double propulsion_heat=0;if(jet!=jet_heat.end()){electric+=coefficient.power*jet->second.main_count+jet->second.rcs_power;propulsion_heat=jet->second.joules_per_second;}if(d.contains("chemicalVariant")||d.contains("rcsVariant")||d.contains("fusionVariant"))p["lastPropulsionHeatW"]=propulsion_heat;if(d.contains("fusionVariant"))p["lastFusionJetPowerW"]=jet==jet_heat.end()?0.:jet->second.jet_power;if(d.contains("rcsVariant"))p["lastElectricalExhaustW"]=jet==jet_heat.end()?0.:jet->second.rcs_export;if(d.contains("ntrVariant")){p["lastNtrThermalW"]=jet==jet_heat.end()?0.:jet->second.ntr_thermal;p["lastNtrJetPowerW"]=jet==jet_heat.end()?0.:jet->second.jet_power;p["lastPropulsionHeatW"]=propulsion_heat;p["lastNtrExhaustPowerW"]=std::max(0.,number(p,"lastNtrThermalW")-propulsion_heat);}
        if(state.flag(ResourcePartState::enabled,true)&&!state.flag(ResourcePartState::electronicsFailed)){
            if(radar_online&&(coefficient.search_range>0||coefficient.tracking_range>0))electric+=coefficient.power;
            if(radio_online&&coefficient.communication)electric+=coefficient.communication_power;
        }
        double dump=0;if(coefficient.has_generator&&non_solar>0)dump=generator_dump*state.number(ResourcePartState::lastGeneratorPowerW)/non_solar;
        p["lastElectricalW"]=electric*fraction;
        double generator_heat=state.number(ResourcePartState::lastGeneratorWasteW);if(coefficient.fission){generator_heat=advance_reactor(p,d,dt).heat_j/dt;state.pull();p["reactorIntegratedThisStep"]=true;}else if(is_rtg(d))p["reactorIntegratedThisStep"]=true; // Shared transient source guard, consumed before dead-source advancement; no RTG fission state.
        double q=electric*fraction*coefficient.heat_fraction+(!state.flag(ResourcePartState::crewDisabled)?coefficient.metabolic:0)+generator_heat+dump+state.number(ResourcePartState::externalHeatW);state.value(ResourcePartState::externalHeatW)=0;q+=propulsion_heat-(jet==jet_heat.end()?0.:jet->second.rcs_export);
        if(coefficient.retractable&&!state.flag(ResourcePartState::electronicsFailed)&&actuators_powered){std::string key=category=="thermal"?"radiatorDeployment":"solarDeployment";double target=flag(p,category=="thermal"?"radiatorDeployed":"solarDeployed",true)?1:0,current=number(p,key,1);if(std::abs(target-current)>1e-8)q+=20*panel_actuator_share(p)*fraction;const double next=current+std::clamp(target-current,-dt/2,dt/2);views[index].definition_dirty=!p.contains(key)||next!=current;p[key]=next;state.refresh(category=="thermal"?ResourcePartState::radiatorDeployment:ResourcePartState::solarDeployment);}
        if(category=="thermal"||coefficient.solar){double angle=state.number(ResourcePartState::angle)+s.state.theta+coefficient.normal_angle*(state.flag(ResourcePartState::mirrored)?-1:1),visibility=illumination,absorbed=(category=="thermal"?coefficient.absorptivity:.9)*1361*coefficient.panel_area*std::abs(std::cos(angle))*visibility*coefficient.deployment;double used=number(s.runtime,"solarGenerationW")>0?solar_used*state.number(ResourcePartState::lastGeneratorPowerW)/number(s.runtime,"solarGenerationW"):0;q+=std::max(0.,absorbed-used);p["thermalSolarW"]=absorbed;}
        double capacity=views[index].thermal->capacity(p),initial_temperature=state.number(ResourcePartState::temperatureK,285),weapon_heat=std::max(0.,state.number(ResourcePartState::weaponHeatGeneratedJ)-state.number(ResourcePartState::cppWeaponHeatAccountedJ));
        const double between_steps_j=(initial_temperature-state.number(ResourcePartState::cppThermalAccountedTemperatureK,initial_temperature-weapon_heat/capacity))*capacity;
        state.value(ResourcePartState::cppWeaponHeatAccountedJ)=state.number(ResourcePartState::weaponHeatGeneratedJ);p["lastWeaponWasteHeatW"]=weapon_heat/std::max(dt,1e-12);
        if(never_overheat){state.value(ResourcePartState::temperatureK)=285;p["weaponLocalExcessJ"]=0;}
        auto& heat=heat_states[index].emplace(p,*views[index].thermal);
        heat.advance_weapon(capacity,dt,never_overheat);
        heat.advance_engine(capacity,dt,never_overheat);
        if(!never_overheat&&!implicit_coast_thermal){if(heat.definition().engine){const double nozzle_heat=std::max(0.,propulsion_heat)*heat.definition().nozzle_heat_share;heat.apply_engine_nozzle_heat(capacity,nozzle_heat*dt);heat.apply_engine_body_heat(capacity,(q-nozzle_heat)*dt);p["lastNozzleAbsorbedHeatW"]=nozzle_heat;}else heat.apply_body_heat(capacity,q*dt);}
        else if(heat.definition().engine)p["lastNozzleAbsorbedHeatW"]=0.;
        double temperature=never_overheat?285:std::clamp(heat.mean_temperature(),3.,20000.);p["lastWasteHeatW"]=q;p["lastCircuitHeatW"]=0;state.value(ResourcePartState::lastRadiatedHeatW)=0;
        return {capacity,initial_temperature,between_steps_j,temperature,q};
    };
    constexpr size_t heat_batch=48;
    std::vector<HeatInput> inputs;
    if(live_count>=2*heat_batch && simulation_workers()>1){
        inputs.resize(s.parts.size());
        parallel_batches(inputs.size(),heat_batch,[&](size_t first,size_t last){
            for(size_t index=first;index<last;++index)
                if(views[index].definition)inputs[index]=prepare_heat(index);
        });
    }
    for(size_t index=0;index<s.parts.size();++index){
        auto& p=s.parts[index];
        auto& state=resource_state[index];
        if(!views[index].definition){
            // Trapped inventory can only escape through the wreck's own
            // openings. Never join the live thermal or propellant networks.
            if(state.flag(ResourcePartState::destroyed)&&state.flag(ResourcePartState::attached,true)&&flag(p,"cppArmorWreck")){
                const auto& d=catalog->definition(p);
                const auto category=text(d,"category");
                if(category=="tank"&&tank_has_opening(p)){
                    const double temperature=vent_tank(p,state,d,state.number(ResourcePartState::temperatureK,285.),number(d,"dryMassKg"),false);
                    state.value(ResourcePartState::temperatureK)=temperature;
                }else if(category=="crew"&&state.number(ResourcePartState::pressureLeakKPaS)>0)vent_cabin(state);
            }
            continue;
        }
        const auto& d=*views[index].definition;
        const auto& coefficient=*views[index].coefficients;
        std::string category=coefficient.category;
        auto [capacity,initial_temperature,between_steps_j,temperature,q]=inputs.empty()?prepare_heat(index):inputs[index];
        auto& heat=*heat_states[index];
        if(category=="tank"&&tank_has_opening(p)&&state.number(ResourcePartState::fuelKg)>0){heat.set_mean_temperature(temperature);heat.flush(p);temperature=vent_tank(p,state,d,temperature,coefficient.dry,infinite_fuel);}
        if(category=="crew"&&state.number(ResourcePartState::pressureLeakKPaS)>0){vent_cabin(state);if(state.number(ResourcePartState::pressureKPa)<30){state.value(ResourcePartState::crewAlive)=0;state.value(ResourcePartState::crewDisabled)=true;views[index].definition_dirty=true;}}
        if(state.flag(ResourcePartState::thermalRunaway)&&!never_overheat&&!is_armor_frame(p)){state.value(ResourcePartState::chargeWh)=0;temperature=std::min(1800.,temperature+35*dt);state.value(ResourcePartState::health)=std::max(0.,state.number(ResourcePartState::health)-coefficient.hp*.035*dt);}
        if(views[index].definition_dirty){views[index].definition=&catalog->definition(p);views[index].coefficients=&resource_definition(*views[index].definition);views[index].thermal=&thermal_definitions.get(*views[index].definition);heat.rebind(*views[index].thermal);views[index].definition_dirty=false;}const auto& updated_coefficients=*views[index].coefficients;const auto& circuit=updated_coefficients.circuit;int group=circuit=="low"?0:circuit=="high"?1:-1;if(category=="thermal"&&(!state.flag(ResourcePartState::enabled,true)||state.flag(ResourcePartState::electronicsFailed)||delivered<=0)||updated_coefficients.fission&&flag(p,"reactorCoolantLost")||updated_coefficients.panel_area>0&&!panel_has_root_circuit(p))group=-1;
        heat.set_mean_temperature(temperature);
        const int physical=circuit=="low"?0:circuit=="high"?1:-1;
        units.push_back({&p,&updated_coefficients,std::move(category),capacity,temperature,initial_temperature,never_overheat?0.:(implicit_coast_thermal?q*dt+between_steps_j:(temperature-initial_temperature)*capacity+between_steps_j),implicit_coast_thermal?q:0.,0,0,group,physical,index});
    }
    s.runtime["lastLeakForceX"]=leak_force.x;s.runtime["lastLeakForceY"]=leak_force.y;s.runtime["lastLeakThrustN"]=leak_force.length();s.runtime["lastLeakTorqueNm"]=leak_torque;s.runtime["lastLeakAccelerationMS2"]=leak_force.length()/std::max(1.,number(before,"massKg"));auto total_force=rotate({number(main,"fx")+number(rcs,"fx"),number(main,"fy")+number(rcs,"fy")},s.state.theta)+leak_force;s.runtime["lastTotalAccelerationMS2"]=total_force.length()/std::max(1.,number(before,"massKg"));
    // Existing materials carry all stored energy. A finite pump/heat-pipe
    // network exchanges heat through each radiator's root cell only; no fluid
    // reservoir, rated-temperature sink or instantaneous global equalization.
    std::map<std::pair<std::string,int>,size_t> panel_groups;
    for(size_t i=0;i<units.size();++i)if(is_panel_leaf(*units[i].part)){const auto& m=units[i].part->at("cppPanelLeaf");panel_groups[{text(m,"groupId"),int(number(m,"index"))}]=i;}
    auto radiating_area=[&](const HeatUnit& unit){const auto& c=*unit.coefficients;return c.panel_area>0?2*c.panel_area*c.deployment*std::clamp(number(*unit.part,"health")/c.hp,0.,1.):c.radiating_area;};
    auto root_rating=[&](const HeatUnit& root){
        double effective_area=radiating_area(root)*root.coefficients->emissivity;
        if(is_panel_leaf(*root.part)){const auto group=text(root.part->at("cppPanelLeaf"),"groupId");for(int k=1;;++k){auto found=panel_groups.find({group,k});if(found==panel_groups.end())break;const auto& leaf=units[found->second];if(leaf.physical_circuit!=root.physical_circuit)break;effective_area+=radiating_area(leaf)*leaf.coefficients->emissivity;}}
        const double rated=root.physical_circuit==1?600:300;
        return 3*5.670374419e-8*effective_area*(std::pow(rated,4)-81.);
    };
    // panel_temperature_nodes aligns its node mean with canonical temperature.
    // Publish each panel source/clamp before the root-circuit contact reads it.
    for(auto& unit:units)if(unit.coefficients->panel_area>0){heat_states[unit.index]->flush(*unit.part);resource_state[unit.index].refresh(ResourcePartState::temperatureK);}
    double hub_temperature[2]={285,285},transport_limit[2]={0,0},transferred[2]={0,0};bool saturated[2]={false,false};bool loop_pumped[2]={false,false};
    std::vector<double> coast_loop_target(units.size(),0.),coast_loop_relax(units.size(),0.),coast_panel_power_w(units.size(),0.);
    for(int loop=0;loop<2;++loop){
        std::vector<ThermalLoopContact> contacts;std::vector<size_t> contact_units;bool pumped=false;
        for(size_t i=0;i<units.size();++i){auto& u=units[i];if(u.circuit!=loop)continue;auto& p=*u.part;auto& state=resource_state[u.index];const auto& d=*views[u.index].definition;
            const bool root=u.category=="thermal"&&u.coefficients->panel_area>0;
            double c=u.capacity,t=heat_states[u.index]->body_temperature(u.capacity),limit=std::numeric_limits<double>::infinity(),g;
            if(u.coefficients->panel_area>0){t=panel_temperature_nodes(p)[0];c/=PANEL_THERMAL_NODES;}
            if(root){limit=std::max(0.,number(d,"thermalTransportW",root_rating(u)))*fraction;g=number(d,"thermalConductanceWK",limit/(loop==1?60:20));if(d.contains("thermalConductanceWK"))g*=fraction;pumped=pumped||limit>0;transport_limit[loop]+=std::max(0.,limit);}
            else{c*=1-views[u.index].thermal->local_fraction();g=number(d,"thermalConductanceWK",c/std::max(.01,number(d,"thermalCouplingSeconds",30)));limit=number(d,"thermalTransportW",limit);}
            contacts.push_back({t,c,std::max(0.,g),std::max(0.,limit),0});contact_units.push_back(i);
        }
        loop_pumped[loop]=pumped;
        if(!pumped||never_overheat)continue;
        if(implicit_coast_thermal){
            // Large high-warp coast steps (>30 s) must couple source heating,
            // finite loop transport and radiative rejection implicitly so a
            // healthy reactor or crew module settles to steady equilibrium
            // instead of spiking by q*dt before radiators radiate.
            double source_sum=0.,rad_eff_area=0.,rad_conductance=0.;
            for(size_t i=0;i<contacts.size();++i){
                const auto& u=units[contact_units[i]];
                if(u.category=="thermal"&&u.coefficients->panel_area>0){rad_eff_area+=radiating_area(u)*u.coefficients->emissivity;rad_conductance+=contacts[i].conductance_w_k;}
                else source_sum+=std::max(0.,u.source_w);
            }
            const double routed=rad_eff_area>0&&transport_limit[loop]>0?std::min(source_sum,transport_limit[loop]):0.;
            if(source_sum>transport_limit[loop]+1e-6)saturated[loop]=true;
            const double rad_eq=rad_eff_area>0?std::clamp(std::pow(81.+routed/(5.670374419e-8*rad_eff_area),.25),3.,20000.):285.;
            hub_temperature[loop]=rad_eq+(rad_conductance>1e-9?routed/rad_conductance:0.);
            for(size_t i=0;i<contacts.size();++i){
                auto& u=units[contact_units[i]];const auto& c=contacts[i];
                if(u.category=="thermal"&&u.coefficients->panel_area>0){
                    const double share=rad_eff_area>0?routed*(radiating_area(u)*u.coefficients->emissivity/rad_eff_area):0.;
                    coast_panel_power_w[contact_units[i]]=share;
                    u.circuit_j=share*dt;(*u.part)["lastCircuitHeatW"]=share;transferred[loop]+=share;
                }else{
                    const double rejected=source_sum>0?std::max(0.,u.source_w)*(routed/source_sum):0.;
                    u.source_w=std::max(0.,u.source_w-rejected);
                    u.circuit_j=-rejected*dt;(*u.part)["lastCircuitHeatW"]=-rejected;
                    const double g=std::max(0.,c.conductance_w_k),cap_eff=std::max(1.,c.capacity_j_k);
                    coast_loop_target[contact_units[i]]=std::clamp(hub_temperature[loop]+(g>1e-9?rejected/g:0.),3.,20000.);
                    coast_loop_relax[contact_units[i]]=g>0?1.-std::exp(-dt*g/cap_eff):0.;
                }
            }
            continue;
        }
        hub_temperature[loop]=exchange_thermal_loop(contacts,dt);
        double received_j=0;for(const auto& c:contacts)received_j+=std::max(0.,c.heat_j);
        const double pump_fraction=received_j>0?std::min(1.,transport_limit[loop]*dt/received_j):1.;
        if(pump_fraction<1-1e-10)saturated[loop]=true;
        for(auto& c:contacts)c.heat_j*=pump_fraction;
        for(size_t i=0;i<contacts.size();++i){auto& u=units[contact_units[i]];const auto& c=contacts[i];u.circuit_j=c.heat_j;(*u.part)["lastCircuitHeatW"]=c.heat_j/std::max(dt,1e-12);transferred[loop]+=std::max(0.,c.heat_j)/std::max(dt,1e-12);if(u.category=="thermal"&&std::isfinite(c.limit_w)&&c.limit_w>0&&std::abs(c.heat_j)>=c.limit_w*dt*(1-1e-8))saturated[loop]=true;}
    }
    std::vector<PanelHeatInput> panel_heat;panel_heat.reserve(units.size());
    for(size_t ui=0;ui<units.size();++ui){auto& unit=units[ui];auto& p=*unit.part;auto& state=resource_state[unit.index];const auto& coefficient=*unit.coefficients;const auto& definition=*views[unit.index].definition;auto& heat=*heat_states[unit.index];
        const double whole_area=radiating_area(unit),nozzle_area=heat.definition().engine?whole_area*heat.definition().nozzle_area_fraction:0.,area=whole_area-nozzle_area,emissivity=coefficient.emissivity;
        if(coefficient.panel_area>0){
            if(implicit_coast_thermal){
                const double total_w=coast_panel_power_w[ui]+unit.source_w;
                auto field=panel_temperature_nodes(p);Json out=Json::array();double sum=0.,radiated=0.;
                const double node_cap=std::max(1.,unit.capacity)/PANEL_THERMAL_NODES;
                for(int k=0;k<PANEL_THERMAL_NODES;++k){
                    const double t0=field[k],t1=passive_thermal_step(t0,node_cap,total_w/PANEL_THERMAL_NODES,area/PANEL_THERMAL_NODES,emissivity,dt);
                    out.push_back(t1);sum+=t1;radiated+=std::max(0.,node_cap*(t0-t1)+total_w/PANEL_THERMAL_NODES*dt);
                }
                p["cppPanelThermal"]={{"version",1},{"nodesK",std::move(out)}};p["temperatureK"]=sum/PANEL_THERMAL_NODES;p["lastRadiatedHeatW"]=radiated/std::max(dt,1e-12);
                heat.pull(p);resource_state[unit.index].refresh(ResourcePartState::temperatureK);resource_state[unit.index].refresh(ResourcePartState::lastRadiatedHeatW);
            }else panel_heat.push_back({&p,&definition,unit.capacity,unit.temperature,unit.circuit_j/unit.capacity,area,emissivity});
        }else{
            if(!never_overheat&&!implicit_coast_thermal)heat.apply_body_heat(unit.capacity,unit.circuit_j);
            double body_capacity=unit.capacity*(1-heat.definition().local_fraction()),initial=std::max(3.,heat.body_temperature(unit.capacity));
            if(implicit_coast_thermal&&unit.circuit>=0&&loop_pumped[unit.circuit]&&coast_loop_relax[ui]>0.){
                const double relaxed=initial+(coast_loop_target[ui]-initial)*coast_loop_relax[ui];
                heat.apply_body_heat(unit.capacity,(relaxed-initial)*body_capacity);
                initial=std::max(3.,heat.body_temperature(unit.capacity));
            }
            double extra=engine_has_integrated_cooling(definition)?number(definition,"builtInCoolingAreaM2"):0,extra_emissivity=number(definition,"builtInCoolingEmissivity",.88),effective=area*emissivity+extra*extra_emissivity,total=area+extra;
            const double implicit_src=implicit_coast_thermal?unit.source_w:0.;
            double final=never_overheat?285:thermal_next(initial,body_capacity,implicit_src,total,total>0?effective/total:emissivity,dt);
            unit.radiated_j=never_overheat?0.:std::max(0.,(initial-final)*body_capacity+implicit_src*dt);
            if(!never_overheat)heat.apply_body_heat(unit.capacity,(final-initial)*body_capacity);
            if(engine_has_integrated_cooling(definition))p["lastBuiltInCoolingW"]=unit.radiated_j/std::max(dt,1e-12)*(effective>0?extra*extra_emissivity/effective:0);
            if(heat.definition().engine){const double nozzle_capacity=unit.capacity*heat.definition().nozzle_fraction,nozzle_initial=std::max(3.,heat.nozzle_temperature(unit.capacity));const double nozzle_final=never_overheat?285:thermal_next(nozzle_initial,nozzle_capacity,0,nozzle_area,heat.definition().nozzle_emissivity,dt),nozzle_radiated=never_overheat?0.:std::max(0.,(nozzle_initial-nozzle_final)*nozzle_capacity);if(!never_overheat)heat.apply_engine_nozzle_heat(unit.capacity,-nozzle_radiated);p["lastNozzleRadiatedHeatW"]=nozzle_radiated/std::max(dt,1e-12);unit.radiated_j+=nozzle_radiated;heat.update_engine_protection(unit.capacity,never_overheat);}
            state.value(ResourcePartState::lastRadiatedHeatW)=unit.radiated_j/std::max(dt,1e-12);
        }
    }
    // External panel integration reads/writes canonical JSON. Publish all
    // delayed telemetry first, then refresh only those external panel states.
    for(auto& unit:units){heat_states[unit.index]->flush(*unit.part);resource_state[unit.index].refresh(ResourcePartState::temperatureK);}
    if(!panel_heat.empty())advance_panel_thermal(panel_heat,dt,never_overheat);update_panel_leaf_poses(s.parts);for(size_t i=0;i<s.parts.size();++i)if(is_panel_leaf(s.parts[i])){resource_state[i].refresh(ResourcePartState::x);resource_state[i].refresh(ResourcePartState::y);}
    if(!panel_heat.empty())for(auto& unit:units)if(unit.coefficients->panel_area>0){heat_states[unit.index]->pull(*unit.part);resource_state[unit.index].refresh(ResourcePartState::temperatureK);resource_state[unit.index].refresh(ResourcePartState::lastRadiatedHeatW);}
    auto& loops=s.runtime["cppThermalLoops"];if(!loops.is_object())loops=Json::object();for(auto it=loops.begin();it!=loops.end();)if(it.key()!="low"&&it.key()!="high")it=loops.erase(it);else ++it;
    for(int loop=0;loop<2;++loop){double capacity=0,energy_j=0,source_j=0,radiated_j=0,root_t=0,root_c=0,source_t=0,source_c=0,residual=0;
        for(auto& u:units)if(u.physical_circuit==loop){auto& p=*u.part;auto& state=resource_state[u.index];const auto& d=*views[u.index].definition;const double t=state.number(ResourcePartState::temperatureK,285),inventory_capacity=views[u.index].thermal->capacity(p);if(u.coefficients->panel_area>0)u.radiated_j=state.number(ResourcePartState::lastRadiatedHeatW)*dt;
            capacity+=inventory_capacity;energy_j+=inventory_capacity*t;source_j+=u.source_j;radiated_j+=u.radiated_j;
            residual+=u.capacity*(t-u.temperature)-u.circuit_j+u.radiated_j;
            const bool root=u.category=="thermal"&&u.coefficients->panel_area>0&&panel_has_root_circuit(p);
            if(root){root_t+=inventory_capacity*panel_temperature_nodes(p)[0];root_c+=inventory_capacity;}else if(u.coefficients->panel_area<=0){source_t+=inventory_capacity*heat_states[u.index]->body_temperature(inventory_capacity);source_c+=inventory_capacity;}
        }
        const double actual_t=capacity>0?energy_j/capacity:285,root_temperature=root_c>0?root_t/root_c:285;
        assign_ordered_fields(loops[loop==0?"low":"high"],{{"capacityJK",capacity},{"coolantTemperatureK",transport_limit[loop]>0?hub_temperature[loop]:actual_t},{"energyResidualJ",never_overheat?0.:residual},{"netHeatW",(source_j-radiated_j)/std::max(dt,1e-12)},{"radiatedW",radiated_j/std::max(dt,1e-12)},{"radiatorRootTemperatureK",root_temperature},{"saturated",saturated[loop]},{"saturationBasis","finite-transport"},{"sourceHeatW",source_j/std::max(dt,1e-12)},{"sourceTemperatureK",source_c>0?source_t/source_c:actual_t},{"storedEnergyJ",energy_j},{"temperatureK",actual_t},{"transferW",transferred[loop]},{"transportLimitW",transport_limit[loop]}});
        for(auto& u:units)if(u.physical_circuit==loop){(*u.part)["thermalLoopTemperatureK"]=actual_t;(*u.part)["lastThermalSourceHeatW"]=u.source_j/std::max(dt,1e-12);}
    }

    for(auto& u:units)resource_state[u.index].value(ResourcePartState::cppThermalAccountedTemperatureK)=resource_state[u.index].number(ResourcePartState::temperatureK,285);
    for(auto& unit:units){auto& p=*unit.part;auto& state=resource_state[unit.index];const auto& coefficient=*unit.coefficients;const auto& category=unit.category;double temperature=state.number(ResourcePartState::temperatureK,285);if(p.contains("laserSurfaceEnergyJ")){state.value(ResourcePartState::laserSurfaceEnergyJ)=never_overheat?0.:state.number(ResourcePartState::laserSurfaceEnergyJ)*std::exp(-dt/8);p["laserSurfaceTemperatureK"]=never_overheat?285.:std::min(20000.,temperature+state.number(ResourcePartState::laserSurfaceEnergyJ)/std::max(1e-6,state.number(ResourcePartState::laserSurfaceCapacityJK,7)));}
        double damage=coefficient.damage_temperature,critical=coefficient.critical_temperature;if(views[unit.index].thermal->weapon){const auto& d=*views[unit.index].definition;temperature=heat_states[unit.index]->body_temperature(unit.capacity);damage=views[unit.index].thermal->weapon_damage;critical=views[unit.index].thermal->weapon_critical;}if(category=="thermal"&&coefficient.capacity_wh<=0&&!coefficient.has_generator){const auto material=text(p,"radiatorMaterialId");if(material=="graphene-tube"){damage=1800;critical=2600;}else if(material=="nb-zr"){damage=1400;critical=2100;}else if(material=="graphite-copper"){damage=1100;critical=1500;}}
        if(views[unit.index].thermal->engine){const auto& d=*views[unit.index].definition;temperature=heat_states[unit.index]->engine_body_temperature(unit.capacity);const auto& thermal=*views[unit.index].thermal;const double local_severity=(heat_states[unit.index]->nozzle_temperature(unit.capacity)-thermal.nozzle_damage)/std::max(1.,thermal.nozzle_critical-thermal.nozzle_damage);if(local_severity>=0)temperature=std::max(temperature,damage+local_severity*(critical-damage));}
        if(coefficient.panel_area>0){const auto nodes=panel_temperature_nodes(p);temperature=*std::max_element(nodes.begin(),nodes.end());}
        if(is_armor_frame(p)){state.value(ResourcePartState::health)=std::max(1.,state.number(ResourcePartState::health,1));if(!never_overheat&&!indestructible&&frame_heat_erosion(*catalog,p,unit.capacity,dt,s.state.t))views[unit.index].definition_dirty=true;state.pull();continue;}
        if(temperature>=damage&&!never_overheat&&!indestructible){double severity=std::clamp((temperature-damage)/(critical-damage),0.,4.);if(temperature>=damage+(critical-damage)*.35){if(category=="crew"){state.value(ResourcePartState::crewAlive)=0;state.value(ResourcePartState::crewDisabled)=true;views[unit.index].definition_dirty=true;}if(coefficient.vulnerable)state.value(ResourcePartState::electronicsFailed)=true;}if(coefficient.capacity_wh>0&&temperature>=640){state.value(ResourcePartState::thermalRunaway)=true;state.value(ResourcePartState::chargeWh)=0;state.value(ResourcePartState::electronicsFailed)=true;}const double thermal_damage=coefficient.hp*(.007+.06*severity*severity)*dt;state.value(ResourcePartState::health)=std::max(0.,state.number(ResourcePartState::health)-thermal_damage);if(views[unit.index].thermal->engine)p["engineOverheatDamage"]=number(p,"engineOverheatDamage")+thermal_damage;}
        if(state.number(ResourcePartState::health)<=0){state.value(ResourcePartState::destroyed)=true;state.value(ResourcePartState::attached)=false;if(category!="tank")state.value(ResourcePartState::fuelKg)=0;}
    }
    // Only this synchronous resource pass owns these parts. Definition fields
    // can change here through deployment or crew losses; those writers refresh
    // their view explicitly. All final runtime values are captured after heat,
    // failure and venting, at the exact old mass/refresh boundary.
    std::vector<StatsPartState> prepared(s.parts.size());
    for(size_t index=0;index<s.parts.size();++index){const auto& p=s.parts[index];auto& state=resource_state[index];auto& view=views[index];if(view.definition_dirty||(!view.definition&&state.flag(ResourcePartState::attached,true)&&(!state.flag(ResourcePartState::destroyed)||flag(p,"cppArmorWreck"))))view.definition=&catalog->definition(p);auto& stamp=prepared[index];stamp.flags={state.flag(ResourcePartState::attached,true),state.flag(ResourcePartState::destroyed),state.flag(ResourcePartState::mirrored),state.flag(ResourcePartState::enabled,true),state.flag(ResourcePartState::electronicsFailed),state.flag(ResourcePartState::crewDisabled)};if(view.definition){const auto& d=*view.definition;stamp.definition=&d;stamp.values={state.number(ResourcePartState::x),state.number(ResourcePartState::y),state.number(ResourcePartState::angle),state.number(ResourcePartState::fuelKg),state.number(ResourcePartState::chargeWh),state.number(ResourcePartState::temperatureK,285),state.number(ResourcePartState::health,number(d,"hp")),state.number(ResourcePartState::generatorLevel,1),state.number(ResourcePartState::gunAimAngle),state.number(ResourcePartState::infraredAimAngle),state.number(ResourcePartState::solarDeployment,1),state.number(ResourcePartState::radiatorDeployment,1),state.number(ResourcePartState::reactorDecayHeatW),state.flag(ResourcePartState::reactorScrammed)?1.:0.,state.number(ResourcePartState::laserAimAngle)};}}
    const auto& after=mass_for(s,&prepared);if(!wreck_vented&&std::abs(number(before,"inertiaKgM2")-number(after,"inertiaKgM2"))>1e-8&&number(before,"fuelKg")==number(after,"fuelKg"))s.state.omega*=number(before,"inertiaKgM2")/number(after,"inertiaKgM2");recenter(s,before,after);reuse_json_storage(s.stats,after);refresh_stats(s,false,nullptr,&prepared);
}
void Simulation::integrate_ship(Ship& s,double h,const Json* prepared_navigation,const State* prepared_coast){if(s.crashed)return;std::chrono::steady_clock::time_point profile_stage;if(profile_integration_)profile_stage=std::chrono::steady_clock::now();auto profile_boundary=[&](double& counter){if(profile_integration_){auto next=std::chrono::steady_clock::now();counter+=std::chrono::duration<double,std::milli>(next-profile_stage).count();profile_stage=next;}};
    const bool control=controllable(s);
    const bool manual_pilot=s.id==player_id&&pilot_override();
    const bool active=s.id==player_id&&(manual_pilot||!friendly_ai_proxy_enabled(s));
    Json computed_navigation;
    if(!prepared_navigation)computed_navigation=flight_navigation_control(*this,s,h);
    const auto& nav=prepared_navigation?*prepared_navigation:computed_navigation;
    double command=active?(engine_latched?throttle:0):number(s.runtime,"commandThrottle");
    std::string attitude=manual_pilot?(pilot_attitude.empty()?"manual":pilot_attitude):
                         active?mode:text(s.runtime,"mode","manual");
    double turn=active?input_turn:number(s.runtime,"turn");
    double ax=active?input_axial:number(s.runtime,"rcsAxial"),lat=active?input_lateral:number(s.runtime,"rcsLateral");
    bool hasTarget=false;
    double heading=s.hold_angle;
    if(flag(nav,"active")){command=number(nav,"throttle");heading=number(nav,"heading",s.state.theta);hasTarget=true;}
    else if(s.runtime.contains("desiredAngle")&&!active){heading=number(s.runtime,"desiredAngle");hasTarget=true;}
    else if(attitude=="hold"){heading=manual_pilot?pilot_hold_angle:s.hold_angle;hasTarget=true;}
    else if(attitude=="prograde"||attitude=="retrograde"){auto q=orbital_elements(s.state,primary_body(s.state));heading=std::atan2(number(q,"vy"),number(q,"vx"))+(attitude=="retrograde"?PI:0);hasTarget=true;}else if(attitude=="radial-out"||attitude=="radial-in"){auto q=orbital_elements(s.state,primary_body(s.state));heading=number(q,"angle")+(attitude=="radial-in"?PI:0);hasTarget=true;}else if(attitude=="target"||attitude=="anti-target"||attitude=="target-normal"){auto target=navigation_target_state(*this,active?target_id:s.target_id);if(!target.is_null()){auto t=state_from_json(target["state"]);heading=std::atan2(t.y-s.state.y,t.x-s.state.x)+(attitude=="anti-target"?PI:attitude=="target-normal"?PI/2:0);hasTarget=true;}}
    const bool player_warp_still=active&&player_controls_locked()&&!flag(nav,"active");
    const bool warp_coast_lock=player_warp_still||(!active&&effective_warp_>10.&&!flag(nav,"active"));
    if(warp_coast_lock){command=turn=ax=lat=0;hasTarget=false;attitude="manual";if(player_warp_still){s.state.omega=0.;s.hold_angle=s.state.theta;}}
    if(!control){command=turn=ax=lat=0;hasTarget=false;s.runtime["commandThrottle"]=0;}ControlMassView control_mass(*this,s,s.stats);Json computed_main;const Json* main_output=&zero_drive_output();if(command!=0){computed_main=drive(s,command);main_output=&computed_main;}double available=number(s.runtime,"generationW")+number(s.stats,"energyWh")*3600/std::max(h,1e-12);if(!flight_cheat(settings,s,"infiniteElectricity")&&number(s.runtime,"basePowerW")+number(s.runtime,"externalPowerW")+number(*main_output,"powerW")>available+1e-8)main_output=&zero_drive_output();const auto& main=*main_output;const double initial_mass=number(s.stats,"massKg"),initial_dry_mass=number(s.stats,"dryMassKg");double I=number(s.stats,"inertiaKgM2"),alpha=0,positive=0,negative=0,fxmax=0,fymax=0,fxnegative=0,fynegative=0;auto cm=com(s.stats);std::map<std::string,double> rcs_fuel;if(control&&(turn!=0||hasTarget||ax!=0||lat!=0||nav.contains("rcsForce")||flag(s.runtime,"brake")))for(const auto* source:propulsion_parts(s,false))if(const auto& p=*source;live(p)&&!flag(p,"electronicsFailed")){const auto& d=catalog->definition(p);if(text(d,"category")=="rcs"&&flag(p,"enabled",true)&&number(d,"minimumOperatingPowerW")<=available-number(s.runtime,"basePowerW")-number(s.runtime,"externalPowerW")-number(main,"powerW")+1e-8&&(flight_cheat(settings,s,"infiniteFuel")||usable_cached(*catalog,s,text(d,"resourceId"),rcs_fuel)>0))for(const auto& nozzle:rcs_geometry(d).nozzles){double reflection=flag(p,"mirrored")?-1.:1.;auto f=rotate({number(d,"forceN"),0},number(p,"angle")+nozzle.force_angle*reflection);auto at=nozzle.outlet;at.y*=reflection;at=rotate(at,number(p,"angle"))+Vec2d{number(p,"x"),number(p,"y")};double tau=(at.x-cm.x)*f.y-(at.y-cm.y)*f.x;positive+=std::max(0.0,tau);negative+=std::max(0.0,-tau);fxmax+=std::max(0.0,f.x);fymax+=std::max(0.0,f.y);fxnegative+=std::max(0.,-f.x);fynegative+=std::max(0.,-f.y);}}
    // Player commands use the same valve for real translation and manual
    // rotation. Automatic attitude/navigation retain their own full authority.
    const double manual_rcs_level=active&&!flag(nav,"active")?std::clamp(throttle,0.,1.):1.;
    if(turn!=0){alpha=turn*12*PI/180;if(active&&!flag(nav,"active"))alpha=std::clamp(I*alpha,-negative,positive)*manual_rcs_level/I;}else if(flag(s.runtime,"brake"))alpha=std::clamp(-s.state.omega*5,-12*PI/180,12*PI/180);else if(hasTarget)alpha=attitude_alpha(wrap_angle(heading-s.state.theta),s.state.omega,std::min(12*PI/180,std::max(0.0,(positive+number(main,"torque"))/I)),std::min(12*PI/180,std::max(0.0,(negative-number(main,"torque"))/I)));
    if(turn==0&&hasTarget&&std::abs(wrap_angle(heading-s.state.theta))<.001&&std::abs(s.state.omega)<.0005&&std::abs(number(main,"torque"))<.01)alpha=std::clamp(-s.state.omega/.4,-negative/I,positive/I);
    if(turn==0&&hasTarget&&std::abs(wrap_angle(heading-s.state.theta))<.001&&std::abs(s.state.omega)<1e-6&&std::abs(number(main,"torque"))<.01)alpha=0;
    // Scale the feasible actuator box with a pure manual request as well as
    // its target wrench. Otherwise low settings can select a different active
    // set and fail to scale the full-setting physical output consistently.
    const double nozzle_limit=active&&!flag(nav,"active")&&!hasTarget&&!flag(s.runtime,"brake")?manual_rcs_level:1.;
    Vec2d requestedRcs=flag(nav,"active")&&nav.contains("rcsForce")?Vec2d{number(nav["rcsForce"],"x"),number(nav["rcsForce"],"y")}:Vec2d{ax*(ax>=0?fxmax:fxnegative)*manual_rcs_level,lat*(lat>=0?fymax:fynegative)*manual_rcs_level};double requested_torque=control?(I*alpha-(hasTarget||flag(s.runtime,"brake")?number(main,"torque"):0)):0;Json computed_rcs;const Json* rcs_output=&zero_rcs_output();if(requested_torque!=0||requestedRcs.x!=0||requestedRcs.y!=0){computed_rcs=allocate_rcs(s,requested_torque,requestedRcs,&rcs_fuel,flight_cheat(settings,s,"infiniteElectricity")?1e100:std::max(0.,available-number(s.runtime,"basePowerW")-number(s.runtime,"externalPowerW")-number(main,"powerW")),h,&main["flows"],nozzle_limit);rcs_output=&computed_rcs;}if(!control||!flight_cheat(settings,s,"infiniteElectricity")&&number(s.runtime,"basePowerW")+number(s.runtime,"externalPowerW")+number(main,"powerW")+number(*rcs_output,"powerW")>available+1e-8)rcs_output=&zero_rcs_output();const auto& rcs=*rcs_output;alpha=(number(main,"torque")+number(rcs,"torque"))/I;
    profile_boundary(integration_profile_.control);auto old=s.state;double fx=number(main,"fx")+number(rcs,"fx"),fy=number(main,"fy")+number(rcs,"fy"),flow=number(main,"flowKgS");for(auto& kv:rcs["flows"].items())flow+=kv.value().get<double>();auto thrust_acceleration=[&](double t,double x,double y){if(x==0&&y==0)return Vec2d{};double elapsed=t-old.t,theta=old.theta+old.omega*elapsed+alpha*elapsed*elapsed/2;auto force=rotate({x,y},theta);double mass=std::max(initial_dry_mass,initial_mass-(flight_cheat(settings,s,"infiniteFuel")?0:flow*elapsed));return force/(std::max(1.0,mass)*1000);};
    auto acceleration=[&](double t){return thrust_acceleration(t,fx,fy);};
    if(prepared_coast && fx==0 && fy==0 && !flag(nav,"active"))
        s.state=*prepared_coast;
    else s.state=(fx==0&&fy==0&&effective_warp_>10.&&!flag(nav,"active"))?conic_state_at(old,old.t+h,primary_body(old)):rk4_thrust(old,h,acceleration);
    // A pilot may steer, brake or translate independently of a scheduled burn.
    // Only actual main-engine impulse can advance an already firing node.
    const auto impulse_acceleration=manual_pilot?
        thrust_acceleration(old.t+h/2,number(main,"fx"),number(main,"fy")):acceleration(old.t+h/2);
    record_celestial_transfer_impulse(s,impulse_acceleration,h);s.state.omega=old.omega+alpha*h;s.state.theta=wrap_angle(old.theta+old.omega*h+alpha*h*h/2);profile_boundary(integration_profile_.orbit);
    // Manual node tracking needs this step's delivered main thrust, not the previous one.
    s.runtime["lastNetThrustN"]=number(main,"netThrustN");
    if(s.id==player_id||(s.ai&&s.faction=="friendly"))
        s.runtime["lastAppliedThrottle"]=number(main,"netThrustN")>0.?std::clamp(command,0.,1.):0.;
    if(s.runtime.contains("maneuverPlan")&&s.runtime["maneuverPlan"].is_object()&&flag(s.runtime["maneuverPlan"],"manual"))record_manual_maneuver_impulse(*this,s,impulse_acceleration,h);else record_navigation_impulse(*this,s.id,impulse_acceleration,h);
    s.runtime["deltaV"]=number(s.runtime,"deltaV")+std::hypot(fx,fy)/std::max(1.0,initial_mass)*h/1000;s.runtime["lastThrustN"]=number(main,"thrustN");s.runtime["lastMassFlowKgS"]=number(main,"flowKgS");reuse_json_storage(s.runtime["lastEngineJets"],main["jets"]);reuse_json_storage(s.runtime["lastRcsJets"],rcs["jets"]);if(!manual_pilot){s.runtime["mode"]=attitude;s.runtime["throttle"]=active?throttle:number(s.runtime,"commandThrottle");}profile_boundary(integration_profile_.control);control_mass.release();update_resources(s,h,main,rcs);profile_boundary(integration_profile_.resources);
    const auto primary=primary_body(s.state);
    const double ship_margin=number(s.stats,"radius")/1000+.001;
    // A long Kepler coast may span an entire safe orbit. Its straight
    // chord could cross the body, so reject such chords by periapsis.
    auto candidate=sweep_irregular_surface(old,s.state,primary,ship_margin);
    if(!candidate.id.empty()&&candidate.id==primary&&h>20.&&effective_warp_>10.&&fx==0&&fy==0&&primary_body(old)==primary){
        const double outer=require_celestial_body(primary).radius_km*celestial_shape_extent(primary);
        if(number(orbital_elements(old,primary),"rp")>outer+ship_margin)candidate={};
    }
    const bool shaped=!candidate.id.empty();
    const auto& surface_id=shaped?candidate.id:primary;
    const auto b=body(surface_id,s.state.t);
    const double atmosphere=require_celestial_body(surface_id).atmosphere_km;
    const bool near_surface=shaped||(!irregular_celestial_shape(primary)&&std::hypot(s.state.x-b.x,s.state.y-b.y)<=b.r+atmosphere+ship_margin);
    if(near_surface)for(auto& p:s.parts)if(live(p)){
        const auto& d=catalog->definition(p);const bool frame=is_armor_frame(p);if(frame&&number(d,"dryMassKg")<=0)continue;
        const Vec2d local=Vec2d{number(p,"x"),number(p,"y")}-com(s.stats);
        const auto off=rotate(local,s.state.theta);
        const double margin=std::hypot(number(d,"width"),number(d,"height"))/2000;
        const Vec2d relative{s.state.x+off.x/1000-b.x,s.state.y+off.y/1000-b.y};
        const double r=relative.length();
        CelestialContact contact;
        if(shaped){
            const auto old_off=rotate(local,old.theta);
            State from=old,to=s.state;
            from.x+=old_off.x/1000;from.y+=old_off.y/1000;
            to.x+=off.x/1000;to.y+=off.y/1000;
            contact=sweep_irregular_surface(from,to,primary,margin);
            if(contact.id!=surface_id)continue;
            s.runtime["lastHazard"]="surface";
            s.runtime["lastSurfaceBody"]=surface_id;
        }
        if(atmosphere>0&&r<=b.r+atmosphere+margin){
            if(frame){if(!flight_cheat(settings,s,"indestructible")){auto profile=armor_frame_profile(p);armor_frame_damage(p,{(profile.front().x+profile.back().x)/2,0},(profile.back().x-profile.front().x)/2,2*h,true);}p["health"]=std::max(1.,number(p,"health",1));}
            else{p["health"]=std::max(0.0,number(p,"health")-number(d,"hp")*2*h);if(number(p,"health")<=0){p["destroyed"]=true;p["attached"]=false;}}
            s.runtime["lastHazard"]="atmosphere";
        }else if(shaped||r<=b.r+margin){
            Vec2d normal{s.state.x-b.x,s.state.y-b.y};
            normal=shaped?contact.normal:normal/std::max(1e-20,normal.length());
            Vec2d velocity{s.state.vx-b.vx,s.state.vy-b.vy};
            if(shaped){
                // The surface moves normally as an elongated body rotates.
                const double period=celestial_spin_period(surface_id);
                if(period!=0.)velocity=velocity-Vec2d{-relative.y,relative.x}*(2*PI/period);
            }
            const double inward=-velocity.dot(normal)*1000,damage=inward>3?sq(inward-3)*.8:0;
            if(frame){if(!flight_cheat(settings,s,"indestructible")&&damage>0){auto hit=rotate(normal*(-margin*1000),-s.state.theta-number(p,"angle"));if(flag(p,"mirrored"))hit.y=-hit.y;armor_frame_damage(p,hit,std::max(.04,inward*.005),damage/std::max(1.,number(d,"hp")));}p["health"]=std::max(1.,number(p,"health",1));}
            else if(!flight_cheat(settings,s,"indestructible"))p["health"]=std::max(0.0,number(p,"health")-damage);
            if(!frame&&number(p,"health")<=0){p["destroyed"]=true;p["attached"]=false;}
            else{double push=(shaped?contact.depth_km:b.r+margin-r)+.00001;s.state.x+=normal.x*push;s.state.y+=normal.y*push;if(inward>0){s.state.vx+=normal.x*inward/1000;s.state.vy+=normal.y*inward/1000;}}
        }
    }
    if(near_surface)refresh_stats(s);emit_destroyed_debris(*this,s,s.stats);if(number(s.stats,"massKg")<=0){s.crashed=true;s.runtime["crash"]={{"reason",text(s.runtime,"lastHazard","breakup")},{"body",shaped?surface_id:primary_body(s.state)}};}if(active&&!controllable(s))engine_latched=false;profile_boundary(integration_profile_.hazards);
}
void Simulation::restart(bool populate){auto campaign=settings.find("customCampaign");if(campaign!=settings.end()&&campaign->is_object()){const Json config=*campaign;start_custom_campaign(*this,config);return;}start_flight(initial_blueprint_,populate);}
bool Simulation::pilot_override() const{
    if(!controlled_kkv_id.empty()||player_controls_locked())return false;
    const auto* hull=player();
    return hull&&!hull->crashed&&friendly_ai_proxy_enabled(*hull)&&
        (input_turn!=0||input_axial!=0||input_lateral!=0||engine_latched||
         !pilot_attitude.empty()||flag(hull->runtime,"brake"));
}
void Simulation::clear_player_controls(){
    input_turn=input_axial=input_lateral=0;
    pilot_attitude.clear();pilot_hold_angle=0;
    throttle=0;
    engine_latched=fire_latched=false;
    mode="manual";
    if(auto* hull=player()){
        hull->runtime["brake"]=false;
        hull->runtime["lastAppliedThrottle"]=0.;
        if(!friendly_ai_proxy_enabled(*hull)){
            hull->state.omega=0.;
            hull->hold_angle=hull->state.theta;
            hull->runtime["mode"]="manual";
            hull->runtime["commandThrottle"]=0.;
            hull->runtime["rcsAxial"]=hull->runtime["rcsLateral"]=0.;
        }
        hull->runtime["lastEngineJets"]=Json::array();
        hull->runtime["lastRcsJets"]=Json::array();
        for(auto& part:hull->parts){part["gunFiring"]=false;part["laserFiring"]=false;part["lastGunPowerW"]=0.;part["lastLaserPowerW"]=0.;part["lastLaserOpticalW"]=0.;part["lastLaserWasteHeatW"]=0.;}
    }
    if(auto* controlled=find_kkv(*this,controlled_kkv_id)){(*controlled)["commandThrottle"]=0.;(*controlled)["commandTurn"]=0.;(*controlled)["commandRcsX"]=0.;(*controlled)["commandRcsY"]=0.;(*controlled)["manualEngineLatched"]=false;}
}
void Simulation::set_warp_request(double requested){
    const int requested_index=time_warp_index(requested);
    if(requested_index<0)throw std::invalid_argument("Invalid warp request");
    warp=requested=TIME_WARP_VALUES[requested_index];
    if(requested<=1.)effective_warp_=requested;
    if(requested>10.){
        // Keep autonomous coast and celestial-transfer segments intact. A
        // live manual burn, attitude input or rendezvous is released before
        // the multiplier can rise above the control-safe boundary.
        const auto* hull=player();const auto plan=hull?hull->runtime.value("maneuverPlan",Json::object()):Json::object();const bool autonomous_coast=plan.is_object()&&flag(plan,"active")&&flag(plan,"manual")&&flag(plan,"coastWarp",false);
        if(executing&&!celestial_transfer_coasting(hull)&&!autonomous_coast)navigation_manual_takeover(*this,"High warp control lock");
        clear_player_controls();
    }
}
bool Simulation::player_controls_locked() const{return warp>10.||effective_warp_>10.;}
std::string Simulation::warp_limit_reason() const{
    const auto* hull=player();if(!hull||hull->crashed)return "";
    const std::string player_key="ship:"+hull->id;
    if(auto policy=settings.find("warpPolicy");policy!=settings.end()&&policy->is_object()){
        if(flag(*policy,"crashOrbit"))return "crash-orbit";
        if(flag(*policy,"aiKkvPhysics"))return "kkv-physics";
        if(flag(*policy,"incomingKkv"))return "incoming-kkv";
        if(flag(*policy,"aiAttack"))return "ai-attack";
        if(flag(*policy,"aiManeuver"))return "ai-maneuver";
    }
    // A low periapsis is an early, inexpensive warning. The actual surface
    // and atmosphere integrator remains authoritative and is handled below.
    const std::string ref=primary_body(hull->state);
    const auto center=body(ref,hull->state.t);
    const double radius=std::hypot(hull->state.x-center.x,hull->state.y-center.y);
    const double atmosphere=require_celestial_body(ref).atmosphere_km;
    const auto orbit=orbital_elements(hull->state,ref);
    const double periapsis=number(orbit,"periapsisAltitudeKm",number(orbit,"rp")-center.r);
    const double ship_margin=number(hull->stats,"radius",0.)/1000.;
    const bool inbound_or_bound=number(orbit,"e")<1.||number(orbit,"vr")<0.;
    if(irregular_celestial_shape(ref)?celestial_surface_gap(ref,hull->state)<=ship_margin:radius<=center.r+atmosphere+ship_margin)return "crash-orbit";
    if(inbound_or_bound&&periapsis<=atmosphere+std::max(10.,ship_margin*2.))return "crash-orbit";
    if(auto impact=settings.find("predictionImpact");impact!=settings.end()&&impact->is_object()&&number(*impact,"t",1e100)-time<=21600.)return "crash-orbit";
    for(const auto& enemy:ships){
        if(enemy.id==hull->id||enemy.faction!="enemy"||enemy.crashed)continue;
        const auto ai=enemy.runtime.find("combatAI");if(ai==enemy.runtime.end()||!ai->is_object())continue;
        const auto key=text(*ai,"targetKey");const bool targets_player=key==hull->id||key==player_key;
        const double dist=std::hypot(enemy.state.x-hull->state.x,enemy.state.y-hull->state.y);
        if(!flag(*ai,"active")){
            if(flag(*ai,"eligible")&&number(*ai,"contactSinceS",-1.)>=0.&&dist<=65.&&targets_player)return "ai-attack";
            continue;
        }
        const auto phase=text(*ai,"phase");
        bool active_weapon_fire=false;
        for(const auto& part:enemy.parts)if(live(part)&&(flag(part,"gunFiring")||flag(part,"laserFiring"))){active_weapon_fire=true;break;}
        if(targets_player&&(active_weapon_fire||((phase=="attack"||phase=="defense")&&dist<=55.)||(dist<=120.&&number(*ai,"nextLaunchS",1e100)-time<=1.5)))return "ai-attack";
        const auto rendezvous=enemy.runtime.find("rendezvous");
        const bool evading=number(*ai,"evadeUntilS",-1.)>time;
        if(targets_player&&dist<=120.&&(evading||(rendezvous!=enemy.runtime.end()&&rendezvous->is_object()&&flag(*rendezvous,"active")&&flag(*rendezvous,"tacticalAI")&&number(*rendezvous,"commandThrottle")>.02)))return "ai-maneuver";
    }
    for(const auto& packet:projectiles){
        if(!is_kkv(packet))continue;
        const auto status=text(packet,"status");
        if(status=="disabled"||status=="spent"||status=="expired")continue;
        const std::string target=text(packet,"targetId",text(packet,"targetKey"));
        const std::string owner=text(packet,"ownerId",text(packet,"owner"));
        const auto guidance=text(packet,"guidancePhase"),propulsion=text(packet,"propulsionPhase");
        const auto plan=packet.find("interceptPlan");
        const bool planned_burn=plan!=packet.end()&&plan->is_object()&&number(*plan,"burnLeftMS")>1e-6&&propulsion!="coast";
        const bool direct_physics=status=="ejecting"||guidance=="ejecting"||guidance=="motor-clear"||
            flag(packet,"burning")||(flag(packet,"rcsBurning")&&propulsion!="coast")||
            propulsion=="turning"||propulsion=="intercept-burn"||
            guidance=="terminal"||guidance=="infrared"||planned_burn;
        if(direct_physics){
            if((target==hull->id||target==player_key)&&owner!=hull->id&&status!="ejecting"&&guidance!="ejecting"&&guidance!="motor-clear")return "incoming-kkv";
            return "kkv-physics";
        }
        if((target==hull->id||target==player_key)&&owner!=hull->id&&packet.contains("state")){
            if(flag(packet,"irLocked")||flag(packet,"seekerAcquired"))return "incoming-kkv";
            const auto st=state_from_json(packet.at("state"));
            const Vec2d rel{hull->state.x-st.x,hull->state.y-st.y},rv{hull->state.vx-st.vx,hull->state.vy-st.vy};
            const double dist=rel.length(),v2=rv.dot(rv),closing=-rel.dot(rv);
            const double tca=closing>0.&&v2>1e-12?closing/v2:std::numeric_limits<double>::infinity();
            if((dist<=15.&&closing>0.)||tca<=16.)return "incoming-kkv";
        }
    }
    if(!player_controls_locked()){
        const bool manual=std::abs(input_turn)+std::abs(input_axial)+std::abs(input_lateral)>0||engine_latched||pilot_override()||(executing&&!celestial_transfer_coasting(hull));
        if(manual)return "player-control";
        auto jets=hull->runtime.find("lastRcsJets");if(std::abs(hull->state.omega)>.01||jets!=hull->runtime.end()&&!jets->empty()&&mode!="manual")return "player-control";
    }
    if(auto* controlled=find_kkv(*this,controlled_kkv_id);controlled&&(flag(*controlled,"burning")||flag(*controlled,"rcsBurning")||text(*controlled,"status")=="ejecting"||(!player_controls_locked()&&!kkv_ai_enabled(*controlled))))return "kkv-physics";
    return "";
}
double Simulation::warp_limit() const{const auto reason=warp_limit_reason();return reason=="crash-orbit"?1.:reason.empty()?1e6:10.;}
void Simulation::advance_local_vacuum(double duration){
 if(!std::isfinite(duration)||duration<0||duration>60)throw std::invalid_argument("Invalid local simulation chunk");if(is_advancing)throw std::logic_error("Reentrant local simulation");
 struct Guard{Simulation& s;bool local;Guard(Simulation& v):s(v),local(flag(v.settings,"localVacuum")){s.controller_cache_.clear();s.is_advancing=true;s.settings["localVacuum"]=true;s.catalog->begin_tick_cache();s.controller_cache_enabled_=true;}~Guard(){s.controller_cache_enabled_=false;s.controller_cache_.clear();s.catalog->end_tick_cache();s.settings["localVacuum"]=local;s.is_advancing=false;}} guard(*this);
 ResourceThermalDefinitions thermal_definitions(*catalog);
 Json zero={{"flows",Json::object()},{"jets",Json::array()},{"powerW",0},{"fx",0},{"fy",0},{"torque",0}};
 while(duration>1e-10){double h=std::min(duration,.01);std::map<std::string,State> before;std::map<std::string,Vec2d> before_centers;for(auto& hull:ships){refresh_stats(hull);before[hull.id]=hull.state;before_centers[hull.id]=com(hull.stats);if(hull.crashed)continue;hull.state.x+=hull.state.vx*h;
  const double residual=vacuum_step_y(hull.state.y,hull.state.vy*h,hull.runtime);
  remember_vacuum_step(hull.runtime,residual);
  hull.state.theta=wrap_angle(hull.state.theta+hull.state.omega*h);hull.state.t+=h;update_resources(hull,h,zero,zero);hull.runtime["lastEngineJets"]=hull.runtime["lastRcsJets"]=Json::array();}
  time+=h;for(auto& hull:ships)for(auto& part:hull.parts){bool integrated=flag(part,"reactorIntegratedThisStep");part.erase("reactorIntegratedThisStep");if(!integrated&&!live(part)&&!flag(part,"cppDebrisSpawned")&&!flag(part,"reactorThermalTransferred")){const auto& def=catalog->definition(part);if(is_fission_reactor(def))advance_reactor_remnant(part,def,h);else if(is_rtg(def))advance_rtg_remnant(part,def,time-h,h);}}advance_debris(*this,h);rebase_contact_states(ships,before,before_centers);collisions(before,h);collide_debris(*this,before,h);for(auto& hull:ships)catalog->sync_armor_shells(hull.parts,true);emit_destroyed_debris_bulk(*this);split_disconnected();for(auto& hull:ships)refresh_stats(hull);duration-=h;
 }
}
void Simulation::tick(double real_dt){
    if(!std::isfinite(real_dt)||real_dt<=0)return;real_dt=std::min(real_dt,.25);if(paused){actual_warp=0;return;}
    const std::string reason=warp_limit_reason();const double limit=warp_limit();
    if(std::min(warp,limit)>10.)clear_player_controls();
    // Hard-drop requested warp only for genuine player emergencies (crash orbit
    // or imminent incoming KKV). Transient KKV ejections/midcourse burns clamp
    // effective_warp_ safely without permanently smashing the user's speed.
    if(warp>limit&&(reason=="crash-orbit"||reason=="incoming-kkv"))warp=limit;
    const double target=std::min(warp,limit);
    if(target<=1.||(target>=10.&&target>effective_warp_)||(target<effective_warp_&&target<=10.))effective_warp_=target;
    else{const double ease=1-std::exp(-real_dt/(target<effective_warp_?.18:.42));effective_warp_=std::min(limit,effective_warp_+(target-effective_warp_)*ease);}
    // Manual slow motion and normal speed finish this frame's admitted time.
    // Retain every adaptive substep; CPU load may lower rendering FPS, but a
    // wall-clock budget must not silently discard part of a selected <=1x tick.
    double before=time;advance_with_budget(real_dt*effective_warp_,target>1.);actual_warp=(time-before)/real_dt;
}
void Simulation::advance(double duration){
    advance_with_budget(duration,true);
}
void Simulation::advance_with_budget(double duration,bool enforce_realtime_budget){
    if(!std::isfinite(duration)||duration<0)throw std::invalid_argument("Invalid time advance");
    if(is_advancing)throw std::logic_error("Simulation advance is not reentrant");
    // A destroyed fleet can legitimately have more than256 independent hulls.
    // Retain caches for live body addresses and remove only departed bodies;
    // flushing the whole map repeatedly makes fragmentation quadratic in work.
    std::unordered_set<const Ship*> current_bodies;current_bodies.reserve(ships.size());
    for(const auto& hull:ships)current_bodies.insert(&hull);
    for(auto it=mass_cache_.begin();it!=mass_cache_.end();)if(!current_bodies.count(it->first))it=mass_cache_.erase(it);else ++it;
    for(auto it=stats_cache_.begin();it!=stats_cache_.end();)if(!current_bodies.count(it->first))it=stats_cache_.erase(it);else ++it;
    struct TickCacheGuard {Simulation& sim;explicit TickCacheGuard(Simulation& s):sim(s){sim.controller_cache_.clear();sim.is_advancing=true;sim.catalog->begin_tick_cache();sim.controller_cache_enabled_=true;}~TickCacheGuard(){sim.controller_cache_enabled_=false;sim.controller_cache_.clear();sim.catalog->end_tick_cache();sim.is_advancing=false;}} cache_guard(*this);
    auto now=[](){return std::chrono::steady_clock::now();};
    auto ms=[](auto a,auto b){return std::chrono::duration<double,std::milli>(b-a).count();};
    double scheduling=0,integration=0,systems=0,collision=0,separation=0,statistics=0;
    double rigid_contacts=0,fragment_contacts=0,armor_sync=0,destroyed_debris_emission=0;double ship_integration=0,remnant_integration=0,debris_integration=0;ContactPassStats rigid_counts,fragment_counts;
    auto accumulate_contacts=[](ContactPassStats& total,const ContactPassStats& pass){total.local_hull_builds+=pass.local_hull_builds;total.local_hull_reuses+=pass.local_hull_reuses;total.bounds_tests+=pass.bounds_tests;total.bounds_rejections+=pass.bounds_rejections;total.world_transforms+=pass.world_transforms;total.temporal_bounds_tests+=pass.temporal_bounds_tests;total.temporal_bounds_rejections+=pass.temporal_bounds_rejections;total.body_queries+=pass.body_queries;total.body_candidates+=pass.body_candidates;total.body_index_nodes+=pass.body_index_nodes;total.body_refits+=pass.body_refits;total.body_fallbacks+=pass.body_fallbacks;total.local_geometry_ms+=pass.local_geometry_ms;total.local_copy_ms+=pass.local_copy_ms;total.local_cleanup_ms+=pass.local_cleanup_ms;total.body_query_ms+=pass.body_query_ms;total.narrow_ms+=pass.narrow_ms;total.state_write_ms+=pass.state_write_ms;};
    ResourceThermalDefinitions thermal_definitions(*catalog);
    profile_integration_=settings.contains("combatBenchmark");integration_profile_={};
    double remaining=duration;physics_limited=false;auto started=now();size_t steps=0,completed_steps=0;
    while(remaining>1e-9&&steps++<200000){
        auto stage=now();
        // Keep the large coast quantum independent of a hard-coded Earth
        // radius.  Per-ship adaptive stepping below still bounds gravity and
        // SOI crossings, while hazards retain the fine collision quantum.
        bool active_hazards=!debris.empty()||!beams.empty();
        double kkv_window_cap=86400.;
        const auto* own_hull=player();
        for(const auto& p:projectiles){
            const auto status=text(p,"status");
            if(status=="spent"||status=="expired")continue;
            if(!is_kkv(p)){active_hazards=true;continue;}
            if(status=="disabled")continue;
            const auto guidance=text(p,"guidancePhase"),propulsion=text(p,"propulsionPhase");
            const auto plan=p.find("interceptPlan");
            const bool planned_burn=plan!=p.end()&&plan->is_object()&&number(*plan,"burnLeftMS")>1e-6&&propulsion!="coast";
            const bool kkv_phys=status=="ejecting"||guidance=="ejecting"||guidance=="motor-clear"||
                flag(p,"burning")||flag(p,"rcsBurning")||flag(p,"irLocked")||flag(p,"seekerAcquired")||
                propulsion=="turning"||propulsion=="intercept-burn"||
                guidance=="terminal"||guidance=="infrared"||planned_burn;
            if(kkv_phys){active_hazards=true;continue;}
            // Pure mid-course coasting KKV: allow high-warp inertial coast up to
            // the earliest replan or terminal/close-approach window boundary.
            if(plan!=p.end()&&plan->is_object()){
                const double replan=number(*plan,"replanAt",1e100)-time;
                if(replan>0.)kkv_window_cap=std::min(kkv_window_cap,std::max(1.,replan));
            }
            if(own_hull&&p.contains("state")){
                const auto st=state_from_json(p.at("state"));
                const Vec2d rel{own_hull->state.x-st.x,own_hull->state.y-st.y},rv{own_hull->state.vx-st.vx,own_hull->state.vy-st.vy};
                const double dist=rel.length(),v2=rv.dot(rv),closing=-rel.dot(rv);
                if(closing>0.&&v2>1e-12){
                    const double tca=closing/v2;
                    if(tca<=22.||dist<=20.)active_hazards=true;
                    else kkv_window_cap=std::min(kkv_window_cap,std::max(1.,(tca-22.)*.5));
                }
            }
        }
        const bool dynamic_hazards=active_hazards;
        const bool kepler_eligible=effective_warp_>10.&&!dynamic_hazards;
        bool far_coast=!dynamic_hazards;
        if(far_coast&&effective_warp_<=10.)for(const auto& hull:ships){if(hull.crashed)continue;if(std::abs(hull.state.omega)>.01){far_coast=false;break;}}
        double h=std::min(remaining,dynamic_hazards?.5:(kepler_eligible?std::min(86400.,kkv_window_cap):(far_coast?600.:20.)));
        // Keep active combat decisions on a bounded cadence so a large coast
        // quantum cannot jump over an attack-preparation or launch window.
        for(const auto& hull:ships){
            if(hull.crashed)continue;
            auto ai=hull.runtime.find("combatAI");
            if(ai!=hull.runtime.end()&&ai->is_object()&&flag(*ai,"active")){
                const auto phase=text(*ai,"phase");const auto target=text(*ai,"targetKey");
                if(phase=="attack"||phase=="positioning"||phase=="navigation"||target==player_id||target=="ship:"+player_id)h=std::min(h,20.);
            }else if(kepler_eligible&&own_hull&&hull.id!=own_hull->id&&hull.faction=="enemy"&&ai!=hull.runtime.end()&&ai->is_object()&&flag(*ai,"eligible")&&flag(*ai,"autonomous",true)){
                const double dist=std::hypot(hull.state.x-own_hull->state.x,hull.state.y-own_hull->state.y);
                if(dist<1500.){
                    const double rel_v=std::max(.5,std::hypot(hull.state.vx-own_hull->state.vx,hull.state.vy-own_hull->state.vy));
                    h=std::min(h,std::max(5.,std::max(0.,dist-350.)/rel_v*.25));
                }
            }
        }
        std::map<std::string,Json> prepared_guidance;std::map<const Ship*,ResourceDefinitionCertificate> resource_certificates;
        for(auto& p:projectiles)if(ballistic_round(p)||text(p,"id").rfind("r",0)==0){h=std::min(h,.05);break;}
        for(auto& s:ships)if(!s.crashed){
            if(steps==1||!stats_cache_.count(&s))refresh_stats(s);
            if(auto cached=stats_cache_.find(&s);cached!=stats_cache_.end())resource_certificates.try_emplace(&s,*this,s,cached->second.inputs,cached->second.epoch);
            ControlMassView scheduling_mass(*this,s,s.stats);
            auto certificate=resource_certificates.find(&s);
            const bool manual_pilot=s.id==player_id&&pilot_override();
            double cap=20;bool active=s.id==player_id&&(manual_pilot||!friendly_ai_proxy_enabled(s));
            double command=active?(engine_latched?throttle:0):number(s.runtime,"commandThrottle");
            bool moving=manual_pilot||command>0||(effective_warp_<=10.&&std::abs(s.state.omega)>.01)||active&&(input_turn!=0||input_axial!=0||input_lateral!=0);
            if(moving)cap=std::min(.08,.05/std::max(std::abs(s.state.omega),.01));
            auto nav=flight_navigation_control(*this,s,h);auto plan=s.runtime.find("maneuverPlan"),rendezvous=s.runtime.find("rendezvous");bool canonical=plan!=s.runtime.end()&&flag(*plan,"manual")||rendezvous!=s.runtime.end()&&flag(*rendezvous,"active");
            const Json* nav_view=&nav;if(!(s.id==player_id&&executing&&!canonical)){auto& prepared=prepared_guidance[s.id];prepared=std::move(nav);nav_view=&prepared;}if(flag(*nav_view,"active"))cap=std::min(cap,number(*nav_view,"maxStep",.08));if(s.runtime.contains("celestialTransfer")&&flag(s.runtime["celestialTransfer"],"active"))cap=std::min(cap,number(s.runtime["celestialTransfer"],"stepLimitS",600.));
            bool thermal_hazard=false;const bool check_heat=!flight_cheat(settings,s,"neverOverheat")&&!is_orbital_debris(s);
            if(!is_orbital_debris(s))for(size_t part_index=0;part_index<s.parts.size();++part_index){auto& p=s.parts[part_index];if(!live(p)&&!(flag(p,"cppArmorWreck")&&flag(p,"attached",true)&&number(p,"leakKgS")>0))continue;
                if(number(p,"leakKgS")>0||flag(p,"thermalRunaway")){cap=std::min(cap,.08);thermal_hazard=true;break;}
                if(check_heat){
                    const auto* prepared=certificate==resource_certificates.end()?nullptr:certificate->second.get(*this,s,part_index,p);
                    const auto& def=prepared?*prepared:catalog->definition(p);const auto& coeff=resource_definition(def);const auto& td=thermal_definitions.get(def);
                    double dmg=td.weapon?td.weapon_damage:coeff.damage_temperature;
                    if(coeff.category=="thermal"&&coeff.capacity_wh<=0&&!coeff.has_generator){const auto mat=text(p,"radiatorMaterialId");if(mat=="graphene-tube")dmg=1800;else if(mat=="nb-zr")dmg=1400;else if(mat=="graphite-copper")dmg=1100;}
                    if(number(p,"temperatureK",285)>=dmg*.98){cap=std::min(cap,.08);thermal_hazard=true;break;}
                }
            }
            const std::string ref=primary_body(s.state);const auto central=body(ref,s.state.t);const double atmosphere=require_celestial_body(ref).atmosphere_km;const double ship_radius_km=number(s.stats,"radius")/1000.;
            const double dist_center=std::hypot(s.state.x-central.x,s.state.y-central.y);const double altitude=dist_center-central.r-atmosphere;
            const bool near_surface=(irregular_celestial_shape(ref)?celestial_surface_gap(ref,s.state):altitude)<5+ship_radius_km;if(near_surface)cap=std::min(cap,.02);
            const bool transfer_active=s.runtime.contains("celestialTransfer")&&flag(s.runtime["celestialTransfer"],"active");
            const bool kepler_ship=kepler_eligible&&!moving&&!flag(*nav_view,"active")&&!transfer_active&&!thermal_hazard&&!near_surface;
            if(kepler_ship){
                // Exact Kepler coast (>10x) can step cleanly across large frame
                // durations while guarding child SOI entries, parent SOI exits,
                // low-periapsis approaches and upcoming committed maneuver nodes.
                const auto el=orbital_elements(s.state,ref);
                const bool bound=number(el,"e")<1.;
                const double apogee_r=bound?number(el,"ra",1e30):1e30;
                for(const auto& child_id:celestial_children(ref)){
                    const auto b=body(child_id,s.state.t);const double soi=irregular_celestial_shape(child_id)
                        ?std::max(celestial_soi_radius(child_id),b.r*celestial_shape_extent(child_id)+ship_radius_km)
                        :celestial_soi_radius(child_id);
                    const double child_r=std::hypot(b.x-central.x,b.y-central.y);
                    if(bound&&apogee_r<child_r-soi*1.2)continue;
                    const double gap=std::hypot(s.state.x-b.x,s.state.y-b.y)-soi;
                    const double speed=std::hypot(s.state.vx-b.vx,s.state.vy-b.vy);
                    if(gap>0&&speed>1e-9)h=std::min(h,std::max(.002,(gap+soi*.02)/speed*.25));
                }
                const double periapsis=number(el,"periapsisAltitudeKm",number(el,"rp")-central.r);
                const double relief=irregular_celestial_shape(ref)?central.r*(celestial_shape_extent(ref)-1.):0.;
                if(periapsis<=atmosphere+relief+std::max(10.,ship_radius_km*2.))h=std::min(h,safe_step(s.state,20.,.006));
                if(!require_celestial_body(ref).parent.empty()){
                    const double soi=celestial_soi_radius(ref);const double rel_v=std::hypot(s.state.vx-central.vx,s.state.vy-central.vy);
                    if(dist_center<soi&&rel_v>1e-9&&(number(el,"e")>=1.||number(el,"ra",1e30)>soi))h=std::min(h,std::max(1.,(soi-dist_center)/rel_v*.5));
                }
                if(plan!=s.runtime.end()&&plan->is_object()&&flag(*plan,"active")&&plan->contains("nodes")){
                    for(const auto& node:(*plan)["nodes"])if(text(node,"state")!="done"&&text(node,"state")!="missed"&&flag(node,"committed",false)){
                        const double lead=number(node,"time")-s.state.t;
                        if(lead>60.)h=std::min(h,std::max(1.,lead-60.));else if(lead>0.)h=std::min(h,20.);
                        break;
                    }
                }
            }else{
                const bool high_warp_coast=effective_warp_>=1000.&&!dynamic_hazards&&!moving&&!flag(*nav_view,"active")&&!transfer_active&&!thermal_hazard;
                h=std::min(h,safe_step(s.state,cap,high_warp_coast?.03:.006));
            }
            // Use the same ignition command as integrate_ship. Otherwise an
            // autonomous burn can overrun the limiting tank in its final step.
            if(flag(*nav_view,"active"))command=number(*nav_view,"throttle");
            Json computed_drive;const Json* drive_output=&zero_drive_output();if(command!=0){computed_drive=drive(s,command);drive_output=&computed_drive;}const auto& d=*drive_output;
            for(auto& f:d["flows"].items())if(f.value().get<double>()>0&&!flight_cheat(settings,s,"infiniteFuel"))h=std::min(h,liquid_of(s,f.key())/f.value().get<double>());
            double rate=number(s.runtime,"basePowerW")+number(s.runtime,"externalPowerW")+number(d,"powerW")-number(s.runtime,"generationW");
            if(rate>0&&number(s.stats,"energyWh")>1e-8&&!flight_cheat(settings,s,"infiniteElectricity"))h=std::min(h,std::max(effective_warp_>10.?1.:.05,number(s.stats,"energyWh")*3600/rate));
        }
        h=std::max(std::min(remaining,h),std::min(remaining,1e-7));auto next=now();scheduling+=ms(stage,next);stage=next;
        std::map<std::string,State> before;std::map<std::string,Vec2d> before_centers;for(auto& s:ships){before[s.id]=s.state;before_centers[s.id]=com(s.stats);}
        auto integration_stage=profile_integration_?now():std::chrono::steady_clock::time_point{};
        const size_t count=ships.size();
        // Only speculate on force-free orbital motion. Attitude, controls, resource
        // mutations and all cross-vessel reads stay on the original ordered path.
        constexpr size_t coast_batch=6;
        struct CoastInput {
            std::optional<State> orbit;
            std::vector<ResourcePartState> scalars;
        };
        std::vector<CoastInput> coast;
        if(count>=2*coast_batch && simulation_workers()>1){
            const bool kepler=effective_warp_>10.;
            coast.resize(count);
            const auto& guidance=prepared_guidance;
            // Cap transient storage even when a very large fleet breaks up.
            const size_t per_ship_limit=std::min<size_t>(256,8192/count);
            try{
                parallel_batches(count,coast_batch,[&](size_t first,size_t last){
                    for(size_t i=first;i<last;++i){
                        auto& ship=ships[i];
                        if(ship.crashed || number(ship.runtime,"commandThrottle")!=0)continue;
                        auto guide=guidance.find(ship.id);
                        if(guide!=guidance.end() && flag(guide->second,"active"))continue;
                        const State initial=ship.state;
                        coast[i].orbit=kepler ? conic_state_at(initial,initial.t+h,primary_body(initial)) : rk4(initial,h);
                        if(ship.parts.size()<=per_ship_limit){
                            auto& inputs=coast[i].scalars;
                            inputs.reserve(ship.parts.size());
                            for(auto& part:ship.parts)inputs.emplace_back(part);
                        }
                    }
                });
            }catch(...){
                // No writes to the world yet. Surface any real integration
                // error at the same vessel as the ordered reference path.
                coast.clear();
            }
        }
        for(size_t i=0;i<count;++i){
            auto& ship=ships[i];
            auto guide=prepared_guidance.find(ship.id);
            auto proof=resource_certificates.find(&ship);
            ResourceDefinitionBorrow borrowed(proof==resource_certificates.end()?nullptr:&proof->second);
            const State* prepared=nullptr;
            if(!coast.empty() && coast[i].orbit){
                const auto& initial=before.at(ship.id);
                const auto& current=ship.state;
                if(initial.x==current.x && initial.y==current.y && initial.vx==current.vx &&
                   initial.vy==current.vy && initial.t==current.t){
                    prepared=&*coast[i].orbit;
                    borrowed.scalars=&coast[i].scalars;
                }
            }
            integrate_ship(ship,h,guide==prepared_guidance.end()?nullptr:&guide->second,prepared);
            update_ship_frame(ship);
        }
        if(profile_integration_){next=now();ship_integration+=ms(integration_stage,next);integration_stage=next;}
        time+=h;for(auto& hull:ships)for(auto& part:hull.parts){bool integrated=flag(part,"reactorIntegratedThisStep");part.erase("reactorIntegratedThisStep");if(!integrated&&!live(part)&&!flag(part,"cppDebrisSpawned")&&!flag(part,"reactorThermalTransferred")){const auto& def=catalog->definition(part);if(is_fission_reactor(def))advance_reactor_remnant(part,def,h);else if(is_rtg(def))advance_rtg_remnant(part,def,time-h,h);}}
        if(profile_integration_){next=now();remnant_integration+=ms(integration_stage,next);integration_stage=next;}
        advance_debris(*this,h);
        if(profile_integration_){next=now();debris_integration+=ms(integration_stage,next);}
        next=now();integration+=ms(stage,next);stage=next;
        if(systems_step){
            // A public callback can replace/type/resize parts without changing
            // the array address. Never borrow the internal classified view
            // across it, including its own calls to public controllable().
            struct CallbackGuard {Simulation& sim;bool enabled;CallbackGuard(Simulation& s):sim(s),enabled(s.controller_cache_enabled_){sim.controller_cache_enabled_=false;sim.controller_cache_.clear();}~CallbackGuard(){sim.controller_cache_.clear();sim.controller_cache_enabled_=enabled;}} callback_guard(*this);
            systems_step(*this,h);
        }next=now();systems+=ms(stage,next);stage=next;
        auto contact_stage=stage;
        rebase_contact_states(ships,before,before_centers);collisions(before,h);if(profile_integration_){next=now();rigid_contacts+=ms(contact_stage,next);contact_stage=next;accumulate_contacts(rigid_counts,last_rigid_contact_pass_stats());}
        collide_debris(*this,before,h);if(profile_integration_){next=now();fragment_contacts+=ms(contact_stage,next);contact_stage=next;accumulate_contacts(fragment_counts,last_fragment_contact_pass_stats());}
        for(auto& hull:ships)catalog->sync_armor_shells(hull.parts,true);if(profile_integration_){next=now();armor_sync+=ms(contact_stage,next);contact_stage=next;}
        emit_destroyed_debris_bulk(*this);if(profile_integration_){next=now();destroyed_debris_emission+=ms(contact_stage,next);}
        next=now();collision+=ms(stage,next);stage=next;
        split_disconnected();next=now();separation+=ms(stage,next);stage=next;
        for(auto& s:ships)refresh_stats(s);next=now();statistics+=ms(stage,next);
        if(settings.contains("hullFragmentBenchmark"))capture_hull_fragment_benchmark_birth(*this);
        remaining-=h;++completed_steps;
        const double budget_ms=effective_warp_<=1.01?18.:14.5;
        if(enforce_realtime_budget&&flag(settings,"realtimeBudget",true)&&ms(started,now())>budget_ms&&remaining>1e-9){physics_limited=true;break;}
    }
    if(steps>=200000)physics_limited=true;
    settings["lastPerformanceMs"]={{"scheduling",scheduling},{"integration",integration},{"systems",systems},{"collision",collision},{"separation",separation},{"statistics",statistics},{"total",ms(started,now())}};
    if(profile_integration_){auto& performance=settings["lastPerformanceMs"];performance["catalogCache"]=catalog->normalization_profile();performance["integrationSteps"]=completed_steps;performance["integrationShips"]=ship_integration;performance["integrationRemnants"]=remnant_integration;performance["integrationDebris"]=debris_integration;performance["integrationControl"]=integration_profile_.control;performance["integrationOrbit"]=integration_profile_.orbit;performance["integrationResources"]=integration_profile_.resources;performance["integrationHazards"]=integration_profile_.hazards;performance["rigidContacts"]=rigid_contacts;performance["fragmentContacts"]=fragment_contacts;performance["armorSync"]=armor_sync;performance["destroyedDebrisEmission"]=destroyed_debris_emission;
        auto contact_json=[](const ContactPassStats& value){return Json{{"boundsTests",value.bounds_tests},{"boundsRejections",value.bounds_rejections},{"temporalTests",value.temporal_bounds_tests},{"temporalRejections",value.temporal_bounds_rejections},{"worldTransforms",value.world_transforms},{"localHullBuilds",value.local_hull_builds},{"localHullReuses",value.local_hull_reuses},{"bodyQueries",value.body_queries},{"bodyCandidates",value.body_candidates},{"bodyIndexNodes",value.body_index_nodes},{"bodyRefits",value.body_refits},{"bodyFallbacks",value.body_fallbacks},{"localGeometryMs",value.local_geometry_ms},{"localCopyMs",value.local_copy_ms},{"localCleanupMs",value.local_cleanup_ms},{"bodyQueryMs",value.body_query_ms},{"narrowMs",value.narrow_ms},{"stateWriteMs",value.state_write_ms}};};performance["rigidContactPass"]=contact_json(rigid_counts);performance["fragmentContactPass"]=contact_json(fragment_counts);
        performance["fragmentGeometryCache"]=fragment_geometry_cache_profile();performance["debrisVisualSources"]=debris_visual_profile();
    }
}
void Simulation::refresh_prediction(){prediction.clear();settings.erase("predictionImpact");auto* s=player();if(!s||s->crashed)return;auto path=orbit_path(s->state);prediction=std::move(path.points);if(path.impacted)settings["predictionImpact"]=state_to_json(path.impact);}
void Simulation::split_ship(std::string sid,std::string pid){
    auto* s=ship(sid);if(!s||s->crashed)throw std::invalid_argument("Ship unavailable");
    for(const auto& part:s->parts)if(text(part,"id")==pid){
        const auto kind=text(catalog->definition(part),"separationMode");
        if(kind=="axial"||kind=="radial"){separate_stage(*s,part,kind=="radial");return;}
        break;
    }
    if(pid==text(s->blueprint,"rootId"))throw std::invalid_argument("Cannot detach core");
    bool found=false;Json remain=Json::array(),detached=Json::array(),inactive=Json::array();auto before=s->stats;
    for(const auto& part:s->parts){if(text(part,"id")==pid&&live(part)){detached.push_back(part);found=true;}else {remain.push_back(part);if(!live(part)&&!flag(part,"cppArmorWreck"))inactive.push_back(part);}}
    if(!found)throw std::invalid_argument("Part unavailable");
    Json edges=Json::array();for(const auto& edge:s->connections)if(edge[0]!=pid&&edge[1]!=pid)edges.push_back(edge);
    auto groups=catalog->components(remain,edges);size_t keep_index=groups.size();
    for(size_t i=0;i<groups.size();++i)for(const auto& part:groups[i])if(text(part,"id")==text(s->blueprint,"rootId"))keep_index=i;
    if(keep_index==groups.size())throw std::invalid_argument("Current root is not connected to a live structure");
    groups.push_back(std::move(detached));distribute_armor_wrecks(s->parts,groups,keep_index);
    Json keep=std::move(groups[keep_index]);groups.erase(groups.begin()+keep_index);auto& loose=groups;
    State old=s->state;std::string origin=text(s->runtime,"origin","player"),name=s->name,faction=text(s->runtime,"orbitalDebrisOriginFaction",s->faction);
    // bodyId is persistent even if its original part has been destroyed. Keep
    // inactive history on its owner instead of dropping it while slicing groups.
    for(const auto& part:inactive)keep.push_back(part);
    s->runtime["separatedHull"]=true;controller_cache_.clear();s->parts=keep;s->blueprint["parts"]=keep;s->connections=catalog->connections(keep);s->connectivity_stamp.clear();refresh_stats(*s);
    std::vector<Ship> additions;for(const auto& group:loose){if(group.empty())continue;Json blueprint={{"name",name+" · 分离结构"},{"parts",group}};auto child=make_ship(blueprint,old,origin);child.parts=group;inherit_separated_command(*s,child);child.faction=faction;auto offset=rotate(com(child.stats)-com(before),old.theta);double length=std::max(.1,offset.length());child.state.x+=offset.x/1000;child.state.y+=offset.y/1000;child.state.vx+=(-old.omega*offset.y+offset.x/length*.5)/1000;child.state.vy+=(old.omega*offset.x+offset.y/length*.5)/1000;additions.push_back(std::move(child));}
    for(auto& child:additions)ships.push_back(std::move(child));refresh_orbital_roles();event("结构已分离");
}
namespace {
// A cut changes a member interval, not the part transform. Each island owns
// disjoint spans in the original coordinate system. Existing welds can join
// two islands through a parallel load path, but projected crossings cannot.
bool partition_structures(Simulation& sim,Ship& s){
    Json sections=Json::array();
    std::map<std::string,std::string> parents;
    std::unordered_set<std::string> loose;
    bool changed=false;
    Ship scraps;scraps.id=s.id;scraps.state=s.state;scraps.faction=s.faction;
    for(auto& part:s.parts){
        if(flag(part,"cppFusionSplitPending")){
            part.erase("cppFusionSplitPending");
            const auto& def=sim.catalog->definition(part);
            if(!live(part)||!def.contains("fusionVariant")){part.erase("cppFusionEjecta");continue;}
            changed=true;
            const auto parent=text(part,"id");
            if(auto chips=part.find("cppFusionEjecta");chips!=part.end()&&!chips->empty()){
                auto cells=std::move(*chips);
                part.erase("cppFusionEjecta");
                if(cells.is_string()){
                    auto cloud=part;
                    cloud.erase("cppSectionDamage");cloud.erase("cppFusionWear");
                    cloud["cppFusionChips"]=true;
                    cloud["destroyed"]=true;cloud["attached"]=false;
                    cloud["cppFusionModules"]=std::move(cells);
                    scraps.parts.push_back(std::move(cloud));
                }else{
                    // Only old saves carry cut polygons. Split their transient
                    // records using the same size limits as a saved section.
                    for(size_t i=0;i<cells.size();){
                        auto cloud=part;
                        cloud.erase("cppSectionDamage");
                        cloud["cppFusionChips"]=true;
                        cloud["destroyed"]=true;cloud["attached"]=false;
                        auto& rings=cloud["cppFusionRings"];
                        rings=Json::array();
                        size_t vertices=0;
                        while(i<cells.size()&&rings.size()<1536&&vertices+cells[i].size()<=6144){
                            vertices+=cells[i].size();
                            rings.push_back(std::move(cells[i++]));
                        }
                        if(rings.empty())throw std::invalid_argument("Invalid cut cell");
                        scraps.parts.push_back(std::move(cloud));
                    }
                }
            }
            part.erase("cppFusionEjecta");
            auto parts=partition_fusion(part,def);
            if(parts.empty()){
                part["attached"]=false;part["destroyed"]=true;part["cppDebrisSpawned"]=true;part["health"]=0.;
                continue;
            }
            part=std::move(parts.front());
            for(size_t i=1;i<parts.size();++i){
                auto& section=parts[i];
                const auto id="p-fusion-"+std::to_string(sim.next_id++);
                section["id"]=id;parents[id]=parent;
                // Isolated minor modules are salvage, not new ships with
                // independent sensors and thermal systems.
                const double min_share=section.contains("cppFusionModules")?.015:.001;
                if(number(sim.catalog->definition(section),"dryMassKg")<min_share*number(def,"fusionStockMassKg"))
                    loose.insert(id);
                sections.push_back(std::move(section));
            }
            continue;
        }
        if(!part.contains("cppTrussSplitPending"))continue;
        part.erase("cppTrussSplitPending");
        if(!live(part)||!is_truss(part)||!part.contains("cppTrussDamage"))continue;
        changed=true;
        const auto& d=sim.catalog->definition(part);
        const auto islands=truss_islands(part,number(d,"width"),number(d,"height"));
        if(islands.size()<2)continue;
        const auto parent=text(part,"id");
        const auto origin=text(part,"cppTrussOrigin",parent);
        Json source=part;
        for(size_t i=0;i<islands.size();++i){
            const auto& island=islands[i];
            Json piece=source;
            piece["cppTrussSpans"]=truss_spans_json(island);
            piece["cppTrussOrigin"]=origin;
            auto owns=[&](const Json& site){
                const double t=number(site,"at",-1.);
                for(const auto& span:island.spans)
                    if(number(site,"beam",-1.)==span.beam&&t>=span.from&&t<=span.to)return true;
                return false;
            };
            if(piece.contains("cppTrussWear")){
                Json wear=Json::array();
                for(const auto& site:piece["cppTrussWear"])if(owns(site))wear.push_back(site);
                piece["cppTrussWear"]=std::move(wear);
            }
            if(!i){part=std::move(piece);continue;}
            // Stable global serial also prevents reuse after a save/load.
            auto id="p-truss-"+std::to_string(sim.next_id++);
            piece["id"]=id;parents[id]=parent;
            if(island.spans.size()==1)loose.insert(id);
            piece.erase("cppImpactSites");
            piece.erase("cppTrussContact");
            sections.push_back(std::move(piece));
        }
    }
    if(!changed)return false;
    for(auto& piece:sections)s.parts.push_back(std::move(piece));
    const auto prior=s.connections;
    auto parent_of=[&](const std::string& id){auto f=parents.find(id);return f==parents.end()?id:f->second;};
    std::set<std::pair<std::string,std::string>> old;
    for(const auto& link:prior)old.insert(std::minmax(link[0].get<std::string>(),link[1].get<std::string>()));
    Json edges=Json::array();
    for(auto& link:sim.catalog->connections(s.parts)){
        const auto a=link[0].get<std::string>(),b=link[1].get<std::string>();
        if(!old.count(std::minmax(parent_of(a),parent_of(b))))continue;
        edges.push_back(link);loose.erase(a);loose.erase(b);
    }
    s.connections=std::move(edges);
    // A free rod is one physical remnant, not a selectable vessel or a
    // fresh shattering of the original truss. Keep it if the store is full.
    if(!loose.empty()||!scraps.parts.empty()){
        for(auto& piece:s.parts)if(loose.count(text(piece,"id"))){
            auto dead=piece;dead["destroyed"]=true;dead["attached"]=false;if(piece.contains("cppFusionRings")||piece.contains("cppFusionModules")){
                dead["cppFusionChips"]=true;
                dead.erase("cppImpactSites"); // Detached material inherits the local motion.
            }else dead["cppDetachedRod"]=true;
            scraps.parts.push_back(std::move(dead));
        }
        emit_destroyed_debris(sim,scraps,s.stats);
        for(const auto& piece:scraps.parts)if(!flag(piece,"cppDebrisSpawned"))loose.erase(text(piece,"id"));
        s.parts.erase(std::remove_if(s.parts.begin(),s.parts.end(),[&](const Json& p){return loose.count(text(p,"id"))!=0;}),s.parts.end());
    }
    s.connectivity_stamp.clear();
    return true;
}
}
void Simulation::split_disconnected(){
    std::vector<Ship> additions;
    for(auto& s:ships){if(s.crashed)continue;
        const bool structural_cut=partition_structures(*this,s);
        if(structural_cut){
            // refresh_stats already rebases the retained body's position and
            // tangential velocity when free rods leave. Never apply it twice.
            refresh_ship_stats(s);
            reuse_json_storage(s.blueprint["parts"],s.parts);
        }
        uint64_t stamp=1469598103934665603ULL;for(const auto& part:s.parts){for(unsigned char ch:text(part,"id")){stamp^=ch;stamp*=1099511628211ULL;}stamp^=live(part)?1:0;stamp*=1099511628211ULL;if(is_armor_frame(part))for(const char* field:{"frameNodes","frameTaperProfile","frameLegacyProfile","frameBeamM","frameDamage","armor"}){auto value=part.find(field);for(unsigned char ch:value==part.end()?std::string("null"):value->dump()){stamp^=ch;stamp*=1099511628211ULL;}}}stamp^=s.connections.size();auto signature=std::to_string(stamp);if(signature==s.connectivity_stamp)continue;s.connectivity_stamp=signature;
        auto groups=catalog->components(s.parts,s.connections);if(groups.empty()){s.crashed=true;continue;}
        size_t keep=0;for(size_t i=0;i<groups.size();++i)for(const auto& part:groups[i])if(text(part,"id")==text(s.blueprint,"rootId"))keep=i;
        if(groups.size()==1){bool rootAlive=false;for(const auto& part:groups[0])if(text(part,"id")==text(s.blueprint,"rootId"))rootAlive=true;if(!rootAlive)s.blueprint["rootId"]=groups[0][0]["id"];continue;}
        distribute_armor_wrecks(s.parts,groups,keep);
        for(size_t i=0;i<groups.size();++i)for(const auto& part:groups[i])if(text(part,"id")==s.id)keep=i;
        s.runtime["separatedHull"]=true;controller_cache_.clear();auto before=s.stats;State old=s.state;
        for(size_t i=0;i<groups.size();++i)if(i!=keep){
            Json blueprint=Json::object();
            reuse_json_storage(blueprint,s.blueprint,"parts");
            blueprint["parts"]=std::move(groups[i]);
            blueprint.erase("rootId");
            auto child=make_ship(blueprint,old,text(s.runtime,"origin","player"));
            child.parts=std::move(blueprint["parts"]);
            inherit_separated_command(s,child);
            child.faction=text(s.runtime,"orbitalDebrisOriginFaction",s.faction);
            if(structural_cut){
                // A new child starts with no previous stats. Carry the velocity
                // field of the rotating hull after contact, with no release kick.
                recenter(child.state,com(before),com(child.stats));
            }else{
                const auto offset=rotate(com(child.stats)-com(before),old.theta);
                const double drift=.5/std::max(.1,offset.length());
                child.state.x+=offset.x/1000;child.state.y+=offset.y/1000;
                child.state.vx+=(-old.omega*offset.y+drift*offset.x)/1000;
                child.state.vy+=(old.omega*offset.x+drift*offset.y)/1000;
            }
            additions.push_back(std::move(child));
        }
        Json retained=std::move(groups[keep]);bool rootAlive=false;for(const auto& part:retained)if(live(part)&&text(part,"id")==text(s.blueprint,"rootId"))rootAlive=true;if(!rootAlive)s.blueprint["rootId"]=retained[0]["id"];
        for(auto& part:s.parts)if(!live(part)&&!flag(part,"cppArmorWreck"))retained.push_back(std::move(part));
        s.parts=std::move(retained);reuse_json_storage(s.blueprint["parts"],s.parts);s.connections=catalog->connections(s.parts);refresh_stats(s);
    }
    for(auto& child:additions)ships.push_back(std::move(child));refresh_orbital_roles();
}
void Simulation::collisions(const std::map<std::string,State>& before,double h){resolve_rigid_body_contacts(*this,before,h);}
void Simulation::refit_player(const Json& input){
    if(is_advancing)throw std::logic_error("Refit requires an idle simulation");
    const auto* current=player();if(!current||current->crashed)throw std::invalid_argument("Cannot refit destroyed ship");
    validate_tree(input);Json draft=input;
    if(!draft.is_object()||!draft.contains("parts")||!draft["parts"].is_array())throw std::invalid_argument("Invalid refit blueprint");
    std::map<std::string,Json> oldParts;
    for(const auto& p:current->parts)if(live(p))oldParts[text(p,"id")]=p;
    // A partial editor update must not refill a known tank or battery by omission.
    for(auto& p:draft["parts"]){auto old=oldParts.find(text(p,"id"));if(old==oldParts.end()||text(old->second,"typeId")!=text(p,"typeId"))continue;
        // The editor deliberately displays a fresh, fully stocked design.
        // Applying that view to existing hardware is not a refuelling operation.
        // Keep actual stores by identity, then clamp only if capacity shrank.
        const auto& definition=catalog->definition(p);const auto& previous=old->second;
        if(text(p,"fuelId")==text(previous,"fuelId")&&definition.contains("capacityKg")&&previous.contains("fuelKg"))p["fuelKg"]=std::clamp(number(previous,"fuelKg"),0.,number(definition,"capacityKg"));
        if(definition.contains("capacityWh")&&previous.contains("chargeWh"))p["chargeWh"]=std::clamp(number(previous,"chargeWh"),0.,number(definition,"capacityWh"));
        if(definition.contains("gunId")&&previous.contains("ammo"))p["ammo"]=std::min(number(previous,"ammo"),number(definition,"capacityRounds"));
        if(definition.contains("weaponId")){
            const int count=int(number(p,"cellCount",1));const auto old_slots=previous.value("ammoSlots",Json::array());p["ammoSlots"]=Json::array();int loaded=0;
            for(int i=0;i<count;++i){bool present=size_t(i)<old_slots.size()?old_slots[size_t(i)].get<bool>():i<int(number(previous,"ammo"));p["ammoSlots"].push_back(present);loaded+=present?1:0;}p["ammo"]=loaded;
        }
    }
    auto bp=catalog->normalize_blueprint(draft);bp["parts"]=expand_panel_parts(*catalog,bp["parts"]);
    // A blueprint edit has no fuel-handling or waste-disposal operation. Do
    // not let removal/retyping silently delete a live reactor's saved heat.
    for(const auto& old:oldParts){const auto& part=old.second;const auto& def=catalog->definition(part);
        const bool rtg_source=is_rtg(def)&&rtg_source_fraction(part)>0;
        if(!rtg_source&&(!is_fission_reactor(def)||flag(part,"reactorThermalTransferred")||(reactor_inventory_energy(part)<=1e-6&&number(part,"temperatureK",285)<=300.)))continue;
        bool retained=false;for(const auto& p:bp["parts"])if(text(p,"id")==old.first&&text(p,"typeId")==text(part,"typeId")){retained=true;break;}
        if(!retained)throw std::invalid_argument(rtg_source?"Cannot remove or replace an RTG during orbital refit; its radioisotope heat source must remain in the world":"Cannot remove or replace a hot reactor during refit; its decay inventory must remain in the world");
    }
    std::set<std::string> reserved;
    for(const auto& other:ships)if(other.id!=current->id)for(const auto& p:other.parts)reserved.insert(text(p,"id"));
    for(const auto& d:debris)reserved.insert(text(d,"id"));
    for(const auto& p:current->parts)if(!live(p))reserved.insert(text(p,"id"));
    for(const auto& p:bp["parts"])if(reserved.count(text(p,"id")))throw std::invalid_argument("Refit part ID belongs to another body or debris");
    const Json oldMass=catalog->mass_properties(current->parts);const State originalState=current->state;
    Json ps=bp["parts"];
    for(auto& p:ps){p.erase("tankMaterialProtection");auto found=oldParts.find(text(p,"id"));
        if(found!=oldParts.end()&&text(found->second,"typeId")==text(p,"typeId")){
            const auto& old=found->second;
            if(flag(old,"separationSpent")){
                p["separationSpent"]=true;
                p["separationHalf"]=old.at("separationHalf");
            }
            preserve_thermal_runtime(p,old);
            // Refitting an unchanged reactor cannot erase irradiation history
            // or repair a latched scram by passing through the blueprint editor.
            for(const auto& field:old.items())if(field.key().rfind("reactor",0)==0||field.key().rfind("rtg",0)==0)p[field.key()]=field.value();
            for(auto key:{"health","temperatureK","leakKgS","leakAngle","pressureKPa","pressureLeakKPaS","crewDisabled","electronicsFailed","thermalRunaway","radiationDamage","breached","crewInjury","weaponAimBias","gunChargeJ","gunChemicalHeatJ","gunAimAngle","infraredAimAngle","shellDamageSites","cppFrameOpenings","cppImpactSites","cppSectionDamage","cppTrussDamage","cppTrussSpans","cppTrussWear","cppTrussContact","cppTrussOrigin","cppTrussSplitPending","cppFusionRings","cppFusionModules","cppFusionWear","cppFusionOrigin","cppFusionSplitPending","cppFusionEjecta","cppFusionInert","cppFusionDetached","cppFusionLostVessels","cppDamageSerial","cppLastImpactS","cppFlashRemainingKg","cppFlashInitialKg","cppFlashStartS","cppVaporKgS","lastDamageEnergyJ","lastDamageKind","lastArmorImpact","cppTankFluid","cppFluidTransferred","cppPanelThermal","frameDamage","frameTornLeft","frameTornRight","frameThermalAblationW","frameThermalAblatedJ"})if(old.contains(key))p[key]=old[key];
            const auto& def=catalog->definition(p);
            if(old.contains("tankMaterialProtection")&&text(old["tankMaterialProtection"],"materialId")==text(def,"tankProtectionMaterialId"))p["tankMaterialProtection"]=old["tankMaterialProtection"];
            if(text(def,"category")=="crew")p["crewAlive"]=int(std::floor(std::clamp(number(old,"crewAlive",number(old,"crewCount",number(def,"crewCapacity"))),0.,std::min(number(p,"crewCount",number(def,"crewCapacity")),number(def,"crewCapacity")))));
            if(flag(def,"retractable")&&number(old,"panelCount",1)==number(p,"panelCount",1)){
                const bool thermal=text(def,"category")=="thermal";const char* target=thermal?"radiatorDeployed":"solarDeployed";const char* deployment=thermal?"radiatorDeployment":"solarDeployment";
                if(flag(old,target,true)==flag(p,target,true)&&old.contains(deployment))p[deployment]=old[deployment];
            }
            if(def.contains("weaponId")&&number(old,"cellCount",1)==number(p,"cellCount",1)&&old.value("ammoSlots",Json::array())==p.value("ammoSlots",Json::array())&&old.contains("vlsLastLaunchS"))p["vlsLastLaunchS"]=old["vlsLastLaunchS"];
            if(p.contains("armor"))for(auto& layer:p["armor"])for(const auto& oldLayer:old.value("armor",Json::array()))
                if(text(layer,"id")==text(oldLayer,"id")&&text(layer,"materialId")==text(oldLayer,"materialId")&&number(layer,"thicknessMm")==number(oldLayer,"thicknessMm")&&number(layer,"gapMm")==number(oldLayer,"gapMm"))
                    for(auto key:{"integrity","damageSites"})if(oldLayer.contains(key))layer[key]=oldLayer[key];
        }
        p["destroyed"]=false;p["attached"]=true;initialize_part(*catalog,p);
    }
    update_panel_leaf_poses(ps);auto edges=catalog->connections(ps);auto groups=catalog->components(ps,edges);
    const auto root=text(bp,"rootId");size_t rootGroup=groups.size();
    for(size_t i=0;i<groups.size();++i)for(const auto& p:groups[i])if(text(p,"id")==root)rootGroup=i;
    if(rootGroup==groups.size())throw std::invalid_argument("Refit root is not attached to a live structure");
    bool identityConnected=false;for(const auto& p:groups[rootGroup])if(text(p,"id")==current->id)identityConnected=true;
    Json inactiveIdentity;for(const auto& p:current->parts)if(text(p,"id")==current->id&&!live(p))inactiveIdentity=p;
    if(!identityConnected&&inactiveIdentity.is_null())throw std::invalid_argument("The current body ID must remain connected to the refit root");
    Ship replacement=*current;replacement.parts=groups[rootGroup];
    // Refit edits contain live hardware only. Preserve the destroyed identity
    // and inactive reactor histories, including those still awaiting a slot in
    // the bounded debris store. Their thermal state cannot disappear in an edit.
    for(const auto& p:current->parts)if(!live(p)&&(text(p,"id")==current->id||flag(p,"cppArmorWreck")||is_fission_reactor(catalog->definition(p))))replacement.parts.push_back(p);
    normalize_panel_runtime_blueprint(*catalog,Json{{"parts",replacement.parts},{"rootId",root}});
    replacement.blueprint=bp;replacement.blueprint["parts"]=replacement.parts;replacement.name=text(bp,"name");replacement.connections=catalog->connections(replacement.parts);replacement.connectivity_stamp.clear();
    std::vector<Ship> additions;
    for(size_t i=0;i<groups.size();++i)if(i!=rootGroup){auto childBlueprint=bp;childBlueprint["parts"]=groups[i];childBlueprint.erase("rootId");auto child=make_ship(childBlueprint,originalState,text(current->runtime,"origin","player"));child.parts=groups[i];child.faction=current->faction;child.runtime=current->runtime;child.runtime["origin"]=text(current->runtime,"origin","player");child.hold_angle=current->hold_angle;child.target_id=current->target_id;additions.push_back(std::move(child));}
    auto positionRefit=[&](Ship& body){body.runtime.erase("cppThermalLoops");refresh_stats(body);auto offset=rotate(com(body.stats)-com(oldMass),originalState.theta);body.state=originalState;body.state.x+=offset.x/1000;body.state.y+=offset.y/1000;body.state.vx-=originalState.omega*offset.y/1000;body.state.vy+=originalState.omega*offset.x/1000;
        body.runtime["contactUntil"]=originalState.t+.15;body.runtime["lastEngineJets"]=Json::array();body.runtime["lastRcsJets"]=Json::array();body.runtime["lastThrustN"]=0;body.runtime["lastNetThrustN"]=0;body.runtime["lastMassFlowKgS"]=0;body.runtime["commandThrottle"]=0;
        if(body.runtime.contains("maneuverPlan")&&body.runtime["maneuverPlan"].is_object()){body.runtime["maneuverPlan"]["active"]=false;body.runtime["maneuverPlan"]["status"]="改装完成 · 请重新检查节点预算";}
        if(body.runtime.contains("rendezvous")&&body.runtime["rendezvous"].is_object()){body.runtime["rendezvous"]["active"]=false;body.runtime["rendezvous"]["reason"]="改装完成 · 请重新检查目标";}
        refresh_stats(body,false);
    };
    if(!additions.empty())replacement.runtime["separatedHull"]=true;
    positionRefit(replacement);for(auto& child:additions){child.runtime["separatedHull"]=true;positionRefit(child);}
    // Restart quantities retain their initial load fraction when only geometry changed.
    Json restart=bp;
    std::map<std::string,Json> initialParts;
    for(const auto& p:initial_blueprint_.value("parts",Json::array()))initialParts[text(p,"id")]=p;
    for(auto& p:restart["parts"]){auto old=oldParts.find(text(p,"id")),initial=initialParts.find(text(p,"id"));if(old==oldParts.end()||initial==initialParts.end()||text(p,"typeId")!=text(old->second,"typeId")||text(p,"typeId")!=text(initial->second,"typeId")||text(p,"fuelId")!=text(old->second,"fuelId")||text(p,"fuelId")!=text(initial->second,"fuelId"))continue;
        const auto currentDef=catalog->definition(p),oldDef=catalog->definition(old->second),initialDef=catalog->definition(initial->second);
        if(currentDef.contains("weaponId")&&number(p,"cellCount",1)==number(old->second,"cellCount",1)&&number(p,"cellCount",1)==number(initial->second,"cellCount",1)&&p.value("ammoSlots",Json::array())==old->second.value("ammoSlots",Json::array())){p["ammoSlots"]=initial->second.value("ammoSlots",Json::array());p["ammo"]=number(initial->second,"ammo");}
        for(auto resource:{std::pair<const char*,const char*>{"fuelKg","capacityKg"},{"chargeWh","capacityWh"},{"ammo","capacityRounds"}}){double capacity=number(currentDef,resource.second),oldCapacity=number(oldDef,resource.second),initialCapacity=number(initialDef,resource.second);if(capacity<=0||oldCapacity<=0||initialCapacity<=0||std::string(resource.first)=="ammo"&&!currentDef.contains("gunId"))continue;
            double expected=number(old->second,resource.first)*capacity/oldCapacity;
            if(std::abs(number(p,resource.first)-expected)<=std::max(1e-7,capacity*1e-9))p[resource.first]=std::clamp(number(initial->second,resource.first)*capacity/initialCapacity,0.0,capacity);
        }
    }
    for(auto& part:restart["parts"])part=design_part(part);
    restart["parts"]=collapse_panel_parts(*catalog,restart["parts"]);restart=catalog->normalize_blueprint(restart);
    // Commit only after all geometry, IDs, capacities and candidate bodies passed validation.
    auto index=size_t(current-ships.data());std::vector<Ship> next=ships;next[index]=std::move(replacement);for(auto& child:additions)next.push_back(std::move(child));
    ships=std::move(next);initial_blueprint_=std::move(restart);mass_cache_.clear();
    engine_latched=fire_latched=executing=false;input_turn=input_axial=input_lateral=0;actual_warp=0;
    pilot_attitude.clear();pilot_hold_angle=0;
    refresh_orbital_roles();refresh_prediction();event("在当前轨道应用改装");
}
void Simulation::switch_player(std::string id){
    controlled_kkv_id.clear();
    auto* destination=ship(id);if(!destination||destination->crashed||destination->faction!="friendly"||!controllable(*destination))throw std::invalid_argument("Cannot control selected ship");
    if(destination->id==player_id)return;
    // Selecting a vessel is independent of the player's explicit AI switch.
    // Release manual held commands without altering either autonomous pilot.
    pilot_attitude.clear();pilot_hold_angle=0;
    if(auto* previous=player())previous->runtime["brake"]=false;
    if(auto* previous=player();previous&&!friendly_ai_proxy_enabled(*previous)){navigation_manual_takeover(*this,"切换操控船体 · 手动机动已停止");previous->runtime["mode"]=mode;previous->runtime["commandThrottle"]=0;previous->runtime["turn"]=0;previous->runtime["rcsAxial"]=0;previous->runtime["rcsLateral"]=0;}
    player_id=destination->id;mode=text(destination->runtime,"mode","manual");engine_latched=fire_latched=false;executing=false;input_turn=input_axial=input_lateral=0;target_id=destination->target_id;
    auto plan=destination->runtime.find("maneuverPlan");nodes=plan!=destination->runtime.end()&&plan->is_object()?plan->value("nodes",Json::array()):Json::array();if(!friendly_ai_proxy_enabled(*destination))navigation_restore_plan(*this);else if(plan!=destination->runtime.end())executing=flag(*plan,"active")&&!nodes.empty();
    refresh_prediction();event("切换飞船："+destination->name);
}
void Simulation::fleet(){
    // New flights add only enemy and neutral traffic. The six selectable
    // designs and already-saved friendly vessels remain available unchanged.
    const uint32_t seed=random_u32();std::ostringstream hex;hex<<std::hex<<std::setw(8)<<std::setfill('0')<<seed;const std::string suffix=hex.str();
    const int designs[2][5]={{0,1,5,4,3},{2,1,5,4,3}};
    const char* factions[2][5]={{"friendly","neutral","enemy","neutral","friendly"},{"enemy","friendly","neutral","neutral","friendly"}};
    const char* classes[]={"training","light","medium","scout","tanker","heavy"};
    for(int body_index=0;body_index<2;++body_index){const std::string reference=body_index?"moon":"earth";
        for(int index=0;index<5;++index){if(std::string(factions[body_index][index])=="friendly")continue;int design_index=designs[body_index][index];const std::string tag=(body_index?"m":"e")+std::to_string(index+1),prefix="p-orbit-"+suffix+"-"+tag;
            Json blueprint=instantiate_default_vessel(catalog->presets.at(size_t(design_index)),prefix);blueprint["name"]=(body_index?"月球 · ":"地球 · ")+text(blueprint,"name")+" "+std::to_string(index+1);
            Ship s=make_ship(blueprint,circular_state(reference,400),"orbit-"+suffix+"-"+tag);s.faction=factions[body_index][index];bool placed=false;
            for(int attempt=0;attempt<80&&!placed;++attempt){auto b=body(reference,time);double peri=reference=="earth"?ATMOSPHERE_KM+160+random01()*1200:60+random01()*500,e=.015+random01()*(reference=="earth"?.34:.28),arg=random01()*2*PI,anomaly=random01()*2*PI,dir=random01()<.5?-1:1,a=(b.r+peri)/(1-e),p=a*(1-e*e),r=p/(1+e*std::cos(anomaly)),k=std::sqrt(b.mu/p);auto position=rotate({r*std::cos(anomaly),r*std::sin(anomaly)},arg),velocity=rotate({-dir*k*std::sin(anomaly),dir*k*(e+std::cos(anomaly))},arg);s.state.x=b.x+position.x;s.state.y=b.y+position.y;s.state.vx=b.vx+velocity.x;s.state.vy=b.vy+velocity.y;placed=true;for(const auto& other:ships)if(std::hypot(s.state.x-other.state.x,s.state.y-other.state.y)<25)placed=false;}
            if(!placed)throw std::runtime_error("No safe traffic orbit");s.state.theta=random01()*2*PI-PI;s.state.omega=0;s.state.t=time;s.hold_angle=s.state.theta;
            const bool military=design_index==1||design_index==2||design_index==5;
            s.runtime["combatAI"]={{"eligible",military},{"shipClass",classes[design_index]},{"modelId",text(blueprint,"defaultDesignId")},{"active",false},{"autonomous",true},{"phase",s.faction=="enemy"?"hostile":"neutral"},{"targetKey",""},{"nextLaunchS",0},{"nextDecisionS",time},{"contactSinceS",-1},{"launchedIds",Json::array()},{"locked",false}};
            refresh_stats(s);ships.push_back(std::move(s));
        }
    }
}
Json Simulation::save() const {auto p=player();if(!p)throw std::invalid_argument("No active flight");Json root=p->to_json();root["maneuverPlan"]=maneuver_export_plan(*this,*p);root["others"]=Json::array();for(auto& s:ships)if(s.id!=p->id){auto node=s.to_json();node["maneuverPlan"]=maneuver_export_plan(*this,s);root["others"].push_back(node);}root["debris"]=expanded_debris_records();Json missiles=Json::array(),rounds=Json::array();for(auto q:projectiles){if(q.contains("state")&&!q.contains("s"))q["s"]=q["state"];if(q.contains("targetId")&&!q.contains("targetKey"))q["targetKey"]=q["targetId"];if(text(q,"id").rfind("r",0)==0||q.contains("gunId"))rounds.push_back(q);else missiles.push_back(q);}Json enemies=Json::array();for(auto& s:ships)if(s.faction=="enemy")enemies.push_back(s.id);Json scene=scene_state();if(!scene.contains("presentation"))scene["presentation"]="ship";if(!scene.contains("view"))scene["view"]="ship";scene["warp"]=warp;scene["paused"]=paused;scene["engineLatched"]=engine_latched&&!friendly_ai_proxy_enabled(*p);if(!scene.contains("translationMode"))scene["translationMode"]=false;if(!scene.contains("shipZoom"))scene["shipZoom"]=1;if(!scene.contains("shipPan"))scene["shipPan"]={{"x",0},{"y",0}};if(!scene.contains("camera"))scene["camera"]={{"x",0},{"y",0},{"span",18000}};scene["cppMode"]=mode;scene["cppTarget"]=target_id;scene["cppExecuting"]=executing;scene["controlledKKV"]=controlled_kkv_id;Json out={{"format","orbital-flight-save"},{"version",1},{"gameVersion","0.65-cpp-4.7.2"},{"name",p->name},{"savedAt",utc_timestamp()},{"initialBlueprint",initial_blueprint_},{"world",root},{"weapons",{{"counter",next_id},{"randomState",rng_state},{"projectiles",missiles},{"rounds",rounds},{"events",events},{"enemyIds",enemies}}},{"scene",scene},{"cppSettings",settings},{"cppNodes",nodes},{"cppDifficulty",difficulty}};if(out.dump(2).size()>MAX_FLIGHT_SAVE_BYTES)throw std::invalid_argument("Save exceeds configured size limit");return out;}
void Simulation::restore(const Json& input){if(text(input,"format")!="orbital-flight-save"||number(input,"version")!=1)throw std::invalid_argument("Unsupported flight save");if(input.dump(2).size()>MAX_FLIGHT_SAVE_BYTES)throw std::invalid_argument("Save exceeds configured size limit");validate_tree(input);Simulation loaded(catalog);loaded.systems_step=systems_step;loaded.initial_blueprint_=catalog->normalize_blueprint(input.at("initialBlueprint"));loaded.set_scene_state(input.at("scene"));std::set<std::string> bodyIds,activeIds;size_t count=0,world_part_count=0;std::function<void(const Json&,int)> loadNode=[&](const Json& node,int depth){if(depth>60||++count>2048)throw std::invalid_argument("Too many world bodies");Ship s=Ship::from_json(node);bool old_integral=false;for(const auto& part:s.parts)if(!is_armor_frame(part)&&catalog->parts.contains(text(part,"typeId"))){auto cat=text(catalog->parts.at(text(part,"typeId")),"category");old_integral=old_integral||((cat=="tank"||cat=="crew")&&(tank_has_frame(part)||crew_has_frame(part)));}
        if(old_integral){Json design_validation=s.blueprint;design_validation["cppLegacyFrameLayoutPolicy"]="preserve-runtime";normalize_panel_runtime_blueprint(*catalog,design_validation);std::map<std::string,Vec2d> old_poses;for(const auto& part:s.parts)old_poses[text(part,"id")]={number(part,"x"),number(part,"y")};migrate_legacy_armor_frames(*catalog,s.parts);for(auto& design:s.blueprint["parts"]){auto prior=old_poses.find(text(design,"id"));if(prior==old_poses.end())continue;for(const auto& current:s.parts)if(text(current,"id")==text(design,"id")){design["x"]=number(design,"x")+number(current,"x")-prior->second.x;design["y"]=number(design,"y")+number(current,"y")-prior->second.y;break;}}s.blueprint["cppLegacyFrameLayoutPolicy"]="preserve-runtime";}
        s.blueprint=normalize_panel_runtime_blueprint(*catalog,s.blueprint);s.blueprint["parts"]=expand_panel_parts(*catalog,s.blueprint["parts"]);migrate_legacy_armor_frames(*catalog,s.parts);s.parts=expand_panel_parts(*catalog,s.parts);world_part_count+=s.parts.size();if(world_part_count>MAX_RUNTIME_PARTS)throw std::invalid_argument("Too many world part records");for(auto& p:s.parts)for(const auto& normalized:s.blueprint["parts"])if(text(p,"id")==text(normalized,"id")&&text(p,"typeId")!=text(normalized,"typeId")){p["typeId"]=normalized["typeId"];p.erase("size");p["health"]=std::min(number(p,"health",number(catalog->definition(p),"hp")),number(catalog->definition(p),"hp"));}if(s.parts.size()!=s.blueprint["parts"].size())throw std::invalid_argument("Incomplete part states");std::set<std::string> designIds;for(auto& p:s.blueprint["parts"])designIds.insert(text(p,"id"));if(!designIds.count(s.id)||!bodyIds.insert(s.id).second)throw std::invalid_argument("Invalid body ID");for(auto& p:s.parts){if(!designIds.count(text(p,"id")))throw std::invalid_argument("Part not in design");for(const auto& design:s.blueprint["parts"])if(text(design,"id")==text(p,"id")&&(is_panel_leaf(design)||is_panel_leaf(p))&&design.value("cppPanelLeaf",Json())!=p.value("cppPanelLeaf",Json()))throw std::invalid_argument("Panel leaf runtime topology differs from design");if(p.contains("cppFusionModules")||p.contains("cppFusionWear")||p.contains("cppFusionEjecta")||p.contains("cppFusionRings")||p.contains("cppFusionSplitPending"))validate_fusion_structure(p,catalog->parts.at(text(p,"typeId")));initialize_part(*catalog,p);validate_damage_visual_state(p);const auto& d=catalog->definition(p);for(auto k:{"temperatureK","health","chargeWh","fuelKg","leakKgS"})if(p.contains(k)&&(!p[k].is_number()||!std::isfinite(p[k].get<double>())||number(p,k)<0))throw std::invalid_argument("Invalid runtime quantity");if(number(p,"health")>number(d,"hp")+1e-6||number(p,"chargeWh")>number(d,"capacityWh")+1e-6||number(p,"fuelKg")>number(d,"capacityKg")+1e-6)throw std::invalid_argument("Runtime quantity exceeds capacity");if(live(p)&&!activeIds.insert(text(p,"id")).second)throw std::invalid_argument("Duplicate active part");}if(!s.connections.is_array()||s.connections.size()>MAX_RUNTIME_PARTS*16)throw std::invalid_argument("Invalid connections");for(auto& e:s.connections)if(!e.is_array()||e.size()!=2||!e[0].is_string()||!e[1].is_string()||!designIds.count(e[0].get<std::string>())||!designIds.count(e[1].get<std::string>()))throw std::invalid_argument("Invalid connection reference");s.connections=catalog->connections(s.parts);loaded.refresh_stats(s);if(loaded.ships.empty())loaded.player_id=s.id;loaded.ships.push_back(std::move(s));for(auto d:node.value("debris",Json::array())){if(!d.contains("s")){d["s"]={{"x",number(d,"x")},{"y",number(d,"y")},{"vx",number(d,"vx")},{"vy",number(d,"vy")},{"theta",number(d,"theta")},{"omega",number(d,"omega")},{"t",number(d,"t")}};}state_from_json(d["s"]);if(d.contains("fragmentSource")&&!d["fragmentSource"].is_object())throw std::invalid_argument("Saved fragment appearance must be complete");validate_damage_visual_state(d);loaded.debris.push_back(d);}if(loaded.debris.size()>MAX_DEBRIS_RECORDS)throw std::invalid_argument("Too many debris");for(auto& n:node.value("others",Json::array()))loadNode(n,depth+1);};loadNode(input.at("world"),0);loaded.adopt_loaded_debris_visual_sources();auto weapons=input.value("weapons",Json::object());auto missiles=weapons.value("projectiles",Json::array()),rounds=weapons.value("rounds",Json::array());if(!missiles.is_array()||missiles.size()>512||!rounds.is_array()||rounds.size()>2048)throw std::invalid_argument("Too many projectiles");std::set<std::string> projectileIds;for(auto list:{missiles,rounds})for(auto q:list){if(!projectileIds.insert(text(q,"id")).second)throw std::invalid_argument("Duplicate projectile ID");if(!q.contains("state"))q["state"]=q.at("s");state_from_json(q["state"]);validate_ciws_projectile(q);validate_kkv_state(q);if(!q.contains("targetId"))q["targetId"]=text(q,"targetKey");loaded.projectiles.push_back(q);}loaded.next_id=uint32_t(number(weapons,"counter",1));loaded.rng_state=uint32_t(number(weapons,"randomState",0x73a29b5d));loaded.events=weapons.value("events",Json::array());if(!loaded.events.is_array()||loaded.events.size()>160)throw std::invalid_argument("Invalid events");for(auto& e:weapons.value("enemyIds",Json::array()))if(e.is_string())if(auto s=loaded.ship(e.get<std::string>()))s->faction="enemy";loaded.time=loaded.player()->state.t;loaded.warp=number(loaded.scene_,"warp",1);if(!valid_time_warp(loaded.warp))throw std::invalid_argument("Invalid warp");loaded.effective_warp_=loaded.warp;loaded.paused=flag(loaded.scene_,"paused",true);loaded.engine_latched=flag(loaded.scene_,"engineLatched");loaded.mode=text(loaded.scene_,"cppMode",text(loaded.player()->runtime,"mode","manual"));loaded.throttle=number(loaded.player()->runtime,"throttle",1);loaded.target_id=text(loaded.scene_,"cppTarget",loaded.player()->target_id);loaded.executing=flag(loaded.scene_,"cppExecuting");if(loaded.warp>10.)loaded.clear_player_controls();loaded.settings=input.value("cppSettings",settings);loaded.nodes=input.value("cppNodes",Json::array());loaded.difficulty=text(input,"cppDifficulty","normal");loaded.controlled_kkv_id=text(loaded.scene_,"controlledKKV");if(auto* controlled=find_kkv(loaded,loaded.controlled_kkv_id);!controlled||!controllable_kkv(loaded,*controlled))loaded.controlled_kkv_id.clear();recognize_intact_saved_design(loaded,loaded.initial_blueprint_);loaded.refresh_orbital_roles();navigation_restore_plan(loaded);for(auto& ship:loaded.ships)ship.runtime["radar"]=sensor_state(loaded,ship.id);loaded.refresh_prediction();*this=std::move(loaded);}
}


