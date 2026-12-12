#include "core/combat_benchmark.hpp"
#include "core/systems.hpp"
#include <iostream>

using namespace moonflight;
namespace {
int checks=0;
void require(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
bool weapon(const Json& definition){return definition.contains("gunId")||definition.contains("laserId")||definition.contains("weaponId");}
void load_launcher(Json& part,int count){
    auto& slots=part["ammoSlots"];for(size_t i=0;i<slots.size();++i)slots[i]=int(i)<count;
    part["ammo"]=count;
}
Simulation scene(Catalog& catalog){
    Simulation sim(&catalog);setup_combat_benchmark(sim,"mixed-defense");
    sim.settings.erase("combatBenchmark");
    for(auto& ship:sim.ships){
        ship.runtime["combatAI"]["eligible"]=true;
        ship.runtime["combatAI"]["disabled"]=false;
        if(ship.faction=="friendly")set_friendly_ai_proxy(sim,ship.id,true);
        else set_enemy_ai(sim,"ship:"+ship.id,true);
        ship.runtime["combatAI"]["nextDecisionS"]=1e9;
    }
    return sim;
}
Ship& enemy(Simulation& sim){for(auto& ship:sim.ships)if(ship.faction=="enemy")return ship;throw std::runtime_error("enemy fixture missing");}
void check_waiting(const Ship& ship){
    require(flag(ship.runtime.at("combatAI"),"active")&&!flag(ship.runtime.at("combatAI"),"disabled"),"usable hardware keeps waiting pilot active");
    require(number(ship.runtime.at("combatAI"),"nextDecisionS")==1e9,"predecision hardware check preserves decision time");
}
}
int main(){try{
    Catalog catalog;catalog.load("godot/data");
    // Permission changes must clear even damaged/disabled weapon latches before
    // the next decision. Membership filtering must not skip these live writes.
    for(const bool global_disable:{false,true}){
        auto sim=scene(catalog);auto& ship=enemy(sim);
        ship.runtime["aiWeaponsEnabled"]=!global_disable;
        ship.runtime["aiWeaponPermissions"]={{"gun",global_disable},{"laser",global_disable},{"kkv",true}};
        size_t guns=0,lasers=0;
        for(auto& part:ship.parts){const auto& d=catalog.definition(part);
            if(d.contains("gunId")){part["gunFiring"]=true;part["enabled"]=false;++guns;}
            if(d.contains("laserId")){part["laserFiring"]=true;part["electronicsFailed"]=true;++lasers;}
        }
        require(guns>0&&lasers>0,"permission fixture contains both continuous weapon types");
        const auto random=sim.rng_state;update_systems(sim,0);
        for(const auto& part:ship.parts){const auto& d=catalog.definition(part);
            if(d.contains("gunId"))require(!flag(part,"gunFiring"),"waiting pilot immediately clears disabled gun latch");
            if(d.contains("laserId"))require(!flag(part,"laserFiring"),"waiting pilot immediately clears failed laser latch");
        }
        check_waiting(ship);require(sim.rng_state==random,"waiting checks do not consume RNG");
    }
    {
        auto sim=scene(catalog);auto& ship=enemy(sim);Json* launcher=nullptr;
        for(auto& part:ship.parts){const auto& d=catalog.definition(part);if(!weapon(d))continue;
            if(d.contains("weaponId")&&!launcher){launcher=&part;part["enabled"]=true;load_launcher(part,1);}
            else part["enabled"]=false;
        }
        require(launcher!=nullptr,"launcher-only fixture contains a real VLS");
        const auto launcher_id=text(*launcher,"id"),launcher_type=text(*launcher,"typeId");
        update_systems(sim,0);check_waiting(ship);
        load_launcher(*launcher,0);update_systems(sim,0);
        require(flag(ship.runtime.at("combatAI"),"disabled"),"last launcher ammo depletion stops enemy before decision timer");
        require(text(ship.runtime.at("combatAI"),"reason")=="Usable weapons depleted or destroyed","depleted pilot retains production stop reason");
        load_launcher(*launcher,1);set_enemy_ai(sim,"ship:"+ship.id,true);ship.runtime["combatAI"]["nextDecisionS"]=1e9;
        update_systems(sim,0);check_waiting(ship);
        // A public part replacement between queries must rebuild classification;
        // restoring the same ID must not revive a previous capability list.
        *launcher=catalog.default_part("battery-5kwh",launcher_id);
        update_systems(sim,0);
        require(flag(ship.runtime.at("combatAI"),"disabled"),"same-ID weapon replacement is visible immediately");
        *launcher=catalog.default_part(launcher_type,launcher_id);load_launcher(*launcher,1);
        set_enemy_ai(sim,"ship:"+ship.id,true);ship.runtime["combatAI"]["nextDecisionS"]=1e9;
        update_systems(sim,0);check_waiting(ship);
    }
    {
        auto sim=scene(catalog);auto& ship=*sim.player();
        for(auto& part:ship.parts)if(weapon(catalog.definition(part)))part["enabled"]=false;
        const auto random=sim.rng_state;update_systems(sim,0);
        require(friendly_ai_proxy_enabled(ship),"unarmed friendly pilot keeps explicit proxy authority between decisions");
        check_waiting(ship);require(sim.rng_state==random,"unarmed friendly waiting path preserves RNG");
    }
    {
        auto sim=scene(catalog);auto& ship=enemy(sim);
        for(auto& part:ship.parts){const auto& d=catalog.definition(part);
            if(d.contains("controllerKind")||text(d,"category")=="crew")part["electronicsFailed"]=true;
        }
        update_systems(sim,0);
        require(flag(ship.runtime.at("combatAI"),"disabled"),"controller failure stops enemy before decision timer");
        require(text(ship.runtime.at("combatAI"),"reason")=="Controller disabled","hardware failure retains production stop reason");
    }
    std::cout<<"AI predecision hardware: "<<checks<<" checks passed\n";return 0;
}catch(const std::exception& error){std::cerr<<"AI predecision hardware failed after "<<checks<<": "<<error.what()<<'\n';return 1;}}
