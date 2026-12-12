#pragma once
#include "simulation.hpp"
namespace moonflight {
Json celestial_transfer_plan(const Simulation&,const Ship&,const std::string& target);
Json start_celestial_transfer(Simulation&,const std::string& target);
Json celestial_transfer_control(Simulation&,Ship&,double dt);
void record_celestial_transfer_impulse(Ship&,Vec2d acceleration_km_s2,double dt);
bool celestial_transfer_coasting(const Ship*);
void stop_celestial_transfer(Simulation&,const std::string& reason);
}
