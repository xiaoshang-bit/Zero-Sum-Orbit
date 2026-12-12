#include "fragment_benchmark.hpp"
#include "hull_fragment_benchmark.hpp"
#include "armor_frame.hpp"
#include "collision.hpp"
#include "debris.hpp"
#include "systems.hpp"
#include "tank_materials.hpp"
#include <set>
#include <limits>

namespace moonflight {
namespace {
struct Box {double left=INFINITY,right=-INFINITY,bottom=INFINITY,top=-INFINITY;};
Box bounds(const Catalog& catalog,const Json& part){
    Box box;for(const auto& ring:part_extent_hull(catalog,part,true))for(auto p:ring){
        box.left=std::min(box.left,p.x);box.right=std::max(box.right,p.x);
        box.bottom=std::min(box.bottom,p.y);box.top=std::max(box.top,p.y);
    }
    if(!std::isfinite(box.left+box.right+box.bottom+box.top))throw std::runtime_error("Fragment target has no finite outline");
    return box;
}
Json design(Json part){
    return {{"name","Fragment performance fixture"},{"rootId",text(part,"id")},{"parts",Json::array({std::move(part)})}};
}
}

void setup_fragment_benchmark(Simulation& sim,const std::string& case_id){
    const bool collision_case=case_id=="fragment1000-same"||case_id=="fragment1000-catalog";
    if(!collision_case&&case_id!="fragment100-same"&&case_id!="fragment100-catalog")
        throw std::invalid_argument("Unknown fragment performance case");
    const size_t targets=collision_case?500:100,total=collision_case?1000:100;
    const bool same=case_id=="fragment100-same"||case_id=="fragment1000-same";
    auto& catalog=*sim.catalog;std::vector<Json> target_parts;Json excluded=Json::array();
    if(same){
        for(size_t i=0;i<total;++i)target_parts.push_back(catalog.default_part("tank-medium","p-fragment-target-"+std::to_string(i)));
    }else if(collision_case){
        // Both roles cover every genuinely breakable catalog definition.
        // Additional distinct designs use bounded tank dimensions/materials;
        // fixed authored weapons retain their real catalog dimensions.
        const auto& materials=tank_material_options();size_t variant=0;
        for(size_t group=0;group<2;++group){
            const size_t group_start=target_parts.size();
            for(const auto& item:catalog.parts.items()){
                auto p=catalog.default_part(item.key(),"p-fragment-target-"+std::to_string(target_parts.size()));
                if(is_armor_frame(p)){if(group==0)excluded.push_back({{"typeId",item.key()},{"reason","Frame erodes locally and intentionally emits no ordinary shards"}});continue;}
                // Mirroring is an actual geometry property and distinguishes
                // the receivers' original catalog designs from the primaries.
                if(group)p["mirrored"]=!flag(p,"mirrored");
                target_parts.push_back(std::move(p));
            }
            if(target_parts.size()-group_start>targets)throw std::runtime_error("Catalog exceeds primary group capacity");
            while(target_parts.size()<group_start+targets){
                auto p=catalog.default_part("tank-medium","p-fragment-target-"+std::to_string(target_parts.size()));
                const auto base=catalog.definition(p);
                p["size"]={{"width",number(base,"width")*(.925+.01*(variant%17))},
                           {"height",number(base,"height")*(.92+.01*((variant/17)%17))}};
                p["tankMaterial"]=materials[(variant/(17*17))%materials.size()]["id"];
                p["mirrored"]=bool((variant/(17*17*materials.size()))%2);
                ++variant;target_parts.push_back(std::move(p));
            }
        }
    }else{
        for(const auto& item:catalog.parts.items()){
            auto p=catalog.default_part(item.key(),"p-fragment-target-"+std::to_string(target_parts.size()));
            if(is_armor_frame(p)){excluded.push_back({{"typeId",item.key()},{"reason","Frame erodes locally and intentionally emits no ordinary shards"}});continue;}
            target_parts.push_back(std::move(p));
        }
        if(target_parts.size()>targets)throw std::runtime_error("Catalog exceeds mixed fracture fixture capacity");
        const size_t base=target_parts.size();const auto& materials=tank_material_options();
        while(target_parts.size()<targets){
            const size_t variant=target_parts.size()-base;
            auto p=catalog.default_part("tank-medium","p-fragment-target-"+std::to_string(target_parts.size()));
            p["size"]={{"width",4.+.05*(variant+1)},{"height",2.5}};
            p["tankMaterial"]=materials[variant%materials.size()]["id"];
            target_parts.push_back(std::move(p));
        }
    }
    sim.settings=Json::object();sim.systems_step=update_systems;
    sim.start_flight(design(catalog.default_part("probe-1u","p-fragment-observer")),false);
    sim.ships[0].state.theta=0;sim.ships[0].hold_angle=0;const State observer=sim.ships[0].state;
    sim.rng_state=0x60f12a77u;sim.engine_latched=false;sim.fire_latched=false;sim.throttle=0;
    sim.paused=false;sim.warp=1;sim.settings["realtimeBudget"]=false;sim.settings["profileCombatSystems"]=true;
    // Reuse only the existing event/profile counters, with empty weapons.
    sim.settings["combatBenchmark"]={{"caseId",case_id},{"private",{{"shipTeams",Json::object()},{"weaponInstances",Json::object()},{"projectileSources",Json::object()}}},{"teams",{{"friendly",Json::object()},{"enemy",Json::object()}}},{"case",Json::object()},{"initial",Json::object()},{"engagementWindows",Json::object()}};
    Json target_records=Json::array(),receiver_records=Json::array(),families=Json::object(),primary_families=Json::object(),receiver_families=Json::object();std::set<std::string> configurations;
    std::vector<Ship> bodies;std::vector<Box> boxes;Simulation factory(&catalog);
    for(auto& raw:target_parts){
        factory.start_flight(design(raw),false);
        if(factory.ships.size()!=1||factory.ships[0].parts.size()!=1)throw std::runtime_error("Fragment target expanded into extra bodies or leaves");
        auto body=std::move(factory.ships[0]);body.state=observer;body.hold_angle=0;body.ai=false;
        body.runtime["friendlyAIProxy"]={{"enabled",false}};body.runtime["radarEnabled"]=false;
        auto& p=body.parts[0];const auto type=text(p,"typeId");
        families[type]=number(families,type)+1;auto& role_families=bodies.size()<targets?primary_families:receiver_families;
        role_families[type]=number(role_families,type)+1;
        Json configuration=collision_case?p:raw;for(const auto* key:{"id","x","y","angle"})configuration.erase(key);
        configurations.insert(configuration.dump());boxes.push_back(bounds(catalog,p));bodies.push_back(std::move(body));
    }
    // The dense scene alternates vulnerable receivers and primary targets.
    // Sorting each role by its real height keeps short tanks from occupying
    // mostly empty rows next to 30-metre catalog antennas. Every silhouette
    // remains intact, and all 1000 parts are included in the fitted bounds.
    std::vector<size_t> order;
    if(collision_case){
        std::vector<size_t> primary,receivers;for(size_t i=0;i<targets;++i){primary.push_back(i);receivers.push_back(i+targets);}
        auto by_height=[&](size_t a,size_t b){const double ah=boxes[a].top-boxes[a].bottom,bh=boxes[b].top-boxes[b].bottom;return ah==bh?a<b:ah<bh;};
        std::stable_sort(primary.begin(),primary.end(),by_height);std::stable_sort(receivers.begin(),receivers.end(),by_height);
        size_t p=0,r=0;for(size_t slot=0;slot<total;++slot)order.push_back(((slot/32+slot%32)%2)==0?primary[p++]:receivers[r++]);
    }else for(size_t i=0;i<total;++i)order.push_back(i);
    double y=0,max_width=0;std::vector<Vec2d> pivots(total);const size_t columns=collision_case?32:10;
    for(size_t row=0;row<(total+columns-1)/columns;++row){
        double x=0,row_height=0;
        for(size_t col=0;col<columns&&row*columns+col<total;++col){
            const size_t index=order[row*columns+col];const auto& box=boxes[index];const double gap=collision_case?.12:.5;
            pivots[index]={x-box.left,y-box.bottom};x+=box.right-box.left+gap;
            row_height=std::max(row_height,box.top-box.bottom);
        }
        const double gap=collision_case?.12:.5;max_width=std::max(max_width,x-gap);y+=row_height+gap;
    }
    const double total_height=y-(collision_case?.12:.5);Json primary_ids=Json::object(),receiver_ids=Json::object();
    for(size_t i=0;i<bodies.size();++i){
        auto& body=bodies[i];const auto cm=body.stats["com"];
        const Vec2d pivot=pivots[i]-Vec2d{max_width*.5,total_height*.5};
        body.state.x+=(pivot.x+number(cm,"x"))/1000;body.state.y+=(pivot.y+number(cm,"y"))/1000;
        auto& records=i<targets?target_records:receiver_records;
        records.push_back({{"shipId",body.id},{"partId",text(body.parts[0],"id")},{"typeId",text(body.parts[0],"typeId")}});
        (i<targets?primary_ids:receiver_ids)[text(body.parts[0],"id")]=true;
        sim.settings["combatBenchmark"]["private"]["shipTeams"][body.id]="friendly";
        sim.ships.push_back(std::move(body));
    }
    // Keep the real observer outside the breakup's nearby fragment field.
    // The camera still fits the target array alone; its safe offset must not
    // turn fragments into subpixel dots by expanding the fitted bounds.
    const Vec2d observer_offset{-max_width*.5-1000.,0};
    sim.ships[0].state.x+=observer_offset.x/1000;
    sim.settings["fragmentBenchmark"]={{"caseId",case_id},{"seed",sim.rng_state},{"targets",target_records},
        {"targetCount",targets},{"totalParts",total},{"receiverCount",total-targets},{"receivers",receiver_records},
        {"primaryIds",primary_ids},{"receiverIds",receiver_ids},{"initialBodies",sim.ships.size()},{"familyCounts",families},
        {"primaryFamilyCounts",primary_families},{"receiverFamilyCounts",receiver_families},
        {"uniqueDefinitionCount",families.size()},{"uniqueConfigurationCount",configurations.size()},
        {"catalogDefinitionCount",catalog.parts.size()},{"excludedDefinitions",excluded},
        {"resourceState","Normal pristine design, full propellant, ammunition and batteries"},
        {"observerOffsetM",{{"x",observer_offset.x},{"y",observer_offset.y}}},
        {"layoutBoundsM",{{"left",-max_width*.5},{"right",max_width*.5},{"bottom",-total_height*.5},{"top",total_height*.5}}},
        {"layoutProtocol",collision_case?"32-column alternating primary/receiver checkerboard, 0.12 m clear real envelope gap, height-sorted within each role":"10 by 10 independent target array"},
        {"contacts",{{"total",0},{"receiverHits",0},{"sweptReceiverHits",0},{"secondaryDestroyed",0},{"events",Json::array()},{"receiverPartIds",Json::object()},{"sourcePartIds",Json::object()}}},
        {"triggered",false},{"triggerCount",0}};
    if(collision_case&&!same&&configurations.size()!=total)throw std::runtime_error("Dense mixed fixture has duplicate authored configurations");
}

void trigger_fragment_benchmark(Simulation& sim){
    auto& record=sim.settings.at("fragmentBenchmark");
    if(flag(record,"triggered"))return;
    const size_t targets=size_t(number(record,"targetCount"));const double before=sim.time;size_t alive_before=0,receiver_alive=0,damaged=0,destroyed=0;Json targets_hit=Json::array();
    if(!sim.player()||sim.player()->crashed||sim.player()->parts.empty()||flag(sim.player()->parts[0],"destroyed"))
        throw std::runtime_error("The real observer was destroyed before impact");
    for(const auto& target:record.at("targets")){
        const auto* body=sim.ship(text(target,"shipId"));
        if(body&&body->parts.size()==1&&!body->crashed&&!flag(body->parts[0],"destroyed")&&number(body->parts[0],"health")>0)++alive_before;
    }
    if(alive_before!=targets)throw std::runtime_error("A fracture target was already destroyed before the simultaneous impact");
    for(const auto& receiver:record.at("receivers")){const auto* body=sim.ship(text(receiver,"shipId"));if(body&&!body->crashed&&!flag(body->parts[0],"destroyed")&&number(body->parts[0],"health")>0)++receiver_alive;}
    if(receiver_alive!=size_t(number(record,"receiverCount")))throw std::runtime_error("A receiving part was already destroyed before impact");
    for(const auto& target:record.at("targets")){
        auto* body=sim.ship(text(target,"shipId"));if(!body||body->parts.size()!=1)throw std::runtime_error("A fracture target disappeared before impact");
        auto& p=body->parts[0];const auto& d=sim.catalog->definition(p);
        const double mass=std::max(1.,number(d,"dryMassKg")),energy=100*std::max(250.,mass*45.)+1e6;
        const double width=number(d,"width"),height=number(d,"height"),area=std::max(.001,width*height*.2);
        Json hit={{"kind","impact"},{"timeS",sim.time},{"face","front"},{"atM",0.},
            {"positionLocalM",{{"x",0.},{"y",number(d,"centerOffsetY")}}},
            {"normalLocal",{{"x",-1.},{"y",0.}}},{"massKg",1.},{"speedMS",std::sqrt(2*energy)},
            {"relativeVelocityLocalMS",{{"x",std::sqrt(2*energy)},{"y",0.}}}};
        impact_damage_at(*sim.catalog,p,energy,area,hit);++damaged;destroyed+=flag(p,"destroyed");
        targets_hit.push_back({{"id",text(p,"id")},{"typeId",text(p,"typeId")},{"destroyed",flag(p,"destroyed")},{"energyJ",energy},{"timeS",sim.time}});
    }
    if(damaged!=targets||destroyed!=targets||sim.time!=before)throw std::runtime_error("Fragment fixture failed its simultaneous real-damage requirement");
    emit_destroyed_debris_bulk(sim);
    std::set<std::string> sources;size_t fragments=0;
    for(const auto& d:sim.debris)if(flag(d,"cppFragment")){++fragments;sources.insert(text(d,"sourcePartId"));}
    record["triggered"]=true;record["triggerCount"]=1;record["triggerSimulationTime"]=before;
    record["aliveBeforeTrigger"]=alive_before;
    record["receiversAliveBeforeTrigger"]=receiver_alive;
    record["damagedSameTick"]=damaged;record["destroyedSameTick"]=destroyed;record["hits"]=std::move(targets_hit);
    record["immediateFragments"]=fragments;record["immediateRecords"]=sim.debris.size();
    record["immediateFragmentSourceCoverage"]=sources.size();
    record["immediateLifecycle"]=sim.settings["combatBenchmark"].value("debrisLifecycle",Json::object());
}

Json fragment_benchmark_summary(const Simulation& sim){
    if(!sim.settings.contains("fragmentBenchmark"))return Json();
    const auto& record=sim.settings["fragmentBenchmark"];auto result=record;result.erase("targets");result.erase("receivers");result.erase("primaryIds");result.erase("receiverIds");
    std::set<std::string> sources,primary_sources,secondary_sources;size_t fragments=0,primary_fragments=0,secondary_fragments=0;
    for(const auto& d:sim.debris)if(flag(d,"cppFragment")){++fragments;const auto source=text(d,"sourcePartId");sources.insert(source);
        if(record.at("primaryIds").contains(source)){++primary_fragments;primary_sources.insert(source);}
        if(record.at("receiverIds").contains(source)){++secondary_fragments;secondary_sources.insert(source);}}
    result["currentFragments"]=fragments;result["currentRecords"]=sim.debris.size();result["currentSourceCoverage"]=sources.size();
    result["currentPrimarySourceCoverage"]=primary_sources.size();result["currentSecondarySourceCoverage"]=secondary_sources.size();
    result["currentPrimaryFragments"]=primary_fragments;result["currentSecondaryFragments"]=secondary_fragments;
    size_t alive=0,destroyed=0,damaged=0;for(const auto& receiver:record.at("receivers")){
        const auto* body=sim.ship(text(receiver,"shipId"));if(!body||body->parts.empty()){++destroyed;continue;}
        const auto& part=body->parts[0];if(body->crashed||flag(part,"destroyed")){++destroyed;continue;}++alive;
        if(number(part,"health")<number(sim.catalog->definition(part),"hp"))++damaged;
    }
    result["receiversAlive"]=alive;result["receiversDestroyed"]=destroyed;result["receiversDamagedAlive"]=damaged;
    result["simulationSeconds"]=sim.time;result["requestedWarp"]=sim.warp;result["paused"]=sim.paused;
    result["observerSurvived"]=sim.player()&&!sim.player()->crashed&&!sim.player()->parts.empty()&&!flag(sim.player()->parts[0],"destroyed");
    result["lifecycle"]=sim.settings["combatBenchmark"].value("debrisLifecycle",Json::object());
    return result;
}

void record_fragment_benchmark_contact(Simulation& sim,const Json& piece,const Ship& body,
    const Json& target,bool swept,double normal_impulse_ns,double dissipated_energy_j,bool target_was_destroyed){
    record_hull_fragment_benchmark_contact(sim,piece,body,target,swept,normal_impulse_ns,dissipated_energy_j,target_was_destroyed);
    auto found=sim.settings.find("fragmentBenchmark");
    if(found==sim.settings.end()||!flag(*found,"triggered")||!(normal_impulse_ns>0))return;
    auto& record=*found;auto& contacts=record["contacts"];
    const auto source=text(piece,"sourcePartId"),target_id=text(target,"id");
    const bool receiver=record.at("receiverIds").contains(target_id),secondary=!target_was_destroyed&&flag(target,"destroyed");
    contacts["total"]=number(contacts,"total")+1;
    if(receiver){contacts["receiverHits"]=number(contacts,"receiverHits")+1;
        contacts["sweptReceiverHits"]=number(contacts,"sweptReceiverHits")+(swept?1:0);
        contacts["secondaryDestroyed"]=number(contacts,"secondaryDestroyed")+(secondary?1:0);
        contacts["receiverPartIds"][target_id]=true;contacts["sourcePartIds"][source]=true;
        if(!contacts.contains("firstReceiverHitTimeS"))contacts["firstReceiverHitTimeS"]=sim.time;
        contacts["lastReceiverHitTimeS"]=sim.time;
    }
    auto& events=contacts["events"];if(events.size()<2048)events.push_back({{"timeS",sim.time},{"pieceId",text(piece,"id")},
        {"sourcePartId",source},{"sourceRole",record.at("primaryIds").contains(source)?"primary":record.at("receiverIds").contains(source)?"secondary":"other"},
        {"targetShipId",body.id},{"targetPartId",target_id},{"targetRole",receiver?"receiver":"other"},
        {"swept",swept},{"normalImpulseNs",normal_impulse_ns},{"dissipatedEnergyJ",dissipated_energy_j},
        {"destroyedBefore",target_was_destroyed},{"destroyedAfter",flag(target,"destroyed")}});
    else contacts["detailEventsOmitted"]=number(contacts,"detailEventsOmitted")+1;
}
}
