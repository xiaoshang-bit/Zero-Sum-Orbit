#include "infrared_geometry.hpp"
#include "catalog.hpp"
#include "decals.hpp"
#include "celestial_system.hpp"
#include "part_limits.hpp"
#include "design_assessment_cache.hpp"
#include "ntr_geometry.hpp"
#include "fusion_geometry.hpp"
#include "fusion_structure.hpp"
#include "truss_geometry.hpp"
#include "chemical_engine_geometry.hpp"
#include "collision.hpp"
#include "tank_materials.hpp"
#include "crew_model.hpp"
#include "armor_frame.hpp"
#include "panels.hpp"
#include "default_fleet.hpp"
#include "rcs_spec.hpp"
#include "rcs_geometry.hpp"
#include "ciws_geometry.hpp"
#include "laser_geometry.hpp"
#include "radar_geometry.hpp"
#include "ciws_munition.hpp"
#include "kkv.hpp"
#include "vls_storage.hpp"
#include "topology_geometry.hpp"
#include <set>
#include <regex>
#include <limits>
#include <stdexcept>
#include <chrono>
#include <memory>
#include <atomic>
namespace moonflight {
namespace {
thread_local size_t connection_candidates = 0;
thread_local std::array<double,5> normalization_ms{};
thread_local size_t normalization_parts=0;
thread_local uint64_t definition_builds=0,definition_purges=0;
// Geometry caches borrow Catalog and definition addresses. Those addresses can
// be reused after a Catalog is destroyed, so every loaded definition set gets
// a process-wide generation instead of restarting a per-object counter.
std::atomic<uint64_t> catalog_epoch_sequence{0};
uint64_t fresh_catalog_epoch(){return catalog_epoch_sequence.fetch_add(1,std::memory_order_relaxed)+1;}
using ConnectionRings=std::vector<std::vector<Vec2d>>;
struct ConnectionBounds{double lo[2]={INFINITY,INFINITY},hi[2]={-INFINITY,-INFINITY};bool valid()const{return lo[0]<=hi[0]&&lo[1]<=hi[1];}};
struct ConnectionGeometry{std::shared_ptr<const ConnectionRings> attachment,collision;ConnectionBounds bounds;};
size_t geometry_bytes(const std::vector<ConnectionGeometry>& rows){size_t bytes=rows.capacity()*sizeof(ConnectionGeometry);for(const auto& row:rows)for(const auto* rings:{row.attachment.get(),row.collision.get()})if(rings){bytes+=sizeof(ConnectionRings)+32+rings->capacity()*sizeof(ConnectionRings::value_type);for(const auto& ring:*rings)bytes+=ring.capacity()*sizeof(Vec2d);}return bytes;}
struct TopologyGeometryContext;
thread_local TopologyGeometryContext* topology_geometry_context=nullptr;
struct TopologyGeometryContext{
    const Catalog* catalog;const Json* parts;TopologyGeometryContext* previous;std::vector<ConnectionGeometry> rows;uint64_t attachment_hits=0,attachment_builds=0,collision_hits=0,collision_builds=0;
    TopologyGeometryContext(const Catalog& c,const Json& ps,const Json* before,const std::vector<ConnectionGeometry>* old):catalog(&c),parts(&ps),previous(topology_geometry_context),rows(ps.size()){
        if(before&&old&&before->is_array()&&before->size()==ps.size()&&old->size()==ps.size())for(size_t i=0;i<ps.size();++i)if((*before)[i]==ps[i])rows[i]=(*old)[i];topology_geometry_context=this;
    }
    ~TopologyGeometryContext(){topology_geometry_context=previous;}
    ConnectionGeometry* row(const Catalog& c,const Json& p){if(catalog!=&c||!parts->is_array())return nullptr;const auto& array=parts->get_ref<const Json::array_t&>();const auto base=reinterpret_cast<uintptr_t>(array.data()),at=reinterpret_cast<uintptr_t>(&p);if(at<base||(at-base)%sizeof(Json))return nullptr;const auto index=(at-base)/sizeof(Json);return index<array.size()&&&array[index]==&p?&rows[index]:nullptr;}
};
struct ConnectionMemo {
    struct Groups{Json supplied,effective;std::vector<Json> value;size_t bytes=0;uint64_t used=0;};
    const Catalog* catalog=nullptr;uint64_t epoch=0,hits=0,misses=0,component_hits=0,component_misses=0,effective_hits=0,serial=0,runtime_bypasses=0,attachment_hits=0,attachment_builds=0,collision_hits=0,collision_builds=0;bool valid=false,sources_valid=false;size_t bytes=0,source_bytes=0,candidates=0,geometry_bytes=0;
    Json parts,result;std::array<Json,7> sources;
    std::vector<Groups> groups;
    std::vector<ConnectionGeometry> geometry;
};
thread_local ConnectionMemo connection_memo;
constexpr size_t connection_memo_budget=16*1024*1024;
thread_local int topology_memo_bypass=0;
struct StrictTopology{StrictTopology(){++topology_memo_bypass;}~StrictTopology(){--topology_memo_bypass;}};
bool design_topology(const Json& ps){
    if(!ps.is_array()||ps.size()>MAX_BLUEPRINT_PARTS)return false;
    // These are computed flight records, all stripped by pristine_design_blueprint.
    // Initial health or temperature fields alone do not disable a design cache.
    for(const auto& p:ps){if(flag(p,"cppFragment"))return false;for(const char* key:{"lastWasteHeatW","lastGeneratorPowerW","lastLaserPowerW","cppImpactSites","cppTrussDamage","cppTrussSpans","cppFusionRings","cppFusionModules","cppFusionInert","cppFusionDetached","cppSectionDamage","cppDamageSerial","cppLastCollisionS","cppDebrisSpawned"})if(p.contains(key))return false;}
    return true;
}
bool topology_memo_matches(const Catalog& c,const Json& ps){auto& memo=connection_memo;if(!memo.valid||memo.catalog!=&c||memo.epoch!=c.definition_epoch()||memo.parts!=ps)return false;const std::array<const Json*,7> sources={&c.parts,&c.materials,&c.fuels,&c.engines,&c.liquids,&c.weapons,&c.surface};for(size_t i=0;i<sources.size();++i)if(memo.sources[i]!=*sources[i])return false;return true;}
double sq(double x){return x*x;}
void require(bool b,const std::string& s){if(!b)throw std::invalid_argument(s);}
void range(const Json& j,const char* k,double lo,double hi,bool required=false){if(!j.contains(k)){require(!required,std::string("Missing ")+k);return;}require(j[k].is_number(),std::string("Invalid ")+k);double v=j[k].get<double>();require(std::isfinite(v)&&v>=lo&&v<=hi,std::string("Out of range: ")+k);}
Json indexed(const Json& a){Json o=Json::object();for(const auto& v:a){std::string id=text(v,"id");require(!id.empty()&&!o.contains(id),"Duplicate data ID: "+id);o[id]=v;}return o;}
const Json& lookup(const Json& o,const std::string& id){auto p=o.find(id);if(p==o.end())throw std::invalid_argument("Unknown ID: "+id);return *p;}
const Json& surface_option(const Json& surface,const char* group,const std::string& id){for(const auto& option:surface.at(group))if(text(option,"id")==id)return option;throw std::invalid_argument(std::string("Unknown ")+group+": "+id);}
std::string material_selection(const Json& part,const char* field,const char* fallback){auto it=part.find(field);require(it==part.end()||it->is_string(),std::string("Invalid ")+field);return text(part,field,fallback);}
double volume(double w,double h){double cap=std::min(h*.28,w*.45);return PI*sq(h/2)*(w-2*cap+4*cap/3);}
double surface_proxy(double w,double h){return PI*h*w;}
bool live(const Json& p){return !flag(p,"destroyed")&&flag(p,"attached",true);}
std::vector<Vec2d> hull(std::vector<Vec2d> p){std::sort(p.begin(),p.end(),[](Vec2d a,Vec2d b){return a.x<b.x||(a.x==b.x&&a.y<b.y);});if(p.size()<3)return p;auto cross=[](Vec2d a,Vec2d b,Vec2d c){return (b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x);};std::vector<Vec2d> o;for(auto a:p){while(o.size()>1&&cross(o[o.size()-2],o.back(),a)<=0)o.pop_back();o.push_back(a);}size_t lower=o.size();for(auto i=p.rbegin()+1;i!=p.rend();++i){while(o.size()>lower&&cross(o[o.size()-2],o.back(),*i)<=0)o.pop_back();o.push_back(*i);}o.pop_back();return o;}
std::vector<Vec2d> rect(double x0,double y0,double x1,double y1){return {{x0,y0},{x1,y0},{x1,y1},{x0,y1}};}
std::string definition_key(const Json& p) {
    std::string key=text(p,"typeId");
    for(const char* field:{"size","separationHalf","fuelId","engineId","kkvSizeId","kkvWarheadId","ammo","ammoSlots","cellCount","crewAlive","crewCount","panelCount","rcsDirectionCount","panelRootSign","plateMaterialId","radiatorMaterialId","solarMaterialId","panelFrameMaterialId","solarShape","tankGroupId","tankModel","tankShell","tankMaterial","tankFrame","crewFrame","tankFinish","crewFinish","thermalCircuit","radiatorDeployed","solarDeployed","radiatorDeployment","solarDeployment","frameVisualStyle","frameBraceProfile","frameTaperProfile","frameLegacyBraceMassKg","frameNodes","frameBeamM","frameMaterialId","frameDamage","frameLegacyMassKg","frameLegacyCostUSD","frameLegacyLayerMassKg","frameLegacyProfile","frameTornLeft","frameTornRight","cppFrameSection","cppPanelLeaf","cppTrussDamage","cppTrussSpans","cppFusionRings","cppFusionModules","cppFusionInert","cppFusionDetached","ciwsAmmoCapacity","gunAmmoType","ciwsMagazineResidueKg"}) {
        auto value=p.find(field);if(value!=p.end()){key+='|';key+=field;key+='=';key+=value->dump();}
    }
    if(p.contains("armor"))for(const auto& layer:p["armor"]){key+="|armor="+text(layer,"materialId")+":"+layer.value("thicknessMm",Json(0)).dump()+":"+layer.value("gapMm",Json(0)).dump();}
    return key;
}
const std::vector<std::string> definition_fields=[](){std::vector<std::string> fields={"typeId","size","separationHalf","fuelId","engineId","kkvSizeId","kkvWarheadId","ammo","ammoSlots","cellCount","crewAlive","crewCount","panelCount","rcsDirectionCount","panelRootSign","plateMaterialId","radiatorMaterialId","solarMaterialId","panelFrameMaterialId","solarShape","tankGroupId","tankModel","tankShell","tankMaterial","tankFrame","crewFrame","tankFinish","crewFinish","thermalCircuit","radiatorDeployed","solarDeployed","radiatorDeployment","solarDeployment","frameVisualStyle","frameBraceProfile","frameTaperProfile","frameLegacyBraceMassKg","frameNodes","frameBeamM","frameMaterialId","frameDamage","frameLegacyMassKg","frameLegacyCostUSD","frameLegacyLayerMassKg","frameLegacyProfile","frameTornLeft","frameTornRight","cppFrameSection","cppPanelLeaf","cppTrussDamage","cppTrussSpans","cppFusionRings","cppFusionModules","cppFusionInert","cppFusionDetached","ciwsAmmoCapacity","gunAmmoType","ciwsMagazineResidueKg"};std::sort(fields.begin(),fields.end());return fields;}();
Json definition_armor(const Json& p){Json result=Json::array();auto it=p.find("armor");if(it!=p.end())for(const auto& layer:*it)result.push_back(Json::array({text(layer,"materialId"),layer.value("thicknessMm",Json(0)),layer.value("gapMm",Json(0))}));return result;}
bool definition_armor_matches(const Json& saved,const Json& part){
    const auto armor=part.find("armor");if(armor==part.end())return saved.empty();
    size_t index=0;static const Json zero=0;
    for(const auto& layer:*armor){
        if(index>=saved.size())return false;const auto& row=saved[index++];
        const auto thickness=layer.find("thicknessMm"),gap=layer.find("gapMm");
        if(row[0]!=text(layer,"materialId")||row[1]!=(thickness==layer.end()?zero:*thickness)||row[2]!=(gap==layer.end()?zero:*gap))return false;
    }
    return index==saved.size();
}

}
void Catalog::load(std::string d){if(!d.empty()&&d.back()!='/'&&d.back()!='\\')d+='/';Json docs=Json::object();for(auto f:{"parts_52.json","materials_all_with_legacy.json","propulsion.json","blueprints_6.json","locales_zh_en_ru.json","weapons_sensors_ai.json","surface_and_developer.json"})docs[f]=read_json_file(d+f);load_celestial_catalog_file(d+"celestial_bodies.json");load_documents(docs);}
void Catalog::load_documents(const Json& docs){definition_epoch_=fresh_catalog_epoch();readonly_definitions_.clear();tick_definitions_.clear();persistent_definitions_.clear();definition_cache_.clear();polygon_cache_.clear();parts=indexed(docs.at("parts_52.json"));materials=indexed(docs.at("materials_all_with_legacy.json"));auto p=docs.at("propulsion.json");fuels=indexed(p.at("fuels"));engines=indexed(p.at("engines"));liquids=indexed(p.at("liquids"));presets=docs.at("blueprints_6.json");locales=docs.at("locales_zh_en_ru.json");weapons=docs.at("weapons_sensors_ai.json");surface=docs.at("surface_and_developer.json");require(parts.size()==111&&materials.size()==99&&presets.size()==6,"Incomplete source data");parts["armor-frame"]={{"id","armor-frame"},{"name","装甲框架"},{"category","structure"},{"width",2.5},{"height",1.04},{"dryMassKg",5},{"hp",600},{"armorAllowed",true},{"noGenericFragmentation",true},{"description","独立中空装甲框架；基础端点贴合圆柱舱体后，可向两端挤出、调整直径并添加多层装甲。"}};presets=prepare_default_blueprints(*this,presets);}
void Catalog::begin_tick_cache() const {readonly_definitions_.clear();tick_definitions_.clear();if(definition_cache_.size()>32768){++definition_purges;definition_epoch_=fresh_catalog_epoch();definition_cache_.clear();persistent_definitions_.clear();polygon_cache_.clear();}if(persistent_definitions_.size()>8192)persistent_definitions_.clear();tick_cache_enabled_=true;}
void Catalog::end_tick_cache() const {tick_cache_enabled_=false;tick_definitions_.clear();readonly_definitions_.clear();}
void Catalog::prime_readonly_definitions(const Json& parts) const {if(!tick_cache_enabled_)throw std::logic_error("Read-only definitions require an active cache scope");for(const auto& part:parts)if(live(part))readonly_definitions_[&part]=&definition(part);}
ReadonlyDefinitionPin::ReadonlyDefinitionPin(const Catalog& catalog,const Json& part){
    if(!catalog.tick_cache_enabled_)return;
    const auto prior=catalog.readonly_definitions_.find(&part);
    if(prior!=catalog.readonly_definitions_.end()){
        previous_=prior->second;catalog.readonly_definitions_.erase(prior);
    }
    try{
        const auto& definition=catalog.definition(part);
        catalog.readonly_definitions_.emplace(&part,&definition);
        catalog_=&catalog;part_=&part;epoch_=catalog.definition_epoch();
    }catch(...){
        if(previous_)catalog.readonly_definitions_.emplace(&part,previous_);
        throw;
    }
}
ReadonlyDefinitionPin::~ReadonlyDefinitionPin(){
    if(!catalog_||!catalog_->tick_cache_enabled_||epoch_!=catalog_->definition_epoch())return;
    if(previous_)catalog_->readonly_definitions_[part_]=previous_;
    else catalog_->readonly_definitions_.erase(part_);
}
const Json& Catalog::definition(const Json& p) const {
    if(tick_cache_enabled_&&!readonly_definitions_.empty()){auto frozen=readonly_definitions_.find(&p);if(frozen!=readonly_definitions_.end())return *frozen->second;}
    const bool fast_eligible=tick_cache_enabled_&&!p.contains("separationHalf")&&!is_armor_frame(p)&&!p.contains("kkvSizeId")&&!p.contains("ciwsAmmoCapacity")&&!p.contains("gunAmmoType")&&
                             !p.contains("cppTrussDamage")&&!p.contains("cppTrussSpans")&&!p.contains("cppFusionRings")&&!p.contains("cppFusionModules");
    double raw_width=-1,raw_height=-1,ammo=-1,crew=-1,crew_count=-1,solar=-1,radiator=-1;
    if(fast_eligible){static const Json no_size=Json::object();const auto size_it=p.find("size");const auto& size=size_it==p.end()?no_size:*size_it;raw_width=number(size,"width",-1);raw_height=number(size,"height",-1);ammo=number(p,"ammo",-1);crew=number(p,"crewAlive",-1);crew_count=number(p,"crewCount",-1);solar=number(p,"solarDeployment",-1);radiator=number(p,"radiatorDeployment",-1);}
    if(fast_eligible){auto entry=tick_definitions_.find(&p);if(entry!=tick_definitions_.end()){const auto& hit=entry->second;auto id=p.find("id");if(id!=p.end()&&id->is_string()&&id->get_ref<const std::string&>()==hit.id&&text(p,"typeId")==hit.type&&raw_width==hit.width&&raw_height==hit.height&&ammo==hit.ammo&&crew==hit.crew&&crew_count==hit.crew_count&&solar==hit.solar&&radiator==hit.radiator&&tank_material_id(p,"")==hit.tank_material&&tank_has_frame(p)==hit.tank_frame&&text(p,"radiatorMaterialId","al-white")==hit.radiator_material&&text(p,"solarMaterialId","reference-cell")==hit.solar_material&&text(p,"panelFrameMaterialId","aluminum")==hit.panel_frame_material&&crew_has_frame(p)==hit.crew_frame&&panel_root_sign(p)==hit.panel_root&&rcs_direction_count(p)==hit.rcs_count&&
            (!hit.value->contains("sphereVariant")||text(p,"fuelId")==text(*hit.value,"fuelId")))return *hit.value;}}
    // Across frames, compare actual static fields before reusing a definition. This
    // avoids serializing unchanged geometry while still noticing direct editor edits.
    if(tick_cache_enabled_){auto entry=persistent_definitions_.find(&p);if(entry!=persistent_definitions_.end()){const auto& saved=entry->second;bool same=saved.fields.size()==definition_fields.size();static const Json absent;
        // Both the source map and the selected field names are ordered. One
        // merge walk checks missing fields and direct edits exactly, avoiding
        // 55 independent map searches for each dynamic weapon definition.
        if(const auto* object=p.get_ptr<const Json::object_t*>()){
            auto field=object->begin();for(size_t i=0;same&&i<definition_fields.size();++i){const auto& name=definition_fields[i];while(field!=object->end()&&field->first<name)++field;same=saved.fields[i]==(field!=object->end()&&field->first==name?field->second:absent);}
        }else same=false;if(same&&definition_armor_matches(saved.armor,p)){if(fast_eligible)tick_definitions_[&p]={text(p,"id"),ammo,crew,crew_count,solar,radiator,saved.value,text(p,"typeId"),raw_width,raw_height,tank_material_id(p,""),tank_has_frame(p),text(p,"radiatorMaterialId","al-white"),text(p,"solarMaterialId","reference-cell"),text(p,"panelFrameMaterialId","aluminum"),crew_has_frame(p),panel_root_sign(p),rcs_direction_count(p)};return *saved.value;}}}
    auto remember=[&](const Json& value){if(tick_cache_enabled_){PersistentDefinition saved;saved.fields.reserve(definition_fields.size());for(const auto& field:definition_fields){auto it=p.find(field);saved.fields.push_back(it==p.end()?Json():*it);}saved.armor=definition_armor(p);saved.value=&value;persistent_definitions_[&p]=std::move(saved);if(fast_eligible)tick_definitions_[&p]={text(p,"id"),ammo,crew,crew_count,solar,radiator,&value,text(p,"typeId"),raw_width,raw_height,tank_material_id(p,""),tank_has_frame(p),text(p,"radiatorMaterialId","al-white"),text(p,"solarMaterialId","reference-cell"),text(p,"panelFrameMaterialId","aluminum"),crew_has_frame(p),panel_root_sign(p),rcs_direction_count(p)};}};
    const auto cache_key=definition_key(p);auto cached=definition_cache_.find(cache_key);if(cached!=definition_cache_.end()){remember(cached->second);return cached->second;}
    ++definition_builds;const Json& b=lookup(parts,text(p,"typeId"));Json d=b;std::string cat=text(b,"category");double w=number(b,"width"),h=number(b,"height");
    if(p.contains("size")&&p["size"].is_object()&&!b.contains("sphereVariant")&&!b.contains("fusionVariant")){w=number(p["size"],"width",w);h=number(p["size"],"height",h);}if(flag(b,"fixedLength"))w=number(b,"width");
    if(b.contains("separationMode")&&p.contains("separationHalf")){
        // Each mating plate stays with its own section. Area scaling below
        // provides half the original mass and the matching rectangular inertia.
        if(text(b,"separationMode")=="radial")h*=.5;else w*=.5;
        d["hp"]=number(b,"hp")*.5;
        if(b.contains("baseCostUSD"))d["baseCostUSD"]=number(b,"baseCostUSD")*.5;
    }
    bool panel=number(b,"peakPowerW")>0||cat=="thermal";double scale=w*h/(number(b,"width")*number(b,"height"));
    d["width"]=w;d["height"]=h;d["shape"]="rectangle";d["areaScale"]=scale;d["dryMassKg"]=number(b,"dryMassKg")*scale;
    if(b.contains("fusionVariant")&&!flag(p,"cppFragment")){
        // The same projected mass distribution is used before the first
        // impact and after every split. The profile has open frame bays.
        d["fusionStockMassKg"]=d.at("dryMassKg");
        const auto body=fusion_structure_mass(p,d);
        if(p.contains("cppFusionModules")||p.contains("cppFusionRings"))d["dryMassKg"]=body.mass;
        d["dryInertiaKgM2"]=body.inertia;
        d["armorFirstMomentXKgM"]=body.moment_x;
        d["armorFirstMomentYKgM"]=body.moment_y;
        d["massCenterOffsetY"]=body.mass>0.?body.moment_y/body.mass:0.;
    }
    if(b.contains("trussVariant")&&!flag(p,"cppFragment")){
        const auto& steel=lookup(materials,"M-06");
        d["trussStockMassKg"]=number(d,"dryMassKg");
        d["trussDensity"]=number(steel,"densityKgM3",7900.);
        d["trussYieldMPa"]=number(steel,"yieldMPa",205.);
        d["trussTensileMPa"]=number(steel,"tensileMPa",515.);
        d["trussFailureStrain"]=number(steel,"gameFailureStrain",.02);
        const auto beam_mass=truss_mass(p,w,h,number(d,"dryMassKg"));
        d["dryInertiaKgM2"]=beam_mass.inertia;
        // The mass integrator subtracts firstMoment^2/m from the inertia
        // about the part origin. The wider end of a reducer is heavier.
        if((p.contains("cppTrussDamage")||p.contains("cppTrussSpans"))&&beam_mass.mass>0.){
            d["dryMassKg"]=beam_mass.mass;
            d["armorFirstMomentXKgM"]=beam_mass.moment_x;
            d["armorFirstMomentYKgM"]=beam_mass.moment_y;
            d["massCenterOffsetY"]=beam_mass.moment_y/beam_mass.mass;
        }else if(truss_kind(p)==TrussKind::Adapter)d["armorFirstMomentXKgM"]=beam_mass.moment_x;
    }
    for(auto k:{"capacityKg","capacityWh","peakPowerW"})if(b.contains(k))d[k]=number(b,k)*scale;
    if(b.contains("sphereVariant")){
        const auto fuel=text(p,"fuelId",text(b,"defaultFuelId"));
        require(can_store_liquid(b,fuel),"球形储罐只能分开储存氘或氦-3");
        const double volume_m3=PI*w*w*w/6;
        d["shape"]="circle";d["tankVolumeM3"]=volume_m3;d["fuelId"]=fuel;
        d["capacityKg"]=volume_m3*.90*number(lookup(liquids,fuel),"densityKgM3");
        d["dryMassKg"]=number(b,"dryMassKg");
    }
    else if(cat=="tank"&&text(p,"tankModel")=="capsule"){double v=volume(w,h),base=volume(number(b,"width"),number(b,"height"));double density=liquids.contains(text(p,"fuelId"))?number(liquids[text(p,"fuelId")],"densityKgM3"):1142;d["shape"]="capsule";d["armorSideOnly"]=true;d["tankVolumeM3"]=v;d["capacityKg"]=v*.98*density;d["dryMassKg"]=number(b,"dryMassKg")*surface_proxy(w,h)/surface_proxy(number(b,"width"),number(b,"height"));d["volumeScale"]=v/base;}
    if(cat=="crew"){
        const auto space=crew_habitation(b,w,h);d["shape"]="capsule";d["armorSideOnly"]=true;d["resizable"]=true;d["freeSize"]=true;
        d["crewVolumeM3"]=space.pressurized_volume_m3;d["crewGrossVolumeM3"]=space.gross_volume_m3;
        d["crewUsableVolumeM3"]=space.usable_volume_m3;d["crewEquipmentVolumeM3"]=space.equipment_volume_m3;
        d["crewVolumePerPersonM3"]=space.volume_per_person_m3;d["crewInternalLengthM"]=space.internal_length_m;d["crewInternalDiameterM"]=space.internal_diameter_m;
        d["crewAdultAccess"]=space.adult_access;d["crewCapacity"]=space.capacity;d["dryMassKg"]=crew_dry_mass_kg(b,w,h);
    }
    if(number(b,"plateDepthM")>0){auto m=lookup(materials,text(p,"plateMaterialId","M-14"));d["width"]=h;d["height"]=w;std::swap(w,h);d["dryMassKg"]=w*h*number(b,"plateDepthM")*number(m,"densityKgM3");d["plateMaterialFamily"]=text(m,"family");}
    if(panel){int count=int(number(p,"panelCount",1));double area=w*h*count,baseArea=number(b,"width")*number(b,"height");double f=count==1?1:number(p,cat=="thermal"?"radiatorDeployment":"solarDeployment",1);f=std::clamp(f,0.0,1.0);double pitch=count==1?h:std::min(.12,std::max(.003,h*.06))+(h-std::min(.12,std::max(.003,h*.06)))*f;
        d["width"]=w;d["height"]=pitch*count;d["designWidth"]=w;d["designHeight"]=h;d["designSpanHeight"]=h*count;d["centerOffsetY"]=panel_root_sign(p)*(count*h/2-count*pitch/2);d["panelCount"]=count;d["panelShape"]="rectangle";d["shape"]="rectangle";d["leafAreaM2"]=area/count;d["panelAreaM2"]=area;d["retractable"]=count>1;d["deployment"]=f;d["dryMassKg"]=number(b,"dryMassKg")*area/baseArea+(count>1?.8*area:0);
        // Frame selection changes the perimeter finish, never overlays or
        // subtracts active panel area. Existing panel masses already include
        // their edge/support hardware and retain their original values.
        const auto& frame=surface_option(surface,"panelFrameMaterials",material_selection(p,"panelFrameMaterialId","aluminum"));
        d["panelFrameMaterialId"]=frame["id"];d["panelFrameMaterialName"]=frame["name"];
        if(number(b,"peakPowerW")>0){const auto& material=surface_option(surface,"solarMaterials",material_selection(p,"solarMaterialId","reference-cell"));d["solarMaterialId"]=material["id"];d["solarMaterialName"]=material["name"];d["peakPowerW"]=number(b,"peakPowerW")*area/baseArea;}
        if(cat=="thermal"){const auto& mat=surface_option(surface,"radiatorMaterials",material_selection(p,"radiatorMaterialId","al-white"));d["radiatorMaterialId"]=mat["id"];d["radiatorMaterialName"]=mat["name"];d["emissivity"]=number(mat,"emissivity");d["absorptivity"]=number(mat,"absorptivity");d["dryMassKg"]=area*(number(mat,"arealMassKgM2")+(count>1?.8:0));}
        w=number(d,"width");h=number(d,"height");
    }
    if(is_vls_definition(b)){configure_vls_definition(*this,p,b,d);w=number(d,"width");h=number(d,"height");}
    if(b.contains("gunId")){for(auto& g:weapons.at("guns"))if(text(g,"id")==text(b,"gunId")){
        if(is_ciws_definition(b)){
            d["capacityRounds"]=number(p,"ciwsAmmoCapacity",number(b,"capacityRounds"));
            const double ammunition=ciws_loaded_ammunition_mass(g,p)+number(p,"ciwsMagazineResidueKg");
            const double body=number(b,"dryMassKg"),total=body+ammunition;
            const auto center=ciws_magazine_center(d);const auto& geom=ciws_geometry(d);
            const double height=geom.magazine_height*ciws_magazine_scale(d);
            d["dryMassKg"]=total;d["massCenterOffsetY"]=total>0?ammunition*center.y/total:0.;
            d["armorFirstMomentXKgM"]=ammunition*center.x;
            const double center_y=number(d,"massCenterOffsetY");
            // mass_properties separately subtracts armorFirstMomentX^2 / mass.
            d["dryInertiaKgM2"]=std::max(0.,body*(w*w+h*h)/12+ammunition*((geom.magazine_width*geom.magazine_width+height*height)/12+center.x*center.x+center.y*center.y)-total*center_y*center_y);
        }else d["dryMassKg"]=number(b,"dryMassKg")+number(p,"ammo",number(b,"capacityRounds"))*number(g,"massKg");
    }}
    if(is_laser_definition(d)){
        // Component-weighted reference-pose estimate: the mounting plane is
        // y=0, rather than the old centred rectangle. These are not measured
        // hardware mass properties. Optical slew does not rebuild definitions.
        const double mass=number(d,"dryMassKg"),cx=number(d,"laserCenterOfMassX"),cy=number(d,"laserCenterOfMassY");
        d["massCenterOffsetY"]=cy;d["armorFirstMomentXKgM"]=mass*cx;
        d["dryInertiaKgM2"]=mass*((w*w+h*h)/12+cx*cx);
    }
    if(is_radar_definition(d)){
        const double mass=number(d,"dryMassKg"),cx=number(d,"sensorCenterOfMassX")*w/number(b,"width"),cy=number(d,"sensorCenterOfMassY")*h/number(b,"height");
        d["massCenterOffsetY"]=cy;d["armorFirstMomentXKgM"]=mass*cx;
        d["dryInertiaKgM2"]=mass*((w*w+h*h)/12+cx*cx);
    }
    if(p.contains("tankGroupId"))d["armorSideOnly"]=true;
    if(cat=="tank"||cat=="crew"){
        const auto& material=tank_material_spec(b.contains("sphereVariant")?"metal":tank_material_id(p,cat=="crew"?"metal":"white"));auto protection=text(material,"protectionMaterialId");
        d["tankMaterial"]=material["id"];d["tankMaterialName"]=material["name"];d["tankProtectionMaterialId"]=protection;d["tankProtectionMm"]=number(material,"protectionMm");d["tankProtectionGapMm"]=0;
        d["tankMaterialCostUSD"]=protection.empty()?0:tank_body_protection_mass(d,lookup(materials,protection),number(material,"protectionMm"))*number(lookup(materials,protection),"priceUSDkg",25);
    }
    if(cat=="tank"){
        const bool framed=!b.contains("sphereVariant")&&tank_has_frame(p);
        d["tankFrame"]=framed;d["armorAllowed"]=framed;d["tankFrameOffsetM"]=framed?tank_frame_offset(w,h):0;
        double frame_mass=framed?tank_frame_mass(w,h,number(lookup(materials,"M-06"),"densityKgM3",7900)):0;d["tankFrameMassKg"]=frame_mass;d["tankFrameCostUSD"]=frame_mass*number(lookup(materials,"M-06"),"priceUSDkg",25);d["dryMassKg"]=number(d,"dryMassKg")+frame_mass;
    }
    if(cat=="crew"){const bool framed=crew_has_frame(p);const double density=number(lookup(materials,"M-06"),"densityKgM3",7900),frame_mass=framed?crew_frame_mass(w,h,density):0;d["crewFrame"]=framed;d["armorAllowed"]=framed;d["crewFrameOffsetM"]=framed?crew_frame_offset(w,h):0;d["crewFrameMassKg"]=frame_mass;d["crewFrameCostUSD"]=frame_mass*number(lookup(materials,"M-06"),"priceUSDkg",25);d["dryMassKg"]=number(d,"dryMassKg")+frame_mass;}
    if(!is_armor_frame(p)&&p.contains("armor")&&!p["armor"].empty()){double offset=0,mass=0,inertia=0,first=0;for(auto& l:p["armor"]){auto mat=lookup(materials,text(l,"materialId"));double inner=offset+number(l,"gapMm")/1000,outer=inner+number(l,"thicknessMm")/1000,rho=number(mat,"densityKgM3"),v=0,I=0,moment=0;
            if(flag(d,"armorSideOnly")){std::vector<Vec2d> profile;if(p.contains("tankShell")&&p["tankShell"].is_array())for(auto& q:p["tankShell"])profile.push_back({number(q,"x"),number(q,"r")});if(profile.empty()){double cap=cat=="crew"?std::min(w*.22,h*.35):cat=="tank"?std::min(h*.28,w*.45):0;double frame=number(d,"tankFrameOffsetM")+number(d,"crewFrameOffsetM");profile=frame>0?std::vector<Vec2d>{{-w/2-frame,h/2+frame},{w/2+frame,h/2+frame}}:std::vector<Vec2d>{{-w/2+cap,h/2},{w/2-cap,h/2}};}double nodes[]={-std::sqrt(.6),0,std::sqrt(.6)},weights[]={5.0/9,8.0/9,5.0/9};for(size_t i=1;i<profile.size();++i){auto a=profile[i-1],z=profile[i];double half=(z.x-a.x)/2;if(half<=0)continue;for(int j=0;j<3;++j){double f=(nodes[j]+1)/2,x=a.x+(z.x-a.x)*f,r=a.y+(z.y-a.y)*f,ri=r+inner,ro=r+outer,area=PI*(ro*ro-ri*ri),wt=half*weights[j];v+=wt*area;moment+=wt*area*x;I+=wt*(area*x*x+PI*(std::pow(ro,4)-std::pow(ri,4))/4);}}}
            else {double frame=number(d,"tankFrameOffsetM")+number(d,"crewFrameOffsetM"),wi=w+2*(frame+inner),hi=h+2*(frame+inner),wo=w+2*(frame+outer),ho=h+2*(frame+outer);v=wo*ho-wi*hi;I=(wo*ho*(wo*wo+ho*ho)-wi*hi*(wi*wi+hi*hi))/12;}mass+=v*rho;inertia+=I*rho;first+=moment*rho;offset=outer;}
        d["coreDryMassKg"]=number(d,"dryMassKg");d["armorMassKg"]=mass;d["armorInertia"]=inertia;d["armorFirstMomentXKgM"]=first;d["dryMassKg"]=number(d,"dryMassKg")+mass;d["armorOuterOffsetM"]=offset;}
    if(cat=="rcs"){configure_rcs_definition(b,p,d);const auto& geometry=rcs_geometry(d);d["width"]=geometry.bounds_max.x-geometry.bounds_min.x;d["height"]=geometry.bounds_max.y-geometry.bounds_min.y;}
    if(is_armor_frame(p))configure_armor_frame_definition(*this,p,d);
    double active=number(d,"powerW"),idle=0,metabolic=0,heat=1,demand=0;std::string circuit="low";
    if(cat=="crew"){double n=number(p,"crewAlive",number(p,"crewCount",number(d,"crewCapacity",2)));active=idle=40+75*n;metabolic=120*n;demand=.08;}
    else if(text(d,"controllerKind")=="probe")active=idle=8;
    else if(cat=="engine"){
        const auto& e=engines.at(text(d,"engineId"));if(d.contains("ntrVariant"))d["fuelId"]=text(p,"fuelId",text(d,"fuelId"));const auto& perf=e.at("performance").at(text(d,"fuelId"));
        active=text(d,"engineKind")=="nuclear-thermal"?150:25+.0005*number(perf,"thrustN");circuit="high";demand=.15+number(perf,"thrustN")/1e6;
        if(d.contains("chemicalVariant")||d.contains("fusionVariant")){
            if(d.contains("fusionVariant"))demand=number(b,"crewDemand",demand);
            d["thrustN"]=perf.at("thrustN");d["ispSeconds"]=perf.at("ispSeconds");
            d["massFlowKgS"]=number(d,"thrustN")/(G0*number(d,"ispSeconds"));
            d["jetPowerW"]=.5*number(d,"thrustN")*number(d,"ispSeconds")*G0;
            idle=number(d,"idlePowerW");active=std::max(0.,number(d,"controlPowerW")-idle);
        }
        if(d.contains("ntrVariant")){
            for(const auto* field:{"thrustN","reactorThermalW","jetPowerW"})d[field]=number(perf,field);
            d["ispSeconds"]=perf.at("ispSeconds");d["massFlowKgS"]=number(d,"thrustN")/(G0*number(d,"ispSeconds"));
            for(const auto* field:{"controlPowerW","idlePowerW","radiatingAreaM2","builtInCoolingAreaM2","builtInCoolingW","baseCostUSD"})d[field]=number(b,field);
            idle=number(d,"idlePowerW");active=std::max(0.,number(d,"controlPowerW")-idle);
            double hull_area=number(d,"radiatingAreaM2"),panel_area=number(d,"builtInCoolingAreaM2");d["infraredEmissivity"]=(hull_area*number(d,"emissivity",.25)+panel_area*number(d,"builtInCoolingEmissivity",.88))/std::max(1e-12,hull_area+panel_area);
        }
    }
    else if(cat=="rcs"){idle=number(d,"rcsIdlePowerW");active=idle+rcs_direction_count(d)*number(d,"nozzlePowerW");if(flag(d,"electrothermal"))circuit="high";}
    else if(cat=="sensor"){if(d.contains("infraredId"))idle=active;heat=(number(d,"communicationPowerW")>0)&&number(d,"searchRangeKm")==0&&number(d,"trackingRangeKm")==0?.65:.8;demand=.04+active/5000;}
    else if(is_laser_definition(d)){
        d["laserSourcePowerW"]=active;d["laserOpticalPowerW"]=active*number(d,"opticalEfficiency");
        idle=5+number(d,"infraredPowerW");active+=number(d,"laserServoPowerW");
        // Idle electronics/IR become heat. The emitter and servo are paid and
        // heated separately by the weapon system only while actually active.
        circuit="low";heat=1;demand=.1+active/500000;
    }
    else if(d.contains("gunId")){idle=5;circuit="high";heat=1;demand=.25;}
    else if(d.contains("generatorKind")){idle=active;circuit=text(d,"generatorKind")=="fission"?"high":"external";}
    else if(cat=="weapon")active=idle=3+2*number(d,"cellCount",1);
    else if(number(d,"capacityWh")>0){active=idle=1+number(d,"capacityWh")/5000;demand=.01+number(d,"capacityWh")/1e6;}
    else if(number(d,"peakPowerW")>0){active=0;circuit="external";}
    else if(cat=="thermal"){circuit=text(p,"thermalCircuit","low");double t=circuit=="high"?600:300,rated=number(d,"emissivity")*5.670374419e-8*2*number(d,"panelAreaM2")*(std::pow(t,4)-81);active=idle=2+rated*(circuit=="high"?.00417:.005);d["ratedCoolingW"]=rated;}
    else if(cat=="tank"){double service=std::max(0.,number(d,"volumeScale",number(d,"areaScale",1))-1);active=idle=5*service;circuit=service>0?"low":"external";d["tankServiceScale"]=service;}
    else if(cat=="structure"){active=0;circuit="external";}
    double propulsion=0;
    if(d.contains("fusionVariant"))propulsion=number(b,"propulsionHeatW");
    else if(cat=="engine"){auto perf=engines.at(text(d,"engineId")).at("performance").at(text(d,"fuelId"));propulsion=d.contains("ntrVariant")?number(d,"reactorThermalW")*number(d,"structuralHeatFraction"):.0005*.5*number(perf,"thrustN")*number(perf,"ispSeconds")*G0;}
    else if(cat=="rcs"){demand=.01;propulsion=rcs_nozzle_heat_w(d,1);}
    else if(d.contains("generatorKind"))demand=text(d,"generatorKind")=="fission"?.4:.02;
    else if(cat=="weapon"&&!is_laser_definition(d))demand=.08+.025*number(d,"cellCount",1);
    else if(number(d,"peakPowerW")>0)demand=number(d,"panelAreaM2")/600;
    else if(cat=="thermal")demand=number(d,"panelAreaM2")/400;
    else if(cat=="structure")demand=.005+number(d,"dryMassKg")/200000;
    else if(d.contains("sphereVariant"))demand=number(b,"crewDemand",.15);
    else if(cat=="tank")demand=.015*std::max(1.,number(d,"volumeScale",number(d,"areaScale",1)))+number(d,"dryMassKg")/100000;
    if(b.contains("fusionVariant")&&flag(p,"cppFusionInert")){
        propulsion=active=idle=0.;
        if(flag(p,"cppFusionDetached"))demand=0.;
        d["thrustN"]=d["massFlowKgS"]=d["jetPowerW"]=0.;
    }
    d["propulsionHeatW"]=propulsion;d["powerW"]=active;d["idlePowerW"]=idle;d["thermalCircuit"]=circuit;d["electricalHeatFraction"]=heat;d["metabolicHeatW"]=metabolic;d["crewDemand"]=demand;apply_panel_leaf_definition(p,d);auto added=definition_cache_.emplace(cache_key,std::move(d));const auto& value=added.first->second;remember(value);return value;
}
Json Catalog::default_part(std::string type,std::string id,double x,double y) const {auto d=lookup(parts,type);Json p={{"id",id},{"typeId",type},{"x",x},{"y",y},{"angle",0}};std::string cat=text(d,"category");if(is_armor_frame(p)){p["frameNodes"]=default_armor_frame_nodes();p["frameBeamM"]=.025;p["frameMaterialId"]="M-06";p["frameVisualStyle"]="ring-longeron";}if(d.contains("sphereVariant")){
        p["fuelId"]=d.at("defaultFuelId");p["tankModel"]="sphere";
        p["tankFinish"]="metal";p["tankMaterial"]="metal";
        p["fuelKg"]=number(definition(p),"capacityKg");
    }else if(cat=="tank"){p["fuelId"]=text(d,"defaultFuelId","liquid-oxygen");p["tankModel"]="capsule";p["tankFinish"]="white";p["tankMaterial"]="white";p["tankFrame"]=false;p["fuelKg"]=0;auto actual=definition(p);p["fuelKg"]=std::min(number(d,"capacityKg"),number(actual,"capacityKg"));}if(cat=="engine"){p["fuelId"]=d["fuelId"];p["engineId"]=d["engineId"];p["enabled"]=true;}if(cat=="rcs"){p["rcsDirectionCount"]=1;p["enabled"]=true;}if(number(d,"capacityWh")>0)p["chargeWh"]=number(d,"capacityWh");if(cat=="crew"){p["crewCount"]=crew_capacity(d,number(d,"width"),number(d,"height"));p["tankMaterial"]="metal";p["crewFrame"]=false;}if(d.contains("weaponId")){p["kkvSizeId"]=text(d,"weaponId","basic");p["kkvWarheadId"]=text(d,"kkvWarheadId","kinetic");const int slots=text(d,"vlsVariant")=="large-side"?vls_storage_capacity(d,p):1;p["cellCount"]=slots;p["ammo"]=slots;p["ammoSlots"]=Json::array();for(int i=0;i<slots;++i)p["ammoSlots"].push_back(true);}if(d.contains("gunId")){p["ammo"]=number(d,"capacityRounds");p["gunMode"]="manual";if(is_ciws_definition(d)){p["ciwsAmmoCapacity"]=number(d,"capacityRounds");p["gunAmmoType"]="ap";}}if(d.contains("laserId")){p["laserMode"]="manual";p["laserAimAngle"]=number(d,"laserRestAngleDeg")*PI/180;}if(is_infrared_optical_definition(d))p["infraredAimAngle"]=infrared_rest_aim(d);if(cat=="thermal"||number(d,"peakPowerW")>0)p["panelFrameMaterialId"]="aluminum";if(cat=="thermal"){p["thermalCircuit"]="low";p["radiatorMaterialId"]="al-white";p["radiatorDeployed"]=true;}if(number(d,"peakPowerW")>0){p["solarMaterialId"]="reference-cell";p["solarShape"]="rectangle";p["panelCount"]=1;p["solarDeployed"]=true;if(d.contains("defaultEditorSize"))p["size"]=d["defaultEditorSize"];}return p;}
Json Catalog::normalize_blueprint(const Json& in) const {
    auto phase_time=std::chrono::steady_clock::now();std::array<double,5> profile{};auto phase=[&](size_t index){auto now=std::chrono::steady_clock::now();profile[index]=std::chrono::duration<double,std::milli>(now-phase_time).count();phase_time=now;};
    require(in.is_object()&&in.contains("parts")&&in["parts"].is_array()&&in["parts"].size()>=1&&in["parts"].size()<=MAX_BLUEPRINT_PARTS,"Blueprint needs 1-"+std::to_string(MAX_BLUEPRINT_PARTS)+" parts including armor frames");if(in.contains("format"))require(text(in,"format")=="orbital-flight-blueprint","Not a blueprint");if(in.contains("version"))require(in["version"].is_number_integer()&&number(in,"version")>=1&&number(in,"version")<=5,"Unsupported blueprint version");
    Json out=Json::object(),ps=Json::array(),migrated;
    for(const auto& field:in.items())if(field.key()!="parts")out[field.key()]=field.value();
    // Already-normalized designs contain none of the integral vessel fields
    // consumed by migration. Borrow those immutable source parts and create
    // only the validated output copy, while retaining the full legacy path.
    bool migration=false;for(const auto& part:in["parts"]){auto entry=parts.find(text(part,"typeId"));if(is_armor_frame(part)||entry==parts.end())continue;auto category=text(*entry,"category");if(category!="tank"&&category!="crew")continue;
        if(entry->contains("sphereVariant")){
            require(!tank_has_frame(part)&&!part.contains("tankGroupId")&&!part.contains("tankShell")&&
                    (!part.contains("armor")||part["armor"].empty()),"球形储罐不支持圆柱框架和组合装甲");
            continue;
        }
        for(auto field:{"armor","tankGroupId","tankShell","tankShellSupport","tankShellMaxRadius","tankFrame","crewFrame"})migration=migration||part.contains(field);}
    const Json* source=&in["parts"];if(migration){migrated=*source;migrate_legacy_armor_frames(*this,migrated,text(in,"cppLegacyFrameLayoutPolicy")!="preserve-runtime");source=&migrated;}
    out.erase("cppLegacyFrameLayoutPolicy");size_t ordinary_count=0,frame_count=0;for(const auto& part:*source){if(is_armor_frame(part))++frame_count;else ++ordinary_count;}require(ordinary_count+frame_count<=MAX_BLUEPRINT_PARTS,"Blueprint exceeds "+std::to_string(MAX_BLUEPRINT_PARTS)+" total parts including armor frames");std::set<std::string> ids;std::regex valid("^p[\\w-]{0,39}$");
    phase(0);for(size_t source_index=0;source_index<source->size();++source_index){Json raw;if(migration)raw=std::move(migrated[source_index]);else raw=(*source)[source_index];require(raw.is_object(),"Invalid part");clear_automatic_armor_mounts(raw);std::string id=text(raw,"id"),type=text(raw,"typeId");require(std::regex_match(id,valid)&&ids.insert(id).second,"Invalid/duplicate part ID");if(type=="radar-standard")type="radar-phased-panel";const auto& base=lookup(parts,type);raw["typeId"]=type;range(raw,"x",-MAX_BLUEPRINT_COORDINATE_M,MAX_BLUEPRINT_COORDINATE_M,true);range(raw,"y",-MAX_BLUEPRINT_COORDINATE_M,MAX_BLUEPRINT_COORDINATE_M,true);range(raw,"angle",-1e12,1e12,true);raw["angle"]=wrap_angle(number(raw,"angle"));for(auto k:{"mirrored","enabled","solarDeployed","radiatorDeployed","ignoreWeaponRange"})if(raw.contains(k))require(raw[k].is_boolean(),std::string("Invalid flag ")+k);
        normalize_decals(raw);
        if(raw.contains("cppFusionModules")||raw.contains("cppFusionWear")||raw.contains("cppFusionEjecta")||raw.contains("cppFusionRings")||raw.contains("cppFusionSplitPending"))validate_fusion_structure(raw,base);
        if(raw.contains("cppTrussDamage")||raw.contains("cppTrussSpans"))validate_truss_damage(raw,number(base,"width"),number(base,"height"));
        if(is_armor_frame(raw)){normalize_armor_frame(raw);lookup(materials,text(raw,"frameMaterialId","M-06"));}
        if(raw.contains("separationHalf")||raw.contains("separationSpent")||raw.contains("separationTimeS")){
            require(base.contains("separationMode")&&flag(raw,"separationSpent")&&raw.contains("separationHalf")&&
                    raw.at("separationHalf").is_number()&&std::abs(number(raw,"separationHalf"))==1.,"Invalid separator half");
            raw["separationHalf"]=int(number(raw,"separationHalf"));
            range(raw,"separationTimeS",0.,1e18);
        }
        std::string cat=text(base,"category");if(raw.contains("size")){require(raw["size"].is_object(),"Invalid size");bool resize=cat=="crew"||(base.contains("resizable")?flag(base,"resizable"):cat=="tank"||number(base,"capacityWh")>0||number(base,"peakPowerW")>0);require(resize,"Fixed-size part");double minW=flag(base,"freeSize")||cat=="crew"||text(raw,"tankModel")=="capsule"||number(base,"plateDepthM")>0?.05:number(base,"width")*.25,maxW=flag(base,"freeSize")||cat=="crew"||text(raw,"tankModel")=="capsule"||number(base,"plateDepthM")>0?100:number(base,"width")*4;range(raw["size"],"width",minW,maxW,true);range(raw["size"],"height",number(base,"plateDepthM")>0?.005:(flag(base,"freeSize")||cat=="crew"||text(raw,"tankModel")=="capsule"?.05:number(base,"height")*.25),number(base,"plateDepthM")>0?10:(flag(base,"freeSize")||cat=="crew"||text(raw,"tankModel")=="capsule"?100:number(base,"height")*4),true);if(flag(base,"fixedLength"))require(number(raw["size"],"width")==number(base,"width"),"Fixed battery length");}
        if(base.contains("sphereVariant")){
            const auto fuel=text(raw,"fuelId",text(base,"defaultFuelId"));
            require(can_store_liquid(base,fuel)&&liquids.contains(fuel),"球形储罐只能分开储存氘或氦-3");
            require(!raw.contains("tankModel")||text(raw,"tankModel")=="sphere","球形储罐的罐体形状固定");
            require(!raw.contains("tankMaterial")||text(raw,"tankMaterial")=="metal","球形储罐使用专用罐体");
            raw["fuelId"]=fuel;raw["tankModel"]="sphere";raw["tankMaterial"]="metal";raw["tankFinish"]="metal";
        }
        else if(cat=="tank"){std::string f=text(raw,"fuelId",text(base,"defaultFuelId"));require(liquids.contains(f)||fuels.contains(f),"Unknown propellant");require(f!="mmh-nto","MMH and NTO require separate liquid tanks");require(can_store_liquid(base,f),"氘和氦-3须用专用球形储罐分开储存");raw["fuelId"]=f;if(!raw.contains("tankModel"))raw["tankModel"]=liquids.contains(f)?"capsule":"legacy";require(text(raw,"tankModel")=="legacy"||text(raw,"tankModel")=="capsule","Invalid tank model");if(text(raw,"tankModel")=="capsule")require(liquids.contains(f),"Capsule tank requires a liquid");if(raw.contains("tankMaterial"))require(raw["tankMaterial"].is_string(),"油箱材质必须是有效选项");auto tank_material=tank_material_id(raw);tank_material_spec(tank_material);raw["tankMaterial"]=tank_material;raw["tankFinish"]=tank_material=="white"||tank_material=="orange"||tank_material=="metal"?tank_material:"metal";
            if(raw.contains("tankFrame"))require(raw["tankFrame"].is_boolean(),"油箱框架状态必须是布尔值");
            require(tank_has_frame(raw)||!raw.contains("armor")||!raw["armor"].is_array()||raw["armor"].empty(),"油箱必须先添加框架才能安装装甲；拆框架前请先移除装甲。");}
        if(cat=="rcs"){raw["rcsDirectionCount"]=rcs_direction_count(raw);if(!raw.contains("enabled"))raw["enabled"]=true;}
        if(cat=="engine"){const auto selected=text(raw,"fuelId",text(base,"fuelId"));if(base.contains("ntrVariant"))require(engines.at(text(base,"engineId")).at("performance").contains(selected),"NTR propellant is not supported by this engine");else require(selected==text(base,"fuelId"),"Engine fuel mismatch");raw["fuelId"]=selected;raw["engineId"]=base["engineId"];if(!raw.contains("enabled"))raw["enabled"]=true;}
        if(cat=="crew"){
            for(auto key:{"tankMaterial","crewFinish","tankFinish"})if(raw.contains(key))require(raw[key].is_string(),"Crew body material must be a valid option");
            const auto material=tank_material_id(raw,"metal");tank_material_spec(material);
            if(raw.contains("tankMaterial")||raw.contains("crewFinish")||raw.contains("tankFinish"))raw["tankMaterial"]=material;
            if(raw.contains("crewFrame"))require(raw["crewFrame"].is_boolean(),"Crew frame must be boolean");
            require(crew_has_frame(raw)||!raw.contains("armor")||!raw["armor"].is_array()||raw["armor"].empty(),"Crew cabin requires its frame before armor; remove armor before removing the frame");
            range(raw,"crewCount",0,10000000);if(raw.contains("crewCount"))require(std::floor(number(raw,"crewCount"))==number(raw,"crewCount"),"Crew count must be integer");
            const auto& actual=definition(raw);const int capacity=int(number(actual,"crewCapacity")),base_capacity=int(number(base,"crewCapacity"));
            const int manifest=int(std::min(number(raw,"crewCount",base_capacity),double(capacity)));
            // Preserve unchanged legacy cabin JSON, but make its original
            // manifest explicit when resized capacity could otherwise add people.
            if(raw.contains("crewCount")||capacity!=base_capacity)raw["crewCount"]=manifest;
            if(raw.contains("crewAlive")){range(raw,"crewAlive",0,10000000);raw["crewAlive"]=int(std::floor(std::min(number(raw,"crewAlive"),double(manifest))));}
        }
        if(cat=="thermal"){raw["thermalCircuit"]=text(raw,"thermalCircuit","low");require(text(raw,"thermalCircuit")=="low"||text(raw,"thermalCircuit")=="high","Invalid thermal circuit");raw["radiatorMaterialId"]=material_selection(raw,"radiatorMaterialId","al-white");if(!raw.contains("radiatorDeployed"))raw["radiatorDeployed"]=true;}
        validate_panel_root_sign(raw);if(raw.contains("panelRootSign"))require(cat=="thermal"||number(base,"peakPowerW")>0,"Panel mounting end on non-panel");if(cat=="thermal"||number(base,"peakPowerW")>0){surface_option(surface,"panelFrameMaterials",material_selection(raw,"panelFrameMaterialId","aluminum"));if(number(base,"peakPowerW")>0)surface_option(surface,"solarMaterials",material_selection(raw,"solarMaterialId","reference-cell"));if(!raw.contains("panelCount"))raw["panelCount"]=1;range(raw,"panelCount",1,32);require(std::floor(number(raw,"panelCount"))==number(raw,"panelCount"),"Invalid panel count");if(number(base,"peakPowerW")>0){raw["solarShape"]=material_selection(raw,"solarShape","rectangle");require(text(raw,"solarShape")=="rectangle","Only rectangular solar panels are supported");}}
        if(base.contains("weaponId")){
            require(is_vls_definition(base),"Unsupported launcher definition");normalize_vls_loadout(*this,raw,base);range(raw,"burstDistanceKm",0,500);
        }
        if(base.contains("gunId")){
            double capacity=number(base,"capacityRounds");
            if(is_ciws_definition(base)){
                if(!raw.contains("ciwsAmmoCapacity"))raw["ciwsAmmoCapacity"]=capacity;
                range(raw,"ciwsAmmoCapacity",1,number(base,"maxCapacityRounds"),true);
                require(std::floor(number(raw,"ciwsAmmoCapacity"))==number(raw,"ciwsAmmoCapacity"),"Invalid CIWS capacity");capacity=number(raw,"ciwsAmmoCapacity");
                if(!raw.contains("gunAmmoType"))raw["gunAmmoType"]="ap";
                require(raw["gunAmmoType"].is_string(),"Invalid CIWS ammunition type");
                bool valid=false;for(const auto& g:weapons.at("guns"))if(text(g,"id")==text(base,"gunId")){ciws_ammunition(g,raw);valid=true;}
                require(valid,"Unknown CIWS weapon");range(raw,"ciwsMagazineResidueKg",0,1e7);
            }
            if(!raw.contains("ammo"))raw["ammo"]=capacity;range(raw,"ammo",0,capacity);require(std::floor(number(raw,"ammo"))==number(raw,"ammo"),"Invalid gun ammo");
        }
        if(is_infrared_optical_definition(base)){
            if(!raw.contains("infraredAimAngle"))raw["infraredAimAngle"]=infrared_rest_aim(base);
            const auto limits=infrared_aim_limits(base);range(raw,"infraredAimAngle",limits[0],limits[1],true);
        }
        if(is_laser_definition(base)){
            if(!raw.contains("laserAimAngle"))raw["laserAimAngle"]=number(base,"laserRestAngleDeg")*PI/180;
            range(raw,"laserAimAngle",number(base,"gimbalMinDeg")*PI/180,number(base,"gimbalMaxDeg")*PI/180,true);
        }
        for(auto k:{"gunMode","laserMode"})if(raw.contains(k))require(text(raw,k)=="manual"||text(raw,k)=="auto","Invalid weapon mode");
        if(raw.contains("armor")){require(raw["armor"].is_array()&&raw["armor"].size()<=8,"Invalid armor layers");require(flag(base,"armorAllowed",cat=="tank"||cat=="crew"||cat=="structure"),"Armor not allowed");std::set<std::string> aids;double totalArmorMm=0;for(auto& l:raw["armor"]){lookup(materials,text(l,"materialId"));require(aids.insert(text(l,"id")).second,"Duplicate armor ID");range(l,"thicknessMm",.1,50,true);if(!l.contains("gapMm"))l["gapMm"]=0;range(l,"gapMm",0,500,true);totalArmorMm+=number(l,"thicknessMm")+number(l,"gapMm");require(totalArmorMm<=1000,"Armor total thickness exceeds 1000mm");}}
        const auto& actual=definition(raw);if(cat=="tank")range(raw,"fuelKg",0,number(actual,"capacityKg"),true);if(number(actual,"capacityWh")>0){if(!raw.contains("chargeWh"))raw["chargeWh"]=actual["capacityWh"];range(raw,"chargeWh",0,number(actual,"capacityWh"));}ps.push_back(std::move(raw));
    }
    phase(1);std::string root=text(in,"rootId");if(!ids.count(root)){for(auto& p:ps)if(text(lookup(parts,text(p,"typeId")),"category")=="crew"){root=text(p,"id");break;}if(root.empty()||!ids.count(root))for(auto& p:ps)if(text(lookup(parts,text(p,"typeId")),"controllerKind")=="probe"){root=text(p,"id");break;}if(!ids.count(root))root=text(ps[0],"id");}
    std::map<std::string,Json> groupArmor;for(auto& p:ps)if(p.contains("tankGroupId")){auto g=text(p,"tankGroupId");require(std::regex_match(g,std::regex("^tg-[\\w-]{1,40}$")),"Invalid coaxial group ID");auto a=p.value("armor",Json::array());if(groupArmor.count(g))require(groupArmor[g]==a,"Coaxial armor mismatch");else groupArmor[g]=a;}
    out["format"]="orbital-flight-blueprint";out["version"]=5;out["name"]=text(in,"name","自定义飞船").substr(0,160);out["rootId"]=root;sync_armor_shells(ps,true);phase(2);auto ordinary_edges=connections(ps);phase(3);for(auto& frame:ps)if(is_armor_frame(frame)){
        auto host=armor_frame_anchor(*this,frame,ps);if(!host.empty()){frame["frameHostId"]=host;
            if(!frame.contains("frameProtectedIds")||!frame.contains("health")){std::set<std::string> linked{host};bool changed=true;while(changed){changed=false;for(const auto& edge:ordinary_edges){auto a=edge[0].get<std::string>(),b=edge[1].get<std::string>();if(a==text(frame,"id")||b==text(frame,"id"))continue;if(linked.count(a)||linked.count(b)){changed=linked.insert(a).second||changed;changed=linked.insert(b).second||changed;}}}frame["frameProtectedIds"]=Json::array();for(const auto& id:linked)frame["frameProtectedIds"].push_back(id);}
        }else if(!frame.contains("health")&&!flag(frame,"cppFrameSection")){frame.erase("frameHostId");frame.erase("frameProtectedIds");}
    }phase(4);normalization_ms=profile;normalization_parts=ps.size();out["parts"]=std::move(ps);return out;
}
Json Catalog::normalization_profile()const{return {{"parts",normalization_parts},{"sourcePreparationMs",normalization_ms[0]},{"partValidationMs",normalization_ms[1]},{"shellSyncMs",normalization_ms[2]},{"connectionsMs",normalization_ms[3]},{"frameReferencesMs",normalization_ms[4]},{"definitionEntries",definition_cache_.size()},{"persistentDefinitionEntries",persistent_definitions_.size()},{"definitionBuilds",definition_builds},{"definitionPurges",definition_purges},{"definitionEpoch",definition_epoch_}};}
Json Catalog::mass_properties(const Json& ps) const {return mass_properties(ps,true);}
Json Catalog::mass_properties(const Json& ps,bool include_extent) const {
    // A ruined part retained under the cladding moves with its hull. Its
    // trapped propellant is carried mass, unavailable to the vehicle's feeds.
    const auto retained=[](const Json& p){
        return flag(p,"attached",true)&&(!flag(p,"destroyed")||flag(p,"cppArmorWreck"));
    };
    double mass=0,dry=0,fuel=0,armor=0,energy=0,capacity=0;
    Vec2d sum;
    for(const auto& p:ps)if(retained(p)){
        const auto& d=definition(p);
        const double m=number(d,"dryMassKg")+number(p,"fuelKg");
        auto off=rotate({m>0?number(d,"armorFirstMomentXKgM")/m:0,
                         number(d,"massCenterOffsetY",number(d,"centerOffsetY"))*(flag(p,"mirrored")?-1:1)},number(p,"angle"));
        sum=sum+(Vec2d{number(p,"x"),number(p,"y")}+off)*m;
        mass+=m;dry+=number(d,"dryMassKg");armor+=number(d,"armorMassKg");
        if(flag(p,"destroyed"))continue;
        fuel+=number(p,"fuelKg");
        if(!flag(p,"electronicsFailed")){energy+=number(p,"chargeWh");capacity+=number(d,"capacityWh");}
    }
    const Vec2d com=mass>0?sum/mass:Vec2d{};
    double inertia=0,radius=.1;
    for(const auto& p:ps)if(retained(p)){
        const auto& d=definition(p);
        const double m=number(d,"dryMassKg")+number(p,"fuelKg"),first=number(d,"armorFirstMomentXKgM");
        auto off=rotate({m>0?first/m:0,number(d,"massCenterOffsetY",number(d,"centerOffsetY"))*(flag(p,"mirrored")?-1:1)},number(p,"angle"));
        auto distance=Vec2d{number(p,"x"),number(p,"y")}+off-com;
        const double own=d.contains("dryInertiaKgM2")?number(d,"dryInertiaKgM2"):
            (number(d,"coreDryMassKg",number(d,"dryMassKg"))+number(p,"fuelKg"))*
            (text(d,"shape")=="circle"?sq(number(d,"width"))/8:(sq(number(d,"width"))+sq(number(d,"height")))/12);
        inertia+=own+number(d,"armorInertia")-first*first/std::max(m,1e-12)-sq(number(d,"armorFirstMomentYKgM"))/std::max(m,1e-12)+m*distance.dot(distance);
        if(include_extent&&!flag(p,"destroyed"))for(const auto& poly:part_extent_hull(*this,p))
            for(auto v:poly)radius=std::max(radius,(v-com).length());
    }
    double collision_radius=radius;
    if(include_extent)for(const auto& p:ps)if(live(p))for(const auto& ring:part_collision_geometry(*this,p,true))
        for(auto q:ring)collision_radius=std::max(collision_radius,(q-com).length());
    return {{"massKg",mass},{"dryMassKg",dry},{"fuelKg",fuel},{"armorMassKg",armor},
            {"energyWh",energy},{"capacityWh",capacity},{"com",{{"x",com.x},{"y",com.y}}},
            {"inertiaKgM2",std::max(1.0,inertia)},{"inertia",std::max(1.0,inertia)},{"radius",radius},{"collisionRadius",collision_radius}};
}
std::vector<std::vector<Vec2d>> Catalog::collision_polygons(const Json& p,bool armor) const {return part_collision_geometry(*this,p,armor);}
double Catalog::separation(const Json& a,const Json& b,bool armor) const {double best=std::numeric_limits<double>::infinity();for(auto& pa:collision_polygons(a,armor))for(auto& pb:collision_polygons(b,armor)){double gap=-std::numeric_limits<double>::infinity();for(auto* poly:{&pa,&pb})for(size_t i=0;i<poly->size();++i){auto e=(*poly)[(i+1)%poly->size()]-(*poly)[i];if(e.length()<1e-12)continue;Vec2d axis{-e.y/e.length(),e.x/e.length()};double amin=1e100,amax=-1e100,bmin=1e100,bmax=-1e100;for(auto q:pa){amin=std::min(amin,q.dot(axis));amax=std::max(amax,q.dot(axis));}for(auto q:pb){bmin=std::min(bmin,q.dot(axis));bmax=std::max(bmax,q.dot(axis));}gap=std::max({gap,bmin-amax,amin-bmax});}best=std::min(best,gap);}return best;}
namespace {
std::vector<std::vector<Vec2d>> attachment_interfaces(const Catalog& catalog,const Json& p){
    auto geometry=part_surface_geometry(catalog,p);const auto& d=catalog.definition(p);auto category=text(d,"category");double w=number(d,"width"),h=number(d,"height"),cy=number(d,"centerOffsetY");std::vector<Vec2d> mount;
    // Mechanical end faces retain the HTML construction envelope. Detailed
    // nozzles, panel rails and tank necks use their own physical colliders;
    // removing transparent visual margins must not detach an existing weld.
    if(text(d,"shape")=="capsule"){double cap=category=="crew"?std::min(w*.22,h*.35):std::min(h*.28,w*.45);for(int i=0;i<=20;++i){double a=-PI/2+i*PI/20;mount.push_back({w/2-cap+cap*std::cos(a),h/2*std::sin(a)});}for(int i=0;i<=20;++i){double a=PI/2+i*PI/20;mount.push_back({-w/2+cap+cap*std::cos(a),h/2*std::sin(a)});}}
    else if(is_infrared_optical_definition(d)){
        // Only the stationary foot is a structural mounting interface. The
        // posed head remains a physical collider, never an accidental weld.
        geometry.clear();const auto& g=infrared_geometry(d);const auto at=infrared_mount_point(d);
        mount=rect(at.x-g.mount_half_width,at.y,at.x+g.mount_half_width,at.y+std::min(.015,h*.01));
    }
    else if(is_laser_definition(d)){
        const double half=laser_geometry(d).mount_half_width;
        mount=rect(-half,0,half,std::min(.015,h*.01));
    }
    else if(is_radar_definition(d)){
        const auto& g=radar_geometry(d);mount=rect(-g.mount_half_width,0,g.mount_half_width,std::min(.015,h*.01));
        if(g.top_mount_width>0){auto top=rect(-g.top_mount_width/2,h-.01,g.top_mount_width/2,h);for(auto& q:top){if(flag(p,"mirrored"))q.y=-q.y;q=rotate(q,number(p,"angle"))+Vec2d{number(p,"x"),number(p,"y")};}geometry.push_back(std::move(top));}
    }
    else if(d.contains("fusionVariant"))return geometry; // No weld across the open truss bays.
    else if(is_ntr_definition(d))mount=ntr_mount_interface(d);
    else if(is_chemical_engine_definition(d))mount=chemical_engine_mount_interface(d);
    else if(category=="engine"||text(d,"generatorKind")=="fission"||number(d,"panelAreaM2")>0||(d.contains("gunId")&&!is_ciws_definition(d))||d.contains("infraredId"))mount=rect(-w/2,cy-h/2,w/2,cy+h/2);
    if(!mount.empty()){for(auto& q:mount){if(flag(p,"mirrored"))q.y=-q.y;q=rotate(q,number(p,"angle"))+Vec2d{number(p,"x"),number(p,"y")};}geometry.push_back(std::move(mount));}return geometry;
}
bool mounting_contact(const std::vector<std::vector<Vec2d>>& a,const std::vector<std::vector<Vec2d>>& b){for(const auto& pa:a)for(const auto& pb:b){double gap=-1e100;for(const auto* ring:{&pa,&pb})for(size_t i=0;i<ring->size();++i){auto edge=(*ring)[(i+1)%ring->size()]-(*ring)[i];double length=edge.length();if(length<1e-12)continue;Vec2d n{-edge.y/length,edge.x/length};double a0=1e100,a1=-1e100,b0=1e100,b1=-1e100;for(auto p:pa){a0=std::min(a0,p.dot(n));a1=std::max(a1,p.dot(n));}for(auto p:pb){b0=std::min(b0,p.dot(n));b1=std::max(b1,p.dot(n));}gap=std::max({gap,b0-a1,a0-b1});if(gap>.010000001)break;}if(gap<=.010000001)return true;}return false;}
}
const ConnectionRings* scoped_topology_collision_geometry(const Catalog& c,const Json& p){auto* context=topology_geometry_context;auto* row=context?context->row(c,p):nullptr;if(!row)return nullptr;if(row->collision){++context->collision_hits;return row->collision.get();}auto rings=std::make_shared<const ConnectionRings>(part_collision_geometry(c,p,true));row->collision=std::move(rings);++context->collision_builds;return row->collision.get();}
size_t Catalog::connection_candidate_pairs()const{return connection_candidates;}
Json Catalog::connection_cache_statistics()const{return {{"retained",connection_memo.catalog==this&&connection_memo.valid},{"reservedBytes",connection_memo.bytes},{"budgetBytes",connection_memo_budget},{"geometryBytes",connection_memo.geometry_bytes},{"attachmentGeometryHits",connection_memo.attachment_hits},{"attachmentGeometryBuilds",connection_memo.attachment_builds},{"collisionGeometryHits",connection_memo.collision_hits},{"collisionGeometryBuilds",connection_memo.collision_builds},{"hits",connection_memo.hits},{"misses",connection_memo.misses},{"componentHits",connection_memo.component_hits},{"componentMisses",connection_memo.component_misses},{"componentEffectiveHits",connection_memo.effective_hits},{"runtimeBypasses",connection_memo.runtime_bypasses},{"componentSignatures",connection_memo.groups.size()}};}
Json Catalog::connections(const Json& ps) const {
    if(topology_memo_bypass)return connections_uncached(ps);
    if(!(connection_memo.valid&&connection_memo.catalog==this&&connection_memo.parts==ps)&&!design_topology(ps)){++connection_memo.runtime_bypasses;return connections_uncached(ps);}
    auto& memo=connection_memo;const std::array<const Json*,7> inputs={&parts,&materials,&fuels,&engines,&liquids,&weapons,&surface};
    bool source_same=memo.sources_valid&&memo.catalog==this&&memo.epoch==definition_epoch_;for(size_t i=0;source_same&&i<inputs.size();++i)source_same=memo.sources[i]==*inputs[i];
    if(source_same&&memo.valid&&memo.parts==ps){++memo.hits;connection_candidates=memo.candidates;return memo.result;}
    ++memo.misses;size_t source_bytes=source_same?memo.source_bytes:0;bool sources_fit=true;
    if(!source_same)for(size_t i=0;sources_fit&&i<inputs.size();++i){auto amount=design_json_bytes(*inputs[i],connection_memo_budget);if(amount>connection_memo_budget-source_bytes)sources_fit=false;else source_bytes+=amount;}
    size_t bytes=design_json_bytes(ps,connection_memo_budget);bool retain=sources_fit&&ps.is_array()&&ps.size()<=MAX_BLUEPRINT_PARTS&&bytes<=connection_memo_budget-source_bytes;if(retain)bytes+=source_bytes;
    std::unique_ptr<TopologyGeometryContext> geometry;if(retain)geometry=std::make_unique<TopologyGeometryContext>(*this,ps,source_same&&memo.valid?&memo.parts:nullptr,source_same&&memo.valid?&memo.geometry:nullptr);
    auto result=connections_uncached(ps);const size_t candidates=connection_candidates;
    if(retain){const auto amount=design_json_bytes(result,connection_memo_budget);if(amount>connection_memo_budget-bytes)retain=false;else bytes+=amount;}
    size_t geometry_size=geometry?geometry_bytes(geometry->rows):0;const bool retain_geometry=retain&&geometry_size<=connection_memo_budget-bytes;
    memo.valid=false;memo.parts=Json();memo.result=Json();memo.groups.clear();std::vector<ConnectionGeometry>().swap(memo.geometry);memo.geometry_bytes=0;memo.catalog=this;memo.epoch=definition_epoch_;
    if(!source_same){for(size_t i=0;i<inputs.size();++i)memo.sources[i]=sources_fit?*inputs[i]:Json();memo.sources_valid=sources_fit;memo.source_bytes=sources_fit?source_bytes:0;}
    memo.bytes=memo.source_bytes;if(retain){memo.parts=ps;memo.result=result;memo.candidates=candidates;memo.bytes=bytes;memo.valid=true;if(retain_geometry){memo.geometry=std::move(geometry->rows);memo.geometry_bytes=geometry_size;memo.bytes+=geometry_size;}}
    if(geometry){memo.attachment_hits+=geometry->attachment_hits;memo.attachment_builds+=geometry->attachment_builds;memo.collision_hits+=geometry->collision_hits;memo.collision_builds+=geometry->collision_builds;}
    return result;
}
Json Catalog::connections_uncached(const Json& ps) const {
    StrictTopology strict;
    Json result=Json::array();using Rings=std::vector<std::vector<Vec2d>>;
    std::vector<Rings> interfaces(ps.size());std::vector<ConnectionBounds> boxes(ps.size());std::vector<size_t> order;
    auto* geometry=topology_geometry_context;const bool scoped=geometry&&geometry->catalog==this&&geometry->parts==&ps;std::vector<const Rings*> borrowed;if(scoped)borrowed.resize(ps.size());
    std::map<std::string,std::map<int,size_t>> panel_groups;
    double low[2]={INFINITY,INFINITY},high[2]={-INFINITY,-INFINITY},width[2]={0,0};
    for(size_t i=0;i<ps.size();++i)if(live(ps[i])&&!is_armor_frame(ps[i])){
        auto& b=boxes[i];if(scoped){auto& row=geometry->rows[i];if(row.attachment){++geometry->attachment_hits;}else{auto rings=std::make_shared<const Rings>(attachment_interfaces(*this,ps[i]));ConnectionBounds bounds;for(const auto& ring:*rings)for(auto q:ring){bounds.lo[0]=std::min(bounds.lo[0],q.x);bounds.hi[0]=std::max(bounds.hi[0],q.x);bounds.lo[1]=std::min(bounds.lo[1],q.y);bounds.hi[1]=std::max(bounds.hi[1],q.y);}row.attachment=std::move(rings);row.bounds=bounds;++geometry->attachment_builds;}borrowed[i]=row.attachment.get();b=row.bounds;}
        else{interfaces[i]=attachment_interfaces(*this,ps[i]);for(const auto& ring:interfaces[i])for(auto q:ring){b.lo[0]=std::min(b.lo[0],q.x);b.hi[0]=std::max(b.hi[0],q.x);b.lo[1]=std::min(b.lo[1],q.y);b.hi[1]=std::max(b.hi[1],q.y);}}
        if(b.valid()){order.push_back(i);for(int a=0;a<2;++a){low[a]=std::min(low[a],b.lo[a]);high[a]=std::max(high[a],b.hi[a]);width[a]+=b.hi[a]-b.lo[a];}}
        if(is_panel_leaf(ps[i])){const auto& leaf=ps[i].at("cppPanelLeaf");panel_groups[text(leaf,"groupId")][int(number(leaf,"index"))]=i;}
    }
    // Conservative sweep-and-prune rejects only disjoint mounting envelopes.
    // The original convex SAT and panel-hinge rules still decide every weld.
    const double xspread=(high[0]-low[0])/std::max(.001,width[0]),yspread=(high[1]-low[1])/std::max(.001,width[1]);const int axis=xspread>=yspread?0:1,other=1-axis;constexpr double margin=.010000001;
    std::sort(order.begin(),order.end(),[&](size_t a,size_t b){return boxes[a].lo[axis]<boxes[b].lo[axis]||(boxes[a].lo[axis]==boxes[b].lo[axis]&&a<b);});
    std::vector<size_t> active;std::vector<std::pair<size_t,size_t>> candidates;
    for(auto i:order){const auto& b=boxes[i];active.erase(std::remove_if(active.begin(),active.end(),[&](size_t j){return boxes[j].hi[axis]+margin<b.lo[axis];}),active.end());for(auto j:active)if(boxes[j].hi[other]+margin>=b.lo[other]&&b.hi[other]+margin>=boxes[j].lo[other])candidates.push_back(std::minmax(i,j));active.push_back(i);}
    // Folded or separated runtime leaves keep their authored adjacent hinges,
    // even when their envelopes do not overlap on the chosen sweep axis.
    for(const auto& group:panel_groups)for(auto it=group.second.begin();it!=group.second.end();++it){auto next=std::next(it);if(next!=group.second.end()&&next->first==it->first+1)candidates.push_back(std::minmax(it->second,next->second));}
    std::sort(candidates.begin(),candidates.end());candidates.erase(std::unique(candidates.begin(),candidates.end()),candidates.end());
    connection_candidates=candidates.size();
    for(auto pair:candidates){const auto i=pair.first,j=pair.second;if(ps[i].contains("cppTrussOrigin")&&text(ps[i],"cppTrussOrigin")==text(ps[j],"cppTrussOrigin"))continue;if(ps[i].contains("cppFusionOrigin")&&text(ps[i],"cppFusionOrigin")==text(ps[j],"cppFusionOrigin"))continue;if(panel_connection_allowed(ps[i],ps[j])&&(panel_hinge_connected(ps[i],ps[j])||mounting_contact(scoped?*borrowed[i]:interfaces[i],scoped?*borrowed[j]:interfaces[j])))result.push_back(Json::array({text(ps[i],"id"),text(ps[j],"id")}));}
    // A frame has one mount reference for UI/topology reporting. components()
    // deliberately excludes every frame from graph traversal, so this reference
    // can never weld two otherwise disconnected hulls together.
    for(const auto& p:ps)if(live(p)&&is_armor_frame(p)){auto host=armor_frame_anchor(*this,p,ps);if(!host.empty())result.push_back(Json::array({host,text(p,"id")}));}
    append_legacy_frame_connections(*this,ps,result);append_armor_surface_connections(*this,ps,result);return result;
}
std::vector<Json> Catalog::components(const Json& ps,const Json& supplied) const {
    if(topology_memo_bypass)return components_calculate(ps,supplied,false);
    if(!(connection_memo.valid&&connection_memo.catalog==this&&connection_memo.parts==ps)&&!design_topology(ps)){++connection_memo.runtime_bypasses;return components_uncached(ps,supplied);}
    auto& memo=connection_memo;
    if(topology_memo_matches(*this,ps))for(auto& entry:memo.groups)if(entry.supplied==supplied){++memo.component_hits;entry.used=++memo.serial;return entry.value;}
    ++memo.component_misses;auto effective=component_edges(ps,supplied,true);std::vector<Json> result;bool reused=false;
    // Supplied arguments retain separate exact signatures. Share a result only
    // after the original edge-preparation branches produce identical arrays.
    if(topology_memo_matches(*this,ps))for(const auto& entry:memo.groups)if(entry.effective==effective){result=entry.value;reused=true;++memo.effective_hits;break;}
    if(!reused){std::unique_ptr<TopologyGeometryContext> geometry;if(topology_memo_matches(*this,ps))geometry=std::make_unique<TopologyGeometryContext>(*this,ps,&memo.parts,&memo.geometry);result=components_from_edges(ps,effective);
        if(geometry&&topology_memo_matches(*this,ps)){const size_t size=geometry_bytes(geometry->rows),base=memo.bytes-memo.geometry_bytes;if(size<=connection_memo_budget-base){memo.geometry=std::move(geometry->rows);memo.geometry_bytes=size;memo.bytes=base+size;}else{std::vector<ConnectionGeometry>().swap(memo.geometry);memo.geometry_bytes=0;memo.bytes=base;}memo.attachment_hits+=geometry->attachment_hits;memo.attachment_builds+=geometry->attachment_builds;memo.collision_hits+=geometry->collision_hits;memo.collision_builds+=geometry->collision_builds;}
    }
    if(topology_memo_matches(*this,ps)){
        size_t bytes=design_json_bytes(supplied,connection_memo_budget)+design_json_bytes(effective,connection_memo_budget)+256;for(const auto& group:result){auto amount=design_json_bytes(group,connection_memo_budget);if(bytes>connection_memo_budget||amount>connection_memo_budget-bytes){bytes=connection_memo_budget+1;break;}bytes+=amount;}
        size_t base=memo.bytes;for(const auto& entry:memo.groups)base-=entry.bytes;
        if(bytes<=connection_memo_budget-base){while(!memo.groups.empty()&&(memo.groups.size()>=2||memo.bytes+bytes>connection_memo_budget)){auto oldest=std::min_element(memo.groups.begin(),memo.groups.end(),[](const auto& a,const auto& b){return a.used<b.used;});memo.bytes-=oldest->bytes;memo.groups.erase(oldest);}memo.bytes+=bytes;memo.groups.push_back({supplied,effective,result,bytes,++memo.serial});}
    }
    return result;
}
std::vector<Json> Catalog::components_uncached(const Json& ps,const Json& supplied) const {StrictTopology strict;return components_calculate(ps,supplied,false);}
std::vector<Json> Catalog::components_calculate(const Json& ps,const Json& supplied,bool memoize_connections) const {
    return components_from_edges(ps,component_edges(ps,supplied,memoize_connections));
}
Json Catalog::component_edges(const Json& ps,const Json& supplied,bool memoize_connections) const {Json edges=supplied.empty()?(memoize_connections?connections(ps):connections_uncached(ps)):without_legacy_frame_connections(*this,ps,supplied);if(!supplied.empty())append_legacy_frame_connections(*this,ps,edges);return edges;}
std::vector<Json> Catalog::components_from_edges(const Json& ps,const Json& edges) const {
    std::unordered_map<std::string,size_t> indices;std::vector<size_t> parents;std::vector<std::string> names;
    for(const auto& p:ps)if(live(p)&&!is_armor_frame(p)){auto id=text(p,"id");indices.emplace(id,parents.size());parents.push_back(parents.size());names.push_back(std::move(id));}
    auto root=[&](size_t i){while(parents[i]!=i){parents[i]=parents[parents[i]];i=parents[i];}return i;};
    for(const auto& e:edges){auto a=indices.find(e[0].get<std::string>()),b=indices.find(e[1].get<std::string>());if(a!=indices.end()&&b!=indices.end()){auto ra=root(a->second),rb=root(b->second);if(ra!=rb)parents[rb]=ra;}}
    std::map<size_t,std::string> minimum;for(size_t i=0;i<parents.size();++i){auto r=root(i);auto found=minimum.find(r);if(found==minimum.end()||names[i]<found->second)minimum[r]=names[i];}
    std::map<std::string,Json> ordered;for(const auto& p:ps)if(live(p)&&!is_armor_frame(p)){const auto& key=minimum.at(root(indices.at(text(p,"id"))));auto it=ordered.find(key);if(it==ordered.end())it=ordered.emplace(key,Json::array()).first;it->second.push_back(p);}
    std::vector<Json> groups;groups.reserve(ordered.size());for(auto& group:ordered)groups.push_back(std::move(group.second));
    attach_armor_surface_components(*this,ps,groups);distribute_armor_frames(*this,ps,groups);return groups;
}
}
