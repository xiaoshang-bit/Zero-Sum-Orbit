#pragma once
#include "catalog.hpp"
namespace moonflight {
// Reduced-order, well-mixed liquid/ullage model. Pressure is absolute Pa.
// FuelKg includes both retained liquid and fuel vapor, never twice.
struct TankVenting {
    double lost_kg=0,liquid_lost_kg=0,vapor_lost_kg=0,cooling_j=0;
    Vec2d impulse_local_ns{};
    double local_torque_ns=0,impulse_ns=0;
};
void initialize_tank_fluid(const Catalog&,Json& part,const Json& definition);
void record_tank_puncture(const Catalog&,Json& part,const Json& definition,Json& site,const Json& hit,double incident_j);
bool tank_has_opening(const Json& part);
TankVenting advance_tank_venting(const Catalog&,Json& part,const Json& definition,double dt,bool infinite_fuel=false);
void validate_tank_fluid_state(const Json& part);
void strip_tank_fluid_state(Json& part);
}
