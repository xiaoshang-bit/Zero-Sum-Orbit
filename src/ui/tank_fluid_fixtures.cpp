#include "tank_fluid_fixtures.hpp"
#include "godot/app.hpp"
#include "core/damage_effects.hpp"
#include "core/debris.hpp"
#include "core/systems.hpp"
#include "core/tank_venting.hpp"
#include <stdexcept>
using namespace moonflight;
namespace godot {
bool apply_tank_fluid_fixture(MoonFlightApp& app,const std::string& kind){
    const bool multi=kind=="fluid-multi-hole",rupture=kind=="fluid-rupture";
    if(kind!="fluid-rp1"&&kind!="fluid-lox"&&kind!="fluid-hydrogen"&&!multi&&!rupture)return false;
    auto tank=app.catalog->default_part("tank-medium","p-fluid");tank["size"]={{"width",4.5},{"height",2.5}};tank["fuelId"]=kind=="fluid-hydrogen"?"liquid-hydrogen":kind=="fluid-lox"?"liquid-oxygen":"liquid-rp1";tank["tankMaterial"]="metal";tank["fuelKg"]=number(app.catalog->definition(tank),"capacityKg")*.7;
    app.editor->set_blueprint({{"name","燃料穿孔 / 多孔泄漏 / 液动力破裂"},{"rootId","p-fluid"},{"parts",Json::array({tank})}});app.sim->reset(app.editor->blueprint,false);app.sim->ships.resize(1);auto* ship=app.sim->player();ship->state=circular_state("earth",400,0);ship->state.theta=0;ship->state.omega=0;
    if(rupture)ship->state.vx=ship->state.vy=0; // Stationary local-vacuum bench keeps the dead root and wet remnant in one view.
    auto& p=ship->parts[0];const double initial_mass=number(p,"fuelKg");auto before=ship->stats;Json contacts=Json::array();
    auto hit=[&](const char* face,double at,double diameter,double energy){auto contact=with_impact_kinematics(Json{{"kind","impact"},{"face",face},{"atM",at},{"diameterM",diameter},{"timeS",0.}},ship->state,p,ship->stats,face==std::string("top")?Vec2d{0,1}:Vec2d{0,-1},face==std::string("top")?Vec2d{0,-600}:Vec2d{0,600});
        if(rupture)contacts.push_back(impact_damage_at(*app.catalog,p,energy,PI*diameter*diameter/4,contact));
        else {record_surface_impact(*app.catalog,p,contact,energy,energy);contacts.push_back(contact);}
    };
    hit("top",-.65,.035,rupture?5e6:20000.);if(multi){hit("top",.65,.035,20000.);hit("bottom",0,.055,20000.);}
    emit_destroyed_debris(*app.sim,*ship,before);app.sim->settings["realtimeBudget"]=false;app.sim->advance_local_vacuum(.20);
    double final_mass=0;Json inventory=Json::array();auto inspect=[&](const Json& item){if(!item.contains("cppTankFluid")||number(item,"fuelKg")<=0)return;final_mass+=number(item,"fuelKg");inventory.push_back({{"id",text(item,"id")},{"fuelKg",number(item,"fuelKg")},{"remnant",flag(item,"cppFluidRemnant")},{"fluid",item["cppTankFluid"]}});};for(const auto& q:ship->parts)inspect(q);for(const auto& q:app.sim->debris)inspect(q);
    if(inventory.empty()||final_mass>=initial_mass)throw std::runtime_error("Tank fluid fixture did not physically vent stored mass");
    app.sim->paused=true;app.started=true;app.page="flight";app.map_view=false;app.ship_scale=130;app.camera={};app.flight_drawer="";app.flight_part_id=rupture?"":"p-fluid";app.preferences["showEffects"]=true;app.preferences["showParticles"]=true;
    Json proof={{"case",kind},{"imposedPunctures",!rupture},{"realVenting",true},{"damageSolver",rupture},{"initialFuelKg",initial_mass},{"remainingFuelKg",final_mass},{"lostFuelKg",initial_mass-final_mass},{"contacts",contacts},{"inventory",inventory}};
    app.set_meta("fixture_verification",String::utf8(proof.dump().c_str()));app.rebuild();return true;
}
}
