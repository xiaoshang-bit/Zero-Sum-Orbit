#include "airburst_fixtures.hpp"
#include "godot/app.hpp"
#include "core/systems.hpp"
#include <stdexcept>

using namespace moonflight;
namespace godot {
namespace {
Json armor(const std::string& id,double thickness){
    Json layers=Json::array();
    // Keep the intended total shielding within the editor's 50 mm/layer limit.
    for(int i=0;thickness>0;++i){double plate=std::min(50.,thickness);layers.push_back({{"id",id+"-"+std::to_string(i)},{"materialId","M-14"},{"thicknessMm",plate},{"gapMm",0.}});thickness-=plate;}
    return layers;
}
Json evidence(const std::string& kind,const Json& events,const Json& fragments,double now,bool nuclear,double target_temperature){
    const Json* burst=nullptr;int bursts=0,hits=0,live=0;double remaining_mass=0;
    for(const auto& event:events)if(text(event,"type")==std::string(nuclear?"nuclear-burst":"fragment-burst")){burst=&event;++bursts;}
    if(!burst||bursts!=1)throw std::runtime_error("Airburst fixture requires exactly one real payload detonation");
    auto parent=text(*burst,"projectileId");
    for(const auto& event:events)if(text(event,"sourceProjectileId")==parent&&event.contains("energyJ"))++hits;
    for(const auto& p:fragments)if(text(p,"kind")=="fragment-piece"&&text(p,"sourceProjectileId")==parent){++live;remaining_mass+=number(p,"massKg");}
    double age=now-number(*burst,"time");if(age<.015-1e-6||age>.04+1e-6)throw std::runtime_error("Airburst fixture capture missed the short physical flash");
    if(!nuclear&&(number(*burst,"fragments")<=0||hits<=0||live<=0))throw std::runtime_error("Airburst fixture needs both actual fragment contacts and surviving moving shards");
    if(nuclear&&target_temperature<=285)throw std::runtime_error("Nuclear fixture did not heat its physical target");
    return {{"case",kind},{"type",text(*burst,"type")},{"burstCount",bursts},{"burstTime",number(*burst,"time")},{"burstPosition",(*burst)["position"]},{"burstVelocity",(*burst)["velocity"]},{"headingRad",number(*burst,"headingRad")},{"captureTime",now},{"captureAgeS",age},{"actualFragments",number(*burst,"fragments")},{"activeFragments",live},{"remainingFragmentMassKg",remaining_mass},{"hitCount",hits},{"sourceMassKg",number(*burst,"sourceMassKg")},{"reason",text(*burst,"reason")},{"targetTemperatureK",target_temperature},{"realPhysics",true}};
}
void configure_view(MoonFlightApp& app,const std::string& kind,bool particles){
    app.preferences["showEffects"]=true;app.preferences["showParticles"]=particles;app.preferences["showShadows"]=true;
    app.sim->paused=true;app.paused_before_menu=true;app.started=true;app.map_view=false;app.flight_drawer="";app.camera={};
    app.set_meta("performance_fixture",String::utf8(("fixture:"+kind).c_str()));
}
}
bool apply_airburst_fixture(MoonFlightApp& app,const std::string& kind){
    const bool lab=kind=="airburst-lab"||kind=="airburst-lab-nuclear";
    const bool nuclear=kind=="airburst-nuclear"||kind=="airburst-lab-nuclear";
    const bool particles=kind!="airburst-particles-off";
    if(!lab&&kind!="airburst-flight"&&kind!="airburst-nuclear"&&kind!="airburst-particles-off")return false;
    configure_view(app,kind,particles);app.cancel_laboratory();app.lab_running=false;
    auto target=app.catalog->default_part("tank-medium","p-airburst-target");target["fuelKg"]=0.;target["tankFrame"]=true;target["armor"]=armor("a-airburst-target",nuclear?100.:3.);
    Json blueprint={{"name","原生空爆物理验证"},{"rootId","p-airburst-target"},{"parts",Json::array({target})}};
    if(lab){
        app.page="lab";app.lab_parameters={{"blueprint",blueprint},{"sourceBlueprint",blueprint},{"targetPartId","p-airburst-target"},{"mode","impact"},{"kind",nuclear?"nuclear":"fragment"},{"massKg",.5},{"speedMS",200.},{"widthM",.1},{"heightM",.1},{"materialId","M-14"},{"face","front"},{"angleDeg",0.},{"offsetM",0.},{"burstDistanceM",5.},{"recordTimeline",true}};
        app.lab_session=std::make_shared<LaboratorySession>(*app.catalog,app.lab_parameters);app.lab_session->advance(.15,0);auto report=app.lab_session->report();app.lab_elapsed=number(report,"time");
        auto proof=evidence(kind,report["events"],report["weapons"],app.lab_elapsed,nuclear,number(report["parts"][0],"temperatureK",285));
        app.lab_parameters["lastReport"]=std::move(report);app.set_meta("lab_source",String("plate"));app.set_meta("lab_weapon_family",String("kkv"));app.set_meta("lab_particles",particles);app.set_meta("lab_auto_frame",false);app.set_meta("lab_view_scale",40.);app.set_meta("lab_view_pan",Vector2());app.set_meta("fixture_verification",String::utf8(proof.dump().c_str()));
    }else{
        app.page="flight";app.editor->set_blueprint(blueprint);app.sim->reset(blueprint,false);auto* player=app.sim->player();player->state=circular_state("earth",400,0);player->state.theta=player->hold_angle=0;
        Simulation auxiliary(app.catalog.get());auto radio=app.catalog->default_part("crew-cabin","p-airburst-source");radio["crewFrame"]=true;radio["armor"]=armor("a-airburst-source",100.);auxiliary.reset({{"name","空爆测试发射平台"},{"rootId","p-airburst-source"},{"parts",Json::array({radio})}},false);auto source=*auxiliary.player();source.id="airburst-source";source.faction=player->faction;source.state=player->state;source.state.x-=.08;app.sim->ships.push_back(source);
        auto state=app.sim->player()->state;state.x+=.03;state.vx-=.2;state.theta=PI;
        app.sim->projectiles.push_back({{"id","airburst-payload"},{"kind",nuclear?"nuclear":"fragment"},{"ownerId","airburst-source"},{"ownerFaction",source.faction},{"targetId","ship:"+app.sim->player_id},{"state",state_to_json(state)},{"massKg",.5},{"dryMassKg",.5},{"radiusM",.025},{"burstDistanceKm",.005},{"health",100.},{"temperatureK",285.},{"status","disabled"},{"guidanceFailed",true},{"remainingDvMS",0.},{"age",2.}});
        app.sim->settings["realtimeBudget"]=false;app.sim->systems_step=update_systems;app.sim->advance(.15);app.sim->paused=true;
        auto proof=evidence(kind,app.sim->events,app.sim->projectiles,app.sim->time,nuclear,number(app.sim->player()->parts[0],"temperatureK",285));proof["particlesEnabled"]=particles;app.set_meta("fixture_verification",String::utf8(proof.dump().c_str()));app.ship_scale=40.;app.camera={0,0};
    }
    app.rebuild();return true;
}
}
