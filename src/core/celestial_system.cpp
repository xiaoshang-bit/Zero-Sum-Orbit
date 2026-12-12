#include "celestial_system.hpp"
#include <algorithm>
#include <array>
#include <filesystem>
#include <limits>
#include <numeric>
#include <queue>
#include <stdexcept>
#include <unordered_map>

namespace moonflight {
namespace {
constexpr size_t no_parent=std::numeric_limits<size_t>::max();
void require(bool value,const std::string& why){if(!value)throw std::invalid_argument("Celestial catalog: "+why);}
double numeric(const Json& object,const char* key,double fallback,double low,double high){
    const auto found=object.find(key);if(found==object.end())return fallback;
    require(found->is_number(),std::string(key)+" must be numeric");const double result=found->get<double>();
    require(std::isfinite(result)&&result>=low&&result<=high,std::string(key)+" is outside its finite range");return result;
}
bool boolean(const Json& object,const char* key,bool fallback){const auto at=object.find(key);if(at==object.end())return fallback;require(at->is_boolean(),std::string(key)+" must be boolean");return at->get<bool>();}
std::string string(const Json& object,const char* key,const std::string& fallback=""){
    const auto at=object.find(key);if(at==object.end())return fallback;require(at->is_string(),std::string(key)+" must be text");return at->get<std::string>();
}
bool valid_id(const std::string& id){if(id.empty()||id.size()>80||id.front()<'a'||id.front()>'z')return false;for(unsigned char c:id)if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='-'))return false;return true;}
Json read_catalog_file(const std::filesystem::path& path){std::ifstream stream(path,std::ios::binary);if(!stream)throw std::invalid_argument("Cannot open celestial catalog: "+path.u8string());return Json::parse(stream);}
Json normalize_catalog(const Json& input){
    if(!input.is_object()||input.value("format",std::string())!="moonflight-galaxy-catalog")return input;
    require(input.value("version",0)==2,"unsupported galaxy catalog version");
    const std::string wanted=input.value("defaultSystem",std::string("sol"));
    Json selected;std::string galaxy_id;
    const auto galaxies=input.find("galaxies");require(galaxies!=input.end()&&galaxies->is_array()&&!galaxies->empty(),"galaxies must be a nonempty array");
    for(const auto& galaxy:*galaxies){
        require(galaxy.is_object(),"each galaxy must be an object");
        const std::string gid=galaxy.value("id",std::string());
        const auto systems=galaxy.find("systems");require(systems!=galaxy.end()&&systems->is_array(),"galaxy systems must be an array");
        for(const auto& system:*systems)if(system.is_object()&&system.value("id",std::string())==wanted){selected=system;galaxy_id=gid;break;}
        if(!selected.is_null())break;
    }
    require(!selected.is_null(),"defaultSystem is not present in galaxies");
    const auto bodies=selected.find("bodies");require(bodies!=selected.end()&&bodies->is_array()&&!bodies->empty(),"system bodies must be a nonempty array");
    Json flat={{"format","moonflight-celestial-catalog"},{"version",1},{"defaultSystem",selected.value("defaultMapBody",selected.value("rootBody",std::string()))},{"description",input.value("description",std::string("Data-driven galaxy catalog; active map is a 2-D top-down projection."))},{"bodies",*bodies}};
    for(auto& body:flat["bodies"]){
        require(body.is_object(),"each system body must be an object");body["galaxyId"]=galaxy_id;body["systemId"]=selected.value("id",std::string());
        if(body.contains("materialProfileId")&&!body.contains("materialId"))body["materialId"]=body["materialProfileId"];
        const auto elements=body.find("elements");
        if(elements!=body.end()){
            require(elements->is_object(),"elements must be an object");Json orbit=body.value("orbit",Json::object());
            if(elements->contains("aKm"))orbit["semiMajorAxisKm"]=elements->at("aKm");
            if(elements->contains("e"))orbit["eccentricity"]=elements->at("e");
            if(elements->contains("inclinationDeg"))orbit["inclinationRad"]=elements->at("inclinationDeg").get<double>()*PI/180.0;
            if(elements->contains("ascendingNodeDeg"))orbit["ascendingNodeRad"]=elements->at("ascendingNodeDeg").get<double>()*PI/180.0;
            if(elements->contains("omegaRad"))orbit["argumentPeriapsisRad"]=elements->at("omegaRad");
            if(elements->contains("meanAnomalyRad"))orbit["meanAnomalyRad"]=elements->at("meanAnomalyRad");
            if(elements->contains("epochS"))orbit["epochS"]=elements->at("epochS");
            if(elements->contains("direction"))orbit["direction"]=elements->at("direction");
            if(elements->contains("periodS"))orbit["periodS"]=elements->at("periodS");
            body["orbit"]=std::move(orbit);
        }
    }
    return flat;
}
struct Registry {
    Json document;
    std::vector<CelestialBody> bodies;
    std::unordered_map<std::string,size_t> index;
    std::vector<size_t> parent,order;
    std::vector<std::vector<size_t>> children;
    std::string root,default_system,active;
    std::vector<std::string> active_bodies;
    uint64_t revision=1;
};
void select_active(Registry& value,const std::string& id){
    const auto root=value.index.find(id);require(root!=value.index.end(),"unknown active map "+id);
    require(value.bodies[root->second].map_selectable,"body does not enable map selection: "+id);
    std::vector<size_t> pending{root->second};std::vector<std::string> result;
    for(size_t at=0;at<pending.size();++at){const size_t index=pending[at];result.push_back(value.bodies[index].id);pending.insert(pending.end(),value.children[index].begin(),value.children[index].end());}
    value.active=id;value.active_bodies=std::move(result);
}
Registry parse(const Json& input){
    Json doc=normalize_catalog(input);
    require(doc.is_object(),"document must be an object");
    require(string(doc,"format")=="moonflight-celestial-catalog"&&numeric(doc,"version",0,1,1)==1,"unsupported format/version");
    const auto records=doc.find("bodies");require(records!=doc.end()&&records->is_array()&&!records->empty(),"bodies must be a nonempty array");
    Registry result;result.document=doc;result.bodies.reserve(records->size());result.parent.resize(records->size(),no_parent);result.children.resize(records->size());
    for(const auto& record:*records){
        require(record.is_object(),"each body must be an object");CelestialBody b;
        b.id=string(record,"id");require(valid_id(b.id),"invalid English body id "+b.id);
        require(result.index.emplace(b.id,result.bodies.size()).second,"duplicate body id "+b.id);
        b.name=string(record,"name",b.id);require(!b.name.empty()&&b.name.size()<=1024,"invalid display name for "+b.id);
        b.parent=string(record,"parent");if(!b.parent.empty())require(valid_id(b.parent),"invalid parent id for "+b.id);
        b.galaxy_id=string(record,"galaxyId");b.system_id=string(record,"systemId");b.data_source=string(record,"dataSource");
        b.radius_km=numeric(record,"radiusKm",0,1e-9,1e12);require(b.radius_km>0,"positive radiusKm required for "+b.id);
        b.mu=numeric(record,"muKm3S2",0,1e-24,1e30);require(b.mu>0,"positive muKm3S2 required for "+b.id);
        b.spin_period_s=numeric(record,"rotationPeriodS",0,-1e18,1e18);
        b.atmosphere_km=numeric(record,"atmosphereHeightKm",0,0,1e9);
        b.map_selectable=boolean(record,"mapSelectable",!b.parent.empty());
        b.campaign_enabled=boolean(record,"campaignEnabled",!b.parent.empty());
        b.minimum_orbit_altitude_km=numeric(record,"minimumOrbitAltitudeKm",b.atmosphere_km+std::max(.01,b.radius_km*.002),0,1e12);
        b.default_orbit_altitude_km=numeric(record,"defaultOrbitAltitudeKm",std::max(b.minimum_orbit_altitude_km*2,b.radius_km*.06),0,1e12);
        require(b.default_orbit_altitude_km>=b.minimum_orbit_altitude_km,"default orbit is below minimum on "+b.id);
        if(record.contains("outlineColor")){const auto& color=record.at("outlineColor");require(color.is_array()&&color.size()==3,"outlineColor needs three numeric channels");double* channels[]={&b.color.r,&b.color.g,&b.color.b};for(size_t k=0;k<3;++k){require(color[k].is_number(),"outlineColor must be numeric");*channels[k]=color[k].get<double>();require(std::isfinite(*channels[k])&&*channels[k]>=0&&*channels[k]<=1,"outlineColor outside [0,1]");}}
        b.material_id=string(record,"materialId");b.material_profile_id=string(record,"materialProfileId",b.material_id);require(b.material_id.size()<=256&&b.material_profile_id.size()<=256,"material profile id too long");
        if(const auto visual=record.find("visual");visual!=record.end()){
            require(visual->is_object(),"visual must be an object");
            b.surface_texture_id=string(*visual,"surfaceTexture");b.night_texture_id=string(*visual,"nightTexture");b.cloud_texture_id=string(*visual,"cloudTexture");b.ring_texture_id=string(*visual,"ringTexture");
            b.atmosphere_strength=numeric(*visual,"atmosphereStrength",0,0,1);
            for(const auto spec:std::array<std::pair<const char*,CelestialColor*>,2>{{{"baseColor",&b.base_color},{"atmosphereColor",&b.atmosphere_color}}}){
                const auto color=visual->find(spec.first);if(color==visual->end())continue;require(color->is_array()&&color->size()==3,std::string(spec.first)+" needs three channels");double* channels[]={&spec.second->r,&spec.second->g,&spec.second->b};for(size_t k=0;k<3;++k){require((*color)[k].is_number(),std::string(spec.first)+" must be numeric");*channels[k]=(*color)[k].get<double>();require(std::isfinite(*channels[k])&&*channels[k]>=0&&*channels[k]<=1,std::string(spec.first)+" outside [0,1]");}
            }
        }
        if(!b.parent.empty()){
            const auto orbit=record.find("orbit");require(orbit!=record.end()&&orbit->is_object(),"non-root body needs orbit: "+b.id);
            b.orbit_radius_km=numeric(*orbit,"semiMajorAxisKm",0,1e-9,1e15);require(b.orbit_radius_km>0,"positive semi-major axis required for "+b.id);
            b.eccentricity=numeric(*orbit,"eccentricity",0,0,std::nextafter(1.,0.));
            b.argument_periapsis=numeric(*orbit,"argumentPeriapsisRad",0,-1e12,1e12);
            b.phase0=numeric(*orbit,"meanAnomalyRad",0,-1e12,1e12);b.epoch_s=numeric(*orbit,"epochS",0,-1e15,1e15);
            b.inclination_rad=numeric(*orbit,"inclinationRad",0,-1e3,1e3);b.ascending_node_rad=numeric(*orbit,"ascendingNodeRad",0,-1e3,1e3);
            b.orbit_direction=numeric(*orbit,"direction",1,-1,1);require(b.orbit_direction==1||b.orbit_direction==-1,"orbit direction must be +1 or -1");
            b.orbit_period_s=numeric(*orbit,"periodS",0,1e-9,1e18);
        }else require(!record.contains("orbit"),"root must not define a parent orbit");
        b.soi_radius_km=numeric(record,"soiRadiusKm",0,1e-9,1e15);
        result.bodies.push_back(std::move(b));
    }
    size_t roots=0;std::queue<size_t> ready;
    for(size_t i=0;i<result.bodies.size();++i){auto& b=result.bodies[i];if(b.parent.empty()){++roots;result.root=b.id;ready.push(i);}else{const auto parent=result.index.find(b.parent);require(parent!=result.index.end(),"unknown parent "+b.parent+" for "+b.id);require(parent->second!=i,"self-parent "+b.id);result.parent[i]=parent->second;result.children[parent->second].push_back(i);}}
    require(roots==1,"exactly one inertial root is required");
    while(!ready.empty()){const auto i=ready.front();ready.pop();result.order.push_back(i);auto& b=result.bodies[i];
        if(result.parent[i]==no_parent){b.system=b.id;b.depth=0;b.soi_radius_km=std::numeric_limits<double>::infinity();b.primary=false;}
        else{const auto& parent=result.bodies[result.parent[i]];b.depth=parent.depth+1;b.primary=parent.parent.empty();b.system=b.primary?b.id:parent.system;
            require(b.orbit_radius_km*(1-b.eccentricity)>parent.radius_km+b.radius_km,"orbit intersects its parent: "+b.id);
            if(b.orbit_period_s<=0)b.orbit_period_s=2*PI*std::sqrt(b.orbit_radius_km*b.orbit_radius_km*b.orbit_radius_km/(parent.mu+b.mu));
            require(std::isfinite(b.orbit_period_s)&&b.orbit_period_s>0,"invalid derived orbital period for "+b.id);
            if(b.soi_radius_km<=0)b.soi_radius_km=b.orbit_radius_km*std::pow(b.mu/parent.mu,.4);
            require(std::isfinite(b.soi_radius_km)&&b.soi_radius_km>0,"invalid SOI for "+b.id);
        }
        for(auto child:result.children[i])ready.push(child);
    }
    require(result.order.size()==result.bodies.size(),"parent graph contains a cycle");
    result.default_system=string(doc,"defaultSystem");
    if(result.default_system.empty()){for(const auto& b:result.bodies)if(b.map_selectable){result.default_system=b.id;break;}}
    require(!result.default_system.empty(),"at least one mapSelectable body is required");select_active(result,result.default_system);return result;
}
Registry& registry(){static Registry value=parse(default_celestial_catalog());return value;}
size_t body_index(const Registry& value,const std::string& id){const auto found=value.index.find(id);if(found==value.index.end())throw std::invalid_argument("Unknown celestial body: "+id);return found->second;}
CelestialEphemeris relative(const CelestialBody& b,double t){
    if(b.parent.empty())return {};
    const double rate=b.orbit_direction*2*PI/b.orbit_period_s;
    const double anomaly=std::remainder(b.phase0+rate*(t-b.epoch_s),2*PI);
    double E=anomaly,low=-PI,high=PI;
    for(int attempt=0;attempt<80;++attempt){const double residual=E-b.eccentricity*std::sin(E)-anomaly;if(residual>0)high=E;else low=E;double next=E-residual/(1-b.eccentricity*std::cos(E));if(!(next>low&&next<high)||!std::isfinite(next))next=(low+high)*.5;if(std::abs(residual)<2e-15||std::abs(next-E)<2e-15)break;E=next;}
    const double minor=std::sqrt(1-b.eccentricity*b.eccentricity),a=b.orbit_radius_km;
    const Vec2d position{a*(std::cos(E)-b.eccentricity),a*minor*std::sin(E)};
    const Vec2d velocity=Vec2d{-a*std::sin(E),a*minor*std::cos(E)}*(rate/(1-b.eccentricity*std::cos(E)));
    return {rotate(position,b.argument_periapsis),rotate(velocity,b.argument_periapsis)};
}
// A bounded exact-epoch memo shares ancestor work across physics/map queries.
// It never quantizes time; large catalogs use an on-demand ancestor walk rather
// than allocate a fixed-size world or enforce a fixed body-count ceiling.
struct EpochCache {
    struct Epoch {double t=std::numeric_limits<double>::quiet_NaN();std::vector<CelestialEphemeris> values;std::vector<unsigned char> valid;};
    uint64_t revision=0;size_t next=0,recent=0;std::vector<Epoch> epochs;
};
thread_local EpochCache ephemerides;
double stumpff_c(double z){if(z>1e-7){const double s=std::sqrt(z);return (1-std::cos(s))/z;}if(z<-1e-7){const double s=std::sqrt(-z);return (std::cosh(s)-1)/(-z);}return .5-z/24+z*z/720-z*z*z/40320;}
double stumpff_s(double z){if(z>1e-7){const double s=std::sqrt(z);return (s-std::sin(s))/(s*s*s);}if(z<-1e-7){const double s=std::sqrt(-z);return (std::sinh(s)-s)/(s*s*s);}return 1./6-z/120+z*z/5040-z*z*z/362880;}
}

