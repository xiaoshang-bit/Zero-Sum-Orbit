#include "vls_storage.hpp"
#include "default_fleet.hpp"
#include "panels.hpp"
#include "combat_benchmark.hpp"
#include "ciws_geometry.hpp"
#include "armor_frame.hpp"
#include "collision.hpp"
#include "crew_model.hpp"
#include "part_limits.hpp"
#include "kkv.hpp"
#include "systems.hpp"
#include <chrono>
#include <iomanip>
#include <set>
#include <sstream>
#include <stdexcept>
namespace moonflight {
namespace {
bool live(const Json& p){return !flag(p,"destroyed")&&flag(p,"attached",true);}
Json weapon_options(const Catalog& c){Json out=Json::array();for(const auto& entry:c.parts.items()){const auto& d=entry.value();std::string family=d.contains("laserId")?"laser":d.contains("gunId")?"gun":d.contains("weaponId")?"kkv":"";if(family.empty())continue;const auto key=family=="laser"?"lasers":family=="gun"?"guns":"kkv",field=family=="laser"?"laserId":family=="gun"?"gunId":"weaponId";for(const auto& w:c.weapons.at(key))if(text(w,"id")==text(d,field)){out.push_back({{"partTypeId",entry.key()},{"family",family},{"weaponId",w["id"]},{"rangeKm",number(w,"rangeKm",-1)},{"gimbalMinDeg",number(w,"gimbalMinDeg",-180)},{"gimbalMaxDeg",number(w,"gimbalMaxDeg",180)},{"name",text(d,"name")}});break;}}return out;}
Json find_case(const Catalog& c,const std::string& id){for(const auto& entry:combat_benchmark_cases(c))if(text(entry,"id")==id)return entry;throw std::invalid_argument("Unknown combat benchmark: "+id);}
struct Bounds {double x0=1e30,y0=1e30,x1=-1e30,y1=-1e30;};
Bounds bounds(const Catalog& c,const Json& p,bool armor=true){Bounds b;for(const auto& ring:part_collision_geometry(c,p,armor))for(auto q:ring){b.x0=std::min(b.x0,q.x);b.x1=std::max(b.x1,q.x);b.y0=std::min(b.y0,q.y);b.y1=std::max(b.y1,q.y);}if(!(b.x0<=b.x1&&b.y0<=b.y1))throw std::runtime_error("Benchmark part has no physical geometry");return b;}
void prepare_preset_firing_clearance(const Catalog& c,Json& bp,const std::string& prefix){
    Json preparation={{"protocol","prepared-sensors-and-clear-firing-arcs-v2"},{"partCountBeforeSupports",bp["parts"].size()},{"mountChanges",Json::array()}};
    std::vector<size_t> guns;for(size_t i=0;i<bp["parts"].size();++i)if(text(bp["parts"][i],"typeId")=="gun-railgun-sniper")guns.push_back(i);
    for(size_t ordinal=0;ordinal<guns.size();++ordinal){
        const size_t index=guns[ordinal];Json gun=bp["parts"][index];const Json before={{"x",gun["x"]},{"y",gun["y"]},{"angle",gun["angle"]},{"mirrored",flag(gun,"mirrored")}};
        const double side=number(gun,"y")<0?-1.:1.,mount_x=number(gun,"x");gun["x"]=0.;gun["y"]=0.;gun["angle"]=0.;gun["mirrored"]=side<0;
        const auto& definition=c.definition(gun);const auto& descriptor=ciws_geometry(definition);double obstruction=0,local_muzzle_min=1e30;
        for(const auto& other:bp["parts"]){if(text(other,"typeId")=="gun-railgun-sniper")continue;for(const auto& ring:part_collision_geometry(c,other,true))for(auto q:ring)if(q.x>=mount_x)obstruction=std::max(obstruction,q.y*side);}
        for(int step=0;step<=42;++step){const auto muzzle=ciws_muzzle(definition,descriptor.min_angle+(descriptor.max_angle-descriptor.min_angle)*step/42);local_muzzle_min=std::min(local_muzzle_min,muzzle.y);}
        gun["x"]=mount_x;gun["y"]=side*(obstruction+.60-local_muzzle_min);
        const auto gun_box=bounds(c,gun,false);const double mount_face=side>0?gun_box.y0:gun_box.y1;
        // A real steel stanchion touches both the original centerline spine
        // and the gun's magazine. It is ordinary visible, massive, destructible
        // geometry; no collision exemptions or hidden weld edges are introduced.
        Json support=c.default_part("structural-side-plate",prefix+"-gun-support-"+std::to_string(ordinal));support["plateMaterialId"]="M-06";support["size"]={{"width",std::abs(mount_face)/.96},{"height",.40}};support["x"]=mount_x;support["y"]=mount_face*.5;
        bp["parts"][index]=gun;bp["parts"].push_back(support);
        Json change={{"partId",text(gun,"id")},{"partTypeId",text(gun,"typeId")},{"before",before},{"after",{{"x",gun["x"]},{"y",gun["y"]},{"angle",gun["angle"]},{"mirrored",flag(gun,"mirrored")}}},{"supportId",text(support,"id")},{"supportDryMassKg",number(c.definition(support),"dryMassKg")},{"clearanceM",.60}};
        preparation["mountChanges"].push_back(std::move(change));
    }
    // Validate a 5-cm-wide outgoing corridor at all 43 one-degree mechanical
    // poses against every other real hull, shield and mounting support.
    for(auto& change:preparation["mountChanges"]){const Json* gun=nullptr;for(const auto& p:bp["parts"])if(text(p,"id")==text(change,"partId"))gun=&p;if(!gun)throw std::runtime_error("Prepared weapon disappeared");const auto& d=c.definition(*gun);const auto& g=ciws_geometry(d);int rays=0;
        for(int step=0;step<=42;++step){const double angle=g.min_angle+(g.max_angle-g.min_angle)*step/42,side=flag(*gun,"mirrored")?-1.:1.;auto local=ciws_muzzle(d,angle);local.y*=side;const Vec2d origin=Vec2d{number(*gun,"x"),number(*gun,"y")}+local,direction{std::cos(angle),side*std::sin(angle)},normal{-direction.y,direction.x};const Vec2d a=origin+direction*.025,b=origin+direction*500.;CollisionRing corridor{a+normal*.025,b+normal*.025,b-normal*.025,a-normal*.025};
            for(const auto& other:bp["parts"]){if(text(other,"id")==text(*gun,"id"))continue;for(const auto& ring:part_collision_geometry(c,other,true)){SurfaceContact contact;if(convex_surface_contact(corridor,ring,contact))throw std::runtime_error("Prepared railgun firing corridor is blocked by "+text(other,"id"));}}
            ++rays;
        }change["clearCorridorSamples"]=rays;change["corridorLengthM"]=500.;change["corridorWidthM"]=.05;
    }
    preparation["partCountAfterSupports"]=bp["parts"].size();bp["benchmarkPreparation"]=std::move(preparation);
}
Json prepared_preset_blueprint(const Catalog& c,int index,const std::string& prefix){
    Json bp=instantiate_default_vessel(c.presets.at(index),prefix);bool search=false,tracking=false;
    const size_t source_count=bp["parts"].size();
    for(const auto& part:bp["parts"]){const auto& d=c.definition(part);search=search||number(d,"searchRangeKm")>0;tracking=tracking||number(d,"trackingRangeKm")>0;}
    if(search&&tracking){prepare_preset_firing_clearance(c,bp,prefix);bp=c.normalize_blueprint(bp);if(c.components(bp["parts"]).size()!=1)throw std::runtime_error("Prepared gun supports must have real surface connections");bp["benchmarkPreparation"]["sourcePresetPartCount"]=source_count;bp["benchmarkPreparation"]["connectedComponents"]=1;return bp;}
    const std::string addition=search?"radar-phased-panel":"radar-search-small";const Json original=bp["parts"];int serial=0;
    for(const auto& host:original){const auto& hd=c.definition(host);if(number(hd,search?"searchRangeKm":"trackingRangeKm")<=0)continue;
        const double angle=number(host,"angle");const Vec2d origin{number(host,"x"),number(host,"y")};double top=-1e30;
        const auto host_surface=part_surface_geometry(c,host,false);for(const auto& ring:host_surface)for(auto q:ring)top=std::max(top,rotate(q-origin,-angle).y);
        Json sensor=c.default_part(addition,prefix+"-sensor-"+std::to_string(serial++));sensor["angle"]=angle;double bottom=1e30;
        for(const auto& ring:part_surface_geometry(c,sensor,false))for(auto q:ring)bottom=std::min(bottom,rotate(q,-angle).y);
        bool seated=false;
        for(double inset:{0.,.002,.01}){if(seated)break;for(double offset:{0.,.1,-.1,.2,-.2}){
            const auto center=origin+rotate({offset,top-bottom-inset},angle);sensor["x"]=center.x;sensor["y"]=center.y;
            const auto candidate=part_surface_geometry(c,sensor,false);bool contact=false,overlap=false;
            for(const auto& a:candidate)for(const auto& b:host_surface){SurfaceContact result;if(convex_surface_contact(a,b,result,.001))contact=true;}
            if(!contact)continue;
            for(const auto& other:bp["parts"]){if(text(other,"id")==text(host,"id"))continue;for(const auto& a:candidate)for(const auto& b:part_surface_geometry(c,other,false)){SurfaceContact result;if(convex_surface_contact(a,b,result)&&result.depth>.002)overlap=true;}}
            if(!overlap){seated=true;break;}
        }}
        if(!seated)throw std::runtime_error("Cannot seat complete benchmark sensor on preset "+text(bp,"name"));
        bp["parts"].push_back(std::move(sensor));
    }
    prepare_preset_firing_clearance(c,bp,prefix);bp=c.normalize_blueprint(bp);if(c.components(bp["parts"]).size()!=1)throw std::runtime_error("Prepared benchmark sensors and gun supports must have real surface connections");bp["benchmarkPreparation"]["sourcePresetPartCount"]=source_count;bp["benchmarkPreparation"]["connectedComponents"]=1;return bp;
}
void increment(Json& bucket,const char* key,double value=1){bucket[key]=number(bucket,key)+value;}
Json& data(Simulation& s){return s.settings["combatBenchmark"];}
const Json* instance(const Json& telemetry,const std::string& id){auto p=telemetry.find("private");if(p==telemetry.end())return nullptr;auto m=p->find("weaponInstances");if(m==p->end())return nullptr;auto found=m->find(id);return found==m->end()?nullptr:&*found;}
std::string team(const Simulation& sim,const std::string& owner){const auto& owners=sim.settings.at("combatBenchmark").at("private").at("shipTeams");auto it=owners.find(owner);if(it!=owners.end())return it->get<std::string>();if(const auto* ship=sim.ship(owner))if(ship->faction=="friendly"||ship->faction=="enemy")return ship->faction;return "unknown";}
void count(Simulation& sim,const std::string& owner,const std::string& type,const char* key,double amount=1){auto& cb=data(sim);const auto side=team(sim,owner);increment(cb["teams"][side],key,amount);increment(cb["teams"][side]["weapons"][type],key,amount);increment(cb["weapons"][type],key,amount);increment(cb["perShip"][owner],key,amount);increment(cb["perShip"][owner]["weapons"][type],key,amount);}
Json resources(const Simulation& sim){Json out={{"friendly",Json::object()},{"enemy",Json::object()}};for(const auto& ship:sim.ships){auto t=team(sim,ship.id);if(t=="unknown")continue;for(const auto& p:ship.parts)if(live(p)){auto& b=out[t];increment(b,"fuelKg",number(p,"fuelKg"));increment(b,"chargeWh",number(p,"chargeWh"));increment(b,"health",number(p,"health"));increment(b,"crewAlive",number(p,"crewAlive"));increment(b,"ammo",number(p,"ammo"));increment(b,"liveParts");b["maxTemperatureK"]=std::max(number(b,"maxTemperatureK"),number(p,"temperatureK"));}}return out;}
void record_step(Simulation& sim,double dt){auto& cb=data(sim);increment(cb,"integrationSteps");increment(cb,"observedSimulationSeconds",dt);auto& peak=cb["entityPeaks"];for(auto pair:{std::pair<const char*,double>{"ships",double(sim.ships.size())},{"projectiles",double(sim.projectiles.size())},{"debris",double(sim.debris.size())},{"beams",double(sim.beams.size())}})peak[pair.first]=std::max(number(peak,pair.first),pair.second);int living=0;
    for(const auto& ship:sim.ships)for(const auto& p:ship.parts){living+=live(p);const auto* item=instance(cb,text(p,"id"));if(!item)continue;const auto owner=text(*item,"ownerId"),type=text(*item,"partTypeId");double laser=number(p,"lastLaserPowerW"),gun=number(p,"lastGunPowerW");if(laser>0){count(sim,owner,type,"laserEmissionSamples");count(sim,owner,type,"laserActiveSeconds",dt);count(sim,owner,type,"laserElectricalJ",laser*dt);}if(gun>0)count(sim,owner,type,"gunElectricalJ",gun*dt);auto reason=text(p,"weaponStatus");if(!reason.empty()&&reason!="Firing")increment(cb["blockedStatusSamples"][type],reason.c_str());}
    peak["liveParts"]=std::max(number(peak,"liveParts"),double(living));if(sim.projectiles.size()>0||sim.beams.size()>0)increment(cb,"weaponActiveSimulationSeconds",dt);
    double source_actions=0;for(auto side:{"friendly","enemy"})for(auto field:{"gunShots","kkvLaunches","laserHitSamples"})source_actions+=number(cb["teams"][side],field);
    auto& windows=cb["engagementWindows"];const bool firing=source_actions>number(cb["private"],"previousSourceActions");if(firing)increment(windows,"actualSourceActionSeconds",dt);cb["private"]["previousSourceActions"]=source_actions;
    int originals=0,armed=0;for(const auto& side:cb["initialShipIds"])for(const auto& id:side)if(const auto* ship=sim.ship(id.get<std::string>());ship&&!ship->crashed){++originals;bool has_weapon=false;for(const auto& p:ship->parts)has_weapon=has_weapon||(live(p)&&instance(cb,text(p,"id")));armed+=has_weapon;}
    const int expected=int(number(cb["initial"],"friendlyShips")+number(cb["initial"],"enemyShips"));
    if(originals==expected)increment(windows,"allOriginalShipsAliveSeconds",dt);if(armed==expected)increment(windows,"allOriginalShipsArmedSeconds",dt);
    windows["originalShipsAlive"]=originals;windows["originalShipsArmed"]=armed;windows["expectedOriginalShips"]=expected;
    if(firing){windows["minOriginalShipsArmedWhileFiring"]=std::min(number(windows,"minOriginalShipsArmedWhileFiring",expected),double(armed));windows["maxOriginalShipsArmedWhileFiring"]=std::max(number(windows,"maxOriginalShipsArmedWhileFiring"),double(armed));if(armed==expected)increment(windows,"allOriginalShipsArmedSourceActionSeconds",dt);}
    if(expected==2){if(originals==2)increment(windows,"bothOriginalShipsAliveSeconds",dt);if(armed==2)increment(windows,"bothOriginalShipsArmedSeconds",dt);}
    if(flag(cb,"privateFleet")){
        // Ten initial IDs only. No readiness/sensor query or state clone is
        // performed here; actual discharges and impacts come from real hooks.
        for(const auto* side:{"friendly","enemy"}){
            int alive=0,available=0;for(const auto& id:cb["initialShipIds"][side]){
                const auto* ship=sim.ship(id.get_ref<const std::string&>());if(!ship||ship->crashed)continue;++alive;
                bool weapon=false;const auto permission=ship->runtime.find("aiWeaponPermissions");
                for(const auto& p:ship->parts){const auto* unit=instance(cb,text(p,"id"));if(!unit||!live(p)||!flag(p,"enabled",true))continue;
                    const auto family=text(*unit,"family");if(!flag(ship->runtime,"aiWeaponsEnabled",true)||(permission!=ship->runtime.end()&&permission->is_object()&&!flag(*permission,family,true)))continue;
                    weapon=weapon||family=="laser"||number(p,"ammo")>=1.;
                }available+=weapon;
            }
            windows["aliveBySide"][side]=alive;windows["armedBySide"][side]=available;
        }
        const bool both=number(windows["armedBySide"],"friendly")>0&&number(windows["armedBySide"],"enemy")>0;
        if(both)increment(windows,"bothSidesArmedSeconds",dt);
        if(both&&firing)increment(windows,"bothSidesArmedFiringSeconds",dt);
    }
}
void command_friendlies(Simulation& sim){auto& cb=data(sim);auto& runtime=cb["private"];if(sim.time<number(runtime,"nextFriendlyCommandS"))return;runtime["nextFriendlyCommandS"]=sim.time+.20;
    const bool command_both=flag(cb["case"],"commandBothSides");
    bool continuous_released=!command_both;
    if(command_both){
        continuous_released=cb.contains("continuousReleasedAtS")&&cb["continuousReleasedAtS"].is_number();
        if(!continuous_released){
            bool salvos_ready=true;
            for(auto side:{"friendly","enemy"})for(const auto& required:cb["case"]["requiredSalvoTypes"]){
                const auto type=required.get<std::string>();
                const auto& counters=cb["teams"][side];auto weapons=counters.find("weapons");
                if(weapons==counters.end()||!weapons->contains(type)||number((*weapons)[type],"kkvLaunches")<=0)salvos_ready=false;
            }
            if(salvos_ready){cb["continuousReleasedAtS"]=sim.time;continuous_released=true;}
        }
    }
    std::set<std::string> recipients;for(const auto& side:cb["initialShipIds"])for(const auto& id:side)recipients.insert(id.get<std::string>());
    struct Order{std::string ship,part,type,kind,target;};std::vector<Order> orders;
    // Only classification is shared while orders are collected. Electrical and
    // lock-key query scopes still end per lock call, and all firing/ammunition
    // changes below occur after this capability batch has ended.
    with_capability_queries(sim,[&]{
    for(auto& own:sim.ships)if((own.faction=="friendly"||command_both&&own.faction=="enemy")&&!own.crashed&&recipients.count(own.id)){Ship* nearest=nullptr;double best=1e30;for(auto& other:sim.ships)if((command_both?other.faction==(own.faction=="friendly"?"enemy":"friendly"):other.faction=="enemy")&&!other.crashed){double d=std::hypot(other.state.x-own.state.x,other.state.y-own.state.y);if(d<best){best=d;nearest=&other;}}if(!nearest)continue;
        const std::string target="ship:"+nearest->id;own.target_id=target;if(own.id==sim.player_id)sim.target_id=target;
        increment(cb["commandRecipientCounts"],own.id.c_str());try{radar_lock_target(sim,own.id,target);}catch(const std::exception& error){increment(cb["commandBlockReasons"],error.what());}
        for(auto& p:own.parts)if(live(p)){const auto& d=sim.catalog->definition(p);if(d.contains("gunId")||d.contains("laserId")){if(!continuous_released)continue;bool laser=d.contains("laserId");p[laser?"laserMode":"gunMode"]="manual";p[laser?"laserTargetKey":"gunTargetKey"]=target;if(!flag(p,laser?"laserFiring":"gunFiring"))orders.push_back({own.id,text(p,"id"),text(p,"typeId"),laser?"laser":"gun",target});}
            else if(d.contains("weaponId")&&number(p,"ammo")>0&&sim.time>=number(runtime["nextLaunchS"],text(p,"id"))){std::string selected=target;if(is_vls_definition(d)&&kkv_size_id(d)=="small"){selected.clear();double nearest_range=1e30;for(const auto& threat:sim.projectiles){auto* owner=sim.ship(text(threat,"ownerId"));if(!owner||owner->faction==own.faction||!is_kkv(threat)||text(threat,"status")=="spent"||text(threat,"status")=="expired"||text(threat,"status")=="disabled")continue;if(command_both&&(kkv_size_id(threat)=="small"||owner->faction!=(own.faction=="friendly"?"enemy":"friendly")))continue;auto st=state_from_json(threat.at("state"));double range=std::hypot(st.x-own.state.x,st.y-own.state.y);if(range<nearest_range){nearest_range=range;selected="missile:"+text(threat,"id");}}}if(!selected.empty())orders.push_back({own.id,text(p,"id"),text(p,"typeId"),"kkv",selected});}
        }
    }
    });
    for(const auto& order:orders){increment(cb["commandAttempts"],order.type.c_str());increment(cb["commandRecipientCounts"],order.ship.c_str());try{radar_lock_target(sim,order.ship,order.target);fire_ship_weapon(sim,order.ship,order.kind,order.target,order.part);if(order.kind!="laser"&&order.kind!="gun")runtime["nextLaunchS"][order.part]=sim.time+7.;}catch(const std::exception& error){increment(cb["commandBlockReasons"],error.what());}}
}
std::string fingerprint(const Simulation& sim){Json world=Json::array();for(const auto& ship:sim.ships){Json parts=Json::array();for(const auto& p:ship.parts)parts.push_back({{"id",text(p,"id")},{"health",number(p,"health")},{"ammo",number(p,"ammo")},{"fuelKg",number(p,"fuelKg")},{"chargeWh",number(p,"chargeWh")},{"temperatureK",number(p,"temperatureK")},{"live",live(p)}});world.push_back({{"id",ship.id},{"faction",ship.faction},{"state",state_to_json(ship.state)},{"blueprint",ship.blueprint},{"parts",std::move(parts)}});}uint64_t hash=1469598103934665603ull;for(unsigned char ch:world.dump()){hash^=ch;hash*=1099511628211ull;}std::ostringstream out;out<<std::hex<<std::setw(16)<<std::setfill('0')<<hash;return out.str();}
}
Json combat_benchmark_cases(const Catalog& c){
    const auto options=weapon_options(c);Json out=Json::array(),all=Json::array();double common_distance=2.;
    auto add=[&](std::string id,Json weapon_types,Json support,double distance,int copies,const char* coverage){
        Json salvos=Json::array();for(const auto* list:{&weapon_types,&support})for(const auto& type:*list){const auto& d=c.parts.at(type.get<std::string>());if(d.contains("weaponId"))salvos.push_back(type);}
        out.push_back({{"id",id},{"weaponPartTypes",std::move(weapon_types)},{"supportWeaponPartTypes",std::move(support)},
            {"distanceKm",distance},{"copiesPerWeapon",copies},{"expectedCoverage",coverage},{"commandBothSides",true},
            {"requiredSalvoTypes",std::move(salvos)},{"commandDoctrine","real-tracking-finite-salvo-then-continuous"}});
    };
    for(const auto& w:options){const auto id=text(w,"partTypeId"),family=text(w,"family");all.push_back(id);const double range=number(w,"rangeKm");if(range>0)common_distance=std::min(common_distance,range*.65);
        const bool ciws=is_ciws_definition(c.parts.at(id)),interceptor=id=="vls-small";
        const double distance=ciws?std::min(2.,range*.65):interceptor?.2:family=="kkv"?.25:10.;
        add("single-"+id,Json::array({id}),interceptor?Json::array({"vls-basic"}):Json::array(),distance,1,
            interceptor?"bilateral-real-projectile-interception":"bilateral-fire-and-hit");
    }
    add("mixed-balanced",all,Json::array(),10.,1,"mixed10km-real-range-limits");
    add("mixed-in-range",all,Json::array(),common_distance,1,"every-current-weapon-bilateral-emission");
    add("mixed-extreme",all,Json::array(),common_distance,2,"double-mounted-all-weapons-bounded-live-stress");
    add("mixed-defense",Json::array({"laser-sphere-small","gun-ciws-phalanx","vls-small","vls-basic"}),Json::array(),common_distance,1,"mixed-layered-defense");
    add("ballistic-extreme",Json::array({"gun-ciws-1130","gun-ciws-phalanx","gun-ciws-millennium","gun-ciws-kashtan","gun-railgun-sniper","vls-basic","vls-large-side","vls-small"}),Json::array(),2.,2,"sustained-ballistics-and-live-interception");
    // Keep the public-command saturation workload intact. Its sibling uses
    // exactly the same physical hull, but lets ordinary combat AI choose fire.
    auto ai_ballistic=out.back();ai_ballistic["id"]="ballistic-production-ai";ai_ballistic["hardwareCaseId"]="ballistic-extreme";
    ai_ballistic["productionAI"]=true;ai_ballistic["commandBothSides"]=false;ai_ballistic["requiredSalvoTypes"]=Json::array();
    ai_ballistic["commandDoctrine"]="standard-friendly-proxy-and-enemy-military-ai";ai_ballistic["expectedCoverage"]="unchanged-ballistic-extreme-hardware-production-ai";out.push_back(std::move(ai_ballistic));
    add("ballistic-sustained",Json::array({"gun-ciws-millennium","gun-railgun-sniper","vls-basic","vls-large-side","vls-small"}),Json::array(),2.,1,"sustained-finite-ballistics-and-live-interception");
    Json preset_weapons=Json::array();std::set<std::string> unique_types;
    for(int index:{1,2,5})for(const auto& p:c.presets.at(index).at("parts")){const auto& d=c.definition(p);if(d.contains("laserId")||d.contains("gunId")||d.contains("weaponId"))unique_types.insert(text(p,"typeId"));}
    for(const auto& type:unique_types)preset_weapons.push_back(type);
    for(const auto& specification:{std::pair<const char*,double>{"preset-fleet-10km",10.},{"preset-fleet-close",2.}}){add(specification.first,preset_weapons,Json::array(),specification.second,1,"prepared-default-design-with-complete-sensors-and-clear-gun-arcs");out.back()["presetFleet"]=true;out.back()["presetIndices"]=Json::array({1,2,5});out.back()["productionAI"]=true;out.back()["commandBothSides"]=false;out.back()["requiredSalvoTypes"]=Json::array();out.back()["commandDoctrine"]="standard-friendly-proxy-and-enemy-military-ai";}
    return out;
}
Json combat_benchmark_blueprint(const Catalog& c,const std::string& case_id,const std::string& prefix){auto scene=find_case(c,case_id);if(scene.contains("hardwareCaseId"))return combat_benchmark_blueprint(c,text(scene,"hardwareCaseId"),prefix);if(flag(scene,"presetFleet"))return prepared_preset_blueprint(c,1,prefix);Json weapons=Json::array(),support=Json::array();int serial=0;auto make=[&](const std::string& type){return c.default_part(type,prefix+"-"+std::to_string(serial++));};
    auto crew=make("crew-cabin-long");crew["id"]=prefix+"-root";crew["size"]={{"width",20.},{"height",6.}};crew["crewCount"]=crew_capacity(c.parts.at("crew-cabin-long"),20.,6.);support.push_back(crew);
    for(int i=0;i<2;++i){auto p=make("battery-5kwh");p["size"]={{"width",4.},{"height",2.}};p["chargeWh"]=number(c.definition(p),"capacityWh");support.push_back(p);}
    for(int i=0;i<3;++i)support.push_back(make("generator-fission-500"));
    for(int i=0;i<8;++i){auto p=make("radiator-panel");p["size"]={{"width",12.},{"height",8.}};p["thermalCircuit"]=i<6?"high":"low";p["radiatorMaterialId"]="nb-zr";support.push_back(p);}
    for(const auto& type:{"radar-search-large","radar-phased-large","antenna-comm-medium"})support.push_back(make(type));
    auto tank=make("tank-small");tank["fuelId"]="liquid-hydrazine";tank["tankModel"]="capsule";tank["tankMaterial"]="metal";tank["fuelKg"]=number(c.definition(tank),"capacityKg");support.push_back(tank);
    for(int i=0;i<4;++i){auto p=make("rcs-hydrazine-180mm");p["rcsDirectionCount"]=3;p["angle"]=i%2?PI:0;support.push_back(p);}
    Json selected=scene["weaponPartTypes"];for(const auto& id:scene["supportWeaponPartTypes"])selected.push_back(id);
    for(const auto& value:selected)for(int copy=0;copy<int(number(scene,"copiesPerWeapon",1));++copy){auto p=make(value.get<std::string>());const auto& d=c.definition(p);if(text(scene,"id")=="ballistic-extreme"&&is_ciws_definition(d)){p["ciwsAmmoCapacity"]=std::min(number(d,"maxCapacityRounds"),number(d,"capacityRounds")*2);p["ammo"]=p["ciwsAmmoCapacity"];}if(d.contains("weaponId")){const int slots=std::min(4,vls_storage_capacity(d,p));p["cellCount"]=slots;p["ammo"]=slots;p["ammoSlots"]=Json::array();for(int i=0;i<slots;++i)p["ammoSlots"].push_back(true);p["angle"]=-PI/2;if(kkv_warhead_id(p)=="nuclear")p["burstDistanceKm"]=.1;}
        else{auto key=d.contains("laserId")?"lasers":"guns",field=d.contains("laserId")?"laserId":"gunId";for(const auto& w:c.weapons.at(key))if(text(w,"id")==text(d,field)){p["angle"]=-.5*(number(w,"gimbalMinDeg")+number(w,"gimbalMaxDeg"))*PI/180;break;}}weapons.push_back(p);}
    auto stack=[&](Json& list){double height=0;for(const auto& p:list){auto b=bounds(c,p);height+=b.y1-b.y0+.10;}double cursor=-height*.5;for(auto& p:list){auto b=bounds(c,p);p["y"]=cursor-b.y0;cursor+=b.y1-b.y0+.10;}return height;};double height=std::max(stack(support),stack(weapons))+1;
    auto spine=make("structural-side-plate");spine["size"]={{"width",1.},{"height",1.2}};spine["plateMaterialId"]="MAT-025";
    spine["armor"]=Json::array();for(int layer=0;layer<8;++layer)spine["armor"].push_back({{"id","s"+std::to_string(layer)},{"materialId","MAT-025"},{"thicknessMm",50.},{"gapMm",0.}});
    // Size from the solid physical plate, then weld to its measured faces.
    // Artwork margins must never become stand-off gaps or shorten the spine
    // below the outermost small RCS. Each contact is an actual zero-gap SAT
    // surface, without changing the ordinary connectivity/collision rules.
    auto unit=bounds(c,spine,false);const double nominal_length=height/(unit.y1-unit.y0);const int segments=std::max(1,int(std::ceil(nominal_length/90.)));spine["size"]["width"]=nominal_length/segments;auto face=bounds(c,spine,false);
    Json parts=Json::array();const int columns=(text(scene,"id")=="ballistic-extreme"||text(scene,"id")=="ballistic-sustained")?3:1;const double pitch=face.x1-face.x0;for(int col=0;col<columns;++col)for(int i=0;i<segments;++i){auto piece=spine;piece["id"]=prefix+"-spine-"+std::to_string(col)+"-"+std::to_string(i);piece["x"]=(col-(columns-1)*.5)*pitch;piece["y"]=-height/2+i*height/segments-face.y0;parts.push_back(std::move(piece));}face.x0-=(columns-1)*.5*pitch;face.x1+=(columns-1)*.5*pitch;
    auto seat=[&](Json& list,bool right){for(auto& p:list){auto b=bounds(c,p);p["x"]=number(p,"x")+(right?face.x1-b.x0:face.x0-b.x1);}};seat(support,false);seat(weapons,true);
    for(auto p:support)parts.push_back(std::move(p));for(auto p:weapons)parts.push_back(std::move(p));
    // Structural placement uses the bare hull's actual mounting geometry. The
    // protective shell may overlap its support envelope but must never be the
    // only structural bridge between the controller and the spine.
    for(const auto& host:support)if(text(host,"typeId")=="crew-cabin-long"||text(host,"typeId")=="generator-fission-500"){
        auto frame=c.default_part("armor-frame",prefix+"-shell-"+std::to_string(parts.size()));fit_armor_frame(c,frame,host);
        frame["armor"]=Json::array({{{"id","a-steel"},{"materialId","M-06"},{"thicknessMm",50.},{"gapMm",0.}},{{"id","a-back"},{"materialId","M-14"},{"thicknessMm",40.},{"gapMm",0.}}});parts.push_back(std::move(frame));
    }
    auto bp=c.normalize_blueprint({{"name","Combat "+case_id},{"rootId",prefix+"-root"},{"parts",parts}});if(bp["parts"].size()>MAX_BLUEPRINT_PARTS||c.components(bp["parts"]).size()!=1)throw std::runtime_error("Combat benchmark requires one legal connected bounded hull");return bp;
}
void setup_combat_benchmark(Simulation& sim,const std::string& case_id,uint32_t seed,int ships_per_side){if(ships_per_side<1||ships_per_side>10)throw std::invalid_argument("Combat ships per side must be1..10");auto scene=find_case(*sim.catalog,case_id);const bool command_both=flag(scene,"commandBothSides");sim.systems_step={};sim.settings=Json::object();auto initial=combat_benchmark_blueprint(*sim.catalog,case_id,"p-bench-f0");sim.reset(initial,false);const Ship template_ship=*sim.player();std::vector<Ship> preset_templates;
    if(flag(scene,"presetFleet")){preset_templates.push_back(template_ship);for(int index:{2,5}){Simulation prepared(sim.catalog);prepared.reset(prepared_preset_blueprint(*sim.catalog,index,"p-bench-f0"),false);preset_templates.push_back(*prepared.player());}}
    sim.ships.clear();sim.ships.reserve(2*ships_per_side);sim.projectiles=sim.debris=sim.beams=sim.events=Json::array();sim.time=0;sim.rng_state=seed;sim.next_id=1;sim.warp=1;sim.paused=false;sim.difficulty="normal";sim.mode="hold";sim.engine_latched=sim.fire_latched=sim.executing=false;sim.settings["realtimeBudget"]=false;
    sim.settings["combatBenchmark"]={{"caseId",case_id},{"seed",seed},{"initial",{{"friendlyShips",ships_per_side},{"enemyShips",ships_per_side},{"distanceKm",scene["distanceKm"]}}},{"case",scene},{"teams",{{"friendly",Json::object()},{"enemy",Json::object()}}},{"weapons",Json::object()},{"perShip",Json::object()},{"entityPeaks",Json::object()},{"controllerModel",{{"friendly","benchmark commander via public radar/fire APIs"},{"enemy","standard military AI"}}},{"private",{{"shipTeams",Json::object()},{"weaponInstances",Json::object()},{"projectileSources",Json::object()},{"nextLaunchS",Json::object()}}}};
    {auto& cb=data(sim);cb["geometryProtocolRevision"]="physical-segmented-spine-v6-vls-openings";cb["controllerProtocolRevision"]="initial-fleet-only-v3";cb["commandRecipientPolicy"]="initial-ship-ids-only";cb["targetSelectionPolicy"]="nearest-opposing-uncrashed-hull";cb["initialShipIds"]={{"friendly",Json::array()},{"enemy",Json::array()}};cb["commandRecipientCounts"]=Json::object();}
    if(flag(scene,"productionAI")){auto& cb=data(sim);if(flag(scene,"presetFleet"))cb["geometryProtocolRevision"]="prepared-sensors-clear-gun-arcs-v2";cb["controllerProtocolRevision"]="production-ai-fleet-v1";cb["commandRecipientPolicy"]="no-benchmark-orders";cb["targetSelectionPolicy"]="production-sensor-tracks-and-combat-doctrine";cb["controllerModel"]={{"friendly","standard friendly AI proxy"},{"enemy","standard military AI"}};cb["productionAIEnabled"]={{"friendly",Json::array()},{"enemy",Json::array()}};}
    if(command_both){auto& cb=data(sim);cb["commandBothSides"]=true;cb["controllerModel"]["enemy"]="benchmark commander via public radar/fire APIs; standard combat AI disabled";cb["commandDoctrine"]=scene["commandDoctrine"];cb["continuousReleasedAtS"]=nullptr;}
    auto base=circular_state("earth",400,0);for(int side=0;side<2;++side)for(int row=0;row<ships_per_side;++row){auto prefix=std::string("p-bench-")+(side?"e":"f")+std::to_string(row),faction=std::string(side?"enemy":"friendly");auto ship=preset_templates.empty()?template_ship:preset_templates.at(row%preset_templates.size());std::map<std::string,std::string> part_ids;size_t generated=0;
        for(const auto& p:ship.parts){auto id=text(p,"id");part_ids[id]=id==ship.id?prefix+"-root":id.rfind("p-bench-f0",0)==0?prefix+id.substr(std::string("p-bench-f0").size()):prefix+"-derived-"+std::to_string(generated++);}
        // Panel leaf IDs are derived hashes of their group. Obtain new IDs
        // through the production expander before remapping all references.
        for(const auto& p:ship.parts)if(is_panel_leaf(p)&&number(p.at("cppPanelLeaf"),"index")==0){
            const auto& meta=p.at("cppPanelLeaf");const auto group=text(meta,"groupId");Json root=p;root.erase("cppPanelLeaf");root["id"]=part_ids.at(group);root["panelCount"]=meta.at("count");
            const auto leaves=expand_panel_parts(*sim.catalog,Json::array({root}));
            for(const auto& old:ship.parts)if(is_panel_leaf(old)&&text(old.at("cppPanelLeaf"),"groupId")==group)part_ids[text(old,"id")]=text(leaves.at(int(number(old.at("cppPanelLeaf"),"index"))),"id");
        }
        auto rename=[&](const std::string& id){auto found=part_ids.find(id);return found!=part_ids.end()?found->second:id;};
        std::function<void(Json&)> remap=[&](Json& value){if(value.is_string()){value=rename(value.get_ref<const std::string&>());}else if(value.is_array()){for(auto& item:value)remap(item);}else if(value.is_object()){Json mapped=Json::object();for(auto& item:value.items()){auto child=item.value();remap(child);mapped[rename(item.key())]=std::move(child);}value=std::move(mapped);}};
        remap(ship.parts);remap(ship.blueprint);remap(ship.connections);remap(ship.runtime);ship.id=prefix+"-root";data(sim)["initialShipIds"][faction].push_back(ship.id);ship.blueprint["rootId"]=ship.id;for(auto& edge:ship.connections)for(auto& id:edge)id=rename(id.get<std::string>());ship.faction=faction;ship.ai=false;ship.state=base;ship.state.x+=(side?1:-1)*number(scene,"distanceKm")*.5;ship.state.y+=(row-(ships_per_side-1)*.5)*.25;ship.state.vy+=(row-(ships_per_side-1)*.5)*.000001;ship.state.theta=ship.hold_angle=side?PI:0;ship.runtime["mode"]="hold";ship.runtime["origin"]="combat-benchmark";ship.runtime["combatAI"]={{"eligible",side!=0},{"shipClass","military"}};if(command_both){
        // Manual enemy command authorization uses ship.ai. Retain that
        // permission for the enemy crew while disabling the standard AI at its
        // eligibility gate; every actual order comes from the public commander.
        ship.ai=side!=0;ship.runtime["combatAI"]["eligible"]=false;ship.runtime["combatAI"]["active"]=false;ship.runtime["autonomous"]=false;
    }if(!side&&row==0)sim.player_id=ship.id;auto& cb=data(sim);cb["private"]["shipTeams"][ship.id]=faction;cb["perShip"][ship.id]={{"faction",faction},{"initialPartCount",ship.parts.size()},{"designName",ship.name},{"presetIndex",preset_templates.empty()?-1:std::array<int,3>{1,2,5}.at(row%3)},{"preparedSensorAddition",preset_templates.empty()?"none":row%3==0?"2 radar-phased-panel":"2 radar-search-small"}};if(!preset_templates.empty())cb["perShip"][ship.id]["preparation"]=ship.blueprint.value("benchmarkPreparation",Json::object());for(const auto& p:ship.parts){const auto& d=sim.catalog->definition(p);if(d.contains("laserId")||d.contains("gunId")||d.contains("weaponId"))cb["private"]["weaponInstances"][text(p,"id")]={{"ownerId",ship.id},{"partTypeId",text(p,"typeId")},{"initialAmmo",number(p,"ammo")}};}sim.ships.push_back(std::move(ship));}
    update_systems(sim,0);for(auto& ship:sim.ships)sim.refresh_ship_stats(ship);if(!command_both)for(auto& ship:sim.ships){if(ship.faction=="enemy"){set_enemy_ai(sim,"ship:"+ship.id,true);if(flag(scene,"productionAI"))data(sim)["productionAIEnabled"]["enemy"].push_back(ship.id);}else if(flag(scene,"productionAI")){set_friendly_ai_proxy(sim,ship.id,true);data(sim)["productionAIEnabled"]["friendly"].push_back(ship.id);}}sim.target_id="ship:p-bench-e0-root";data(sim)["resources"]["initial"]=resources(sim);data(sim)["initialStateFingerprint"]=fingerprint(sim);
    sim.systems_step=[](Simulation& world,double dt){
        const bool profile=flag(world.settings,"profileCombatSystems");std::chrono::steady_clock::time_point first,command_done,systems_done;
        if(profile){world.settings.erase("combatQueryProfile");first=std::chrono::steady_clock::now();}
        if(dt>0&&!flag(data(world)["case"],"productionAI"))command_friendlies(world);
        Json query_profile;if(profile){command_done=std::chrono::steady_clock::now();query_profile=world.settings.value("combatQueryProfile",Json::object());world.settings.erase("combatQueryProfile");}
        update_systems(world,dt);
        if(profile)systems_done=std::chrono::steady_clock::now();
        if(dt>0)record_step(world,dt);
        if(profile){auto last=std::chrono::steady_clock::now();auto& metrics=world.settings["lastSystemsPerformanceMs"];metrics["profile.commanderMs"]=std::chrono::duration<double,std::milli>(command_done-first).count();metrics["profile.recordStepMs"]=std::chrono::duration<double,std::milli>(last-systems_done).count();for(const auto& value:query_profile.items())metrics["profile.commander."+value.key()]=value.value();}
    };
}
void begin_private_fleet_measurement(Simulation& sim,const Json& request){
    if(!sim.paused||sim.warp!=1||sim.time!=0||!sim.projectiles.empty()||!sim.beams.empty()||!sim.debris.empty())throw std::invalid_argument("Private fleet measurement requires paused pristine x1 world at t=0");
    const auto mode=text(request,"mode");if(mode!="mixed"&&mode!="static"&&mode!="kkv"&&mode!="laser")throw std::invalid_argument("Invalid private fleet mode");
    const auto initial_fingerprint=fingerprint(sim);Json cb={{"caseId",text(request,"caseId")},{"privateFleet",true},{"inputAudit",request},{"case",{{"productionAI",true}}},{"initial",{{"friendlyShips",0},{"enemyShips",0},{"distanceKm",number(request,"distanceKm")}}},{"initialShipIds",{{"friendly",Json::array()},{"enemy",Json::array()}}},{"teams",{{"friendly",Json::object()},{"enemy",Json::object()}}},{"weapons",Json::object()},{"perShip",Json::object()},{"entityPeaks",Json::object()},{"private",{{"shipTeams",Json::object()},{"weaponInstances",Json::object()},{"projectileSources",Json::object()}}},{"timeline",Json::array()},{"controllerProtocolRevision","loaded-production-ai-fire-permissions-v1"},{"armedDefinition","uncrashed original hull; intact enabled allowed weapon with ammunition (laser has no ammunition). Lock, power, heat and control may still prevent firing; only real events prove activity."}};
    for(const auto& ship:sim.ships){if(ship.faction!="friendly"&&ship.faction!="enemy")throw std::invalid_argument("Private fleet contains unexpected faction");
        cb["initialShipIds"][ship.faction].push_back(ship.id);increment(cb["initial"],ship.faction=="friendly"?"friendlyShips":"enemyShips");cb["private"]["shipTeams"][ship.id]=ship.faction;
        cb["perShip"][ship.id]={{"faction",ship.faction},{"initialPartCount",ship.parts.size()},{"aiEnabled",ship.ai},{"permissions",ship.runtime.value("aiWeaponPermissions",Json::object())}};
        for(const auto& p:ship.parts){const auto& d=sim.catalog->definition(p);const char* family=d.contains("laserId")?"laser":d.contains("gunId")?"gun":d.contains("weaponId")?"kkv":"";if(*family)cb["private"]["weaponInstances"][text(p,"id")]={{"ownerId",ship.id},{"partTypeId",text(p,"typeId")},{"family",family},{"initialAmmo",number(p,"ammo")}};}
    }
    const int expected=int(number(request,"shipsPerSide",5));if(number(cb["initial"],"friendlyShips")!=expected||number(cb["initial"],"enemyShips")!=expected)throw std::invalid_argument("Private fleet body count differs from audited request");
    sim.settings["combatBenchmark"]=std::move(cb);data(sim)["resources"]["initial"]=resources(sim);data(sim)["initialStateFingerprint"]=initial_fingerprint;
    data(sim)["measurementStartSimulationTime"]=sim.time;record_step(sim,0);data(sim)["integrationSteps"]=0;
    sim.systems_step=[](Simulation& world,double dt){update_systems(world,dt);if(dt>0)record_step(world,dt);};
}
void combat_benchmark_record_event(Simulation& sim,const char* type,const Json& event){if(!sim.settings.contains("combatBenchmark"))return;auto& cb=data(sim);std::string owner=text(event,"ownerId"),part_type;auto& sources=cb["private"]["projectileSources"];const auto* item=instance(cb,text(event,"partId"));if(item){owner=text(*item,"ownerId");part_type=text(*item,"partTypeId");}auto source_id=text(event,"projectileId");if(source_id.empty())source_id=text(event,"id");if(sources.contains(source_id)){owner=text(sources[source_id],"ownerId");part_type=text(sources[source_id],"partTypeId");}else if(sources.contains(text(event,"sourceProjectileId"))){auto& source=sources[text(event,"sourceProjectileId")];owner=text(source,"ownerId");part_type=text(source,"partTypeId");}
    // A fragment's first contact/retirement resolves its immediate parent.
    // Retain that attribution so a later generation still belongs to the
    // original firing weapon rather than the component it happens to strike.
    if(!source_id.empty()&&!part_type.empty()&&!sources.contains(source_id)&&sources.contains(text(event,"sourceProjectileId")))sources[source_id]={{"ownerId",owner},{"partTypeId",part_type}};
    std::string action=type;if(action=="gun-shot"||action=="kkv-launch"){sources[source_id]={{"ownerId",owner},{"partTypeId",part_type}};count(sim,owner,part_type,action=="gun-shot"?"gunShots":"kkvLaunches");}
    else if(action=="laser-hit"){count(sim,owner,part_type,"laserHitSamples");count(sim,owner,part_type,"laserAbsorbedJ",number(event,"absorbedJ"));auto target=text(event,"targetId");std::string target_team=team(sim,target);if(target_team=="unknown"&&sources.contains(target))target_team=team(sim,text(sources[target],"ownerId"));if(target_team!="unknown"&&target_team!=team(sim,owner))count(sim,owner,part_type,"enemyLaserAbsorbedJ",number(event,"absorbedJ"));}
    else if(action=="kinetic-hit"){
        count(sim,owner,part_type,"kineticHits");count(sim,owner,part_type,"kineticDepositedJ",number(event,"depositedEnergyJ"));auto t=team(sim,text(event,"shipId"));if(t!="unknown"&&t!=team(sim,owner))count(sim,owner,part_type,"enemyKineticHits");
        if(event.contains("projectileIntegrityBefore")){
            auto& impacts=cb["ballisticImpacts"];increment(impacts,"contacts");
            for(const auto* key:{"energyJ","depositedEnergyJ","residualKineticJ","fragmentPackets","fragmentMassKg"})increment(impacts,key,number(event,key));
            for(const auto* key:{"ricochet","penetrated","projectileFragmented","projectilePowdered"})if(flag(event,key))increment(impacts,key);
            const double before=number(event,"projectileIntegrityBefore"),after=number(event,"projectileIntegrityAfter");
            impacts["maxIntegrityIncrease"]=std::max(number(impacts,"maxIntegrityIncrease"),after-before);
            if(!std::isfinite(before)||!std::isfinite(after)||before<0||before>1||after<0||after>1||after>before+1e-12)increment(impacts,"invalidIntegritySamples");
            auto& examples=impacts["examples"];if(examples.is_null())examples=Json::array();if(examples.size()<24){auto sample=event;sample["sourceOwnerId"]=owner;sample["sourcePartTypeId"]=part_type;examples.push_back(std::move(sample));}
        }
    }
    else if(action=="payload-burst")count(sim,owner,part_type,"payloadBursts");
    else if(action=="projectile-intercept")count(sim,owner,part_type,"projectileIntercepts");
    else if(action=="ballistic-retired"){
        count(sim,owner,part_type,"ballisticRetirements");auto& lifetime=cb["ballisticLifecycle"];const auto reason=text(event,"reason","unknown"),kind=text(event,"kind","unknown");
        increment(lifetime,"retired");increment(lifetime["byReason"],reason.c_str());increment(lifetime["byKind"],kind.c_str());increment(lifetime,"ageSumS",number(event,"ageS"));increment(lifetime,"contactCountSum",number(event,"contacts"));
        lifetime["maxAgeS"]=std::max(number(lifetime,"maxAgeS"),number(event,"ageS"));if(number(event,"contacts")>0)increment(lifetime,"retiredAfterContact");
        auto& examples=lifetime["examples"];if(examples.is_null())examples=Json::array();if(examples.size()<24){auto sample=event;sample["sourceOwnerId"]=owner;sample["sourcePartTypeId"]=part_type;examples.push_back(std::move(sample));}
    }
    else if(action=="nuclear-hit"){count(sim,owner,part_type,"nuclearPartHits");count(sim,owner,part_type,"nuclearAbsorbedJ",number(event,"absorbedJ"));auto t=team(sim,text(event,"targetShipId"));if(t!="unknown"&&t!=team(sim,owner)){count(sim,owner,part_type,"nuclearEnemyPartHits");count(sim,owner,part_type,"nuclearEnemyAbsorbedJ",number(event,"absorbedJ"));}}
    if(flag(cb,"privateFleet")&&action!="ballistic-retired"){
        const auto actual_type=text(event,"type",action);const double when=number(event,"time",sim.time);
        auto& first=cb["firstEventSimulationTime"];if(!first.contains(action))first[action]=when;
        cb["lastEventSimulationTime"][action]=when;
        if(action=="payload-burst"&&actual_type=="nuclear-burst"){count(sim,owner,part_type,"nuclearBursts");if(!first.contains("nuclear-burst"))first["nuclear-burst"]=when;}
        const auto definition=sim.catalog->parts.find(part_type);if(action=="kinetic-hit"&&definition!=sim.catalog->parts.end()&&definition->contains("weaponId"))count(sim,owner,part_type,"kkvImpacts");
        auto& timeline=cb["timeline"];if(timeline.size()<20000)timeline.push_back({{"timeS",when},{"type",action},{"physicalEventType",actual_type},{"ownerId",owner},{"ownerFaction",team(sim,owner)},{"partTypeId",part_type},{"projectileId",source_id},{"targetId",text(event,"targetId",text(event,"shipId",text(event,"targetShipId")))},{"physicalContact",action=="kinetic-hit"},{"energyDepositedJ",number(event,"depositedEnergyJ",number(event,"absorbedJ"))}});else increment(cb,"timelineDroppedEvents");
    }
}
void combat_benchmark_step(Simulation& sim,double seconds){if(!sim.settings.contains("combatBenchmark"))throw std::logic_error("Combat benchmark is not set up");if(!std::isfinite(seconds)||seconds<=0)throw std::invalid_argument("Positive combat benchmark step required");double before=sim.time;auto started=std::chrono::steady_clock::now();sim.advance(seconds);double elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-started).count();increment(data(sim),"coreWallSeconds",elapsed);if(std::abs(sim.time-before-seconds)>1e-7||sim.paused||sim.physics_limited)throw std::runtime_error("Combat benchmark dropped requested simulation time");}
Json combat_benchmark_summary(const Simulation& sim){if(!sim.settings.contains("combatBenchmark"))return Json::object();Json out=sim.settings.at("combatBenchmark");out.erase("private");out["simulationSeconds"]=sim.time;out["paused"]=sim.paused;out["warp"]=sim.warp;out["realtimeBudget"]=flag(sim.settings,"realtimeBudget",true);out["resources"]["current"]=resources(sim);out["stateFingerprint"]=fingerprint(sim);out["current"]={{"ships",sim.ships.size()},{"projectiles",sim.projectiles.size()},{"debris",sim.debris.size()},{"beams",sim.beams.size()}};Json inventory=Json::array();for(const auto& ship:sim.ships){Json weapons=Json::array();for(const auto& p:ship.parts){const auto* entry=instance(sim.settings.at("combatBenchmark"),text(p,"id"));if(entry)weapons.push_back({{"partId",text(p,"id")},{"partTypeId",text(p,"typeId")},{"initialAmmo",number(*entry,"initialAmmo")},{"remainingAmmo",number(p,"ammo")},{"health",number(p,"health")},{"temperatureK",number(p,"temperatureK")},{"status",text(p,"weaponStatus")}});}inventory.push_back({{"id",ship.id},{"faction",ship.faction},{"crashed",ship.crashed},{"parts",ship.parts.size()},{"weapons",std::move(weapons)},{"aiEnabled",ship.ai},{"friendlyAIProxyEnabled",friendly_ai_proxy_enabled(ship)},{"combatAI",ship.runtime.value("combatAI",Json::object())}});}out["fleet"]=std::move(inventory);
    // Final diagnostics only: keep the complete flight state so a long run
    // without contact can be investigated rather than declared successful.
    out["projectileFlightStates"]=sim.projectiles;return out;}
}
