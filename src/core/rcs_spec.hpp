#pragma once
#include "common.hpp"
namespace moonflight {
class Catalog;
// Shared by flight allocation and navigation: recipes require every physical
// component, and a gas tank below delivery pressure cannot feed a thruster.
bool propellant_tank_feeds(const Json& tank);
double propellant_inventory_kg(const Json& parts,const std::string& component);
double available_propellant_kg(const Catalog& catalog,const Json& parts,const std::string& resource);
// Source artwork is flipped to an upward exhaust (+Y). Force angles are the
// opposite reaction: -Y, -X, +X, in that order. Counts are exact integers 1..3.
int rcs_direction_count(const Json& part_or_definition);
Json rcs_nozzle_angles(int count);
void configure_rcs_definition(const Json& base,const Json& part,Json& definition);
// Each active mouth has its own valve/power path. The Hall discharge needs
// nominal operating power even at a reduced command; it cannot burn xenon free.
double rcs_nozzle_power_w(const Json& definition,double level);
double rcs_nozzle_heat_w(const Json& definition,double level);
double rcs_nozzle_electrical_export_w(const Json& definition,double level);
}
