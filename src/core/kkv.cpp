#include "kkv.hpp"
#include "kkv_geometry.hpp"
#include "simulation.hpp"
#include "tracking.hpp"
#include "vls_storage.hpp"
#include <stdexcept>
namespace moonflight {
namespace {
bool size_ok(const std::string& s){return s=="small"||s=="basic"||s=="large";}
bool warhead_ok(const std::string& s){return s=="kinetic"||s=="he"||s=="fragment"||s=="nuclear";}
void require(bool ok,const char* text){if(!ok)throw std::invalid_argument(text);}
}
void sync_vls_hatches(const Catalog& c,Json& parts,double time_s){
    for(auto& part:parts){
        const auto base=c.parts.find(text(part,"typeId"));
        // Catalog definitions derive VLS identity exclusively from the base
        // type. Hatch synchronization does not validate unrelated materials;
        // blueprint/definition entry points retain that responsibility.
        if(base==c.parts.end()||!is_vls_definition(*base))continue;
        const auto& d=c.definition(part);Json fractions=Json::array();
        for(int module=0;module<vls_module_count(d,part);++module)fractions.push_back(vls_hatch_fraction(part,time_s,module));
        if(part.value("vlsHatchFractions",Json())!=fractions)part["vlsHatchFractions"]=std::move(fractions);
    }
}
bool is_vls_definition(const Json& d){const auto v=text(d,"vlsVariant");return v=="small"||v=="basic"||v=="large-side";}
std::string kkv_size_id(const Json& p){return text(p,"kkvSizeId",text(p,"weaponId",text(p,"kind","basic")));}
std::string kkv_warhead_id(const Json& p){return text(p,"kkvWarheadId","kinetic");}
bool is_kkv(const Json& p){return p.contains("kkvSizeId")&&size_ok(kkv_size_id(p));}
std::string kkv_payload_kind(const Json& p){if(!is_kkv(p))return text(p,"kind");const auto w=kkv_warhead_id(p);return w=="kinetic"?"basic":w;}
bool vls_allows_size(const Json& d,const std::string& s){const auto v=text(d,"vlsVariant");return size_ok(s)&&(v=="large-side"||(v=="small"&&s=="small")||(v=="basic"&&(s=="basic"||s=="large")));}
Json kkv_spec(const Catalog& c,const Json& p){
 const auto size=kkv_size_id(p),warhead=kkv_warhead_id(p);require(size_ok(size)&&warhead_ok(warhead),"Unknown KKV size or warhead");
 for(const auto& candidate:c.weapons.at("kkv"))if(text(candidate,"id")==size){Json result=candidate;const auto it=candidate.find("payloads");require(it!=candidate.end()&&it->contains(warhead),"Missing KKV payload profile");for(const auto& field:it->at(warhead).items())result[field.key()]=field.value();result["kkvSizeId"]=size;result["kkvWarheadId"]=warhead;result.erase("payloads");return result;}
 throw std::invalid_argument("Unknown KKV size: "+size);
}
void normalize_vls_loadout(const Catalog& c,Json& p,const Json& base){
 const auto size=text(p,"kkvSizeId",text(base,"weaponId","basic")),head=text(p,"kkvWarheadId",text(base,"kkvWarheadId","kinetic"));require(vls_allows_size(base,size),"KKV size does not fit this launch unit");require(warhead_ok(head),"Unsupported KKV warhead");p["kkvSizeId"]=size;p["kkvWarheadId"]=head;
 const double raw_count=number(p,"cellCount",1),raw_ammo=number(p,"ammo",raw_count);require(std::isfinite(raw_count)&&raw_count>=1&&raw_count<=vls_storage_capacity(base,p)&&raw_count==std::floor(raw_count),"Invalid VLS slot count for physical storage");int count=int(raw_count);require(std::isfinite(raw_ammo)&&raw_ammo>=0&&raw_ammo<=count&&raw_ammo==std::floor(raw_ammo),"Invalid VLS loaded quantity");
 if(!p.contains("ammoSlots")){p["ammoSlots"]=Json::array();for(int i=0;i<count;++i)p["ammoSlots"].push_back(i<int(raw_ammo));}
 require(p["ammoSlots"].is_array()&&p["ammoSlots"].size()==size_t(count),"VLS occupancy count differs from installed modules");int loaded=0;for(const auto& slot:p["ammoSlots"]){require(slot.is_boolean(),"Invalid VLS occupancy");loaded+=slot.get<bool>();}require(loaded==int(raw_ammo),"VLS occupancy and ammunition disagree");p["cellCount"]=count;p["ammo"]=loaded;(void)kkv_spec(c,p);
}
Vec2d vls_cell_center(const Json& d,int cell){const auto layout=vls_storage_layout(d,d);if(cell<0||cell>=int(layout.slot_centers.size()))throw std::invalid_argument("Invalid VLS slot index");return layout.slot_centers.at(cell);}
void configure_vls_definition(const Catalog& c,const Json& p,const Json& b,Json& d){
 const auto size=text(p,"kkvSizeId",text(b,"weaponId","basic"));require(vls_allows_size(b,size),"KKV size does not fit this launch unit");auto load=p;load["kkvSizeId"]=size;if(!load.contains("kkvWarheadId"))load["kkvWarheadId"]=text(b,"kkvWarheadId","kinetic");const auto w=kkv_spec(c,load);
 d["weaponId"]=size;d["kkvSizeId"]=size;d["kkvWarheadId"]=kkv_warhead_id(load);d["vlsModuleWidthM"]=number(b,"width");d["vlsModuleHeightM"]=number(b,"height");d["kkvLengthM"]=number(w,"width");d["kkvDiameterM"]=number(w,"height");d["kkvMassKg"]=number(w,"massKg");
 const auto layout=vls_storage_layout(d,p);const int count=int(layout.slot_centers.size()),modules=layout.internal?1:count;const double ammo=number(p,"ammo",count),hardware=number(b,"dryMassKg");require(std::isfinite(ammo)&&ammo>=0&&ammo<=count&&ammo==std::floor(ammo),"Invalid VLS ammunition");if(p.contains("ammoSlots"))require(p["ammoSlots"].is_array()&&p["ammoSlots"].size()==size_t(count),"VLS occupancy differs from installed slots");
 d["cellCount"]=count;d["capacityRounds"]=count;d["vlsStorageCapacity"]=layout.capacity;d["vlsInternalStorage"]=layout.internal;d["vlsModuleCount"]=modules;d["width"]=number(b,"width")*modules;d["height"]=number(b,"height");d["baseCostUSD"]=number(b,"baseCostUSD")*modules+ammo*number(w,"ammoCostUSD");
 double mass=hardware*modules,mx=0,my=0,inertia=0;
 for(int i=0;i<modules;++i){double x=(i-(modules-1)/2.)*number(b,"width");inertia+=hardware*((std::pow(number(b,"width"),2)+std::pow(number(b,"height"),2))/12+x*x);mx+=hardware*x;}
 int occupancy=0;for(int i=0;i<count;++i){if(p.contains("ammoSlots"))require(p["ammoSlots"].at(i).is_boolean(),"Invalid VLS occupancy");const bool loaded=p.contains("ammoSlots")?p["ammoSlots"].at(i).get<bool>():i<ammo;occupancy+=loaded;if(!loaded)continue;const double m=number(w,"massKg");const auto at=layout.slot_centers.at(i);mass+=m;mx+=m*at.x;my+=m*at.y;inertia+=m*((std::pow(number(w,"width"),2)+std::pow(number(w,"height"),2))/12+at.dot(at));}require(occupancy==int(ammo),"VLS occupancy and ammunition disagree");
 d["dryMassKg"]=mass;d["armorFirstMomentXKgM"]=mx;d["massCenterOffsetY"]=mass>0?my/mass:0.;d["dryInertiaKgM2"]=std::max(0.,inertia-my*my/std::max(mass,1e-12));d["launcherHardwareKg"]=hardware*modules;d["loadedKkvMassKg"]=ammo*number(w,"massKg");
}
Json* find_kkv(Simulation& s,const std::string& id){for(auto& p:s.projectiles)if(text(p,"id")==id&&is_kkv(p))return &p;return nullptr;}
const Json* find_kkv(const Simulation& s,const std::string& id){for(const auto& p:s.projectiles)if(text(p,"id")==id&&is_kkv(p))return &p;return nullptr;}
bool controllable_kkv(const Simulation& s,const Json& p){if(!is_kkv(p)||text(p,"status")=="spent"||text(p,"status")=="expired"||text(p,"status")=="disabled"||number(p,"health",100)<=0||flag(p,"guidanceFailed"))return false;const auto* owner=s.ship(text(p,"ownerId"));return text(p,"ownerFaction",owner?owner->faction:"")=="friendly";}
bool kkv_ai_enabled(const Json& p){return flag(p,"aiControlled",true);}
void set_kkv_ai(Simulation& s,const std::string& id,bool enabled){auto* p=find_kkv(s,id);require(p&&controllable_kkv(s,*p)&&flag(*p,"linkConnected"),"KKV command link is unavailable");p->erase("interceptPlan");(*p)["aiControlled"]=enabled;(*p)["commandThrottle"]=0.;(*p)["commandTurn"]=0.;(*p)["commandRcsX"]=0.;(*p)["commandRcsY"]=0.;(*p)["burning"]=false;(*p)["rcsBurning"]=false;}
void set_kkv_target(Simulation& s,const std::string& id,const std::string& key){
 auto* p=find_kkv(s,id);require(p&&controllable_kkv(s,*p)&&flag(*p,"linkConnected"),"KKV command link is unavailable");const auto canonical=canonical_target_key(key);
 if(!canonical.empty()){const auto contact=known_contact(s,canonical,text(*p,"ownerId"));require(!contact.is_null()&&!flag(contact,"passiveOnly")&&!flag(contact,"stale"),"KKV target requires a known contact");}
 (*p)["targetId"]=(*p)["targetKey"]=canonical;p->erase("targetMemory");p->erase("interceptPlan");(*p)["seekerAcquired"]=false;(*p)["irLocked"]=false;(*p)["aimPartId"]="";(*p)["aimPowerW"]=0.;(*p)["closestKm"]=1e12;(*p)["guidancePhase"]="awaiting-target";(*p)["burning"]=false;
}
void command_kkv(Simulation& s,const std::string& id,double throttle,double turn,Vec2d rcs){auto* p=find_kkv(s,id);require(p&&controllable_kkv(s,*p)&&!kkv_ai_enabled(*p)&&flag(*p,"linkConnected"),"Disable KKV AI and establish command link before manual control");for(double v:{throttle,turn,rcs.x,rcs.y})require(std::isfinite(v),"Nonfinite KKV command");(*p)["commandThrottle"]=std::clamp(throttle,0.,1.);(*p)["commandTurn"]=std::clamp(turn,-1.,1.);(*p)["commandRcsX"]=std::clamp(rcs.x,-1.,1.);(*p)["commandRcsY"]=std::clamp(rcs.y,-1.,1.);}
void validate_kkv_state(const Json& p){
 if(!p.contains("kkvSizeId"))return;require(size_ok(kkv_size_id(p))&&warhead_ok(kkv_warhead_id(p)),"Invalid KKV profile");
 for(const auto* k:{"aiControlled","burning","rcsBurning","manualEngineLatched"})if(p.contains(k))require(p[k].is_boolean(),"Invalid KKV flag");
 for(const auto* k:{"commandThrottle","commandTurn","commandRcsX","commandRcsY","remainingDvMS","massKg","dryMassKg","motorEnableAgeS","manualThrottleSetting","manualHoldAngle"})if(p.contains(k))require(p[k].is_number()&&std::isfinite(number(p,k)),"Invalid KKV quantity");
 for(const auto* k:{"commandThrottle","manualThrottleSetting"})if(p.contains(k))require(number(p,k)>=0&&number(p,k)<=1,"Invalid KKV throttle");
 for(const auto* k:{"commandTurn","commandRcsX","commandRcsY"})if(p.contains(k))require(std::abs(number(p,k))<=1,"Invalid KKV steering command");
 if(p.contains("manualAttitudeMode")){const auto m=text(p,"manualAttitudeMode");require(m=="manual"||m=="hold"||m=="prograde"||m=="retrograde"||m=="radial-out"||m=="radial-in"||m=="target"||m=="anti-target"||m=="target-normal","Invalid KKV attitude mode");}
 if(p.contains("interceptPlan")){
     const auto& plan=p.at("interceptPlan");require(plan.is_object(),"Invalid KKV engagement plan");
     for(const auto* key:{"heading","burnLeftMS","replanAt"})require(plan.contains(key)&&plan.at(key).is_number()&&std::isfinite(number(plan,key)),"Invalid KKV planned maneuver");
     require(number(plan,"burnLeftMS")>=0&&plan.at("terminal").is_boolean()&&plan.at("reachable").is_boolean(),"Invalid KKV planned maneuver flags");
 }
 require(number(p,"massKg")>=number(p,"dryMassKg")&&number(p,"dryMassKg")>0&&number(p,"remainingDvMS")>=0&&number(p,"motorEnableAgeS")>=0,"Invalid KKV propellant budget");
}
}
