#include "ciws_munition.hpp"
#include <stdexcept>
namespace moonflight {
bool is_ciws_weapon_spec(const Json& weapon){return weapon.contains("ciwsVariant")&&weapon["ciwsVariant"].is_string()&&!text(weapon,"ciwsVariant").empty();}
CiwsAmmunition ciws_ammunition(const Json& weapon,const Json& part){
    if(!is_ciws_weapon_spec(weapon))throw std::invalid_argument("Not a CIWS weapon specification");
    const auto selected=text(part,"gunAmmoType",text(weapon,"defaultAmmoType","he"));const Json* found=nullptr;
    if(weapon.contains("ammunition")&&weapon["ammunition"].is_array())for(const auto& value:weapon["ammunition"])if(text(value,"id")==selected){found=&value;break;}
    if(!found)throw std::invalid_argument("Unsupported CIWS ammunition type: "+selected);
    const auto& profile=*found;CiwsAmmunition out;out.id=selected;out.cartridge_id=text(weapon,"cartridgeId");
    out.mass_kg=number(profile,"massKg",number(weapon,"massKg"));out.cartridge_mass_kg=number(profile,"cartridgeMassKg",out.mass_kg);out.propellant_mass_kg=number(profile,"propellantMassKg");out.radius_m=number(profile,"radiusM",number(weapon,"radiusM"));out.speed_ms=number(profile,"speedMS",number(weapon,"speedMS"));out.explosive_mass_kg=number(profile,"explosiveMassKg");out.tracer_burn_s=number(profile,"tracerBurnS");out.tracer_mass_kg=number(profile,"tracerMassKg");out.tracer_radius_m=number(profile,"tracerRadiusM");
    for(double value:{out.mass_kg,out.cartridge_mass_kg,out.propellant_mass_kg,out.radius_m,out.speed_ms,out.explosive_mass_kg,out.tracer_burn_s,out.tracer_mass_kg,out.tracer_radius_m})if(!std::isfinite(value)||value<0)throw std::invalid_argument("Invalid CIWS ammunition quantity");
    if(out.mass_kg<=0||out.radius_m<=0||out.speed_ms<=0||out.cartridge_mass_kg<out.mass_kg+out.propellant_mass_kg||out.explosive_mass_kg+out.tracer_mass_kg>out.mass_kg)throw std::invalid_argument("CIWS ammunition mass/geometry budget is invalid");
    if((out.tracer_burn_s>0)!=(out.tracer_mass_kg>0&&out.tracer_radius_m>0))throw std::invalid_argument("CIWS tracer requires an actual burn mass, radius and duration");
    return out;
}
double ciws_loaded_ammunition_mass(const Json& weapon,const Json& part){return std::max(0.,std::floor(number(part,"ammo",number(weapon,"capacityRounds"))))*ciws_ammunition(weapon,part).cartridge_mass_kg;}
Json ciws_projectile_payload(const CiwsAmmunition& ammunition){
    return {{"ammoType",ammunition.id},{"cartridgeId",ammunition.cartridge_id},{"explosiveMassKg",ammunition.explosive_mass_kg},{"explosiveEnergyJ",ammunition.explosive_mass_kg*4.184e6},{"fuzeArmS",ammunition.explosive_mass_kg>0?.02:0.},{"tracerBurnS",ammunition.tracer_burn_s},{"tracerMassKg",ammunition.tracer_mass_kg},{"tracerRadiusM",ammunition.tracer_radius_m},{"tracerSpecificHeatJkgK",800.},{"tracerEmissivity",.82},{"tracerInitialTemperatureK",5500.},{"tracerResidueFraction",.03}};
}
double tracer_temperature_k(const Json& projectile,double age){
    constexpr double sigma=5.670374419e-8,ambient=285,chemical_j_kg=3e6;
    const double burn=number(projectile,"tracerBurnS"),mass=number(projectile,"tracerMassKg"),radius=number(projectile,"tracerRadiusM");
    if(!std::isfinite(age)||age<0||burn<=0||mass<=0||radius<=0)return ambient;
    const double emissivity=std::clamp(number(projectile,"tracerEmissivity",.82),.05,1.),specific_heat=std::clamp(number(projectile,"tracerSpecificHeatJkgK",800.),100.,3000.),residue=std::clamp(number(projectile,"tracerResidueFraction",.03),.001,1.);
    const double area=4*PI*radius*radius,capacity=mass*residue*specific_heat,power=mass*chemical_j_kg/burn;
    const double equilibrium=std::pow(power/(emissivity*sigma*area)+std::pow(ambient,4),.25),initial=std::max(equilibrium,number(projectile,"tracerInitialTemperatureK",5500.));
    // A linearized radiative heat balance approaches the finite burn-power
    // equilibrium. Burn-out then removes the chemical source entirely.
    const double tau=capacity/(4*emissivity*sigma*area*std::pow(equilibrium,3));
    const auto burning=[&](double t){return equilibrium+(initial-equilibrium)*std::exp(-t/std::max(1e-9,tau));};
    if(age<=burn)return burning(age);
    // Analytic vacuum cooling of the hot porous residue: dT/dt=-eps*sigma*A*T^4/C.
    // The tiny ambient term is negligible at incandescence; clamp at ambient
    // once cold instead of inventing a black glowing final age band.
    const double at_burnout=burning(burn),cooling=age-burn;
    return std::max(ambient,std::pow(1/std::pow(at_burnout,3)+3*emissivity*sigma*area/capacity*cooling,-1./3));
}
ThermalEmission projectile_tracer_emission(const Json& projectile,double age){return thermal_emission(tracer_temperature_k(projectile,age),number(projectile,"tracerEmissivity",.82));}
double chemical_fragment_temperature_k(const Json& projectile,double age,bool from_current){
    const double initial=number(projectile,from_current?"temperatureK":"coolingInitialTemperatureK",285),capacity=number(projectile,"coolingHeatCapacityJK"),radius=number(projectile,"radiusM"),emissivity=std::clamp(number(projectile,"coolingEmissivity",.75),0.,1.);
    if(!std::isfinite(age)||age<0||capacity<=0||radius<=0||initial<=285)return std::max(285.,initial);
    return std::max(285.,std::pow(1/std::pow(initial,3)+3*5.670374419e-8*4*PI*radius*radius*emissivity/capacity*age,-1./3));
}
void validate_ciws_projectile(const Json& projectile){
    if(!projectile.contains("cartridgeId")&&!projectile.contains("chemicalFragment"))return;
    for(const char* key:{"massKg","dryMassKg","radiusM","age","explosiveMassKg","explosiveEnergyJ","fuzeArmS","tracerBurnS","tracerMassKg","tracerRadiusM","tracerSpecificHeatJkgK","tracerEmissivity","tracerInitialTemperatureK","tracerResidueFraction","coolingInitialTemperatureK","coolingHeatCapacityJK","coolingEmissivity"})if(projectile.contains(key)&&(!projectile[key].is_number()||!std::isfinite(number(projectile,key))||number(projectile,key)<0))throw std::invalid_argument(std::string("Invalid CIWS projectile quantity: ")+key);
    if((projectile.contains("allowOwnerCollision")&&!projectile["allowOwnerCollision"].is_boolean())||(projectile.contains("chemicalFragment")&&!projectile["chemicalFragment"].is_boolean()))throw std::invalid_argument("Invalid CIWS fragment/self collision flag");
    if(projectile.contains("cartridgeId")){
        if(!projectile["cartridgeId"].is_string()||text(projectile,"cartridgeId").size()>80)throw std::invalid_argument("Invalid CIWS cartridge identifier");
        const auto type=text(projectile,"ammoType");if(type!="he"&&type!="ap"&&type!="spent-casing")throw std::invalid_argument("Invalid CIWS projectile ammunition type");
        const double explosive=number(projectile,"explosiveMassKg"),energy=number(projectile,"explosiveEnergyJ");if(explosive>number(projectile,"massKg")||std::abs(energy-explosive*4.184e6)>std::max(1e-5,energy*1e-10))throw std::invalid_argument("Invalid CIWS explosive energy/mass budget");
        if(number(projectile,"tracerMassKg")>number(projectile,"massKg")||number(projectile,"tracerEmissivity")>1||number(projectile,"tracerResidueFraction")>1||number(projectile,"tracerInitialTemperatureK")>20000)throw std::invalid_argument("Invalid CIWS tracer thermal budget");
    }
    if(flag(projectile,"chemicalFragment")&&(number(projectile,"coolingHeatCapacityJK")<=0||number(projectile,"radiusM")<=0||number(projectile,"massKg")<=0||number(projectile,"coolingEmissivity")>1))throw std::invalid_argument("Invalid chemical casing fragment");
}
double ciws_magazine_reaction_probability(const CiwsAmmunition& ammunition,double rounds,double capacity,double deposited){
    if(!std::isfinite(rounds)||!std::isfinite(capacity)||!std::isfinite(deposited)||rounds<=0||capacity<=0||deposited<=0)return 0;
    // A shared physical magazine may carry inert electromagnetic projectiles.
    // Penetrating metal cannot release chemical energy that is not on board.
    if(ammunition.propellant_mass_kg+ammunition.explosive_mass_kg<=0)return 0;
    // Full cases contain ignition-capable propellant even with inert AP shot.
    // Occupancy determines whether a hot penetrating path actually meets a
    // loaded cartridge; an empty magazine can never supply chemical energy.
    const double ignition=std::max(250.,(ammunition.propellant_mass_kg+ammunition.explosive_mass_kg)*1000.*180.);
    return std::clamp(rounds/capacity,0.,1.)*(-std::expm1(-deposited/ignition));
}
}
