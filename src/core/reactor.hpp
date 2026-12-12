#pragma once
#include "common.hpp"
namespace moonflight {
// Bounded gameplay model, not a reactor engineering solver. Six exponential
// energy inventories retain power history; a never-run cold reactor starts at
// zero. Their saturated decay power sums to 5.5% of prior thermal input.
struct ReactorStep {double fission_j=0,electric_j=0,heat_j=0,inventory_change_j=0;};
bool is_fission_reactor(const Json& definition);
double reactor_electrical_power(const Json& part,const Json& definition);
double reactor_decay_heat(const Json& part);
double reactor_inventory_energy(const Json& part);
void reactor_shutdown(Json& part,const Json& definition,const std::string& reason,bool coolant_lost=false);
void reconcile_reactor_state(Json& part,const Json& definition);
ReactorStep advance_reactor(Json& part,const Json& definition,double dt);
void advance_reactor_remnant(Json& part,const Json& definition,double dt);
void reactor_fragment_state(const Json& source,Json& fragment,double fraction);
void clear_reactor_inventory(Json& part,bool transferred=false);
void validate_reactor_state(const Json& part);
void strip_reactor_runtime(Json& part);
}
