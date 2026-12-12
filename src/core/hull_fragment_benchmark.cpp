#include "hull_fragment_benchmark.hpp"
#include "fragment_benchmark.hpp"
#include "collision.hpp"
#include "debris.hpp"
#include "systems.hpp"
#include "armor_frame.hpp"
#include "tank_materials.hpp"
#include <set>
#include <map>
#include <limits>
namespace moonflight {
namespace {
struct Box {double l=INFINITY,r=-INFINITY,b=INFINITY,t=-INFINITY;};
Box box(const CollisionGeometry& geometry){Box b;for(const auto& ring:geometry)for(auto p:ring){b.l=std::min(b.l,p.x);b.r=std::max(b.r,p.x);b.b=std::min(b.b,p.y);b.t=std::max(b.t,p.y);}return b;}
Box surface(const Catalog& c,const Json& p){return box(part_surface_geometry(c,p,true));}
void include(Box& b,const Box& x){b.l=std::min(b.l,x.l);b.r=std::max(b.r,x.r);b.b=std::min(b.b,x.b);b.t=std::max(b.t,x.t);}
Json jb(Box b){return {{"left",b.l},{"right",b.r},{"bottom",b.b},{"top",b.t}};}
void require(bool ok,const std::string& why){if(!ok)throw std::runtime_error(why);}
Json design(Json parts){return {{"name","Connected 1000-part fracture assembly"},{"rootId","p-hull-receiver-0"},{"parts",std::move(parts)}};}
struct Layout {Json blueprint,report,primary_ids=Json::object(),receiver_ids=Json::object();};
Layout build_layout(Catalog& c,bool same){
    Layout out;std::vector<Json> primary;Json excluded=Json::array();
    if(!same)for(const auto& item:c.parts.items()){
        auto p=c.default_part(item.key(),"temporary");if(is_armor_frame(p)){excluded.push_back(item.key());continue;}
        const auto& d=c.definition(p);if(text(d,"category")=="engine")p["angle"]=-PI*.5;
        primary.push_back(std::move(p));
    }
    const auto& materials=tank_material_options();size_t v=0;
    while(primary.size()<500){
        auto p=c.default_part("tank-medium","temporary");
        if(!same){p["size"]={{"width",4*(.95+.005*(v%29))},{"height",2.5*(.92+.005*((v/29)%17))}};p["tankMaterial"]=materials[(v/(29*17))%materials.size()]["id"];++v;}
        primary.push_back(std::move(p));
    }
    // Two ordinary tanks mount on the two columns' outward lateral faces.
    Json left_extra=primary.back();primary.pop_back();Json right_extra=primary.back();primary.pop_back();
    std::stable_sort(primary.begin(),primary.end(),[&](const Json& a,const Json& b){const auto x=surface(c,a),y=surface(c,b);return x.t-x.b<y.t-y.b;});
    std::vector<Box> bb;for(const auto& p:primary)bb.push_back(surface(c,p));
    std::vector<size_t> rows(18,28);rows[16]=rows[17]=25;
    std::vector<double> row_widths,row_heights;
    size_t next=0;double width=0;
    for(auto count:rows){double w=0,h=0;for(size_t k=0;k<count;++k){const auto& b=bb[next++];w+=std::max(4.,b.r-b.l+.04)+.002;h=std::max(h,b.t-b.b);}w-=.002;row_widths.push_back(w);row_heights.push_back(h);width=std::max(width,w);}
    Json parts=Json::array(),mounts=Json::array();next=0;double y=0,last_y=0;
    for(size_t row=0;row<rows.size();++row){double x=0;const double add=(width-row_widths[row])/double(rows[row]);
        for(size_t k=0;k<rows[row];++k){const auto b=bb[next];const double w=std::max(4.,b.r-b.l+.04)+add;
            const auto rid="p-hull-receiver-"+std::to_string(next),pid="p-hull-primary-"+std::to_string(next);
            auto receiver=c.default_part("tank-medium",rid);receiver["size"]={{"width",w},{"height",2.5}};receiver["x"]=x+w*.5;receiver["y"]=y;
            auto p=primary[next];p["id"]=pid;p["x"]=x+w*.5-(b.l+b.r)*.5;p["y"]=y+1.25+.002-b.b;
            parts.push_back(std::move(receiver));parts.push_back(std::move(p));out.receiver_ids[rid]=true;out.primary_ids[pid]=true;
            mounts.push_back({{"primary",pid},{"receiver",rid}});x+=w+.002;++next;
        }
        last_y=y;y+=2.5+row_heights[row]+.012;
    }
    const double column_length=last_y+2.5+1.5,column_y=last_y*.5;
    require(column_length<=100.,"Genuine structural column exceeds legal 100m tank bound: "+std::to_string(column_length));
    for(int side=0;side<2;++side){const auto rid="p-hull-receiver-"+std::to_string(498+side),pid="p-hull-primary-"+std::to_string(498+side);auto receiver=c.default_part("tank-medium",rid);receiver["size"]={{"width",column_length},{"height",2.5}};receiver["angle"]=PI*.5;receiver["x"]=side?width+1.252:-1.252;receiver["y"]=column_y;
        auto p=side?right_extra:left_extra;p["id"]=pid;auto b=surface(c,p);p["x"]=side?width+2.504-b.l:-2.504-b.r;p["y"]=column_y-(b.b+b.t)*.5;
        parts.push_back(std::move(receiver));parts.push_back(std::move(p));out.receiver_ids[rid]=true;out.primary_ids[pid]=true;mounts.push_back({{"primary",pid},{"receiver",rid}});
    }
    Box bounds;for(const auto& p:parts)include(bounds,surface(c,p));const double center_x=(bounds.l+bounds.r)*.5,center_y=(bounds.b+bounds.t)*.5;
    for(auto& p:parts){p["x"]=number(p,"x")-center_x;p["y"]=number(p,"y")-center_y;}
    out.blueprint=c.normalize_blueprint(design(std::move(parts)));auto& normalized=out.blueprint["parts"];
    const auto edges=c.connections(normalized);const auto groups=c.components(normalized,edges);std::set<std::pair<std::string,std::string>> edge_set;for(const auto& e:edges){auto a=e[0].get<std::string>(),b=e[1].get<std::string>();if(a>b)std::swap(a,b);edge_set.insert({a,b});}
    Json missing=Json::array();for(const auto& m:mounts){auto a=text(m,"primary"),b=text(m,"receiver");if(a>b)std::swap(a,b);if(!edge_set.count({a,b}))missing.push_back(m);}
    Json receivers=Json::array();for(const auto& p:normalized)if(out.receiver_ids.contains(text(p,"id")))receivers.push_back(p);
    const auto receiver_components=c.components(receivers).size();
    Json families=Json::object();std::set<std::string> configs;bounds=Box{};std::vector<double> longest,shortest;
    for(const auto& p:normalized){const auto type=text(p,"typeId");families[type]=number(families,type)+1;auto config=p;for(const auto* key:{"id","x","y","angle"})config.erase(key);configs.insert(config.dump());include(bounds,surface(c,p));}
    const double ppm=std::min(1400./(bounds.r-bounds.l),900./(bounds.t-bounds.b));
    for(const auto& p:normalized){auto b=surface(c,p);longest.push_back(std::max(b.r-b.l,b.t-b.b)*ppm);shortest.push_back(std::min(b.r-b.l,b.t-b.b)*ppm);}std::sort(longest.begin(),longest.end());std::sort(shortest.begin(),shortest.end());
    // Broad-phase only excludes disjoint real physical AABBs. Every possible
    // overlap is then checked by the unchanged production polygon separation.
    std::vector<Box> phys;for(const auto& p:normalized)phys.push_back(box(part_collision_geometry(c,p,true)));
    size_t candidates=0;Json overlaps=Json::array();for(size_t a=0;a<normalized.size();++a)for(size_t b=a+1;b<normalized.size();++b){const auto& x=phys[a];const auto& z=phys[b];if(x.r<=z.l||z.r<=x.l||x.t<=z.b||z.t<=x.b)continue;++candidates;const double gap=c.separation(normalized[a],normalized[b],true);if(gap< -1e-6)overlaps.push_back({{"a",text(normalized[a],"id")},{"b",text(normalized[b],"id")},{"penetrationM",-gap}});}
    out.report={{"protocol","attached-hull-1000-v1"},{"sameType",same},{"actualParts",normalized.size()},{"primaryCount",out.primary_ids.size()},{"receiverCount",out.receiver_ids.size()},
        {"connectedComponents",groups.size()},{"receiverComponents",receiver_components},{"productionConnectionCount",edges.size()},{"missingMounts",missing},{"illegalOverlaps",overlaps},{"overlapBroadphaseCandidates",candidates},
        {"columnLengthM",column_length},{"familyCounts",families},{"definitionCount",families.size()},{"configurationCount",configs.size()},{"excludedDefinitions",excluded},{"boundsM",jb(bounds)},
        {"projection",{{"assumedUsableViewportPx",Json::array({1400,900})},{"pixelsPerM",ppm},{"longestSidePx",{{"min",longest.front()},{"p10",longest[100]},{"median",longest[500]},{"max",longest.back()}}},{"shortestSidePx",{{"min",shortest.front()},{"p10",shortest[100]},{"median",shortest[500]},{"max",shortest.back()}}},{"note","Analytical fit only; not a GPU visibility or full-detail claim. Natural subpixel hardware is not enlarged."}}}};
    return out;
}
Vec2d world_origin(const Ship& s,const Json& p){const auto& cm=s.stats.at("com");return Vec2d{s.state.x,s.state.y}+rotate(Vec2d{number(p,"x")-number(cm,"x"),number(p,"y")-number(cm,"y")},s.state.theta)/1000;}
Vec2d world_velocity(const Ship& s,const Json& p){const auto& cm=s.stats.at("com");const auto r=rotate(Vec2d{number(p,"x")-number(cm,"x"),number(p,"y")-number(cm,"y")},s.state.theta);return {s.state.vx-r.y*s.state.omega/1000,s.state.vy+r.x*s.state.omega/1000};}
Json point(Vec2d p){return {{"x",p.x},{"y",p.y}};}
void hull_systems_step(Simulation& sim,double dt){
    update_systems(sim,dt);
    auto found=sim.settings.find("hullFragmentBenchmark");if(found==sim.settings.end()||!(dt>0)||!flag(*found,"armed")||flag(*found,"triggered"))return;
    auto& record=*found;auto* hull=sim.ship(text(record,"hullId"));require(hull&&!hull->crashed&&hull->parts.size()==1000,"Connected fracture hull changed before its trigger");
    size_t alive=0,receiver_alive=0;for(const auto& p:hull->parts){const auto id=text(p,"id");if(!flag(p,"destroyed")&&number(p,"health")>0){alive+=record.at("primaryIds").contains(id);receiver_alive+=record.at("receiverIds").contains(id);}}
    require(alive==500&&receiver_alive==500,"A fracture primary or receiving part was already destroyed before impact");
    Json receiver_poses=Json::object();for(const auto& p:hull->parts)if(record.at("receiverIds").contains(text(p,"id")))receiver_poses[text(p,"id")]={{"positionKm",point(world_origin(*hull,p))},{"velocityKmS",point(world_velocity(*hull,p))}};
    const double trigger_time=sim.time;size_t destroyed=0;Json hits=Json::array();
    for(auto& p:hull->parts)if(record.at("primaryIds").contains(text(p,"id"))){
        const auto& d=sim.catalog->definition(p);const double mass=std::max(1.,number(d,"dryMassKg")),energy=100*std::max(250.,mass*45.)+1e6;
        Json hit={{"kind","impact"},{"timeS",trigger_time},{"face","front"},{"atM",0.},{"positionLocalM",{{"x",0.},{"y",number(d,"centerOffsetY")}}},{"normalLocal",{{"x",-1.},{"y",0.}}},{"massKg",1.},{"speedMS",std::sqrt(2*energy)},{"relativeVelocityLocalMS",{{"x",std::sqrt(2*energy)},{"y",0.}}}};
        impact_damage_at(*sim.catalog,p,energy,std::max(.001,number(d,"width")*number(d,"height")*.2),hit);destroyed+=flag(p,"destroyed");
        hits.push_back({{"id",text(p,"id")},{"typeId",text(p,"typeId")},{"destroyed",flag(p,"destroyed")},{"energyJ",energy},{"timeS",sim.time}});
    }
    require(destroyed==500&&sim.time==trigger_time,"Connected fracture primarys did not die at one simulation time");
    record["armed"]=false;record["triggered"]=true;record["triggerCount"]=1;record["triggerSimulationTime"]=trigger_time;
    record["aliveBeforeTrigger"]=alive;record["receiversAliveBeforeTrigger"]=receiver_alive;record["damagedSameTick"]=500;record["destroyedSameTick"]=destroyed;record["hits"]=std::move(hits);
    record["birthReceiverPoses"]=std::move(receiver_poses);
    // No direct emit or manual recenter here. advance continues through the
    // ordinary contacts, emission, separation and statistics stages.
}
}

void setup_hull_fragment_benchmark(Simulation& sim,const std::string& case_id){
    if(case_id!="hull1000-same"&&case_id!="hull1000-catalog")throw std::invalid_argument("Unknown connected hull fracture case");
    auto& catalog=*sim.catalog;auto layout=build_layout(catalog,case_id=="hull1000-same");
    require(number(layout.report,"connectedComponents")==1&&number(layout.report,"receiverComponents")==1,"Fracture assembly or receiver skeleton is disconnected");
    require(layout.report.at("missingMounts").empty()&&layout.report.at("illegalOverlaps").empty(),"Fracture assembly has an invalid mount or overlap");
    Simulation factory(&catalog);factory.start_flight(layout.blueprint,false);require(factory.ships.size()==1&&factory.ships[0].parts.size()==1000,"Production assembly construction changed its body or part count");
    Ship hull=std::move(factory.ships[0]);const auto hull_id=hull.id;hull.ai=false;hull.runtime["friendlyAIProxy"]={{"enabled",false}};hull.runtime["radarEnabled"]=false;hull.runtime["mode"]="manual";hull.runtime["commandThrottle"]=0;
    sim.settings=Json::object();sim.systems_step=nullptr;auto observer=catalog.default_part("probe-1u","p-hull-observer");
    sim.start_flight({{"name","Connected fracture observer"},{"rootId",text(observer,"id")},{"parts",Json::array({observer})}},false);
    sim.ships[0].state.theta=0;sim.ships[0].hold_angle=0;hull.state=sim.ships[0].state;hull.hold_angle=0;sim.ships.push_back(std::move(hull));
    require(sim.ships[0].id!=hull_id,"Observer and connected fracture hull share a body ID");
    const auto cm=sim.ships[1].stats.at("com");const Vec2d scene_origin{sim.ships[1].state.x-number(cm,"x")/1000,sim.ships[1].state.y-number(cm,"y")/1000};
    sim.ships[0].state.x=scene_origin.x+(number(layout.report.at("boundsM"),"left")-1000.)/1000;sim.ships[0].state.y=scene_origin.y;
    const Vec2d observer_offset{(sim.ships[0].state.x-scene_origin.x)*1000,(sim.ships[0].state.y-scene_origin.y)*1000};
    sim.rng_state=0x60f12a77u;sim.engine_latched=false;sim.fire_latched=false;sim.throttle=0;sim.mode="manual";sim.paused=false;sim.warp=1;
    sim.settings["realtimeBudget"]=false;sim.settings["profileCombatSystems"]=true;
    sim.settings["combatBenchmark"]={{"caseId",case_id},{"private",{{"shipTeams",Json::object()},{"weaponInstances",Json::object()},{"projectileSources",Json::object()}}},{"teams",{{"friendly",Json::object()},{"enemy",Json::object()}}},{"case",Json::object()},{"initial",Json::object()},{"engagementWindows",Json::object()}};
    Json targets=Json::array(),receivers=Json::array(),primary_families=Json::object(),receiver_families=Json::object();size_t pristine=0,fuel_count=0,full_fuel=0,charge_count=0,full_charge=0,ammo_count=0,full_ammo=0;
    for(const auto& p:sim.ships[1].parts){const auto id=text(p,"id"),type=text(p,"typeId");const bool primary=layout.primary_ids.contains(id);auto& records=primary?targets:receivers;records.push_back({{"shipId",hull_id},{"partId",id},{"typeId",type}});auto& families=primary?primary_families:receiver_families;families[type]=number(families,type)+1;
        const auto& d=catalog.definition(p);pristine+=!flag(p,"destroyed")&&std::abs(number(p,"health")-number(d,"hp"))<1e-6;
        const double capacity=number(d,"capacityKg"),charge=number(d,"capacityWh"),ammo=d.contains("gunId")?number(d,"capacityRounds"):d.contains("weaponId")?number(p,"cellCount",1):0;
        if(capacity>0){++fuel_count;full_fuel+=std::abs(number(p,"fuelKg")-capacity)<std::max(1e-6,capacity*1e-12);}if(charge>0){++charge_count;full_charge+=std::abs(number(p,"chargeWh")-charge)<1e-6;}if(ammo>0){++ammo_count;full_ammo+=number(p,"ammo")==ammo;}
    }
    require(pristine==1000&&fuel_count==full_fuel&&charge_count==full_charge&&ammo_count==full_ammo,"Connected assembly resources are not pristine");
    sim.settings["hullFragmentBenchmark"]={{"caseId",case_id},{"seed",sim.rng_state},{"hullId",hull_id},{"targets",targets},{"receivers",receivers},{"primaryIds",layout.primary_ids},{"receiverIds",layout.receiver_ids},
        {"targetCount",500},{"totalParts",1000},{"receiverCount",500},{"initialBodies",2},{"initialUniqueBodyCount",2},{"initialConnectedComponents",1},{"initialReceiverComponents",1},
        {"familyCounts",layout.report.at("familyCounts")},{"primaryFamilyCounts",primary_families},{"receiverFamilyCounts",receiver_families},{"uniqueDefinitionCount",layout.report.at("definitionCount")},{"uniqueConfigurationCount",layout.report.at("configurationCount")},
        {"catalogDefinitionCount",catalog.parts.size()},{"excludedDefinitions",layout.report.at("excludedDefinitions")},{"layoutBoundsM",layout.report.at("boundsM")},{"sceneOriginKm",point(scene_origin)},{"observerOffsetM",point(observer_offset)},{"layoutValidation",layout.report},
        {"resourceState","Normal pristine design, full propellant, ammunition and batteries"},{"initialUndamagedParts",pristine},{"initialFuelStores",fuel_count},{"initialFullFuelStores",full_fuel},{"initialBatteryStores",charge_count},{"initialFullBatteries",full_charge},{"initialAmmunitionStores",ammo_count},{"initialFullAmmunitionStores",full_ammo},
        {"layoutProtocol","One connected 1000-part hull:498 receiving tanks in18 connected rows plus2 legal long-tank columns;500 primarys mounted at real surface interfaces. Mixed primarys cover69 catalog definitions; receiver skeleton uses legitimate tank configurations."},
        {"triggerProtocol","Armed positive-dt systems callback after update_systems, before ordinary contacts/emission/separation/statistics;500 impact_damage_at calls at one sim.time. No delayed batches or manual recenter."},
        {"armed",false},{"triggered",false},{"triggerCount",0},{"birthCertificate",{{"captured",false},{"available",false}}},
        {"contacts",{{"total",0},{"receiverHits",0},{"sweptReceiverHits",0},{"secondaryDestroyed",0},{"events",Json::array()},{"receiverPartIds",Json::object()},{"sourcePartIds",Json::object()}}}};
    sim.systems_step=hull_systems_step;sim.systems_step(sim,0);
}

void schedule_hull_fragment_benchmark(Simulation& sim){
    auto& record=sim.settings.at("hullFragmentBenchmark");if(flag(record,"triggered")||flag(record,"armed"))return;
    record["armed"]=true;record["scheduleSimulationTime"]=sim.time;
}

void capture_hull_fragment_benchmark_birth(Simulation& sim){
    auto found=sim.settings.find("hullFragmentBenchmark");if(found==sim.settings.end()||!flag(*found,"triggered"))return;auto& record=*found;auto& proof=record["birthCertificate"];if(flag(proof,"captured"))return;
    proof["captured"]=true;proof["captureSimulationTime"]=sim.time;
    if(sim.time!=number(record,"triggerSimulationTime")){proof["available"]=false;proof["reason"]="The initial post-emission substep was not observed; later motion cannot certify birth continuity";record.erase("birthReceiverPoses");return;}
    std::set<std::string> sources;size_t fragments=0;double born_min=INFINITY,born_max=-INFINITY;for(const auto& p:sim.debris)if(flag(p,"cppFragment")&&record.at("primaryIds").contains(text(p,"sourcePartId"))){++fragments;sources.insert(text(p,"sourcePartId"));born_min=std::min(born_min,number(p,"bornTimeS"));born_max=std::max(born_max,number(p,"bornTimeS"));}
    size_t compared=0,alive=0;double max_position=0,max_velocity=0;Json receiver_parts=Json::array();std::set<std::string> receiver_bodies;const auto& poses=record.at("birthReceiverPoses");
    for(const auto& s:sim.ships)for(const auto& p:s.parts){const auto id=text(p,"id");auto found_pose=poses.find(id);if(found_pose==poses.end())continue;++compared;const auto& a=found_pose->at("positionKm");const auto& b=found_pose->at("velocityKmS");auto position=world_origin(s,p)-Vec2d{number(a,"x"),number(a,"y")},velocity=world_velocity(s,p)-Vec2d{number(b,"x"),number(b,"y")};max_position=std::max(max_position,position.length()*1000);max_velocity=std::max(max_velocity,velocity.length()*1000);if(!flag(p,"destroyed")){++alive;receiver_parts.push_back(p);receiver_bodies.insert(s.id);}}
    const size_t components=sim.catalog->components(receiver_parts).size();
    proof["available"]=true;proof["comparedReceivers"]=compared;proof["receiversAlive"]=alive;proof["receiverBodies"]=receiver_bodies.size();proof["receiverComponents"]=components;proof["maxWorldOriginJumpM"]=max_position;proof["maxWorldVelocityJumpMS"]=max_velocity;
    proof["primaryBornTimeMinS"]=std::isfinite(born_min)?Json(born_min):Json();proof["primaryBornTimeMaxS"]=std::isfinite(born_max)?Json(born_max):Json();
    proof["passed"]=compared==500&&alive==500&&receiver_bodies.size()==1&&components==1&&max_position<1e-6&&max_velocity<1e-6&&sources.size()==500&&born_min==sim.time&&born_max==sim.time;
    record["immediateFragments"]=fragments;record["immediateRecords"]=sim.debris.size();record["immediateFragmentSourceCoverage"]=sources.size();record["immediateLifecycle"]=sim.settings.at("combatBenchmark").value("debrisLifecycle",Json::object());record.erase("birthReceiverPoses");
}

Json hull_fragment_benchmark_summary(const Simulation& sim){
    auto found=sim.settings.find("hullFragmentBenchmark");if(found==sim.settings.end())return Json();const auto& record=*found;Json result=record;for(const auto* key:{"targets","receivers","primaryIds","receiverIds","birthReceiverPoses"})result.erase(key);
    std::set<std::string> sources,primary_sources,secondary_sources,receiver_bodies;size_t fragments=0,primary_fragments=0,secondary_fragments=0;
    for(const auto& p:sim.debris)if(flag(p,"cppFragment")){++fragments;const auto source=text(p,"sourcePartId");sources.insert(source);if(record.at("primaryIds").contains(source)){++primary_fragments;primary_sources.insert(source);}if(record.at("receiverIds").contains(source)){++secondary_fragments;secondary_sources.insert(source);}}
    size_t receiver_alive=0,receiver_destroyed=0,receiver_damaged=0;for(const auto& s:sim.ships)for(const auto& p:s.parts)if(record.at("receiverIds").contains(text(p,"id"))){if(flag(p,"destroyed")){++receiver_destroyed;continue;}++receiver_alive;receiver_bodies.insert(s.id);receiver_damaged+=number(p,"health")<number(sim.catalog->definition(p),"hp")-1e-9;}
    result["currentFragments"]=fragments;result["currentRecords"]=sim.debris.size();result["currentSourceCoverage"]=sources.size();result["currentPrimarySourceCoverage"]=primary_sources.size();result["currentSecondarySourceCoverage"]=secondary_sources.size();result["currentPrimaryFragments"]=primary_fragments;result["currentSecondaryFragments"]=secondary_fragments;
    result["currentBodies"]=sim.ships.size();result["receiversAlive"]=receiver_alive;result["receiversDestroyed"]=receiver_destroyed;result["receiversDamagedAlive"]=receiver_damaged;result["receiverBodies"]=receiver_bodies.size();result["receiversMissing"]=500-std::min(size_t(500),receiver_alive+receiver_destroyed);
    result["simulationSeconds"]=sim.time;result["requestedWarp"]=sim.warp;result["paused"]=sim.paused;result["observerSurvived"]=sim.player()&&!sim.player()->crashed&&!sim.player()->parts.empty()&&!flag(sim.player()->parts[0],"destroyed");result["lifecycle"]=sim.settings.at("combatBenchmark").value("debrisLifecycle",Json::object());
    result["primarySourceDisposition"]={{"expected",500},{"currentlyRepresentedByPhysicalFragments",primary_sources.size()},{"notCurrentlyRepresented",500-primary_sources.size()},{"note","Current coverage is distinct from certified birth coverage. Normal physical lifetime/contacts can retire later fragments; lifecycle telemetry is retained."}};
    return result;
}

void record_hull_fragment_benchmark_contact(Simulation& sim,const Json& piece,const Ship& body,const Json& target,bool swept,double normal_impulse_ns,double dissipated_energy_j,bool target_was_destroyed){
    auto found=sim.settings.find("hullFragmentBenchmark");if(found==sim.settings.end()||!flag(*found,"triggered")||!(normal_impulse_ns>0))return;auto& record=*found;auto& contacts=record["contacts"];const auto source=text(piece,"sourcePartId"),target_id=text(target,"id");const bool receiver=record.at("receiverIds").contains(target_id),secondary=!target_was_destroyed&&flag(target,"destroyed");
    contacts["total"]=number(contacts,"total")+1;if(receiver){contacts["receiverHits"]=number(contacts,"receiverHits")+1;contacts["sweptReceiverHits"]=number(contacts,"sweptReceiverHits")+(swept?1:0);contacts["secondaryDestroyed"]=number(contacts,"secondaryDestroyed")+(secondary?1:0);contacts["receiverPartIds"][target_id]=true;contacts["sourcePartIds"][source]=true;if(!contacts.contains("firstReceiverHitTimeS"))contacts["firstReceiverHitTimeS"]=sim.time;contacts["lastReceiverHitTimeS"]=sim.time;}
    auto& events=contacts["events"];if(events.size()<2048)events.push_back({{"timeS",sim.time},{"pieceId",text(piece,"id")},{"sourcePartId",source},{"sourceRole",record.at("primaryIds").contains(source)?"primary":record.at("receiverIds").contains(source)?"secondary":"other"},{"targetShipId",body.id},{"targetPartId",target_id},{"targetRole",receiver?"receiver":"other"},{"swept",swept},{"normalImpulseNs",normal_impulse_ns},{"dissipatedEnergyJ",dissipated_energy_j},{"destroyedBefore",target_was_destroyed},{"destroyedAfter",flag(target,"destroyed")}});else contacts["detailEventsOmitted"]=number(contacts,"detailEventsOmitted")+1;
}
}