Json default_celestial_catalog(){return Json::parse(
#include "celestial_bootstrap.inc"
);}
const Json& celestial_catalog_document(){return registry().document;}
uint64_t celestial_catalog_revision(){return registry().revision;}
void load_celestial_catalog(const Json& document){auto next=parse(document);auto& current=registry();if(const auto previous=next.index.find(current.active);previous!=next.index.end()&&next.bodies[previous->second].map_selectable)select_active(next,current.active);require(current.revision!=std::numeric_limits<uint64_t>::max(),"revision exhausted");next.revision=current.revision+1;current=std::move(next);}
void load_celestial_catalog_documents(const Json& base,const std::vector<Json>& extensions){Json merged=base;require(merged.is_object()&&merged.contains("bodies")&&merged["bodies"].is_array(),"base bodies array missing");for(const auto& extension:extensions){require(extension.is_object(),"extension must be an object");const auto format=string(extension,"format");require((format=="moonflight-celestial-extension"||format=="moonflight-celestial-catalog")&&numeric(extension,"version",0,1,1)==1,"unsupported extension format/version");require(extension.contains("bodies")&&extension["bodies"].is_array(),"extension bodies array missing");for(const auto& body:extension["bodies"])merged["bodies"].push_back(body);}load_celestial_catalog(merged);}
void load_celestial_catalog_file(const std::string& path){load_celestial_catalog(read_catalog_file(std::filesystem::u8path(path)));}
size_t load_celestial_catalog_directory(const std::string& directory){
    const std::filesystem::path path=std::filesystem::u8path(directory);if(!std::filesystem::exists(path))return 0;require(std::filesystem::is_directory(path),"extension path is not a directory");std::vector<std::filesystem::path> files;
    for(const auto& item:std::filesystem::directory_iterator(path))if(item.is_regular_file()&&item.path().extension()==".json")files.push_back(item.path());std::sort(files.begin(),files.end());
    if(files.empty())return 0;std::vector<Json> docs;docs.reserve(files.size());for(const auto& file:files)docs.push_back(read_catalog_file(file));const auto count=registry().bodies.size();load_celestial_catalog_documents(celestial_catalog_document(),docs);return registry().bodies.size()-count;
}
std::string celestial_root_id(){return registry().root;}
std::string celestial_default_system(){return registry().default_system;}
const std::vector<CelestialBody>& celestial_bodies(){return registry().bodies;}
const CelestialBody* celestial_body(const std::string& id){const auto& value=registry();const auto found=value.index.find(id);return found==value.index.end()?nullptr:&value.bodies[found->second];}
const CelestialBody& require_celestial_body(const std::string& id){const auto& value=registry();return value.bodies[body_index(value,id)];}
bool celestial_known(const std::string& id){return celestial_body(id)!=nullptr;}
std::string celestial_name(const std::string& id){const auto* b=celestial_body(id);return b?b->name:id;}
CelestialColor celestial_color(const std::string& id){const auto* b=celestial_body(id);return b?b->color:CelestialColor{};}
std::vector<std::string> celestial_children(const std::string& id){const auto& value=registry();const auto found=value.index.find(id);if(found==value.index.end())return {};std::vector<std::string> result;result.reserve(value.children[found->second].size());for(const auto index:value.children[found->second])result.push_back(value.bodies[index].id);return result;}
std::vector<std::string> celestial_map_bodies(){std::vector<std::string> result;for(const auto& b:registry().bodies)if(b.map_selectable)result.push_back(b.id);return result;}
std::vector<std::string> celestial_campaign_bodies(){std::vector<std::string> result;for(const auto& b:registry().bodies)if(b.campaign_enabled&&b.map_selectable&&!b.parent.empty()&&b.soi_radius_km*.8-b.radius_km>=b.minimum_orbit_altitude_km)result.push_back(b.id);return result;}
CelestialEphemeris celestial_relative_ephemeris(const std::string& id,double t){if(!std::isfinite(t))throw std::invalid_argument("Invalid celestial epoch");return relative(require_celestial_body(id),t);}
CelestialEphemeris celestial_ephemeris(const std::string& id,double t){
    if(!std::isfinite(t))throw std::invalid_argument("Invalid celestial epoch");const auto& value=registry();const auto index=body_index(value,id);
    const size_t bytes=value.bodies.size()*(sizeof(CelestialEphemeris)+1);const size_t slots=bytes>8*1024*1024?0:std::min(size_t(16),size_t(8*1024*1024)/std::max(size_t(1),bytes));
    if(!slots){CelestialEphemeris result;for(size_t at=index;at!=no_parent;at=value.parent[at]){const auto state=relative(value.bodies[at],t);result.position=result.position+state.position;result.velocity=result.velocity+state.velocity;}return result;}
    auto& cache=ephemerides;if(cache.revision!=value.revision){cache=EpochCache{};cache.revision=value.revision;cache.epochs.resize(slots);}
    size_t selected=cache.epochs.size();for(size_t offset=0;offset<cache.epochs.size();++offset){const size_t at=(cache.recent+offset)%cache.epochs.size();if(cache.epochs[at].t==t){selected=at;break;}}
    if(selected==cache.epochs.size()){selected=cache.next;cache.next=(cache.next+1)%cache.epochs.size();auto& fresh=cache.epochs[selected];fresh.t=t;fresh.values.resize(value.bodies.size());fresh.valid.assign(value.bodies.size(),0);}cache.recent=selected;
    auto& epoch=cache.epochs[selected];if(epoch.valid[index])return epoch.values[index];
    std::vector<size_t> chain;for(size_t at=index;at!=no_parent&&!epoch.valid[at];at=value.parent[at])chain.push_back(at);
    for(auto it=chain.rbegin();it!=chain.rend();++it){const auto at=*it;auto state=relative(value.bodies[at],t);const auto parent=value.parent[at];if(parent!=no_parent){state.position=state.position+epoch.values[parent].position;state.velocity=state.velocity+epoch.values[parent].velocity;}epoch.values[at]=state;epoch.valid[at]=1;}return epoch.values[index];
}
CelestialEphemeris celestial_relative_ephemeris(const std::string& id,const std::string& reference,double t){auto result=celestial_ephemeris(id,t);const auto origin=celestial_ephemeris(reference,t);result.position=result.position-origin.position;result.velocity=result.velocity-origin.velocity;return result;}
std::vector<Vec2d> celestial_orbit_points(const std::string& id,int samples){const auto& b=require_celestial_body(id);std::vector<Vec2d> points;if(b.parent.empty())return points;samples=std::clamp(samples,16,4096);points.reserve(size_t(samples)+1);for(int n=0;n<=samples;++n){const double E=2*PI*n/samples;points.push_back(rotate({b.orbit_radius_km*(std::cos(E)-b.eccentricity),b.orbit_radius_km*std::sqrt(1-b.eccentricity*b.eccentricity)*std::sin(E)},b.argument_periapsis));}return points;}
double celestial_soi_radius(const std::string& id){const auto* b=celestial_body(id);return b?b->soi_radius_km:0;}
std::string soi_body(double x,double y,double t){
    if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(t))throw std::invalid_argument("Invalid SOI query");const auto& value=registry();size_t selected=body_index(value,value.root);std::vector<size_t> pending=value.children[selected];
    for(size_t next=0;next<pending.size();++next){const auto at=pending[next];const auto& b=value.bodies[at];const auto state=celestial_ephemeris(b.id,t);if(std::hypot(x-state.position.x,y-state.position.y)>b.soi_radius_km)continue;const auto& old=value.bodies[selected];if(b.depth>old.depth||(b.depth==old.depth&&b.soi_radius_km<old.soi_radius_km))selected=at;pending.insert(pending.end(),value.children[at].begin(),value.children[at].end());}return value.bodies[selected].id;
}
std::vector<std::string> soi_chain(const std::string& id){const auto& value=registry();std::vector<std::string> result;for(size_t at=body_index(value,id);at!=no_parent;at=value.parent[at])result.push_back(value.bodies[at].id);std::reverse(result.begin(),result.end());return result;}
bool celestial_frame_known(const std::string& id){return celestial_known(id);}
FrameOrigin celestial_frame_origin(const std::string& id,double t){const auto state=celestial_ephemeris(id,t);return {state.position,state.velocity};}
std::string celestial_frame_parent(const std::string& id){return require_celestial_body(id).parent;}
std::vector<std::string> celestial_system_primaries(){std::vector<std::string> result;for(const auto& b:registry().bodies)if(b.primary&&b.map_selectable)result.push_back(b.id);return result;}
void set_active_celestial_system(const std::string& id){select_active(registry(),id);}
std::string active_celestial_system(){return registry().active;}
const std::vector<std::string>& active_celestial_bodies(){return registry().active_bodies;}
Vec2d earth_heliocentric(double t){return celestial_relative_ephemeris("earth",celestial_root_id(),t).position;}

