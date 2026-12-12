#include "core/systems.hpp"
#include "core/armor_frame.hpp"
#include <cstring>
#include <iostream>
#include <typeinfo>

using namespace moonflight;
namespace {
int checks=0;Json evidence=Json::array();
void require(bool okay,const std::string& why){++checks;if(!okay)throw std::runtime_error(why);}
Json layers(int count){Json out=Json::array();for(int i=0;i<count;++i)out.push_back({{"id","layer-"+std::to_string(i)},{"materialId",i%2?"M-06":"M-14"},{"thicknessMm",3.+i},{"gapMm",i?100.:0.}});return out;}
void public_sequence(Catalog& catalog,Json part,double energy,const Json& contact){
    const auto before=part.dump();const double residual=impact_damage_residual_at(catalog,part,energy,.0001,contact);
    require(part.dump()==before,"residual preparation is read-only");
    auto result=impact_damage_at(catalog,part,energy,.0001,contact);const double committed=number(result,"residualJ");
    require(std::memcmp(&residual,&committed,sizeof(double))==0,"public preview and commit preserve exact residual arithmetic");
    evidence.push_back({{"case","public-sequence"},{"input",Json::parse(before)},{"contact",contact},{"energyJ",energy},{"residualJ",residual},{"part",part},{"report",result}});
}
void rejected_public(Catalog& catalog,const Json& source,double energy,double area,const Json& contact){
    std::string preview_type,preview_error,commit_type,commit_error;auto input=source;
    try{impact_damage_residual_at(catalog,input,energy,area,contact);}catch(const std::exception& error){preview_type=typeid(error).name();preview_error=error.what();}
    require(input.dump()==source.dump(),"failed preview preserves its source");
    try{impact_damage_at(catalog,input,energy,area,contact);}catch(const std::exception& error){commit_type=typeid(error).name();commit_error=error.what();}
    require(!preview_error.empty()&&preview_type==commit_type&&preview_error==commit_error,"public validation retains exception type and message");
    require(input.dump()==source.dump(),"failure before a later bad layer preserves earlier wear atomically");
    evidence.push_back({{"case","public-rejection"},{"source",source},{"contact",contact},{"energyJ",energy},{"area",area},{"exceptionType",commit_type},{"error",commit_error},{"after",input}});
}
void rejected_wear(Catalog& catalog,Json part){
    const auto before=part.dump();std::string error,type;
    try{impact_damage_at(catalog,part,1e9,.001,{{"face","front"},{"atM",0.}});}catch(const std::exception& caught){error=caught.what();type=typeid(caught).name();}
    require(!error.empty(),"noncanonical wear keeps its original failure");
    require(before==part.dump(),"later malformed wear does not partially commit earlier layers");
    evidence.push_back({{"case","commit-wear-rejection"},{"source",Json::parse(before)},{"after",part},{"exceptionType",type},{"error",error}});
}
Simulation target(Catalog& catalog,Json part){
    Simulation sim(&catalog);Ship ship;ship.id="p-impact-target";ship.name=ship.id;ship.faction="friendly";
    ship.state={0,1e6,0,0,0,0,0};ship.parts.push_back(std::move(part));ship.stats=catalog.mass_properties(ship.parts);
    ship.blueprint={{"name",ship.id},{"rootId",ship.parts[0]["id"]},{"parts",ship.parts}};
    sim.ships.push_back(std::move(ship));sim.player_id=sim.ships[0].id;return sim;
}
Json round(State state,const std::string& id){return {{"id",id},{"kind","bullet"},{"ownerId","external"},{"state",state_to_json(state)},{"massKg",.04},{"radiusM",.012},{"health",1.},{"age",0.},{"status","ballistic"},{"maxAgeS",20.}};}
Json world(const Simulation& sim){Json ships=Json::array();for(const auto& ship:sim.ships)ships.push_back({{"ship",ship.to_json()},{"stats",ship.stats}});return {{"ships",ships},{"projectiles",sim.projectiles},{"debris",sim.expanded_debris_records()},{"events",sim.events},{"time",sim.time},{"rng",sim.rng_state},{"nextId",sim.next_id}};}
void live(Catalog& catalog,const std::string& label,Json part,State incoming,bool ricochet=false,bool invalid_tank=false){
    auto sim=target(catalog,std::move(part));
    if(invalid_tank)sim.ships[0].parts[0]["tankMaterialProtection"]=false;
    sim.projectiles.push_back(round(incoming,"r-impact-preparation"));
    // Use the public production path. These are actual swept hits, with no
    // synthetic contact injection and no test-only implementation switch.
    sim.time=.02;sim.ships[0].state.t=sim.time;std::string exception_type,error;
    try{update_systems(sim,.02);}catch(const std::exception& caught){exception_type=typeid(caught).name();error=caught.what();}
    if(invalid_tank){require(!error.empty()&&exception_type==typeid(std::invalid_argument).name(),"live preview rejects malformed tank state before damage commit");}
    else{
        require(error.empty(),label+": live update succeeds");size_t contacts=0;bool bounced=false;
        for(const auto& event:sim.events)if(text(event,"type")=="kinetic-contact"){
            ++contacts;bounced=bounced||flag(event,"ricochet");
            const double incident=number(event,"energyJ"),deposited=number(event,"depositedEnergyJ"),retained=number(event,"retainedNormalEnergyJ");
            require(std::abs(incident-deposited-retained)<=std::max(1e-8,std::abs(incident)*1e-12),"live contact accounts for incident normal energy once");
            require(deposited>=0&&deposited<=incident+1e-8,"damage commit does not create a second incident energy reservoir");
        }
        require(contacts>0,label+": fixture reaches real damage commit");
        if(ricochet)require(bounced,"oblique layered target exercises preview with changed rebound damage energy");
    }
    evidence.push_back({{"case",label},{"exceptionType",exception_type},{"error",error},{"state",world(sim)}});
}
}
int main(int argc,char** argv){try{
    Catalog catalog;catalog.load("godot/data");
    for(const auto* type:{"structural-side-plate","tank-small","armor-frame"})for(int count:{0,2,8})for(const auto* kind:{"impact","laser"}){
        auto part=catalog.default_part(type,"p-preparation");part["armor"]=layers(count);
        if(std::string(type)=="tank-small")part["tankMaterial"]="sic";
        Json hit={{"face","top"},{"atM",.0125},{"kind",kind},{"timeS",1.},{"spherical",true},{"diameterM",.004},{"speedMS",7000.},{"angleDeg",30.}};
        public_sequence(catalog,part,1e6,hit);
    }
    auto ble=catalog.default_part("structural-side-plate","p-ble");ble["size"]={{"width",2.},{"height",2.}};
    ble["armor"]=Json::array({{{"id","rear"},{"materialId","M-14"},{"thicknessMm",3.},{"gapMm",0.}},{{"id","bumper"},{"materialId","M-14"},{"thicknessMm",1.},{"gapMm",100.}}});
    public_sequence(catalog,ble,1e6,{{"face","front"},{"spherical",true},{"diameterM",.004},{"speedMS",7000.},{"angleDeg",30.}});
    auto unknown=ble;unknown["armor"][0]["materialId"]="missing-material";rejected_public(catalog,unknown,1e6,.001,Json::object());
    auto malformed=ble;malformed["armor"][0]["damageSites"]="invalid";rejected_wear(catalog,malformed);
    rejected_public(catalog,ble,-1.,.001,Json::object());rejected_public(catalog,ble,1.,0.,Json::object());
    rejected_public(catalog,ble,1.,.001,{{"face","invalid"}});
    auto plate=catalog.default_part("structural-side-plate","p-live-plate");plate["size"]={{"width",.3},{"height",8.}};plate["plateMaterialId"]="M-14";
    auto thick=plate;thick["armor"]=Json::array();for(int i=0;i<8;++i)thick["armor"].push_back({{"id","thick-"+std::to_string(i)},{"materialId","M-14"},{"thicknessMm",50.},{"gapMm",0.}});
    live(catalog,"oblique-preview-and-commit",thick,{-.014,1e6+.005,1.545,-.414,0,0,0},true);
    live(catalog,"ordinary-no-preview",plate,{0,1e6+.005,0,-6,0,0,0});
    auto tank=catalog.default_part("tank-small","p-live-tank");tank["tankMaterial"]="sic";tank["fuelKg"]=std::min(10.,number(catalog.definition(tank),"capacityKg"));
    require(number(tank,"fuelKg")>0,"liquid fixture carries real fuel and exercises residual preview");
    tank["tankMaterialProtection"]={{"materialId","obsolete"}};
    live(catalog,"liquid-preview-removes-obsolete-protection",tank,{0,1e6+.05,0,-6,0,0,0});
    live(catalog,"liquid-preview-validation-failure",tank,{0,1e6+.05,0,-6,0,0,0},false,true);
    if(argc==3&&std::string(argv[1])=="--output")write_json_file(argv[2],evidence);
    std::cout<<"Impact preparation reuse: "<<checks<<" checks; "<<evidence.size()<<" baseline-comparable public and live-impact cases\n";return 0;
}catch(const std::exception& error){std::cerr<<"Impact preparation reuse failed after "<<checks<<": "<<error.what()<<'\n';return 1;}}
