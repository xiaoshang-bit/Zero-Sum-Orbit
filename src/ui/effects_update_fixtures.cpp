#include "effects_update_fixtures.hpp"
#include "godot/app.hpp"
#include "core/damage_effects.hpp"
#include "core/debris.hpp"
using namespace moonflight;
namespace godot {
bool apply_effects_update_fixture(MoonFlightApp& app,const std::string& kind){
    std::string rupture_kind=kind;double rupture_age=.12;for(const auto* base:{"rupture-cryo","rupture-cabin"}){if(kind==std::string(base)+"-late"){rupture_kind=base;rupture_age=.5;}if(kind==std::string(base)+"-expired"){rupture_kind=base;rupture_age=3.2;}}
    if(rupture_kind=="rupture-cryo"||rupture_kind=="rupture-cabin"||rupture_kind=="rupture-warm"||rupture_kind=="rupture-dry"||rupture_kind=="rupture-legacy-shard"){
        const bool crew=rupture_kind=="rupture-cabin"||rupture_kind=="rupture-dry"||rupture_kind=="rupture-legacy-shard";auto p=app.catalog->default_part(crew?"crew-cabin-long":"tank-medium","p-rupture");
        if(!crew){p["fuelId"]=rupture_kind=="rupture-warm"?"liquid-rp1":"liquid-oxygen";p["fuelKg"]=number(app.catalog->definition(p),"capacityKg")*.7;}if(rupture_kind=="rupture-dry")p["pressureKPa"]=0.;
        app.editor->set_blueprint({{"name","有限介质真空解体扩散云"},{"rootId","p-rupture"},{"parts",Json::array({p})}});app.sim->reset(app.editor->blueprint,false);auto* ship=app.sim->player();ship->state=circular_state("earth",400,0);ship->state.theta=ship->state.omega=ship->state.vx=ship->state.vy=0.;
        if(rupture_kind=="rupture-dry")ship->parts[0]["pressureKPa"]=0.;auto before=ship->stats;ship->parts[0]["destroyed"]=true;ship->parts[0]["attached"]=false;ship->parts[0]["health"]=0.;auto random=app.sim->rng_state;emit_destroyed_debris(*app.sim,*ship,before);size_t clouds=0,fragments=0;double mass_before=0;Json inventory=Json::array();
        if(rupture_kind=="rupture-legacy-shard")for(auto& piece:app.sim->debris){piece.erase("cppDestructionCloud");if(flag(piece,"cppFragment")){auto& source=piece["fragmentSource"];source["breached"]=true;source["pressureKPa"]=101.3;source["pressureLeakKPaS"]=8.;source["thermalRunaway"]=true;source["temperatureK"]=1100.;}}
        for(const auto& piece:app.sim->debris){clouds+=piece.contains("cppDestructionCloud");fragments+=flag(piece,"cppFragment");mass_before+=number(piece,"fuelKg");}app.sim->settings["localVacuum"]=true;advance_debris(*app.sim,rupture_age);app.sim->time=rupture_age;ship->state.t=rupture_age;
        size_t active_clouds=0;for(const auto& piece:app.sim->debris){if(piece.contains("cppDestructionCloud")){const auto& cloud=piece["cppDestructionCloud"];double age=app.sim->time-number(cloud["birthState"],"t");active_clouds+=age>=0&&age<number(cloud,"lifetimeS");}if(piece.contains("cppDestructionCloud")||flag(piece,"cppFluidRemnant"))inventory.push_back(piece);}
        app.sim->paused=true;app.started=true;app.page="flight";app.map_view=false;app.ship_scale=rupture_kind=="rupture-legacy-shard"?100:22;app.camera={};app.flight_drawer="";app.flight_part_id.clear();app.preferences["showEffects"]=true;app.preferences["showParticles"]=true;
        app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"imposedCompleteShellFailure",true},{"ageS",rupture_age},{"finiteCloudsAtBirth",clouds},{"activeClouds",active_clouds},{"physicalFragments",fragments},{"initialRemnantFuelKg",mass_before},{"randomUnchanged",random==app.sim->rng_state},{"legacyInheritedEmitters",rupture_kind=="rupture-legacy-shard"},{"inventory",inventory}}.dump().c_str()));app.rebuild();return true;
    }
    const bool impact_stress=kind=="effects-particle-stress",stress=kind=="effects-glow-stress"||impact_stress,off=kind=="effects-glow-off";
    if(kind!="effects-radiators"&&!stress&&!off)return false;
    Json parts=Json::array(),inventory=Json::array();const int count=stress?60:3;
    for(int i=0;i<count;++i){auto p=app.catalog->default_part("radiator-panel","p-glow-"+std::to_string(i),stress?(i%10-4.5)*3.4:(i-1)*4.,stress?(2.5-i/10)*3.2:0);p["size"]={{"width",3.},{"height",2.5}};p["panelFrameMaterialId"]="none";p["radiatorMaterialId"]=i%3==2?"graphite-copper":"al-white";parts.push_back(p);}
    app.editor->set_blueprint({{"name","散热板冷态 / 高温 / 过载热辐射"},{"rootId","p-glow-0"},{"parts",parts}});app.sim->reset(app.editor->blueprint,false);app.sim->ships.resize(1);auto* ship=app.sim->player();ship->parts=app.editor->blueprint["parts"];
    for(size_t i=0;i<ship->parts.size();++i){auto& p=ship->parts[i];double t=stress?900+double(i%10)*55:i==0?285.:i==1?1000.:1450.;p["temperatureK"]=t;p["health"]=number(app.catalog->definition(p),"hp");p["attached"]=true;p["destroyed"]=false;auto e=thermal_emission(t,number(app.catalog->definition(p),"emissivity"));inventory.push_back({{"id",text(p,"id")},{"temperatureK",t},{"thermalVisible",e.visible}});}
    ship->stats=app.catalog->mass_properties(ship->parts);ship->state=circular_state("earth",400,0);ship->state.theta=0;app.sim->paused=true;app.started=true;app.page="flight";app.map_view=false;app.ship_scale=stress?32:92;app.camera={};app.flight_drawer="";app.flight_part_id.clear();app.preferences["showEffects"]=!off;app.preferences["showParticles"]=!off;
    if(impact_stress){
        // This frozen presentation bench advances only the ejecta age. Keep
        // its source stationary so orbital bulk velocity cannot carry every
        // cloud hundreds of metres away from the unadvanced test hull.
        ship->state.vx=ship->state.vy=ship->state.omega=0;app.sim->settings["localVacuum"]=true;
        for(auto& p:ship->parts){auto contact=with_impact_kinematics(Json{{"kind","impact"},{"face","top"},{"timeS",0.},{"diameterM",.07}},ship->state,p,ship->stats,{0,1},{0,-200});record_surface_impact(*app.catalog,p,contact,10000,5000);}app.sim->time=.001;ship->state.t=.001;
    }
    app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"inventory",inventory},{"initialThermalState",true},{"imposedImpactSites",impact_stress},{"stationarySourceBench",impact_stress},{"effectsEnabled",!off},{"stress",stress}}.dump().c_str()));app.rebuild();return true;
}
}
