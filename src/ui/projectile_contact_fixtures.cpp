#include "projectile_contact_fixtures.hpp"
#include "godot/app.hpp"
#include "core/systems.hpp"
#include "core/combat_benchmark.hpp"
#include "core/kkv.hpp"
#include "core/projectiles.hpp"
#include <stdexcept>

using namespace moonflight;
namespace godot {
namespace {
Json point(Vec2d value){return {{"x",value.x},{"y",value.y}};}
const Json* ricochet_contact(const Simulation& sim){
    for(const auto& event:sim.events)if(text(event,"type")=="kinetic-contact"&&flag(event,"ricochet")&&text(event,"projectileId")=="r-ricochet-fixture")return &event;
    return nullptr;
}
void capture_ai_ordnance(MoonFlightApp& app,const std::string& kind){
    const bool want_kkv=kind!="flight-optics-ai-tracers";
    auto& sim=*app.sim;
    setup_combat_benchmark(sim,"ballistic-production-ai",0x5b5e2026u,1);
    std::string id,owner;double first_seen=-1;
    const Json* chosen=nullptr;
    for(int i=0;i<900;++i){
        combat_benchmark_step(sim,1./60.);
        chosen=nullptr;
        for(const auto& packet:sim.projectiles){
            if(!id.empty()&&text(packet,"id")!=id)continue;
            if(want_kkv?!is_kkv(packet):!ballistic_round(packet)||!packet.contains("tracerBurnS"))continue;
            auto* source=sim.ship(text(packet,"ownerId"));
            if(!source||source->faction==sim.player()->faction||!source->ai)continue;
            chosen=&packet;break;
        }
        if(chosen){
            if(id.empty()){id=text(*chosen,"id");owner=text(*chosen,"ownerId");first_seen=sim.time;}
            if(!want_kkv||sim.time-first_seen>=.16)break;
        }else{id.clear();first_seen=-1;}
    }
    if(!chosen)throw std::runtime_error("No real hostile AI ordnance reached the requested optical capture");
    const auto state=state_from_json(chosen->at("state"));const auto eye=sim.player()->state;
    app.camera={(state.x-eye.x)*1000,(state.y-eye.y)*1000};app.ship_scale=want_kkv?80.:.65;
    app.cancel_laboratory();app.lab_running=false;sim.paused=true;app.paused_before_menu=true;app.started=true;app.page="flight";app.map_view=false;
    app.flight_drawer="";app.flight_part_id.clear();app.preferences["showEffects"]=true;app.preferences["showParticles"]=true;
    Json proof={{"case",kind},{"source","unchanged ballistic-production-ai 1v1, production AI only"},{"packetId",id},{"ownerId",owner},{"ownerFaction",sim.ship(owner)->faction},{"ageS",number(*chosen,"age")},{"timeS",sim.time},{"state",chosen->at("state")},{"targetId",text(*chosen,"targetId")},{"paused",sim.paused},{"controllerIsAi",sim.ship(owner)->ai},{"liveProjectileCount",sim.projectiles.size()}};
    if(want_kkv){
        const auto& ai=sim.ship(owner)->runtime.at("combatAI");const auto launches=ai.value("launchedIds",Json::array());
        if(std::find(launches.begin(),launches.end(),id)==launches.end())throw std::runtime_error("KKV is absent from its production AI launch ledger");
        proof["listedInAiLaunchLedger"]=true;
        if(kind=="flight-optics-orphan-kkv"){
            // Isolate the renderer's missing-owner case after a real AI launch.
            // The projectile's state, age, ownerId and birth faction stay intact.
            sim.ships.erase(std::remove_if(sim.ships.begin(),sim.ships.end(),[&](const Ship& ship){return ship.id==owner;}),sim.ships.end());
            proof["testRemovedCarrierAfterRealLaunch"]=sim.ship(owner)==nullptr;
        }
    }else{
        if(!chosen->contains("muzzleWorldKm"))throw std::runtime_error("Tracer has no recorded physical muzzle");
        proof["muzzleWorldKm"]=chosen->at("muzzleWorldKm");
    }
    app.set_meta("fixture_verification",String::utf8(proof.dump().c_str()));app.rebuild();
}
}
bool apply_projectile_contact_fixture(MoonFlightApp& app,const std::string& kind){
    if(kind=="flight-optics-live-near"||kind=="flight-optics-live-mid"||kind=="flight-optics-live-fleet"||kind=="flight-optics-live-warp"){
        setup_combat_benchmark(*app.sim,"ballistic-production-ai",0x5b5e2026u,1);
        app.sim->paused=false;app.started=true;app.page="flight";app.map_view=false;app.camera={};
        app.ship_scale=kind=="flight-optics-live-near"?35.:kind=="flight-optics-live-mid"?2.:.2;
        app.sim->warp=kind=="flight-optics-live-warp"?4.:1.;app.flight_drawer="";app.flight_part_id.clear();
        app.set_meta("live_optical_fixture",String::utf8(kind.c_str()));
        app.set_meta("capture_ui_after_simulation_seconds",12.);
        app.set_meta("fixture_verification",String::utf8(Json({{"case",kind},{"source","unpaused production AI, player-centred camera"},{"frames",0}}).dump().c_str()));
        app.rebuild();return true;
    }
    if(kind=="flight-optics-ai-kkv"||kind=="flight-optics-ai-tracers"||kind=="flight-optics-orphan-kkv"){capture_ai_ordnance(app,kind);return true;}
    if(kind!="effects-ricochet")return false;
    app.cancel_laboratory();app.lab_running=false;
    // Same legal plate and physical shot as test_projectile_contacts. All
    // contact metadata, reflected velocity and damage are produced by CORE.
    auto target=app.catalog->default_part("structural-side-plate","p-ricochet-target");
    target["size"]={{"width",.3},{"height",8.}};target["plateMaterialId"]="M-14";target["armor"]=Json::array();
    for(int i=0;i<8;++i)target["armor"].push_back({{"id","a-ricochet-"+std::to_string(i)},{"materialId","M-14"},{"thicknessMm",50.},{"gapMm",0.}});
    app.editor->set_blueprint({{"name","实际炮弹掠射跳弹"},{"rootId",target["id"]},{"parts",Json::array({target})}});
    app.sim->reset(app.editor->blueprint,false);app.sim->settings["localVacuum"]=true;app.sim->settings["realtimeBudget"]=false;
    app.sim->mode="manual";app.sim->engine_latched=false;app.sim->fire_latched=false;app.sim->executing=false;
    auto* hull=app.sim->player();hull->state={0,1e6,0,0,0,0,0};hull->hold_angle=0;hull->runtime["mode"]="manual";
    const State initial_shot{-.014,1e6+.005,1.545,-.414,0,0,0};const double shot_mass=.04;
    app.sim->projectiles.push_back({{"id","r-ricochet-fixture"},{"kind","bullet"},{"gunId","ciws-phalanx"},{"ownerId","fixture-source"},{"ownerFaction","neutral"},{"state",state_to_json(initial_shot)},{"massKg",shot_mass},{"dryMassKg",shot_mass},{"radiusM",.012},{"health",1.},{"temperatureK",285.},{"status","ballistic"},{"guidanceFailed",true},{"remainingDvMS",0.},{"age",0.},{"maxAgeS",20.},{"color","#ffdba0"}});
    Json contact;
    for(int step=0;step<80;++step){
        app.sim->advance_local_vacuum(.0005);update_systems(*app.sim,.0005);
        if(const auto* actual=ricochet_contact(*app.sim)){contact=*actual;break;}
    }
    if(contact.empty())throw std::runtime_error("Ricochet fixture failed to produce an actual gun contact");
    // Advance a real submillisecond aftermath. At this scale the reflected
    // packet and short contact ejecta remain in view beside the struck edge.
    app.sim->advance_local_vacuum(.0007);update_systems(*app.sim,.0007);
    const Json* reflected=nullptr;for(const auto& p:app.sim->projectiles)if(text(p,"id")=="r-ricochet-fixture")reflected=&p;
    if(!reflected||number(*reflected,"ricochetCount")!=1)throw std::runtime_error("Ricochet fixture did not retain its physical reflected packet");
    auto final_shot=state_from_json(reflected->at("state"));hull=app.sim->player();
    const double body_mass=number(hull->stats,"massKg"),inertia=number(hull->stats,"inertiaKgM2");
    auto free_shot=rk4(initial_shot,app.sim->time);Vec2d expected_momentum{free_shot.vx*shot_mass*1000,free_shot.vy*shot_mass*1000};
    Vec2d actual_momentum{(final_shot.vx*shot_mass+hull->state.vx*body_mass)*1000,(final_shot.vy*shot_mass+hull->state.vy*body_mass)*1000};
    double error=(actual_momentum-expected_momentum).length(),initial_kinetic=.5*shot_mass*(free_shot.vx*free_shot.vx+free_shot.vy*free_shot.vy)*1e6;
    double final_kinetic=.5*shot_mass*(final_shot.vx*final_shot.vx+final_shot.vy*final_shot.vy)*1e6+.5*body_mass*(hull->state.vx*hull->state.vx+hull->state.vy*hull->state.vy)*1e6+.5*inertia*hull->state.omega*hull->state.omega;
    if(error>1e-4||number(contact,"depositedEnergyJ")<=0||final_kinetic>initial_kinetic+1e-3)throw std::runtime_error("Ricochet fixture failed its actual momentum/energy check");
    Json proof={{"case",kind},{"realPhysics",true},{"source","native massive gun projectile / update_systems swept collision"},{"captureTimeS",app.sim->time},{"contactTimeS",number(contact,"time")},{"captureAgeS",app.sim->time-number(contact,"time")},{"contact",contact},{"depositedEnergyJ",number(contact,"depositedEnergyJ")},{"incomingRelativeVelocityMS",contact.at("incomingRelativeVelocityMS")},{"outgoingRelativeVelocityMS",contact.at("outgoingRelativeVelocityMS")},{"outgoingVelocityMS",contact.at("outgoingVelocityMS")},{"ricochetCount",number(*reflected,"ricochetCount")},{"actualReflectedState",reflected->at("state")},{"initialMomentumNs",point(expected_momentum)},{"finalMomentumNs",point(actual_momentum)},{"linearMomentumErrorNs",error},{"freeFlightKineticJ",initial_kinetic},{"finalKineticJ",final_kinetic},{"mechanicalLedgerErrorJ",initial_kinetic-final_kinetic-number(contact,"depositedEnergyJ")},{"targetArmorLayers",hull->parts[0]["armor"].size()},{"physicalProjectileCount",app.sim->projectiles.size()},{"physicalDebrisCount",app.sim->debris.size()},{"localVacuum",true},{"frozen",true}};
    app.sim->paused=true;app.paused_before_menu=true;app.started=true;app.page="flight";app.map_view=false;app.ship_scale=110;app.camera={.5,.2};app.flight_drawer="";app.flight_part_id.clear();
    app.preferences["showEffects"]=true;app.preferences["showParticles"]=true;app.preferences["showPartBoxes"]=false;
    app.set_meta("fixture_verification",String::utf8(proof.dump().c_str()));app.rebuild();return true;
}
void observe_live_optics_fixture(MoonFlightApp& app,MoonFlightCanvas& view){
    if(!app.has_meta("live_optical_fixture"))return;
    auto proof=Json::parse(std::string(String(app.get_meta("fixture_verification")).utf8().get_data()));
    const auto& e=view.effect_counts;proof["frames"]=int(number(proof,"frames"))+1;proof["timeS"]=app.sim->time;
    proof["paused"]=app.sim->paused;proof["scale"]=app.ship_scale;proof["warp"]=app.sim->warp;proof["cameraPanM"]={app.camera.x,app.camera.y};
    for(auto field:{"gunRoundTraces","hotCiwsTracers","presentedOpticalContacts","kkvPhysicalBodies","kkvDirectionalMarkers","kkvUnresolvedActiveJets","visibleHostileKkvBodies","afterglowSegments","sampledRoundSegments","roundSegmentBudgetDropped"}){
        const bool shown=number(e,field)>0;auto& n=proof["framesWith"][field];if(!n.is_number())n=0;if(shown)n=int(n)+1;
    }
    if(number(e,"presentedRoundSegments")>0||number(e,"presentedOpticalContacts")>0){
        auto& frames=proof["liveSamples"];if(!frames.is_array())frames=Json::array();
        if(frames.size()<240)frames.push_back({{"t",app.sim->time},{"rail",number(e,"gunRoundTraces")},{"ciws",number(e,"hotCiwsTracers")},{"hit",number(e,"presentedOpticalContacts")},{"aged",number(e,"afterglowSegments")},{"coolestRGB",e.value("coolestRoundRGB",Json::array())}});
    }
    app.set_meta("fixture_verification",String::utf8(proof.dump().c_str()));
    auto kind=text(proof,"case");const auto& totals=proof["framesWith"];
    bool result=kind=="flight-optics-live-near"?number(e,"gunRoundTraces")>0:
       kind=="flight-optics-live-mid"?number(e,"hotCiwsTracers")>0:
       kind=="flight-optics-live-warp"?number(e,"presentedOpticalContacts")>0:
       number(e,"visibleHostileKkvBodies")>0&&number(e,"kkvUnresolvedActiveJets")>0;
    if(result&&number(totals,"afterglowSegments")>1&&number(proof,"frames")>=24)app.set_meta("capture_ui_after_simulation_seconds",0.);
}
}
