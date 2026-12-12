#include "core/reactor.hpp"
#include "core/simulation.hpp"
#include <iostream>
#include <typeinfo>

namespace moonflight {
struct ReactorStatsReuseTestAccess {
    static void refresh(Simulation& sim,Ship& ship){sim.refresh_stats(ship);}
    static void clear(Simulation& sim){sim.stats_cache_.clear();}
};
}
using namespace moonflight;
namespace {
int checks=0;
void require(bool value,const std::string& message){++checks;if(!value)throw std::runtime_error(message);}
struct TickScope {
    Catalog& catalog;
    explicit TickScope(Catalog& value):catalog(value){catalog.begin_tick_cache();}
    ~TickScope(){catalog.end_tick_cache();}
};
struct AdvancingScope {
    Simulation& sim;
    explicit AdvancingScope(Simulation& value):sim(value){sim.is_advancing=true;}
    ~AdvancingScope(){sim.is_advancing=false;}
};
Simulation fixture(Catalog& catalog){
    Simulation sim(&catalog);auto part=catalog.default_part("generator-fission","p-reactor-reuse");
    sim.reset({{"name","Reactor stats reuse"},{"rootId",part["id"]},{"parts",Json::array({part})}},false);
    auto& reactor=sim.player()->parts[0];advance_reactor(reactor,catalog.definition(reactor),12.5);
    sim.refresh_ship_stats(*sim.player());return sim;
}
struct Outcome {std::string type,message;};
Outcome refresh(Simulation& sim){
    try{ReactorStatsReuseTestAccess::refresh(sim,*sim.player());return {};}
    catch(const std::exception& error){return {typeid(error).name(),error.what()};}
}
Json state(const Simulation& sim){
    auto saved=sim.save();saved.erase("savedAt");
    return {{"ship",sim.player()->to_json()},{"stats",sim.player()->stats},{"save",std::move(saved)}};
}
void compare(Simulation& candidate,const std::string& label,bool invalid=false){
    // Copy BEFORE either refresh. The reference cannot consume the candidate's
    // normalized output or inherit a usable whole-stats cache entry.
    Simulation reference=candidate;reference.is_advancing=false;
    ReactorStatsReuseTestAccess::clear(reference);
    AdvancingScope candidate_scope(candidate),reference_scope(reference);
    const auto actual=refresh(candidate),expected=refresh(reference);
    require(actual.type==expected.type&&actual.message==expected.message,label+": same exception type and message as conservative refresh");
    require(invalid?!actual.type.empty():actual.type.empty(),label+": expected success/rejection");
    // dump preserves numeric JSON types and +/-zero, unlike Json operator==.
    require(state(candidate).dump()==state(reference).dump(),label+": complete ship/stats/save match after refresh");
}
template<class Edit>void exercise(Catalog& catalog,const std::string& label,Edit edit,bool invalid=false){
    auto sim=fixture(catalog);compare(sim,label+" warm");compare(sim,label+" cached");
    edit(sim,sim.player()->parts[0]);compare(sim,label+" mutation",invalid);
    if(!invalid)compare(sim,label+" repeated");
}
}
int main(){try{
    Catalog catalog;catalog.load("godot/data");TickScope ticks(catalog);
    exercise(catalog,"unchanged running reactor",[](Simulation&,Json&){});
    exercise(catalog,"manual shutdown retains decay heat",[](Simulation&,Json& part){part["enabled"]=false;});
    exercise(catalog,"overheat scram",[](Simulation&,Json& part){part["temperatureK"]=905.;});
    exercise(catalog,"quarter-health shell failure",[&](Simulation&,Json& part){part["health"]=number(catalog.definition(part),"hp")*.25;});
    exercise(catalog,"coolant loss retains shutdown cause",[](Simulation&,Json& part){part["breached"]=true;part["reactorShutdownReason"]="previous penetration";});
    exercise(catalog,"control failure",[](Simulation&,Json& part){part["electronicsFailed"]=true;});
    exercise(catalog,"transferred thermal source",[](Simulation&,Json& part){clear_reactor_inventory(part,true);});
    exercise(catalog,"inventory writer outside dirty API",[](Simulation&,Json& part){part["reactorDecayEnergyJ"][0]=part["reactorDecayEnergyJ"][0].get<double>()+17.;});
    exercise(catalog,"source normalization and output repair",[](Simulation&,Json& part){
        part.erase("reactorStatus");part["lastGeneratorPowerW"]="stale output";
        part["lastGeneratorWasteW"]=0;part["reactorDecayHeatW"]=0;
    });
    exercise(catalog,"same-ID part replacement",[&](Simulation&,Json& part){
        const auto id=text(part,"id");part=catalog.default_part("generator-fission-100",id);
    });
    exercise(catalog,"cold disabled inventory",[](Simulation&,Json& part){clear_reactor_inventory(part,false);part["enabled"]=false;});
    exercise(catalog,"bad raw inventory",[](Simulation&,Json& part){part["reactorDecayEnergyJ"][0]=-1.;},true);
    exercise(catalog,"bad inventory shape",[](Simulation&,Json& part){part["reactorDecayEnergyJ"].push_back(0.);},true);
    exercise(catalog,"bad flag type",[](Simulation&,Json& part){part["reactorCoreExposed"]=1;},true);
    exercise(catalog,"invalid nested fragment source",[](Simulation&,Json& part){part["fragmentSource"]={{"reactorFissionEnergyJ",-1.}};},true);
    std::cout<<"Reactor statistics reuse: "<<checks<<" exact oracle checks passed\n";return 0;
}catch(const std::exception& error){std::cerr<<"Reactor statistics reuse failed after "<<checks<<": "<<error.what()<<'\n';return 1;}}
