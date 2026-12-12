#pragma once
#include "common.hpp"
#include "damage_effects.hpp"
namespace moonflight {
struct CiwsAmmunition {
    std::string id,cartridge_id;
    double mass_kg=0,cartridge_mass_kg=0,propellant_mass_kg=0,radius_m=0,speed_ms=0,explosive_mass_kg=0;
    double tracer_burn_s=0,tracer_mass_kg=0,tracer_radius_m=0;
};
bool is_ciws_weapon_spec(const Json& weapon);
CiwsAmmunition ciws_ammunition(const Json& weapon,const Json& part);
double ciws_loaded_ammunition_mass(const Json& weapon,const Json& part);
// The projectile lifetime is a simulation resource limit. It never enters the
// tracer's finite chemical burn or subsequent vacuum radiative cooling model.
double tracer_temperature_k(const Json& projectile,double age_s);
ThermalEmission projectile_tracer_emission(const Json& projectile,double age_s);
double chemical_fragment_temperature_k(const Json& projectile,double age_s,bool from_current=false);
void validate_ciws_projectile(const Json& projectile);
Json ciws_projectile_payload(const CiwsAmmunition& ammunition);
// An occupancy/energy response for a physically reached magazine. It is a game
// model, not an experimentally calibrated ammunition sensitivity prediction.
double ciws_magazine_reaction_probability(const CiwsAmmunition&,double loaded_rounds,double capacity_rounds,double deposited_j);
}
