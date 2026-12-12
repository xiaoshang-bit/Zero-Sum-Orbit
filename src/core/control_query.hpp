#pragma once
#include "simulation.hpp"
#include "cheats.hpp"

namespace moonflight::detail {
// Internal counterpart of Simulation::controllable for an already classified
// controller list. Classification saves unrelated catalog lookups; all mutable
// crew, enablement, electrical and command-link state remains a fresh read.
template<class ControllerUnits>
bool controllable_from_units(const Simulation& sim,const Ship& ship,const ControllerUnits& units) {
    if(ship.crashed||(ship.faction=="enemy"&&!ship.ai))return false;
    double crew=0,manifest=0;bool probe=false;
    for(const auto& unit:units){const auto& p=*unit.part;const auto& d=*unit.definition;if(flag(p,"destroyed")||!flag(p,"attached",true))continue;
        if(text(d,"category")=="crew"){manifest+=number(p,"crewCount",number(d,"crewCapacity"));if(!flag(p,"crewDisabled")&&!flag(p,"electronicsFailed"))crew+=number(p,"crewAlive",number(p,"crewCount",number(d,"crewCapacity")));}
        if(text(d,"controllerKind")=="probe"&&flag(p,"enabled",true)&&!flag(p,"electronicsFailed"))probe=true;
    }
    bool powered=flight_cheat(sim.settings,ship,"infiniteElectricity")||number(ship.stats,"energyWh")>1e-8||number(ship.runtime,"generationW")>=std::max(1.,number(ship.runtime,"basePowerW"));
    if(!powered)return false;if(crew>0)return true;
    bool autonomous=ship.ai&&ship.runtime.contains("combatAI")&&ship.runtime["combatAI"].is_object()&&flag(ship.runtime["combatAI"],"active");
    return manifest==0&&probe&&(autonomous||(ship.runtime.contains("commandLink")&&flag(ship.runtime["commandLink"],"connected")));
}
}
