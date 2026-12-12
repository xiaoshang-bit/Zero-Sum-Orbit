#include "core/systems.hpp"
#include <cstring>
#include <iostream>

using namespace moonflight;
namespace {
int checks=0;
void require(bool okay,const char* message){++checks;if(!okay)throw std::runtime_error(message);}
Json snapshot(const Simulation& sim){
    Json ships=Json::array();for(const auto& ship:sim.ships)ships.push_back({{"ship",ship.to_json()},{"stats",ship.stats}});
    return {{"ships",ships},{"projectiles",sim.projectiles},{"debris",sim.expanded_debris_records()},
        {"beams",sim.beams},{"events",sim.events},{"time",sim.time},{"rng",sim.rng_state},{"nextId",sim.next_id}};
}
}
int main(int argc,char** argv){try{
    Catalog catalog;catalog.load("godot/data");
    auto tank=catalog.default_part("tank-small","p-ble-liquid-tank");
    tank["tankFrame"]=true;tank["tankMaterial"]="aluminum-foil";
    tank["armor"]=Json::array({
        {{"id","rear"},{"materialId","M-14"},{"thicknessMm",3.},{"gapMm",0.}},
        {{"id","bumper"},{"materialId","M-14"},{"thicknessMm",1.},{"gapMm",100.}}
    });
    tank["fuelKg"]=std::min(10.,number(catalog.definition(tank),"capacityKg"));
    require(number(tank,"fuelKg")>0,"real liquid fuel enables the production residual-preview branch");
    // Construct the legal live record directly. reset/blueprint normalization
    // migrates integral tank armor into a separate armor-frame part; that would
    // exercise a frame hit instead of the liquid tank's preview/commit token.
    Simulation sim(&catalog);Ship ship;ship.id="p-ble-target";ship.name="Live liquid tank BLE preparation";ship.faction="friendly";
    ship.state={0,1e6,0,0,0,0,0};ship.parts.push_back(tank);ship.stats=catalog.mass_properties(ship.parts);
    ship.blueprint={{"name",ship.name},{"rootId",tank["id"]},{"parts",ship.parts}};
    sim.ships.push_back(std::move(ship));sim.player_id=sim.ships[0].id;auto& target=*sim.player();
    const Json source=target.parts[0];const auto input=snapshot(sim);
    const auto& definition=catalog.definition(source);
    require(text(definition,"category")=="tank"&&number(source,"fuelKg")>0,"live record is a liquid tank");
    require(source.contains("armor")&&source.at("armor").size()==2&&!is_orbital_debris(target),"both BLE layers remain on the actual liquid target");
    require(number(definition,"width")>=.08&&number(definition,"height")>=.08,"real tank dimensions satisfy the restricted BLE size condition");
    // Diameter 4 mm, 7 km/s, normal incidence at the top. The spacing is
    // (3/2 + 100 + 1/2) mm, so spacing/diameter=25.5 and bumper/diameter=.25.
    // Top/bottom contacts must retain layers even when armorSideOnly is true.
    State incoming{0,1e6+.05,0,-7,0,0,0};
    sim.projectiles.push_back({{"id","r-ble-preparation"},{"kind","bullet"},{"ownerId","external"},
        {"state",state_to_json(incoming)},{"massKg",.04},{"radiusM",.002},{"health",1.},
        {"age",0.},{"status","ballistic"},{"maxAgeS",20.}});
    sim.time=.02;target.state.t=sim.time;update_systems(sim,.02);
    const Json* contact=nullptr;
    for(const auto& event:sim.events)if(text(event,"type")=="kinetic-contact"&&text(event,"projectileId")=="r-ble-preparation"){contact=&event;break;}
    require(contact!=nullptr,"actual swept projectile reaches the liquid tank");
    require(text(*contact,"partId")==text(source,"id")&&text(*contact,"shipId")==target.id,"actual contact hits the fuel-bearing tank record, not a migrated armor frame");
    require(target.parts.size()==1&&text(catalog.definition(target.parts[0]),"category")=="tank","damage commit belongs to the same tank with the preview source fuel");
    require(text(*contact,"face")=="top"||text(*contact,"face")=="bottom","normal side contact does not use an open front/back end");
    require(contact->contains("whipple")&&flag(contact->at("whipple"),"valid"),"actual live preview/commit exercises the calibrated two-layer BLE branch");
    require(!flag(*contact,"ricochet")&&number(*contact,"angleDeg")<=60.,"normal BLE contact does not change commit energy through rebound");
    require(number(*contact,"damageEnergyJ")==number(*contact,"energyJ"),"live commit receives the original preview energy at normal incidence");

    // Independently call the unrestricted public APIs on the original source.
    // Source has no local damage yet, so atM=0 gives the same layer integrity.
    Json request={{"kind","impact"},{"face",text(*contact,"face")},{"atM",0.},{"spherical",true},
        {"diameterM",.004},{"speedMS",number(*contact,"speedMS")},{"angleDeg",number(*contact,"angleDeg")}};
    const double energy=number(*contact,"energyJ"),area=PI*std::pow(.002*3,2);
    auto preview_source=source;const auto before_preview=preview_source.dump();
    const double predicted=impact_damage_residual_at(catalog,preview_source,energy,area,request);
    require(preview_source.dump()==before_preview,"unrestricted BLE preview does not mutate fuel, armor or damage state");
    auto reference=source;const auto report=impact_damage_at(catalog,reference,energy,area,request);
    require(flag(report.at("whipple"),"valid"),"unrestricted commit also takes the calibrated BLE branch");
    const double committed=number(report,"residualJ"),live_residual=number(*contact,"residualJ");
    require(std::memcmp(&predicted,&committed,sizeof(double))==0,"public preview and commit retain exact BLE residual arithmetic");
    require(std::memcmp(&predicted,&live_residual,sizeof(double))==0,"live prepared commit matches independent public preview bit for bit");
    require(target.parts[0].contains("lastArmorImpact")&&flag(target.parts[0].at("lastArmorImpact").at("whipple"),"valid"),"live tank persists the committed calibrated damage report");
    Json evidence={{"input",input},{"originalPart",source},{"previewSourceAfter",preview_source},
        {"previewRequest",request},{"previewResidualJ",predicted},{"publicCommitPart",reference},{"publicCommitReport",report},
        {"liveContact",*contact},{"world",snapshot(sim)}};
    if(argc==3&&std::string(argv[1])=="--output")write_json_file(argv[2],evidence);
    std::cout<<"Live impact BLE preparation: "<<checks<<" checks; calibrated liquid-tank preview/commit and complete baseline-comparable state\n";return 0;
}catch(const std::exception& error){std::cerr<<"Live impact BLE preparation failed after "<<checks<<": "<<error.what()<<'\n';return 1;}}