TransferPlan hohmann_transfer(const std::string& from,const std::string& to,double t){
    TransferPlan plan;plan.from=from;plan.to=to;const auto* origin=celestial_body(from);const auto* target=celestial_body(to);
    if(!origin||!target||!std::isfinite(t)){plan.reason="未知天体或时刻无效";return plan;}
    if(from==to){plan.reason="目标与当前天体相同";return plan;}
    if(origin->parent.empty()||origin->parent!=target->parent){plan.reason="霍曼估计需要两个天体拥有相同的主天体";return plan;}
    if(origin->orbit_direction!=target->orbit_direction){plan.reason="逆向轨道请使用 Lambert 转移规划";return plan;}
    const double mu=require_celestial_body(origin->parent).mu,r1=origin->orbit_radius_km,r2=target->orbit_radius_km,a=(r1+r2)*.5;
    plan.r1_km=r1;plan.r2_km=r2;plan.dv1_ms=(std::sqrt(mu*(2/r1-1/a))-std::sqrt(mu/r1))*1000;plan.dv2_ms=(std::sqrt(mu/r2)-std::sqrt(mu*(2/r2-1/a)))*1000;plan.time_of_flight_s=PI*std::sqrt(a*a*a/mu);
    const double n1=origin->orbit_direction*2*PI/origin->orbit_period_s,n2=target->orbit_direction*2*PI/target->orbit_period_s;const double direction=origin->orbit_direction;
    plan.phase_angle_rad=std::remainder(direction*PI-n2*plan.time_of_flight_s,2*PI);
    const double current=std::remainder(target->argument_periapsis+target->phase0+n2*(t-target->epoch_s)-origin->argument_periapsis-origin->phase0-n1*(t-origin->epoch_s),2*PI),rate=n2-n1;
    if(std::abs(rate)<1e-18){plan.reason="相对角速度为零";return plan;}
    const double period=2*PI/std::abs(rate);plan.departure_s=std::fmod((plan.phase_angle_rad-current)/rate,period);if(plan.departure_s<0)plan.departure_s+=period;
    plan.approximation=origin->eccentricity>1e-12||target->eccentricity>1e-12;plan.reason=plan.approximation?"共面平均圆轨道估计；实际交会使用 Lambert 轨迹":"共面圆轨道霍曼估计";plan.valid=true;return plan;
}
LambertTransfer solve_lambert_transfer(Vec2d departure,Vec2d arrival,double mu,double tof_s,bool prograde){
    LambertTransfer out;out.time_of_flight_s=tof_s;const double r1=departure.length(),r2=arrival.length();
    if(!std::isfinite(r1)||!std::isfinite(r2)||!(r1>0)||!(r2>0)||!std::isfinite(mu)||!(mu>0)||!std::isfinite(tof_s)||!(tof_s>0)){out.reason="转移端点、引力或飞行时间无效";return out;}
    const double cosine=std::clamp(departure.dot(arrival)/(r1*r2),-1.,1.);double angle=std::acos(cosine);const double cross=departure.x*arrival.y-departure.y*arrival.x;
    if((prograde&&cross<0)||(!prograde&&cross>=0))angle=2*PI-angle;
    if(std::abs(std::sin(angle))<1e-9){out.reason="转移角退化，请调整出发时刻或飞行时间";return out;}
    const double A=std::sin(angle)*std::sqrt(r1*r2/(1-cosine));
    auto time_at=[&](double z,double& y){const double C=stumpff_c(z),S=stumpff_s(z);if(!(C>0)||!std::isfinite(C)||!std::isfinite(S))return std::numeric_limits<double>::infinity();y=r1+r2+A*(z*S-1)/std::sqrt(C);if(y<0)return -std::numeric_limits<double>::infinity();const double x=std::sqrt(y/C);return (x*x*x*S+A*std::sqrt(y))/std::sqrt(mu);};
    double low=-4*PI*PI,high=4*PI*PI-1e-6,y=0;while(time_at(low,y)>tof_s&&low>-2500)low*=2;
    if(time_at(low,y)>tof_s||time_at(high,y)<tof_s){out.reason="指定飞行时间没有找到零圈转移解";return out;}
    double z=0,solved=0;bool converged=false;
    for(int iteration=0;iteration<160;++iteration){z=(low+high)*.5;solved=time_at(z,y);if(std::isfinite(solved)&&std::abs(solved-tof_s)<=std::max(1e-6,tof_s*1e-11)){converged=true;break;}if(solved<tof_s)low=z;else high=z;}
    if(!converged){out.reason="Lambert 求解未收敛";return out;}
    solved=time_at(z,y);const double f=1-y/r1,g=A*std::sqrt(y/mu),gdot=1-y/r2;
    if(!std::isfinite(solved)||!std::isfinite(g)||std::abs(g)<1e-12){out.reason="Lambert 转移退化";return out;}
    out.injection_velocity=(arrival-departure*f)/g;out.arrival_velocity=(arrival*gdot-departure)/g;
    if(!std::isfinite(out.injection_velocity.length())||!std::isfinite(out.arrival_velocity.length())){out.reason="Lambert 速度无效";return out;}
    out.valid=true;return out;
}
LambertTransfer lambert_transfer(const std::string& from,const std::string& to,double t,double tof_s){const auto* a=celestial_body(from);const auto* b=celestial_body(to);if(!a||!b||a->parent.empty()||a->parent!=b->parent){LambertTransfer out;out.reason="两个转移天体必须有共同主天体";return out;}const auto r1=celestial_relative_ephemeris(from,a->parent,t),r2=celestial_relative_ephemeris(to,a->parent,t+tof_s);return solve_lambert_transfer(r1.position,r2.position,require_celestial_body(a->parent).mu,tof_s,a->orbit_direction>0);}
}
